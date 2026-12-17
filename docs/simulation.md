# Simulation

ChamberNode Phase 1 runs in the Wokwi simulator: an RP2040 board, two custom chips (a BME280 and a W25Q32JV flash) and an optional bus-fault chip. Every result in this project is simulated (Wokwi, wokwi-cli 0.29.1). Nothing here was run on physical hardware, and the models are not a substitute for it.

## Model fidelity limits

| Area | Limit | Source |
|---|---|---|
| Timing | The models use typical datasheet timings, not worst-case ones. Flash BUSY lasts the typical page-program (0.4 ms) and sector-erase (45 ms) times, though the datasheet maxima are 3 ms and 400 ms, so the driver must still wait for the maxima. BME280 measurement time is the typical value from the datasheet's measurement-time appendix. | `w25q_model.h` "Modelling choices"; `bme280_model.c:254-258` |
| BME280 features | Temperature and pressure only. Humidity is not modelled, and there is no IIR filter (the resolution formula assumes the filter is off). Which low bits of the result are valid is not stated by the datasheet, so the model's choice is a modelling choice. | `bme280_model.h:1-3`; `bme280_model.c:199-204,254-257` |
| BME280 address | Fixed at 0x76. | `bme280.chip.c:108`; `bme280_model.c:17` |
| W25Q instruction subset | WREN 06, WRDI 04, RDSR1 05, READ 03, PP 02, SE 20 (4 KB), JEDEC ID 9F. Any other instruction is accepted and ignored: MISO reads 0xFF and no state changes. | `w25q_model.h:1-15` |
| W25Q while busy | Every instruction except RDSR1 is ignored, WREN included. The real part also accepts suspend instructions; they are not modelled. | `w25q_model.h` "Modelling choices" |
| W25Q programming | Programming ANDs the byte into memory. The datasheet does not say what happens when an already-0 bit is programmed; AND is a modelling choice based on how NOR flash works. | `w25q_model.h` "Modelling choices" |
| W25Q capacity | See below: 2 MiB backing store. | `w25q.chip.c:14-28` |
| CPU model | The RP2040 is simulated by rp2040js inside Wokwi. rp2040js is not documented as cycle-accurate, so no cycle-level timing claim is made. The firmware runs on one core and never starts the second. | stated in the project brief; not verified against rp2040js. One core: `grep multicore firmware` finds nothing |
| Pull-ups | The bus pull-ups are weak internal pulls (see `docs/wiring.md`). | `docs/wiring.md` |

### W25Q backing store is 2 MiB

The model reports a 4 MiB part (JEDEC capacity byte 0x16), but Wokwi caps a chip at 64 WASM pages (4 MiB in total, code and stack included). A 4 MiB array failed to load. The header of `sim/chips/w25q/w25q.chip.c` records the error:

```
Failed to load chip-w25q: Error: chip-w25q requires 66 memory pages,
more than the 64 page limit
```

So the backing store is 2 MiB, and the model reduces addresses modulo that size: addresses at or above 2 MiB alias the lower half. Phase 1 writes only the self-test sector 0x3FF000, which lands at 0x1FF000 and stays contiguous under the wrap. The source notes a sparse store is planned for Phase 2.

### I2C NACK handling differs between the simulator and silicon

In the simulator's RP2040 model (rp2040js), an address NACK aborts the transfer and raises the TX_ABRT interrupt but not TX_EMPTY. The Pico SDK waits for TX_EMPTY, so it runs to its deadline and returns `PICO_ERROR_TIMEOUT` instead of a NACK result. The HAL reads the abort source after such a timeout and maps an address or data NACK to `Status::Nack` (`firmware/hal/rp2040/rp2040_i2c.cpp:23-58`). A timeout with no NACK in the abort source stays `Timeout`.

On silicon, a NACK sets TX_EMPTY, so the SDK takes its normal abort path and returns `PICO_ERROR_GENERIC` (address NACK) or a short count (data NACK), which the HAL also maps to `Nack`. That silicon behaviour is reasoned from the SDK source, as described in the code comments. It has not been measured here.

