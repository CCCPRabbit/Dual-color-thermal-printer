/**
  * motor.c - see motor.h
  */
#include "motor.h"
#include "hw.h"

extern TIM_HandleTypeDef htim1;

#define VREF_PWM_PERIOD     720U      /* 72 MHz / 720 = 100 kHz, ripple after the RC filter is negligible */
#define VREF_SUPPLY_MV      3300U

/* LTP01 Table 3-6: step time in us. Index 0 = 1st step after the start step. */
static const uint16_t accel_table[MOTOR_ACCEL_STEPS] =
{
  4654, 2876, 2221, 1865, 1635, 1471, 1348, 1251, 1171, 1105,
  1049, 1001,  958,  921,  887,  857,  830,  805,  782,  761,
   742,  724,  707,  692,  677,  663,  650,  638,  627,  616,
   605,  595,  586,  577,  568,  560,  552,  545,  537,  530,
   524,  517,  511,  505,  499,  494,  488,  483,  478,  473,
   468,  463,  459,  455,  450,  446,  442,  438,  434,  431,
   427,  423,  420,  417,  417
};

static uint8_t s_enabled;

void Motor_SetCurrent(uint16_t mA)
{
  uint32_t vref_mv;
  uint32_t compare;

  if (mA < MOTOR_CURRENT_MIN_MA) { mA = MOTOR_CURRENT_MIN_MA; }
  if (mA > MOTOR_CURRENT_MAX_MA) { mA = MOTOR_CURRENT_MAX_MA; }

  vref_mv = (uint32_t)mA * 5U;                           /* Iout = Vref / (5 * 1 ohm) */
  compare = (vref_mv * VREF_PWM_PERIOD) / VREF_SUPPLY_MV;
  __HAL_TIM_SET_COMPARE(&htim1, TIM_CHANNEL_1, compare);
}

void Motor_SetReverse(uint8_t reverse)
{
  /* Verified on the board: CW_CCW = high feeds the paper forward (out of the printer). */
  HAL_GPIO_WritePin(CW_CCW_GPIO_Port, CW_CCW_Pin, reverse ? GPIO_PIN_RESET : GPIO_PIN_SET);
}

void Motor_Init(void)
{
  /* Outputs off, driver held in reset. */
  HAL_GPIO_WritePin(ENABLE_GPIO_Port, ENABLE_Pin, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(RESET_GPIO_Port, RESET_Pin, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(CK_GPIO_Port, CK_Pin, GPIO_PIN_RESET);
  Motor_SetReverse(0);
  s_enabled = 0;

  /* Vref PWM: CubeMX leaves ARR at 65535 (1.1 kHz); use 100 kHz instead. */
  __HAL_TIM_SET_AUTORELOAD(&htim1, VREF_PWM_PERIOD - 1U);
  Motor_SetCurrent(MOTOR_CURRENT_DEFAULT_MA);
  (void)HAL_TIM_PWM_Start(&htim1, TIM_CHANNEL_1);

  /* Leave standby, then release reset with CK low: the driver waits in its
   * initial state (A phase 100 %, B phase 0 %) until the first CK edge. */
  HAL_GPIO_WritePin(STBY_GPIO_Port, STBY_Pin, GPIO_PIN_SET);
  HAL_Delay(5);
  HAL_GPIO_WritePin(RESET_GPIO_Port, RESET_Pin, GPIO_PIN_SET);
  HAL_Delay(50);                                         /* let the Vref RC filter settle (tau = 10 ms) */
}

void Motor_Enable(void)
{
  HAL_GPIO_WritePin(ENABLE_GPIO_Port, ENABLE_Pin, GPIO_PIN_SET);
  s_enabled = 1;
}

void Motor_Disable(void)
{
  HAL_GPIO_WritePin(ENABLE_GPIO_Port, ENABLE_Pin, GPIO_PIN_RESET);
  s_enabled = 0;
}

uint8_t Motor_IsEnabled(void)
{
  return s_enabled;
}

void Motor_StepPulse(void)
{
  CK_GPIO_Port->BSRR = CK_Pin;
  HW_DelayUs(8);
  CK_GPIO_Port->BRR = CK_Pin;
}

uint16_t Motor_AccelTime(uint8_t idx)
{
  if (idx >= MOTOR_ACCEL_STEPS)
  {
    idx = MOTOR_ACCEL_STEPS - 1U;
  }
  return accel_table[idx];
}

/* Next acceleration index after a step that actually lasted 'used_us'.
 * Normal case (used == table time): advance by one.
 * Slowed down (used > table time): continue from the closest table entry that is
 * not faster than the step just made (datasheet 3.3.5 (2)). */
uint8_t Motor_AccelNext(uint8_t idx, uint16_t used_us)
{
  if (idx >= MOTOR_ACCEL_STEPS)
  {
    idx = MOTOR_ACCEL_STEPS - 1U;
  }
  if (used_us > accel_table[idx])
  {
    while ((idx > 0U) && (accel_table[idx] < used_us))
    {
      idx--;
    }
    return idx;
  }
  return (idx < (MOTOR_ACCEL_STEPS - 1U)) ? (uint8_t)(idx + 1U) : idx;
}

/* Datasheet 3.3.5 (1): PM = VP * 400 - 600 pps below 7.5 V, 2400 pps above. */
uint16_t Motor_MinStepTime(uint16_t vp_mV, uint16_t max_pps)
{
  uint32_t pm;

  if (vp_mV >= 7500U)
  {
    pm = 2400U;
  }
  else if (vp_mV <= 4750U)
  {
    pm = 1300U;
  }
  else
  {
    pm = ((uint32_t)vp_mV * 400U) / 1000U - 600U;
  }
  if (max_pps < 200U) { max_pps = 200U; }
  if (pm > max_pps)   { pm = max_pps; }
  return (uint16_t)(1000000U / pm);
}
