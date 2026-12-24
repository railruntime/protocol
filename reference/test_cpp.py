# SPDX-License-Identifier: GPL-3.0-only
"""Compare the device codec with published vectors and the host model."""
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

from control import Reply, Request
from wire import RESULTS, Telemetry, decode, encode

ROOT = Path(__file__).resolve().parent
EXAMPLES = ("offer", "claim", "granted", "reverse", "drive_ack", "duplicate",
            "heartbeat", "stop", "telemetry", "trip", "lamp", "lamp_ack", "functions")


def corpus(vectors):
    for name in EXAMPLES:
        packet = bytes.fromhex(vectors[name])
        yield packet
        yield packet + b"\0"
        for index in range(len(packet)):
            yield packet[:index]
            for bit in range(8):
                altered = bytearray(packet)
                altered[index] ^= 1 << bit
                yield bytes(altered)

    maximum = 2**64 - 1
    for speed in (-1000, -1, 0, 1, 1000):
        request = Request("0123456789AB", "loco_2-X", maximum, "drive",
                          maximum, maximum - 1, speed, request_id=maximum)
        yield encode(request)
        for result in RESULTS:
            ticket = maximum if result == "accepted" else 0
            yield encode(Reply(request, result, maximum, maximum, ticket, speed))
        yield encode(Telemetry("D", "T", maximum, maximum, maximum, speed, 1, False))
    yield encode(Reply(Request("A", "B", 7, "stop"), "accepted", 7, 0, 0, 0))
    yield encode(Reply(Request("A", "B", 7, "heartbeat", 1, 2), "accepted", 7, 1, 3, -123))
    yield encode(Reply(Request("A", "B", 7, "claim", ticket=1), "boot", 8, 0, 0, 0))


class CppWire(unittest.TestCase):
    def run_cpp(self, sources, stdin=b""):
        flags = ["-std=c++17", "-Wall", "-Wextra", "-Wconversion", "-Werror",
                 "-pedantic", "-fno-exceptions", "-fno-rtti"]
        if os.environ.get("SANITIZE") == "1":
            flags += ["-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                      "-fno-omit-frame-pointer"]
        with tempfile.TemporaryDirectory() as directory:
            runner = Path(directory) / "runner"
            subprocess.run([os.environ.get("CXX", "c++"), *flags, *sources, "-o", runner],
                           cwd=ROOT / "cpp", check=True)
            return subprocess.check_output([runner], input=stdin).decode("ascii").splitlines()

    def test_random_radio_sessions(self):
        summary, = self.run_cpp(["wire.cpp", "control.cpp", "../bench/stress.cpp", "-lcrypto"])
        counts = dict(item.split("=") for item in summary.split())
        self.assertEqual(int(counts["sessions"]), 2000)
        for key in ("lost", "duplicated", "reordered", "delivered"):
            self.assertGreater(int(counts[key]), 0)

    def test_link_failures(self):
        self.run_cpp(["wire.cpp", "control.cpp", "../bench/test_link.cpp", "-lcrypto"])

    def test_wireless(self):
        self.run_cpp(["wire.cpp", "control.cpp", "test_wireless.cpp", "-lcrypto"])

    def test_persistent_storage(self):
        self.run_cpp(["wire.cpp", "control.cpp", "test_storage.cpp", "-lcrypto"])

    def test_pairing(self):
        self.run_cpp(["test_pairing.cpp", "-lcrypto"])

    def test_discovery(self):
        self.run_cpp(["test_discovery.cpp"])

    def test_control_scenarios(self):
        self.run_cpp(["wire.cpp", "control.cpp", "test_control.cpp"])

    def test_interoperability(self):
        vectors = json.loads((ROOT.parent / "vectors.json").read_text())
        self.assertEqual(set(EXAMPLES), set(vectors))
        packets = list(corpus(vectors))
        stdin = b"".join(bytes([len(p)]) + p for p in packets)
        lines = self.run_cpp(["wire.cpp", "test_wire.cpp"], stdin)
        self.assertEqual(lines[:len(EXAMPLES)], [vectors[k] for k in EXAMPLES])
        responses = lines[len(EXAMPLES):]
        self.assertEqual(len(responses), len(packets))
        for packet, actual in zip(packets, responses):
            try:
                message = decode(packet)
            except ValueError:
                expected = "-"
            else:
                expected = encode(message).hex()
            self.assertEqual(actual, expected, packet.hex())
