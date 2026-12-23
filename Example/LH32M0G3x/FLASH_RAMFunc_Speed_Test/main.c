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
#define RAMFUNC                 __attribute__ ((section (".ramfunc")))

#define TEST_PIN_PORT           pGPIO0
#define TEST_PIN                GPIO_PIN_0

#define UART0_PORT              pGPIO0
#define UART0_RX_PIN            GPIO_PIN_1
#define UART0_TX_PIN            GPIO_PIN_2

#define FLASH_TEST_PAGE         FLASH_PAGE_29
#define FLASH_NORMAL_ADDR       0x0801D000U
#define FLASH_FAST_ADDR         0x0801D100U
#define TEST_WORD_COUNT         64U         /* 64 words = 256 bytes */
#define TEST_DATA_BASE          0xAA55AA55U
#define STAGE_GAP_MS            50U         /* 阶段间隔 50ms，便于示波器/逻辑分析仪区分脉冲 */

/* Private variables ---------------------------------------------------------*/
/* RW_IRAM1 为 UNINIT 域，使用前在 main() 中显式初始化 */
static uint32_t buf[TEST_WORD_COUNT];

/* Private declaration -------------------------------------------------------*/
static void SystemClock_Config(void);
static void GPIO_Config(void);
static void UART0_Config(void);
static void UART0_WaitTxDone(void);
static void Print_Menu(void);
static LHL_StatusTypeDef Run_Erase_Test(void);
static LHL_StatusTypeDef Run_NormalWrite_Test(void);
static void Run_RamFastWrite_Test(void);
static void Print_Verify_Normal(LHL_StatusTypeDef status_normal);
static void Print_Verify_RamFast(void);
__attribute__((noinline)) LHL_StatusTypeDef FLASH_Write_Normal(uint32_t addr, uint32_t *pbuf, uint16_t word_count);
RAMFUNC __attribute__((noinline)) void FLASH_ProgramPage_Fast(uint32_t Page_Address, uint32_t *pbuf);
static uint32_t FLASH_VerifyBuffer(uint32_t addr, const uint32_t *expected, uint32_t word_count, uint32_t *first_err_idx);

