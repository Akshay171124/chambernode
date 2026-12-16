#include "hal/rp2040/rp2040_spi.hpp"

#include "hardware/gpio.h"
#include "hardware/spi.h"

namespace cn {

void Rp2040Spi::init() {
  // CS first: Rp2040Gpio::init leaves the pin an undriven input, and
  // setOutput(true) latches the high level before it enables the driver, so
  // the flash never sees CS driven low here (see Gpio::setOutput).
  cs_.init();
  cs_.setOutput(true);
  spi_init(spi0, kHz);
  spi_set_format(spi0, 8, SPI_CPOL_0, SPI_CPHA_0, SPI_MSB_FIRST);
  gpio_set_function(sck_, GPIO_FUNC_SPI);
  gpio_set_function(mosi_, GPIO_FUNC_SPI);
  gpio_set_function(miso_, GPIO_FUNC_SPI);
}

void Rp2040Spi::select() { cs_.setOutput(false); }

void Rp2040Spi::deselect() { cs_.setOutput(true); }

// The SDK calls below always move every byte and return the length; they
// only return once the last frame has finished shifting.
Status Rp2040Spi::transfer(ByteSpan tx, MutableByteSpan rx) {
  if (tx.size != rx.size) return Status::InvalidArg;
  spi_write_read_blocking(spi0, tx.data, rx.data, tx.size);
  return Status::Ok;
}

Status Rp2040Spi::write(ByteSpan tx) {
  spi_write_blocking(spi0, tx.data, tx.size);
  return Status::Ok;
}

Status Rp2040Spi::read(MutableByteSpan rx, uint8_t fill) {
  spi_read_blocking(spi0, fill, rx.data, rx.size);
  return Status::Ok;
}

}  // namespace cn
