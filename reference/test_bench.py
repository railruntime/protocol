# SPDX-License-Identifier: GPL-3.0-only
from contextlib import ExitStack
from io import BytesIO
from http.client import HTTPConnection
from http.server import ThreadingHTTPServer
import hmac
import json
import threading
import time
import unittest
from unittest.mock import patch

from bench.app import Journal, expected_speed, Bench, Handler, load_roster, RosterSync, parse_roster
from pathlib import Path
from tempfile import TemporaryDirectory


class Desktop(unittest.TestCase):
    def test_virtual_handheld_guard(self):
        bench = Bench(True, True)
        port = BytesIO()
        bench.ports["host"] = port
        bench.profile = [{"enabled": False}]
        bench.profile_id = "p"
        bench.control = {"revision": 3}
        frame = dict(revision=3, profileId="p", command="dial 50 0 500")
        for change in (dict(revision=2), dict(profileId="q"), dict(command="fn 0 1"),
                       dict(command="claim\ncab keep"), dict(command="drive 500")):
            with self.assertRaises(ValueError):
                bench.virtual(frame | change)
        bench.virtual(frame)
        self.assertEqual(port.getvalue(), b"virtual 3 dial 50 0 500\n")
        bench.handheld_revoked = True
        with self.assertRaises(ValueError):
            bench.virtual(frame)
        bench.virtual(dict(command="stop"))
        self.assertTrue(port.getvalue().endswith(b"cab stop\n"))
        for target in (Bench(True), Bench(False)):
            with self.assertRaises(ValueError):
                target.virtual(frame)

    def test_journal_restart_and_identity(self):
        with TemporaryDirectory() as folder:
            path = Path(folder) / "events.db"
            journal = Journal(path, "a")
            with ExitStack() as stack:
                journal.start(stack)
                for i in range(36):
                    journal.record("p", str(i))
            resumed = Journal(path, "a")
            self.assertEqual(resumed.stream, journal.stream)
            first = resumed.page(journal.stream, 0)["events"]
            self.assertEqual(len(first), 32)
            self.assertEqual(first[0]["message"], "0")
            second = resumed.page(journal.stream, first[-1]["seq"])["events"]
            self.assertEqual([e["message"] for e in second], ["32", "33", "34", "35"])
            self.assertEqual(resumed.page(journal.stream, 36)["events"], [])
            with self.assertRaises(ValueError):
                Journal(path, "other")

    def test_monitor_endpoint(self):
        with ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:
            server.host = f"127.0.0.1:{server.server_port}"
            server.instance = "1" * 32
            server.bench = Bench(True)
            server.monitor_key = b""
            thread = threading.Thread(target=server.serve_forever, daemon=True)
            thread.start()
            try:
                nonce = "d" * 32
                def fetch(challenge):
                    conn = HTTPConnection(server.host, timeout=2)
                    try:
                        conn.request("GET", "/observation", headers={"X-Rail-Challenge": challenge})
                        response = conn.getresponse()
                        return response.status, response.getheader("X-Rail-Proof"), response.read()
                    finally:
                        conn.close()
                self.assertEqual(fetch(nonce)[0], 404)
                server.monitor_key = b"x" * 32
                self.assertEqual(fetch("bad")[0], 400)
                code, proof, body = fetch(nonce)
                self.assertEqual(code, 200)
                expected = hmac.digest(server.monitor_key, nonce.encode() + body, "sha256")
                self.assertEqual(proof, expected.hex())
                observation = json.loads(body)
                self.assertNotIn("events", observation)
                def post(data, proof):
                    conn = HTTPConnection(server.host, timeout=2)
                    try:
                        conn.request("POST", "/control", data, {"X-Rail-Proof": proof})
                        return conn.getresponse().status
                    finally:
                        conn.close()
                payload = json.dumps(dict(command="claim", actor="f"*64, revision=9,
                                          instance=server.instance, expires=int(time.time()*1000)+1000)).encode()
                proof = hmac.digest(server.monitor_key, b"control-v1:" + payload, "sha256").hex()
                self.assertEqual(post(payload, proof), 403)
                server.bench = Bench(True, True)
                server.bench.ports["host"] = BytesIO()
                server.bench.parse("host", "RR CONTROL 9 none web inhibited 0")
                self.assertEqual(post(payload, "bad"), 403)
                self.assertEqual(post(payload, proof), 200)
                self.assertEqual(post(payload, proof), 409)
                self.assertEqual(observation["instance"], server.instance)
            finally:
                server.shutdown()
                thread.join()

    def test_simulated_levels(self):
        b = Bench(True, True)
        line = "RR TEL boot=2 seq=40 session=1 demand=0 motion=0 trip=0 functions=1 levels="
        b.parse("host", line + "101" + "000" * 7)
        self.assertIsNone(b.snapshot()["sample"])
        b.parse("host", line + "000065" + "000" * 6)
        self.assertEqual(b.snapshot()["sample"]["levels"], [0, 65, 0, 0, 0, 0, 0, 0])
        b.parse("host", line.replace("seq=40", "seq=41") + "000" * 8)
        self.assertEqual(b.snapshot()["sample"]["functions"], 1)
        self.assertEqual(b.snapshot()["sample"]["levels"], [0] * 8)

    def test_source_and_expiry(self):
        b = Bench(False)
        line = "RR TEL boot=2 seq=40 session=1 demand=-500 motion=2 trip=0"
        with patch("bench.app.time.monotonic") as now:
            now.return_value = 1
            b.parse("decoder", line)
            self.assertIsNone(b.snapshot()["sample"])
            b.parse("cab", line)
            self.assertEqual(b.snapshot()["sample"]["demand"], -500)
            now.return_value = 2
            b.parse("cab", line.replace("seq=40", "seq=39"))
            self.assertEqual(b.snapshot()["age"], 1000)
            now.return_value = 3
            self.assertIsNone(b.snapshot()["sample"])
            b.parse("cab", "RR TEL unknown")
            b.parse("cab", line)
            self.assertIsNone(b.snapshot()["sample"])
            b.parse("cab", line.replace("boot=2 seq=40", "boot=3 seq=1"))
            self.assertEqual(b.snapshot()["sample"]["seq"], "1")
            b.parse("cab", line)
            self.assertEqual(b.snapshot()["sample"]["boot"], "3")

    def test_command_allowlist_and_routing(self):
        b = Bench(False)
        b.ports = {"cab": BytesIO(), "decoder": BytesIO()}
        for target, line in [("cab", "offer"), ("cab", "turn 1 F 1"), ("cab", "menu 1 1 select 0"), ("decoder", "claim"), ("link", "off"),
                             ("link", "replies"),
                             ("cab", "drive 1001"), ("cab", "drive 1\nstop"),
                             ("decoder", "RR DROP ABCDEFGHIJKL")]:
            with self.assertRaises(ValueError):
                b.write(target, line)
        b.write("cab", "drive -400")
        b.write("decoder", "stop")
        self.assertEqual(b.ports["cab"].getvalue(), b"drive -400\n")
        self.assertEqual(b.ports["decoder"].getvalue(), b"stop\n")

    def test_profile_confirmation(self):
        bench = Bench(True, True)
        bench.ports["host"] = BytesIO()
        bench.parse("host", "RR CONTROL 4 none none inhibited 0")
        key = "a" * 64
        slots = [dict(label=f"Lamp {i}", pulse=i == 1, pulseMs=750, enabled=i != 2)
                 for i in range(8)]
        data = dict(profile=slots, profileId=key, command="profile", actor=key,
                    revision=4, expires=int(time.time()*1000)+1000)
        slots[0].update(behavior="alternate", partner=1, output=3, brightness=60, intervalMs=350)
        for change in (dict(partner=2), dict(partner=3), dict(intervalMs=99), dict(brightness=101), dict(behavior="bad")):
            with self.assertRaises(ValueError):
                bench.apply_profile(data | {"profile": [slots[0] | change, *slots[1:]]})
        for invalid in (True, 0, 9, 2):
            with self.assertRaises(ValueError):
                bench.apply_profile(data | {"profile": [slots[0] | {"output": invalid}, *slots[1:]]})
        bench.remote(data, "proof")
        self.assertIn(b" 0 750 -1 0 0 0 0 0 3 2 3 4 5 6 7 8", bench.ports["host"].getvalue())
        self.assertIn(b" 4 60 350 1 ", bench.ports["host"].getvalue())
        self.assertIsNone(bench.profile)
        bench.parse("host", "RR PROFILE " + key)
        self.assertEqual(bench.profile, slots)
        with self.assertRaises(ValueError):
            bench.write("cab", "fn 2 1", key)
        with self.assertRaises(ValueError):
            bench.write("cab", "fn 0 1", "stale")
        bench.write("cab", "fn 0 1", key)
        with self.assertRaises(ValueError):
            bench.remote(data | {"profile": slots[:7]}, "bad")

    def test_motion_profile_confirmation(self):
        b = Bench(True, True)
        b.ports["host"] = BytesIO()
        b.parse("host", "RR CONTROL 4 none none inhibited 0")
        key = "b" * 64
        cfg = dict(profile=[dict(label="Light", enabled=True, pulse=False)] * 8,
                   performance=dict(maximum=40, momentum=True, acceleration=6, braking=12),
                   calibration=dict(curve=[18, 50, 75, 100], minimum=6, forward=0, reverse=-10))
        data = dict(settings=cfg, profileId=key, command="profile", actor=key,
                    revision=4, expires=int(time.time()*1000)+1000)
        for bad in (dict(performance=cfg["performance"] | dict(maximum=0)),
                    dict(calibration=cfg["calibration"] | dict(reverse=-21)),
                    dict(trim=10)):
            with self.assertRaises(ValueError):
                b.apply_profile(data | dict(settings=cfg | bad))
        self.assertEqual(b.ports["host"].getvalue(), b"")
        b.remote(data, "profile")
        self.assertIsNone(b.motion_settings)
        b.parse("host", "RR PROFILE " + key)
        self.assertEqual(b.motion_settings, cfg)
        b.write("cab", "drive -400")
        with self.assertRaises(ValueError):
            b.write("cab", "drive -401")
        with self.assertRaises(ValueError):
            b.remote(data | dict(command="drive 401"), "over")
        b.write("cab", "stop")

    def test_revoked_handheld(self):
        with TemporaryDirectory() as folder:
            path = Path(folder) / "policy.db"
            Journal(path, "device", "revoke")
            b = Bench(True, True)
            b.handheld_revoked = Journal(path, "device").handheld_revoked
            b.ports["host"] = BytesIO()
            for target, command in (("decoder", "offer"), ("cab", "request"), ("cab", "claim"),
                                    ("cab", "menu 1 1 select 0"), ("cab", "drive 1")):
                with self.assertRaises(ValueError):
                    b.write(target, command, revision=1)
            b.write("cab", "stop")
            b.write("decoder", "stop")
            b.write("decoder", "web")
            actor = "a"*64
            b.parse("host", f"RR CONTROL 8 {actor} none accepted 0 none none")
            with self.assertRaises(ValueError):
                b.remote(dict(actor=actor, revision=8, command="handoff", expires=int(time.time()*1000)+900), "proof")
            Journal(path, "device", "restore")
            b.handheld_revoked = Journal(path, "device").handheld_revoked
            b.write("decoder", "offer")

    def test_signed_control_gate(self):
        b = Bench(True, True)
        b.ports["host"] = BytesIO()
        actor = "a" * 64
        b.parse("host", "RR CONTROL 8 none web inhibited 0")
        req = dict(revision=8, actor=actor, command="claim", expires=int(time.time()*1000)+900)
        b.remote(req, "proof")
        self.assertEqual(b.ports["host"].getvalue(), f"web 8 {actor} claim\n".encode())
        with self.assertRaises(ValueError):
            b.remote(req, "proof")
        b.parse("host", f"RR CONTROL 9 {actor} none accepted 350")
        req.update(revision=9, command="drive 400")
        for change in [dict(revision=8), dict(actor="b"*64), dict(command="handoff"),
                       dict(command="drive 42\nstop"), dict(expires=1), dict(command="drive 1001")]:
            with self.assertRaises(ValueError):
                b.remote(req | change, str(change))
        for bench in [Bench(False, True), Bench(True)]:
            with self.assertRaises(ValueError):
                bench.remote(req, "test")
            with self.assertRaises(ValueError):
                bench.write("decoder", "web")

    def test_handheld_transfer_revision_and_privacy(self):
        b = Bench(True, True)
        b.ports["host"] = BytesIO()
        actor = "a" * 64
        for key in ("cab", "decoder"):
            b.latest[key] = time.monotonic(), {"boot": 1}
        b.parse("host", f"RR CONTROL 8 handheld none accepted 0 {actor} none")
        public = b.snapshot()["control"]
        self.assertNotIn("requester", public)
        self.assertEqual(public["requesterLabel"], "Browser aaaaaaaa")
        self.assertEqual(b.snapshot(signed=True)["control"]["requester"], actor)
        with self.assertRaises(ValueError):
            b.write("cab", "approve", revision=7)
        b.write("cab", "approve", revision=8)
        self.assertEqual(b.ports["host"].getvalue(), b"decision 8 approve\n")

    def test_usb_diagnostics(self):
        b = Bench(False)
        with self.assertRaises(ValueError):
            b.write("bench", "storage")
        b.parse("decoder", "RR BOOT decoder 9")
        report = "RR DIAG decoder tx=12 rx=8 rejected=2 watchdog=1 dropped=4"
        b.parse("cab", report)
        self.assertEqual(b.snapshot()["diagnostics"]["decoder"], {"cause": "Brownout"})
        b.parse("decoder", report)
        b.parse("decoder", report)
        state = b.snapshot()
        self.assertEqual(state["diagnostics"]["decoder"], dict(
            cause="Brownout", tx=12, rx=8, rejected=2, watchdog=1))
        self.assertEqual(sum("Watchdog stops" in e[2] for e in state["events"]), 1)
        b.parse("decoder", "RR SIM inhibited=0 trip=0 demand=300")
        b.parse("decoder", "RR STORAGE_ERROR")
        self.assertIsNone(b.snapshot()["decoder"])
        self.assertTrue(b.snapshot()["diagnostics"]["decoder"]["storageError"])
        b.parse("decoder", "RR BOOT decoder 1")
        self.assertEqual(b.snapshot()["diagnostics"]["decoder"], {"cause": "Power on"})

    def test_roster_file(self):
        with TemporaryDirectory() as tmp:
            path = Path(tmp) / "fleet.json"
            entries = [dict(id=str(i), reportingMark="PRR", roadNumber=str(i), classification="GP7",
                            performance=dict(maximum=50, acceleration=8, braking=12, momentum=True),
                            profile=[dict(label="Lamp", enabled=True, pulse=False)] * 8) for i in range(2)]
            def load():
                path.write_text(json.dumps(dict(format="railruntime.handheld.v1", locomotives=entries)))
                return load_roster(path)
            self.assertEqual(load()[1]["name"], "PRR 1")
            calibration = dict(curve=[20, 45, 70, 100], minimum=4, forward=2, reverse=-5)
            entries[1]["calibration"] = calibration
            self.assertEqual(load()[1]["calibration"], calibration)
            for invalid in (dict(minimum=26), dict(forward=-21), dict(reverse=True),
                            dict(curve=[20, 40, 38, 100]), dict(curve=[0, 50, 75, 100])):
                entries[1]["calibration"] = calibration | invalid
                with self.assertRaises(ValueError):
                    load()
            del entries[1]["calibration"]
            entries[1]["id"] = "0"
            with self.assertRaises(ValueError):
                load()
            entries[1]["id"] = "1"
            entries[1]["performance"]["maximum"] = 101
            with self.assertRaises(ValueError):
                load()
            entries[1]["performance"]["maximum"] = 50
            entries[0]["profile"].pop()
            with self.assertRaises(ValueError):
                load()

    def test_roster_sync(self):
        with TemporaryDirectory() as tmp:
            path = Path(tmp) / "fleet.json"
            entries = [dict(id=str(i), reportingMark="PRR", roadNumber=str(i), classification="GP7",
                            performance=dict(maximum=50, acceleration=8, braking=12, momentum=True),
                            profile=[dict(label="Lamp", enabled=True, pulse=False)] * 8) for i in range(2)]

            def encode(items):
                return json.dumps(dict(format="railruntime.handheld.v1", locomotives=items)).encode()

            seed = parse_roster(encode(entries))
            token = "a" * 64
            for origin in ("http://rail.local", "https://user@server", "https://example.org/path"):
                with self.assertRaises(ValueError):
                    RosterSync(origin, token, path, seed)
            sync = RosterSync("http://127.0.0.1:8080", token, path, seed)
            b = Bench(True, roster=seed, sync=sync)
            b.parse("host", "RR FLEET 1 0 0 0")
            with patch("bench.app.HTTPConnection") as http:
                conn = http.return_value
                response = conn.getresponse.return_value
                response.status = 200
                response.read.return_value = encode(entries)
                sync.poll(b)
                conn.request.assert_called_once_with("GET", "/api/handheld-fleet?id=0&id=1",
                                                     headers={"Authorization": "Bearer " + token})
                self.assertNotIn(token, sync.path.read_text())
                entries[1]["roadNumber"] = "080"
                response.read.return_value = encode(entries[::-1])
                sync.poll(b)
                self.assertIn("Invalid update", sync.status)
                self.assertEqual(sync.restore(seed), seed)
                response.read.return_value = encode(entries)
                sync.poll(b)
                self.assertIn("waiting", sync.status)
                self.assertEqual(sync.restore(seed), seed)
                b.roster = parse_roster(encode(entries))
                sync.poll(b)
                conn.request.side_effect = TimeoutError
                sync.poll(b)
                self.assertIn("Offline", sync.status)
                self.assertEqual(sync.restore(seed)[1]["name"], "PRR 080")
                conn.request.side_effect = None
                response.status = 409
                sync.poll(b)
                with self.assertRaises(ValueError):
                    b.ports["host"] = BytesIO()
                    b.write("decoder", "offer", generation=1)
                b.write("decoder", "stop", generation=1)
                self.assertTrue(sync.blocked)
                restarted = RosterSync("http://127.0.0.1:8080", token, path, seed)
                self.assertEqual(restarted.restore(seed)[1]["name"], "PRR 080")
                self.assertTrue(restarted.blocked)
                response.status = 200
                sync.poll(b)
                self.assertFalse(sync.blocked)
                sync.path.write_bytes(b"{")
                self.assertEqual(sync.restore(seed), seed)

    def test_consist_snapshot(self):
        entries = [dict(id=str(i), reportingMark="RR", roadNumber=str(i), classification="GP7",
                        performance=dict(maximum=60, acceleration=8, braking=12, momentum=False),
                        profile=[dict(label="Lamp", enabled=True, pulse=False)] * 8) for i in range(2)]
        entries[1].update(reversed=True, trim=-10)
        doc = dict(format="railruntime.consist.v1", consist=dict(id="train", name="Local"), locomotives=entries)
        roster = parse_roster(json.dumps(doc).encode())
        sync = RosterSync("https://rail.example", "a" * 64, Path("test.json"), roster)
        self.assertIn("&consist=train", sync.route)
        with self.assertRaises(ValueError):
            sync.check(json.dumps(dict(doc, format="railruntime.handheld.v1")).encode())
        entries[1]["trim"] = 21
        with self.assertRaises(ValueError):
            parse_roster(json.dumps(doc).encode())
        b = Bench(True, roster=roster)
        b.parse("host", "RR FLEET 1 0 0 0")
        b.parse("host", "RR GROUP 100 600 100,100,0,0,1 -90,-90,0,2,1")
        trailing = b.snapshot()["consist"]["members"][1]
        self.assertEqual((trailing["speed"], trailing["trim"], trailing["link"]), (-90, -10, "commands"))
        b.ports["host"] = BytesIO()
        with self.assertRaises(ValueError):
            b.write("link", "2 off", generation=1)
        b.write("link", "1 off", generation=1)
        self.assertEqual(b.ports["host"].getvalue(), b"1 link 1 off\n")

    def test_fleet(self):
        with self.assertRaises(ValueError):
            Bench(False, fleet=2)
        with self.assertRaises(ValueError):
            Bench(True, web_control=True, fleet=2)
        roster = [dict(name=f"RR {i}", model="GP7", performance=dict(maximum=50 + i, acceleration=10, braking=20, momentum=i == 1),
                       profile=[dict(label=f"Lamp {i}", enabled=j == 0, output=i + 1, pulse=False)
                                for j in range(8)]) for i in range(3)]
        b = Bench(True, roster=roster)

        def wait(check):
            deadline = time.monotonic() + 3
            while time.monotonic() < deadline:
                s = b.snapshot()
                if s.get("menu") and check(s):
                    return s
                time.sleep(.02)
            self.fail(str(b.snapshot()))

        def send(target, command):
            b.write(target, command, generation=b.snapshot()["fleet"]["generation"])

        def key(action="select", delta=0):
            s = b.snapshot()
            rev = s["menu"]["revision"]
            send("cab", f'menu {s["panelRevision"]} {rev} {action} {delta}')
            return wait(lambda s: s["menu"]["revision"] > rev)

        def claim():
            send("decoder", "offer")
            wait(lambda s: s["cab"]["offer"])
            self.assertEqual(key()["cab"]["state"], "accepted")

        with ExitStack() as stack:
            b.start(stack, None, None)
            first = wait(lambda s: True)["fleet"]["generation"]
            report = b.commission(1, first)
            self.assertEqual(report["locomotive"], roster[1])
            self.assertEqual([c for c in report["checks"] if not c["passed"]], [])
            self.assertEqual(b.snapshot()["fleet"]["slot"], 0)
            with self.assertRaises(ValueError):
                b.commission(1, first + 1)
            changed = json.loads(json.dumps(roster))
            changed[2]["profile"][0]["label"] = "Marker"
            send("decoder", "trip")
            wait(lambda s: s["decoder"]["trip"])
            self.assertFalse(b.refresh(changed))
            send("decoder", "clear")
            wait(lambda s: not s["decoder"]["trip"])
            self.assertTrue(b.refresh(changed))
            self.assertEqual(b.roster, changed)
            wait(lambda s: s["fleet"]["generation"] > first)
            key()
            key()
            claim()
            send("cab", "fn 0 1")
            wait(lambda s: s["sample"] and s["sample"]["levels"][0] == 100)
            self.assertFalse(b.refresh(roster))
            send("cab", "drive 300")
            wait(lambda s: s["cab"]["demand"] == 300)
            self.assertFalse(b.refresh(roster))
            key()
            key()
            self.assertEqual(key()["decoder"]["demand"], 300)
            key("scroll", 1)
            self.assertEqual(key()["fleet"]["slot"], 0)
            send("cab", "drive 0")
            wait(lambda s: s["cab"]["demand"] == 0)
            key("scroll", -1)
            self.assertTrue(key()["decoder"]["inhibited"])
            key("scroll", 1)
            second = key()
            self.assertEqual(second["fleet"]["slot"], 1)
            self.assertIsNone(second["sample"])
            self.assertFalse(second["cab"]["offer"])
            with self.assertRaises(ValueError):
                b.write("cab", "drive 100", generation=first)
            claim()
            self.assertEqual(second["profile"][0]["label"], "Lamp 1")
            self.assertEqual(second["fleet"]["performance"]["maximum"], 51)
            send("cab", "fn 0 1")
            wait(lambda s: s["sample"] and s["sample"]["levels"][:2] == [0, 100])
            with self.assertRaises(ValueError):
                send("cab", "drive 520")
            send("cab", "drive 510")
            ramp = wait(lambda s: 0 < s["decoder"]["speed"] < 510)
            self.assertEqual(ramp["decoder"]["demand"], 510)
            self.assertTrue(ramp["speeds"])
            send("cab", "drive 0")
            wait(lambda s: s["decoder"]["speed"] == s["cab"]["demand"] == 0)
            send("link", "replies")
            wait(lambda s: s["link"] == "replies")
            key()
            key()
            self.assertTrue(key()["fleet"]["blocked"])
            send("decoder", "offer")
            self.assertFalse(key("scroll", 0)["cab"]["offer"])
            key("scroll", -1)
            self.assertEqual(key()["fleet"]["slot"], 1)
            send("decoder", "stop")
            wait(lambda s: not s["fleet"]["blocked"])
            key()
            key()
            key("scroll", -1)
            home = key()
            self.assertEqual(home["fleet"]["slot"], 0)
            self.assertEqual(home["link"], "on")
            self.assertTrue(home["decoder"]["inhibited"])
            claim()

    def test_speed_reference(self):
        entry = dict(performance=dict(maximum=65),
                     calibration=dict(curve=[18, 50, 75, 100], minimum=6, forward=0, reverse=-10))
        for demand, speed in [(0, 0), (10, 60), (250, 180), (-250, -162),
                              (375, 340), (-375, -306), (650, 650), (-650, -585)]:
            self.assertEqual(expected_speed(entry, demand), speed)
        entry["calibration"].update(reverse=-5, curve=[25, 50, 75, 100])
        self.assertEqual(expected_speed(entry, -250), -238)

    def test_single_commission(self):
        loco = dict(id="test", reportingMark="RR", roadNumber="10", classification="Switcher",
                    performance=dict(maximum=25, acceleration=1, braking=1, momentum=True),
                    calibration=dict(curve=[18, 50, 75, 100], minimum=6, forward=0, reverse=-10),
                    profile=[dict(label="Light", enabled=True, pulse=i == 2,
                                  behavior="reverse" if i == 0 else "steady") for i in range(8)])
        data = dict(format="railruntime.handheld.v1", locomotives=[loco])
        b = Bench(True, roster=parse_roster(json.dumps(data)))
        with self.assertRaises(ValueError):
            parse_roster(json.dumps(data | dict(format="railruntime.consist.v1", consist=dict(id="x", name="X"))))
        with ExitStack() as stack:
            b.start(stack, None, None)
            deadline = time.monotonic() + 3
            while not b.snapshot().get("commissioning") and time.monotonic() < deadline:
                time.sleep(.02)
            generation = b.snapshot()["fleet"]["generation"]
            report = b.commission(0, generation)
            self.assertEqual(report["suite"], "host-2")
            self.assertEqual(len(report["simulatorId"]), 64)
            checks = report["checks"]
            self.assertEqual(len(set(c["id"] for c in checks)), len(checks))
            with patch("bench.app.expected_speed", return_value=1):
                failed = b.commission(0, generation)["checks"]
                self.assertEqual(len([c for c in failed if not c["passed"]]), 4)
            self.assertEqual([c for c in checks if not c["passed"]], [])
            speeds = [c["detail"] for c in checks if c["stage"] == "Speed calibration"]
            self.assertEqual(len(speeds), 4)
            self.assertIn("-16.2%", speeds[-1])
            self.assertTrue(b.snapshot()["decoder"]["inhibited"])

    def test_commission_gate(self):
        for bench in (Bench(False), Bench(True, True)):
            with self.assertRaises(ValueError):
                bench.commission(0, None)

    def test_real_simulator(self):
        b = Bench(True)

        def wait_for(check):
            deadline = time.monotonic() + 3
            while time.monotonic() < deadline:
                if check(b.snapshot()):
                    return
                time.sleep(.02)
            self.fail(str(b.snapshot()))

        with ExitStack() as stack:
            b.start(stack, None, None)
            wait_for(lambda s: s["decoder"] and s["decoder"]["inhibited"])
            checks = b.commission(0, None)["checks"]
            self.assertEqual(len(checks), 24)
            self.assertEqual([c for c in checks if not c["passed"]], [])
            b.write("decoder", "offer")
            wait_for(lambda s: s["cab"]["offer"])
            b.write("cab", "claim")
            wait_for(lambda s: s["cab"]["state"] == "accepted")
            wait_for(lambda s: s.get("menu"))
            state = b.snapshot()
            b.write("cab", f'menu {state["panelRevision"]} {state["menu"]["revision"]} select 0')
            wait_for(lambda s: s["menu"]["page"] == 1)
            state = b.snapshot()
            b.write("cab", f'menu {state["panelRevision"]} {state["menu"]["revision"]} back 0')
            wait_for(lambda s: s["menu"]["page"] == 0)
            self.assertNotIn("menu", b.snapshot(signed=True))
            revision = b.snapshot()["panelRevision"]
            self.assertNotIn("control", b.snapshot())
            self.assertNotIn("panelRevision", b.snapshot(signed=True))
            for bad in ("turn 1 R 41", "turn 1 F 2\nstop", "turn 1 W 0"):
                with self.assertRaises(ValueError):
                    b.write("cab", bad)
            b.write("cab", f"turn {revision} F 4")
            wait_for(lambda s: s["decoder"]["demand"] == 100)
            b.write("cab", "drive 300")
            wait_for(lambda s: s["sample"] and s["sample"]["demand"] == 300)
            b.write("link", "telemetry")
            wait_for(lambda s: s["link"] == "telemetry" and s["sample"] is None)
            self.assertEqual(b.snapshot()["decoder"]["demand"], 300)
            b.write("link", "replies")
            b.write("cab", "drive 500")
            wait_for(lambda s: s["sample"] and s["sample"]["demand"] == 500
                     and s["cab"]["state"] == "uncertain")
            b.write("link", "commands")
            b.write("cab", "stop")
            wait_for(lambda s: s["link"] == "commands")
            b.write("link", "off")
            b.write("cab", "stop")
            wait_for(lambda s: not s["online"] and s["cab"]["state"] == "uncertain")
            self.assertEqual(b.snapshot()["decoder"]["demand"], 500)
            b.write("decoder", "stop")
            b.write("link", "on")
            wait_for(lambda s: s["sample"] and s["sample"]["session"] == "0")
            self.assertGreater(b.snapshot()["diagnostics"]["cab"]["dropped"], 0)
            b.write("bench", "storage")
            wait_for(lambda s: s["diagnostics"]["decoder"].get("storageError"))
            for key in ("sample", "decoder", "cab"):
                self.assertIsNone(b.snapshot()[key])
            b.write("bench", "restart")
            wait_for(lambda s: s["decoder"] and s["decoder"]["inhibited"]
                     and s["diagnostics"]["cab"].get("tx") == 0)
            self.assertIsNone(b.snapshot()["sample"])
            self.assertEqual(b.snapshot()["diagnostics"]["decoder"]["cause"], "Bench restart")
