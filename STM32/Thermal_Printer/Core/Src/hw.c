/**
  * hw.c - board level helpers (see hw.h)
  *
  * Schematic facts used here:
  *   VP_VOL (PA0/ADC_IN0): VP -> R8 47K -> node -> R13 10K -> GND   => VP = Vadc * 5.7
  *   TH     (PA1/ADC_IN1): +3.3V -> R7 10K -> node -> thermistor -> GND
  *   PS     (PB1): photo-transistor emitter, R12 47K to GND         => high = paper present
  *   HS     (PB2): platen switch to GND, R6 10K pull-up             => high = platen open
  */
#include "hw.h"

extern ADC_HandleTypeDef hadc1;

#define ADC_SAMPLES          2U
#define ADC_FULL_SCALE       4095U
#define VDDA_MV              3300U
#define TH_ADC_OPEN          4060U      /* above: thermistor open (Rth > 1.1 Mohm, colder than about -40 C) */
#define TH_ADC_SHORT         100U       /* below: thermistor shorted */

/* Thermistor (R25 = 30k, B = 3950) with a 10k pull-up (R7): ADC counts at -20 .. 100 C in 5 C steps.
 * adc = 4095 * Rth / (Rth + 10k), Rth = 30k * exp(3950 * (1/T - 1/298.15)).
 * R7 MUST be 10k on the board; with the old 4.7k the temperature reads about 15 C too low at 25 C. */
#define TH_TABLE_N           25
#define TH_TABLE_T0_C10      (-200)
#define TH_TABLE_STEP_C10    50
static const uint16_t th_table[TH_TABLE_N] =
{
  3969, 3927, 3873, 3807, 3726, 3628, 3514, 3383, 3235, 3071,
  2895, 2708, 2514, 2318, 2123, 1932, 1749, 1576, 1415, 1266,
  1130, 1007,  896,  797,  709
};

static uint16_t s_vp_mv;
static int16_t  s_temp_c10 = HW_TEMP_INVALID;
static uint8_t  s_th_fault = 1;

static uint8_t  s_paper;           /* debounced */
static uint8_t  s_platen_open = 1; /* debounced */
static uint8_t  s_paper_raw;
static uint8_t  s_platen_raw;
static uint32_t s_debounce_tick;
static uint32_t s_measure_tick;

static uint16_t adc_read(uint32_t channel)
{
  ADC_ChannelConfTypeDef cfg = {0};
  uint32_t sum = 0;
  uint32_t i;

  cfg.Channel = channel;
  cfg.Rank = ADC_REGULAR_RANK_1;
  cfg.SamplingTime = ADC_SAMPLETIME_71CYCLES_5;
  if (HAL_ADC_ConfigChannel(&hadc1, &cfg) != HAL_OK)
  {
    return 0xFFFFU;
  }
  for (i = 0; i < ADC_SAMPLES; i++)
  {
    if (HAL_ADC_Start(&hadc1) != HAL_OK)
    {
      return 0xFFFFU;
    }
    if (HAL_ADC_PollForConversion(&hadc1, 2) != HAL_OK)
    {
      return 0xFFFFU;
    }
    sum += HAL_ADC_GetValue(&hadc1);
  }
  return (uint16_t)(sum / ADC_SAMPLES);
}

static int16_t temp_from_adc(uint16_t adc)
{
  int i;

  if (adc >= th_table[0])
  {
    return TH_TABLE_T0_C10;                               /* -20 C or colder */
  }
  for (i = 1; i < TH_TABLE_N; i++)
  {
    if (adc >= th_table[i])
    {
      /* th_table[i-1] > adc >= th_table[i] : linear interpolation inside a 5 C segment */
      int32_t span = (int32_t)th_table[i - 1] - (int32_t)th_table[i];
      int32_t pos  = (int32_t)th_table[i - 1] - (int32_t)adc;
      return (int16_t)(TH_TABLE_T0_C10 + (i - 1) * TH_TABLE_STEP_C10 + (pos * TH_TABLE_STEP_C10) / span);
    }
  }
  return (int16_t)(TH_TABLE_T0_C10 + (TH_TABLE_N - 1) * TH_TABLE_STEP_C10);   /* 100 C or hotter */
}

