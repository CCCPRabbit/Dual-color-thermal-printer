/**
  * head.c - see head.h
  *
  * Head timing (Table 3-13, Vdd = 3.3 V): CLK <= 8 MHz (SPI1 runs at 4.5 MHz, mode 0:
  * DI is sampled on the rising CLK edge), ~LAT low pulse >= 120 ns, DST after ~LAT >= 300 ns.
  */
#include "head.h"
#include "hw.h"

extern SPI_HandleTypeDef hspi1;

/* Datasheet 3.5.3 */
#define HEAD_RH_OHM        180.0f      /* heat element resistance              */
#define HEAD_RI_OHM        9.0f        /* driver wiring resistance at Vdd=3.3V */
#define HEAD_RC_OHM        0.279f      /* common wiring resistance in the head */
#define HEAD_RWIRE_OHM     0.05f       /* VP/GND wiring + Q1 on the board (estimate) */

static uint8_t s_powered;

void Head_Init(void)
{
  Head_StrobeOff();
  HAL_GPIO_WritePin(VP_ON_GPIO_Port, VP_ON_Pin, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(LAT_GPIO_Port, LAT_Pin, GPIO_PIN_SET);      /* ~LAT idles high */
  s_powered = 0;
}

void Head_Power(uint8_t on)
{
  Head_StrobeOff();
  HAL_GPIO_WritePin(VP_ON_GPIO_Port, VP_ON_Pin, on ? GPIO_PIN_SET : GPIO_PIN_RESET);
  s_powered = on ? 1U : 0U;
}

uint8_t Head_IsPowered(void)
{
  return s_powered;
}

uint8_t Head_Load(const uint8_t *data)
{
  if (HAL_SPI_Transmit(&hspi1, (uint8_t *)data, HEAD_BYTES, 5) != HAL_OK)
  {
    return 1;
  }
  HW_DelayUs(1);
  LAT_GPIO_Port->BRR = LAT_Pin;
  HW_DelayUs(2);
  LAT_GPIO_Port->BSRR = LAT_Pin;
  HW_DelayUs(10);
  return 0;
}

uint16_t Head_BlockMask(uint8_t block)
{
  static const uint16_t masks[HEAD_BLOCKS] =
  {
    DST1_Pin, DST2_Pin, DST3_Pin, DST4_Pin, DST5_Pin, DST6_Pin
  };
  return (block < HEAD_BLOCKS) ? masks[block] : 0U;
}

/* Common part of the pulse width calculation for one half dot line.
 *   V = 1.142 * VP - 1.347            (5.5 V <= VP <= 9.5 V)      eq. (6)
 *   V = 1.370 * VP - 2.601            (4.75 V <= VP < 5.5 V)      eq. (7)
 *   C = 1 - (1450 * VP - 68) / ((VP - 3.15) * (W' + 1580) + 4800) eq. (9), W' in us
 */
void Head_PulsePrepare(HeadPulseCtx *ctx, uint16_t vp_mV, int16_t temp_c10, uint32_t cycle_us)
{
  float vp = (float)vp_mV * 0.001f;
  float v;
  float c;

  if (vp < 4.75f) { vp = 4.75f; }
  if (vp > 9.5f)  { vp = 9.5f; }

  v = (vp >= 5.5f) ? (1.142f * vp - 1.347f) : (1.370f * vp - 2.601f);

  if (cycle_us > 60000U) { cycle_us = 60000U; }
  c = 1.0f - (1450.0f * vp - 68.0f) / ((vp - 3.15f) * ((float)cycle_us + 1580.0f) + 4800.0f);
  if (c < 0.3f) { c = 0.3f; }
  if (c > 1.0f) { c = 1.0f; }

  ctx->e_k = c / (v * v);
  ctx->temp_c = (float)temp_c10 * 0.1f;
}

/* t = E * R / V^2 * C                                              eq. (3)
 * E = E25 - TC * (T - 25)                                          eq. (4)
 * R = (RH + Ri + (RC + rc) * N)^2 / RH                             eq. (5)
 */
uint16_t Head_PulseUs(const HeadPulseCtx *ctx, uint16_t e25_uJ, uint16_t tc_nJ, uint16_t dots, uint16_t max_us)
{
  float e_mj = (float)e25_uJ * 0.001f - (float)tc_nJ * 0.000001f * (ctx->temp_c - 25.0f);
  float rs = HEAD_RH_OHM + HEAD_RI_OHM + (HEAD_RC_OHM + HEAD_RWIRE_OHM) * (float)dots;
  float r = rs * rs / HEAD_RH_OHM;
  float t_us;

  if (e_mj <= 0.0f)
  {
    return 0;
  }
  t_us = e_mj * r * ctx->e_k * 1000.0f;
  if (t_us > (float)max_us)
  {
    return max_us;
  }
  return (uint16_t)t_us;
}
