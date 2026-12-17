#!/usr/bin/env python3
"""Measure I2C timing in VCD files written by Wokwi's logic analyzer.

Standard library only.  Usage:
    python3 -I tools/vcd_tool.py scl-freq <vcd> [--last-transaction]
    python3 -I tools/vcd_tool.py scl-rises-before-sda-release <vcd>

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
    args = ap.parse_args(argv)
    try:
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
