#!/usr/bin/env python3
"""Render each committed logic capture as a deterministic SVG figure.

Standard library only, plus sigrok-cli for the decoder annotations.  Usage:
    python3 -I tools/render_capture.py [--out DIR] [NAME ...]

Reads docs/captures/<name>.vcd and writes docs/figures/<name>.svg.  The traces
come from the VCD (parsed by tools/vcd_tool.py).  The annotation boxes come
from sigrok-cli, called with the same decoder arguments as
tools/check_captures.sh plus --protocol-decoder-samplenum.

Sample numbers to time
  The captures are decoded with `-I vcd:downsample=50`.  The VCD timescale is
  1 ns, so sigrok sees a 1 GHz stream thinned to every 50th sample: sample n
  is time n * 50 ns from VCD time 0, and covers [n * 50, (n + 1) * 50) ns.
  Check: in i2c_chip_id the first Start annotation is at sample 8065, which is
  403250 ns, and SDA falls (with SCL high) at 403256 ns in the VCD.
  tools/tests/test_render_capture.py repeats this check.

Windows are chosen by rules over the decode (see CAPTURES), never by hand-set
pixel positions, so the output is a pure function of the committed files.
Every figure is labelled as simulated; none is a screenshot.
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
from xml.sax.saxutils import escape

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import vcd_tool  # noqa: E402

DOWNSAMPLE = 50
ALL_CHANNELS = ("SDA", "SCL", "SCK", "MOSI", "MISO", "CS", "TX", "RX")
FOOTER = ("simulated (Wokwi, wokwi-cli 0.29.1) - rendered from "
          "docs/captures/%s.vcd by tools/render_capture.py")

I2C_PD = "i2c:scl=SCL:sda=SDA"
I2C_ANN = ("i2c=start:repeat-start:stop:ack:nack:address-read:address-write:"
           "data-read:data-write:warnings")
I2C_RUN = {"pd": I2C_PD, "ann": I2C_ANN}
I2C_ROWS = [
    {"label": "I2C bytes", "run": 0, "prefixes": ("Address", "Data")},
    {"label": "I2C events", "run": 0, "prefixes": None},  # everything else
]
SPI_PD = "spi:clk=SCK:mosi=MOSI:miso=MISO:cs=CS"

# One table of figures.  `window` is a rule, see select_window().
CAPTURES = {
    "i2c_chip_id": {
        "title": "i2c_chip_id: first transaction (write D0, repeated start, "
                 "read 60, NACK, stop)",
        "channels": ("SDA", "SCL"),
        "runs": [I2C_RUN], "rows": I2C_ROWS,
        "window": {"kind": "txn", "n": 1, "pad_us": 4},
    },
    "i2c_burst_read_100k": {
        "title": "i2c_burst_read_100k: final transaction (write F7, repeated "
                 "start, read 6 bytes, NACK, stop), 100 kHz",
        "channels": ("SDA", "SCL"),
        "runs": [I2C_RUN], "rows": I2C_ROWS,
        "window": {"kind": "last_txn", "pad_us": 1},
    },
    "i2c_burst_read_400k": {
        "title": "i2c_burst_read_400k: final transaction (write F7, repeated "
                 "start, read 6 bytes, NACK, stop), 400 kHz",
        "note": "this window is much shorter than the 100 kHz "
                "figure's, compare the time axes",
        "channels": ("SDA", "SCL"),
        "runs": [I2C_RUN], "rows": I2C_ROWS,
        "window": {"kind": "last_txn", "pad_us": 1},
    },
    "i2c_nack_absent": {
        "title": "i2c_nack_absent: first transaction, address write 76 "
                 "gets a NACK (sensor absent)",
        "channels": ("SDA", "SCL"),
        "runs": [I2C_RUN], "rows": I2C_ROWS,
        "window": {"kind": "txn", "n": 1, "pad_us": 4},
    },
    "i2c_bus_recovery": {
        "title": "i2c_bus_recovery: SCL pulses while SDA is held low, SDA "
                 "released, then the first Start",
        "channels": ("SDA", "SCL"),
        "runs": [I2C_RUN], "rows": I2C_ROWS,
        "window": {"kind": "recovery", "pad_us": 20},
    },
    "spi_jedec_id": {
        "title": "spi_jedec_id: first CS-low window, 9F then EF 40 16 "
                 "(leading MISO byte reads 7F, see README)",
        "channels": ("CS", "SCK", "MOSI", "MISO"),
        "runs": [{"pd": SPI_PD, "ann": "spi=mosi-data"},
                 {"pd": SPI_PD, "ann": "spi=miso-data"}],
        "rows": [{"label": "MOSI bytes", "run": 0, "prefixes": None},
                 {"label": "MISO bytes", "run": 1, "prefixes": None}],
        "window": {"kind": "cs_low", "n": 1, "pad_us": 2},
    },
    "spi_page_program_busy": {
        "title": "spi_page_program_busy: write enable (06), status read "
                 "(05 00), then page program 02 + address 3F F0 E0 + data",
        "channels": ("CS", "SCK", "MOSI", "MISO"),
        "runs": [{"pd": SPI_PD, "ann": "spi=mosi-data"}],
        "rows": [{"label": "MOSI bytes", "run": 0, "prefixes": None}],
        "window": {"kind": "page_program", "bytes": 8, "pad_us": 3},
    },
    "uart_frame": {
        "title": "uart_frame: Ping request, 13 bytes at 115200 baud "
                 "(boxes span the 8 data bits)",
        "channels": ("RX",),
        "runs": [{"pd": "uart:rx=RX:baudrate=115200", "ann": "uart=rx-data"}],
        "rows": [{"label": "RX bytes", "run": 0, "prefixes": None}],
        "window": {"kind": "all", "pad_us": 12},
    },
}

# The comparison figure: two captures on one time scale.
COMPARE = {"name": "i2c_clock_compare",
           "captures": ("i2c_burst_read_100k", "i2c_burst_read_400k"),
           "labels": ("100 kHz capture", "400 kHz capture"),
           "span_us": 240}

# Short forms tried in turn when a box is too narrow for its text.
ALIASES = {"ACK": "A", "NACK": "N", "Start": "S", "Stop": "P",
           "Start repeat": "Sr", "Read": "R", "Write": "W"}

W = 1400
LEFT = 110
RIGHT = 20
PLOT_W = W - LEFT - RIGHT
TRACE_H = 46
ROW_H = 30
CHAR_W = 6.6  # 11 px monospace
POINT_W = 18  # width given to Start/Stop-like boxes when there is room


class RenderError(Exception):
    pass


# ---------------------------------------------------------------- inputs

def sample_to_ns(sample, timescale_ns=1):
    """Time of the start of decoder sample `sample` (see module docstring)."""
    return sample * DOWNSAMPLE * timescale_ns


def load_vcd(path):
    """Return (timescale_ns, [(ns, channel, 0|1)]) for all eight channels."""
    scale, events = vcd_tool.parse_signals(path, ALL_CHANNELS)
    scale_ns = int(round(scale * 1e9))
    if scale_ns < 1 or abs(scale * 1e9 - scale_ns) > 1e-6:
        raise RenderError("%s: timescale is not a whole number of ns" % path)
    out = []
    for t, name, v in events:
        out.append((int(round(t / scale)) * scale_ns, name, 1 if v == "1" else 0))
    return scale_ns, out


_LINE = re.compile(r"^(\d+)-(\d+) [^ :]+: (.*)$")


def parse_decode(text, timescale_ns=1):
    """Parse `sigrok-cli --protocol-decoder-samplenum` output.

    Returns [(start_ns, end_ns, text)] sorted by (start, end, text).
    """
    out = []
    for line in text.splitlines():
        m = _LINE.match(line)
        if not m:
            raise RenderError("unrecognised decoder line %r" % line)
        out.append((sample_to_ns(int(m.group(1)), timescale_ns),
                    sample_to_ns(int(m.group(2)), timescale_ns),
                    m.group(3)))
    out.sort()
    return out


def run_decoder(vcd, pd, ann):
    if shutil.which("sigrok-cli") is None:
        raise RenderError("sigrok-cli not found on PATH")
    p = subprocess.run(
        ["sigrok-cli", "-I", "vcd:downsample=%d" % DOWNSAMPLE, "-i", vcd,
         "-P", pd, "-A", ann, "--protocol-decoder-samplenum"],
        stdout=subprocess.PIPE, stderr=subprocess.PIPE, universal_newlines=True)
    if p.returncode != 0:
        raise RenderError("sigrok-cli failed: %s" % p.stderr.strip())
    return p.stdout


# -------------------------------------------------------------- windows

def transactions(annotations):
    """(start_ns, stop_end_ns) for each Start..Stop in an I2C annotation list."""
    out, start = [], None
    for ss, es, text in annotations:
        if text == "Start" and start is None:
            start = ss
        elif text == "Stop" and start is not None:
            out.append((start, es))
            start = None
    return out


def cs_low_windows(events):
    """(fall_ns, rise_ns) for each CS-low period after t = 0."""
    out, level, fell = [], None, None
    for t, name, v in events:
        if name != "CS":
            continue
        if t > 0 and level == 1 and v == 0:
            fell = t
        elif t > 0 and level == 0 and v == 1 and fell is not None:
            out.append((fell, t))
            fell = None
        level = v
    return out


def select_window(rule, annotations, events):
    """Return (t0_ns, t1_ns) for a window rule.

    `annotations` is the list of (start, end, text) used by the rule (the
    first decoder run); `events` is the VCD event list.
    """
    kind = rule["kind"]
    pad = int(rule.get("pad_us", 0) * 1000)
    if kind == "txn":
        txns = transactions(annotations)
        if len(txns) < rule["n"]:
            raise RenderError("fewer than %d transactions" % rule["n"])
        a, b = txns[rule["n"] - 1]
    elif kind == "last_txn":
        txns = transactions(annotations)
        if not txns:
            raise RenderError("no transaction found")
        a, b = txns[-1]
    elif kind == "recovery":
        # First SCL edge after t = 0, to the end of the first Start.
        first_scl = next(t for t, n, v in events if n == "SCL" and t > 0)
        starts = [es for ss, es, text in annotations if text == "Start"]
        if not starts:
            raise RenderError("no Start annotation")
        a, b = first_scl, starts[0]
    elif kind == "cs_low":
        wins = cs_low_windows(events)
        if len(wins) < rule["n"]:
            raise RenderError("fewer than %d CS-low windows" % rule["n"])
        a, b = wins[rule["n"] - 1]
    elif kind == "page_program":
        # The CS-low window holding the first 02 byte, from the CS fall of the
        # nearest earlier window that starts with 06 (the write enable; a
        # status read sits between the two) to the end of the 02 window's
        # Nth byte.
        wins = cs_low_windows(events)
        first02 = next((ss for ss, es, text in annotations if text == "02"), None)
        if first02 is None:
            raise RenderError("no 02 byte in the decode")
        idx = next(i for i, (lo, hi) in enumerate(wins) if lo <= first02 <= hi)
        lo, hi = wins[idx]
        in_win = [x for x in annotations if lo <= x[0] <= hi]
        nth = in_win[min(rule["bytes"], len(in_win)) - 1]
        prev06 = None
        for j in range(idx - 1, -1, -1):
            first = next((x[2] for x in annotations
                          if wins[j][0] <= x[0] <= wins[j][1]), None)
            if first == "06":
                prev06 = wins[j][0]
                break
        if prev06 is None:
            raise RenderError("no 06 write enable before the first 02")
        a, b = prev06, nth[1]
    elif kind == "all":
        if not annotations:
            raise RenderError("empty decode")
        a, b = annotations[0][0], annotations[-1][1]
    else:
        raise RenderError("unknown window kind %r" % kind)
    t0, t1 = a - pad, b + pad
    return max(t0, 0), t1


# ------------------------------------------------------------- drawing

def f(x):
    s = "%.1f" % x
    return "0.0" if s == "-0.0" else s


def nice_step_us(span_us):
    """Smallest 1/2/5 x 10^k step that gives at most 12 ticks."""
    k = -3
    while True:
        for m in (1, 2, 5):
            step = m * 10.0 ** k
            if span_us / step <= 12:
                return step
        k += 1


def tick_label(v, step):
    if step >= 1:
        return "%d" % round(v)
    decimals = 1 if step >= 0.1 else (2 if step >= 0.01 else 3)
    return "%.*f" % (decimals, v)


def fit_text(text, width):
    """Longest candidate that fits in `width` px, or '' if none does."""
    cands = [text]
    if text in ALIASES:
        cands.append(ALIASES[text])
    for long, short in (("Address write: ", "Addr W: "), ("Address read: ", "Addr R: ")):
        if text.startswith(long):  # keep the direction before dropping it
            cands.append(short + text[len(long):])
    if ": " in text:
        cands.append(text.split(": ", 1)[1])
    for c in cands:
        if len(c) * CHAR_W + 4 <= width:
            return c
    return ""


def visible(anns, t0, t1):
    """Annotations drawn in a window: those that begin and end inside it."""
    return [a for a in anns if a[0] >= t0 and a[1] <= t1]


def level_at(events, name, t):
    """Level of `name` just after time t (default low)."""
    v = 0
    for tt, n, val in events:
        if tt > t:
            break
        if n == name:
            v = val
    return v


def trace_path(events, name, t0, t1, x_of, y_hi, y_lo):
    v = level_at(events, name, t0)
    y = y_hi if v else y_lo
    d = ["M%s %s" % (f(x_of(t0)), f(y))]
    for t, n, val in events:
        if n != name or t <= t0 or t > t1 or val == v:
            continue
        x = f(x_of(t))
        v = val
        y_new = y_hi if v else y_lo
        d.append("H%s V%s" % (x, f(y_new)))
    d.append("H%s" % f(x_of(t1)))
    return " ".join(d)


def render_svg(name, title, note, channels, rows, events, t0, t1):
    """Build the SVG text.  `rows` is [(label, [(start, end, text)])]."""
    span = t1 - t0
    span_us = span / 1000.0

    def x_of(t):
        return LEFT + (t - t0) * PLOT_W / float(span)

    top = 74
    plot_top = top
    traces_h = TRACE_H * len(channels)
    rows_h = ROW_H * len(rows)
    axis_y = plot_top + traces_h + rows_h + 8
    H = axis_y + 62
    plot_bot = axis_y

    out = []
    a = out.append
    a('<?xml version="1.0" encoding="UTF-8"?>')
    a('<svg xmlns="http://www.w3.org/2000/svg" width="%d" height="%d" '
      'viewBox="0 0 %d %d" font-family="Helvetica, Arial, sans-serif">'
      % (W, H, W, H))
    a("<title>%s</title>" % escape(title))
    a('<rect width="%d" height="%d" fill="#ffffff"/>' % (W, H))
    a('<text x="%d" y="26" font-size="17" font-weight="bold" fill="#111111">%s</text>'
      % (LEFT - 90, escape(title)))
    sub = "Window starts %s \u00b5s into the capture; %s \u00b5s shown (%s \u00b5s per pixel)." % (
        tick_label(t0 / 1000.0, 0.001), tick_label(span_us, 0.001),
        "%.3f" % (span_us / PLOT_W))
    if note:
        sub += " " + note[0].upper() + note[1:] + "."
    a('<text x="%d" y="48" font-size="12" fill="#444444">%s</text>'
      % (LEFT - 90, escape(sub)))

    # time grid
    step = nice_step_us(span_us)
    n = 0
    ticks = []
    while n * step <= span_us + 1e-9:
        ticks.append(n * step)
        n += 1
    a('<g stroke="#e3e3e3" stroke-width="1">')
    for tk in ticks:
        x = f(LEFT + tk * 1000.0 * PLOT_W / span)
        a('<line x1="%s" y1="%d" x2="%s" y2="%d"/>' % (x, plot_top, x, plot_bot))
    a("</g>")

    # digital traces
    for i, ch in enumerate(channels):
        y0 = plot_top + i * TRACE_H
        y_hi, y_lo = y0 + 10, y0 + TRACE_H - 10
        a('<text x="%d" y="%s" font-size="13" font-weight="bold" fill="#111111" '
          'text-anchor="end">%s</text>' % (LEFT - 10, f((y_hi + y_lo) / 2.0 + 4), ch))
        a('<line x1="%d" y1="%s" x2="%d" y2="%s" stroke="#f0f0f0"/>'
          % (LEFT, f(y_lo), LEFT + PLOT_W, f(y_lo)))
        a('<path d="%s" fill="none" stroke="#1f5fa8" stroke-width="1.6" '
          'stroke-linejoin="miter"/>'
          % trace_path(events, ch, t0, t1, x_of, y_hi, y_lo))

    # annotation rows
    fills = ("#fff1c9", "#dff0e3")
    strokes = ("#c99a1a", "#4f9a64")
    for r, (label, anns) in enumerate(rows):
        y0 = plot_top + traces_h + r * ROW_H
        a('<text x="%d" y="%s" font-size="12" fill="#333333" text-anchor="end">%s</text>'
          % (LEFT - 10, f(y0 + ROW_H / 2.0 + 4), escape(label)))
        fill, stroke = fills[r % 2], strokes[r % 2]
        boxes = [[x_of(ss), x_of(es), text] for ss, es, text in visible(anns, t0, t1)]
        for i, bx in enumerate(boxes):
            if bx[1] - bx[0] >= POINT_W:
                continue
            # Point-like annotation (Start, Stop, one bit): centre a box of
            # POINT_W px if that clears its neighbours, else a thin marker.
            mid = (bx[0] + bx[1]) / 2.0
            left = boxes[i - 1][1] if i else -1e9
            right = boxes[i + 1][0] if i + 1 < len(boxes) else 1e9
            half = POINT_W / 2.0
            if mid - half < left + 1 or mid + half > right - 1:
                half = 2.5
            lo = min(max(mid - half, LEFT), LEFT + PLOT_W - 2 * half)
            bx[0], bx[1] = lo, lo + 2 * half
        for xa, xb, text in boxes:
            a('<rect x="%s" y="%s" width="%s" height="%d" rx="3" fill="%s" '
              'stroke="%s" stroke-width="1"/>'
              % (f(xa), f(y0 + 3), f(max(xb - xa - 1, 1)), ROW_H - 6, fill, stroke))
            shown = fit_text(text, xb - xa)
            if shown:
                a('<text x="%s" y="%s" font-size="11" font-family="Menlo, Consolas, '
                  'monospace" fill="#111111" text-anchor="middle">%s</text>'
                  % (f((xa + xb) / 2.0), f(y0 + ROW_H / 2.0 + 4), escape(shown)))

    # axis
    a('<line x1="%d" y1="%d" x2="%d" y2="%d" stroke="#555555"/>'
      % (LEFT, axis_y, LEFT + PLOT_W, axis_y))
    for tk in ticks:
        x = f(LEFT + tk * 1000.0 * PLOT_W / span)
        a('<line x1="%s" y1="%d" x2="%s" y2="%d" stroke="#555555"/>'
          % (x, axis_y, x, axis_y + 5))
        a('<text x="%s" y="%d" font-size="11" fill="#333333" text-anchor="middle">%s</text>'
          % (x, axis_y + 19, tick_label(tk, step)))
    a('<text x="%d" y="%d" font-size="12" fill="#333333" text-anchor="middle">'
      'time since window start (\u00b5s)</text>' % (LEFT + PLOT_W // 2, axis_y + 36))
    a('<text x="%d" y="%d" font-size="12" fill="#555555">%s</text>'
      % (LEFT - 90, axis_y + 54, escape(FOOTER % name)))
    a("</svg>")
    return "\n".join(out) + "\n"


# --------------------------------------------------------------- driver

def repo_root():
    return os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def figure_data(name, root):
    """Return (rows, events, t0, t1) for one capture; rows hold all annotations."""
    spec = CAPTURES[name]
    vcd = os.path.join(root, "docs", "captures", name + ".vcd")
    scale_ns, events = load_vcd(vcd)
    ann_runs = [parse_decode(run_decoder(vcd, r["pd"], r["ann"]), scale_ns)
                for r in spec["runs"]]
    t0, t1 = select_window(spec["window"], ann_runs[0], events)
    rows = []
    for row in spec["rows"]:
        claimed = tuple(p for r in spec["rows"]
                        if r["run"] == row["run"] and r["prefixes"]
                        for p in r["prefixes"])
        if row["prefixes"]:
            anns = [x for x in ann_runs[row["run"]]
                    if x[2].startswith(row["prefixes"])]
        else:  # whatever the other rows on this run do not claim
            anns = [x for x in ann_runs[row["run"]]
                    if not x[2].startswith(claimed)]
        rows.append((row["label"], anns))
    return rows, events, t0, t1


def build_figure(name, root):
    """Return (svg_text, (t0, t1)) for one capture."""
    spec = CAPTURES[name]
    rows, events, t0, t1 = figure_data(name, root)
    svg = render_svg(name, spec["title"], spec.get("note"), spec["channels"],
                     rows, events, t0, t1)
    return svg, (t0, t1)


def build_compare(root):
    """The 100 kHz and 400 kHz final transactions on one shared time scale."""
    footer = ("simulated (Wokwi, wokwi-cli 0.29.1) - rendered from "
              "docs/captures/%s.vcd and docs/captures/%s.vcd by tools/render_capture.py"
              % COMPARE["captures"])
    blocks = []
    for name, label in zip(COMPARE["captures"], COMPARE["labels"]):
        vcd = os.path.join(root, "docs", "captures", name + ".vcd")
        scale_ns, events = load_vcd(vcd)
        spec = CAPTURES[name]["runs"][0]
        ann = parse_decode(run_decoder(vcd, spec["pd"], spec["ann"]), scale_ns)
        t0, _ = select_window(CAPTURES[name]["window"], ann, events)
        hz = vcd_tool.scl_freq(vcd_tool.parse(vcd), True)
        blocks.append((label, "SCL %d Hz, measured from the VCD" % hz, events, t0))
    return render_compare(blocks, COMPARE["span_us"] * 1000, footer)


def render_compare(blocks, span, footer):
    """blocks: [(label, note, events, t0)]; every block shows `span` ns."""
    block_h = 2 * TRACE_H + 34
    top = 74
    axis_y = top + block_h * len(blocks) + 4
    H = axis_y + 62
    span_us = span / 1000.0

    def x_of(t, t0):
        return LEFT + (t - t0) * PLOT_W / float(span)

    out = []
    a = out.append
    a('<?xml version="1.0" encoding="UTF-8"?>')
    a('<svg xmlns="http://www.w3.org/2000/svg" width="%d" height="%d" '
      'viewBox="0 0 %d %d" font-family="Helvetica, Arial, sans-serif">' % (W, H, W, H))
    title = "I2C clock compare: first part of the F7 burst read at 100 kHz and 400 kHz, same time scale"
    a("<title>%s</title>" % escape(title))
    a('<rect width="%d" height="%d" fill="#ffffff"/>' % (W, H))
    a('<text x="%d" y="26" font-size="17" font-weight="bold" fill="#111111">%s</text>'
      % (LEFT - 90, escape(title)))
    a('<text x="%d" y="48" font-size="12" fill="#444444">%s</text>'
      % (LEFT - 90, escape("Each capture is aligned to the Start of its final transaction "
                           "(1 \u00b5s earlier); %s \u00b5s shown, %s \u00b5s per pixel."
                           % (tick_label(span_us, 0.001), "%.3f" % (span_us / PLOT_W)))))
    step = nice_step_us(span_us)
    ticks = [n * step for n in range(int(span_us / step + 1e-9) + 1)]
    a('<g stroke="#e3e3e3" stroke-width="1">')
    for tk in ticks:
        x = f(LEFT + tk * 1000.0 * PLOT_W / span)
        a('<line x1="%s" y1="%d" x2="%s" y2="%d"/>' % (x, top, x, axis_y))
    a("</g>")
    for i, (label, note, events, t0) in enumerate(blocks):
        y0 = top + i * block_h
        a('<text x="%d" y="%d" font-size="13" font-weight="bold" fill="#111111">%s</text>'
          % (LEFT, y0 + 12, escape("%s (%s)" % (label, note))))
        for j, ch in enumerate(("SCL", "SDA")):
            ty = y0 + 20 + j * TRACE_H
            y_hi, y_lo = ty + 10, ty + TRACE_H - 10
            a('<text x="%d" y="%s" font-size="13" font-weight="bold" fill="#111111" '
              'text-anchor="end">%s</text>' % (LEFT - 10, f((y_hi + y_lo) / 2.0 + 4), ch))
            a('<path d="%s" fill="none" stroke="#1f5fa8" stroke-width="1.6" '
              'stroke-linejoin="miter"/>'
              % trace_path(events, ch, t0, t0 + span, lambda t, t0=t0: x_of(t, t0),
                           y_hi, y_lo))
    a('<line x1="%d" y1="%d" x2="%d" y2="%d" stroke="#555555"/>'
      % (LEFT, axis_y, LEFT + PLOT_W, axis_y))
    for tk in ticks:
        x = f(LEFT + tk * 1000.0 * PLOT_W / span)
        a('<line x1="%s" y1="%d" x2="%s" y2="%d" stroke="#555555"/>' % (x, axis_y, x, axis_y + 5))
        a('<text x="%s" y="%d" font-size="11" fill="#333333" text-anchor="middle">%s</text>'
          % (x, axis_y + 19, tick_label(tk, step)))
    a('<text x="%d" y="%d" font-size="12" fill="#333333" text-anchor="middle">'
      'time since each capture\'s window start (\u00b5s)</text>' % (LEFT + PLOT_W // 2, axis_y + 36))
    a('<text x="%d" y="%d" font-size="12" fill="#555555">%s</text>'
      % (LEFT - 90, axis_y + 54, escape(footer)))
    a("</svg>")
    return "\n".join(out) + "\n"


def main(argv=None):
    ap = argparse.ArgumentParser(prog="render_capture.py",
                                 description=__doc__.split("\n")[0])
    ap.add_argument("names", nargs="*", help="captures to render (default: all)")
    ap.add_argument("--out", default=None, help="output directory "
                    "(default: docs/figures)")
    args = ap.parse_args(argv)
    root = repo_root()
    out_dir = args.out or os.path.join(root, "docs", "figures")
    names = args.names or list(CAPTURES) + [COMPARE["name"]]
    for n in names:
        if n not in CAPTURES and n != COMPARE["name"]:
            print("render_capture: unknown capture %s" % n, file=sys.stderr)
            return 2
    if shutil.which("sigrok-cli") is None:
        print("render_capture: sigrok-cli not found on PATH; install it "
              "(apt-get install sigrok-cli, brew install sigrok-cli).",
              file=sys.stderr)
        return 127
    os.makedirs(out_dir, exist_ok=True)
    try:
        for n in names:
            svg = (build_compare(root) if n == COMPARE["name"]
                   else build_figure(n, root)[0])
            path = os.path.join(out_dir, n + ".svg")
            with open(path, "w", encoding="utf-8", newline="\n") as fh:
                fh.write(svg)
            print("  wrote docs/figures/%s.svg" % n if args.out is None
                  else "  wrote %s" % path)
    except (RenderError, vcd_tool.VcdError) as e:
        print("render_capture: error: %s" % e, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
