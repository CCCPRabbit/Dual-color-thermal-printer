/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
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
/* Includes ------------------------------------------------------------------*/
#include "main.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <string.h>
#include "hw.h"
#include "motor.h"
#include "head.h"
#include "printer.h"
#include "comm.h"
#include "pulse_test.h"
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
/* Status LED (D3, ORANGE): +3.3V -> R3(1K) -> D3 -> PA15
 * => active LOW. PA15 = LOW turns the LED on. */
#define LED_ON_LEVEL        GPIO_PIN_RESET
#define LED_OFF_LEVEL       GPIO_PIN_SET
#define LED_BLINK_PERIOD_MS 500U   /* toggle interval -> 1 Hz blink */
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */
#define STEP_US   4654U
/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
ADC_HandleTypeDef hadc1;

IWDG_HandleTypeDef hiwdg;

SPI_HandleTypeDef hspi1;

TIM_HandleTypeDef htim1;

UART_HandleTypeDef huart1;
DMA_HandleTypeDef hdma_usart1_rx;

/* USER CODE BEGIN PV */
static uint32_t led_last_tick = 0;
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_DMA_Init(void);
static void MX_USART1_UART_Init(void);
static void MX_ADC1_Init(void);
static void MX_SPI1_Init(void);
static void MX_TIM1_Init(void);
static void MX_IWDG_Init(void);
/* USER CODE BEGIN PFP */
static void LED_Set(uint8_t on);
static void LED_Task(void);
/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
#include "head.h"
#include "motor.h"
#include "hw.h"

#define STEP_US   4654U   /* slowest step of the accel table: safe from standstill */

/* Heat the latched data once: 6 DST blocks one after another (<= 64 dots at a time). */
static void heat_once(uint16_t pulse_us)
{
  uint8_t b;
  for (b = 0U; b < HEAD_BLOCKS; b++)
  {
    Head_StrobeOn(Head_BlockMask(b));
    HW_DelayUs(pulse_us);
    Head_StrobeOff();
  }
}

/* One motor step. If heat != 0 the head is activated during this step and
 * the step is held until the activation has finished (datasheet rule). */
static void step_once(uint8_t heat, uint16_t pulse_us)
{
  uint16_t t0 = HW_Micros();

  Motor_StepPulse();
  if (heat)
  {
    heat_once(pulse_us);
  }
  while ((uint16_t)(HW_Micros() - t0) < STEP_US) { }
  HW_WatchdogFeed();
}


uint8_t PreheatOneLine(const uint8_t *data, uint16_t e25_uJ, uint16_t tc_nJ)
{
  HeadPulseCtx ctx;
  uint16_t pulse_us;
  uint8_t i;

  if (!HW_PaperPresent())        { return 1U; }

  //Head_Power(1U);                           /* VP on */
  //HAL_Delay(20U);
  HW_Measure();                             /* VP and head temperature */
  if (HW_ThermistorFault())      { Head_Power(0U); return 2U; }

  if (Head_Load(data) != 0U)     { Head_Power(0U); return 3U; }   /* shift 384 bits + latch */

  /* pulse width from VP, temperature and energy (datasheet equations) */
  Head_PulsePrepare(&ctx, HW_VpMillivolt(), HW_HeadTempC10(), 2UL * STEP_US);
  pulse_us = Head_PulseUs(&ctx, e25_uJ, tc_nJ, HEAD_MAX_SIMUL_DOTS, 3000U);

  Motor_SetReverse(0U);
  Motor_Enable();

  /* feed at least one more dot line before stopping */
  //for (i = 0U; i < 4U; i++) { step_once(0U, 0U); }

  Head_StrobeOff();
  //Head_Power(0U);

  Motor_Disable();
  return 0U;
}

