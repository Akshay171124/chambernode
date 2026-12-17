#!/usr/bin/env bash
# Run the host CLI against the firmware simulated in Wokwi (wokwi-cli over RFC 2217).
#
#   tools/sim_run.sh [--diagram F] [--vcd OUT] [--sim-ms N] [--expect-exit K] -- <chambernode args>
#
# With no chambernode arguments after "--" the simulator is left running with
# the RFC 2217 port (localhost:4000) open until Ctrl-C, so a CLI can be run
# against it from another terminal. --sim-ms still caps the run.
#
# --diagram F      diagram file, relative to sim/ (default diagram.json)
# --vcd OUT        write the logic-analyzer VCD to OUT
# --sim-ms N       wokwi-cli --timeout, a safety cap only (default 60000; 600000 when interactive)
# --expect-exit K  required CLI exit code (default 0)
#
# How wokwi-cli is stopped: it writes the VCD on SIGINT (measured, see the PR),
# so the script sends SIGINT as soon as the CLI has exited. wokwi-cli's own
# exit code is then 130, which is normal here and not checked.
# -q is not passed: it also suppresses the "RFC 2217 server listening" line the
# script waits for (measured with wokwi-cli 0.29.1).
set -u

root=$(cd "$(dirname "$0")/.." && pwd)
WOKWI=${WOKWI:-$(command -v wokwi-cli || echo "$HOME/bin/wokwi-cli")}
DOTNET=${DOTNET:-$(command -v dotnet || echo "$HOME/.dotnet/dotnet")}
CLI_DLL=${CLI_DLL:-$root/host/src/ChamberNode.Cli/bin/Release/net10.0/chambernode.dll}

diagram=diagram.json
vcd=
sim_ms=
expect=0
while [ $# -gt 0 ]; do
  case $1 in
    --diagram) diagram=$2; shift 2 ;;
    --vcd) vcd=$2; shift 2 ;;
    --sim-ms) sim_ms=$2; shift 2 ;;
    --expect-exit) expect=$2; shift 2 ;;
    --) shift; break ;;
    *) echo "sim_run: unknown option $1" >&2; exit 64 ;;
  esac
done
interactive=
[ $# -gt 0 ] || interactive=1
# Default safety cap: 60 s for a scripted run, 10 min for an interactive one.
if [ -z "$sim_ms" ]; then
  if [ -n "$interactive" ]; then sim_ms=600000; else sim_ms=60000; fi
fi

# The token is only exported to wokwi-cli; it is never printed or logged.
if [ -f "$HOME/.config/wokwi/env" ]; then
  set +x
  # shellcheck disable=SC1091
  . "$HOME/.config/wokwi/env"
fi
if [ -z "${WOKWI_CLI_TOKEN:-}" ]; then
  echo "sim_run: WOKWI_CLI_TOKEN is not set" >&2
  exit 78
fi
export WOKWI_CLI_TOKEN

case $vcd in
  ""|/*) ;;
  *) vcd=$PWD/$vcd ;;
esac
if [ -n "$vcd" ]; then
  mkdir -p "$(dirname "$vcd")"
  rm -f "$vcd"
fi

log=$(mktemp "${TMPDIR:-/tmp}/wokwi-cli.XXXXXX")
wpid=
cleanup() {
  if [ -n "$wpid" ] && kill -0 "$wpid" 2>/dev/null; then
    kill -INT "$wpid" 2>/dev/null
    wait "$wpid" 2>/dev/null
  fi
  rm -f "$log"
}
trap cleanup EXIT

wargs=(--timeout "$sim_ms" --diagram-file "$diagram")
[ -n "$vcd" ] && wargs+=(--vcd-file "$vcd")
(cd "$root/sim" && exec "$WOKWI" "${wargs[@]}" .) >"$log" 2>&1 &
wpid=$!

ready=
for _ in $(seq 1 120); do   # 120 x 0.5 s = 60 s wall-clock cap
  if grep -q "RFC 2217 server listening" "$log" 2>/dev/null; then ready=1; break; fi
  if ! kill -0 "$wpid" 2>/dev/null; then break; fi
  sleep 0.5
done
if [ -z "$ready" ]; then
  echo "sim_run: wokwi-cli did not report 'RFC 2217 server listening'; its output:" >&2
  cat "$log" >&2
  exit 3
fi

if [ -n "$interactive" ]; then
  echo "sim_run: simulator running; RFC 2217 serial port on localhost:4000. Ctrl-C stops it."
  echo "sim_run: connect from another terminal with"
  echo "  chambernode --tcp localhost:4000 <command>     e.g. ping hello"
  echo "  (this checkout: $DOTNET $CLI_DLL --tcp localhost:4000 <command>)"
  trap 'exit 130' INT TERM
  # wait returns when wokwi-cli exits on its own (--sim-ms cap) or a signal arrives.
  wait "$wpid" 2>/dev/null
  wpid=
  exit 0
fi

"$DOTNET" "$CLI_DLL" --tcp localhost:4000 "$@"
cli_rc=$?

# Stop wokwi-cli the way the measurement showed works: SIGINT, then wait for the VCD to be flushed.
kill -INT "$wpid" 2>/dev/null
wait "$wpid" 2>/dev/null
wpid=

rc=0
if [ "$cli_rc" -ne "$expect" ]; then
  echo "sim_run: chambernode exited $cli_rc, expected $expect" >&2
  rc=1
fi
if [ -n "$vcd" ] && [ ! -s "$vcd" ]; then
  echo "sim_run: no VCD was written to $vcd" >&2
  rc=1
fi
exit $rc
