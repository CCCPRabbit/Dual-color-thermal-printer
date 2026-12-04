/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.h
  * @brief          : Header for main.c file.
  *                   This file contains the common defines of the application.
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef __MAIN_H
#define __MAIN_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "stm32f1xx_hal.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */

/* USER CODE END Includes */

/* Exported types ------------------------------------------------------------*/
/* USER CODE BEGIN ET */

/* USER CODE END ET */

/* Exported constants --------------------------------------------------------*/
/* USER CODE BEGIN EC */

/* USER CODE END EC */

/* Exported macro ------------------------------------------------------------*/
/* USER CODE BEGIN EM */

/* USER CODE END EM */

void HAL_TIM_MspPostInit(TIM_HandleTypeDef *htim);

/* Exported functions prototypes ---------------------------------------------*/
void Error_Handler(void);

/* USER CODE BEGIN EFP */

/* USER CODE END EFP */

/* Private defines -----------------------------------------------------------*/
#define LAT_Pin GPIO_PIN_4
#define LAT_GPIO_Port GPIOA
#define VP_ON_Pin GPIO_PIN_0
#define VP_ON_GPIO_Port GPIOB
#define PS_Pin GPIO_PIN_1
#define PS_GPIO_Port GPIOB
#define HS_Pin GPIO_PIN_2
#define HS_GPIO_Port GPIOB
#define DST1_Pin GPIO_PIN_10
#define DST1_GPIO_Port GPIOB
#define DST2_Pin GPIO_PIN_11
#define DST2_GPIO_Port GPIOB
#define DST3_Pin GPIO_PIN_12
#define DST3_GPIO_Port GPIOB
#define DST4_Pin GPIO_PIN_13
#define DST4_GPIO_Port GPIOB
#define DST5_Pin GPIO_PIN_14
#define DST5_GPIO_Port GPIOB
#define DST6_Pin GPIO_PIN_15
#define DST6_GPIO_Port GPIOB
#define LED_Pin GPIO_PIN_15
#define LED_GPIO_Port GPIOA
#define STBY_Pin GPIO_PIN_4
#define STBY_GPIO_Port GPIOB
#define CW_CCW_Pin GPIO_PIN_5
#define CW_CCW_GPIO_Port GPIOB
#define CK_Pin GPIO_PIN_6
#define CK_GPIO_Port GPIOB
#define RESET_Pin GPIO_PIN_7
#define RESET_GPIO_Port GPIOB
#define MO_Pin GPIO_PIN_8
#define MO_GPIO_Port GPIOB
#define ENABLE_Pin GPIO_PIN_9
#define ENABLE_GPIO_Port GPIOB
/* USER CODE BEGIN Private defines */

/* USER CODE END Private defines */

#ifdef __cplusplus
}
#endif

#endif /* __MAIN_H */
