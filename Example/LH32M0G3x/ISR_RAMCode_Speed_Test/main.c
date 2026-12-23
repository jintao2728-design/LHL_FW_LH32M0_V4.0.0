/******************************************************************************
 * 版权所有：苏州领慧立芯科技有限公司
 * Copyright (c) 2020-2025 Suzhou Legendsemi Technology Co., Ltd.
 ******************************************************************************
 * All rights reserved. Distributed under MIT license.
 * The file is encoded in UTF-8 without signature.
 ******************************************************************************/

/* Includes ------------------------------------------------------------------*/
#include "lh32m0xx_lhl.h"

/* Global variables ----------------------------------------------------------*/
/* RW_IRAM1 为 UNINIT 域，使用前在 main() 中显式清零 */
volatile uint32_t g_adc0_raw;
volatile uint32_t g_adc0_isr_count;
volatile uint32_t g_adc0_rdy_flag;

/* Private declaration -------------------------------------------------------*/
static void SystemClock_Config(void);
static void GPIO_Config(void);
static void UART0_Config(void);
static void ADC0_Config(void);

/* Functions -----------------------------------------------------------------*/
int main(void)
{
    uint32_t last_tick = 0U;
    uint32_t prev_cnt  = 0U;

    /* 1. 上电后 IWDG 默认开启（约 20s 复位），必须第一时间关闭 */
    LHL_IWDG_Stop();

    /* 2. .sct 中 RW_IRAM1 为 UNINIT 域，启动不会自动清零 .bss，须显式初始化 */
    uTick            = 0U;
    g_adc0_raw       = 0U;
    g_adc0_isr_count = 0U;
    g_adc0_rdy_flag  = 0U;

    /* 3. 配置系统时钟到芯片最高内部主频 32MHz（HSI 32MHz 不分频），
     *    以最大化体现 Flash 取指等待周期与 SRAM 零等待执行速率差异 */
    SystemClock_Config();

    /* 4. 初始化 SysTick（1ms 时基，置最低优先级避免抢占高频 ADC0 中断） */
    if (LHL_SysTick_Init(LHL_TICK_PRIO_LOWEST) != LHL_OK)
    {
        while (1)
        {
        }
    }
    NVIC_SetPriority(SysTick_IRQn, 3U);

    /* 5. 配置 P0.0 为推挽输出（16mA 驱动确保逻辑分析仪边沿陡峭），初始拉低 */
    GPIO_Config();

    /* 6. 配置 UART0（P0.1 RX / P0.2 TX，115200-8N1）并清空接收 FIFO */
    UART0_Config();
    while ((pUART0->LSR & UART_FLAG_DR) != 0U)
    {
        (void)LHL_UART_ReadData(pUART0);
    }

    /* 7. 打印当前运行模式与关键地址信息 */
    printf("\r\n============================================================\r\n");
    printf("LH32M0G3x ISR_RAMCode_Speed_Test\r\n");
#if (USE_RAM_ISR == 1)
    printf("Mode            : RAM Mode (USE_RAM_ISR=1, RAMCODE + Reg)\r\n");
#else
    printf("Mode            : FLASH Mode (USE_RAM_ISR=0, Flash + Lib)\r\n");
#endif
    printf("SYSCLK/HCLK     : %lu Hz (PCLK1=%lu Hz, PCLK2=%lu Hz)\r\n",
           (unsigned long)SystemCoreClock,
           (unsigned long)LHL_RCC_GetPCLK1Freq(),
           (unsigned long)LHL_RCC_GetPCLK2Freq());
    printf("ADC0_IRQHandler : 0x%08lX\r\n", (unsigned long)(uintptr_t)ADC0_IRQHandler);
    printf("ADC0 Rate       : 7813 SPS (continuous, ~128 us period)\r\n");
    printf("Probe Pin       : P0.0 (Logic Pro 8 CH7)\r\n");
    printf("============================================================\r\n");

    /* 8. 配置内部基准与 ADC0（7813 SPS 连续转换 + RDY 中断） */
    ADC0_Config();

    /* 9. 主循环每 1 秒打印一次采样统计信息（ISR 内禁止调用 printf 或延时） */
    last_tick = LHL_GetTick();
    while (1)
    {
        uint32_t now = LHL_GetTick();
        if ((uint32_t)(now - last_tick) >= 1000U)
        {
            uint32_t curr_cnt;
            uint32_t raw;
            uint32_t rate;

            last_tick = now;

            /* 短暂关中断做一致快照 */
            __disable_irq();
            curr_cnt = g_adc0_isr_count;
            raw      = g_adc0_raw;
            g_adc0_rdy_flag = 0U;
            __enable_irq();

            rate     = curr_cnt - prev_cnt;
            prev_cnt = curr_cnt;

            printf("[%s] total=%lu, rate=%lu Hz, last_raw=0x%06lX\r\n",
                   (USE_RAM_ISR == 1) ? "RAM  " : "FLASH",
                   (unsigned long)curr_cnt,
                   (unsigned long)rate,
                   (unsigned long)(raw & 0x00FFFFFFUL));
        }
    }
}

/* 配置系统时钟树：HSI 32MHz 不分频，SYSCLK/HCLK/PCLK1/PCLK2 = 32MHz */
static void SystemClock_Config(void)
{
    RCC_ClockInitTypeDef Clock_InitStructure;

    Clock_InitStructure.SYSCLKSource   = RCC_SYSCLK_SRC_HSI_DIV1; /* 32MHz HSI */
    Clock_InitStructure.AHBCLKDivider  = RCC_SYSCLK_DIV1;         /* HCLK = 32MHz */
    Clock_InitStructure.APB1CLKDivider = RCC_HCLK_DIV1;           /* PCLK1 = 32MHz */
    Clock_InitStructure.APB2CLKDivider = RCC_HCLK_DIV1;           /* PCLK2 = 32MHz */

    if (LHL_RCC_ClockConfig(&Clock_InitStructure, LHL_NRM_TIMEOUT) != LHL_OK)
    {
        while (1)
        {
        }
    }
}

