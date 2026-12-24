# SPDX-License-Identifier: GPL-3.0-only
"""Local USB provisioning for the isolated pairing diagnostic."""
import argparse
import json
from pathlib import Path
from dataclasses import dataclass
import re
import secrets
import sys
import time


@dataclass(frozen=True)
class Device:
    role: str
    identity: str
    address: str
    peer: str
    verified: bool


def parse(line):
    match = re.fullmatch(rb"RR INFO ([12]) ([A-Z2-7]{12}) ([a-f0-9]{12}) (-|[A-Z2-7]{12}) ([01])",
                         line.strip())
    if match:
        role, identity, address, peer, verified = [v.decode() for v in match.groups()]
        if address == "0" * 12 or int(address[:2], 16) & 1:
            raise ValueError("Invalid station address")
        return Device("decoder" if role == "1" else "throttle", identity,
                      address, peer, verified == "1")
    return None


def send(port, line):
    # Pace writes for the small polling console. Never print command payloads.
    for start in range(0, len(line), 16):
        chunk = line[start:start + 16]
        if port.write(chunk) != len(chunk):
            raise RuntimeError("Short serial write. Inspect the device before retrying.")
        time.sleep(0.025)
    if port.write(b"\n") != 1:
        raise RuntimeError("Incomplete serial command. Inspect the device before retrying.")
    port.flush()


def query(port):
    port.reset_input_buffer()
    send(port, b"RR INFO")
    limit = time.monotonic() + 1
    while time.monotonic() < limit:
        device = parse(port.readline())
        if device:
            return device
    raise RuntimeError("No identity response. Check the pairing image and console.")


def change(port, line):
    port.reset_input_buffer()
    send(port, line)
    limit = time.monotonic() + 4
    while time.monotonic() < limit:
        response = port.readline().strip()
        if response == b"RR SAVED":
            return
        if response in (b"RR STORAGE_ERROR", b"RR REJECTED"):
            raise RuntimeError("Device could not save the requested change.")
    raise RuntimeError("Write unconfirmed. Inspect both devices before retrying.")


def confirm(prompt):
    if input(f"Type {prompt} to continue: ").strip() != prompt:
        raise RuntimeError("Cancelled.")


def identities(a, b):
    if a.role == b.role or a.address == b.address or a.identity == b.identity:
        raise ValueError("Select one distinct decoder and throttle.")
    return {d.role: {"id": d.identity, "address": d.address} for d in (a, b)}


def validate_ids(current, expected):
    if expected is not None and current != expected:
        raise ValueError("Device identity or station address changed. Check both boards and ports.")


def check(left, right, *, unpaired=False, expected=None, wait=10):
    """Read both consoles without changing either record or reopening the ports."""
    deadline = time.monotonic() + wait
    baseline = expected
    while True:
        a, b = query(left), query(right)
        current = identities(a, b)
        validate_ids(current, baseline)
        baseline = current
        if unpaired:
            if a.peer != "-" or b.peer != "-" or a.verified or b.verified:
                raise ValueError("Expected two unpaired devices. Inspect both records before binding.")
            break
        if a.peer == b.peer == "-":
            raise ValueError("Both devices are unpaired. Use check --unpaired for initial setup.")
        if a.peer == "-" or b.peer == "-":
            raise ValueError("One-sided binding. Inspect both ports and revoke the saved side.")
        if (a.peer, b.peer) != (b.identity, a.identity):
            raise ValueError("Peer IDs do not match. Check the selected devices.")
        if a.verified and b.verified:
            break
        if time.monotonic() >= deadline:
            missing = ", ".join(d.role for d in (a, b) if not d.verified)
            raise RuntimeError(f"Reciprocal bindings, but no live verification on {missing}. Check both radios.")
        time.sleep(0.4)
    print(a, b, sep="\n")
    print("Both devices unpaired." if unpaired else "Reciprocal IDs and live verification on both consoles.")
    return current


def bind(left, right, expected=None):
    a, b = query(left), query(right)
    print(a, b, sep="\n")
    validate_ids(identities(a, b), expected)
    if a.peer != "-" or b.peer != "-" or a.verified or b.verified:
        raise ValueError("Revoke existing bindings before replacement.")
    confirm(f"PAIR {a.identity} {b.identity}")
    if (query(left), query(right)) != (a, b):
        raise RuntimeError("Devices changed during confirmation. No pairing sent.")
    keys = secrets.token_hex(64).encode()
    try:
        for port, local, peer in [(left, a, b), (right, b, a)]:
            fields = local.identity + peer.identity + peer.address
            change(port, b"RR BIND " + fields.encode() + keys)
    except (OSError, RuntimeError) as exc:
        raise RuntimeError("Pairing incomplete. Inspect both ports and revoke any saved side.") from exc
    print("Both bindings saved. After reboot, check status on both ports for verified=True.")


def revoke(port, expected=None):
    local = query(port)
    print(local)
    if expected is not None and expected.get(local.role) != {"id": local.identity, "address": local.address}:
        raise ValueError("Device identity or station address changed. Check the selected port.")
    if local.peer == "-":
        raise ValueError("Device is already unpaired.")
    confirm(f"REVOKE {local.identity}")
    current = query(port)
    if (current.role, current.identity, current.address, current.peer) != (
            local.role, local.identity, local.address, local.peer):
        raise RuntimeError("Device changed during confirmation. No revocation sent.")
    change(port, b"RR DROP " + local.identity.encode())
    print("Local binding removed. Revoke the other side separately.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(required=True, dest="command")
    commands.add_parser("rehearse", help="practice on synthetic consoles without USB")
    for name in ("status", "bind", "revoke", "check"):
        sub = commands.add_parser(name)
        sub.add_argument("port")
        if name in ("bind", "check"):
            sub.add_argument("other")
        if name != "status":
            sub.add_argument("--expect-ids", type=Path, help="compare roles, IDs and addresses with a saved file")
        if name == "check":
            sub.add_argument("--unpaired", action="store_true", help="require two unpaired consoles")
            sub.add_argument("--save-ids", type=Path, help="create a new identity file after a successful check")
    args = parser.parse_args()
    if args.command == "rehearse":
        from rehearsal import run
        return run(sys.modules[__name__])
    expected = None
    if args.command != "status":
        if args.command != "revoke" and args.port == args.other:
            parser.error("Choose two distinct console ports.")
        if args.expect_ids:
            expected = json.loads(args.expect_ids.read_text(encoding="utf-8"))
            if not isinstance(expected, dict):
                parser.error("Expected an identity file produced by check --save-ids.")
    try:
        import serial
    except ImportError:
        parser.error("Use the ESP-IDF Python environment with pySerial, or run rehearse without boards.")

    def open_port(path):
        port = serial.Serial(port=None, baudrate=115200, timeout=0.2, write_timeout=1)
        port.dtr = port.rts = False
        port.port = path
        port.open()
        return port

    with open_port(args.port) as first:
        if args.command in ("check", "bind"):
            with open_port(args.other) as second:
                time.sleep(3)
                if args.command == "bind":
                    bind(first, second, expected)
                else:
                    ids = check(first, second, unpaired=args.unpaired, expected=expected)
                    if args.save_ids:
                        with args.save_ids.open("x", encoding="utf-8") as out:
                            json.dump(ids, out, indent=2, sort_keys=True)
                            out.write("\n")
        else:
            time.sleep(4)
            if args.command == "revoke":
                revoke(first, expected)
            else:
                print(query(first))


if __name__ == "__main__":
    try:
        main()
    except (OSError, RuntimeError, ValueError, EOFError) as exc:
        sys.exit(str(exc))
