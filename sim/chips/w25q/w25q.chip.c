/*
 * Wokwi custom chip adapter for the W25Q32JV model. The Wokwi SPI API has no
 * chip-select pin, so this chip watches CS itself: CS low starts a one-byte
 * SPI transfer, each completed byte is fed to the model and the next MISO
 * byte is preloaded, CS high stops SPI and executes the instruction.
 * Silent unless built with -DCHIP_DEBUG.
 */
#include "wokwi-api.h"
#include "w25q_model.h"

#include <stdint.h>
#include <stdio.h>

/* Backing store. JEDEC reports a 4 MiB part (capacity byte 0x16), but Wokwi
 * caps a chip at 64 WASM pages (4 MiB in total, code and stack included). A
 * 4 MiB array failed to load with:
 *   Failed to load chip-w25q: Error: chip-w25q requires 66 memory pages,
 *   more than the 64 page limit
 * so the backing store is 2 MiB. The model reduces addresses modulo this
 * size, so addresses >= 2 MiB alias the lower half. Phase 1 writes only the
 * self-test sector 0x3FF000, which stays contiguous under the wrap (it lands
 * at 0x1FF000). A sparse store is planned for Phase 2. */
#define FLASH_SIZE (2u * 1024u * 1024u)

typedef struct {
  w25q_model_t model;
  pin_t cs;
  spi_dev_t spi;
  timer_t timer;
  bool cs_low;
  uint8_t byte_buf[1];
  uint64_t last_ns;  /* simulated time up to which the model has been advanced */
  uint32_t attr_stuck_busy;
} chip_state_t;

static uint8_t flash_mem[FLASH_SIZE];

static void sync_time(chip_state_t *chip) {
  uint64_t now = get_sim_nanos();
  uint64_t us = (now - chip->last_ns) / 1000u;
  while (us > 0) {
    uint32_t step = us > UINT32_MAX ? UINT32_MAX : (uint32_t)us;
    w25q_model_advance_us(&chip->model, step);
    chip->last_ns += (uint64_t)step * 1000u;
    us -= step;
  }
}

/* One-shot timer for the end of BUSY. Never armed while stuck busy: the model
 * reports UINT32_MAX there and nothing would ever change. */
static void arm_timer(chip_state_t *chip) {
  timer_stop(chip->timer);
  if (chip->model.stuck_busy) {
    return;
  }
  uint32_t remaining = w25q_model_busy_remaining_us(&chip->model);
  if (remaining > 0) {
    timer_start(chip->timer, remaining, false);
  }
}

static void on_timer(void *user_data) {
  chip_state_t *chip = user_data;
  sync_time(chip);
  arm_timer(chip);
}

static void start_byte(chip_state_t *chip) {
  chip->byte_buf[0] = w25q_model_next_miso(&chip->model);
  spi_start(chip->spi, chip->byte_buf, 1);
}

static void on_spi_done(void *user_data, uint8_t *buffer, uint32_t count) {
  chip_state_t *chip = user_data;
  if (count == 1) {
    sync_time(chip);  /* RDSR1 polling must see BUSY clear in simulated time */
    w25q_model_on_mosi(&chip->model, buffer[0]);
#ifdef CHIP_DEBUG
    printf("w25q: mosi 0x%02x\n", (unsigned)buffer[0]);
#endif
  }
  if (chip->cs_low) {
    start_byte(chip);
  }
}

static void on_cs_change(void *user_data, pin_t pin, uint32_t value) {
  (void)pin;
  chip_state_t *chip = user_data;
  sync_time(chip);
  if (value == LOW) {
    chip->cs_low = true;
    w25q_model_cs_low(&chip->model);
    start_byte(chip);
  } else {
    chip->cs_low = false;
    spi_stop(chip->spi);
    w25q_model_cs_high(&chip->model);
    arm_timer(chip);
  }
}

void chip_init(void) {
  static chip_state_t chip;

  chip.attr_stuck_busy = attr_init("stuck_busy", 0);

  w25q_model_init(&chip.model, flash_mem, FLASH_SIZE, 0xEF, 0x40, 0x16);
  w25q_model_set_stuck_busy(&chip.model, attr_read(chip.attr_stuck_busy) != 0);
  chip.last_ns = get_sim_nanos();

  timer_config_t timer_config = {0};
  timer_config.user_data = &chip;
  timer_config.callback = on_timer;
  chip.timer = timer_init(&timer_config);

  spi_config_t spi = {0};
  spi.sck = pin_init("SCK", INPUT);
  spi.mosi = pin_init("MOSI", INPUT);
  spi.miso = pin_init("MISO", INPUT);
  spi.mode = 0;
  spi.done = on_spi_done;
  spi.user_data = &chip;
  chip.spi = spi_init(&spi);

  chip.cs = pin_init("CS", INPUT_PULLUP);
  pin_watch_config_t watch = {0};
  watch.edge = BOTH;
  watch.pin_change = on_cs_change;
  watch.user_data = &chip;
  pin_watch(chip.cs, &watch);
}