uint8_t PrintOneLine(const uint8_t *data, uint16_t e25_uJ, uint16_t tc_nJ)
{
  HeadPulseCtx ctx;
  uint16_t pulse_us;
  uint8_t i;

  if (!HW_PaperPresent())        { return 1U; }

  Head_Power(1U);                           /* VP on */
  HAL_Delay(20U);
  HW_Measure();                             /* VP and head temperature */
  if (HW_ThermistorFault())      { Head_Power(0U); return 2U; }

  if (Head_Load(data) != 0U)     { Head_Power(0U); return 3U; }   /* shift 384 bits + latch */

  /* pulse width from VP, temperature and energy (datasheet equations) */
  Head_PulsePrepare(&ctx, HW_VpMillivolt(), HW_HeadTempC10(), 2UL * STEP_US);
  pulse_us = Head_PulseUs(&ctx, e25_uJ, tc_nJ, HEAD_MAX_SIMUL_DOTS, 3000U);

  Motor_SetReverse(0U);
  Motor_Enable();

  /* 1 dot line = 4 steps. The head is activated at step 1 and step 3
   * (heat element height = half a dot line), same data both times. */
  step_once(1U, pulse_us);
  step_once(0U, 0U);
  step_once(1U, pulse_us);
  step_once(0U, 0U);

  /* feed at least one more dot line before stopping */
  //for (i = 0U; i < 4U; i++) { step_once(0U, 0U); }

  Head_StrobeOff();
  Head_Power(0U);
  HAL_Delay(65U);                           /* stop step: hold the last phase 65 ms */
  Motor_Disable();
  return 0U;
}

/* Same as PrintOneLine() repeated 'lines' times, but the motor is NOT stopped between the
 * lines: identical data, pulse width and step / heat order, only the stop is missing.
 * 'lead_lines' blank dot lines are fed first so the print is separated from what is above
 * it and the heated lines start with the motor already running. */