/* 配置 P0.0 为推挽输出（16mA 驱动），用于逻辑分析仪/示波器抓取中断脉宽 */
static void GPIO_Config(void)
{
    GPIO_InitTypeDef GPIO_InitStructure;

    GPIO_InitStructure.Pin            = ISR_TEST_PIN;
    GPIO_InitStructure.Mode           = GPIO_MODE_OUTPUT_PP;
    GPIO_InitStructure.Current        = GPIO_CURRENT_16mA;
    GPIO_InitStructure.Pull           = GPIO_NOPULL;
    GPIO_InitStructure.SchmittTrigger = DISABLE;
    GPIO_InitStructure.Alternate      = GPIOx_AF_GPIO;

    LHL_GPIO_Init(ISR_TEST_PIN_PORT, &GPIO_InitStructure);
    LHL_GPIO_ResetPins(ISR_TEST_PIN_PORT, ISR_TEST_PIN);
}

/* 配置 UART0：P0.1 RX / P0.2 TX，波特率 115200-8N1 */
static void UART0_Config(void)
{
    GPIO_InitTypeDef GPIO_InitStructure;
    UART_InitTypeDef UART_InitStructure;

    GPIO_InitStructure.Pin            = UART0_RX_PIN;
    GPIO_InitStructure.Mode           = GPIO_MODE_INPUT;
    GPIO_InitStructure.Current        = GPIO_CURRENT_4mA;
    GPIO_InitStructure.Pull           = GPIO_NOPULL;
    GPIO_InitStructure.SchmittTrigger = ENABLE;
    GPIO_InitStructure.Alternate      = GPIO0_1_AF_SIN0;
    LHL_GPIO_Init(UART0_PORT, &GPIO_InitStructure);

    GPIO_InitStructure.Pin            = UART0_TX_PIN;
    GPIO_InitStructure.Mode           = GPIO_MODE_OUTPUT_PP;
    GPIO_InitStructure.Current        = GPIO_CURRENT_4mA;
    GPIO_InitStructure.Pull           = GPIO_NOPULL;
    GPIO_InitStructure.SchmittTrigger = DISABLE;
    GPIO_InitStructure.Alternate      = GPIO0_2_AF_SOUT0;
    LHL_GPIO_Init(UART0_PORT, &GPIO_InitStructure);

    UART_InitStructure.UART_BaudRate             = 115200U;
    UART_InitStructure.UART_WordLength           = UART_WordLength_8b;
    UART_InitStructure.UART_StopBits             = UART_StopBits_1;
    UART_InitStructure.UART_Parity               = UART_Parity_None;
    UART_InitStructure.USART_HardwareFlowControl = 0U;

    if (LHL_UART_Init(pUART0, &UART_InitStructure) != LHL_OK)
    {
        while (1)
        {
        }
    }
}

/* 配置内部基准源及 ADC0：7813 SPS 连续转换模式 + 数据就绪中断（最高优先级） */
static void ADC0_Config(void)
{
    REF_InitTypeDef REF_InitStructure;
    ADC_InitTypeDef ADC_InitStructure;

    /* 1. 初始化内部基准 2.5V */
    REF_InitStructure.VREF         = REF_INTERNAL_2P5V;
    REF_InitStructure.VREF_Boost   = DISABLE;
    REF_InitStructure.VDRIVE       = REF_INTERNAL_OFF;
    REF_InitStructure.VDRIVE_Boost = DISABLE;
    if (LHL_REF_Init(&REF_InitStructure) != LHL_OK)
    {
        printf("[ERR] LHL_REF_Init failed\r\n");
        while (1)
        {
        }
    }

    /* 2. 初始化 ADC0（AIN0/AIN1 模拟引脚不做数字 GPIO 初始化） */
    ADC_InitStructure.Mode            = ADC_MODE_CONTINUOUS_CONVERSION;
    ADC_InitStructure.Trigger         = ADC_TRIGGER_SOFTWARE;
    ADC_InitStructure.AINP            = ADC0_AINP_AIN0;
    ADC_InitStructure.AINM            = ADC0_AINM_AIN1;
    ADC_InitStructure.PGA             = ADC_PGA_GAIN_1;
    ADC_InitStructure.FS              = ADC_SPS_7813;
    ADC_InitStructure.Code            = ADC_CODE_BIPOLAR;
    ADC_InitStructure.ReferenceSelect = ADC_REF_REFP_to_AVSS;
    ADC_InitStructure.REF_BUFP        = ENABLE;
    ADC_InitStructure.REF_BUFM        = ENABLE;
    ADC_InitStructure.REF_Precharge   = DISABLE;
    ADC_InitStructure.Reserved        = 0U;
    ADC_InitStructure.Reference       = 2500.0f;
    if (LHL_ADC_Init(ADC_0, &ADC_InitStructure) != LHL_OK)
    {
        printf("[ERR] LHL_ADC_Init failed\r\n");
        while (1)
        {
        }
    }

    /* 3. 使能 ADC0 数据就绪中断并设为最高优先级（避免被 SysTick 干扰产生抖动） */
    LHL_ADC_ITConfig(ADC_0, ADC_IT_RDY, ENABLE);
    NVIC_SetPriority(ADC0_IRQn, 0U);
    NVIC_EnableIRQ(ADC0_IRQn);

    /* 4. 启动 ADC0 连续转换 */
    LHL_ADC_Start(ADC_0);
}

/*********************************End of File**********************************/
