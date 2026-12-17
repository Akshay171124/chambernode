#include "bme280/bme280_model.h"

#include <string.h>

/* Register addresses: section 5.3 memory map, p.26. */
#define REG_CALIB_START 0x88u
#define REG_CHIP_ID     0xD0u
#define REG_RESET       0xE0u
#define REG_CTRL_HUM    0xF2u
#define REG_STATUS      0xF3u
#define REG_CTRL_MEAS   0xF4u
#define REG_CONFIG      0xF5u
#define REG_PRESS_MSB   0xF7u
#define REG_TEMP_MSB    0xFAu
#define REG_HUM_MSB     0xFDu

#define I2C_ADDR        0x76u            /* section 6.2 p.32, SDO to GND */
#define RESET_MAGIC     0xB6u            /* section 5.4.2 p.27 */
#define STATUS_MEASURING 0x08u           /* Table 21 p.28 */
#define STATUS_IM_UPDATE 0x01u
#define STARTUP_US      2000u            /* t_startup max / soft-reset wait: Table 1 p.8, 10.3.3 p.55 */
#define ADC_SKIPPED     0x80000
#define ADC_MAX         0xFFFFF

/* Compensation example coefficients (BMP280 datasheet 3.12; the BME280 uses
 * the same routines). Order matches Table 16: T1..T3, P1..P9. */
static const uint16_t kCalibration[12] = {
    27504u, 26435u, (uint16_t)-1000, 36477u, (uint16_t)-10685, 3024u,
    2855u,  140u,   (uint16_t)-7,    15500u, (uint16_t)-14600, 6000u};

typedef struct {
  uint16_t t1;
  int16_t t2, t3;
  uint16_t p1;
  int16_t p2, p3, p4, p5, p6, p7, p8, p9;
} calib_t;

static void apply_reset_values(bme280_model_t *m) {
  /* Reset values, Table 18 / section 5.3 p.26. */
  m->regs[REG_CTRL_HUM] = 0x00;
  m->regs[REG_CTRL_MEAS] = 0x00;
  m->regs[REG_CONFIG] = 0x00;
  m->regs[REG_RESET] = 0x00;
  m->regs[REG_PRESS_MSB] = 0x80;
  m->regs[REG_PRESS_MSB + 1] = 0x00;
  m->regs[REG_PRESS_MSB + 2] = 0x00;
  m->regs[REG_TEMP_MSB] = 0x80;
  m->regs[REG_TEMP_MSB + 1] = 0x00;
  m->regs[REG_TEMP_MSB + 2] = 0x00;
  m->regs[REG_HUM_MSB] = 0x80;
  m->regs[REG_HUM_MSB + 1] = 0x00;
  m->measuring = false;
  m->measure_remaining_us = 0;
}

static void reset_transaction(bme280_model_t *m) {
  m->addressed = false;
  m->addressed_for_write = false;
  m->expect_data = false;
}

void bme280_model_init(bme280_model_t *m, uint8_t chip_id) {
  memset(m, 0, sizeof(*m));
  m->chip_id = chip_id;
  m->present = true;
  m->temp_c = 25.0;
  m->pressure_pa = 101325.0;
  m->regs[REG_CHIP_ID] = chip_id;
  for (unsigned i = 0; i < 12; ++i) {
    m->regs[REG_CALIB_START + 2 * i] = (uint8_t)(kCalibration[i] & 0xFFu);
    m->regs[REG_CALIB_START + 2 * i + 1] = (uint8_t)(kCalibration[i] >> 8);
  }
  apply_reset_values(m);
}

void bme280_model_set_present(bme280_model_t *m, bool present) {
  m->present = present;
  if (!present) {
    reset_transaction(m);
  }
}

void bme280_model_set_stuck(bme280_model_t *m, bool stuck) { m->stuck = stuck; }

void bme280_model_set_environment(bme280_model_t *m, double temp_c, double pressure_pa) {
  m->temp_c = temp_c;
  m->pressure_pa = pressure_pa;
}

