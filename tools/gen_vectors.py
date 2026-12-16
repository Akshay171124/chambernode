#!/usr/bin/env python3
"""Generate the shared CRC-16 and COBS test vectors (stdlib only).

Run as `python3 -I tools/gen_vectors.py` to write tests/vectors/*.json, or with
`--check` to exit 1 if the committed files are stale.

The CRC and COBS code here is deliberately independent of the C++ and C#
implementations: the CRC is table-driven (firmware is bitwise) and COBS is
the canonical form (no empty trailing 0x01 block after a full 254-byte run).
"""
import json
import random
import sys
from pathlib import Path

VECTORS_DIR = Path(__file__).resolve().parent.parent / "tests" / "vectors"


def _make_table():
    table = []
    for i in range(256):
        c = i << 8
        for _ in range(8):
            c = ((c << 1) ^ 0x1021) & 0xFFFF if c & 0x8000 else (c << 1) & 0xFFFF
        table.append(c)
    return table


_TABLE = _make_table()


def crc16_ccitt_false(data: bytes, seed: int = 0xFFFF) -> int:
    crc = seed
    for b in data:
        crc = ((crc << 8) & 0xFFFF) ^ _TABLE[((crc >> 8) ^ b) & 0xFF]
    return crc


def cobs_encode(data: bytes) -> bytes:
    out, code_i, code, full_flush = bytearray([0]), 0, 1, False
    for b in data:
        full_flush = False
        if b == 0:
            out[code_i] = code
            code_i = len(out)
            out.append(0)
            code = 1
        else:
            out.append(b)
            code += 1
            if code == 0xFF:
                out[code_i] = code
                code_i = len(out)
                out.append(0)
                code = 1
                full_flush = True
    if full_flush:
        out.pop()
    else:
        out[code_i] = code
    return bytes(out)


def _run(first: int, count: int) -> bytes:
    return bytes(range(first, first + count))


CANONICAL_COBS = [
    ("empty", b"", "01"),
    ("single_00", b"\x00", "0101"),
    ("two_00", b"\x00\x00", "010101"),
    ("00_11_00", bytes.fromhex("001100"), "01021101"),
    ("11_22_00_33", bytes.fromhex("11220033"), "03112202" "33"),
    ("11_22_33_44", bytes.fromhex("11223344"), "0511223344"),
    ("11_00_00_00", bytes.fromhex("11000000"), "02110101" "01"),
    ("run_254_nonzero", _run(1, 254), "FF" + _run(1, 254).hex().upper()),
    ("run_255_from_00", _run(0, 255), "01FF" + _run(1, 254).hex().upper()),
    ("run_255_from_01", _run(1, 255), "FF" + _run(1, 254).hex().upper() + "02FF"),
    ("run_02_ff_then_00", _run(2, 254) + b"\x00", "FF" + _run(2, 254).hex().upper() + "01" "01"),
    ("run_03_ff_then_00_01", _run(3, 253) + b"\x00\x01", "FE" + _run(3, 253).hex().upper() + "02" "01"),
]


def build_crc_cases():
    inputs = [
        ("check_123456789", b"123456789"),
        ("empty", b""),
        ("single_00", b"\x00"),
        ("single_ff", b"\xff"),
        ("ramp_256", bytes(range(256))),
        ("ascii_hello", b"hello"),
    ]
    return {
        "cases": [
            {"name": n, "input_hex": d.hex(), "crc16": "0x%04X" % crc16_ccitt_false(d)}
            for n, d in inputs
        ]
    }


def build_cobs_cases():
    cases = []
    for name, decoded, _ in CANONICAL_COBS:
        cases.append({"name": name, "decoded_hex": decoded.hex(), "encoded_hex": cobs_encode(decoded).hex()})
    rng = random.Random(5010)
    for i in range(40):
        n = rng.randint(0, 600)
        d = bytes(0 if rng.random() < 0.3 else rng.randint(1, 255) for _ in range(n))
        cases.append({"name": "random_%02d" % i, "decoded_hex": d.hex(), "encoded_hex": cobs_encode(d).hex()})
    return {"cases": cases}


def self_check():
    assert crc16_ccitt_false(b"123456789") == 0x29B1, "CRC-16/CCITT-FALSE check value"
    assert crc16_ccitt_false(b"") == 0xFFFF
    assert len(CANONICAL_COBS) == 12
    for name, decoded, encoded_hex in CANONICAL_COBS:
        got = cobs_encode(decoded)
        assert got.hex().upper() == encoded_hex.upper(), "COBS canonical example %s" % name


def render(doc) -> str:
    return json.dumps(doc, indent=2) + "\n"


def main(argv):
    check = "--check" in argv
    self_check()
    files = {"crc16.json": render(build_crc_cases()), "cobs.json": render(build_cobs_cases())}
    stale = False
    for name, text in files.items():
        path = VECTORS_DIR / name
        if check:
            if not path.exists() or path.read_text() != text:
                print("stale: %s" % path, file=sys.stderr)
                stale = True
        else:
            VECTORS_DIR.mkdir(parents=True, exist_ok=True)
            path.write_text(text)
            print("wrote %s" % path)
    return 1 if stale else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
