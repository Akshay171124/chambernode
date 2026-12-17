#!/usr/bin/env python3
"""Measure I2C timing in VCD files written by Wokwi's logic analyzer.

Standard library only.  Usage:
    python3 -I tools/vcd_tool.py scl-freq <vcd> [--last-transaction]
    python3 -I tools/vcd_tool.py scl-rises-before-sda-release <vcd>
    python3 -I tools/vcd_tool.py period-stats <vcd> --channel NAME
        --nominal-us N --min-gap-us N
    python3 -I tools/vcd_tool.py latency <vcd> --from NAME --to NAME
    python3 -I tools/vcd_tool.py high-durations <vcd> --channel NAME
    python3 -I tools/vcd_tool.py find-preemption <vcd> --high NAME --low NAME
        --within-ns N

The last four are the Phase 2 trace-pin measurements.  They print key=value
lines with times in microseconds rounded to 3 decimals, computed from integer
picosecond times (so any declared $timescale works).

max_grid_dev_us (period-stats) is the distance from each counted edge to the
nearest point of a grid of period --nominal-us anchored at the first counted
edge, maximised over the edges.  It is therefore capped at nominal/2, and an
off-grid first edge shifts the whole grid.

latency and high-durations print a warning on stderr (stdout is unchanged)
when a rising edge cannot be measured because the capture ends first.

Parsing follows IEEE 1364 section 18 (VCD): header keyword sections, scalar
value changes (`1!`), `#<time>` lines, vector/real changes (ignored).

Edge rules
  * Values at t = 0 (in $dumpvars or as `#0` changes) are initial state, not
    edges.  An edge is a 0->1 or 1->0 change at t > 0.
  * x/z are unknown.  A change out of or into an unknown value is not a clean
    edge (but it does update the tracked level).

Same-timestamp rule
  Value changes are processed strictly in file order, one at a time, and each
  change sees the state left by the previous ones, even at the same
  timestamp.  Consequences:
    * START (SDA 1->0 while SCL = 1) is only recognised if the SDA change
      comes before any SCL fall at that timestamp; STOP likewise needs SDA's
      rise to precede an SCL fall.
    * scl-rises-before-sda-release counts an SCL rise that shares the
      timestamp of the first SDA rise only if the SCL change is earlier in
      the file.
"""
import argparse
import re
import statistics
import sys

SIGNALS = ("SCL", "SDA")
_TIMESCALE_UNITS = {"s": 1.0, "ms": 1e-3, "us": 1e-6, "ns": 1e-9,
                    "ps": 1e-12, "fs": 1e-15}


class VcdError(Exception):
    pass


def _parse_timescale(tokens):
    m = re.fullmatch(r"(\d+)\s*([a-z]+)", "".join(tokens))
    if not m or m.group(1) not in ("1", "10", "100") \
            or m.group(2) not in _TIMESCALE_UNITS:
        raise VcdError("unsupported $timescale %r" % " ".join(tokens))
    return int(m.group(1)) * _TIMESCALE_UNITS[m.group(2)]


def parse(path):
    """Return a list of (time_s, signal_name, value) for SCL/SDA, in file order.

    value is '0', '1' or 'u' (unknown).  Changes at t = 0 are included; callers
    treat them as initial state.
    """
    return parse_signals(path, SIGNALS)[1]


def parse_signals(path, signals):
    """Return (timescale_s, events) for the named scalar signals.

    Same event format as parse(); every name in `signals` must be present.
    tools/render_capture.py uses this to read all eight analyzer channels.
    """
    try:
        with open(path, encoding="ascii", errors="replace") as f:
            tokens = f.read().split()
    except OSError as e:
        raise VcdError("cannot read %s: %s" % (path, e.strerror or e))

    scale = None
    codes = {}  # identifier code -> signal name (scalar SCL/SDA only)
    i, n = 0, len(tokens)
    while i < n and tokens[i] != "$enddefinitions":
        tok = tokens[i]
        if tok.startswith("$"):
            j = i + 1
            while j < n and tokens[j] != "$end":
                j += 1
            if j >= n:
                raise VcdError("unterminated %s section" % tok)
            body = tokens[i + 1:j]
            if tok == "$timescale":
                scale = _parse_timescale(body)
            elif tok == "$var":
                if len(body) < 4:
                    raise VcdError("malformed $var")
                size, code, ref = body[1], body[2], body[3]
                if ref in signals and size == "1":
                    if ref in codes.values():
                        raise VcdError("duplicate signal name %s" % ref)
                    codes[code] = ref
            i = j + 1
        else:
            raise VcdError("unexpected %r in header" % tok)
    if i >= n:
        raise VcdError("no $enddefinitions in file")
    if scale is None:
        raise VcdError("no $timescale in file")
    i += 1
    if i < n and tokens[i] == "$end":
        i += 1
    names = set(codes.values())
    for s in signals:
        if s not in names:
            raise VcdError("signal %s not found" % s)

    events = []
    t = 0.0
    last_ticks = 0
    while i < n:
        tok = tokens[i]
        i += 1
        c = tok[0]
        if c == "#":
            if not tok[1:].isdigit():
                raise VcdError("bad timestamp %r" % tok)
            ticks = int(tok[1:])
            if ticks < last_ticks:
                raise VcdError("timestamps go backwards at %r" % tok)
            last_ticks = ticks
            t = ticks * scale
        elif c == "$":
            if tok in ("$dumpvars", "$dumpall", "$dumpon", "$dumpoff", "$end"):
                continue  # contents are ordinary value changes
            while i < n and tokens[i] != "$end":  # $comment etc.
                i += 1
            i += 1
        elif c in "bBrR":
            i += 1  # skip identifier code
        elif c in "01xXzZ":
            code = tok[1:]
            if not code:
                raise VcdError("scalar change %r has no identifier" % tok)
            if code in codes:  # changes of other signals are ignored
                events.append((t, codes[code], c if c in "01" else "u"))
        else:
            raise VcdError("unrecognised token %r" % tok)
    return scale, events


