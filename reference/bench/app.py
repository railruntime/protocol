# SPDX-License-Identifier: GPL-3.0-only
"""RailRuntime bench. Local simulator by default, or two wired diagnostic consoles."""
import argparse
import queue
import sqlite3
from contextlib import closing
from http.client import HTTPConnection, HTTPSConnection, HTTPException
from urllib.parse import urlencode, urlsplit
from hashlib import sha256
from fractions import Fraction
from collections import deque
from contextlib import ExitStack
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import hmac
import secrets
import os
from pathlib import Path
import re
import subprocess
import tempfile
import threading
import time
import webbrowser

ROOT = Path(__file__).resolve().parent
PATTERNS = {
    "decoder": r"RR SIM inhibited=([01]) trip=([01]) demand=(-?\d{1,4})(?: speed=(-?\d{1,4}))?",
    "cab": r"RR CAB (accepted|inhibited|stale|uncertain|rejected) offer=([01]) acknowledged=(-?\d{1,4})",
    "sample": r"RR TEL boot=(\d{1,20}) seq=(\d{1,20}) session=(\d{1,20}) demand=(-?\d{1,4}) motion=([012]) trip=([01])(?: functions=([0-9]{1,3})(?: levels=([0-9]{24}))?)?",
}
RESET = ["Unknown", "Power on", "External", "Software", "Panic", "Interrupt watchdog",
         "Task watchdog", "Watchdog", "Deep sleep", "Brownout", "SDIO", "USB", "JTAG",
         "eFuse", "Power glitch", "CPU lockup"]
COMMANDS = {"bench": {"restart", "storage"}, "decoder": {"offer", "stop", "trip", "clear"},
            "cab": {"claim", "keep", "stop"}, "link": {"on", "off", "commands", "replies", "telemetry"}}


def load_roster(path):
    with path.open("rb") as source:
        raw = source.read(65537)
    return parse_roster(raw)


def calibration_values(entry):
    if "calibration" not in entry:
        return [25, 50, 75, 100, 0, 0, 0]
    c = entry["calibration"]
    points = c["curve"]
    if (not isinstance(points, list) or len(points) != 4 or
            any(type(n) is not int or not 1 <= n <= 100 for n in points) or
            points != sorted(points) or type(c["minimum"]) is not int or not 0 <= c["minimum"] <= 25 or
            any(type(c[k]) is not int or not -20 <= c[k] <= 20 for k in ("forward", "reverse"))):
        raise ValueError
    return points + [c["minimum"], c["forward"], c["reverse"]]


def expected_speed(entry, demand):
    """Independent exact interpolation, signed tenths, round halves away from zero."""
    a, b, c, d, minimum, forward, reverse = calibration_values(entry)
    knots = [0, a, b, c, d]
    magnitude = abs(demand)
    if not magnitude:
        return 0
    interval = (magnitude - 1) // 250
    weight = Fraction(magnitude - interval * 250, 250)
    level = knots[interval] * (1 - weight) + knots[interval + 1] * weight
    gain = 100 + (forward if demand > 0 else reverse)
    rounded = int(level * gain / 10 + Fraction(1, 2))
    target = min(entry["performance"]["maximum"] * 10, max(1, minimum * 10, rounded))
    return target if demand > 0 else -target


def configuration_digest(entry):
    settings = {k: entry[k] for k in ("profile", "performance", "calibration") if k in entry}
    raw = json.dumps(settings, sort_keys=True, separators=(",", ":"), ensure_ascii=False)
    raw = raw.replace("\u2028", "\\u2028").replace("\u2029", "\\u2029")
    return sha256(raw.encode()).hexdigest()


def validate_performance(perf):
    if type(perf["momentum"]) is not bool or any(
            type(perf[k]) is not int or not 1 <= perf[k] <= 100 for k in ("maximum", "acceleration", "braking")):
        raise ValueError


def parse_roster(raw):
    if len(raw) > 65536:
        raise ValueError
    data = json.loads(raw)
    if not isinstance(data, dict) or data.get("format") not in ("railruntime.handheld.v1", "railruntime.consist.v1"):
        raise ValueError
    group = None
    if data["format"] == "railruntime.consist.v1":
        group = data["consist"]
        if not all(isinstance(group[k], str) and 0 < len(group[k].strip()) <= 80 for k in ("id", "name")):
            raise ValueError
    entries = data["locomotives"]
    if not isinstance(entries, list) or not (2 if group else 1) <= len(entries) <= 4:
        raise ValueError
    seen = set()
    roster = []
    for entry in entries:
        identity = entry["id"]
        if not isinstance(identity, str) or not identity.strip() or identity in seen:
            raise ValueError
        seen.add(identity)
        mark, number, model = (entry[k] for k in ("reportingMark", "roadNumber", "classification"))
        if any(not isinstance(v, str) or len(v) > n for v, n in ((mark, 16), (number, 32), (model, 80))) or not number.strip():
            raise ValueError
        perf = entry["performance"]
        validate_performance(perf)
        Bench.profile_args(entry["profile"])
        roster.append(dict(id=identity, name=f"{mark} {number}".strip(), model=model, profile=entry["profile"], performance=perf))
        if "calibration" in entry:
            calibration_values(entry)
            roster[-1]["calibration"] = entry["calibration"]
        if group:
            trim, reversed_unit = entry.get("trim", 0), entry.get("reversed", False)
            if type(trim) is not int or not -20 <= trim <= 20 or type(reversed_unit) is not bool:
                raise ValueError
            roster[-1].update(consist=group, trim=trim, reversed=reversed_unit)
    return roster


INVALID_ROSTER = (ValueError, KeyError, TypeError, RecursionError)