/* ---- compensation (datasheet 4.2.3, written here in C) ------------------ */

/* Right shifts of negative signed values are implementation-defined in C11;
 * GCC and Clang (including the Wokwi WASM build) make them arithmetic, as the
 * datasheet assumes. */

static calib_t load_calib(const bme280_model_t *m) {
  const uint8_t *r = &m->regs[REG_CALIB_START];
  uint16_t v[12];
  for (unsigned i = 0; i < 12; ++i) {
    v[i] = (uint16_t)(r[2 * i] | (r[2 * i + 1] << 8));
  }
  calib_t c;
  c.t1 = v[0];
  c.t2 = (int16_t)v[1];
  c.t3 = (int16_t)v[2];
  c.p1 = v[3];
  c.p2 = (int16_t)v[4];
  c.p3 = (int16_t)v[5];
  c.p4 = (int16_t)v[6];
  c.p5 = (int16_t)v[7];
  c.p6 = (int16_t)v[8];
  c.p7 = (int16_t)v[9];
  c.p8 = (int16_t)v[10];
  c.p9 = (int16_t)v[11];
  return c;
}

int32_t bme280_model_compensate_t(const bme280_model_t *m, int32_t adc_t, int32_t *t_fine) {
  const calib_t c = load_calib(m);
  int32_t var1 = (((adc_t >> 3) - ((int32_t)c.t1 << 1)) * (int32_t)c.t2) >> 11;
  int32_t d = (adc_t >> 4) - (int32_t)c.t1;
  int32_t var2 = (((d * d) >> 12) * (int32_t)c.t3) >> 14;
  int32_t tf = var1 + var2;
  if (t_fine != NULL) {
    *t_fine = tf;
  }
  return (tf * 5 + 128) >> 8;
}

uint32_t bme280_model_compensate_p(const bme280_model_t *m, int32_t adc_p, int32_t t_fine) {
  const calib_t c = load_calib(m);
  /* Left shifts of possibly-negative values are written as multiplications:
   * same result, no undefined behaviour. */
  int64_t var1 = (int64_t)t_fine - 128000;
  int64_t var2 = var1 * var1 * (int64_t)c.p6;
  var2 = var2 + var1 * (int64_t)c.p5 * 131072;               /* << 17 */
  var2 = var2 + (int64_t)c.p4 * 34359738368LL;               /* << 35 */
  var1 = ((var1 * var1 * (int64_t)c.p3) >> 8) + var1 * (int64_t)c.p2 * 4096; /* << 12 */
  var1 = ((140737488355328LL + var1) * (int64_t)c.p1) >> 33; /* 2^47 */
  if (var1 == 0) {
    return 0;
  }
  int64_t p = 1048576 - (int64_t)adc_p;
  p = ((p * 2147483648LL - var2) * 3125) / var1;             /* p << 31 */
  var1 = ((int64_t)c.p9 * (p >> 13) * (p >> 13)) >> 25;
  var2 = ((int64_t)c.p8 * p) >> 19;
  p = ((p + var1 + var2) >> 8) + (int64_t)c.p7 * 16;         /* << 4 */
  return (uint32_t)p;
}

/* ---- raw ADC search ------------------------------------------------------ */

static int32_t round_to_i32(double v) { return (int32_t)(v < 0 ? v - 0.5 : v + 0.5); }

/* Smallest adc in [0, ADC_MAX] whose temperature is >= target, then the
 * closer of that and its predecessor. Temperature rises with adc. */
static int32_t search_adc_t(const bme280_model_t *m, int32_t target) {
  int32_t lo = 0, hi = ADC_MAX;
  while (lo < hi) {
    int32_t mid = lo + (hi - lo) / 2;
    if (bme280_model_compensate_t(m, mid, NULL) >= target) {
      hi = mid;
    } else {
      lo = mid + 1;
    }
  }
  if (lo > 0) {
    int32_t a = bme280_model_compensate_t(m, lo - 1, NULL) - target;
    int32_t b = bme280_model_compensate_t(m, lo, NULL) - target;
    if ((a < 0 ? -a : a) <= (b < 0 ? -b : b)) {
      --lo;
    }
  }
  return lo;
}

