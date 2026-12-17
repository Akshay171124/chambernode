"""Tests for tools/render_capture.py.

Tests that call sigrok-cli are skipped when it is not installed.
"""
import os
import shutil
import unittest
import xml.etree.ElementTree as ET

import render_capture as rc
import vcd_tool

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
HAVE_SIGROK = shutil.which("sigrok-cli") is not None
needs_sigrok = unittest.skipUnless(HAVE_SIGROK, "sigrok-cli not installed")
SVG = "{http://www.w3.org/2000/svg}"


def i2c_txn(start_us):
    """Annotations (ns) of a one-byte transaction starting at start_us."""
    s = int(start_us * 1000)
    return [(s, s, "Start"), (s + 5000, s + 75000, "Address write: 76"),
            (s + 85000, s + 95000, "ACK"), (s + 100000, s + 100000, "Stop")]


class SampleMapping(unittest.TestCase):
    def test_sample_to_ns(self):
        self.assertEqual(rc.sample_to_ns(0), 0)
        self.assertEqual(rc.sample_to_ns(8065), 403250)
        self.assertEqual(rc.sample_to_ns(3, timescale_ns=10), 1500)

    def test_parse_decode_sorts_and_converts(self):
        text = ("13565-13765 i2c-1: Read\n"
                "12165-13565 i2c-1: Address read: 76\n"
                "8065-8065 i2c-1: Start\n")
        got = rc.parse_decode(text)
        self.assertEqual(got[0], (403250, 403250, "Start"))
        self.assertEqual(got[1], (608250, 678250, "Address read: 76"))
        self.assertEqual(got[2], (678250, 688250, "Read"))

    def test_parse_decode_rejects_junk(self):
        with self.assertRaises(rc.RenderError):
            rc.parse_decode("not an annotation line\n")

    @needs_sigrok
    def test_first_start_matches_vcd_sda_fall(self):
        # The decoder's first Start (sample 8065) must land within one
        # downsampled sample (50 ns) of the VCD's first SDA fall while SCL=1.
        vcd = os.path.join(ROOT, "docs", "captures", "i2c_chip_id.vcd")
        spec = rc.CAPTURES["i2c_chip_id"]["runs"][0]
        ann = rc.parse_decode(rc.run_decoder(vcd, spec["pd"], spec["ann"]))
        start = next(a for a in ann if a[2] == "Start")
        _, events = rc.load_vcd(vcd)
        scl = 1
        fall = None
        for t, name, v in events:
            if name == "SCL":
                scl = v
            elif name == "SDA" and v == 0 and scl == 1 and t > 0:
                fall = t
                break
        self.assertIsNotNone(fall)
        self.assertLessEqual(start[0], fall)
        self.assertLess(fall - start[0], rc.DOWNSAMPLE)


