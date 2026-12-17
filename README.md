# ChamberNode

ChamberNode is an RP2040 environmental-chamber node: C++17 firmware that reads a BME280 sensor over I2C and a W25Q32JV flash over SPI, and talks to a C# host tool through a COBS-framed, CRC-protected UART protocol. Firmware logic is portable and unit-tested on the host with GoogleTest.

> **Everything in this repo runs in the Wokwi simulator. No physical hardware was used.**

## What it is

A simulated process-controller node. The RP2040 firmware (C++17) reads a BME280 temperature and pressure sensor over I2C and a W25Q32JV flash over SPI. A C# (.NET 10) host CLI talks to it over a UART using a COBS-framed, CRC-16 protocol with retries and duplicate suppression. The firmware's logic sits behind small hardware interfaces, so the protocol, drivers and dispatcher are unit-tested on the host with GoogleTest. Phase 1 is the buses: I2C, SPI and UART, with logic-analyzer captures of each.

## What is simulated

Everything: simulated (Wokwi, wokwi-cli 0.29.1). The firmware ELF built for the RP2040 runs in Wokwi. The BME280 and W25Q32JV are Wokwi custom chips written for this project (`sim/chips/`), plus a fault chip that holds the I2C bus low. The host CLI reaches the simulated UART through an RFC 2217 TCP server on port 4000. The logic analyzer is Wokwi's, and its VCD output is decoded with sigrok. The models have fidelity limits, listed in [docs/simulation.md](docs/simulation.md).

## Architecture

```
  Host (C#, .NET 10)                         Simulated node (Wokwi)
  +--------------------------+               +-------------------------------+
  | ChamberNode.Cli          |               | app: main loop, boot log,     |
  |   commands, exit codes   |               |      Phase1Services           |
  +--------------------------+               +-------------------------------+
  | ChamberNode.Protocol     |               | protocol: FrameParser,        |
  |   Transport (retry/seq)  |               |   Dispatcher (dedup), COBS,   |
  |   FrameCodec, COBS, CRC  |               |   CRC-16, log frames          |
  |   TcpRfc2217Link (link)  |               +-------------------------------+
  +------------+-------------+               | drivers: Bme280, W25qFlash    |
               |                             +-------------------------------+
               |                             | hal: I2C / SPI / UART / GPIO  |
               |                             |   interfaces + rp2040 impl    |
               |                             +---------------+---------------+
               |                                             |
               |   COBS frames, 115200 baud, via an          |   I2C0, SPI0
               +----- RFC 2217 TCP server (port 4000) ------>+---> sim/chips: bme280, w25q
                                                             |     (bus_jammer: fault diagram only)
                                                             +---> logic analyzer
```

The wire protocol is documented in [docs/protocol.md](docs/protocol.md).

## Quick start

Clone with `git clone --recurse-submodules` (FreeRTOS-Kernel is a submodule); in an existing clone run `git submodule update --init`.

```
make test           # C++ (GoogleTest), .NET and Python tool tests
make firmware       # build the RP2040 firmware (UF2 and ELF) into build/firmware
make chips          # compile the Wokwi custom chips to WASM into build/chips (needs wokwi-cli)
make sim-smoke      # run ping, read-sensor, read-flash-id and flash-selftest in the simulator
make captures       # regenerate every capture in docs/captures
make check-captures # decode the committed captures and check them (needs sigrok-cli)
```

