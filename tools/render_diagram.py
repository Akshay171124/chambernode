#!/usr/bin/env python3
"""Render sim/diagram.json (the Wokwi simulation diagram) as a wiring SVG.

Standard library only.  Usage:
    python3 -I tools/render_diagram.py [--diagram FILE] [--out FILE]

Defaults: sim/diagram.json -> docs/figures/wiring.svg.

This is a block diagram generated from the JSON, not a screenshot and not
Wokwi's board art.  The Pico sits in the middle.  Instruments (the serial
monitor and the logic analyzer) are on its left and the simulated chips on its
right.  Every connection in the file is one wire between a part pin and a
Pico pin, drawn in the colour the file gives it, with both pin names shown.
A pin that has wires to parts on both sides appears on both sides of the Pico
box.  Output is a pure function of the JSON.
"""
import argparse
import json
import os
import sys
from xml.sax.saxutils import escape

FRIENDLY = {
    "wokwi-pi-pico": "Raspberry Pi Pico (RP2040)",
    "chip-bme280": "BME280 model (custom chip)",
    "chip-w25q": "W25Q model (custom chip)",
    "chip-bus-jammer": "Bus jammer (custom fault chip)",
    "wokwi-logic-analyzer": "Logic analyzer",
    "$serialMonitor": "Serial monitor (host link)",
}
LEFT_TYPES = ("wokwi-logic-analyzer", "$serialMonitor")
COLORS = {"green": "#2e9e44", "blue": "#2563d6", "orange": "#f08a00",
          "red": "#d62728", "black": "#222222", "purple": "#8e44ad",
          "gray": "#8a8a8a", "grey": "#8a8a8a", "yellow": "#d4b000",
          "brown": "#8c564b", "white": "#bbbbbb", "cyan": "#17a2b8",
          "magenta": "#c2308c"}
FOOTER = ("Generated from sim/diagram.json (the Wokwi simulation diagram). "
          "Not a screenshot.")

W = 1400
PITCH = 22
HEAD = 46
GAP = 34
BOX_W = 250
PICO_W = 280
LEFT_X = 40
PICO_X = (W - PICO_W) // 2
RIGHT_X = W - 40 - BOX_W
TOP = 96


class DiagramError(Exception):
    pass


def load(path):
    try:
        with open(path, encoding="utf-8") as fh:
            data = json.load(fh)
    except (OSError, ValueError) as e:
        raise DiagramError("cannot read %s: %s" % (path, e))
    for key in ("parts", "connections"):
        if not isinstance(data.get(key), list):
            raise DiagramError("%s: no %s list" % (path, key))
    return data


def split_pin(ref):
    part, _, pin = ref.partition(":")
    if not pin:
        raise DiagramError("bad pin reference %r" % ref)
    return part, pin


def model(data):
    """Work out the parts, sides and wires.

    Returns (pico_id, parts, wires).  parts is [dict(id, type, label, side,
    pins)] for every non-Pico part; wires is [dict(part, pin, pico_pin, color,
    side)] in file order.
    """
    pico = next((p for p in data["parts"] if p["type"] == "wokwi-pi-pico"), None)
    if pico is None:
        raise DiagramError("no wokwi-pi-pico part")
    types = {p["id"]: p["type"] for p in data["parts"]}
    order = [p["id"] for p in data["parts"] if p["id"] != pico["id"]]
    wires = []
    for conn in data["connections"]:
        a, b = split_pin(conn[0]), split_pin(conn[1])
        color = conn[2] if len(conn) > 2 else ""
        if a[0] == pico["id"]:
            a, b = b, a
        if b[0] != pico["id"]:
            raise DiagramError("connection %s - %s does not touch the Pico"
                               % (conn[0], conn[1]))
        if a[0] not in types:
            types[a[0]] = a[0]  # pseudo part such as $serialMonitor
            order.insert(0, a[0])
        wires.append({"part": a[0], "pin": a[1], "pico_pin": b[1],
                      "color": color})
    parts = []
    for pid in order:
        ptype = types[pid]
        side = "left" if ptype in LEFT_TYPES else "right"
        pins = []
        for w in wires:
            if w["part"] == pid and w["pin"] not in pins:
                pins.append(w["pin"])
        label = FRIENDLY.get(ptype, ptype)
        parts.append({"id": pid, "type": ptype, "label": label, "side": side,
                      "pins": pins})
    for w in wires:
        w["side"] = next(p["side"] for p in parts if p["id"] == w["part"])
    return pico["id"], parts, wires


def attrs_of(data, pid):
    for p in data["parts"]:
        if p["id"] == pid:
            return p.get("attrs") or {}
    return {}


