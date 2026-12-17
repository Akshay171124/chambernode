"""Tests for tools/vcd_tool.py using small synthetic VCD files."""
import contextlib
import io
import os
import tempfile
import unittest

import vcd_tool


def make_vcd(body, timescale="1 ns", extra_vars="", dumpvars=True,
             init_scl="1", init_sda="1"):
    """Header declares SCL as '!' and SDA as '"'; body is the change section."""
    head = (
        "$date today $end\n$version test $end\n"
        "$timescale %s $end\n$scope module top $end\n"
        "$var wire 1 ! SCL $end\n$var wire 1 \" SDA $end\n%s"
        "$upscope $end\n$enddefinitions $end\n" % (timescale, extra_vars)
    )
    if dumpvars:
        head += "$dumpvars\n%s!\n%s\"\n$end\n" % (init_scl, init_sda)
    return head + body


def clock(start, period, n, scl="!"):
    """n full SCL pulses (rise at start + k*period, fall half a period later)."""
    out = []
    for k in range(n):
        t = start + k * period
        out.append("#%d\n1%s\n#%d\n0%s\n" % (t, scl, t + period // 2, scl))
    return "".join(out)


class Base(unittest.TestCase):
    def run_cli(self, text, *args, cmd="scl-freq"):
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "x.vcd")
            with open(p, "w") as f:
                f.write(text)
            return self.run_path(p, *args, cmd=cmd)

    def run_path(self, path, *args, cmd="scl-freq"):
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            try:
                code = vcd_tool.main([cmd, path, *args])
            except SystemExit as e:
                code = e.code
        return code, out.getvalue(), err.getvalue()


class SclFreq(Base):
    def test_100khz(self):
        # SCL starts low so the t=0 dump is a pure initial value.
        v = make_vcd("#0\n" + clock(5000, 10000, 8), init_scl="0")
        self.assertEqual(self.run_cli(v)[:2], (0, "100000\n"))

    def test_400khz(self):
        v = make_vcd(clock(5000, 2500, 8), init_scl="0")
        code, out, _ = self.run_cli(v)
        self.assertEqual((code, out), (0, "400000\n"))

    def test_timescale_variants(self):
        # Same physical 100 kHz clock expressed in different timescales.
        for ts, period in [("1ns", 10000), ("1 ns", 10000), ("10 ps", 1000000),
                           ("1us", 10), ("1 ps", 10000000), ("100 ns", 100)]:
            with self.subTest(ts=ts):
                v = make_vcd(clock(50, period, 6), timescale=ts, init_scl="0")
                self.assertEqual(self.run_cli(v)[:2], (0, "100000\n"))

    def test_timescale_in_multiline_form(self):
        v = make_vcd(clock(50, 10000, 4), timescale="\n  1ns\n", init_scl="0")
        self.assertEqual(self.run_cli(v)[:2], (0, "100000\n"))

    def test_dumpvars_not_edges(self):
        # Initial SCL=1 in $dumpvars then a 1 at #0 again: neither is an edge,
        # so only 2 rising edges exist (at 10000 and 20000).
        body = "#0\n1!\n#5000\n0!\n#10000\n1!\n#15000\n0!\n#20000\n1!\n"
        code, out, _ = self.run_cli(make_vcd(body))
        self.assertEqual((code, out), (0, "100000\n"))

    def test_t0_changes_without_dumpvars_not_edges(self):
        body = "#0\n0!\n1\"\n#10000\n1!\n#15000\n0!\n#20000\n1!\n"
        v = make_vcd(body, dumpvars=False)
        self.assertEqual(self.run_cli(v)[:2], (0, "100000\n"))

    def test_t0_rise_after_dumpvars_zero_not_counted(self):
        # dumpvars 0, then #0 sets 1: still initial state, not an edge.
        body = "#0\n1!\n#5000\n0!\n#10000\n1!\n"
        code, out, err = self.run_cli(make_vcd(body, init_scl="0"))
        self.assertNotEqual(code, 0)  # only one real rise
        self.assertIn("fewer than 2", err)

    def test_median_robust_to_long_gap(self):
        body = clock(10000, 10000, 5) + clock(500000, 10000, 5)
        code, out, _ = self.run_cli(make_vcd(body, init_scl="0"))
        self.assertEqual((code, out), (0, "100000\n"))

    def test_too_few_edges(self):
        code, out, err = self.run_cli(make_vcd(clock(100, 10000, 1), init_scl="0"))
        self.assertEqual((code, out), (1, ""))
        self.assertIn("fewer than 2", err)
        self.assertEqual(len(err.strip().splitlines()), 1)

    def test_unknown_values_not_edges(self):
        # x->1 and z->1 are not clean edges; only the 0->1 ones count.
        body = ("#1000\nx!\n#2000\n1!\n#3000\n0!\n#10000\n1!\n#13000\n0!\n"
                "#20000\n1!\n#23000\nz!\n#25000\n1!\n")
        code, out, _ = self.run_cli(make_vcd(body, init_scl="0"))
        # Clean rises at 10000 and 20000 only -> 100 kHz.
        self.assertEqual((code, out), (0, "100000\n"))

    def test_vector_var_ignored(self):
        extra = "$var wire 8 # bus [7:0] $end\n"
        body = "#0\nb00000001 #\n" + clock(5000, 10000, 5) + "#90000\nb101 #\n"
        v = make_vcd(body, extra_vars=extra, init_scl="0")
        self.assertEqual(self.run_cli(v)[:2], (0, "100000\n"))

    def test_real_values_and_comments_tolerated(self):
        body = "$comment hi $end\n#0\nr1.5 #\n" + clock(5000, 10000, 4)
        extra = "$var real 64 # temp $end\n"
        v = make_vcd(body, extra_vars=extra, init_scl="0")
        self.assertEqual(self.run_cli(v)[:2], (0, "100000\n"))

    def test_scl_found_by_name_not_code(self):
        head = ("$timescale 1ns $end\n$var wire 1 a SDA $end\n"
                "$var wire 1 b SCL $end\n$enddefinitions $end\n"
                "#0\n0b\n1a\n#100\n1b\n#200\n0b\n#300\n1b\n")
        self.assertEqual(self.run_cli(head)[:2], (0, "5000000\n"))

    def test_missing_signal(self):
        head = ("$timescale 1ns $end\n$var wire 1 ! SDA $end\n"
                "$enddefinitions $end\n#0\n1!\n")
        code, out, err = self.run_cli(head)
        self.assertEqual((code, out), (1, ""))
        self.assertIn("SCL", err)
        self.assertNotIn("Traceback", err)
        self.assertEqual(len(err.strip().splitlines()), 1)

    def test_missing_file(self):
        code, out, err = self.run_path("/nonexistent/nope.vcd")
        self.assertEqual((code, out), (1, ""))
        self.assertNotIn("Traceback", err)
        self.assertEqual(len(err.strip().splitlines()), 1)

    def test_malformed(self):
        for text in ["garbage\n", "$timescale 1ns $end\n$var wire 1 ! SCL $end\n",
                     make_vcd("#abc\n1!\n"), make_vcd("#10\n?!\n"),
                     make_vcd("#20\n1!\n#10\n0!\n")]:
            with self.subTest(text=text[-20:]):
                code, out, err = self.run_cli(text)
                self.assertEqual((code, out), (1, ""))
                self.assertNotIn("Traceback", err)
                self.assertEqual(len(err.strip().splitlines()), 1)

    def test_unknown_identifier_code_ignored(self):
        # A change for an undeclared code is skipped; the clock still measures.
        v = make_vcd("#10\n1?\n" + clock(5000, 10000, 4), init_scl="0")
        self.assertEqual(self.run_cli(v)[:2], (0, "100000\n"))

    def test_duplicate_signal_name_is_error(self):
        extra = "$scope module u2 $end\n$var wire 1 % SCL $end\n$upscope $end\n"
        v = make_vcd(clock(5000, 10000, 4), extra_vars=extra, init_scl="0")
        code, out, err = self.run_cli(v)
        self.assertEqual((code, out), (1, ""))
        self.assertIn("duplicate", err)
        self.assertEqual(len(err.strip().splitlines()), 1)

    def test_bad_timescale(self):
        code, _, err = self.run_cli(make_vcd("#1\n1!\n", timescale="3 ns"))
        self.assertEqual(code, 1)
        self.assertIn("timescale", err)

    def test_usage_error_exit_2(self):
        code, _, _ = self.run_cli("", cmd="bogus")
        self.assertEqual(code, 2)


# One transaction at ~100 kHz, then a 400 kHz one containing a repeated START.
def two_transactions():
    b = []
    # Transaction 1 (100 kHz, period 10000): START at 1000, 4 clocks, STOP.
    b.append("#1000\n0\"\n")                       # START (SCL=1, SDA 1->0)
    b.append("#2000\n0!\n")
    b.append(clock(5000, 10000, 4))                # rises 5000..35000
    b.append("#60000\n0\"\n#61000\n1!\n#62000\n1\"\n")   # SDA low, SCL up, STOP
    # Transaction 2 (400 kHz, period 2500).
    b.append("#100000\n0\"\n")                     # START
    b.append("#100500\n0!\n")
    b.append(clock(101000, 2500, 4))               # rises 101000..108500
    # Repeated START: SDA high while SCL low, SCL high, SDA falls.
    b.append("#112000\n1\"\n#112500\n1!\n#113000\n0\"\n#113500\n0!\n")
    b.append(clock(120000, 2500, 4))               # rises 120000..127500
    b.append("#130000\n0\"\n#131000\n1!\n#132000\n1\"\n")  # STOP
    return "".join(b)


class LastTransaction(Base):
    def test_flag_selects_final_transaction(self):
        v = make_vcd(two_transactions())
        self.assertEqual(self.run_cli(v, "--last-transaction")[:2],
                         (0, "400000\n"))
        # Whole file mixes both transactions' clocks: not 400 kHz.
        code, out, _ = self.run_cli(v)
        self.assertEqual(code, 0)
        self.assertNotEqual(out, "400000\n")

    def test_repeated_start_is_inside_transaction(self):
        # One transaction: 5 rises at 100 kHz, repeated START, 3 rises at
        # 400 kHz.  Treated as one transaction the periods are 4x10000,
        # the Sr gap, 2x2500 -> median 10000 -> 100 kHz.  If the Sr restarted
        # (or ended) the window only the 400 kHz half would be measured.
        b = ("#1000\n0\"\n#1500\n0!\n" + clock(5000, 10000, 5)
             + "#60000\n1\"\n#61000\n1!\n#62000\n0\"\n#63000\n0!\n"
             + clock(70000, 2500, 3)
             + "#80000\n0\"\n#81000\n1!\n#82000\n1\"\n")
        v = make_vcd(b)
        self.assertEqual(self.run_cli(v, "--last-transaction")[:2],
                         (0, "100000\n"))

    def test_last_transaction_ignores_earlier_speed(self):
        # Last transaction is the 100 kHz one.
        b = ("#1000\n0\"\n#1500\n0!\n" + clock(2000, 2500, 4)
             + "#20000\n0\"\n#21000\n1!\n#22000\n1\"\n"
             + "#50000\n0\"\n#50500\n0!\n" + clock(51000, 10000, 4)
             + "#100000\n0\"\n#101000\n1!\n#102000\n1\"\n")
        self.assertEqual(self.run_cli(make_vcd(b), "--last-transaction")[1],
                         "100000\n")

    def test_no_start_is_error(self):
        v = make_vcd(clock(5000, 10000, 4), init_scl="0")
        code, out, err = self.run_cli(v, "--last-transaction")
        self.assertEqual((code, out), (1, ""))
        self.assertIn("START", err)

    def test_unterminated_last_transaction_runs_to_end(self):
        b = "#1000\n0\"\n#1500\n0!\n" + clock(2000, 10000, 4)
        code, out, _ = self.run_cli(make_vcd(b), "--last-transaction")
        self.assertEqual((code, out), (0, "100000\n"))

    def test_sda_fall_with_scl_low_is_not_start(self):
        # SDA falls while SCL low (data change): no START, so error.
        b = "#1000\n0!\n#2000\n0\"\n" + clock(5000, 10000, 3)
        code, out, err = self.run_cli(make_vcd(b), "--last-transaction")
        self.assertEqual((code, out), (1, ""))
        self.assertIn("no I2C START", err)

    def test_same_timestamp_scl_and_sda_order(self):
        # File order within a timestamp decides START: SDA falls first while
        # SCL still 1 -> START.  If SCL fell first, it would not be.
        start_first = "#1000\n0\"\n0!\n" + clock(5000, 10000, 3)
        scl_first = "#1000\n0!\n0\"\n" + clock(5000, 10000, 3)
        self.assertEqual(
            self.run_cli(make_vcd(start_first), "--last-transaction")[0], 0)
        self.assertEqual(
            self.run_cli(make_vcd(scl_first), "--last-transaction")[0], 1)


def recovery(first_sda_rise_t=None):
    # SDA stuck low from t=0; 5 SCL pulses; SDA released; then STOP-like rise.
    b = clock(10000, 10000, 5)                     # 5 rises, last fall at 60000
    b += "#70000\n1\"\n"                           # release
    b += "#80000\n0\"\n#85000\n1!\n#90000\n1\"\n"  # extra SCL rise + SDA rise after
    return b


class RisesBeforeRelease(Base):
    cmd = "scl-rises-before-sda-release"

    def test_recovery_counts_five(self):
        v = make_vcd(recovery(), init_sda="0", init_scl="0")
        code, out, _ = self.run_cli(v, cmd=self.cmd)
        self.assertEqual((code, out), (0, "5\n"))

    def test_initial_values_not_edges(self):
        # SCL=0 at dumpvars, 1 at #0 (initial), SDA 0 -> 1 at #0 too: none count.
        body = "#0\n1!\n1\"\n" + recovery()
        v = make_vcd(body, init_scl="0", init_sda="0")
        # SDA rise at #0 is not an edge, so the first real one is at 70000.
        self.assertEqual(self.run_cli(v, cmd=self.cmd)[1], "5\n")

    def test_same_timestamp_file_order(self):
        # 5 earlier pulses, then at t=70000 SDA rises and SCL rises together.
        base = clock(10000, 10000, 5)
        sda_first = base + "#70000\n1\"\n1!\n"
        scl_first = base + "#70000\n1!\n1\"\n"
        self.assertEqual(
            self.run_cli(make_vcd(sda_first, init_sda="0", init_scl="0"),
                         cmd=self.cmd)[1], "5\n")
        # SCL rise earlier in file than the SDA rise at the same timestamp:
        # it is "before" in processing order, so it is counted.
        self.assertEqual(
            self.run_cli(make_vcd(scl_first, init_sda="0", init_scl="0"),
                         cmd=self.cmd)[1], "6\n")

    def test_sda_never_rises(self):
        v = make_vcd(clock(10000, 10000, 5), init_sda="0", init_scl="0")
        code, out, err = self.run_cli(v, cmd=self.cmd)
        self.assertEqual((code, out), (1, ""))
        self.assertIn("SDA", err)
        self.assertEqual(len(err.strip().splitlines()), 1)

    def test_unknown_sda_rise_not_release(self):
        body = clock(10000, 10000, 2) + "#40000\nx\"\n#41000\n1\"\n#42000\n1!\n"
        v = make_vcd(body, init_sda="0", init_scl="0")
        # x->1 is not a clean edge; SDA never cleanly rises.
        code, _, _ = self.run_cli(v, cmd=self.cmd)
        self.assertEqual(code, 1)

    def test_unknown_scl_rise_not_counted(self):
        body = ("#1000\nx!\n#2000\n1!\n#3000\n0!\n#4000\n1!\n#5000\n0!\n"
                "#9000\n1\"\n")
        v = make_vcd(body, init_sda="0", init_scl="0")
        self.assertEqual(self.run_cli(v, cmd=self.cmd)[1], "1\n")

    def test_vector_ignored_and_missing_signal(self):
        extra = "$var wire 4 # nib [3:0] $end\n"
        v = make_vcd("#5\nb1010 #\n" + recovery(), extra_vars=extra, init_sda="0",
                      init_scl="0")
        self.assertEqual(self.run_cli(v, cmd=self.cmd)[1], "5\n")
        head = ("$timescale 1ns $end\n$var wire 1 ! SCL $end\n"
                "$enddefinitions $end\n#0\n0!\n")
        code, _, err = self.run_cli(head, cmd=self.cmd)
        self.assertEqual(code, 1)
        self.assertIn("SDA", err)


class WokwiShape(Base):
    """Shape of a real Wokwi logic-analyzer file: eight scalar wires in
    `$scope module logic`, no $dumpvars, and every initial value written as its
    own `#0` block (SDA and SCL go 0 then 1 at #0, i.e. the pull-up settling)."""

    HEAD = (
        "$version Generated by Wokwi.com $end\n$timescale 1ns $end\n"
        "$scope module logic $end\n$var wire 1 ! SDA $end\n"
        "$var wire 1 \" SCL $end\n$var wire 1 # SCK $end\n$upscope $end\n"
        "$enddefinitions $end\n"
        "#0\n0!\n#0\n0\"\n#0\n0#\n#0\n1\"\n#0\n1!\n"
    )

    def test_t0_pullup_rise_is_not_an_edge(self):
        # SCL: 0 -> 1 at #0 (initial), then real rises at 10000 and 20000.
        body = "#5000\n0\"\n#10000\n1\"\n#15000\n0\"\n#20000\n1\"\n"
        self.assertEqual(self.run_cli(self.HEAD + body)[:2], (0, "100000\n"))

    def test_t0_sda_rise_is_not_the_release(self):
        # SDA's 0 -> 1 at #0 must not end the count; the real release is at 70000.
        body = "#5000\n0\"\n" + clock(10000, 10000, 5, scl="\"") + "#70000\n0!\n#80000\n1!\n"
        self.assertEqual(self.run_cli(self.HEAD + body,
                                      cmd="scl-rises-before-sda-release")[:2],
                         (0, "5\n"))


def trace_vcd(changes, names=("A", "B"), timescale="1 ns", tick_ns=1):
    """Synthetic VCD with 1-bit signals `names` (codes 'a', 'b', ...), all low
    at t = 0.  `changes` is a list of (time_us, name, value) in time order."""
    codes = {n: chr(ord("a") + i) for i, n in enumerate(names)}
    head = "$timescale %s $end\n$scope module top $end\n" % timescale
    for n in names:
        head += "$var wire 1 %s %s $end\n" % (codes[n], n)
    head += "$upscope $end\n$enddefinitions $end\n$dumpvars\n"
    head += "".join("0%s\n" % codes[n] for n in names) + "$end\n"
    body, last = "", None
    for t_us, n, v in changes:
        t = int(round(t_us * 1000 / tick_ns))
        if t != last:
            body += "#%d\n" % t
            last = t
        body += "%s%s\n" % (v, codes[n])
    return head + body


def pulse_changes(name, rises_us, width_us=100):
    out = []
    for t in rises_us:
        out += [(t, name, "1"), (t + width_us, name, "0")]
    return out


class TraceTools(Base):
    def test_period_stats_counts_first_rise_per_period(self):
        # Plan edges 0, 10000, 10300 (a resume), 20010, 30000 us, shifted by
        # 1000 us because a rise at t = 0 is initial state, not an edge.
        off = 1000
        rises = [off + t for t in (0, 10000, 10300, 20010, 30000)]
        v = trace_vcd(pulse_changes("A", rises))
        code, out, _ = self.run_cli(
            v, "--channel", "A", "--nominal-us", "10000",
            "--min-gap-us", "5000", cmd="period-stats")
        self.assertEqual(code, 0)
        kv = dict(line.split("=") for line in out.split())
        self.assertEqual(kv["n"], "4")
        self.assertEqual(kv["max_grid_dev_us"], "10.000")
        self.assertEqual(kv["min_us"], "9990.000")
        self.assertEqual(kv["max_us"], "10010.000")
        self.assertEqual(kv["mean_us"], "10000.000")

    def test_latency_excludes_when_target_already_high(self):
        ch = (pulse_changes("A", [100]) + [(150, "B", "1"), (200, "B", "0")]
              + [(300, "B", "1")] + pulse_changes("A", [350], 20)
              + [(500, "B", "0")] + pulse_changes("A", [600])
              + [(640, "B", "1"), (700, "B", "0")])
        ch.sort(key=lambda c: c[0])
        code, out, _ = self.run_cli(trace_vcd(ch), "--from", "A", "--to", "B",
                                    cmd="latency")
        self.assertEqual(code, 0)
        kv = dict(line.split("=") for line in out.split())
        self.assertEqual(kv, {"n": "2", "excluded": "1", "min_us": "40.000",
                              "max_us": "50.000", "mean_us": "45.000"})

    def test_high_durations_stats(self):
        ch = (pulse_changes("A", [100], 10) + pulse_changes("A", [200], 30)
              + pulse_changes("A", [400], 20))
        code, out, _ = self.run_cli(trace_vcd(ch), "--channel", "A",
                                    cmd="high-durations")
        self.assertEqual(code, 0)
        kv = dict(line.split("=") for line in out.split())
        self.assertEqual(kv, {"n": "3", "min_us": "10.000", "max_us": "30.000",
                              "mean_us": "20.000"})

    def test_find_preemption_first_match_and_none(self):
        # Low falls at 500 but high rises 5 us later: outside 2000 ns.
        # Second pair: low falls at 1000, high rises 1.5 us later: a match.
        ch = [(100, "B", "1"), (500, "B", "0"), (505, "A", "1"),
              (510, "A", "0"), (900, "B", "1"), (1000, "B", "0"),
              (1001.5, "A", "1"), (1100, "A", "0")]
        v = trace_vcd(ch)
        code, out, _ = self.run_cli(v, "--high", "A", "--low", "B",
                                    "--within-ns", "2000",
                                    cmd="find-preemption")
        self.assertEqual((code, out), (0, "t_ns=1001500\n"))
        code, out, _ = self.run_cli(v, "--high", "A", "--low", "B",
                                    "--within-ns", "1000",
                                    cmd="find-preemption")
        self.assertEqual((code, out), (1, ""))

    def test_trace_diagram_wires_match_channel_names(self):
        import json
        root = os.path.dirname(os.path.dirname(os.path.dirname(
            os.path.abspath(__file__))))
        with open(os.path.join(root, "sim", "diagram-trace.json")) as f:
            trace = json.load(f)
        with open(os.path.join(root, "sim", "diagram.json")) as f:
            base = json.load(f)
        analyzers = [p for p in trace["parts"]
                     if p["type"] == "wokwi-logic-analyzer"]
        self.assertEqual(len(analyzers), 1)
        names = analyzers[0]["attrs"]["channelNames"].split(",")
        self.assertEqual(names, ["T_COMMS", "T_CONTROL", "T_SENSOR",
                                 "T_STORAGE", "T_RXISR", "RX", "TX", "SCL"])
        pins = ["GP10", "GP11", "GP12", "GP13", "GP14", "GP1", "GP0", "GP5"]
        wires = {c[0]: c[1] for c in trace["connections"]}
        aid = analyzers[0]["id"]
        for k, pin in enumerate(pins):
            self.assertEqual(wires["%s:D%d" % (aid, k)], "pico:" + pin)

        # Everything but the analyzer channel names and D0-D7 wires is as in
        # diagram.json.
        def strip(d):
            parts = [dict(p, attrs={}) if p["type"] == "wokwi-logic-analyzer"
                     else p for p in d["parts"]]
            conns = [c for c in d["connections"]
                     if not c[0].startswith(aid + ":D")]
            return parts, conns
        self.assertEqual(strip(trace), strip(base))


def kv_of(out):
    return dict(line.split("=") for line in out.split())


class TraceToolsFixRound1(Base):
    def preempt(self, changes, within="2000"):
        return self.run_cli(trace_vcd(changes), "--high", "A", "--low", "B",
                            "--within-ns", within, cmd="find-preemption")

    def test_preemption_high_rises_before_low_falls(self):
        ch = [(100, "B", "1"), (500, "A", "1"), (501.5, "B", "0"),
              (600, "A", "0")]
        self.assertEqual(self.preempt(ch)[:2], (0, "t_ns=500000\n"))

    def test_preemption_low_falls_before_high_rises(self):
        ch = [(100, "B", "1"), (500, "B", "0"), (501.5, "A", "1"),
              (600, "A", "0")]
        self.assertEqual(self.preempt(ch)[:2], (0, "t_ns=501500\n"))

    def test_preemption_gap_exactly_the_bound_matches(self):
        for ch in ([(100, "B", "1"), (500, "B", "0"), (502, "A", "1")],
                   [(100, "B", "1"), (500, "A", "1"), (502, "B", "0")]):
            self.assertEqual(self.preempt(ch)[0], 0)

    def test_preemption_gap_one_ns_over_the_bound_is_no_match(self):
        for ch in ([(100, "B", "1"), (500, "B", "0"), (502.001, "A", "1")],
                   [(100, "B", "1"), (500, "A", "1"), (502.001, "B", "0")]):
            self.assertEqual(self.preempt(ch)[:2], (1, ""))

    def test_preemption_reports_first_in_time_at_the_high_rise(self):
        # First candidate: high rises at 1000, low falls 1.5 us later (the
        # low fall time would be 1001500).  Second: later, other order.
        ch = [(100, "B", "1"), (1000, "A", "1"), (1001.5, "B", "0"),
              (1100, "A", "0"), (1500, "B", "1"), (2000, "B", "0"),
              (2000.5, "A", "1")]
        self.assertEqual(self.preempt(ch)[:2], (0, "t_ns=1000000\n"))

    def test_timescale_does_not_change_microsecond_output(self):
        ch = (pulse_changes("A", [100, 10100, 20100], 30)
              + [(160, "B", "1"), (170, "B", "0"), (10150, "B", "1"),
                 (10160, "B", "0"), (20180, "B", "1"), (20190, "B", "0")])
        ch.sort(key=lambda c: c[0])
        cmds = [("latency", ["--from", "A", "--to", "B"]),
                ("high-durations", ["--channel", "A"]),
                ("period-stats", ["--channel", "A", "--nominal-us", "10000",
                                  "--min-gap-us", "5000"])]
        for cmd, args in cmds:
            ref = self.run_cli(trace_vcd(ch), *args, cmd=cmd)
            self.assertEqual(ref[0], 0)
            for ts, tick in (("10 ns", 10), ("1 us", 1000)):
                got = self.run_cli(trace_vcd(ch, timescale=ts, tick_ns=tick),
                                   *args, cmd=cmd)
                self.assertEqual(got[:2], ref[:2], (cmd, ts))
        # Sanity: the reference really measured something.
        self.assertEqual(kv_of(self.run_cli(
            trace_vcd(ch), "--from", "A", "--to", "B", cmd="latency")[1])["n"],
            "3")

    def test_period_stats_min_gap_boundary(self):
        # Gap of exactly min-gap counts; 4999 us after the counted edge does not.
        ch = pulse_changes("A", [1000, 6000, 10999, 16000], 10)
        code, out, _ = self.run_cli(
            trace_vcd(ch), "--channel", "A", "--nominal-us", "5000",
            "--min-gap-us", "5000", cmd="period-stats")
        kv = kv_of(out)
        self.assertEqual((kv["n"], kv["min_us"], kv["max_us"]),
                         ("3", "5000.000", "10000.000"))

    def test_period_stats_grid_is_anchored_at_first_edge(self):
        # Offsets from the first-edge grid are 0, -100 and +200 us, so the
        # worst deviation is 200 us.  Anchored at the second or the last edge
        # it would be 300 us.
        ch = pulse_changes("A", [1000, 10900, 21200], 10)
        _, out, _ = self.run_cli(
            trace_vcd(ch), "--channel", "A", "--nominal-us", "10000",
            "--min-gap-us", "5000", cmd="period-stats")
        self.assertEqual(kv_of(out)["max_grid_dev_us"], "200.000")

    def test_latency_warns_on_unmatched_from_rise(self):
        ch = pulse_changes("A", [100, 300]) + [(150, "B", "1"), (160, "B", "0")]
        ch.sort(key=lambda c: c[0])
        code, out, err = self.run_cli(trace_vcd(ch), "--from", "A", "--to", "B",
                                      cmd="latency")
        self.assertEqual(code, 0)
        self.assertEqual(set(kv_of(out)),
                         {"n", "excluded", "min_us", "max_us", "mean_us"})
        self.assertEqual(err, "vcd_tool: warning: 1 rising edge(s) of A had "
                              "no later B rise\n")

    def test_high_durations_warns_on_pulse_still_high_at_end(self):
        ch = pulse_changes("A", [100], 10) + [(300, "A", "1")]
        code, out, err = self.run_cli(trace_vcd(ch), "--channel", "A",
                                      cmd="high-durations")
        self.assertEqual(code, 0)
        self.assertEqual(set(kv_of(out)), {"n", "min_us", "max_us", "mean_us"})
        self.assertEqual(err, "vcd_tool: warning: A was still high at the end "
                              "of the capture; that pulse is not counted\n")

    def test_no_warning_when_nothing_is_dropped(self):
        ch = pulse_changes("A", [100], 10)
        self.assertEqual(self.run_cli(trace_vcd(ch), "--channel", "A",
                                      cmd="high-durations")[2], "")


class ParseSignals(unittest.TestCase):
    def test_extra_channel_and_timescale(self):
        text = make_vcd("#10\n0!\n#20\n1$\n", timescale="10 ns",
                        extra_vars="$var wire 1 $ CS $end\n")
        with tempfile.NamedTemporaryFile("w", suffix=".vcd", delete=False) as f:
            f.write(text)
        try:
            scale, events = vcd_tool.parse_signals(f.name, ("SCL", "SDA", "CS"))
            self.assertAlmostEqual(scale, 1e-8)
            self.assertIn((200e-9, "CS", "1"), [(round(t, 12), n, v) for t, n, v in events])
            with self.assertRaises(vcd_tool.VcdError):
                vcd_tool.parse_signals(f.name, ("SCL", "NOPE"))
        finally:
            os.unlink(f.name)


if __name__ == "__main__":
    unittest.main()
