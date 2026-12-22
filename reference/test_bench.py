# SPDX-License-Identifier: GPL-3.0-only
from contextlib import ExitStack
from io import BytesIO
import time
import unittest
from unittest.mock import patch

from bench.app import Bench


class Desktop(unittest.TestCase):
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
        for target, line in [("cab", "offer"), ("decoder", "claim"), ("link", "off"),
                             ("link", "replies"),
                             ("cab", "drive 1001"), ("cab", "drive 1\nstop"),
                             ("decoder", "RR DROP ABCDEFGHIJKL")]:
            with self.assertRaises(ValueError):
                b.write(target, line)
        b.write("cab", "drive -400")
        b.write("decoder", "stop")
        self.assertEqual(b.ports["cab"].getvalue(), b"drive -400\n")
        self.assertEqual(b.ports["decoder"].getvalue(), b"stop\n")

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
            b.write("decoder", "offer")
            wait_for(lambda s: s["cab"]["offer"])
            b.write("cab", "claim")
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