def variant_notes(base, other_path, name):
    """One sentence on how a fault variant differs from the base diagram."""
    other = load(other_path)
    base_ids = {p["id"]: p for p in base["parts"]}
    notes = []
    for p in other["parts"]:
        if p["id"] not in base_ids:
            attrs = ", ".join("%s=%s" % kv for kv in sorted((p.get("attrs") or {}).items()))
            wired = ", ".join("%s to pico:%s" % (c[0].split(":")[1], c[1].split(":")[1])
                              for c in other["connections"]
                              if c[0].split(":")[0] == p["id"])
            notes.append("adds %s (%s%s)%s" % (
                p["id"], FRIENDLY.get(p["type"], p["type"]),
                "; " + attrs if attrs else "",
                ", wired " + wired if wired else ""))
        elif (p.get("attrs") or {}) != (base_ids[p["id"]].get("attrs") or {}):
            attrs = ", ".join("%s=%s" % kv for kv in sorted((p.get("attrs") or {}).items()))
            notes.append("sets %s attrs %s" % (p["id"], attrs))
    base_conns = {tuple(c[:2]) for c in base["connections"]}
    removed = [c for c in base_conns
               if c not in {tuple(x[:2]) for x in other["connections"]}]
    if removed:
        notes.append("removes %d connection(s)" % len(removed))
    return "%s: %s" % (name, "; ".join(notes) if notes else "no difference")


def color_of(name):
    return COLORS.get(name, "#555555")


