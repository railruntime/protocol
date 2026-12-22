# SPDX-License-Identifier: GPL-3.0-only
import unittest
from dataclasses import replace

from control import Decoder, Request, Throttle


class Control(unittest.TestCase):
    decoder_type = Decoder

    def setUp(self):
        self.d = self.decoder_type("77", {"A", "B"}, window=10)
        self.t = Throttle("A")
        self.d.standstill = True
        self.claim = self.t.claim("77", self.d.boot, self.d.authorize("A"))
        self.accept(self.claim, 1)
        self.drive = self.t.update(250)
        self.accept(self.drive, 3)

    def accept(self, request, tick):
        reply = self.d.receive(request, "A", tick)
        self.assertEqual(reply.result, "accepted")
        self.assertTrue(self.t.acknowledge(reply, "77"))
        return reply

    def inhibited(self):
        self.assertEqual((self.d.owner, self.d.session, self.d.ticket, self.d.demand),
                         (None, 0, 0, 0))

    def test_s1_reboot(self):
        pending = self.t.update(500)
        self.d.reboot()
        self.d.authorize("A")
        for old in (self.claim, pending):
            self.assertEqual(self.d.receive(old, "A", 4).result, "boot")
        self.assertEqual(self.d.session, 0)
        self.assertEqual(self.d.demand, 0)

    def test_s2_lost_ack(self):
        update = self.t.update(300)
        ack = self.d.receive(update, "A", 4)
        self.assertEqual(self.t.display, "uncertain")
        with self.assertRaises(ValueError):
            self.t.update()
        deadline = self.d.deadline
        self.assertEqual(self.d.receive(update, "A", 5).result, "ticket")
        self.assertEqual(self.d.deadline, deadline)
        self.assertFalse(self.t.acknowledge(ack, "other"))
        self.assertTrue(self.t.acknowledge(ack, "77"))
        self.assertEqual(self.t.demand, 300)

    def test_s3_older_speed_after_zero(self):
        self.accept(self.t.update(0), 4)
        self.assertEqual(self.d.receive(self.drive, "A", 5).result, "ticket")
        self.assertEqual(self.d.demand, 0)

    def test_s4_competing_owner(self):
        pending = self.t.update(750)
        for r, peer, reason in [(pending, "B", "identity"),
                                (replace(pending, sender="B"), "B", "session")]:
            self.assertEqual(self.d.receive(r, peer, 6).result, reason)
        self.assertEqual((self.d.demand, self.d.owner, self.d.deadline), (250, "A", 11))
        with self.assertRaises(ValueError):
            self.d.authorize("B")

    def test_s5_stop_preempts_motion(self):
        pending = self.t.update(750)
        stop = Request("B", "77", 1, "stop")
        self.assertEqual(self.d.receive(stop, "B", 4).result, "accepted")
        self.assertEqual(self.d.receive(pending, "A", 5).result, "ticket")
        self.inhibited()

    def test_s6_silent_expiry_and_recovery(self):
        pending = self.t.update()
        self.d.advance(11)
        self.inhibited()
        self.assertEqual(self.d.receive(pending, "A", 12).result, "ticket")
        self.t.reset()
        self.accept(self.t.claim("77", 1, self.d.authorize("A")), 13)
        self.assertEqual(self.d.demand, 0)
        self.assertEqual(self.d.receive(pending, "A", 14).result, "ticket")
        self.d.standstill = True
        self.accept(self.t.update(120), 15)

    def test_s7_expiry_and_version(self):
        beat = self.t.update()
        self.assertEqual(self.d.receive(replace(beat, version=2), "A", 10).result, "version")
        for tick in (11, 12):
            self.assertEqual(self.d.receive(beat, "A", tick).result, "ticket")
            self.inhibited()

    def test_s8_throttle_reset(self):
        ack = self.d.receive(self.t.update(800), "A", 4)
        self.t.reset()
        self.assertFalse(self.t.acknowledge(ack, "77"))
        self.assertEqual(self.t.demand, 0)
        with self.assertRaises(ValueError):
            self.t.update(800)
        self.d.advance(13)
        self.inhibited()

    def test_s9_lost_stop_with_delayed_heartbeat(self):
        beat = self.t.update()
        self.t.stop("77", 1)  # dropped
        ack = self.d.receive(beat, "A", 10)
        self.assertEqual(ack.result, "accepted")
        self.assertFalse(self.t.acknowledge(ack, "77"))
        self.assertEqual(self.d.deadline, 13)
        self.assertEqual(self.t.display, "uncertain")
        self.d.advance(13)
        self.inhibited()

    def test_rejected_reverse_cannot_be_replayed(self):
        self.accept(self.t.update(0), 4)
        reverse = self.t.update(-100)
        self.assertEqual(self.d.receive(reverse, "A", 5).result, "direction")
        self.d.standstill = True
        self.assertEqual(self.d.receive(reverse, "A", 6).result, "ticket")
        self.inhibited()

    def test_reverse_requires_zero_even_with_feedback(self):
        self.d.standstill = True
        reverse = self.t.update(-100)
        self.assertEqual(self.d.receive(reverse, "A", 4).result, "direction")
        self.inhibited()

    def test_reverse_after_confirmed_standstill(self):
        self.accept(self.t.update(0), 4)
        self.d.standstill = True
        self.accept(self.t.update(-100), 5)
        self.assertEqual(self.d.demand, -100)

    def test_stop_invalidates_outstanding_offer(self):
        self.d.inhibit()
        self.t.reset()
        offer = self.t.claim("77", 1, self.d.authorize("A"))
        self.accept(self.t.stop("77", 1), 4)
        self.assertEqual(self.d.receive(offer, "A", 5).result, "ticket")
        self.inhibited()

    def test_local_trip(self):
        self.d.trip()
        with self.assertRaises(ValueError):
            self.d.authorize("A")
        self.d.tripped = False
        self.inhibited()

    def test_invalid_input_cannot_renew(self):
        r = self.t.update(500)
        for fields in [dict(target="78"), dict(kind="other"), dict(session=0),
                       dict(demand=True), dict(demand=1001), dict(demand=-1001)]:
            self.assertNotEqual(self.d.receive(replace(r, **fields), "A", 10).result,
                                "accepted")
        self.d.advance(11)
        self.inhibited()