/* Functions -----------------------------------------------------------------*/
int main(void)
{
    uint32_t i = 0U;
    uint8_t cmd = 0U;
    LHL_StatusTypeDef status_erase = LHL_OK;
    LHL_StatusTypeDef status_normal = LHL_OK;

    /* 1. 上电后 IWDG 默认开启（约 20s 复位），必须第一时间关闭 */
    LHL_IWDG_Stop();

    /* 2. 配置系统时钟为 8MHz（内部 HSI 二分频 16MHz 再二分频） */
    SystemClock_Config();

    /* 3. 初始化 SysTick（1ms 时基，供 LHL_Delay 使用） */
    uTick = 0U;
    if (LHL_SysTick_Init(LHL_TICK_PRIO_LOWEST) != LHL_OK)
    {
        while (1)
        {
        }
    }

    /* 4. 配置 P0.0 为推挽输出（波形抓取脚），初始拉低 */
    GPIO_Config();

    /* 5. 配置 UART0（P0.1 RX / P0.2 TX，115200-8N1） */
    UART0_Config();

    /* 6. 显式使能 Flash 控制器 APB1 时钟 */
    RCC_APB1PeriphClockCmd(RCC_APB1ENR_FLASHEN_Msk, ENABLE);

    /* 7. 准备 256 字节测试数据：0xAA55AA55 + i */
    for (i = 0U; i < TEST_WORD_COUNT; i++)
    {
        buf[i] = TEST_DATA_BASE + i;
    }

    /* 8. 清空 UART0 接收 FIFO（不使用未实现的 LHL_UART_FlushData） */
    while ((pUART0->LSR & UART_FLAG_DR) != 0U)
    {
        (void)LHL_UART_ReadData(pUART0);
    }

    /* 9. 上电仅打印横幅与菜单，不自动擦写 Flash */
    Print_Menu();
    printf("READY\r\n");

    while (1)
    {
        if ((pUART0->LSR & UART_FLAG_DR) == 0U)
        {
            continue;
        }

        cmd = LHL_UART_ReadData(pUART0);
        if ((cmd == (uint8_t)'\r') || (cmd == (uint8_t)'\n'))
        {
            continue;
        }

        switch (cmd)
        {
            case (uint8_t)'1':
                UART0_WaitTxDone();
                status_erase = Run_Erase_Test();
                if (status_erase == LHL_OK)
                {
                    printf("[ERASE ] Page 29 OK\r\n");
                }
                else
                {
                    printf("[ERASE ] FAIL (status=%u)\r\n", (unsigned int)status_erase);
                }
                printf("CMD_DONE\r\n");
                break;

            case (uint8_t)'2':
                UART0_WaitTxDone();
                status_normal = Run_NormalWrite_Test();
                Print_Verify_Normal(status_normal);
                printf("CMD_DONE\r\n");
                break;

            case (uint8_t)'3':
                UART0_WaitTxDone();
                Run_RamFastWrite_Test();
                Print_Verify_RamFast();
                printf("CMD_DONE\r\n");
                break;

            case (uint8_t)'A':
            case (uint8_t)'a':
                UART0_WaitTxDone();
                LHL_Delay(10U);

                /* 脉冲 1：擦除 Flash Page 29 (0x0801D000 ~ 0x0801DFFF) */
                status_erase = Run_Erase_Test();
                if (status_erase != LHL_OK)
                {
                    printf("[ERASE ] FAIL (status=%u)\r\n", (unsigned int)status_erase);
                    printf("CMD_DONE\r\n");
                    break;
                }
                LHL_Delay(STAGE_GAP_MS);

                /* 脉冲 2（对照组 / 优化前）：Flash 中常规写入 256 字节到 0x0801D000 */
                status_normal = Run_NormalWrite_Test();
                LHL_Delay(STAGE_GAP_MS);

                /* 脉冲 3（实验组 / 优化后）：RAM 中快速连续编程 256 字节到 0x0801D100 */
                Run_RamFastWrite_Test();
                LHL_Delay(STAGE_GAP_MS);

                printf("[ERASE ] Page 29 OK\r\n");
                Print_Verify_Normal(status_normal);
                Print_Verify_RamFast();
                printf("CMD_DONE\r\n");
                break;

            case (uint8_t)'V':
            case (uint8_t)'v':
                Print_Verify_Normal(LHL_OK);
                Print_Verify_RamFast();
                printf("CMD_DONE\r\n");
                break;

            case (uint8_t)'H':
            case (uint8_t)'h':
            case (uint8_t)'?':
                Print_Menu();
                printf("CMD_DONE\r\n");
                break;

            default:
                printf("[CMD] Unknown: 0x%02X (send H for help)\r\n", (unsigned int)cmd);
                break;
        }
    }
}

/* 等待 UART0 发送移位寄存器完全为空 */
static void UART0_WaitTxDone(void)
{
    while ((pUART0->LSR & UART_FLAG_TEMT) == 0U)
    {
    }
}

/* 打印测试参数、函数运行地址与命令菜单 */
static void Print_Menu(void)
{
    printf("\r\n============================================================\r\n");
    printf("LH32M0G3x FLASH_RAMFunc_Speed_Test (UART Command Mode)\r\n");
    printf("SYSCLK/HCLK/PCLK1/PCLK2 = %lu Hz (HSI/2 /2)\r\n", (unsigned long)SystemCoreClock);
    printf("Target Page 29: 0x%08lX - 0x%08lX\r\n",
           (unsigned long)FLASH_TEST_PAGE,
           (unsigned long)(FLASH_TEST_PAGE + FLASH_PAGE_SIZE - 1U));
    printf("Normal write addr : 0x%08lX (%lu bytes)\r\n",
           (unsigned long)FLASH_NORMAL_ADDR,
           (unsigned long)(TEST_WORD_COUNT * 4U));
    printf("RAMFunc write addr: 0x%08lX (%lu bytes)\r\n",
           (unsigned long)FLASH_FAST_ADDR,
           (unsigned long)(TEST_WORD_COUNT * 4U));
    printf("Func addr -> FLASH_Write_Normal    : 0x%08lX\r\n",
           (unsigned long)(uintptr_t)FLASH_Write_Normal);
    printf("Func addr -> FLASH_ProgramPage_Fast: 0x%08lX\r\n",
           (unsigned long)(uintptr_t)FLASH_ProgramPage_Fast);
    printf("Commands (115200-8N1):\r\n");
    printf("  1 : Erase Page 29 (1 pulse)\r\n");
    printf("  2 : Normal Flash write 256B -> 0x0801D000 (1 pulse + verify)\r\n");
    printf("  3 : RAMFunc fast write 256B -> 0x0801D100 (1 pulse + verify)\r\n");
    printf("  A : All-in-one Erase -> Normal -> RAMFunc (3 pulses, gap %lu ms)\r\n",
           (unsigned long)STAGE_GAP_MS);
    printf("  V : Verify both regions only (no pulse)\r\n");
    printf("  H : Show this menu\r\n");
    printf("============================================================\r\n");
}