## Free-plan limits

Wokwi's limits depend on the plan, and they can change. The following was read from Wokwi's pages on 2026-12-16 (retrieved by fetching the pages; the figures are quoted as the pages stated them):

- Simulation time in Wokwi CI, per the CI getting-started page (https://docs.wokwi.com/wokwi-ci/getting-started): the cap is a sum over a rolling 30-day window, with 50 minutes for free users. A single CI session is capped at 5 minutes of wall-clock time for free and Hobby users.
- The pricing page (https://wokwi.com/pricing) lists the Community plan with unlimited simulations and unlimited public projects, and no unlisted (private) projects. It states no simulation-time, custom-chip or logic-analyzer limit for any plan, so none is claimed here.

The CI page says simulation time is "the sum of the simulation time of all the tests" and that "Each run counts against your minute quota". That page is about Wokwi CI. Whether a local `wokwi-cli` run uses the same quota is this project's inference, not something the pages state. How many runs fit in 50 minutes is not stated here. Check the two URLs above for the current numbers before relying on them.

## How to reproduce every capture

Everything below is simulated (Wokwi, wokwi-cli 0.29.1). The captures are the files in `docs/captures/`, one set per row of `tools/captures.tsv`: `<name>.vcd` (raw logic-analyzer output from Wokwi), `<name>.sr` (the same capture converted for PulseView) and `<name>.decoded.txt` (the sigrok decode).

### Regenerate: `make captures`

Needs `WOKWI_CLI_TOKEN` (set in the environment or in `~/.config/wokwi/env`), the built firmware and chips (`make firmware`, `make chips`), `sigrok-cli`, and uses Wokwi simulation minutes (one simulator run per row, 8 rows). It builds the host CLI (`make cli`) and runs `tools/capture.sh`, which does this for each row of `tools/captures.tsv`:

1. calls `tools/sim_run.sh` with the row's diagram, CLI arguments and expected CLI exit code;
2. `sim_run.sh` starts `wokwi-cli` in `sim/`, waits for its `RFC 2217 server listening` line, runs the host CLI against `localhost:4000`, then stops `wokwi-cli` with SIGINT, which makes it write the VCD (its own exit code is 130 then, which is expected and not checked);
3. checks that the CLI exited with the expected code and that the VCD is non-empty;
4. converts the VCD to `<name>.sr` with `sigrok-cli -I vcd:downsample=50`.

`wokwi-cli` is not run with `-q`. In wokwi-cli 0.29.1 that flag also suppresses the `RFC 2217 server listening` line the script waits for, so the script would never see the simulator become ready (comment at the top of `tools/sim_run.sh`).

`capture.sh` does not write the `.decoded.txt` files; `make check-captures` does.

### Check: `make check-captures`

Needs `sigrok-cli` on PATH and uses no Wokwi minutes. It runs `tools/check_captures.sh`, which for each row of `tools/captures.tsv`:

1. decodes the committed `.vcd` with sigrok-cli (I2C, SPI or UART decoder as the row says) into a temporary file, and replaces `<name>.decoded.txt` only if sigrok-cli succeeded;
2. checks that the row's expected annotations appear in order (`tools/check_annotations.py`);
3. for I2C rows, checks that SCL and SDA have initial values at time 0;
4. runs the row's extra check, if any: the SCL frequency of the last transaction is within a range (`tools/vcd_tool.py scl-freq --last-transaction`), or the number of SCL rising edges before SDA is released equals 5 (`scl-rises-before-sda-release`).

It prints `check-captures: N passed, M failed` and exits non-zero on any failure. If `sigrok-cli` is missing it exits 127 without touching the committed decodes.

### Smoke test: `make sim-smoke`

Needs the same token and builds as `make captures` and runs `tools/sim_smoke.sh` (one simulator run): ping, read-sensor, read-flash-id and flash-selftest against the simulated firmware, checking the temperature, the JEDEC ID and a pressure within 3 Pa of the model's 100000 Pa.
