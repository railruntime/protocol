# SPDX-License-Identifier: GPL-3.0-only
import unittest
from unittest.mock import patch
import pair


class Provisioning(unittest.TestCase):
    def setUp(self):
        self.a = pair.parse(b"RR INFO 1 ABCDEFGHIJKL 021234567890 - 0")
        self.b = pair.parse(b"RR INFO 2 MNOPQRSTUVWX 021234567891 - 0")

    def test_explicit_pair(self):
        with patch("pair.query", side_effect=[self.a, self.b]), patch("pair.change") as change, \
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
        with patch("pair.query", side_effect=[self.a, self.b, bound, self.b, bound]), \
                patch("pair.change", side_effect=[None, OSError(), None]) as change, \
                patch("builtins.print"), patch("pair.confirm"):
            with self.assertRaisesRegex(RuntimeError, "incomplete"):
                pair.bind(1, 2)
            with self.assertRaises(ValueError):
                pair.bind(1, 2)
            pair.revoke(1)
            change.assert_called_with(1, b"RR DROP ABCDEFGHIJKL")
