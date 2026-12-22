# SPDX-License-Identifier: GPL-3.0-only
"""Local USB provisioning for the isolated pairing diagnostic."""
import argparse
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
        port.write(line[start:start + 16])
        time.sleep(0.025)
    port.write(b"\n")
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


def bind(left, right):
    a, b = query(left), query(right)
    print(a, b, sep="\n")
    if a.role == b.role or a.address == b.address or a.identity == b.identity:
        raise ValueError("Select one distinct decoder and throttle.")
    if a.peer != "-" or b.peer != "-":
        raise ValueError("Revoke existing bindings before replacement.")
    confirm(f"PAIR {a.identity} {b.identity}")
    keys = secrets.token_hex(64).encode()
    try:
        for port, local, peer in [(left, a, b), (right, b, a)]:
            fields = local.identity + peer.identity + peer.address
            change(port, b"RR BIND " + fields.encode() + keys)
    except (OSError, RuntimeError) as exc:
        raise RuntimeError("Pairing incomplete. Inspect both ports and revoke any saved side.") from exc
    print("Both bindings saved. After reboot, check status on both ports for verified=True.")


def revoke(port):
    local = query(port)
    print(local)
    if local.peer == "-":
        raise ValueError("Device is already unpaired.")
    confirm(f"REVOKE {local.identity}")
    change(port, b"RR DROP " + local.identity.encode())
    print("Local binding removed. Revoke the other side separately.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(required=True, dest="command")
    for name in ("status", "bind", "revoke"):
        sub = commands.add_parser(name)
        sub.add_argument("port")
        if name == "bind":
            sub.add_argument("other")
    args = parser.parse_args()
    import serial

    def open_port(path):
        port = serial.Serial(port=None, baudrate=115200, timeout=0.2, write_timeout=1)
        port.dtr = port.rts = False
        port.port = path
        port.open()
        return port

    with open_port(args.port) as first:
        if args.command == "bind":
            with open_port(args.other) as second:
                time.sleep(3)
                bind(first, second)
        else:
            time.sleep(4)
            if args.command == "revoke":
                revoke(first)
            else:
                print(query(first))


if __name__ == "__main__":
    try:
        main()
    except (OSError, RuntimeError, ValueError, EOFError) as exc:
        sys.exit(str(exc))