def edges(events):
    """Yield (index, time, name, old, new) for every clean edge at t > 0."""
    state = {}
    for idx, (t, name, v) in enumerate(events):
        old = state.get(name)
        state[name] = v
        if t > 0 and old in ("0", "1") and v in ("0", "1") and old != v:
            yield idx, t, name, old, v


def scl_freq(events, last_transaction):
    lo, hi = 0, len(events)
    if last_transaction:
        lo, hi = _last_transaction(events)
    rises = [t for idx, t, name, _, new in edges(events)
             if name == "SCL" and new == "1" and lo <= idx < hi]
    if len(rises) < 2:
        raise VcdError("fewer than 2 SCL rising edges in range (found %d)"
                       % len(rises))
    periods = [b - a for a, b in zip(rises, rises[1:])]
    median = statistics.median(periods)
    if median <= 0:
        raise VcdError("zero SCL period")
    return int(round(1.0 / median))


def _last_transaction(events):
    """Event-index range [start, end) of the final START..STOP transaction.

    A repeated START (SDA 1->0 with SCL = 1 while already inside a
    transaction) does not close or restart it.  A transaction with no STOP
    runs to the end of the file.
    """
    state = {}
    start = end = None
    open_ = False
    for idx, (t, name, v) in enumerate(events):
        old = state.get(name)
        state[name] = v
        if name != "SDA" or t <= 0 or old not in ("0", "1") \
                or v not in ("0", "1") or old == v:
            continue
        if state.get("SCL") != "1":
            continue
        if old == "1" and v == "0":
            if not open_:
                start, end, open_ = idx, len(events), True
        elif open_:
            end, open_ = idx + 1, False
    if start is None:
        raise VcdError("no I2C START found")
    return start, end


def rises_before_release(events):
    count = 0
    for _, t, name, _, new in edges(events):
        if name == "SDA" and new == "1":
            return count
        if name == "SCL" and new == "1":
            count += 1
    raise VcdError("SDA never rises after t=0")


def _ps(t_s):
    """Seconds (as parsed) to integer picoseconds."""
    return int(round(t_s * 1e12))


def _us(ps):
    return "%.3f" % (ps / 1e6)


def _trace_events(path, names):
    return [(_ps(t), name, v) for t, name, v in parse_signals(path, names)[1]]


def _rises(events, name):
    return [t for _, t, n, _, new in edges(events) if n == name and new == "1"]


def _stats(prefix, values):
    return ["%smin_us=%s" % (prefix, _us(min(values))),
            "%smax_us=%s" % (prefix, _us(max(values))),
            "%smean_us=%s" % (prefix, _us(sum(values) / len(values)))]