class RosterSync:
    """Read-only, direct connections. Never follow redirects with credentials."""
    def __init__(self, origin, key, path, seed):
        url = urlsplit(origin)
        if (not url.hostname or url.username is not None or url.query or url.fragment or
                url.path not in ("", "/") or url.port == 0 or
                not (url.scheme == "https" or
                     (url.scheme == "http" and url.hostname in ("127.0.0.1", "::1", "localhost"))) or
                not re.fullmatch("[a-f0-9]{64}", key)):
            raise ValueError
        self.url, self.key = url, key
        self.ids = [e["id"] for e in seed]
        self.route = "/api/handheld-fleet?" + urlencode({"id": self.ids}, doseq=True)
        self.group = seed[0].get("consist", {}).get("id")
        if self.group:
            self.route += "&" + urlencode({"consist": self.group})
        version = sha256((origin + json.dumps(seed, sort_keys=True)).encode()).hexdigest()[:16]
        self.path = path.with_name(path.name + "." + version + ".cache")
        self.status = "Checking roster"
        self.blocked = False

    def check(self, raw):
        entries = parse_roster(raw)
        if ([e["id"] for e in entries] != self.ids or
                entries[0].get("consist", {}).get("id") != self.group):
            raise ValueError
        return entries

    def cached(self):
        with self.path.open("rb") as source:
            return source.read(65537 + len(b"unavailable\n"))

    def restore(self, seed):
        try:
            raw = self.cached()
            if raw.startswith(b"unavailable\n"):
                self.blocked = True
                self.status = "Check fleet eligibility"
                raw = raw.split(b"\n", 1)[1]
            return self.check(raw)
        except (OSError, *INVALID_ROSTER):
            return seed

    def save(self, raw):
        try:
            previous = self.cached()
        except OSError:
            previous = b""
        if raw is None:
            # A server conflict must survive disconnection and restart.
            raw = b"unavailable\n" + previous.removeprefix(b"unavailable\n")
        if previous == raw:
            return
        try:
            with tempfile.TemporaryDirectory(dir=self.path.parent) as directory:
                pending = Path(directory) / "roster"
                with pending.open("wb") as out:
                    os.chmod(pending, 0o600)
                    out.write(raw)
                    out.flush()
                    os.fsync(out.fileno())
                os.replace(pending, self.path)
        except OSError:
            self.status += " · Cache write failed"

    def poll(self, bench):
        connection = HTTPSConnection if self.url.scheme == "https" else HTTPConnection
        host = "127.0.0.1" if self.url.scheme == "http" and self.url.hostname == "localhost" else self.url.hostname
        conn = connection(host, self.url.port, timeout=2)
        try:
            conn.request("GET", self.route, headers={"Authorization": "Bearer " + self.key})
            response = conn.getresponse()
            if response.status == 409:
                self.blocked = True
                self.status = "Fleet unavailable · Check roster before claiming"
                self.save(None)
                return
            if response.status != 200:
                self.status = "Using saved roster · Server returned " + str(response.status)
                return
            raw = response.read(65537)
            entries = self.check(raw)
        except (OSError, HTTPException):
            self.status = "Offline · Using saved roster"
            return
        except INVALID_ROSTER:
            self.status = "Invalid update · Using saved roster"
            return
        finally:
            conn.close()
        if bench.stopping.is_set():
            return
        if entries != bench.roster and not bench.refresh(entries):
            self.status = "Update waiting · Release control and clear faults"
            return
        self.blocked = False
        self.status = "Roster synced · " + time.strftime("%H:%M:%S")
        self.save(raw)

    def run(self, bench):
        while not bench.stopping.is_set():
            if not bench.selection:
                bench.stopping.wait(.1)
                continue
            self.poll(bench)
            bench.stopping.wait(5)


