/*
 * Behavioural model of a Winbond W25Q32JV SPI NOR flash, pure C11. No Wokwi
 * headers, no heap, no I/O. The same .c file is compiled into the Wokwi
 * custom chip and wrapped as a host-side test fake. The caller provides the
 * memory buffer.
 *
 * Section and page numbers refer to W25Q32JV datasheet rev K
 * (w25q32jv_revK_2026); the values are identical in rev G.
 *
 * Supported instructions (Table 1, section 8.1.2, p.22): WREN 06, WRDI 04,
 * RDSR1 05, READ 03, PP 02, SE 20 (4 KB), JEDEC ID 9F. Anything else is
 * accepted and ignored (MISO 0xFF, no state change).
 *
 * SPI is full duplex, so w25q_model_next_miso() returns the byte that will be
 * shifted out while the NEXT byte is clocked in. It depends only on bytes
 * already received: the opcode byte itself is answered with 0xFF, RDSR1
 * returns SR1 on the byte after the opcode, JEDEC returns mfr/type/cap on the
 * next three bytes, READ returns data starting on the byte after the third
 * address byte.
 *
 * Execution happens on the CS rising edge (w25q_model_cs_high): WREN, WRDI,
 * Page Program and Sector Erase take effect there, as on the real part.
 *
 * Modelling choices (not stated by the datasheet, or simplified):
 *  - BUSY lasts the TYPICAL time (tPP 400 us, tSE 45000 us), not the maximum;
 *    drivers must still wait for the maximum (tPP 3 ms, tSE 400 ms).
 *  - WEL clears when BUSY ends (the datasheet only says it clears on
 *    completion of PP/SE, section 7.1.2 p.13).
 *  - While BUSY, every instruction except RDSR1 is ignored, WREN included,
 *    and MISO reads 0xFF (high-Z with a pull-up). The real part also accepts
 *    the suspend instructions, which are not modelled.
 *  - Programming ANDs the latched byte into memory (NOR cells can only be
 *    cleared by programming). The datasheet does not state what happens when
 *    programming an already-0 bit; AND is the physical behaviour.
 *  - Program and erase addresses >= size are reduced modulo size. For a
 *    power-of-two size this masks off the upper address bits (A23-A22 are
 *    don't-care on a 4 MB part). The datasheet does not state this.
 *  - RDSR1 returns the live SR1 on every byte while CS stays low, so BUSY can
 *    clear in the middle of one CS window as time advances.
 */
#ifndef CHAMBERNODE_W25Q_MODEL_H
#define CHAMBERNODE_W25Q_MODEL_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define W25Q_PAGE_SIZE 256u
#define W25Q_SECTOR_SIZE 4096u
#define W25Q_TPP_TYP_US 400u     /* AC 9.6 p.64-65 */
#define W25Q_TSE_TYP_US 45000u   /* AC 9.6 p.64-65 */

typedef struct w25q_model {
  uint8_t *mem;
  uint32_t size;
  uint8_t mfr;
  uint8_t type;
  uint8_t cap;

  /* status */
  bool wel;
  bool stuck_busy;
  uint32_t busy_remaining_us;

  /* transaction state (valid while cs_active) */
  bool cs_active;
  bool ignored;          /* instruction ignored (busy, or unsupported opcode) */
  uint32_t nbytes;       /* bytes received since CS low, opcode included */
  uint8_t opcode;
  uint32_t addr;         /* address assembled from the first 3 bytes after the opcode */
  uint32_t data_count;   /* Page Program data bytes received */

  /* Page Program latch: byte i lands at ((addr & 0xFF) + i) mod 256 */
  uint8_t latch[W25Q_PAGE_SIZE];
  bool latch_valid[W25Q_PAGE_SIZE];
} w25q_model_t;

/* Fills mem with 0xFF. */
void w25q_model_init(w25q_model_t *m, uint8_t *mem, uint32_t size, uint8_t mfr, uint8_t type, uint8_t cap);
void w25q_model_cs_low(w25q_model_t *m);
/* Byte shifted out on the next clocked byte (depends only on earlier bytes). */
uint8_t w25q_model_next_miso(const w25q_model_t *m);
void w25q_model_on_mosi(w25q_model_t *m, uint8_t byte);
/* The instruction executes here (WREN/WRDI/program/erase). */
void w25q_model_cs_high(w25q_model_t *m);
/* While stuck busy this returns UINT32_MAX and nothing will ever change, so a
 * caller must not arm a timer for it; check m->stuck_busy (the struct is
 * public) to tell "stuck" from a long but finite wait. */
uint32_t w25q_model_busy_remaining_us(const w25q_model_t *m);
void w25q_model_advance_us(w25q_model_t *m, uint32_t us);
void w25q_model_set_stuck_busy(w25q_model_t *m, bool stuck);
uint8_t w25q_model_sr1(const w25q_model_t *m);

#ifdef __cplusplus
}
#endif

#endif /* CHAMBERNODE_W25Q_MODEL_H */
