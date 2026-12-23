/******************************************************************************
 * 版权所有：苏州领慧立芯科技有限公司
 * Copyright (c) 2020-2025 Suzhou Legendsemi Technology Co., Ltd.
 ******************************************************************************
 * All rights reserved. Distributed under MIT license.
 * The file is encoded in UTF-8 without signature.
 ******************************************************************************/

/* Includes ------------------------------------------------------------------*/
#include "lh32m0xx_lhl.h"

/* Private define ------------------------------------------------------------*/

/******************************************************************************/
/*            Cortex-M0+ Processor Exceptions Handlers                        */
/******************************************************************************/

/**
  * @brief  This function handles NMI exception.
  * @param  None
  * @retval None
  */
void NMI_Handler(void)
{
    while (1)
    {
    }
}

/**
  * @brief  This function handles Hard Fault exception.
  * @param  None
  * @retval None
  */
void HardFault_Handler(void)
{
    while (1)
    {
    }
}

/**
  * @brief  This function handles SVCall exception.
  * @param  None
  * @retval None
  */
void SVC_Handler(void)
{
}

/**
  * @brief  This function handles PendSVC exception.
  * @param  None
  * @retval None
  */
void PendSV_Handler(void)
{
}

/**
  * @brief  SysTick Handler: tracks 24-bit counter wrap-arounds during
  *         cycle-accurate FFT benchmarking.
  * @param  None
  * @retval None
  */
void SysTick_Handler(void)
{
    g_systick_ovf++;
    LHL_IncTick();
}

/******************************************************************************/
/*                 LH32M0xx  Peripherals Interrupt Handlers                   */
/******************************************************************************/

/**
  * @brief  DMA1 Channel 0 Major Loop complete interrupt handler.
  *         Stops TIM1 hardware trigger immediately after 1024 samples so no
  *         extra ADC requests fire while FFT reuses the 4 kB workspace.
  * @param  None
  * @retval None
  */
void DMA1_CH0_IRQHandler(void)
{
    LHL_DMA_ClearPending(DMA_CHANNEL_0);
    LHL_TIM_Stop(pTIM1);
    sample_done_flag = 1U;
}

/*********************************End of File**********************************/
