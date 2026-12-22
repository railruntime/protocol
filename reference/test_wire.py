# SPDX-License-Identifier: GPL-3.0-only
from dataclasses import replace
import json
from pathlib import Path
import unittest

from control import Decoder, Reply, Request, Throttle
from wire import Monitor, Offer, Telemetry, decode, encode
import test_control

claim = Request("A", "77", 1, "claim", ticket=1)
drive = Request("A", "77", 1, "drive", 1, 2, -250, request_id=2)
beat = Request("A", "77", 1, "heartbeat", 1, 3, request_id=3)
sample = Telemetry("77", "A", 1, 1, 1, -250, 0, False)
CASES = {
    "offer": Offer("77", "A", 1, 1),
    "claim": claim,
    "granted": Reply(claim, "accepted", 1, 1, 2, 0),
    "reverse": drive,
    "drive_ack": Reply(drive, "accepted", 1, 1, 3, -250),
    "duplicate": Reply(drive, "ticket", 1, 1, 0, -250),
    "heartbeat": beat,
    "stop": Request("A", "77", 1, "stop", request_id=4),
    "telemetry": sample,
    "trip": Telemetry("77", "A", 1, 2, 0, 0, 2, True),
}


class WireDecoder(Decoder):
    def receive(self, request, authenticated_peer, tick):
        inbound = decode(encode(request))
        reply = super().receive(inbound, authenticated_peer, tick)
        return decode(encode(reply))


class WireControl(test_control.Control):
    decoder_type = WireDecoder

    # Invalid wire fields are discarded before the logical decoder sees them.
    def test_s7_expiry_and_version(self):
        pending = self.t.update()
        data = bytearray(encode(pending))
        data[2] = 2
        with self.assertRaises(ValueError):
            decode(bytes(data))
        self.assertEqual(self.d.receive(pending, "A", 11).result, "ticket")
        self.inhibited()

    def test_invalid_input_cannot_renew(self):
        pending = self.t.update(500)
        for fields in [dict(kind="other"), dict(session=0), dict(demand=True),
                       dict(demand=-1001), dict(ticket=2**64), dict(request_id=0)]:
            with self.assertRaises(ValueError):
                encode(replace(pending, **fields))
        self.d.advance(11)
        self.inhibited()


class Wire(unittest.TestCase):
    def test_interoperability_vectors(self):
        vectors = json.loads((Path(__file__).resolve().parents[1] / "vectors.json").read_text())
        self.assertEqual(vectors.keys(), CASES.keys())
        for name, message in CASES.items():
            with self.subTest(name=name):
                data = bytes.fromhex(vectors[name])
                self.assertEqual(encode(message), data)
                self.assertEqual(decode(data), message)

    def test_exact_lengths(self):
        for message in CASES.values():
            data = encode(message)
            for length in range(len(data)):
                with self.assertRaises(ValueError):
                    decode(data[:length])
            with self.assertRaises(ValueError):
                decode(data + b"\0")

    def test_bad_fields(self):
        for name, offset, value in [
            ("claim", 0, 0), ("claim", 3, 8), ("claim", 4, 255),
            ("claim", 6, 65), ("claim", 35, 0), ("claim", 43, 0),
            ("claim", 51, 1), ("heartbeat", 61, 1), ("stop", 59, 1),
            ("reverse", 60, 4), ("granted", 36, 7), ("duplicate", 37, 99),
            ("granted", 89, 1), ("telemetry", 54, 3), ("trip", 55, 2),
        ]:
            data = bytearray(encode(CASES[name]))
            data[offset] = value
            with self.subTest(name=name, offset=offset), self.assertRaises(ValueError):
                decode(bytes(data))

    def test_stop_ack_correlation(self):
        t = Throttle("A")
        old = t.stop("77", 1)
        new = t.stop("77", 1)
        for message, expected in [(old, False), (new, True)]:
            ack = Reply(message, "accepted", 1, 0, 0, 0)
            self.assertEqual(t.acknowledge(decode(encode(ack)), "77"), expected)

    def test_telemetry_expires_without_replay(self):
        view = Monitor("77", "A", 1, max_age=4)
        self.assertTrue(view.receive(encode(sample), "77", 1))
        for change in [dict(boot=2), dict(target="B"), dict(sender="78")]:
            self.assertFalse(view.receive(encode(replace(sample, sequence=2, **change)), "77", 2))
        self.assertFalse(view.receive(encode(CASES["trip"]), "78", 3))
        self.assertFalse(view.receive(encode(sample), "77", 4))
        self.assertEqual(view.read(4), sample)
        self.assertIsNone(view.read(5))
        self.assertTrue(view.receive(encode(CASES["trip"]), "77", 6))
        self.assertFalse(view.receive(encode(sample), "77", 7))
        self.assertEqual(view.read(7), CASES["trip"])