void HW_Measure(void)
{
  uint16_t a_vp = adc_read(ADC_CHANNEL_0);
  uint16_t a_th = adc_read(ADC_CHANNEL_1);

  if (a_vp == 0xFFFFU)
  {
    s_vp_mv = 0;                                          /* ADC failure -> reads as "VP out of range" */
  }
  else
  {
    /* VP[mV] = adc / 4095 * 3300 * 5.7 */
    s_vp_mv = (uint16_t)(((uint32_t)a_vp * (VDDA_MV * 57U / 10U)) / ADC_FULL_SCALE);
  }

  if (a_th == 0xFFFFU || a_th > TH_ADC_OPEN || a_th < TH_ADC_SHORT)
  {
    s_th_fault = 1;
    s_temp_c10 = HW_TEMP_INVALID;
  }
  else
  {
    s_th_fault = 0;
    s_temp_c10 = temp_from_adc(a_th);
  }
}

/* VP right now, in mV (0 on ADC failure). Does not touch the values used by the getters.
 * Takes about 30 us; used to see how far VP drops while the head is heating. */
uint16_t HW_VpSampleNow(void)
{
  uint16_t a = adc_read(ADC_CHANNEL_0);

  if (a == 0xFFFFU)
  {
    return 0;
  }
  return (uint16_t)(((uint32_t)a * (VDDA_MV * 57U / 10U)) / ADC_FULL_SCALE);
}

volatile uint32_t g_reset_cause;

void HW_Init(void)
{
  HW_SafeState();

  /* Remember why the MCU was reset, then clear the flags for the next time. */
  g_reset_cause = RCC->CSR;
  RCC->CSR |= RCC_CSR_RMVF;

  /* TIM2: free running microsecond counter. Timer clock = 2 * PCLK1 (APB1 prescaler is 2). */
  __HAL_RCC_TIM2_CLK_ENABLE();
  TIM2->CR1 = 0;
  TIM2->PSC = (uint16_t)((HAL_RCC_GetPCLK1Freq() * 2U) / 1000000U - 1U);
  TIM2->ARR = 0xFFFFU;
  TIM2->EGR = TIM_EGR_UG;
  TIM2->CR1 = TIM_CR1_CEN;

  (void)HAL_ADCEx_Calibration_Start(&hadc1);
  HW_Measure();

  s_paper_raw = s_paper = (HAL_GPIO_ReadPin(PS_GPIO_Port, PS_Pin) == GPIO_PIN_SET) ? 1U : 0U;
  s_platen_raw = s_platen_open = (HAL_GPIO_ReadPin(HS_GPIO_Port, HS_Pin) == GPIO_PIN_SET) ? 1U : 0U;
  s_debounce_tick = HAL_GetTick();
  s_measure_tick = HAL_GetTick();

  DBGMCU->CR |= DBGMCU_CR_DBG_IWDG_STOP;       /* freeze the watchdog while the debugger halts the core */
  HW_WatchdogFeed();

#if HW_USE_IWDG
  {
    uint32_t guard = 200000U;
    IWDG->KR = 0xCCCCU;                        /* start (also starts LSI) */
    IWDG->KR = 0x5555U;                        /* unlock PR / RLR */
    IWDG->PR = 0U;                             /* LSI / 4  -> ~10 kHz */
    IWDG->RLR = 2000U;                         /* ~200 ms */
    while ((IWDG->SR != 0U) && (guard-- != 0U))
    {
    }
    IWDG->KR = 0xAAAAU;
  }
#endif
}

void HW_Poll(void)
{
  uint32_t now = HAL_GetTick();

  /* Sensors: the datasheet recommends "detect twice every 10 ms". */
  if ((now - s_debounce_tick) >= 5U)
  {
    uint8_t p = (HAL_GPIO_ReadPin(PS_GPIO_Port, PS_Pin) == GPIO_PIN_SET) ? 1U : 0U;
    uint8_t h = (HAL_GPIO_ReadPin(HS_GPIO_Port, HS_Pin) == GPIO_PIN_SET) ? 1U : 0U;
    s_debounce_tick = now;
    if (p == s_paper_raw)
    {
      s_paper = p;
    }
    if (h == s_platen_raw)
    {
      s_platen_open = h;
    }
    s_paper_raw = p;
    s_platen_raw = h;
  }

  /* Background measurement (the print engine measures by itself once per dot line). */
  if ((now - s_measure_tick) >= 50U)
  {
    s_measure_tick = now;
    HW_Measure();
  }
}

uint16_t HW_VpMillivolt(void)      { return s_vp_mv; }
int16_t  HW_HeadTempC10(void)      { return s_temp_c10; }
uint8_t  HW_ThermistorFault(void)  { return s_th_fault; }
uint8_t  HW_PaperPresent(void)     { return s_paper; }
uint8_t  HW_PlatenOpen(void)       { return s_platen_open; }
