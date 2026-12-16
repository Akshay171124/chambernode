#pragma once

#include <cstdint>

#include "hal/rp2040/rp2040_gpio.hpp"
#include "hal/spi_bus.hpp"

namespace cn {

// SPI0 master, 1 MHz, mode 0 (CPOL 0, CPHA 0), MSB first, 8-bit frames.
// `sck`/`mosi`/`miso` must be SPI0 pins. Chip select is a plain GPIO, not the
// SPI block's own CSn: with CPHA 0 the PL022 pulses CSn high between bytes,
// but a flash command must hold CS low across opcode, address and data.
class Rp2040Spi : public SpiBus {
 public:
  static constexpr uint32_t kHz = 1000000;

  Rp2040Spi(Rp2040Gpio& cs, uint8_t sck, uint8_t mosi, uint8_t miso)
      : cs_(cs), sck_(sck), mosi_(mosi), miso_(miso) {}

  // CS actively driven high (deselected) first, then the SPI block and its
  // pins. Before this the pad's reset pull-down holds CS weakly low.
  void init();

  void select() override;
  void deselect() override;
  // Every call returns only after the last bit has been clocked, so CS may
  // be raised straight after it.
  [[nodiscard]] Status transfer(ByteSpan tx, MutableByteSpan rx) override;
  [[nodiscard]] Status write(ByteSpan tx) override;
  [[nodiscard]] Status read(MutableByteSpan rx, uint8_t fill = 0x00) override;

 private:
  Rp2040Gpio& cs_;
  uint8_t sck_;
  uint8_t mosi_;
  uint8_t miso_;
};

}  // namespace cn
