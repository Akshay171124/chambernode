/*
 * Behavioural model of a Bosch BME280 (temperature and pressure only), pure
 * C11. No Wokwi headers, no heap, no I/O. The same .c file is compiled into
 * the Wokwi custom chip and wrapped as a host-side test fake.
 *
 * Section and page numbers refer to BME280 datasheet rev 1.24
 * (bst-bme280-ds002).
 */
#ifndef CHAMBERNODE_BME280_MODEL_H
#define CHAMBERNODE_BME280_MODEL_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct bme280_model {
  uint8_t regs[256];  /* register file; status (0xF3) is synthesised on read */
  uint8_t chip_id;
  bool present;
  bool stuck;         /* a started measurement never completes */
  double temp_c;
  double pressure_pa;

  /* I2C transaction state */
  bool addressed;
  bool addressed_for_write;
  bool expect_data;   /* write phase: next byte is data for pending_reg */
  uint8_t pending_reg;
  uint8_t read_ptr;

  /* timing */
  bool measuring;
  uint32_t measure_remaining_us;
  uint32_t im_update_remaining_us;
} bme280_model_t;

void bme280_model_init(bme280_model_t *m, uint8_t chip_id);
void bme280_model_set_present(bme280_model_t *m, bool present);
void bme280_model_set_stuck(bme280_model_t *m, bool stuck);
void bme280_model_set_environment(bme280_model_t *m, double temp_c, double pressure_pa);

bool bme280_model_i2c_connect(bme280_model_t *m, uint8_t addr7, bool read);
bool bme280_model_i2c_write(bme280_model_t *m, uint8_t byte);
uint8_t bme280_model_i2c_read(bme280_model_t *m);
void bme280_model_i2c_stop(bme280_model_t *m);

uint32_t bme280_model_busy_remaining_us(const bme280_model_t *m);
void bme280_model_advance_us(bme280_model_t *m, uint32_t us);

/* Datasheet section 4.2.3 integer compensation, using the model's own NVM
 * coefficients. Temperature in centi-degrees C; pressure in Q24.8 Pa. */
int32_t bme280_model_compensate_t(const bme280_model_t *m, int32_t adc_t, int32_t *t_fine);
uint32_t bme280_model_compensate_p(const bme280_model_t *m, int32_t adc_p, int32_t t_fine);

#ifdef __cplusplus
}
#endif

#endif /* CHAMBERNODE_BME280_MODEL_H */
