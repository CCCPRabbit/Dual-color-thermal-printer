/**
  * head.h - LTP01 thermal head: 384 bit shift register (SPI1), ~LAT, DST1..6, VP switch
  */
#ifndef HEAD_H
#define HEAD_H

#include "main.h"
#include "protocol.h"

#define HEAD_BLOCKS            6U
#define HEAD_BLOCK_BYTES       8U        /* 64 dots per DST block */
#define HEAD_MAX_SIMUL_DOTS    64U       /* datasheet limit for simultaneously activated dots */
#define HEAD_LOAD_TIME_US      250U      /* budget for shifting 48 bytes + latch */

typedef struct
{
  float e_k;        /* C / V^2 : multiply by E[mJ] * R[ohm] to get the pulse width in ms */
  float temp_c;
} HeadPulseCtx;

void     Head_Init(void);
void     Head_Power(uint8_t on);
uint8_t  Head_IsPowered(void);

/* Shift 48 bytes (byte 0 bit 7 = dot #1) and latch them. Returns 0 on success. */
uint8_t  Head_Load(const uint8_t *data);

static inline void Head_StrobeOn(uint16_t dst_mask)  { GPIOB->BSRR = dst_mask; }
static inline void Head_StrobeOff(void)              { GPIOB->BRR = (DST1_Pin | DST2_Pin | DST3_Pin | DST4_Pin | DST5_Pin | DST6_Pin); }

/* DST pin mask for block 0..5 (block 0 = DST1 = dots 1..64). */
uint16_t Head_BlockMask(uint8_t block);

/* Activation pulse width, datasheet equations (3)..(9). */
void     Head_PulsePrepare(HeadPulseCtx *ctx, uint16_t vp_mV, int16_t temp_c10, uint32_t cycle_us);
uint16_t Head_PulseUs(const HeadPulseCtx *ctx, uint16_t e25_uJ, uint16_t tc_nJ, uint16_t dots, uint16_t max_us);

#endif /* HEAD_H */