def render(data, variants=()):
    """Return the SVG text.  `variants` is a list of one-line notes."""
    pico_id, parts, wires = model(data)

    # Stack the part boxes on each side.
    y = {"left": TOP, "right": TOP}
    for p in parts:
        side = p["side"]
        p["x"] = LEFT_X if side == "left" else RIGHT_X
        p["y"] = y[side]
        p["h"] = HEAD + PITCH * len(p["pins"]) + 10
        y[side] += p["h"] + GAP
        p["pin_y"] = {pin: p["y"] + HEAD + PITCH * i + PITCH / 2.0
                      for i, pin in enumerate(p["pins"])}

    # Pico pin rows, per side, in the order the wires are met going down.
    pico_pins = {"left": [], "right": []}
    for p in parts:
        for pin in p["pins"]:
            for w in wires:
                if w["part"] == p["id"] and w["pin"] == pin \
                        and w["pico_pin"] not in pico_pins[p["side"]]:
                    pico_pins[p["side"]].append(w["pico_pin"])
    rows = max(len(pico_pins["left"]), len(pico_pins["right"]))
    pico_h = HEAD + PITCH * rows + 10
    pico_pin_y = {s: {pin: TOP + HEAD + PITCH * i + PITCH / 2.0
                      for i, pin in enumerate(pico_pins[s])}
                  for s in ("left", "right")}
    stack_bottom = max(y["left"], y["right"]) - GAP
    body_bottom = max(stack_bottom, TOP + pico_h)

    # Wire channels: one vertical track per wire, in order, per side.
    track = {"left": 0, "right": 0}
    n_side = {s: sum(1 for w in wires if w["side"] == s) for s in track}
    paths = []
    for p in parts:
        for pin in p["pins"]:
            for w in wires:
                if w["part"] != p["id"] or w["pin"] != pin:
                    continue
                s = w["side"]
                i = track[s]
                track[s] += 1
                if s == "left":
                    x0, x3 = p["x"] + BOX_W, PICO_X
                    lo, hi = x0 + 20, x3 - 20
                else:
                    x0, x3 = p["x"], PICO_X + PICO_W
                    lo, hi = x3 + 20, x0 - 20
                span = (hi - lo) / float(max(n_side[s], 1))
                xm = lo + span * (i + 0.5)
                y0 = p["pin_y"][pin]
                y3 = pico_pin_y[s][w["pico_pin"]]
                paths.append((w, "M%d %s H%s V%s H%d" % (
                    x0, fmt(y0), fmt(xm), fmt(y3), x3)))

    H = int(body_bottom) + 60 + 20 * len(variants) + 20
    out = []
    a = out.append
    a('<?xml version="1.0" encoding="UTF-8"?>')
    a('<svg xmlns="http://www.w3.org/2000/svg" width="%d" height="%d" '
      'viewBox="0 0 %d %d" font-family="Helvetica, Arial, sans-serif">'
      % (W, H, W, H))
    a("<title>ChamberNode simulation wiring (generated from sim/diagram.json)</title>")
    a('<rect width="%d" height="%d" fill="#ffffff"/>' % (W, H))
    a('<text x="40" y="34" font-size="20" font-weight="bold" fill="#111111">'
      "ChamberNode simulated wiring</text>")
    a('<text x="40" y="58" font-size="13" fill="#444444">%d parts (including the built-in serial monitor), %d connections. '
      "Wire colours are the ones in the diagram file; pin names are shown at both ends.</text>"
      % (len(parts) + 1, len(wires)))

    # Pico
    a('<rect x="%d" y="%d" width="%d" height="%d" rx="6" fill="#e8f3e8" '
      'stroke="#3d7a3d" stroke-width="2"/>' % (PICO_X, TOP, PICO_W, pico_h))
    a('<text x="%d" y="%d" font-size="15" font-weight="bold" fill="#111111" '
      'text-anchor="middle">%s</text>'
      % (PICO_X + PICO_W // 2, TOP + 22, escape(pico_id)))
    a('<text x="%d" y="%d" font-size="12" fill="#444444" text-anchor="middle">%s</text>'
      % (PICO_X + PICO_W // 2, TOP + 38,
         escape("wokwi-pi-pico - " + FRIENDLY["wokwi-pi-pico"])))
    for s in ("left", "right"):
        for pin, py in sorted(pico_pin_y[s].items(), key=lambda kv: kv[1]):
            px = PICO_X if s == "left" else PICO_X + PICO_W
            tx = px + 8 if s == "left" else px - 8
            anchor = "start" if s == "left" else "end"
            a('<text x="%d" y="%s" font-size="12" fill="#111111" text-anchor="%s">%s</text>'
              % (tx, fmt(py + 4), anchor, escape(pin)))

    # Parts
    for p in parts:
        a('<rect x="%d" y="%d" width="%d" height="%d" rx="6" fill="#f4f6fa" '
          'stroke="#4a5d7a" stroke-width="2"/>' % (p["x"], p["y"], BOX_W, p["h"]))
        a('<text x="%d" y="%d" font-size="15" font-weight="bold" fill="#111111">%s</text>'
          % (p["x"] + 12, p["y"] + 22, escape(p["id"])))
        a('<text x="%d" y="%d" font-size="11" fill="#444444">%s</text>'
          % (p["x"] + 12, p["y"] + 38,
             escape("%s - %s" % (p["type"], p["label"]))))
        for pin in p["pins"]:
            py = p["pin_y"][pin]
            if p["side"] == "left":
                a('<text x="%d" y="%s" font-size="12" fill="#111111" text-anchor="end">%s</text>'
                  % (p["x"] + BOX_W - 8, fmt(py + 4), escape(pin)))
            else:
                a('<text x="%d" y="%s" font-size="12" fill="#111111">%s</text>'
                  % (p["x"] + 8, fmt(py + 4), escape(pin)))

    # Wires on top of the boxes' edges
    for w, d in paths:
        a('<path d="%s" fill="none" stroke="%s" stroke-width="2" stroke-linejoin="round" '
          'data-from="%s:%s" data-to="%s:%s"/>'
          % (d, color_of(w["color"]), escape(w["part"]), escape(w["pin"]),
             escape(pico_id), escape(w["pico_pin"])))
    for p in parts:
        for pin in p["pins"]:
            ex = p["x"] + BOX_W if p["side"] == "left" else p["x"]
            a('<circle cx="%d" cy="%s" r="3.5" fill="#4a5d7a"/>' % (ex, fmt(p["pin_y"][pin])))
    for s in ("left", "right"):
        px = PICO_X if s == "left" else PICO_X + PICO_W
        for pin, py in sorted(pico_pin_y[s].items(), key=lambda kv: kv[1]):
            a('<circle cx="%d" cy="%s" r="3.5" fill="#3d7a3d"/>' % (px, fmt(py)))

    # Footer
    fy = int(body_bottom) + 40
    a('<text x="40" y="%d" font-size="12" fill="#555555">%s</text>' % (fy, escape(FOOTER)))
    for i, note in enumerate(variants):
        a('<text x="40" y="%d" font-size="12" fill="#555555">%s</text>'
          % (fy + 20 * (i + 1), escape(note)))
    a("</svg>")
    return "\n".join(out) + "\n"


def fmt(x):
    s = "%.1f" % x
    return s[:-2] if s.endswith(".0") else s


def repo_root():
    return os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def build(root, diagram=None):
    path = diagram or os.path.join(root, "sim", "diagram.json")
    data = load(path)
    notes = []
    if diagram is None:
        for fname, label in (("diagram-sensor-absent.json", "diagram-sensor-absent.json"),
                             ("diagram-bus-jammed.json", "diagram-bus-jammed.json")):
            notes.append("Fault variant " + variant_notes(
                data, os.path.join(root, "sim", fname), label) + ".")
    return render(data, notes)


def main(argv=None):
    ap = argparse.ArgumentParser(prog="render_diagram.py",
                                 description=__doc__.split("\n")[0])
    ap.add_argument("--diagram", default=None, help="diagram JSON (default: sim/diagram.json)")
    ap.add_argument("--out", default=None, help="output (default: docs/figures/wiring.svg)")
    args = ap.parse_args(argv)
    root = repo_root()
    out = args.out or os.path.join(root, "docs", "figures", "wiring.svg")
    try:
        svg = build(root, args.diagram)
    except DiagramError as e:
        print("render_diagram: error: %s" % e, file=sys.stderr)
        return 1
    os.makedirs(os.path.dirname(out), exist_ok=True)
    with open(out, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(svg)
    print("  wrote %s" % ("docs/figures/wiring.svg" if args.out is None else out))
    return 0


if __name__ == "__main__":
    sys.exit(main())