/* Pressure FALLS as adc rises (the routine starts from 1048576 - adc_P), so
 * find the smallest adc whose pressure is <= target. */
static int32_t search_adc_p(const bme280_model_t *m, int32_t t_fine, int64_t target) {
  int32_t lo = 0, hi = ADC_MAX;
  while (lo < hi) {
    int32_t mid = lo + (hi - lo) / 2;
    if ((int64_t)bme280_model_compensate_p(m, mid, t_fine) <= target) {
      hi = mid;
    } else {
      lo = mid + 1;
    }
  }
  if (lo > 0) {
    int64_t a = (int64_t)bme280_model_compensate_p(m, lo - 1, t_fine) - target;
    int64_t b = (int64_t)bme280_model_compensate_p(m, lo, t_fine) - target;
    if ((a < 0 ? -a : a) < (b < 0 ? -b : b)) {
      --lo;
    }
  }
  return lo;
}

/* Output resolution is 16 + (osrs - 1) bits with the filter off (3.4.2-3.4.3
 * p.17-18); osrs >= 5 is 20 bits. Which xlsb bits are valid is not stated in
 * the datasheet, so the unused low bits are zeroed (a modelling choice). The
 * raw value is rounded to the nearest representable step, then masked. */
static int32_t quantize(int32_t adc, unsigned osrs) {
  unsigned bits = osrs >= 5u ? 20u : 15u + osrs;
  unsigned drop = 20u - bits;
  if (drop == 0) {
    return adc;
  }
  int32_t step = (int32_t)1 << drop;
  int32_t rounded = adc + step / 2;
  if (rounded > ADC_MAX) {
    rounded = ADC_MAX;
  }
  return rounded & ~(step - 1);
}

static void store_adc(bme280_model_t *m, uint8_t reg, int32_t adc) {
  m->regs[reg] = (uint8_t)(adc >> 12);
  m->regs[reg + 1] = (uint8_t)(adc >> 4);
  m->regs[reg + 2] = (uint8_t)((adc & 0xF) << 4);
}

/* With osrs_t == 0 the temperature registers read 0x80000, but pressure is
 * still searched using the true temperature's t_fine. A driver deriving t_fine
 * from 0x80000 gets a different pressure. This configuration is not modelled
 * further, and no claim is made about silicon behaviour. */
static void complete_measurement(bme280_model_t *m) {
  const unsigned osrs_t = (m->regs[REG_CTRL_MEAS] >> 5) & 7u;
  const unsigned osrs_p = (m->regs[REG_CTRL_MEAS] >> 2) & 7u;

  const int32_t t_target = round_to_i32(m->temp_c * 100.0);
  int32_t adc_t = search_adc_t(m, t_target);
  if (osrs_t != 0) {
    adc_t = quantize(adc_t, osrs_t);
    store_adc(m, REG_TEMP_MSB, adc_t);
  } else {
    store_adc(m, REG_TEMP_MSB, ADC_SKIPPED);
  }

  if (osrs_p != 0) {
    int32_t t_fine = 0;
    (void)bme280_model_compensate_t(m, adc_t, &t_fine);
    const int64_t p_target = (int64_t)(m->pressure_pa * 256.0 + 0.5);
    store_adc(m, REG_PRESS_MSB, quantize(search_adc_p(m, t_fine, p_target), osrs_p));
  } else {
    store_adc(m, REG_PRESS_MSB, ADC_SKIPPED);
  }

  m->regs[REG_CTRL_MEAS] &= (uint8_t)~0x03u; /* forced mode returns to sleep, 3.3.3 p.15 */
  m->measuring = false;
  m->measure_remaining_us = 0;
}

