# SPDX-License-Identifier: GPL-3.0-only
import unittest
from unittest.mock import patch
import pair


class Provisioning(unittest.TestCase):
    def setUp(self):
        self.a = pair.parse(b"RR INFO 1 ABCDEFGHIJKL 021234567890 - 0")
        self.b = pair.parse(b"RR INFO 2 MNOPQRSTUVWX 021234567891 - 0")

    def test_explicit_pair(self):
        with patch("pair.query", side_effect=[self.a, self.b, self.a, self.b]), patch("pair.change") as change, \
                patch("builtins.print") as log, patch("builtins.input", return_value="PAIR ABCDEFGHIJKL MNOPQRSTUVWX"):
            pair.bind("left", "right")
            first, second = [call.args[1] for call in change.call_args_list]
            self.assertEqual(first[:44], b"RR BIND ABCDEFGHIJKLMNOPQRSTUVWX021234567891")
            self.assertEqual(second[:44], b"RR BIND MNOPQRSTUVWXABCDEFGHIJKL021234567890")
            self.assertEqual(len(first), 172)
            self.assertEqual(first[44:], second[44:])
            self.assertNotIn(first[44:].decode(), str(log.call_args_list))

    def test_cancel_and_wrong_roles(self):
        with patch("pair.query", side_effect=[self.a, self.b, self.a, self.a]), \
                patch("pair.change") as change, patch("builtins.print"), patch("builtins.input", return_value="no"):
            with self.assertRaises(RuntimeError):
                pair.bind(1, 2)
            with self.assertRaises(ValueError):
                pair.bind(1, 2)
            change.assert_not_called()

    def test_partial_write_and_revoke(self):
        bound = pair.parse(b"RR INFO 1 ABCDEFGHIJKL 021234567890 MNOPQRSTUVWX 1")
        self.assertTrue(bound.verified)
        with patch("pair.query", side_effect=[self.a, self.b, self.a, self.b, bound, self.b, bound, bound]), \
                patch("pair.change", side_effect=[None, OSError(), None]) as change, \
                patch("builtins.print"), patch("pair.confirm"):
            with self.assertRaisesRegex(RuntimeError, "incomplete"):
                pair.bind(1, 2)
            with self.assertRaises(ValueError):
                pair.bind(1, 2)
            pair.revoke(1)
            change.assert_called_with(1, b"RR DROP ABCDEFGHIJKL")

    def test_live_check_waits_and_accepts_reversed_ports(self):
        from dataclasses import replace
        a = replace(self.a, peer=self.b.identity, verified=True)
        b = replace(self.b, peer=self.a.identity, verified=True)
        expected = pair.identities(self.a, self.b)
        with patch("pair.query", side_effect=[b, replace(a, verified=False), b, a]), \
                patch("pair.time.sleep"), patch("builtins.print"):
            self.assertEqual(pair.check(1, 2, expected=expected), expected)

    def test_check_failures_never_write(self):
        from dataclasses import replace
        a = replace(self.a, peer=self.b.identity)
        b = replace(self.b, peer=self.a.identity)
        for first, second, message in [
                (self.a, self.b, "unpaired"), (a, self.b, "One-sided"),
                (a, replace(b, peer=b.identity), "Peer IDs"),
                (a, b, "no live verification"), (a, a, "distinct")]:
            with self.subTest(message=message), patch("pair.query", side_effect=[first, second]), \
                    patch("pair.change") as write:
                with self.assertRaisesRegex((RuntimeError, ValueError), message):
                    pair.check(1, 2, wait=0)
                write.assert_not_called()

    def test_identity_change_blocks_setup(self):
        from dataclasses import replace
        other = replace(self.a, address="021234567899")
        saved = pair.identities(self.a, self.b)
        with patch("pair.query", side_effect=[other, self.b, self.a, self.b, other, self.b]), \
                patch("pair.confirm"), patch("builtins.print"), patch("pair.change") as write:
            with self.assertRaisesRegex(ValueError, "address changed"):
                pair.bind(1, 2, saved)
            with self.assertRaisesRegex(RuntimeError, "during confirmation"):
                pair.bind(1, 2, saved)
            write.assert_not_called()

    def test_short_write_aborts(self):
        from unittest.mock import Mock
        port = Mock()
        port.write.return_value = 3
        with self.assertRaisesRegex(RuntimeError, "Short serial write"):
            pair.send(port, b"RR INFO")
        port.write.assert_called_once()

    def test_rehearsal(self):
        with patch("sys.argv", ["pair.py", "rehearse"]), patch("pair.time.sleep"), \
                patch("builtins.input", side_effect=["PAIR ABCDEFGHIJKL MNOPQRSTUVWX",
                                                     "REVOKE ABCDEFGHIJKL", "REVOKE MNOPQRSTUVWX"]), \
                patch("builtins.print") as log:
            pair.main()
            self.assertIn("One-sided binding", str(log.call_args_list))
            self.assertIn("Rehearsal complete", str(log.call_args_list))

    def test_identity_file_round_trip(self):
        import json
        from pathlib import Path
        import tempfile
        from unittest.mock import MagicMock
        serial = MagicMock()
        with tempfile.TemporaryDirectory() as tmp, patch.dict("sys.modules", {"serial": serial}), \
                patch("pair.time.sleep"), patch("builtins.print"), patch("pair.change") as write:
            path = Path(tmp) / "pair.json"
            cmd = ["pair.py", "check", "left", "right", "--unpaired"]
            with patch("sys.argv", cmd + ["--save-ids", str(path)]), \
                    patch("pair.query", side_effect=[self.a, self.b] * 2):
                pair.main()
                with self.assertRaises(FileExistsError):
                    pair.main()
            self.assertEqual(json.loads(path.read_text()), {
                "decoder": {"id": self.a.identity, "address": self.a.address},
                "throttle": {"id": self.b.identity, "address": self.b.address},
            })
            with patch("sys.argv", cmd + ["--expect-ids", str(path)]), \
                    patch("pair.query", side_effect=[self.b, self.a]):
                pair.main()
            write.assert_not_called()

    def test_changed_peer_blocks_revocation(self):
        from dataclasses import replace
        with patch("pair.query", side_effect=[replace(self.a, peer=self.b.identity), self.a]), \
                patch("pair.confirm"), patch("builtins.print"), patch("pair.change") as write:
            with self.assertRaisesRegex(RuntimeError, "during confirmation"):
                pair.revoke(1, pair.identities(self.a, self.b))
            write.assert_not_called()