/* 独立操作 1：擦除 Page 29 并输出 P0.0 脉冲 */
static LHL_StatusTypeDef Run_Erase_Test(void)
{
    LHL_StatusTypeDef status = LHL_OK;

    LHL_GPIO_SetPins(TEST_PIN_PORT, TEST_PIN);
    status = LHL_FLASH_Erase(FLASH_TEST_PAGE, FLASH_TEST_PAGE, LHL_LNG_TIMEOUT);
    LHL_GPIO_ResetPins(TEST_PIN_PORT, TEST_PIN);

    return status;
}

/* 独立操作 2：Flash 常规写入并输出 P0.0 脉冲 */
static LHL_StatusTypeDef Run_NormalWrite_Test(void)
{
    LHL_StatusTypeDef status = LHL_OK;

    LHL_GPIO_SetPins(TEST_PIN_PORT, TEST_PIN);
    status = FLASH_Write_Normal(FLASH_NORMAL_ADDR, buf, TEST_WORD_COUNT);
    LHL_GPIO_ResetPins(TEST_PIN_PORT, TEST_PIN);

    return status;
}

/* 独立操作 3：RAM 函数快速连续写入并输出 P0.0 脉冲 */
static void Run_RamFastWrite_Test(void)
{
    /* 通过 volatile 函数指针间接调用 RAM 函数，避免 linker 生成 Long Thumb to Thumb Veneer */
    void (* volatile fast_prog_fn)(uint32_t, uint32_t *) = FLASH_ProgramPage_Fast;

    LHL_GPIO_SetPins(TEST_PIN_PORT, TEST_PIN);
    __disable_irq();
    fast_prog_fn(FLASH_FAST_ADDR, buf);
    __enable_irq();
    LHL_GPIO_ResetPins(TEST_PIN_PORT, TEST_PIN);
}

/* 打印常规写入回读校验结果 */
static void Print_Verify_Normal(LHL_StatusTypeDef status_normal)
{
    uint32_t err_cnt = 0U;
    uint32_t first_err = 0U;

    err_cnt = FLASH_VerifyBuffer(FLASH_NORMAL_ADDR, buf, TEST_WORD_COUNT, &first_err);
    if ((status_normal == LHL_OK) && (err_cnt == 0U))
    {
        printf("[NORMAL] status=OK, verify=PASS (0x%08lX, %lu words)\r\n",
               (unsigned long)FLASH_NORMAL_ADDR,
               (unsigned long)TEST_WORD_COUNT);
    }
    else
    {
        printf("[NORMAL] status=%u, verify=FAIL (err_cnt=%lu, first_idx=%lu, exp=0x%08lX, act=0x%08lX)\r\n",
               (unsigned int)status_normal,
               (unsigned long)err_cnt,
               (unsigned long)first_err,
               (unsigned long)buf[first_err],
               (unsigned long)(*(volatile uint32_t *)(FLASH_NORMAL_ADDR + (first_err * 4U))));
    }
}

/* 打印 RAM 快速写入回读校验结果 */
static void Print_Verify_RamFast(void)
{
    uint32_t err_cnt = 0U;
    uint32_t first_err = 0U;

    err_cnt = FLASH_VerifyBuffer(FLASH_FAST_ADDR, buf, TEST_WORD_COUNT, &first_err);
    if (err_cnt == 0U)
    {
        printf("[RAMFNC] verify=PASS (0x%08lX, %lu words)\r\n",
               (unsigned long)FLASH_FAST_ADDR,
               (unsigned long)TEST_WORD_COUNT);
    }
    else
    {
        printf("[RAMFNC] verify=FAIL (err_cnt=%lu, first_idx=%lu, exp=0x%08lX, act=0x%08lX)\r\n",
               (unsigned long)err_cnt,
               (unsigned long)first_err,
               (unsigned long)buf[first_err],
               (unsigned long)(*(volatile uint32_t *)(FLASH_FAST_ADDR + (first_err * 4U))));
    }
}

/* 对照组：留在默认 Flash 代码段中运行，调用标准库 LHL_FLASH_Program() */
__attribute__((noinline)) LHL_StatusTypeDef FLASH_Write_Normal(uint32_t addr, uint32_t *pbuf, uint16_t word_count)
{
    return LHL_FLASH_Program(addr, pbuf, word_count, LHL_LNG_TIMEOUT);
}

