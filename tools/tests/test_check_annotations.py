"""Tests for tools/check_annotations.py."""
import os
import tempfile
import unittest

import check_annotations as ca

WOKWI_HEAD = (
    "$timescale 1ns $end\n$scope module logic $end\n"
    "$var wire 1 ! SDA $end\n$var wire 1 \" SCL $end\n$upscope $end\n"
    "$enddefinitions $end\n"
)


class Annotations(unittest.TestCase):
    LINES = ["i2c-1: Start", "i2c-1: Address write: 76", "i2c-1: ACK",
             "i2c-1: Data write: D0", "i2c-1: Stop"]

    def test_in_order_with_gaps(self):
        self.assertIsNone(ca.match_in_order(self.LINES, ["Address write: 76", "Stop"]))

    def test_out_of_order_reports_first_unmatched(self):
        self.assertEqual(ca.match_in_order(self.LINES, ["Stop", "Start"]), "Start")

    def test_text_must_match_exactly(self):
        self.assertEqual(ca.match_in_order(self.LINES, ["Address write"]), "Address write")

    def test_frames_expansion(self):
        items = ca.expand("@frames:ping_hello_seq16")
        self.assertEqual(items[:3], ["04", "10", "01"])
        self.assertEqual(items[-1], "00")


class InitialValues(unittest.TestCase):
    def check(self, body, head=WOKWI_HEAD):
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "x.vcd")
            with open(p, "w") as f:
                f.write(head + body)
            return ca.initial_values(p)

    def test_both_changed_at_t0(self):
        self.assertEqual(self.check("#0\n0!\n#0\n0\"\n#0\n1\"\n#0\n1!\n#100\n0!\n"),
                         {"SCL", "SDA"})

    def test_only_sda_at_t0(self):
        self.assertEqual(self.check("#0\n1!\n#100\n1\"\n"), {"SDA"})

    def test_changes_after_t0_do_not_count(self):
        self.assertEqual(self.check("#5\n1!\n1\"\n"), set())

    def test_vector_var_rejected(self):
        with self.assertRaises(ValueError):
            self.check("#0\n1!\n", head=WOKWI_HEAD.replace("1 ! SDA", "4 ! SDA"))

    def test_wrong_timescale_rejected(self):
        with self.assertRaises(ValueError):
            self.check("#0\n1!\n", head=WOKWI_HEAD.replace("1ns", "1us"))


if __name__ == "__main__":
    unittest.main()
