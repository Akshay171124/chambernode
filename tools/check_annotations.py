#!/usr/bin/env python3
"""Checks used by check_captures.sh (stdlib only; run with python3 -I).

    check_annotations.py annotations <decoded.txt> <expected ';'-list>
    check_annotations.py initial-values <vcd>

annotations: every expected item must appear, in order, as the text of a
sigrok annotation line ("<decoder-id>: <text>"); other lines in between are
allowed.  An item written "@frames:<name>" expands to the bytes of the COBS wire
frame <name> in tests/vectors/frames.json, as upper-case hex pairs.

initial-values: the VCD must give both SCL and SDA at least one value change at
#0 (Wokwi writes #0 value changes, no $dumpvars).  Without them the first edge
would be silently lost.
"""
import json
import os
import re
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")


def expand(spec):
    items = []
    for item in spec.split(";"):
        item = item.strip()
        if item.startswith("@frames:"):
            name = item[len("@frames:"):]
            with open(os.path.join(ROOT, "tests", "vectors", "frames.json")) as f:
                cases = {c["name"]: c for c in json.load(f)["cases"]}
            wire = cases[name]["wire_hex"].upper()
            items.extend(wire[i:i + 2] for i in range(0, len(wire), 2))
        elif item:
            items.append(item)
    return items


def match_in_order(lines, items):
    """Return None if all items match in order, else the first unmatched item."""
    texts = [ln.split(": ", 1)[1] if ": " in ln else ln for ln in lines]
    pos = 0
    for item in items:
        while pos < len(texts) and texts[pos] != item:
            pos += 1
        if pos == len(texts):
            return item
        pos += 1
    return None


def initial_values(path):
    """Return the set of SCL/SDA names with a value change at #0, or raise ValueError."""
    with open(path, encoding="ascii", errors="replace") as f:
        tokens = f.read().split()
    codes = {}
    i = 0
    while i < len(tokens):
        if tokens[i] == "$var":
            # $var <type> <size> <code> <name> $end
            vtype, size, code, name = tokens[i + 1:i + 5]
            if name in ("SCL", "SDA"):
                if size != "1":
                    raise ValueError("%s is not a scalar (size %s)" % (name, size))
                codes[code] = name
            i += 5
        else:
            i += 1
    if sorted(codes.values()) != ["SCL", "SDA"]:
        raise ValueError("SCL/SDA $var not both found: %r" % sorted(codes.values()))
    if "$timescale" not in tokens or tokens[tokens.index("$timescale") + 1:][:2] != ["1ns", "$end"]:
        raise ValueError("timescale is not 1ns")
    seen, t = set(), None
    for tok in tokens:
        if re.fullmatch(r"#\d+", tok):
            t = int(tok[1:])
            if t > 0:
                break
        elif t == 0 and re.fullmatch(r"[01xzXZ].+", tok) and tok[1:] in codes:
            seen.add(codes[tok[1:]])
    return seen


def main(argv):
    if len(argv) == 4 and argv[1] == "annotations":
        with open(argv[2]) as f:
            lines = f.read().splitlines()
        missing = match_in_order(lines, expand(argv[3]))
        if missing is not None:
            print("expected annotation not found (in order): %r" % missing, file=sys.stderr)
            return 1
        return 0
    if len(argv) == 3 and argv[1] == "initial-values":
        try:
            seen = initial_values(argv[2])
        except ValueError as e:
            print(e, file=sys.stderr)
            return 1
        if seen != {"SCL", "SDA"}:
            print("no #0 value change for %s" % sorted({"SCL", "SDA"} - seen), file=sys.stderr)
            return 1
        return 0
    print(__doc__, file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
