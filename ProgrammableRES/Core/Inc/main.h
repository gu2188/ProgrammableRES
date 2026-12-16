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
#include "stm32g4xx_hal.h"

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

/* Exported functions prototypes ---------------------------------------------*/
void Error_Handler(void);

/* USER CODE BEGIN EFP */

/* USER CODE END EFP */

/* Private defines -----------------------------------------------------------*/
#define CTRL_2_Pin GPIO_PIN_13
#define CTRL_2_GPIO_Port GPIOC
#define CTRL_1_Pin GPIO_PIN_14
#define CTRL_1_GPIO_Port GPIOC
#define KEY_A_Pin GPIO_PIN_0
#define KEY_A_GPIO_Port GPIOA
#define KEY_A_EXTI_IRQn EXTI0_IRQn
#define KEY_B_Pin GPIO_PIN_1
#define KEY_B_GPIO_Port GPIOA
#define KEY_B_EXTI_IRQn EXTI1_IRQn
#define KEY_C_Pin GPIO_PIN_2
#define KEY_C_GPIO_Port GPIOA
#define KEY_C_EXTI_IRQn EXTI2_IRQn
#define LED_Pin GPIO_PIN_3
#define LED_GPIO_Port GPIOA
#define TFT_CS_Pin GPIO_PIN_4
#define TFT_CS_GPIO_Port GPIOA
#define TFT_RS_Pin GPIO_PIN_0
#define TFT_RS_GPIO_Port GPIOB
#define TFT_RST_Pin GPIO_PIN_1
#define TFT_RST_GPIO_Port GPIOB
#define CTRL_15_Pin GPIO_PIN_11
#define CTRL_15_GPIO_Port GPIOB
#define CTRL_14_Pin GPIO_PIN_12
#define CTRL_14_GPIO_Port GPIOB
#define CTRL_13_Pin GPIO_PIN_13
#define CTRL_13_GPIO_Port GPIOB
#define CTRL_12_Pin GPIO_PIN_14
#define CTRL_12_GPIO_Port GPIOB
#define CTRL_11_Pin GPIO_PIN_15
#define CTRL_11_GPIO_Port GPIOB
#define CTRL_10_Pin GPIO_PIN_8
#define CTRL_10_GPIO_Port GPIOA
#define CTRL_9_Pin GPIO_PIN_15
#define CTRL_9_GPIO_Port GPIOA
#define CTRL_8_Pin GPIO_PIN_3
#define CTRL_8_GPIO_Port GPIOB
#define CTRL_7_Pin GPIO_PIN_4
#define CTRL_7_GPIO_Port GPIOB
#define CTRL_6_Pin GPIO_PIN_5
#define CTRL_6_GPIO_Port GPIOB
#define CTRL_5_Pin GPIO_PIN_6
#define CTRL_5_GPIO_Port GPIOB
#define CTRL_4_Pin GPIO_PIN_7
#define CTRL_4_GPIO_Port GPIOB
#define CTRL_3_Pin GPIO_PIN_9
#define CTRL_3_GPIO_Port GPIOB

/* USER CODE BEGIN Private defines */

/* USER CODE END Private defines */

#ifdef __cplusplus
}
#endif

#endif /* __MAIN_H */
