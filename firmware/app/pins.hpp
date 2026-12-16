#pragma once

#include <cstdint>

namespace cn {
namespace pins {

// Raspberry Pi Pico wiring. Mirrored in sim/diagram.json; change both together.
constexpr uint8_t kUartTx = 0;    // UART0 TX
constexpr uint8_t kUartRx = 1;    // UART0 RX
constexpr uint8_t kI2cSda = 4;    // I2C0 SDA
constexpr uint8_t kI2cScl = 5;    // I2C0 SCL
constexpr uint8_t kSpiMiso = 16;  // SPI0 RX
constexpr uint8_t kFlashCs = 17;  // flash CS, driven as a plain GPIO
constexpr uint8_t kSpiSck = 18;   // SPI0 SCK
constexpr uint8_t kSpiMosi = 19;  // SPI0 TX

}  // namespace pins
}  // namespace cn
