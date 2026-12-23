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
    /* Go to infinite loop when NMI exception occurs */
    while (1);
}

/**
  * @brief  This function handles Hard Fault exception.
  * @param  None
  * @retval None
  */
void HardFault_Handler(void)
{
    /* Go to infinite loop when Hard Fault exception occurs */
    while (1);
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
  * @brief  This function handles SysTick Handler.
  * @param  None
  * @retval None
  */
void SysTick_Handler(void)
{
    LHL_IncTick();
}

/******************************************************************************/
/*                 LH32M0xx  Peripherals Interrupt Handlers                   */
/*  Add here the Interrupt Handler for the used peripheral(s) (PPP), for the  */
/*  available peripheral interrupt handler's name please refer to the startup */
/*  file (startup.s).                                                         */
/******************************************************************************/

/**
  * @brief  ADC0 转换完成中断服务函数（支持 Flash / RAMCODE A/B 对比）
  * @note   USE_RAM_ISR == 0：对照组，Flash 默认 .text 段运行 + LHL 标准外设库函数。
  *         USE_RAM_ISR == 1：实验组，SRAM RAMCODE 段运行 + 寄存器直操，零跨区跳转。
  * @retval None
  */
#if (USE_RAM_ISR == 0)

void ADC0_IRQHandler(void)
{
    /* 1. 进入中断首行拉高 P0.0，用于测量单次中断执行脉宽 */
    LHL_GPIO_WritePin(ISR_TEST_PIN_PORT, ISR_TEST_PIN, GPIO_PIN_SET);

    /* 2. 说明：SDK 中 LHL_ADC_GetPending() 存在源码 Bug（对非 ADC_IT_ERR 参数恒返 SET），
     *    对照组改用同处 Flash 的标准外设库函数 LHL_ADC_PollForConversion() 真实查询 RDYN，
     *    再调用 LHL_ADC_GetData() 读取转换值（硬件读 ADC_DATA_0 自动清除 RDYN 中断标志，
     *    SDK 无独立 ClearPending 函数）。 */
    if (LHL_ADC_PollForConversion(ADC_0, LHL_MIN_TIMEOUT) == LHL_OK)
    {
        g_adc0_raw = LHL_ADC_GetData(ADC_0);
        g_adc0_isr_count++;
        g_adc0_rdy_flag = 1U;
    }

    /* 3. 退出中断前拉低 P0.0 */
    LHL_GPIO_WritePin(ISR_TEST_PIN_PORT, ISR_TEST_PIN, GPIO_PIN_RESET);
}

#else

__attribute__((section("RAMCODE")))
void ADC0_IRQHandler(void)
{
    /* 禁止在此函数内调用任何位于 Flash 的库函数、浮点运算或整型除/取模，
     * 避免链接器生成 Long Thumb to Thumb Veneer 或引用 __aeabi_* 跳板代码。 */

    /* 1. lh32m0g3x.h 中 GPIO_TypeDef 无 OUT 成员，实际为 DATA_OUT / OSET / OCLR；
     *    使用 OSET 单指令原子置位 P0.0，无读改写竞争与额外开销。 */
    pGPIO0->OSET = GPIO_PIN_0;

    /* 2. lh32m0g3x.h 中 ADC0/ADC1 共用 pADC 控制块（无 pADC0）；
     *    直接判 ADC_STATUS_0.RDYN，读取 ADC_DATA_0 同步硬件自动清除 RDYN 标志。 */
    if ((pADC->ADC_STATUS_0 & ADC_SUBSYS_USER_ADC_STATUS_0_RDYN_Msk) != 0U)
    {
        g_adc0_raw = pADC->ADC_DATA_0;
        g_adc0_isr_count++;
        g_adc0_rdy_flag = 1U;
    }

    /* 3. 使用 OCLR 单指令原子拉低 P0.0 */
    pGPIO0->OCLR = GPIO_PIN_0;
}

#endif

/*********************************End of File**********************************/
