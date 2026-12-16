/*
 * Wokwi custom chip adapter for the BME280 model. All behaviour lives in
 * bme280_model.c; this file only maps Wokwi callbacks onto it and keeps the
 * model's clock in step with simulated time. Silent unless built with
 * -DCHIP_DEBUG.
 */
#include "wokwi-api.h"
#include "bme280_model.h"

#include <stdint.h>
#include <stdio.h>

typedef struct {
  bme280_model_t model;
  timer_t timer;
  uint64_t last_ns;  /* simulated time up to which the model has been advanced */
  uint32_t attr_temperature;
  uint32_t attr_pressure;
} chip_state_t;

/* Bring the model's clock up to the current simulated time. Whole
 * microseconds only; the sub-microsecond remainder stays in last_ns. */
static void sync_time(chip_state_t *chip) {
  uint64_t now = get_sim_nanos();
  uint64_t us = (now - chip->last_ns) / 1000u;
  while (us > 0) {
    uint32_t step = us > UINT32_MAX ? UINT32_MAX : (uint32_t)us;
    bme280_model_advance_us(&chip->model, step);
    chip->last_ns += (uint64_t)step * 1000u;
    us -= step;
  }
}

/* (Re)arm the one-shot timer for the end of the current measurement. */
static void arm_timer(chip_state_t *chip) {
  timer_stop(chip->timer);
  uint32_t remaining = bme280_model_busy_remaining_us(&chip->model);
  if (remaining > 0) {
    timer_start(chip->timer, remaining, false);
  }
}

static void on_timer(void *user_data) {
  chip_state_t *chip = user_data;
  sync_time(chip);
  arm_timer(chip);  /* no-op unless a measurement is still running */
}

static void refresh_environment(chip_state_t *chip) {
  bme280_model_set_environment(&chip->model, (double)attr_read_float(chip->attr_temperature),
                               (double)attr_read(chip->attr_pressure));
}

static bool on_i2c_connect(void *user_data, uint32_t address, bool read) {
  chip_state_t *chip = user_data;
  sync_time(chip);
  bool ack = bme280_model_i2c_connect(&chip->model, (uint8_t)address, read);
#ifdef CHIP_DEBUG
  printf("bme280: connect 0x%02x %s -> %s\n", (unsigned)address, read ? "R" : "W", ack ? "ACK" : "NACK");
#endif
  return ack;
}

static uint8_t on_i2c_read(void *user_data) {
  chip_state_t *chip = user_data;
  sync_time(chip);
  return bme280_model_i2c_read(&chip->model);
}

static bool on_i2c_write(void *user_data, uint8_t data) {
  chip_state_t *chip = user_data;
  sync_time(chip);
  refresh_environment(chip);  /* a forced-mode write measures the current slider values */
  bool ack = bme280_model_i2c_write(&chip->model, data);
  arm_timer(chip);
#ifdef CHIP_DEBUG
  printf("bme280: write 0x%02x -> %s\n", (unsigned)data, ack ? "ACK" : "NACK");
#endif
  return ack;
}

static void on_i2c_disconnect(void *user_data) {
  chip_state_t *chip = user_data;
  sync_time(chip);
  bme280_model_i2c_stop(&chip->model);
  arm_timer(chip);
}

void chip_init(void) {
  static chip_state_t chip;

  uint32_t attr_chip_id = attr_init("chip_id", 96);
  uint32_t attr_present = attr_init("present", 1);
  chip.attr_temperature = attr_init_float("temperature", 25.0f);
  chip.attr_pressure = attr_init("pressure", 100000);

  bme280_model_init(&chip.model, (uint8_t)attr_read(attr_chip_id));
  bme280_model_set_present(&chip.model, attr_read(attr_present) != 0);
  refresh_environment(&chip);
  chip.last_ns = get_sim_nanos();

  timer_config_t timer_config = {0};
  timer_config.user_data = &chip;
  timer_config.callback = on_timer;
  chip.timer = timer_init(&timer_config);

  i2c_config_t i2c = {0};
  i2c.address = 0x76;
  i2c.scl = pin_init("SCL", INPUT_PULLUP);
  i2c.sda = pin_init("SDA", INPUT_PULLUP);
  i2c.connect = on_i2c_connect;
  i2c.read = on_i2c_read;
  i2c.write = on_i2c_write;
  i2c.disconnect = on_i2c_disconnect;
  i2c.user_data = &chip;
  i2c_init(&i2c);
}
