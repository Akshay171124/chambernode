#!/usr/bin/env bash
# Decode every capture in docs/captures with sigrok-cli and check the rows of
# tools/captures.tsv. Uses no Wokwi minutes.
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"
tool="python3 -I tools/vcd_tool.py"
chk="python3 -I tools/check_annotations.py"
pass=0; failed=0

if ! command -v sigrok-cli > /dev/null 2>&1; then
  echo "check-captures: sigrok-cli not found on PATH; install it (apt-get install sigrok-cli, brew install sigrok-cli). Committed decodes left untouched." >&2
  exit 127
fi

ok()   { echo "  ok:   $*"; }
bad()  { echo "  FAIL: $*" >&2; row_failed=1; }

while IFS=$'\t' read -r name diagram cli_args expect_exit decoder expected extra; do
  case $name in ''|'#'*) continue ;; esac
  row_failed=0
  echo "== $name"
  vcd=docs/captures/$name.vcd
  out=docs/captures/$name.decoded.txt
  [ -s "$vcd" ] || { bad "missing $vcd"; failed=$((failed+1)); continue; }

  dec=${decoder%%=*}
  case $decoder in
    i2c)  pd="i2c:scl=SCL:sda=SDA"
          ann="i2c=start:repeat-start:stop:ack:nack:address-read:address-write:data-read:data-write:warnings" ;;
    spi=*) pd="spi:clk=SCK:mosi=MOSI:miso=MISO:cs=CS"; ann="spi=${decoder#spi=}" ;;
    uart) pd="uart:rx=RX:baudrate=115200"; ann="uart=rx-data" ;;
    *) bad "unknown decoder $decoder"; failed=$((failed+1)); continue ;;
  esac
  # Decode to a temp file; the tracked .decoded.txt is replaced only on success.
  tmp=$(mktemp "${TMPDIR:-/tmp}/decoded.XXXXXX")
  if sigrok-cli -I vcd:downsample=50 -i "$vcd" -P "$pd" -A "$ann" > "$tmp" 2> "$tmp.err"; then
    mv "$tmp" "$out"
    echo "  decoded $(wc -l < "$out" | tr -d ' ') annotation lines -> $out"
  else
    bad "sigrok-cli failed: $(cat "$tmp.err"); $out left untouched"
    rm -f "$tmp"
  fi
  rm -f "$tmp.err"

  if [ "$row_failed" = 0 ] && $chk annotations "$out" "$expected"; then ok "annotations in order: $expected"
  elif [ "$row_failed" = 0 ]; then bad "annotations: $expected"; fi

  if [ "$dec" = i2c ]; then
    if $chk initial-values "$vcd"; then ok "SCL and SDA have #0 initial values (1 ns timescale, scalar vars)"
    else bad "initial values"; fi
  fi

  case $extra in
    scl-freq-last:*)
      range=${extra#scl-freq-last:}; lo=${range%-*}; hi=${range#*-}
      if hz=$($tool scl-freq "$vcd" --last-transaction) \
         && python3 -I -c "import sys; sys.exit(0 if $lo <= float('$hz') <= $hi else 1)"; then
        ok "SCL (last transaction) $hz Hz within $lo-$hi"
      else bad "SCL (last transaction) ${hz:-?} Hz not within $lo-$hi"; fi ;;
    scl-rises-before-sda-release:*)
      want=${extra#scl-rises-before-sda-release:}
      got=$($tool scl-rises-before-sda-release "$vcd")
      if [ "$got" = "$want" ]; then ok "SCL rises before SDA release = $got"
      else bad "SCL rises before SDA release = $got, expected $want"; fi ;;
    '') ;;
    *) bad "unknown extra check $extra" ;;
  esac

  if [ "$row_failed" = 0 ]; then pass=$((pass+1)); else failed=$((failed+1)); fi
done < tools/captures.tsv

echo "check-captures: $pass passed, $failed failed"
[ "$failed" = 0 ]