class WindowSelection(unittest.TestCase):
    def test_txn_n_and_pad(self):
        ann = i2c_txn(100) + i2c_txn(500)
        self.assertEqual(rc.select_window({"kind": "txn", "n": 1, "pad_us": 4}, ann, []),
                         (96000, 204000))
        self.assertEqual(rc.select_window({"kind": "txn", "n": 2, "pad_us": 0}, ann, []),
                         (500000, 600000))

    def test_txn_missing(self):
        with self.assertRaises(rc.RenderError):
            rc.select_window({"kind": "txn", "n": 3}, i2c_txn(100), [])

    def test_last_txn(self):
        ann = i2c_txn(100) + i2c_txn(500) + i2c_txn(900)
        self.assertEqual(rc.select_window({"kind": "last_txn", "pad_us": 1}, ann, []),
                         (899000, 1001000))

    def test_repeated_start_does_not_split(self):
        ann = [(0, 0, "Start"), (50, 60, "Data read: 60"), (70, 70, "Start repeat"),
               (80, 90, "Data read: 61"), (100, 100, "Stop")]
        self.assertEqual(rc.transactions(ann), [(0, 100)])

    def test_window_never_before_zero(self):
        ann = i2c_txn(2)
        self.assertEqual(rc.select_window({"kind": "txn", "n": 1, "pad_us": 10}, ann, [])[0], 0)

    def test_all(self):
        ann = [(100, 200, "04"), (300, 400, "10")]
        self.assertEqual(rc.select_window({"kind": "all", "pad_us": 0}, ann, []), (100, 400))

    def test_recovery(self):
        events = [(0, "SCL", 1), (0, "SDA", 0), (5000, "SCL", 0), (9000, "SCL", 1)]
        ann = [(20000, 20000, "Start"), (21000, 22000, "Address write: 76")]
        self.assertEqual(
            rc.select_window({"kind": "recovery", "pad_us": 1}, ann, events),
            (4000, 21000))

    def cs_events(self):
        ev = [(0, "CS", 1)]
        for lo, hi in ((1000, 2000), (3000, 9000), (10000, 11000)):
            ev += [(lo, "CS", 0), (hi, "CS", 1)]
        return ev

    def test_cs_low_windows(self):
        self.assertEqual(rc.cs_low_windows(self.cs_events()),
                         [(1000, 2000), (3000, 9000), (10000, 11000)])

    def test_cs_low_rule(self):
        self.assertEqual(
            rc.select_window({"kind": "cs_low", "n": 2, "pad_us": 0.5}, [], self.cs_events()),
            (2500, 9500))

    def test_page_program_starts_at_write_enable_window(self):
        # window 0: 06, window 1: 05 00, window 2: 02 + 3 address bytes
        ev = [(0, "CS", 1)]
        for lo, hi in ((1000, 2000), (3000, 4000), (5000, 9000)):
            ev += [(lo, "CS", 0), (hi, "CS", 1)]
        ann = [(1100, 1900, "06"), (3100, 3500, "05"), (3500, 3900, "00"),
               (5100, 5500, "02"), (5500, 5900, "3F"), (5900, 6300, "F0"),
               (6300, 6700, "E0")]
        got = rc.select_window({"kind": "page_program", "bytes": 3, "pad_us": 0},
                               ann, ev)
        self.assertEqual(got, (1000, 6300))

    def test_page_program_needs_write_enable(self):
        ev = [(0, "CS", 1), (1000, "CS", 0), (2000, "CS", 1)]
        with self.assertRaises(rc.RenderError):
            rc.select_window({"kind": "page_program", "bytes": 1}, [(1100, 1500, "02")], ev)

    def test_unknown_kind(self):
        with self.assertRaises(rc.RenderError):
            rc.select_window({"kind": "nope"}, [], [])

    def test_every_capture_has_a_known_window_rule(self):
        kinds = {"txn", "last_txn", "recovery", "cs_low", "page_program", "all"}
        self.assertEqual(len(rc.CAPTURES), 8)
        for name, spec in rc.CAPTURES.items():
            self.assertIn(spec["window"]["kind"], kinds, name)
            self.assertTrue(os.path.exists(
                os.path.join(ROOT, "docs", "captures", name + ".vcd")), name)


class SyntheticRender(unittest.TestCase):
    def render(self):
        events = [(0, "SDA", 1), (0, "SCL", 1), (10000, "SDA", 0),
                  (15000, "SCL", 0), (20000, "SCL", 1)]
        rows = [("I2C bytes", [(12000, 18000, "Address write: 76")]),
                ("I2C events", [(10000, 10000, "Start")])]
        return rc.render_svg("demo", "demo title", None, ("SDA", "SCL"), rows,
                             events, 5000, 25000)

    def test_well_formed_with_footer_and_text(self):
        svg = self.render()
        root = ET.fromstring(svg.encode("utf-8"))
        text = "".join(root.itertext())
        self.assertIn("simulated (Wokwi, wokwi-cli 0.29.1) - rendered from "
                      "docs/captures/demo.vcd by tools/render_capture.py", text)
        self.assertIn("demo title", text)
        self.assertIn("SDA", text)

    def test_deterministic_and_clean(self):
        a, b = self.render(), self.render()
        self.assertEqual(a, b)
        self.assertNotIn(ROOT, a)

    def test_fit_text(self):
        self.assertEqual(rc.fit_text("Address read: 76", 200), "Address read: 76")
        self.assertEqual(rc.fit_text("Address read: 76", 30), "76")
        self.assertEqual(rc.fit_text("Address write: 76", 80), "Addr W: 76")
        self.assertEqual(rc.fit_text("Address read: 76", 80), "Addr R: 76")
        self.assertEqual(rc.fit_text("Address read: 76", 40), "76")
        self.assertEqual(rc.fit_text("ACK", 12), "A")
        self.assertEqual(rc.fit_text("ACK", 5), "")

    def test_visible_drops_boxes_outside_the_window(self):
        anns = [(0, 50, "early"), (100, 200, "in"), (180, 260, "past end"),
                (300, 400, "later")]
        self.assertEqual([a[2] for a in rc.visible(anns, 100, 250)], ["in"])

    def test_box_past_window_end_is_not_drawn(self):
        events = [(0, "SDA", 1)]
        rows = [("r", [(1000, 2000, "keep"), (3000, 9000, "clipme")])]
        svg = rc.render_svg("demo", "t", None, ("SDA",), rows, events, 0, 5000)
        text = "".join(ET.fromstring(svg.encode("utf-8")).itertext())
        self.assertIn("keep", text)
        self.assertNotIn("clipme", text)

    def test_compare_renders_both_labels_and_footer(self):
        ev = [(0, "SCL", 1), (0, "SDA", 1), (1000, "SDA", 0)]
        svg = rc.render_compare(
            [("100 kHz capture", "SCL 1 Hz, measured from the VCD", ev, 0),
             ("400 kHz capture", "SCL 4 Hz, measured from the VCD", ev, 0)],
            240000, "FOOTER a.vcd and b.vcd")
        text = "".join(ET.fromstring(svg.encode("utf-8")).itertext())
        for want in ("100 kHz capture", "400 kHz capture", "FOOTER a.vcd and b.vcd"):
            self.assertIn(want, text)

    def test_nice_step(self):
        self.assertEqual(rc.nice_step_us(420), 50)
        self.assertEqual(rc.nice_step_us(21.456), 2)


