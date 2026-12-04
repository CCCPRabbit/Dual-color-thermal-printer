/**
  * motor.h - paper feed step motor through TC78S600FTG (clock-in driver)
  *
  * Board wiring: M1 = H, M2 = L  -> 1-2 phase excitation: one CK rising edge = one LTP01 "step"
  *               (0.03125 mm, 4 steps = 1 dot line).
  *               TQ = H (100 %), RFA = RFB = 1 ohm -> Iout = Vref / 5.
  *               Vref = TIM1_CH1 PWM filtered by R18 (1K) / C12 (10uF).
  */
#ifndef MOTOR_H
#define MOTOR_H

#include "main.h"

#define MOTOR_ACCEL_STEPS      65U
#define MOTOR_START_STEP_US    4654U     /* start step / 1st acceleration step */
#define MOTOR_STOP_HOLD_MS     65U       /* stop step: keep the last phase excited this long */
#define MOTOR_CURRENT_MIN_MA   80U       /* Vref 0.4 V */
/* Vref limit: the TC78S600 text allows 0.5 .. 3.4 V and asks for <= 2.5 V with TQ = H.
 * (The operating table says Vcc - 1.8 V = 1.5 V; that limit is deliberately not applied here.) */
#define MOTOR_CURRENT_MAX_MA   450U      /* Vref 2.25 V: LTP01 auto-loading current, 0.2 W in each 1 ohm sense resistor */
#define MOTOR_CURRENT_DEFAULT_MA 325U    /* Vref 1.625 V: LTP01 rated drive current */

void     Motor_Init(void);
void     Motor_SetCurrent(uint16_t mA);
void     Motor_SetReverse(uint8_t reverse);
void     Motor_Enable(void);
void     Motor_Disable(void);
uint8_t  Motor_IsEnabled(void);

/* One step: CK rising edge (pulse ~10 us, blocking). */
void     Motor_StepPulse(void);

/* Acceleration table (LTP01 Table 3-6). */
uint16_t Motor_AccelTime(uint8_t idx);
uint8_t  Motor_AccelNext(uint8_t idx, uint16_t used_us);

/* Shortest allowed step time for the supply voltage and the configured limit. */
uint16_t Motor_MinStepTime(uint16_t vp_mV, uint16_t max_pps);

#endif /* MOTOR_H */
