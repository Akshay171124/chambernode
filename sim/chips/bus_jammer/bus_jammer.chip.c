/*
 * Fault injector for the I2C-recovery case. With attribute jam = 1 it holds
 * SDA low from the start, counts SCL rising edges, and lets SDA go after
 * release_after edges, like a slave that was interrupted mid-byte and needs
 * clock pulses to finish it. Silent unless built with -DCHIP_DEBUG.
 */
#include "wokwi-api.h"

#include <stdint.h>
#include <stdio.h>

typedef struct {
  pin_t sda;
  uint32_t release_after;
  uint32_t edges;
  bool jammed;
} chip_state_t;

static void on_scl_change(void *user_data, pin_t pin, uint32_t value) {
  (void)pin;
  (void)value;  /* watching RISING only */
  chip_state_t *chip = user_data;
  if (!chip->jammed) {
    return;
  }
  chip->edges++;
  if (chip->edges >= chip->release_after) {
    chip->jammed = false;
    pin_mode(chip->sda, INPUT);
#ifdef CHIP_DEBUG
    printf("bus_jammer: released SDA after %u SCL edges\n", (unsigned)chip->edges);
#endif
  }
}

void chip_init(void) {
  static chip_state_t chip;

  uint32_t attr_jam = attr_init("jam", 0);
  uint32_t attr_release_after = attr_init("release_after", 5);

  chip.sda = pin_init("SDA", INPUT);
  pin_t scl = pin_init("SCL", INPUT);
  chip.release_after = attr_read(attr_release_after);
  chip.jammed = attr_read(attr_jam) != 0;

  if (!chip.jammed) {
    return;
  }
  pin_mode(chip.sda, OUTPUT_LOW);

  pin_watch_config_t watch = {0};
  watch.edge = RISING;
  watch.pin_change = on_scl_change;
  watch.user_data = &chip;
  pin_watch(scl, &watch);
}