uint8_t PrintLinesContinuous(const uint8_t *data, uint16_t lines, uint16_t lead_lines, uint16_t e25_uJ)
{
  HeadPulseCtx ctx;
  uint16_t pulse_us;
  uint16_t n;

  if (!HW_PaperPresent())        { return 1U; }

  Head_Power(1U);                           /* VP on */
  HAL_Delay(20U);
  HW_Measure();                             /* VP and head temperature */
  if (HW_ThermistorFault())      { Head_Power(0U); return 2U; }

  if (Head_Load(data) != 0U)     { Head_Power(0U); return 3U; }   /* shift 384 bits + latch */

  Head_PulsePrepare(&ctx, HW_VpMillivolt(), HW_HeadTempC10(), 2UL * STEP_US);
  pulse_us = Head_PulseUs(&ctx, e25_uJ, 0U, HEAD_MAX_SIMUL_DOTS, 3000U);

  Motor_SetReverse(0U);
  Motor_Enable();

  for (n = 0U; n < (uint16_t)(lead_lines * 4U); n++) { step_once(0U, 0U); }

  for (n = 0U; n < lines; n++)
  {
    step_once(1U, pulse_us);
    step_once(0U, 0U);
    step_once(1U, pulse_us);
    step_once(0U, 0U);
  }

  Head_StrobeOff();
  Head_Power(0U);
  HAL_Delay(65U);                           /* stop step: hold the last phase 65 ms */
  Motor_Disable();
  return 0U;
}
/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{
  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
   HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_DMA_Init();
  MX_USART1_UART_Init();
  MX_ADC1_Init();
  MX_SPI1_Init();
  MX_TIM1_Init();
  //MX_IWDG_Init();
  /* USER CODE BEGIN 2 */
  LED_Set(0);
  led_last_tick = HAL_GetTick();

  /* Order matters: safe outputs + timer + watchdog first, then head, motor, protocol. */
  HW_Init();
  Head_Init();
  HW_WatchdogFeed();
  Motor_Init();
  HW_WatchdogFeed();
  Printer_Init();
  Comm_Init();
#if PULSE_TEST_ENABLE
  PulseTest_Run();                 /* test selected by PULSE_TEST_MODE, runs once after reset */
#endif

  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
    /* Cooperative main loop: nothing here may block for more than a few tens of ms. */
    HW_WatchdogFeed();
    HW_Poll();
    Comm_Poll();
    Printer_Task();
    LED_Task();
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};
  RCC_PeriphCLKInitTypeDef PeriphClkInit = {0};

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_LSI|RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.HSEPredivValue = RCC_HSE_PREDIV_DIV1;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.LSIState = RCC_LSI_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLMUL = RCC_PLL_MUL9;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV2;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_2) != HAL_OK)
  {
    Error_Handler();
  }
  PeriphClkInit.PeriphClockSelection = RCC_PERIPHCLK_ADC;
  PeriphClkInit.AdcClockSelection = RCC_ADCPCLK2_DIV6;
  if (HAL_RCCEx_PeriphCLKConfig(&PeriphClkInit) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief ADC1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_ADC1_Init(void)
{

  /* USER CODE BEGIN ADC1_Init 0 */

  /* USER CODE END ADC1_Init 0 */

  ADC_ChannelConfTypeDef sConfig = {0};

  /* USER CODE BEGIN ADC1_Init 1 */

  /* USER CODE END ADC1_Init 1 */

  /** Common config
  */
  hadc1.Instance = ADC1;
  hadc1.Init.ScanConvMode = ADC_SCAN_DISABLE;
  hadc1.Init.ContinuousConvMode = DISABLE;
  hadc1.Init.DiscontinuousConvMode = DISABLE;
  hadc1.Init.ExternalTrigConv = ADC_SOFTWARE_START;
  hadc1.Init.DataAlign = ADC_DATAALIGN_RIGHT;
  hadc1.Init.NbrOfConversion = 1;
  if (HAL_ADC_Init(&hadc1) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Regular Channel
  */
  sConfig.Channel = ADC_CHANNEL_0;
  sConfig.Rank = ADC_REGULAR_RANK_1;
  sConfig.SamplingTime = ADC_SAMPLETIME_1CYCLE_5;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN ADC1_Init 2 */

  /* USER CODE END ADC1_Init 2 */

}

/**
  * @brief IWDG Initialization Function
  * @param None
  * @retval None
  */
static void MX_IWDG_Init(void)
{

  /* USER CODE BEGIN IWDG_Init 0 */

  /* USER CODE END IWDG_Init 0 */

  /* USER CODE BEGIN IWDG_Init 1 */

  /* USER CODE END IWDG_Init 1 */
  hiwdg.Instance = IWDG;
  hiwdg.Init.Prescaler = IWDG_PRESCALER_4;
  hiwdg.Init.Reload = 2000;
  if (HAL_IWDG_Init(&hiwdg) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN IWDG_Init 2 */

  /* USER CODE END IWDG_Init 2 */

}

/**
  * @brief SPI1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_SPI1_Init(void)
{

  /* USER CODE BEGIN SPI1_Init 0 */

  /* USER CODE END SPI1_Init 0 */

  /* USER CODE BEGIN SPI1_Init 1 */

  /* USER CODE END SPI1_Init 1 */
  /* SPI1 parameter configuration*/
  hspi1.Instance = SPI1;
  hspi1.Init.Mode = SPI_MODE_MASTER;
  hspi1.Init.Direction = SPI_DIRECTION_2LINES;
  hspi1.Init.DataSize = SPI_DATASIZE_8BIT;
  hspi1.Init.CLKPolarity = SPI_POLARITY_LOW;
  hspi1.Init.CLKPhase = SPI_PHASE_1EDGE;
  hspi1.Init.NSS = SPI_NSS_SOFT;
  hspi1.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_16;
  hspi1.Init.FirstBit = SPI_FIRSTBIT_MSB;
  hspi1.Init.TIMode = SPI_TIMODE_DISABLE;
  hspi1.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
  hspi1.Init.CRCPolynomial = 10;
  if (HAL_SPI_Init(&hspi1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN SPI1_Init 2 */

  /* USER CODE END SPI1_Init 2 */

}

/**
  * @brief TIM1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_TIM1_Init(void)
{

  /* USER CODE BEGIN TIM1_Init 0 */

  /* USER CODE END TIM1_Init 0 */

  TIM_ClockConfigTypeDef sClockSourceConfig = {0};
  TIM_MasterConfigTypeDef sMasterConfig = {0};
  TIM_OC_InitTypeDef sConfigOC = {0};
  TIM_BreakDeadTimeConfigTypeDef sBreakDeadTimeConfig = {0};

  /* USER CODE BEGIN TIM1_Init 1 */

  /* USER CODE END TIM1_Init 1 */
  htim1.Instance = TIM1;
  htim1.Init.Prescaler = 0;
  htim1.Init.CounterMode = TIM_COUNTERMODE_UP;
  htim1.Init.Period = 65535;
  htim1.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
  htim1.Init.RepetitionCounter = 0;
  htim1.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  if (HAL_TIM_Base_Init(&htim1) != HAL_OK)
  {
    Error_Handler();
  }
  sClockSourceConfig.ClockSource = TIM_CLOCKSOURCE_INTERNAL;
  if (HAL_TIM_ConfigClockSource(&htim1, &sClockSourceConfig) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_TIM_PWM_Init(&htim1) != HAL_OK)
  {
    Error_Handler();
  }
  sMasterConfig.MasterOutputTrigger = TIM_TRGO_RESET;
  sMasterConfig.MasterSlaveMode = TIM_MASTERSLAVEMODE_DISABLE;
  if (HAL_TIMEx_MasterConfigSynchronization(&htim1, &sMasterConfig) != HAL_OK)
  {
    Error_Handler();
  }
  sConfigOC.OCMode = TIM_OCMODE_PWM1;
  sConfigOC.Pulse = 0;
  sConfigOC.OCPolarity = TIM_OCPOLARITY_HIGH;
  sConfigOC.OCNPolarity = TIM_OCNPOLARITY_HIGH;
  sConfigOC.OCFastMode = TIM_OCFAST_DISABLE;
  sConfigOC.OCIdleState = TIM_OCIDLESTATE_RESET;
  sConfigOC.OCNIdleState = TIM_OCNIDLESTATE_RESET;
  if (HAL_TIM_PWM_ConfigChannel(&htim1, &sConfigOC, TIM_CHANNEL_1) != HAL_OK)
  {
    Error_Handler();
  }
  sBreakDeadTimeConfig.OffStateRunMode = TIM_OSSR_DISABLE;
  sBreakDeadTimeConfig.OffStateIDLEMode = TIM_OSSI_DISABLE;
  sBreakDeadTimeConfig.LockLevel = TIM_LOCKLEVEL_OFF;
  sBreakDeadTimeConfig.DeadTime = 0;
  sBreakDeadTimeConfig.BreakState = TIM_BREAK_DISABLE;
  sBreakDeadTimeConfig.BreakPolarity = TIM_BREAKPOLARITY_HIGH;
  sBreakDeadTimeConfig.AutomaticOutput = TIM_AUTOMATICOUTPUT_DISABLE;
  if (HAL_TIMEx_ConfigBreakDeadTime(&htim1, &sBreakDeadTimeConfig) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN TIM1_Init 2 */

  /* USER CODE END TIM1_Init 2 */
  HAL_TIM_MspPostInit(&htim1);

}

/**
  * @brief USART1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_USART1_UART_Init(void)
{

  /* USER CODE BEGIN USART1_Init 0 */

  /* USER CODE END USART1_Init 0 */

  /* USER CODE BEGIN USART1_Init 1 */

  /* USER CODE END USART1_Init 1 */
  huart1.Instance = USART1;
  huart1.Init.BaudRate = 921600;
  huart1.Init.WordLength = UART_WORDLENGTH_8B;
  huart1.Init.StopBits = UART_STOPBITS_1;
  huart1.Init.Parity = UART_PARITY_NONE;
  huart1.Init.Mode = UART_MODE_TX_RX;
  huart1.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart1.Init.OverSampling = UART_OVERSAMPLING_16;
  if (HAL_UART_Init(&huart1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN USART1_Init 2 */

  /* USER CODE END USART1_Init 2 */

}

/**
  * Enable DMA controller clock
  */
static void MX_DMA_Init(void)
{

  /* DMA controller clock enable */
  __HAL_RCC_DMA1_CLK_ENABLE();

  /* DMA interrupt init */
  /* DMA1_Channel5_IRQn interrupt configuration */
  HAL_NVIC_SetPriority(DMA1_Channel5_IRQn, 0, 0);
  HAL_NVIC_EnableIRQ(DMA1_Channel5_IRQn);

}

/**
  * @brief GPIO Initialization Function
  * @param None
  * @retval None
  */
static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};

  /* GPIO Ports Clock Enable */
  __HAL_RCC_GPIOD_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(LAT_GPIO_Port, LAT_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOB, VP_ON_Pin|DST1_Pin|DST2_Pin|DST3_Pin
                          |DST4_Pin|DST5_Pin|DST6_Pin|STBY_Pin
                          |CW_CCW_Pin|CK_Pin|RESET_Pin|ENABLE_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(LED_GPIO_Port, LED_Pin, GPIO_PIN_SET);

  /*Configure GPIO pins : LAT_Pin LED_Pin */
  GPIO_InitStruct.Pin = LAT_Pin|LED_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

  /*Configure GPIO pins : VP_ON_Pin DST1_Pin DST2_Pin DST3_Pin
                           DST4_Pin DST5_Pin DST6_Pin STBY_Pin
                           CW_CCW_Pin CK_Pin RESET_Pin ENABLE_Pin */
  GPIO_InitStruct.Pin = VP_ON_Pin|DST1_Pin|DST2_Pin|DST3_Pin
                          |DST4_Pin|DST5_Pin|DST6_Pin|STBY_Pin
                          |CW_CCW_Pin|CK_Pin|RESET_Pin|ENABLE_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /*Configure GPIO pins : PS_Pin HS_Pin MO_Pin */
  GPIO_InitStruct.Pin = PS_Pin|HS_Pin|MO_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

}

/* USER CODE BEGIN 4 */
/**
  * @brief  Turn the status LED on/off (active LOW).
  */
static void LED_Set(uint8_t on)
{
  HAL_GPIO_WritePin(LED_GPIO_Port, LED_Pin, on ? LED_ON_LEVEL : LED_OFF_LEVEL);
}

/**
  * @brief  Call from the main loop. Toggles the LED every LED_BLINK_PERIOD_MS.
  */
static void LED_Task(void)
{
  uint32_t now = HAL_GetTick();
  uint32_t period = LED_BLINK_PERIOD_MS;          /* idle: slow blink */

  if (Printer_Error() != PERR_NONE)
  {
    LED_Set(1);                                   /* latched printer error: LED steady on */
    return;
  }
  if (Printer_State() != PSTATE_IDLE)
  {
    period = LED_BLINK_PERIOD_MS / 5U;            /* printing / feeding: fast blink */
  }
  if ((now - led_last_tick) >= period)
  {
    led_last_tick = now;
    HAL_GPIO_TogglePin(LED_GPIO_Port, LED_Pin);
  }
}
/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  HW_SafeState();                                 /* head strobes, head power and motor off */
  while (1)
  {
    /* Error indication: fast LED blink (IRQs are off, so busy-wait instead of HAL_Delay) */
    HAL_GPIO_TogglePin(LED_GPIO_Port, LED_Pin);
    for (volatile uint32_t i = 0; i < 600000U; i++)
    {
      HW_WatchdogFeed();                          /* stay here and keep showing the error */
    }
  }
  /* USER CODE END Error_Handler_Debug */
}

#ifdef  USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
