#!/usr/bin/env bash
# Decode every capture in docs/captures with sigrok-cli and check the rows of
# tools/captures.tsv. Uses no Wokwi minutes.
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"
tool="python3 -I tools/vcd_tool.py"
chk="python3 -I tools/check_annotations.py"
pass=0; failed=0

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
  if ! sigrok-cli -I vcd:downsample=50 -i "$vcd" -P "$pd" -A "$ann" > "$out" 2> "$out.err"; then
    bad "sigrok-cli failed: $(cat "$out.err")"
  fi
  rm -f "$out.err"
  echo "  decoded $(wc -l < "$out" | tr -d ' ') annotation lines -> $out"

  if $chk annotations "$out" "$expected"; then ok "annotations in order: $expected"
  else bad "annotations: $expected"; fi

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
