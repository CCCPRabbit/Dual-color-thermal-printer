/**
  * hw.h - board level helpers: microsecond timer, safe state, watchdog,
  *        ADC (VP voltage, head thermistor) and debounced sensors.
  */
#ifndef HW_H
#define HW_H

#include "main.h"

/* Independent watchdog. Resets -> VP_ON floats low (R16) -> head power off.
 * 0: the watchdog is configured and started by CubeMX (MX_IWDG_Init), this code only feeds it.
 * 1: HW_Init() starts it by register (~200 ms) - use only when IWDG is NOT enabled in CubeMX.
 * The watchdog must be running before the head cable (J3) is connected. */
#define HW_USE_IWDG        0

/* RCC->CSR captured at boot (reset cause of the previous run). Watch it in the debugger:
 *   bit 29 IWDGRSTF = watchdog, bit 28 SFTRSTF = software/debugger,
 *   bit 27 PORRSTF = power-on / brown-out, bit 26 PINRSTF = NRST pin */
extern volatile uint32_t g_reset_cause;

#define DST_ALL_MASK       (DST1_Pin | DST2_Pin | DST3_Pin | DST4_Pin | DST5_Pin | DST6_Pin)   /* PB10..PB15 */

#define HW_TEMP_INVALID    ((int16_t)-32768)

/* Free running 1 MHz counter (TIM2, 16 bit). Always compare with unsigned 16 bit differences. */
static inline uint16_t HW_Micros(void)
{
  return (uint16_t)TIM2->CNT;
}

/* Busy wait, at least 'us' microseconds (max ~60000). */
static inline void HW_DelayUs(uint16_t us)
{
  uint16_t start = HW_Micros();
  while ((uint16_t)(HW_Micros() - start) <= us)
  {
  }
}

/* Everything that can burn or overheat goes off. Register writes only, so it is
 * safe to call from fault handlers. */
static inline void HW_SafeState(void)
{
  GPIOB->BRR = DST_ALL_MASK;          /* all strobes low  */
  GPIOB->BRR = VP_ON_Pin;             /* head power off   */
  GPIOB->BRR = ENABLE_Pin;            /* motor outputs Hi-Z */
}

/* Same as HAL_IWDG_Refresh(). Harmless when the watchdog is not running. */
static inline void HW_WatchdogFeed(void)
{
  IWDG->KR = 0xAAAAU;
}

void     HW_Init(void);
void     HW_Poll(void);               /* call often from the main loop: sensor debounce + idle measurement */
void     HW_Measure(void);            /* sample VP and head temperature now (~0.1 ms) */

uint16_t HW_VpSampleNow(void);        /* VP in mV sampled now (~30 us), 0 on ADC failure */

uint16_t HW_VpMillivolt(void);
int16_t  HW_HeadTempC10(void);        /* 0.1 deg C, HW_TEMP_INVALID when the thermistor is open/short */
uint8_t  HW_ThermistorFault(void);
uint8_t  HW_PaperPresent(void);       /* debounced: PS high = paper present */
uint8_t  HW_PlatenOpen(void);         /* debounced: HS high = platen open (or no sensor fitted) */

#endif /* HW_H */