/* Typical t_measure, Appendix 9.1 p.51:
 *   1 + 2*T_os + (2*P_os + 0.5) + (2*H_os + 0.5) ms, skipped terms omitted.
 * Humidity is not modelled, so it is always taken as skipped (5.5 ms for
 * T x1, P x1). */
static uint32_t typical_measure_us(unsigned osrs_t, unsigned osrs_p) {
  uint32_t us = 1000u;
  if (osrs_t != 0) {
    us += 2000u * ((osrs_t >= 5u) ? 16u : (1u << (osrs_t - 1u)));
  }
  if (osrs_p != 0) {
    us += 2000u * ((osrs_p >= 5u) ? 16u : (1u << (osrs_p - 1u))) + 500u;
  }
  return us;
}

/* ---- I2C ---------------------------------------------------------------- */

bool bme280_model_i2c_connect(bme280_model_t *m, uint8_t addr7, bool read) {
  if (!m->present || addr7 != I2C_ADDR) {
    reset_transaction(m);
    return false;
  }
  m->addressed = true;
  m->addressed_for_write = !read;
  m->expect_data = false;
  return true;
}

static void write_register(bme280_model_t *m, uint8_t reg, uint8_t value) {
  switch (reg) {
    case REG_RESET:
      if (value == RESET_MAGIC) {
        apply_reset_values(m);
        m->im_update_remaining_us = STARTUP_US;
      }
      break;
    case REG_CTRL_HUM:
      m->regs[reg] = (uint8_t)(value & 0x07u);
      break;
    case REG_CTRL_MEAS: {
      m->regs[reg] = value;
      const unsigned mode = value & 3u;
      /* Forced (01 or 10). Normal mode is not modelled: the bits are stored
       * and nothing is measured. A trigger while busy is ignored. */
      if ((mode == 1u || mode == 2u) && !m->measuring) {
        m->measuring = true;
        m->measure_remaining_us = typical_measure_us((value >> 5) & 7u, (value >> 2) & 7u);
      }
      break;
    }
    case REG_CONFIG:
      m->regs[reg] = value;
      break;
    default:
      break; /* read-only or unmodelled: ignored */
  }
}

bool bme280_model_i2c_write(bme280_model_t *m, uint8_t byte) {
  if (!m->present || !m->addressed || !m->addressed_for_write) {
    return false;
  }
  /* Section 6.2.1 p.32: (register, data) pairs, no auto-increment. A lone
   * register byte just selects the read pointer. */
  if (!m->expect_data) {
    m->pending_reg = byte;
    m->read_ptr = byte;
    m->expect_data = true;
  } else {
    write_register(m, m->pending_reg, byte);
    m->expect_data = false;
  }
  return true;
}

uint8_t bme280_model_i2c_read(bme280_model_t *m) {
  if (!m->present || !m->addressed || m->addressed_for_write) {
    return 0xFF;
  }
  uint8_t value;
  if (m->read_ptr == REG_STATUS) {
    value = (uint8_t)((m->measuring ? STATUS_MEASURING : 0u) |
                      (m->im_update_remaining_us > 0 ? STATUS_IM_UPDATE : 0u));
  } else {
    value = m->regs[m->read_ptr];
  }
  m->read_ptr = (uint8_t)(m->read_ptr + 1u); /* auto-increment, wraps at 0xFF */
  return value;
}

void bme280_model_i2c_stop(bme280_model_t *m) { reset_transaction(m); }

uint32_t bme280_model_busy_remaining_us(const bme280_model_t *m) {
  return m->measuring ? m->measure_remaining_us : 0u;
}

void bme280_model_advance_us(bme280_model_t *m, uint32_t us) {
  if (m->im_update_remaining_us > 0) {
    m->im_update_remaining_us = us >= m->im_update_remaining_us ? 0u : m->im_update_remaining_us - us;
  }
  if (m->measuring && !m->stuck) {
    if (us >= m->measure_remaining_us) {
      complete_measurement(m);
    } else {
      m->measure_remaining_us -= us;
    }
  }
}