- `make firmware` needs the Pico SDK and an Arm GNU toolchain: set `PICO_SDK_PATH` and `PICO_TOOLCHAIN_PATH` (the Makefile has defaults under `$HOME`).
- `make chips` only runs `wokwi-cli chip compile`: it needs `wokwi-cli` but no token and uses no Wokwi minutes.
- `make sim-smoke` and `make captures` run `wokwi-cli` (simulated (Wokwi, wokwi-cli 0.29.1)) and need `WOKWI_CLI_TOKEN` in the environment (or in `~/.config/wokwi/env`, which `tools/sim_run.sh` reads). They use Wokwi simulation minutes; see [docs/simulation.md](docs/simulation.md#free-plan-limits).
- `make check-captures` needs `sigrok-cli` and uses no Wokwi minutes.
- Interactive use: `make sim ARGS="ping hello"` runs those CLI arguments in the simulator and exits. `make sim` with no `ARGS` keeps the simulator running, with the serial port on `localhost:4000`, until Ctrl-C; from another terminal run `chambernode --tcp localhost:4000 ping hello` (or `dotnet host/src/ChamberNode.Cli/bin/Release/net10.0/chambernode.dll --tcp localhost:4000 ping hello`). It runs `wokwi-cli` too, so it needs the token and uses Wokwi minutes (capped at 10 minutes of simulated time unless `tools/sim_run.sh --sim-ms N` is used directly).

## Wiring

From `sim/diagram.json` (GPIO numbers match `firmware/app/pins.hpp`). Full details, the analyzer channels and the pull-up note are in [docs/wiring.md](docs/wiring.md).

| Pico pin | Function | Connected to |
|---|---|---|
| GP0 | UART0 TX | host link (serial monitor RX) |
| GP1 | UART0 RX | host link (serial monitor TX) |
| GP4 | I2C0 SDA | BME280 SDA |
| GP5 | I2C0 SCL | BME280 SCL |
| GP16 | SPI0 MISO | W25Q MISO |
| GP17 | flash CS (GPIO) | W25Q CS |
| GP18 | SPI0 SCK | W25Q SCK |
| GP19 | SPI0 MOSI | W25Q MOSI |

## Diagram

![Wiring diagram generated from sim/diagram.json](docs/figures/wiring.svg)

This diagram is generated from `sim/diagram.json` by `tools/render_diagram.py` (`make figures`); it is not a screenshot of Wokwi.

## Captures

All captures are simulated (Wokwi, wokwi-cli 0.29.1): the real firmware ELF and the host CLI, with Wokwi's logic analyzer writing the VCD. Each decode below comes from the committed `.decoded.txt` (sigrok-cli 0.7.2 output). The `.vcd` is the raw capture and the `.sr` opens in PulseView if you want to explore it. The waveform figures are not PulseView screenshots: `tools/render_capture.py` draws each one as an SVG from the committed `.vcd`, with the decoder boxes taken from sigrok-cli, and `make figures` regenerates them (CI checks they are up to date). `make captures` regenerates the captures and `make check-captures` re-checks them.

| Capture | What the decode shows | Files | Waveform (generated) |
|---|---|---|---|
| `i2c_chip_id` | Four transactions to address 0x76. The first writes register D0 and reads back 0x60, the BME280 chip ID. The next writes B6 to register E0, then register F3 reads 00, then register 88 is read for 24 bytes. All address bytes are ACKed, and the sequence ends with a NACK on the last byte and a Stop. | [vcd](docs/captures/i2c_chip_id.vcd), [sr](docs/captures/i2c_chip_id.sr), [decode](docs/captures/i2c_chip_id.decoded.txt) | <a href="docs/figures/i2c_chip_id.svg"><img src="docs/figures/i2c_chip_id.svg" width="480" alt="Generated waveform of i2c_chip_id"></a> |
| `i2c_burst_read_100k` | Seven transactions to 0x76: the chip-ID read, the E0/B6 write, an F3 read, the 24-byte read from 88, an F4/25 write, a second F3 read, then a read from F7 that returns six bytes (66 43 00 7E DC 00) before the NACK and Stop. SCL frequency of that last transaction is in the measurements table. | [vcd](docs/captures/i2c_burst_read_100k.vcd), [sr](docs/captures/i2c_burst_read_100k.sr), [decode](docs/captures/i2c_burst_read_100k.decoded.txt) | <a href="docs/figures/i2c_burst_read_100k.svg"><img src="docs/figures/i2c_burst_read_100k.svg" width="480" alt="Generated waveform of i2c_burst_read_100k"></a> |
| `i2c_burst_read_400k` | Same seven transactions and the same F7 read of 66 43 00 7E DC 00 as the 100 kHz capture; the decoded text is identical, and the clock rate is the only difference, measured below. It was made after the CLI set the bus to 400000 Hz. The two waveform thumbnails use different time scales; [the comparison figure](docs/figures/i2c_clock_compare.svg) puts both on one scale. | [vcd](docs/captures/i2c_burst_read_400k.vcd), [sr](docs/captures/i2c_burst_read_400k.sr), [decode](docs/captures/i2c_burst_read_400k.decoded.txt) | <a href="docs/figures/i2c_burst_read_400k.svg"><img src="docs/figures/i2c_burst_read_400k.svg" width="480" alt="Generated waveform of i2c_burst_read_400k"></a> |
| `i2c_nack_absent` | Two transactions, each only an address write to 0x76 that gets a NACK, then a Stop. No data bytes appear. This is the sensor-absent diagram, where the BME280 chip does not acknowledge. | [vcd](docs/captures/i2c_nack_absent.vcd), [sr](docs/captures/i2c_nack_absent.sr), [decode](docs/captures/i2c_nack_absent.decoded.txt) | <a href="docs/figures/i2c_nack_absent.svg"><img src="docs/figures/i2c_nack_absent.svg" width="480" alt="Generated waveform of i2c_nack_absent"></a> |
| `i2c_bus_recovery` | Four transactions to 0x76 (chip-ID read of 0x60, E0/B6 write, F3 read, 24-byte read from 88), all ACKed, with no decoder warnings. This is the bus-jammed diagram, where a fault chip holds SDA low at start-up. `vcd_tool.py scl-rises-before-sda-release` counts 5 SCL rising edges before SDA is released, which matches the chip's `release_after` setting of 5. | [vcd](docs/captures/i2c_bus_recovery.vcd), [sr](docs/captures/i2c_bus_recovery.sr), [decode](docs/captures/i2c_bus_recovery.decoded.txt) | <a href="docs/figures/i2c_bus_recovery.svg"><img src="docs/figures/i2c_bus_recovery.svg" width="480" alt="Generated waveform of i2c_bus_recovery"></a> |
| `spi_jedec_id` | Two flash ID reads in this decode, each showing the bytes 9F (the command), EF, 40, 16 (the JEDEC ID of the W25Q32JV). The decode interleaves MISO then MOSI per word, so each pair reads MISO first. In the first window the leading MISO byte reads 7F, not FF: MISO is 0 from the start of the capture, CS falls at 5882152 ns, the first SCK rise is at 5882992 ns and MISO only rises (the model idles high) at 5883248 ns, so bit 7 is sampled low. In the second window MISO rises with CS, so it reads FF. | [vcd](docs/captures/spi_jedec_id.vcd), [sr](docs/captures/spi_jedec_id.sr), [decode](docs/captures/spi_jedec_id.decoded.txt) | <a href="docs/figures/spi_jedec_id.svg"><img src="docs/figures/spi_jedec_id.svg" width="480" alt="Generated waveform of spi_jedec_id"></a> |
| `spi_page_program_busy` | Decoded as MOSI bytes only. After two JEDEC ID reads it shows write-enable (06), a status read (05 00), sector erase (20) at address 3F F0 00, and a long run of status reads (05) while the flash is busy. Then come write-enable (06), a status read (05 00), then a page program (02) at 3F F0 E0 with 32 data bytes stepping by 7 (03, 0A, 11, ...), more status reads, and a second program at 3F F1 00 that continues the pattern (E3, EA, F1, ...). A read command (03) follows, with 3F F0 E0 as its address; the FF bytes after it are the host's dummy bytes on MOSI, and MISO is not decoded in this capture. | [vcd](docs/captures/spi_page_program_busy.vcd), [sr](docs/captures/spi_page_program_busy.sr), [decode](docs/captures/spi_page_program_busy.decoded.txt) | <a href="docs/figures/spi_page_program_busy.svg"><img src="docs/figures/spi_page_program_busy.svg" width="480" alt="Generated waveform of spi_page_program_busy"></a> |
| `uart_frame` | Thirteen bytes decoded on the RX channel: 04 10 01 05 08 68 65 6C 6C 6F 9A B6 00. This is the on-the-wire form of a Ping request with sequence 16 and payload "hello", ending in the 0x00 delimiter. It is the worked example in [docs/protocol.md](docs/protocol.md). | [vcd](docs/captures/uart_frame.vcd), [sr](docs/captures/uart_frame.sr), [decode](docs/captures/uart_frame.decoded.txt) | <a href="docs/figures/uart_frame.svg"><img src="docs/figures/uart_frame.svg" width="480" alt="Generated waveform of uart_frame"></a> |

## Measurements

simulated (Wokwi, wokwi-cli 0.29.1). Only the two SCL frequencies below are reported. They are what the simulated firmware clocks out, not measurements of a physical bus.

| Capture | I2C mode | SCL frequency | Method | Date |
|---|---|---|---|---|
| `i2c_burst_read_100k` | 100 kHz | 100000 Hz | `tools/vcd_tool.py scl-freq --last-transaction` | 2026-12-16 |
| `i2c_burst_read_400k` | 400 kHz | 399361 Hz | `tools/vcd_tool.py scl-freq --last-transaction` | 2026-12-16 |

[docs/figures/i2c_clock_compare.svg](docs/figures/i2c_clock_compare.svg) draws the start of both final transactions on one time scale (generated from the two VCDs; it labels the SCL frequencies as measured from the VCD).

The tool measures the median SCL period of the last transaction (the F7 read) in the VCD. The 400 kHz figure is not exactly 400000 because of the SDK's integer divider. Computed, not measured: 125e6 / 313 = 399361 Hz (the SDK rounds the divider to 313 clocks per SCL period; 125 MHz is the system clock of this build). The same arithmetic gives 125e6 / 1250 = 100000 Hz. The date is the commit date of the captures.

## Building it for real

Parts list, from the original project brief:

| Part | Role |
|---|---|
| Raspberry Pi Pico (RP2040), with headers | MCU |
| BME280 breakout (BMP280 also fine) | I2C sensor: temperature, pressure. The chip ID tells them apart: 0x60 is a BME280, 0x58 a BMP280. |
| W25Q32 or W25Q64 SPI NOR flash module | Recipe and fault-log storage. The firmware accepts both and uses 4 MiB of either (a W25Q64's upper half stays unused). |
| USB-to-UART adapter (CP2102 or FT232) set to 3.3 V logic | Host link |
| 8-channel 24 MHz logic analyzer (fx2lafw-compatible) + PulseView (sigrok) | Decode and capture every bus |
| Breadboard, jumpers, LEDs, resistors; optional small 5 V fan with a logic-level MOSFET | Actuators standing in for heater and pump |
| Optional: second Pico | I2C target node (Phase 4), or SWD debug probe |

**Untested on physical hardware.** Verify the pin assignments against the official Pico pinout before wiring (see [docs/wiring.md](docs/wiring.md)). Two simulator differences to keep in mind: the simulated flash has a 2 MiB backing store, although it reports a 4 MiB part (addresses above 2 MiB alias the lower half), and the simulator reports an I2C address NACK differently from silicon, which the firmware's HAL maps to the same `Nack` status. Both are explained in [docs/simulation.md](docs/simulation.md#w25q-backing-store-is-2-mib).