class Journal:
    """One persistent stream per keyed host. Disk I/O never holds the cab lock."""
    def __init__(self, path, device, access=None):
        self.path = path
        self.pending = queue.Queue(512)
        self.lost = 0
        with closing(sqlite3.connect(path)) as db, db:
            db.execute("CREATE TABLE IF NOT EXISTS identity(device TEXT, stream TEXT)")
            db.execute("CREATE TABLE IF NOT EXISTS events(seq INTEGER PRIMARY KEY AUTOINCREMENT, "
                       "at INTEGER, profile TEXT, message TEXT)")
            row = db.execute("SELECT device,stream FROM identity").fetchone()
            if not row:
                row = (device, secrets.token_hex(16))
                db.execute("INSERT INTO identity VALUES (?,?)", row)
            if row[0] != device:
                raise ValueError("Journal belongs to another bench key")
            self.stream = row[1]
            db.execute("CREATE TABLE IF NOT EXISTS policy(peer TEXT PRIMARY KEY, revoked INTEGER NOT NULL)")
            if access:
                db.execute("INSERT OR REPLACE INTO policy VALUES ('handheld',?)", (access == "revoke",))
                db.execute("INSERT INTO events(at,profile,message) VALUES (?,?,?)",
                           (time.time_ns() // 1000000, "", "Handheld access " + access + "d"))
            policy = db.execute("SELECT revoked FROM policy WHERE peer='handheld'").fetchone()
            self.handheld_revoked = bool(policy and policy[0])

    def record(self, profile, message):
        try:
            if self.lost:
                self.pending.put_nowait((time.time_ns() // 1000000, "", f"Journal lost {self.lost} events"))
                self.lost = 0
            self.pending.put_nowait((time.time_ns() // 1000000, profile, message[:160]))
        except queue.Full:
            self.lost += 1

    def start(self, stack):
        done = threading.Event()

        def write():
            while not done.is_set() or not self.pending.empty():
                try:
                    item = self.pending.get(timeout=0.1)
                except queue.Empty:
                    continue
                while True:
                    try:
                        with closing(sqlite3.connect(self.path, timeout=0.25)) as db, db:
                            db.execute("INSERT INTO events(at,profile,message) VALUES (?,?,?)", item)
                            db.execute("DELETE FROM events WHERE seq <= last_insert_rowid()-4096")
                        break
                    except sqlite3.Error as err:
                        print("Journal write failed:", err, flush=True)
                        if done.wait(2):
                            return

        worker = threading.Thread(target=write, daemon=True)
        worker.start()
        stack.callback(worker.join, 3)
        stack.callback(done.set)

    def page(self, stream, after):
        with closing(sqlite3.connect(self.path, timeout=0.2)) as db:
            rows = db.execute("SELECT seq,at,profile,message FROM events WHERE seq>? ORDER BY seq LIMIT 32",
                              (after if stream == self.stream else 0,)).fetchall()
        return dict(stream=self.stream, events=[dict(seq=n, at=t, profile=p, message=m) for n, t, p, m in rows])


class Bench:
    def __init__(self, simulated, web_control=False, fleet=1, roster=None, sync=None):
        self.sync = sync
        self.refresh_done = threading.Event()
        self.pending_roster = None
        self.roster = roster
        self.grouped = bool(roster and roster[0].get("consist"))
        self.units = None
        if roster is not None:
            fleet = len(roster)
        if fleet not in range(1, 5) or ((fleet > 1 or roster) and (not simulated or web_control)):
            raise ValueError
        self.fleet = fleet
        self.selection = None
        self.peer_suffix = ""
        self.web_control = simulated and web_control
        self.control = None
        self.menu = None
        self.profile = None
        self.motion_settings = None
        self.profile_id = ""
        self.pending_profile = None
        self.used = {}
        self.simulated = simulated
        self.exe = None
        self.check_lock = threading.Lock()
        self.lock = threading.Lock()
        self.writes = threading.Lock()
        self.journal = None
        self.handheld_revoked = False
        self.moving_since = None
        self.events = deque(maxlen=100)
        self.samples = deque(maxlen=60)
        self.speeds = deque(maxlen=600)
        self.latest = {}
        self.watermark = (0, 0)
        self.ports = {}
        self.link = "on"
        self.diagnostics = {"decoder": {}, "cab": {}}
        self.stopping = threading.Event()
        self.event("bench", "Host simulation started" if simulated else "Waiting for both serial consoles")

    def event(self, source, message):
        if self.journal and source in ("decoder", "link", "host"):
            self.journal.record(self.profile_id, source + " · " + message)
        self.events.appendleft([time.strftime("%H:%M:%S"), source, message])

    def diagnostic(self, source, line):
        host = self.simulated and source == "host"
        if not host and source not in self.diagnostics:
            return False
        if line == "RR STORAGE_ERROR":
            for key in self.diagnostics if host else (source,):
                self.diagnostics[key]["storageError"] = True
                self.latest.pop(key, None)
            self.latest.pop("sample", None)
            self.event(source, "Storage failure · startup blocked")
            return True
        boot = re.fullmatch(r"RR BOOT (decoder|cab) (start|restart|[0-9]{1,3})", line)
        if boot and (host or source == boot[1]):
            key, code = boot.groups()
            if host:
                cause = "Host start" if code == "start" else "Bench restart"
            elif code.isdigit():
                cause = RESET[int(code)] if int(code) < len(RESET) else "Unknown"
            else:
                return True
            self.diagnostics[key] = {"cause": cause}
            self.latest.pop(key, None)
            self.latest.pop("sample", None)
            self.event(key, "Boot · " + cause)
            return True
        match = re.fullmatch(
            r"RR DIAG (decoder|cab) tx=([0-9]{1,10}) rx=([0-9]{1,10}) "
            r"rejected=([0-9]{1,10}) watchdog=([0-9]{1,10}) dropped=([0-9]{1,10})", line)
        if not match or not (host or source == match[1]):
            return False
        key = match[1]
        stats = self.diagnostics[key]
        for name, raw in zip(("tx", "rx", "rejected", "watchdog", "dropped"), match.groups()[1:]):
            if (name == "dropped" and not host) or (key == "cab" and name in ("watchdog", "rejected")):
                continue
            value = int(raw)
            if value > stats.get(name, 0) and name in ("watchdog", "rejected"):
                label = "Watchdog stops" if name == "watchdog" else "Rejected commands"
                self.event(key, f"{label} · {value} since boot")
            stats[name] = value
        return True

    def parse(self, source, line):
        with self.lock:
            now = time.monotonic()
            if source == "host" and self.simulated:
                if line.startswith(("RR BOOT", "RR STORAGE_ERROR")):
                    self.control = None
                    self.menu = None
                    self.pending_profile = None
                if line == "RR DEFER":
                    self.pending_roster = None
                    self.refresh_done.set()
                    return
                fleet = re.fullmatch(r"RR FLEET (\d+) ([0-3]) ([01]) ([0-4])( updated)?", line)
                if fleet and (self.fleet > 1 or self.roster):
                    generation, slot, blocked, loss = map(int, fleet.groups()[:4])
                    if fleet[5] and self.pending_roster:
                        self.roster = self.pending_roster
                        self.event("host", "Updated locomotive profiles")
                    if self.pending_roster and generation != self.selection["generation"]:
                        self.pending_roster = None
                        self.refresh_done.set()
                    if not self.selection or generation != self.selection["generation"]:
                        self.units = None
                        self.latest.clear()
                        self.samples.clear()
                        self.speeds.clear()
                        self.watermark = (0, 0)
                        self.control = self.menu = None
                        self.diagnostics = {"decoder": {}, "cab": {}}
                        if self.roster:
                            self.profile = self.roster[slot]["profile"]
                        self.event("host", f"Selected locomotive {slot + 1}")
                    self.selection = dict(generation=generation, slot=slot, count=self.fleet,
                                          blocked=bool(blocked))
                    self.link = ("on", "off", "commands", "replies", "telemetry")[loss]
                    return
                if self.grouped and line.startswith("RR GROUP "):
                    fields = line.split()
                    if len(fields) != 4 + self.fleet:
                        return
                    members = []
                    for entry, values in zip(self.roster, fields[4:]):
                        demand, speed, inhibited, loss, fresh = map(int, values.split(","))
                        members.append(dict(name=entry["name"], reversed=entry["reversed"], trim=entry["trim"],
                                            demand=demand, speed=speed, inhibited=bool(inhibited), fresh=bool(fresh),
                                            link=("on", "off", "commands", "replies", "telemetry")[loss]))
                    self.units = dict(name=self.roster[0]["consist"]["name"], target=int(fields[2]),
                                      limit=int(fields[3]), members=members)
                    return
                menu = re.fullmatch(r"RR MENU (\d+) ([0-5]) ([0-7]) (25|50|100)", line)
                if menu:
                    revision, page, cursor, step = map(int, menu.groups())
                    self.menu = dict(revision=revision, page=page, cursor=cursor, step=step)
                    return
                if line.startswith("RR PROFILE ") and self.pending_profile:
                    key, settings = self.pending_profile
                    if key == line[11:]:
                        self.profile_id, self.profile = key, settings["profile"]
                        self.motion_settings = settings
                        self.speeds.clear()
                        self.pending_profile = None
                        self.latest.pop("sample", None)
                        self.event("decoder", "Locomotive settings applied")
                    return
                match = re.fullmatch(
                    r"RR CONTROL (\d+) (none|handheld|[a-f0-9]{64}) (none|handheld|web) "
                    r"(accepted|inhibited|stale|uncertain|rejected) (-?\d+)"
                    r"(?: (none|handheld|[a-f0-9]{64}) (none|handheld|[a-f0-9]{64}))?", line)
                if match:
                    revision, actor, offered, state, demand, requester, reserved = match.groups()
                    requester = "" if requester in (None, "none") else requester
                    reserved = "" if reserved in (None, "none") else reserved
                    owner = actor if actor in ("none", "handheld") else "web"
                    if not self.control or (owner, offered) != (self.control["owner"], self.control["offered"]):
                        self.event("host", f"Owner · {owner} / Offer · {offered}")
                    self.control = dict(revision=int(revision), actor=actor, owner=owner,
                                        offered=offered, state=state, demand=int(demand),
                                        requester=requester, reserved=reserved, peerControl=True)
                    return
            if self.diagnostic(source, line):
                return
            if line == "RR TEL unknown" and source in ("host", "cab"):
                self.latest.pop("sample", None)
                self.event("cab", "Telemetry expired")
                return
            if self.simulated and source == "host" and line.startswith("RR LINK "):
                mode = line[8:]
                if mode in COMMANDS["link"]:
                    self.link = mode
                    self.event("link", "Radio mode · " + mode)
                return
            if line.startswith(("RR OFFLINE", "RR SEND_ERROR", "RR AUTH ERROR")):
                self.event(source, line[:60])
                return
            for key, pattern in PATTERNS.items():
                if source != "host" and source != ("cab" if key == "sample" else key):
                    continue
                match = re.fullmatch(pattern, line)
                if not match:
                    continue
                fields = match.groups()
                if key == "decoder":
                    data = dict(inhibited=fields[0] == "1", trip=fields[1] == "1", demand=int(fields[2]))
                    if fields[3] is not None:
                        if source != "host" or not (self.roster or self.motion_settings) or abs(int(fields[3])) > 1000:
                            return
                        data["speed"] = int(fields[3])
                elif key == "cab":
                    data = dict(state=fields[0], offer=fields[1] == "1", demand=int(fields[2]))
                else:
                    data = dict(boot=fields[0], seq=fields[1], session=fields[2],
                                demand=int(fields[3]), motion=int(fields[4]), trip=fields[5] == "1")
                    if fields[6] is not None:
                        functions = int(fields[6])
                        if functions > 255 or (functions and not int(fields[2])):
                            return
                        data["functions"] = functions
                        if fields[7] and source == "host":
                            levels = [int(fields[7][i:i+3]) for i in range(0, 24, 3)]
                            if max(levels) > 100 or (any(levels) and not functions):
                                return
                            data["levels"] = levels
                if abs(data["demand"]) > 1000:
                    return
                if "speed" in data:
                    self.speeds.append((now, data["speed"]))
                previous = self.latest.get(key, (0, None))[1]
                if key == "sample":
                    order = (int(data["boot"]), int(data["seq"]))
                    if not all(order) or order <= self.watermark:
                        return
                    self.watermark = order
                    self.samples.append((now, data["demand"], data["boot"]))
                    if not previous or previous["boot"] != data["boot"]:
                        self.event("cab", "Verified telemetry · boot " + data["boot"])
                elif not previous or any(previous.get(k) != v for k, v in data.items() if k != "speed"):
                    percent = f"{data['demand'] / 10:g}%"
                    if key == "decoder":
                        label = "Fault tripped" if data["trip"] else (
                            "Inhibited" if data["inhibited"] else "Active")
                        self.event(key, f"{label} · demand {percent}")
                    else:
                        label = "Offer received" if data["offer"] else data["state"].capitalize()
                        if data["state"] == "accepted":
                            label += f" · acknowledged {percent}"
                        self.event(key, label)
                if key == "decoder" and self.journal and "speed" in data:
                    if data["speed"] and self.moving_since is None:
                        self.moving_since = now
                        self.event("decoder", "Motion started")
                    elif not data["speed"] and self.moving_since is not None:
                        self.event("decoder", f"Motion ended · {now - self.moving_since:.1f} s")
                        self.moving_since = None
                self.latest[key] = (now, data)
                return

    def snapshot(self, signed=False):
        with self.lock:
            now = time.monotonic()
            result = dict(simulated=self.simulated, online=self.link != "off", link=self.link, events=list(self.events),
                          history=[[round(now - t, 2), value, boot] for t, value, boot in self.samples
                                   if now - t <= 30])
            result["diagnostics"] = {k: v.copy() for k, v in self.diagnostics.items()}
            for key in PATTERNS:
                when, data = self.latest.get(key, (0, None))
                age = now - when
                result[key] = data if age < (2 if key == "sample" else 4) else None
                if key == "sample":
                    result["age"] = int(age * 1000) if result[key] else None
            if not signed and self.can_commission():
                result["commissioning"] = True
            if self.selection and not signed:
                result["fleet"] = self.selection.copy()
                if self.units:
                    result["consist"] = self.units
                if self.sync:
                    result["fleet"].update(sync=self.sync.status, unavailable=self.sync.blocked)
                if self.roster:
                    result["speeds"] = [[round(now - t, 2), speed] for t, speed in self.speeds if now - t <= 30]
                    result["fleet"]["names"] = [e["name"] for e in self.roster]
                    entry = self.roster[self.selection["slot"]]
                    result["fleet"].update(model=entry["model"], performance=entry["performance"],
                                           calibration=entry.get("calibration"))
                    result["profile"] = self.profile
            if self.control and not signed and result["cab"] and result["decoder"]:
                result["panelRevision"] = self.control["revision"]
                result["menu"] = self.menu
            if self.web_control and self.control and result["cab"] and result["decoder"]:
                result["control"] = self.control.copy()
                if self.handheld_revoked:
                    result["control"]["handheldRevoked"] = True
                result["control"]["profileId"] = self.profile_id
                result["control"]["outputMapping"] = True
                result["control"]["outputEffects"] = True
                result["control"]["motionProfile"] = True
                if self.peer_suffix:
                    result["control"]["decoderId"] = "D" + self.peer_suffix
                    result["control"]["handheldId"] = "T" + self.peer_suffix
                    result["control"]["gatewayId"] = "W" + self.peer_suffix
                if self.motion_settings:
                    result["control"]["speed"] = result["decoder"].get("speed")
                    if not signed:
                        result["performance"] = self.motion_settings["performance"]
                        result["calibration"] = self.motion_settings.get("calibration")
                        result["speeds"] = [[round(now - t, 2), speed] for t, speed in self.speeds if now - t <= 30]
                result["profile"] = self.profile
                if not signed:
                    for field in ("actor", "requester", "reserved"):
                        value = result["control"].get(field, "")
                        result["control"].pop(field, None)
                        if value and value != "none":
                            result["control"][field + "Label"] = ("Handheld" if value == "handheld"
                                                                   else "Browser " + value[:8])
            return result

    def apply_profile(self, data):
        # Called with writes and state locked. Only numbers and a digest reach stdin.
        key = data["profileId"]
        settings = data.get("settings")
        if settings is None:
            # Function-only servers use the original direct response.
            settings = dict(profile=data["profile"], performance=dict(
                maximum=100, acceleration=10, braking=20, momentum=False))
        if not isinstance(settings, dict) or settings.keys() - {"profile", "performance", "calibration"}:
            raise ValueError
        validate_performance(settings["performance"])
        if not re.fullmatch("[a-f0-9]{64}", key):
            raise ValueError
        args = self.roster_args(settings)
        self.pending_profile = (key, settings)
        line = f'effect-profile {self.control["revision"]} {key} {args}\n'.encode("ascii")
        if self.ports["host"].write(line) != len(line):
            raise OSError("short write")

    @staticmethod
    def profile_args(slots):
        if not isinstance(slots, list) or len(slots) != 8:
            raise ValueError
        durations = []
        channels = []
        effects = []
        used = set()
        for index, slot in enumerate(slots):
            ms = slot.get("pulseMs", 1000) if isinstance(slot, dict) else None
            if (type(ms) is not int or not 100 <= ms <= 5000 or
                    type(slot["pulse"]) is not bool or type(slot["enabled"]) is not bool or
                    not isinstance(slot["label"], str) or not 1 <= len(slot["label"].strip()) <= 24):
                raise ValueError
            channel = slot.get("output", index + 1)
            if type(channel) is not int or not 1 <= channel <= 8:
                raise ValueError
            mode = ("steady", "forward", "reverse", "flash", "alternate").index(slot.get("behavior", "steady"))
            brightness = slot.get("brightness", 100)
            interval = slot.get("intervalMs", 500)
            partner = slot.get("partner", 0)
            if (type(brightness) is not int or not 1 <= brightness <= 100 or
                    type(interval) is not int or not 100 <= interval <= 5000 or
                    type(partner) is not int or not 0 <= partner <= 8 or
                    (mode == 4) != bool(partner) or partner == channel):
                raise ValueError
            effects.extend(map(str, (mode, brightness, interval, partner)))
            if slot["enabled"]:
                if partner and partner in used:
                    raise ValueError
                if partner:
                    used.add(partner)
                if channel in used:
                    raise ValueError
                used.add(channel)
            channels.append(str(channel))
            durations.append(str(-1 if not slot["enabled"] else ms if slot["pulse"] else 0))
        return " ".join(durations + channels + effects)

    def remote(self, data, proof):
        if not self.web_control:
            raise ValueError
        actor, command = data["actor"], data["command"]
        if (not re.fullmatch("[a-f0-9]{64}", actor) or
                (command not in ("claim", "handoff", "keep", "stop", "profile", "request", "approve", "cancel", "decline") and not
                 re.fullmatch(r"fn [0-7] [01]", command) and not
                 (re.fullmatch(r"drive -?[0-9]{1,4}", command) and abs(int(command[6:])) <= 1000))):
            raise ValueError
        with self.writes:
            now = time.time_ns() // 1000000
            expires = data["expires"]
            self.used = {k: v for k, v in self.used.items() if v > now}
            if proof in self.used or not now < expires <= now + 1500:
                raise ValueError
            self.used[proof] = expires
            with self.lock:
                c = self.control
                if not c or (command != "stop" and data["revision"] != c["revision"]):
                    raise ValueError
                if self.handheld_revoked and (command == "handoff" or
                                              (command == "approve" and c["requester"] == "handheld")):
                    raise ValueError
                if command == "profile":
                    return self.apply_profile(data)
                self.check_limit(command)
                if command == "request":
                    if c["owner"] == "none" or c["actor"] == actor or c["requester"] or c["state"] != "accepted":
                        raise ValueError
                elif command == "cancel":
                    if c["requester"] != actor:
                        raise ValueError
                elif command == "claim":
                    if c["offered"] != "web" or c["reserved"] not in ("", actor):
                        raise ValueError
                elif command != "stop":
                    if c["actor"] != actor or c["state"] != "accepted":
                        raise ValueError
                    if command in ("approve", "decline") and not c["requester"]:
                        raise ValueError
                    if command == "handoff" and c["requester"]:
                        raise ValueError
                    if command in ("handoff", "approve") and c["demand"] != 0:
                        raise ValueError
                self.event("web", "Request · " + command)
                line = f'web {c["revision"]} {actor} {command}\n'.encode("ascii")
            if self.ports["host"].write(line) != len(line):
                raise OSError("short write")

    def virtual(self, data):
        """Local simulated panel. Never forward panel input to a serial port."""
        command = data["command"]
        if not self.simulated or not self.web_control:
            raise ValueError
        if command == "stop":
            return self.write("cab", "stop")
        revision = data["revision"]
        if (type(revision) is not int or not 1 <= revision < 10**18 or
                (command not in ("offer", "claim", "keep", "handoff", "request", "approve", "cancel", "decline")
                 and not re.fullmatch(r"fn [0-7] [01]|dial -?[0-9]{1,4} [01] [1-9][0-9]{0,3}", command))):
            raise ValueError
        with self.writes:
            with self.lock:
                if (self.handheld_revoked or not self.control or self.control["revision"] != revision
                        or not self.profile or self.profile_id != data["profileId"]):
                    raise ValueError
                if command.startswith("fn ") and not self.profile[int(command[3])]["enabled"]:
                    raise ValueError
                self.event("cab", "Virtual handheld · " + command)
                line = f"virtual {revision} {command}\n".encode("ascii")
            if self.ports["host"].write(line) != len(line):
                raise OSError("short write")

    def check_limit(self, command):
        if self.motion_settings and command.startswith("drive "):
            if abs(int(command[6:])) > self.motion_settings["performance"]["maximum"] * 10:
                raise ValueError

    def write(self, target, command, profile_id="", generation=None, revision=None):
        if target not in COMMANDS or (target in ("link", "bench") and not self.simulated):
            raise ValueError
        if self.handheld_revoked and ((target == "cab" and command != "stop") or
                                      (target == "decoder" and command == "offer")):
            raise ValueError
        decision = self.web_control and target == "cab" and command in ("request", "approve", "cancel", "decline")
        if decision:
            if type(revision) is not int or not 1 <= revision < 10**18:
                raise ValueError
        elif self.grouped and target == "link" and re.fullmatch(r"[0-3] (on|off|commands|replies|telemetry)", command):
            if int(command[0]) >= self.fleet:
                raise ValueError
        elif self.web_control and (target, command) in (("decoder", "web"), ("cab", "handoff")):
            pass
        elif self.simulated and target == "cab" and re.fullmatch(
                r"menu [0-9]{1,18} [0-9]{1,18} (select|scroll|back|close) -?([0-9]|[1-3][0-9]|40)", command):
            pass
        elif self.simulated and target == "cab" and re.fullmatch(
                r"turn [0-9]{1,18} [FR] -?([0-9]|[1-3][0-9]|40)", command):
            pass
        elif target == "cab" and re.fullmatch(r"fn [0-7] [01]", command):
            pass
        elif command not in COMMANDS[target] and not (
                target == "cab" and re.fullmatch(r"drive -?\d{1,4}", command)
                and abs(int(command[6:])) <= 1000):
            raise ValueError
        with self.writes:
            port = self.ports["host" if self.simulated else target]
            prefix = target + " " if self.simulated else ""
            with self.lock:
                if decision:
                    if not self.control or self.control["revision"] != revision:
                        raise ValueError
                    prefix = f"decision {revision} "
                if self.fleet > 1 or self.roster:
                    if self.sync and self.sync.blocked and (command in ("offer", "claim") or
                            (command.startswith("menu ") and " select " in command and
                             self.control and self.control["offered"] == "handheld")):
                        raise ValueError
                    if not self.selection or generation != self.selection["generation"]:
                        raise ValueError
                    if self.roster and command.startswith("drive "):
                        limit = self.roster[self.selection["slot"]]["performance"]["maximum"] * 10
                        if self.units:
                            limit = self.units["limit"]
                        if abs(int(command[6:])) > limit:
                            raise ValueError
                    prefix = str(self.selection["generation"]) + " " + prefix
                self.check_limit(command)
                line = (prefix + command + "\n").encode("ascii")
                if target == "cab" and command.startswith("fn ") and self.profile:
                    if profile_id != self.profile_id or not self.profile[int(command[3])]["enabled"]:
                        raise ValueError
                self.event(target, "Request · " + command)
            if port.write(line) != len(line):
                raise OSError("short write")

    def read(self, source, port):
        try:
            while not self.stopping.is_set():
                line = port.readline(256)
                if not line:
                    if self.simulated:
                        break
                    continue
                self.parse(source, line.decode("ascii", errors="replace").strip())
        except (OSError, ValueError):
            pass
        with self.lock:
            self.event(source, "Connection closed")
            for key in PATTERNS:
                if source == "host" or source == ("cab" if key == "sample" else key):
                    self.latest.pop(key, None)

    @classmethod
    def roster_args(cls, entry):
        p = entry["performance"]
        return (cls.profile_args(entry["profile"]) +
                f' {p["maximum"]} {p["acceleration"]} {p["braking"]} {int(p["momentum"])}'
                f' {int("consist" in entry)} {int(entry.get("reversed", False))} {entry.get("trim", 0)}'
                + " " + " ".join(map(str, calibration_values(entry))))

    def can_commission(self):
        return (self.simulated and not self.web_control and self.exe is not None and
                (self.selection is not None or (self.fleet == 1 and not self.roster)) and
                not self.pending_roster and not (self.sync and self.sync.blocked))

    def commission(self, slot, generation):
        with self.lock:
            if (not self.can_commission() or type(slot) is not int or not 0 <= slot < self.fleet or
                    generation != (self.selection or {}).get("generation")):
                raise ValueError
            entry = self.roster[slot] if self.roster else dict(
                name=f"Loco {slot + 1}", performance=dict(maximum=100, acceleration=10, braking=20, momentum=False),
                profile=[dict(label=f"F{i}", enabled=True, pulse=i == 2) for i in range(8)])
        if not self.check_lock.acquire(blocking=False):
            raise OSError
        try:
            run = subprocess.run([self.exe, "--commission", str(slot), self.roster_args(entry)],
                                 capture_output=True, text=True, check=True, timeout=5)
        finally:
            self.check_lock.release()
        checks = []
        for line in run.stdout.splitlines():
            identity, stage, passed, detail = line.split("\t")
            check = dict(id=identity, stage=stage, passed=passed == "1", detail=detail)
            if stage == "Speed calibration":
                demand = int(identity.split(".")[1])
                actual = int(detail)
                expected = expected_speed(entry, demand)
                check.update(expected=expected, actual=actual, passed=check["passed"] and actual == expected,
                             detail=f"{demand/10:g}% demand · expected {expected/10:g}% · observed {actual/10:g}%")
            checks.append(check)
        if not checks or len({c["id"] for c in checks}) != len(checks):
            raise OSError
        return dict(format="railruntime.simulated-commissioning.v2", locomotive=entry, slot=slot,
                    suite="host-2", wireVersion=1, simulatorId=self.simulator_id,
                    configurationId=configuration_digest(entry), simulated=True,
                    timestamp=time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()), checks=checks)

    def refresh(self, entries):
        profiles = " ".join(self.roster_args(e) for e in entries)
        with self.writes:
            with self.lock:
                if not self.selection or not self.control or self.pending_roster:
                    return False
                if self.control["owner"] != "none" or self.control["offered"] != "none":
                    return False
                self.refresh_done.clear()
                self.pending_roster = entries
                line = f'{self.selection["generation"]} refresh {self.control["revision"]} {profiles}\n'.encode("ascii")
            try:
                if self.ports["host"].write(line) != len(line):
                    return False
            except (OSError, ValueError):
                return False
        return self.refresh_done.wait(1) and self.roster == entries

    def pulse(self):
        while not self.stopping.wait(.1):
            with self.writes:
                try:
                    self.ports["host"].write(b"tick\n")
                    self.ports["host"].flush()
                except (OSError, ValueError):
                    return

    def start(self, stack, decoder, throttle):
        threads = []
        child = None

        def start_thread(target, *args):
            thread = threading.Thread(target=target, args=args, daemon=True)
            thread.start()
            threads.append(thread)

        def shutdown():
            self.stopping.set()
            if child is not None:
                child.terminate()
            for thread in threads:
                thread.join(timeout=1)

        if self.simulated:
            tmp = Path(stack.enter_context(tempfile.TemporaryDirectory()))
            exe = tmp / "bench"
            cpp = ROOT.parent / "cpp"
            subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-O2", "-I", cpp,
                            ROOT / "simulator.cpp", cpp / "wire.cpp", cpp / "control.cpp",
                            "-lcrypto", "-o", exe], check=True)
            self.simulator_id = sha256(exe.read_bytes()).hexdigest()
            self.exe = exe
            profiles = [self.roster_args(e) for e in self.roster or []]
            args = ["--peers", self.peer_suffix] if self.peer_suffix else [str(self.fleet), *profiles]
            child = stack.enter_context(subprocess.Popen([exe, *args], stdin=subprocess.PIPE,
                                                        stdout=subprocess.PIPE, bufsize=0))
            stack.callback(shutdown)
            self.ports["host"] = child.stdin
            start_thread(self.read, "host", child.stdout)
            start_thread(self.pulse)
            if self.sync:
                start_thread(self.sync.run, self)
        else:
            import serial
            for source, path in (("decoder", decoder), ("cab", throttle)):
                port = stack.enter_context(serial.Serial(path, 115200, timeout=.4, write_timeout=.4))
                self.ports[source] = port
            stack.callback(shutdown)
            for source, port in self.ports.items():
                start_thread(self.read, source, port)


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def respond(self, data, mime="application/json"):
        self.send_response(200)
        self.send_header("Content-Type", mime + "; charset=utf-8")
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Security-Policy", "default-src 'self'; frame-ancestors 'none'; base-uri 'none'; form-action 'none'")
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        if self.headers.get("Host") != self.server.host:
            return self.send_error(403)
        if self.path.startswith("/journal/") and getattr(self.server, "journal", None):
            challenge = self.headers.get("X-Rail-Challenge", "")
            match = re.fullmatch(r"/journal/([a-f0-9]{32}|-)/([0-9]{1,18})", self.path)
            if not match or not re.fullmatch("[a-f0-9]{32}", challenge):
                return self.send_error(400)
            key = self.server.monitor_key
            scope = (challenge + self.path).encode()
            proof = hmac.digest(key, b"read:" + scope, "sha256").hex()
            if not hmac.compare_digest(proof, self.headers.get("X-Rail-Read", "")):
                return self.send_error(403)
            try:
                data = json.dumps(self.server.journal.page(match[1], int(match[2]))).encode()
            except sqlite3.Error:
                return self.send_error(503)
            self.send_response(200)
            self.send_header("X-Rail-Proof", hmac.digest(key, b"page:" + scope + data, "sha256").hex())
            self.send_header("Content-Type", "application/json")
            self.send_header("Cache-Control", "no-store")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            return self.wfile.write(data)
        if self.path == "/observation" and self.server.monitor_key:
            challenge = self.headers.get("X-Rail-Challenge", "")
            if not re.fullmatch("[0-9a-f]{32}", challenge):
                return self.send_error(400)
            state = self.server.bench.snapshot(signed=True)
            observation = {key: state[key] for key in ("sample", "age", "diagnostics", "link")}
            observation.update(instance=self.server.instance, control=state.get("control"),
                               ready=bool(state["decoder"] and state["cab"]),
                               trip=bool(state["decoder"] and state["decoder"]["trip"]))
            if getattr(self.server, "journal", None):
                observation["journal"] = self.server.journal.stream
            data = json.dumps(observation).encode()
            proof = hmac.digest(self.server.monitor_key, challenge.encode() + data, "sha256")
            self.send_response(200)
            self.send_header("X-Rail-Proof", proof.hex())
            self.send_header("Content-Type", "application/json")
            self.send_header("Cache-Control", "no-store")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            return self.wfile.write(data)
        if self.path == "/state":
            state = self.server.bench.snapshot()
            if "control" in state:
                state["panelInstance"] = self.server.instance
            return self.respond(json.dumps(state).encode())
        files = {"/": ("index.html", "text/html"), "/bench.css": ("bench.css", "text/css"),
                 "/bench.js": ("bench.js", "text/javascript"),
                 "/icon.svg": ("icon.svg", "image/svg+xml")}
        if self.path not in files:
            return self.send_error(404)
        name, mime = files[self.path]
        self.respond((ROOT / name).read_bytes(), mime)

    def do_POST(self):
        if (self.path == "/control" and self.headers.get("Host") == self.server.host
                and self.server.bench.web_control and self.server.monitor_key):
            try:
                size = int(self.headers.get("Content-Length", "0"))
                if not 1 <= size <= 4096:
                    raise ValueError
                raw = self.rfile.read(size)
                proof = hmac.digest(self.server.monitor_key, b"control-v1:" + raw, "sha256").hex()
                if not hmac.compare_digest(proof, self.headers.get("X-Rail-Proof", "")):
                    return self.send_error(403)
                data = json.loads(raw)
                if data["instance"] != self.server.instance:
                    raise ValueError
                self.server.bench.remote(data, proof)
            except (ValueError, TypeError, KeyError):
                return self.send_error(409)
            except OSError:
                return self.send_error(503)
            return self.respond(b"{}")
        if (self.path not in ("/command", "/commission") or self.headers.get("Host") != self.server.host or
                self.headers.get("Origin") != "http://" + self.server.host or
                self.headers.get("Content-Type") != "application/json"):
            return self.send_error(403)
        try:
            size = int(self.headers.get("Content-Length", "0"))
            if not 1 <= size <= 256:
                raise ValueError
            data = json.loads(self.rfile.read(size))
            if self.path == "/commission":
                report = self.server.bench.commission(data["slot"], data.get("generation"))
                return self.respond(json.dumps(report).encode())
            if data["target"] == "virtual":
                if data["instance"] != self.server.instance:
                    raise ValueError
                self.server.bench.virtual(data)
                return self.respond(b"{}")
            self.server.bench.write(data["target"], data["command"], data.get("profileId", ""), data.get("generation"), data.get("revision"))
        except (KeyError, ValueError, TypeError):
            return self.send_error(400)
        except (OSError, subprocess.SubprocessError):
            return self.send_error(503)
        self.respond(b"{}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--decoder")
    parser.add_argument("--throttle")
    parser.add_argument("--port", type=int, default=8765)
    parser.add_argument("--no-browser", action="store_true")
    parser.add_argument("--handheld-access", choices=("revoke", "restore"),
                        help="change simulated handheld access at startup with --journal")
    parser.add_argument("--journal", type=Path, help="persistent local SQLite history for a web-enabled simulator")
    parser.add_argument("--web-control", action="store_true")
    parser.add_argument("--sync", metavar="ORIGIN", help="refresh exported slots from the server")
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--roster", type=Path, help="handheld.json exported from Devices")
    group.add_argument("--fleet", type=int, choices=range(1, 5), default=1,
                        help="number of paired locomotives in a standalone host simulation")
    args = parser.parse_args()
    try:
        roster = load_roster(args.roster) if args.roster else None
    except (OSError, ValueError, KeyError, TypeError, RecursionError):
        parser.error("Cannot read handheld roster. Export one to four locomotives from Devices.")
    sync = None
    token = os.environ.pop("RAILRUNTIME_HANDHELD_KEY", "")
    if args.sync is not None:
        if not roster:
            parser.error("--sync requires --roster")
        try:
            sync = RosterSync(args.sync, token, args.roster, roster)
            roster = sync.restore(roster)
        except ValueError:
            parser.error("Use HTTPS or loopback HTTP and set RAILRUNTIME_HANDHELD_KEY to 64 lowercase hex characters")
    if bool(args.decoder) != bool(args.throttle) or (args.decoder and args.decoder == args.throttle):
        parser.error("Specify two distinct serial ports or neither.")
    with ExitStack() as stack:
        server = stack.enter_context(ThreadingHTTPServer(
            ("127.0.0.1", args.port), Handler, bind_and_activate=False))
        server.server_bind()
        server.host = f"127.0.0.1:{server.server_port}"
        key = os.environ.pop("RAILRUNTIME_BENCH_KEY", "") if not args.decoder else ""
        if key and not re.fullmatch("[0-9a-f]{64}", key):
            parser.error("RAILRUNTIME_BENCH_KEY must contain 64 lowercase hex characters")
        if args.web_control and not key:
            parser.error("--web-control requires a keyed simulator without serial ports")
        if (args.fleet > 1 or roster) and (args.decoder or key or args.web_control):
            parser.error("Fleet simulation requires a standalone host without serial ports or server monitoring")
        server.monitor_key = bytes.fromhex(key)
        server.instance = secrets.token_hex(16)
        server.bench = Bench(not args.decoder, args.web_control, args.fleet, roster, sync)
        if args.web_control:
            server.bench.peer_suffix = sha256(server.monitor_key).hexdigest()[:11]
        if args.handheld_access and not args.journal:
            parser.error("--handheld-access requires --journal")
        if args.journal:
            if not args.web_control:
                parser.error("--journal requires --web-control")
            try:
                server.journal = Journal(args.journal, sha256(server.monitor_key).hexdigest(), args.handheld_access)
            except (ValueError, sqlite3.Error) as err:
                parser.error(str(err))
            server.journal.start(stack)
            server.bench.journal = server.journal
            server.bench.handheld_revoked = server.journal.handheld_revoked
            server.journal.record("", "Simulator started")
        server.bench.start(stack, args.decoder, args.throttle)
        server.server_activate()
        url = "http://" + server.host
        print("RailRuntime bench", url, flush=True)
        if not args.no_browser:
            webbrowser.open(url)
        server.serve_forever()


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass
