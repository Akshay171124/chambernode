#!/usr/bin/env bash
# Run every row of tools/captures.tsv in the Wokwi simulator and write
# docs/captures/<name>.vcd and <name>.sr. Uses one simulator run per row.
# Needs WOKWI_CLI_TOKEN (sim_run.sh sources ~/.config/wokwi/env), sigrok-cli,
# the built firmware/chips and the built CLI (make cli).
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"
mkdir -p docs/captures
fail=0
while IFS=$'\t' read -r name diagram cli_args expect_exit decoder expected extra; do
  case $name in ''|'#'*) continue ;; esac
  echo "== $name: $cli_args (diagram $diagram, expect exit $expect_exit)"
  # shellcheck disable=SC2086  # cli_args is a whitespace-separated word list
  if ! tools/sim_run.sh --diagram "$diagram" --vcd "docs/captures/$name.vcd" \
        --expect-exit "$expect_exit" -- $cli_args; then
    echo "capture: $name FAILED" >&2; fail=1; continue
  fi
  sigrok-cli -I vcd:downsample=50 -i "docs/captures/$name.vcd" -o "docs/captures/$name.sr"
done < tools/captures.tsv
exit $fail
