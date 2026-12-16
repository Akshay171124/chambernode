/* W25Q32JV behavioural model. See w25q_model.h for scope and modelling choices. */
#include "w25q/w25q_model.h"

#include <string.h>

#define OP_WRDI 0x04u
#define OP_RDSR1 0x05u
#define OP_WREN 0x06u
#define OP_READ 0x03u
#define OP_PP 0x02u
#define OP_SE 0x20u
#define OP_JEDEC 0x9Fu

#define SR1_BUSY 0x01u
#define SR1_WEL 0x02u

static bool is_busy(const w25q_model_t *m) {
  return m->stuck_busy || m->busy_remaining_us > 0;
}

/* Number of bytes received after the opcode. */
static uint32_t after_opcode(const w25q_model_t *m) {
  return m->nbytes > 0 ? m->nbytes - 1u : 0u;
}

static bool addr_complete(const w25q_model_t *m) {
  return after_opcode(m) >= 3u;
}

void w25q_model_init(w25q_model_t *m, uint8_t *mem, uint32_t size, uint8_t mfr, uint8_t type, uint8_t cap) {
  memset(m, 0, sizeof *m);
  m->mem = mem;
  m->size = size;
  m->mfr = mfr;
  m->type = type;
  m->cap = cap;
  memset(mem, 0xFF, size);
}

void w25q_model_cs_low(w25q_model_t *m) {
  m->cs_active = true;
  m->ignored = false;
  m->nbytes = 0;
  m->opcode = 0;
  m->addr = 0;
  m->data_count = 0;
  memset(m->latch_valid, 0, sizeof m->latch_valid);
}

uint8_t w25q_model_next_miso(const w25q_model_t *m) {
  if (!m->cs_active || m->nbytes == 0 || m->ignored) {
    return 0xFF;
  }
  const uint32_t k = after_opcode(m);
  switch (m->opcode) {
    case OP_RDSR1:
      return w25q_model_sr1(m);
    case OP_JEDEC:
      return k == 0 ? m->mfr : k == 1 ? m->type : k == 2 ? m->cap : 0xFF;
    case OP_READ:
      if (addr_complete(m)) {
        return m->mem[m->addr % m->size];
      }
      return 0xFF;
    default:
      return 0xFF;
  }
}

void w25q_model_on_mosi(w25q_model_t *m, uint8_t byte) {
  if (!m->cs_active) {
    return;
  }
  if (m->nbytes == 0) {
    m->opcode = byte;
    m->nbytes = 1;
    switch (byte) {
      case OP_RDSR1:
        break;
      case OP_WREN: case OP_WRDI: case OP_READ: case OP_PP: case OP_SE: case OP_JEDEC:
        m->ignored = is_busy(m);
        break;
      default:
        m->ignored = true;
        break;
    }
    return;
  }
  const uint32_t k = after_opcode(m);
  m->nbytes++;
  if (m->ignored) {
    return;
  }
  if (m->opcode == OP_READ) {
    if (k < 3u) {
      m->addr = ((m->addr << 8) | byte) & 0xFFFFFFu;
    } else {
      m->addr = (m->addr + 1u) % m->size;  /* wrap at end of memory */
    }
    if (k == 2u) {
      m->addr %= m->size;
    }
  } else if (m->opcode == OP_PP || m->opcode == OP_SE) {
    if (k < 3u) {
      m->addr = ((m->addr << 8) | byte) & 0xFFFFFFu;
    } else if (m->opcode == OP_PP) {
      const uint32_t pos = ((m->addr & 0xFFu) + m->data_count) & 0xFFu;
      m->latch[pos] = byte;       /* later bytes overwrite earlier ones */
      m->latch_valid[pos] = true;
      m->data_count++;
    }
  }
}

void w25q_model_cs_high(w25q_model_t *m) {
  if (!m->cs_active) {
    return;
  }
  m->cs_active = false;
  if (m->nbytes == 0 || m->ignored) {
    return;
  }
  switch (m->opcode) {
    case OP_WREN:
      m->wel = true;
      break;
    case OP_WRDI:
      m->wel = false;
      break;
    case OP_PP:
      if (m->wel && addr_complete(m) && m->data_count > 0) {
        const uint32_t base = (m->addr & ~(W25Q_PAGE_SIZE - 1u)) % m->size;
        for (uint32_t i = 0; i < W25Q_PAGE_SIZE; i++) {
          if (m->latch_valid[i]) {
            m->mem[(base + i) % m->size] &= m->latch[i];  /* NOR: program only clears bits */
          }
        }
        m->busy_remaining_us = W25Q_TPP_TYP_US;
      }
      break;
    case OP_SE:
      if (m->wel && addr_complete(m)) {
        const uint32_t base = (m->addr & ~(W25Q_SECTOR_SIZE - 1u)) % m->size;
        uint32_t len = W25Q_SECTOR_SIZE;
        if (len > m->size - base) {
          len = m->size - base;
        }
        memset(&m->mem[base], 0xFF, len);
        m->busy_remaining_us = W25Q_TSE_TYP_US;
      }
      break;
    default:
      break;
  }
}

uint32_t w25q_model_busy_remaining_us(const w25q_model_t *m) {
  return m->stuck_busy ? UINT32_MAX : m->busy_remaining_us;
}

void w25q_model_advance_us(w25q_model_t *m, uint32_t us) {
  if (m->busy_remaining_us == 0) {
    return;
  }
  if (us >= m->busy_remaining_us) {
    m->busy_remaining_us = 0;
    m->wel = false;  /* WEL clears when the program/erase completes */
  } else {
    m->busy_remaining_us -= us;
  }
}

void w25q_model_set_stuck_busy(w25q_model_t *m, bool stuck) {
  m->stuck_busy = stuck;
}

uint8_t w25q_model_sr1(const w25q_model_t *m) {
  return (uint8_t)((is_busy(m) ? SR1_BUSY : 0u) | (m->wel ? SR1_WEL : 0u));
}