def period_stats(events, name, nominal_us, min_gap_us):
    nominal, gap = round(nominal_us * 1e6), round(min_gap_us * 1e6)
    if nominal <= 0:
        raise VcdError("--nominal-us must be positive")
    counted = []
    for t in _rises(events, name):
        if not counted or t - counted[-1] >= gap:
            counted.append(t)
    if len(counted) < 2:
        raise VcdError("fewer than 2 counted rising edges on %s (found %d)"
                       % (name, len(counted)))
    periods = [b - a for a, b in zip(counted, counted[1:])]
    first = counted[0]
    dev = max(abs(t - first - ((t - first + nominal // 2) // nominal) * nominal)
              for t in counted)
    return (["n=%d" % len(counted)] + _stats("", periods)
            + ["max_grid_dev_us=%s" % _us(dev)])


def latency(events, src, dst, warnings):
    state, pending, lat, excluded = {}, [], [], 0
    clean = {idx: (t, n, new) for idx, t, n, _, new in edges(events)}
    for idx, (_, n, v) in enumerate(events):
        edge = clean.get(idx)
        if edge and edge[2] == "1":
            if n == src:
                if state.get(dst) == "1":
                    excluded += 1
                else:
                    pending.append(edge[0])
            elif n == dst:
                lat += [edge[0] - t0 for t0 in pending]
                pending = []
        state[n] = v
    if not lat:
        raise VcdError("no %s rising edge followed by a %s rising edge"
                       % (src, dst))
    if pending:
        warnings.append("%d rising edge(s) of %s had no later %s rise"
                        % (len(pending), src, dst))
    return ["n=%d" % len(lat), "excluded=%d" % excluded] + _stats("", lat)


def high_durations(events, name, warnings):
    rise, durs = None, []
    for _, t, n, _, new in edges(events):
        if n != name:
            continue
        if new == "1":
            rise = t
        elif rise is not None:
            durs.append(t - rise)
            rise = None
    if not durs:
        raise VcdError("no complete high pulse on %s" % name)
    if rise is not None:
        warnings.append("%s was still high at the end of the capture; "
                        "that pulse is not counted" % name)
    return ["n=%d" % len(durs)] + _stats("", durs)


def find_preemption(events, high, low, within_ns):
    """First rise of `high` within +/- within_ns of a fall of `low`."""
    bound = round(within_ns * 1000)
    falls = [t for _, t, n, _, new in edges(events) if n == low and new == "0"]
    for t in _rises(events, high):
        if any(abs(t - f) <= bound for f in falls):
            return ["t_ns=%d" % round(t / 1000)]
    return None


def _trace_command(args, warnings):
    if args.cmd == "period-stats":
        ev = _trace_events(args.vcd, (args.channel,))
        return period_stats(ev, args.channel, args.nominal_us, args.min_gap_us)
    if args.cmd == "latency":
        ev = _trace_events(args.vcd, (args.src, args.dst))
        return latency(ev, args.src, args.dst, warnings)
    if args.cmd == "high-durations":
        ev = _trace_events(args.vcd, (args.channel,))
        return high_durations(ev, args.channel, warnings)
    ev = _trace_events(args.vcd, (args.high, args.low))
    return find_preemption(ev, args.high, args.low, args.within_ns)


def main(argv=None):
    ap = argparse.ArgumentParser(prog="vcd_tool.py", description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("scl-freq", help="median SCL frequency in Hz")
    p.add_argument("vcd")
    p.add_argument("--last-transaction", action="store_true",
                   help="measure only the final START..STOP transaction")
    p = sub.add_parser("scl-rises-before-sda-release",
                       help="count SCL rising edges before the first SDA rise")
    p.add_argument("vcd")
    p = sub.add_parser("period-stats",
                       help="period statistics of a trace channel; max_grid_dev_us is the "
                            "distance to the nearest point of a grid anchored at the "
                            "first counted edge (at most nominal/2)")
    p.add_argument("vcd")
    p.add_argument("--channel", required=True)
    p.add_argument("--nominal-us", type=float, required=True)
    p.add_argument("--min-gap-us", type=float, required=True,
                   help="ignore rising edges closer than this to the last counted one")
    p = sub.add_parser("latency",
                       help="time from each rising edge of --from to the next of --to")
    p.add_argument("vcd")
    p.add_argument("--from", dest="src", required=True)
    p.add_argument("--to", dest="dst", required=True)
    p = sub.add_parser("high-durations",
                       help="statistics of the high pulses of a channel")
    p.add_argument("vcd")
    p.add_argument("--channel", required=True)
    p = sub.add_parser("find-preemption",
                       help="first time LOW falls and HIGH rises within a bound")
    p.add_argument("vcd")
    p.add_argument("--high", required=True)
    p.add_argument("--low", required=True)
    p.add_argument("--within-ns", type=float, required=True)
    args = ap.parse_args(argv)
    try:
        if args.cmd in ("period-stats", "latency", "high-durations",
                        "find-preemption"):
            warnings = []
            lines = _trace_command(args, warnings)
            for w in warnings:
                print("vcd_tool: warning: %s" % w, file=sys.stderr)
            if lines is None:
                print("vcd_tool: no preemption found", file=sys.stderr)
                return 1
            print("\n".join(lines))
            return 0
        events = parse(args.vcd)
        if args.cmd == "scl-freq":
            result = scl_freq(events, args.last_transaction)
        else:
            result = rises_before_release(events)
    except VcdError as e:
        print("vcd_tool: error: %s" % e, file=sys.stderr)
        return 1
    print(result)
    return 0


if __name__ == "__main__":
    sys.exit(main())
