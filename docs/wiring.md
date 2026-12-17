# Wiring

This is the wiring of the ChamberNode Phase 1 simulation. It is defined by `sim/diagram.json` and mirrored in the firmware by `firmware/app/pins.hpp` ("change both together"). Everything here describes the Wokwi simulation, simulated (Wokwi, wokwi-cli 0.29.1). Nothing was built or measured on physical hardware.

Verify against the official Pico pinout before building physically.

## Pin table

The board is a `wokwi-pi-pico`. The two files agree on every pin used: `diagram.json` connects the pins below, and `pins.hpp` defines the same GPIO numbers (`kUartTx` 0, `kUartRx` 1, `kI2cSda` 4, `kI2cScl` 5, `kSpiMiso` 16, `kFlashCs` 17, `kSpiSck` 18, `kSpiMosi` 19). No mismatch was found.

| Pico pin | Function | Connected to | Peripheral (firmware) |
|---|---|---|---|
| GP0 | UART0 TX | `$serialMonitor:RX` | UART0, 115200 baud (`rp2040_uart.hpp:18`) |
| GP1 | UART0 RX | `$serialMonitor:TX` | UART0 |
| GP4 | I2C0 SDA | `bme:SDA` | I2C0, 100 kHz default |
| GP5 | I2C0 SCL | `bme:SCL` | I2C0 |
| GP16 | SPI0 RX (MISO) | `flash:MISO` | SPI0, mode 0, 1 MHz (`rp2040_spi.hpp:16`, `rp2040_spi.cpp:17`) |
| GP17 | Flash CS | `flash:CS` | Plain GPIO, driven by firmware |
| GP18 | SPI0 SCK | `flash:SCK` | SPI0 |
| GP19 | SPI0 TX (MOSI) | `flash:MOSI` | SPI0 |
| 3V3 | Supply | `bme:VCC`, `flash:VCC` | |
| GND.8 | Ground | `bme:GND`, `flash:GND`, `logic1:GND` | |

Parts: `chip-bme280` (id `bme`) and `chip-w25q` (id `flash`) are the custom chips in `sim/chips/`. The BME280 chip answers at I2C address 0x76 (`bme280.chip.c:108`).

The UART is the host link. In the simulation it is exposed as the RFC 2217 TCP port 4000 (`sim/wokwi.toml`, `rfc2217ServerPort`); see `docs/protocol.md` section 9.

## Logic analyzer

The `wokwi-logic-analyzer` (id `logic1`) has 8 channels. Their names come from `channelNames` in `diagram.json` and are, in order:

| Channel | Name | Probes | Pico pin |
|---|---|---|---|
| D0 | SDA | I2C data | GP4 |
| D1 | SCL | I2C clock | GP5 |
| D2 | SCK | SPI clock | GP18 |
| D3 | MOSI | SPI controller out | GP19 |
| D4 | MISO | SPI controller in | GP16 |
| D5 | CS | Flash chip select | GP17 |
| D6 | TX | UART0 TX | GP0 |
| D7 | RX | UART0 RX | GP1 |

## Pull-ups

In the simulation the I2C pull-ups come from two sources, and the diagram contains no pull-up resistors:

- the BME280 chip declares its SDA and SCL pins as `INPUT_PULLUP` (`sim/chips/bme280/bme280.chip.c:109-110`);
- the firmware enables the RP2040 pad pull-ups on SDA and SCL, both in `Rp2040I2c::init()` (`rp2040_i2c.cpp:70-71`) and in the start-up bus check (`main.cpp:70-76`).

The flash chip's CS pin is also declared `INPUT_PULLUP` (`w25q.chip.c:126`).

These weak pulls are a simulation convenience. I2C practice is to use external pull-up resistors on SDA and SCL, so a physical build should add them. That is a statement about I2C hardware practice, not a measured or tested claim for this project.

## Diagram variants

Four diagrams exist in `sim/`. They differ from `diagram.json` only as shown.

| File | Difference from `diagram.json` | Purpose |
|---|---|---|
| `diagram.json` | Baseline. | Pico, BME280, W25Q flash and the logic analyzer, all working. |
| `diagram-sensor-absent.json` | The `bme` part has `"present": "0"`. | The BME280 chip does not acknowledge its address. Models an unplugged sensor. |
| `diagram-bus-jammed.json` | Adds a `chip-bus-jammer` (id `jam`, `"jam": "1"`) wired to GP4 (SDA) and GP5 (SCL). | The jammer holds SDA low from the start and releases it after a number of SCL rising edges (`release_after`, default 5, `bus_jammer.chip.c:40`). Exercises I2C bus recovery. |
| `diagram-trace.json` | The logic analyzer's `channelNames` and D0-D7 wires (see Phase 2 trace pins below). | Captures the Phase 2 task trace pins. |

The chip binaries for all four are declared in `sim/wokwi.toml`.

## Phase 2 trace pins

`sim/diagram-trace.json` has the same parts and wiring as `diagram.json`. Only the logic analyzer differs: its `channelNames` are `T_COMMS,T_CONTROL,T_SENSOR,T_STORAGE,T_RXISR,RX,TX,SCL`, wired to GP10, GP11, GP12, GP13, GP14, GP1, GP0 and GP5. Each Phase 2 task toggles its trace GPIO while it runs. The priority-inversion demo builds reuse the same channel names with different meanings.

| Channel | Pico pin | Normal build | Priority-inversion demo builds |
|---|---|---|---|
| D0 `T_COMMS` | GP10 | CommsTask running | High-priority task |
| D1 `T_CONTROL` | GP11 | ControlTask running | Medium-priority task |
| D2 `T_SENSOR` | GP12 | SensorTask running | Low-priority task |
| D3 `T_STORAGE` | GP13 | StorageTask running | Shared resource held |
| D4 `T_RXISR` | GP14 | UART RX interrupt handler | High-priority task waiting |
| D5 `RX` | GP1 | UART0 RX | UART0 RX |
| D6 `TX` | GP0 | UART0 TX | UART0 TX |
| D7 `SCL` | GP5 | I2C0 SCL | I2C0 SCL |

`tools/vcd_tool.py` measures these captures with `period-stats`, `latency`, `high-durations` and `find-preemption`. Times are printed in microseconds, rounded to 3 decimals.
