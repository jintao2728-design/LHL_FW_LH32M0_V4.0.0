/******************************************************************************
 * 版权所有：苏州领慧立芯科技有限公司
 * Copyright (c) 2020-2025 Suzhou Legendsemi Technology Co., Ltd.
 ******************************************************************************
 * All rights reserved. Distributed under MIT license.
 * The file is encoded in UTF-8 without signature.
 ******************************************************************************/

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef __LH32M0XX_LHL_H
#define __LH32M0XX_LHL_H

/******************************************************************************
  *
  * @brief                  LH32M0xx LHL驱动库配置                             *
  *
  *****************************************************************************/
/* Define to use LHL Peripheral Drivers --------------------------------------*/
#define USE_LHL_DRIVERS                 /* 使用LHL驱动库                       */

#define LHL_UART_PRINTF pUART0          /* !!! 启用此定义则调用lhl.c的printf实现 */

/* Select the right Package and Pinout ---------------------------------------*/
//#define QFN48_PKG
//#define QFN32_PKG
#define QFN40_PKG                       /* !!! 根据设计选择合适封装              */

/* Select Clocks--------------------------------------------------------------*/
#define LSE_VALUE ((uint32_t)32768)     /* LSE 默认频率32.768kHz               */

#define HSE_VALUE ((uint32_t)32000000)  /* !!! HSE 根据设计设定外部高速时钟频率Hz */

/* Select Others -------------------------------------------------------------*/

/* Includes ------------------------------------------------------------------*/
/* @Note: MUST be placed here, at the end of configuration of LHL ------------*/
#include "lh32m0g3x_lhl_config.h"

/***************************LH32M0xx LHL驱动库配置结束***************************/


/*******************************以下为用户可用区域*******************************/
/* A/B 对比开关：
 * 0 = 优化前对照组（Flash 默认代码段运行 + LHL 标准外设库函数）
 * 1 = 优化后实验组（SRAM RAMCODE 段运行 + 寄存器直操，零跨区跳转）
 */
#define USE_RAM_ISR             1

/* 测试抓取引脚与串口引脚定义 */
#define ISR_TEST_PIN_PORT       pGPIO0
#define ISR_TEST_PIN            GPIO_PIN_0

#define UART0_PORT              pGPIO0
#define UART0_RX_PIN            GPIO_PIN_1
#define UART0_TX_PIN            GPIO_PIN_2

/* Global variable declaration------------------------------------------------*/
extern volatile uint32_t g_adc0_raw;
extern volatile uint32_t g_adc0_isr_count;
extern volatile uint32_t g_adc0_rdy_flag;

extern void ADC0_IRQHandler(void);

#endif

/*********************************End of File**********************************/
