#!/usr/bin/env bash
# Smoke test: ping + read-sensor + read-flash-id + flash-selftest on the simulated firmware.
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
out=$(mktemp "${TMPDIR:-/tmp}/smoke.XXXXXX")
trap 'rm -f "$out"' EXIT

"$root/tools/sim_run.sh" -- ping + read-sensor + read-flash-id + flash-selftest | tee "$out"
rc=${PIPESTATUS[0]}
[ "$rc" -eq 0 ] || { echo "sim-smoke: sim_run.sh exited $rc" >&2; exit "$rc"; }

grep -q 'T=25.00 C' "$out" || { echo "sim-smoke: missing 'T=25.00 C'" >&2; exit 1; }
grep -q 'jedec=EF4016' "$out" || { echo "sim-smoke: missing 'jedec=EF4016'" >&2; exit 1; }
# Pressure: the model is set to 100000 Pa, but the value goes through 20-bit ADC
# quantisation and integer compensation, so it is not exact. The +-3 Pa
# tolerance is the one tests/test_phase1_services.cpp:61 already uses.
python3 -I - "$out" <<'PY' || exit 1
import re, sys
m = re.search(r"P=([0-9]+\.[0-9]+) Pa", open(sys.argv[1]).read())
if not m:
    sys.exit("sim-smoke: no 'P=<value> Pa' in output")
p = float(m.group(1))
if abs(p - 100000.0) > 3.0:
    sys.exit(f"sim-smoke: P={p} Pa is not within 3 Pa of 100000")
print(f"sim-smoke: P={p} Pa within 3 Pa of 100000")
PY
echo "sim-smoke: OK"