/* 实验组：放入 SRAM .ramfunc 段执行，直接操作 pFLASH->STAT / pFLASH->CTRL，
 * 不调用任何位于 Flash 的库函数，避免生成 Long Thumb to Thumb Veneer。 */
RAMFUNC __attribute__((noinline)) void FLASH_ProgramPage_Fast(uint32_t Page_Address, uint32_t *pbuf)
{
    uint32_t i = 0U;
    volatile uint32_t *dst = (volatile uint32_t *)Page_Address;

    /* 1. 等待上一次擦除/编程命令完成 (CMDBUSY=0, PGBUSY=0) */
    while ((pFLASH->STAT & (FLASH_STAT_CMDBUSY_Msk | FLASH_STAT_PGBUSY_Msk)) != 0U)
    {
    }

    /* 2. 使能 AHB 连续编程模式 (CTRL.PROGRAM_EN = 1) */
    pFLASH->CTRL |= FLASH_CTRL_PROGRAM_EN_Msk;

    /* 3. 连续写入 64 个 Word (256 字节) */
    for (i = 0U; i < TEST_WORD_COUNT; i++)
    {
        dst[i] = pbuf[i];
    }
    __LHL_DSB;
    __LHL_ISB;

    /* 4. 关闭 PROGRAM_EN 通知控制器连续写入结束 (参考手册 2.5.3.3 节步骤 4) */
    pFLASH->CTRL &= ~FLASH_CTRL_PROGRAM_EN_Msk;

    /* 5. 等待 PGBUSY 清零，确保末字完全编程完成再返回 Flash (参考手册 2.5.3.3 节步骤 5) */
    while ((pFLASH->STAT & FLASH_STAT_PGBUSY_Msk) != 0U)
    {
    }
}

/* 回读校验指定 Flash 区域 */
static uint32_t FLASH_VerifyBuffer(uint32_t addr, const uint32_t *expected, uint32_t word_count, uint32_t *first_err_idx)
{
    uint32_t i = 0U;
    uint32_t err_cnt = 0U;
    const volatile uint32_t *src = (const volatile uint32_t *)addr;

    for (i = 0U; i < word_count; i++)
    {
        if (src[i] != expected[i])
        {
            if (err_cnt == 0U)
            {
                *first_err_idx = i;
            }
            err_cnt++;
        }
    }

    return err_cnt;
}

/* 使用内部 HSI 时钟，配置 SYSCLK/HCLK/PCLK1/PCLK2 = 8MHz */
static void SystemClock_Config(void)
{
    RCC_ClockInitTypeDef Clock_InitStructure;

    Clock_InitStructure.SYSCLKSource   = RCC_SYSCLK_SRC_HSI_DIV2; /* 32MHz HSI / 2 = 16MHz */
    Clock_InitStructure.AHBCLKDivider  = RCC_SYSCLK_DIV2;         /* HCLK = 16MHz / 2 = 8MHz */
    Clock_InitStructure.APB1CLKDivider = RCC_HCLK_DIV1;           /* PCLK1 = HCLK = 8MHz */
    Clock_InitStructure.APB2CLKDivider = RCC_HCLK_DIV1;           /* PCLK2 = HCLK = 8MHz */

    if (LHL_RCC_ClockConfig(&Clock_InitStructure, LHL_NRM_TIMEOUT) != LHL_OK)
    {
        while (1)
        {
        }
    }
}

/* 配置 P0.0 为推挽输出，用于示波器/逻辑分析仪抓取耗时脉宽 */
static void GPIO_Config(void)
{
    GPIO_InitTypeDef GPIO_InitStructure;

    GPIO_InitStructure.Pin            = TEST_PIN;
    GPIO_InitStructure.Mode           = GPIO_MODE_OUTPUT_PP;
    GPIO_InitStructure.Current        = GPIO_CURRENT_4mA;
    GPIO_InitStructure.Pull           = GPIO_NOPULL;
    GPIO_InitStructure.SchmittTrigger = DISABLE;
    GPIO_InitStructure.Alternate      = GPIOx_AF_GPIO;

    LHL_GPIO_Init(TEST_PIN_PORT, &GPIO_InitStructure);
    LHL_GPIO_ResetPins(TEST_PIN_PORT, TEST_PIN);
}

/* 配置 UART0：P0.1 为 RX，P0.2 为 TX，波特率 115200-8N1 */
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

/*********************************End of File**********************************/