@needs_sigrok
class AllCaptures(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.svgs = {n: rc.build_figure(n, ROOT)[0] for n in rc.CAPTURES}

    def test_well_formed_and_labelled(self):
        for name, svg in self.svgs.items():
            root = ET.fromstring(svg.encode("utf-8"))
            self.assertEqual(root.tag, SVG + "svg", name)
            text = "".join(root.itertext())
            self.assertIn("simulated (Wokwi, wokwi-cli 0.29.1) - rendered from "
                          "docs/captures/%s.vcd by tools/render_capture.py" % name,
                          text, name)
            for ch in rc.CAPTURES[name]["channels"]:
                self.assertIn(ch, text, name)
            self.assertIn("µs", text, name)

    def test_deterministic(self):
        for name in rc.CAPTURES:
            self.assertEqual(self.svgs[name], rc.build_figure(name, ROOT)[0], name)

    def test_no_absolute_paths(self):
        for name, svg in self.svgs.items():
            self.assertNotIn(ROOT, svg, name)
            self.assertNotIn("/Users/", svg, name)

    # The annotations drawn in each window, in order, per row.
    EXPECTED = {
        "i2c_chip_id": [
            ["Address write: 76", "Data write: D0", "Address read: 76", "Data read: 60"],
            ["Start", "Write", "ACK", "ACK", "Start repeat", "Read", "ACK", "NACK", "Stop"]],
        "i2c_burst_read_100k": [
            ["Address write: 76", "Data write: F7", "Address read: 76", "Data read: 66",
             "Data read: 43", "Data read: 00", "Data read: 7E", "Data read: DC",
             "Data read: 00"],
            ["Start", "Write", "ACK", "ACK", "Start repeat", "Read"] + ["ACK"] * 6
            + ["NACK", "Stop"]],
        "i2c_nack_absent": [["Address write: 76"], ["Start", "Write", "NACK", "Stop"]],
        "i2c_bus_recovery": [[], ["Start"]],
        "spi_jedec_id": [["9F", "00", "00", "00"], ["7F", "EF", "40", "16"]],
        "spi_page_program_busy": [["06", "05", "00", "02", "3F", "F0", "E0", "03", "0A",
                                   "11", "18"]],
        "uart_frame": [["04", "10", "01", "05", "08", "68", "65", "6C", "6C", "6F",
                        "9A", "B6", "00"]],
    }
    EXPECTED["i2c_burst_read_400k"] = EXPECTED["i2c_burst_read_100k"]

    def test_windows_hold_the_decode_the_readme_describes(self):
        self.assertEqual(sorted(self.EXPECTED), sorted(rc.CAPTURES))
        for name, want in self.EXPECTED.items():
            rows, _, t0, t1 = rc.figure_data(name, ROOT)
            got = [[a[2] for a in rc.visible(anns, t0, t1)] for _, anns in rows]
            self.assertEqual(got, want, name)

    def test_compare_figure(self):
        svg = rc.build_compare(ROOT)
        text = "".join(ET.fromstring(svg.encode("utf-8")).itertext())
        for want in ("100 kHz capture", "400 kHz capture", "measured from the VCD",
                     "docs/captures/i2c_burst_read_100k.vcd and "
                     "docs/captures/i2c_burst_read_400k.vcd by tools/render_capture.py"):
            self.assertIn(want, text)
        self.assertEqual(svg, rc.build_compare(ROOT))

    def test_compare_clock_is_about_4x_denser(self):
        counts = []
        for name in rc.COMPARE["captures"]:
            rows, ev, t0, _ = rc.figure_data(name, ROOT)
            span = rc.COMPARE["span_us"] * 1000
            prev = 0
            n = 0
            for t, ch, v in ev:
                if ch == "SCL" and t0 < t <= t0 + span:
                    n += v == 1 and prev == 0
                if ch == "SCL":
                    prev = v
            counts.append(n)
        self.assertGreater(counts[1], 3 * counts[0])

    def test_400k_window_is_shorter_than_100k(self):
        a = rc.build_figure("i2c_burst_read_100k", ROOT)[1]
        b = rc.build_figure("i2c_burst_read_400k", ROOT)[1]
        self.assertLess((b[1] - b[0]) * 3, a[1] - a[0])


if __name__ == "__main__":
    unittest.main()
