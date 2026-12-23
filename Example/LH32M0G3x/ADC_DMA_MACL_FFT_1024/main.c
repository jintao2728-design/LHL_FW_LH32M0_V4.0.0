/******************************************************************************
 * 版权所有：苏州领慧立芯科技有限公司
 * Copyright (c) 2020-2025 Suzhou Legendsemi Technology Co., Ltd.
 ******************************************************************************
 * All rights reserved. Distributed under MIT license.
 * The file is encoded in UTF-8 without signature.
 * @file    main.c
 * @brief   LH32M0G3x ADC0 Differential + DMA CH0 + MACL 1024-pt Real Q31 FFT,
 *          Power Spectrum & 13th-order sin(pi*x) Benchmark (8 kB SRAM Reuse).
 ******************************************************************************/

/* Includes ------------------------------------------------------------------*/
#include "lh32m0xx_lhl.h"
#include "macl_fft.h"

/* Private define ------------------------------------------------------------*/
#define UART0_PORT                  pGPIO0
#define UART0_RX_PIN                GPIO_PIN_1
#define UART0_TX_PIN                GPIO_PIN_2
#define UART0_BAUDRATE              115200U

/* Exact 1024 Hz trigger from TIM1 (PCLK2 = 32 MHz):
 *   CK_CNT = 32,000,000 / (124 + 1) = 256,000 Hz (3.90625 us / tick)
 *   f_trig = 256,000 / (249 + 1)    = 1024.000 Hz (976.5625 us / period)
 *   OC1REF high pulse = 16 * 3.90625 us = 62.5 us (> ADC0 single-conv settle)
 */
#define TIM1_PRESCALER_1024HZ       124U
#define TIM1_PERIOD_1024HZ          249U
#define TIM1_PULSE_62P5US           16U

#define SELF_TEST_SINE_BIN          100U      /* 100 * 1 Hz = 100 Hz coherent sine */
#define SELF_TEST_SINE_AMP_Q31      0x39999999 /* ~0.45 Q31 (90% of [-0.5, +0.5) ADC scale) */
#define SELF_TEST_SIN_POINTS        256U      /* 13th-order Horner sin(pi*x) sweep points */

#define CAPTURE_TIMEOUT_LOOPS       30000000UL
#define SYSTICK_RELOAD_MAX          0x00FFFFFFUL

/* Global variables ----------------------------------------------------------*/
/* Exactly 4096 B shared workspace for DMA raw, Q15 FFT re/im, and 512-pt mag_sq */
__attribute__((aligned(4))) static FFT_Workspace_t g_ws;
static DMA_HandleTypeDef g_hdma_adc0;

volatile uint8_t  sample_done_flag = 0U;
volatile uint32_t g_systick_ovf    = 0UL;

/* Private function prototypes -----------------------------------------------*/
static void     SystemClock_Config(void);
static void     UART0_Config(void);
static void     Run_ADC0_SingleConv_Diag(void);
static void     ADC0_REF_Config(void);
static void     Trigger_Timer_XLink_Config(void);
static void     DMA_FixDirectRepetition(DMA_CHANNEL_t ch, uint16_t rep);
static void     DMAMUX_DMA_Config(void);
static uint8_t  Start_ADC0_DMA_Capture(void);
static uint8_t  Wait_Capture_Done(uint32_t timeout_loops);
static void     Print_DMA_Timeout_Diag(uint32_t round, const char *phase);
static void     CycleCounter_Start(void);
static uint32_t CycleCounter_Stop(void);
static void     Print_Cycle_Metrics(const char *tag, uint32_t sw_cyc, uint32_t macl_cyc);
static void     Print_MACL_OverflowStatus(uint32_t cfr);
static void     Print_PowerSpectrum(const FFT_Workspace_t *ws);
static void     Run_SelfTest_100Hz(void);

/* Functions -----------------------------------------------------------------*/
int main(void)
{
    RCC_ResetSourceTypeDef rst_src;
    uint32_t round = 0U;

    /* 1. IWDG is enabled at power-on (~20s reset); stop it immediately. */
    LHL_IWDG_Stop();

    /* Capture reset flags once (LHL_RCC_GetResetSource clears flags on read) */
    rst_src = LHL_RCC_GetResetSource();

    /* 2. Configure system clock: HSI 32 MHz / 1 -> SYSCLK/HCLK/PCLK1/PCLK2 = 32 MHz */
    SystemClock_Config();

    /* 3. Configure UART0 (P0.1 RX / P0.2 TX, 115200-8N1) for printf output */
    UART0_Config();

    /* 4. Initialize MACL hardware accelerator (AHB clock + MACL_Reset + Q31) */
    MACL_Q31_Init();

    printf("\r\n================================================================\r\n");
    printf("LH32M0G3x ADC0 + DMA + MACL 1024-pt Real Q31 FFT & Power Spectrum\r\n");
    printf("SYSCLK/HCLK/PCLK1/PCLK2 : %lu Hz | RST(POR=%u,PIN=%u,SFT=%u,IWDG=%u)\r\n",
           (unsigned long)SystemCoreClock,
           (unsigned int)(rst_src.PORReset == SET),
           (unsigned int)(rst_src.PINReset == SET),
           (unsigned int)(rst_src.SFTReset == SET),
           (unsigned int)(rst_src.IWDGReset == SET));
    printf("FFT Params              : Real N=%u (512-pt complex Q31), fs=%u Hz, df=%u Hz (k=0..%u)\r\n",
           (unsigned int)FFT_N,
           (unsigned int)FFT_SAMPLE_RATE_HZ,
           (unsigned int)FFT_FREQ_RES_HZ,
           (unsigned int)(FFT_HALF_N - 1U));
    printf("Union Workspace         : addr=0x%08lX, size=%lu B\r\n",
           (unsigned long)(uintptr_t)&g_ws,
           (unsigned long)sizeof(g_ws));
    printf("MACL Base / CFR Init    : 0x%08lX / CFR=0x%08lX (QN=%lu)\r\n",
           (unsigned long)MACL_A0,
           (unsigned long)MACL_ReadCFR(),
           (unsigned long)(MACL_ReadCFR() & MACL_CFS_QN_Msk));
    printf("FFT_MACL Addr           : 0x%08lX (RAMCODE=%u)\r\n",
           (unsigned long)(uintptr_t)FFT_Real1024_Q31_MACL,
           (unsigned int)FFT_MACL_USE_RAMCODE);
    printf("================================================================\r\n");

    /* 5. Deterministic 100 Hz FFT/PSD + 256-pt sin(pi*x) self-test */
    Run_SelfTest_100Hz();

    /* 6. Initialize REF & run one software single-conversion timing diagnostic,
     *    then configure ADC0 hardware trigger + TIM1 OC1REF + XLINK + DMAMUX + DMA.
     */
    Run_ADC0_SingleConv_Diag();
    ADC0_REF_Config();
    Trigger_Timer_XLink_Config();
    DMAMUX_DMA_Config();

    printf("[INIT] ADC0 AIN1(+)/AIN0(-) diff, REF=2.5V internal, PGA=1x, bipolar\r\n");
    printf("[INIT] TIM1 OC1REF 62.5us @ 1024 Hz (PSC=%u, ARR=%u, CCR1=%u) -> XLINK -> ADC0\r\n",
           (unsigned int)TIM1_PRESCALER_1024HZ,
           (unsigned int)TIM1_PERIOD_1024HZ,
           (unsigned int)TIM1_PULSE_62P5US);
    printf("[INIT] DMAMUX CH0 <- SRC=%u (adc_dma_0), DES0 BITER/CITER=%u x 4B\r\n",
           (unsigned int)REQUEST_SOURCE_ADC0,
           (unsigned int)FFT_N);
    printf("[NOTE] Ensure board REFN is tied to AGND (REF_SEL=b00).\r\n");

    /* 7. Main acquisition and FFT benchmark loop */
    while (1)
    {
        uint32_t sw_fft_cyc  = 0UL;
        uint32_t sw_psd_cyc  = 0UL;
        uint32_t macl_fft_cyc = 0UL;
        uint32_t macl_psd_cyc = 0UL;
        uint32_t cfr_after   = 0UL;
        uint32_t peak_val    = 0UL;
        uint16_t peak_k      = 0U;

        round++;

        /* Frame 1: pure software Q31 1024-pt Real FFT + PSD timing */
        if (Start_ADC0_DMA_Capture() != 0U)
        {
            printf("[ERR] Round %lu SW-frame DMA start failed\r\n", (unsigned long)round);
            LHL_Delay_uS(500000UL);
            continue;
        }
        if (Wait_Capture_Done(CAPTURE_TIMEOUT_LOOPS) != 0U)
        {
            LHL_TIM_Stop(pTIM1);
            Print_DMA_Timeout_Diag(round, "SW-frame");
            LHL_Delay_uS(1000000UL);
            continue;
        }

        FFT_Preprocess_ADC24_To_Q31(&g_ws);

        CycleCounter_Start();
        FFT_Real1024_Q31_SW(&g_ws);
        sw_fft_cyc = CycleCounter_Stop();

        CycleCounter_Start();
        FFT_PowerSpectrum_Q31_SW_InPlace(&g_ws);
        sw_psd_cyc = CycleCounter_Stop();

        /* Frame 2: MACL hardware-accelerated 1024-pt Real FFT + in-place power spectrum */
        if (Start_ADC0_DMA_Capture() != 0U)
        {
            printf("[ERR] Round %lu MACL-frame DMA start failed\r\n", (unsigned long)round);
            LHL_Delay_uS(500000UL);
            continue;
        }
        if (Wait_Capture_Done(CAPTURE_TIMEOUT_LOOPS) != 0U)
        {
            LHL_TIM_Stop(pTIM1);
            Print_DMA_Timeout_Diag(round, "MACL-frame");
            LHL_Delay_uS(1000000UL);
            continue;
        }

        FFT_Preprocess_ADC24_To_Q31(&g_ws);

        MACL_ClearFlags();
        CycleCounter_Start();
        FFT_Real1024_Q31_MACL(&g_ws);
        macl_fft_cyc = CycleCounter_Stop();

        CycleCounter_Start();
        FFT_PowerSpectrum_Q31_MACL_InPlace(&g_ws);
        macl_psd_cyc = CycleCounter_Stop();
        cfr_after = MACL_ReadCFR();

        peak_k = FFT_FindPeakBin(&g_ws, &peak_val);

        printf("\r\n--- Capture Round %lu ---\r\n", (unsigned long)round);
        printf("Peak Bin   : k=%u -> f_calc=%u Hz (peak_mag_sq=%lu, dc_mag_sq=%lu)\r\n",
               (unsigned int)peak_k,
               (unsigned int)(peak_k * FFT_FREQ_RES_HZ),
               (unsigned long)peak_val,
               (unsigned long)g_ws.mag_sq[0]);
        Print_Cycle_Metrics("ADC-FFT", sw_fft_cyc, macl_fft_cyc);
        Print_Cycle_Metrics("ADC-PSD", sw_psd_cyc, macl_psd_cyc);
        Print_MACL_OverflowStatus(cfr_after);
        Print_PowerSpectrum(&g_ws);

        /* Wait ~2 s before next capture round (SysTick is not left running) */
        LHL_Delay_uS(2000000UL);
    }
}

/* Built-in deterministic 100 Hz (k=100) Real Q31 FFT/PSD + 256-pt sin(pi*x) self-test */
static void Run_SelfTest_100Hz(void)
{
    uint32_t sw_fft_cyc   = 0UL;
    uint32_t sw_psd_cyc   = 0UL;
    uint32_t macl_fft_cyc = 0UL;
    uint32_t macl_psd_cyc = 0UL;
    uint32_t sw_sin_cyc   = 0UL;
    uint32_t macl_sin_cyc = 0UL;
    uint32_t cfr_after    = 0UL;
    uint32_t cfr_sin      = 0UL;
    uint32_t sw_peak_val  = 0UL;
    uint32_t hw_peak_val  = 0UL;
    uint32_t peak_diff    = 0UL;
    uint32_t max_sin_diff = 0UL;
    int32_t  sw_sin_sum   = 0;
    int32_t  hw_sin_sum   = 0;
    uint16_t sw_peak_k    = 0U;
    uint16_t hw_peak_k    = 0U;
    uint32_t i;

    printf("\r\n--- Self-Test 1: Coherent %u Hz (k=%u) Real Q31 Sine ---\r\n",
           (unsigned int)(SELF_TEST_SINE_BIN * FFT_FREQ_RES_HZ),
           (unsigned int)SELF_TEST_SINE_BIN);

    /* 1. Pure software Q31 Real FFT + PSD */
    FFT_GenerateTestSine_Q31(&g_ws, SELF_TEST_SINE_BIN, SELF_TEST_SINE_AMP_Q31);
    CycleCounter_Start();
    FFT_Real1024_Q31_SW(&g_ws);
    sw_fft_cyc = CycleCounter_Stop();
    CycleCounter_Start();
    FFT_PowerSpectrum_Q31_SW_InPlace(&g_ws);
    sw_psd_cyc = CycleCounter_Stop();
    sw_peak_k = FFT_FindPeakBin(&g_ws, &sw_peak_val);

    /* 2. MACL hardware-accelerated Q31 Real FFT + PSD */
    FFT_GenerateTestSine_Q31(&g_ws, SELF_TEST_SINE_BIN, SELF_TEST_SINE_AMP_Q31);
    MACL_ClearFlags();
    CycleCounter_Start();
    FFT_Real1024_Q31_MACL(&g_ws);
    macl_fft_cyc = CycleCounter_Stop();
    CycleCounter_Start();
    FFT_PowerSpectrum_Q31_MACL_InPlace(&g_ws);
    macl_psd_cyc = CycleCounter_Stop();
    cfr_after = MACL_ReadCFR();
    hw_peak_k = FFT_FindPeakBin(&g_ws, &hw_peak_val);

    peak_diff = (sw_peak_val >= hw_peak_val) ? (sw_peak_val - hw_peak_val) : (hw_peak_val - sw_peak_val);

    printf("SW   Peak  : k=%u (%u Hz), mag_sq=%lu\r\n",
           (unsigned int)sw_peak_k,
           (unsigned int)(sw_peak_k * FFT_FREQ_RES_HZ),
           (unsigned long)sw_peak_val);
    printf("MACL Peak  : k=%u (%u Hz), mag_sq=%lu (diff=%lu)\r\n",
           (unsigned int)hw_peak_k,
           (unsigned int)(hw_peak_k * FFT_FREQ_RES_HZ),
           (unsigned long)hw_peak_val,
           (unsigned long)peak_diff);
    Print_Cycle_Metrics("SELFTEST-FFT", sw_fft_cyc, macl_fft_cyc);
    Print_Cycle_Metrics("SELFTEST-PSD", sw_psd_cyc, macl_psd_cyc);
    Print_MACL_OverflowStatus(cfr_after);

    /* 3. 13th-order Q31 sin(pi*x) Horner polynomial benchmark (256 points) */
    printf("\r\n--- Self-Test 2: %u-pt Q31 sin(pi*x) 13th-order Horner ---\r\n",
           (unsigned int)SELF_TEST_SIN_POINTS);

    CycleCounter_Start();
    for (i = 0U; i < SELF_TEST_SIN_POINTS; i++)
    {
        int32_t x = (int32_t)((uint32_t)i << 24);
        sw_sin_sum = (int32_t)((uint32_t)sw_sin_sum + (uint32_t)SW_Sin_Q31(x));
    }
    sw_sin_cyc = CycleCounter_Stop();

    MACL_ClearFlags();
    CycleCounter_Start();
    for (i = 0U; i < SELF_TEST_SIN_POINTS; i++)
    {
        int32_t x = (int32_t)((uint32_t)i << 24);
        hw_sin_sum = (int32_t)((uint32_t)hw_sin_sum + (uint32_t)MACL_Sin_Q31(x));
    }
    macl_sin_cyc = CycleCounter_Stop();
    cfr_sin = MACL_ReadCFR();

    for (i = 0U; i < SELF_TEST_SIN_POINTS; i++)
    {
        int32_t  x  = (int32_t)((uint32_t)i << 24);
        int32_t  ys = SW_Sin_Q31(x);
        int32_t  yh = MACL_Sin_Q31(x);
        uint32_t d  = (ys >= yh) ? (uint32_t)((int64_t)ys - (int64_t)yh)
                                 : (uint32_t)((int64_t)yh - (int64_t)ys);
        if (d > max_sin_diff)
        {
            max_sin_diff = d;
        }
    }

    printf("SIN Check  : sw_sum=%ld, hw_sum=%ld, max_diff=%lu LSB\r\n",
           (long)sw_sin_sum,
           (long)hw_sin_sum,
           (unsigned long)max_sin_diff);
    Print_Cycle_Metrics("SELFTEST-SIN", sw_sin_cyc, macl_sin_cyc);
    Print_MACL_OverflowStatus(cfr_sin);

    if ((sw_peak_k == SELF_TEST_SINE_BIN) &&
        (hw_peak_k == SELF_TEST_SINE_BIN) &&
        (peak_diff <= 4UL) &&
        (max_sin_diff <= 8UL) &&
        ((cfr_after & (MACL_CFS_DMVF_Msk | MACL_CFS_ACVF_Msk)) == 0UL) &&
        ((cfr_sin & (MACL_CFS_DMVF_Msk | MACL_CFS_ACVF_Msk)) == 0UL))
    {
        printf("SELFTEST   : PASS\r\n");
    }
    else
    {
        printf("SELFTEST   : FAIL\r\n");
    }
}

/* Measure one ADC0 software single conversion at ADC_SPS_7813 */
static void Run_ADC0_SingleConv_Diag(void)
{
    REF_InitTypeDef ref;
    ADC_InitTypeDef adc;
    uint32_t cyc;
    uint32_t raw;

    ref.VREF         = REF_INTERNAL_2P5V;
    ref.VREF_Boost   = DISABLE;
    ref.VDRIVE       = REF_INTERNAL_OFF;
    ref.VDRIVE_Boost = DISABLE;
    if (LHL_REF_Init(&ref) != LHL_OK)
    {
        printf("[ERR] DIAG LHL_REF_Init failed\r\n");
        while (1)
        {
        }
    }
    LHL_Delay_uS(20000UL);

    adc.Mode            = ADC_MODE_SINGLE_CONVERSION;
    adc.Trigger         = ADC_TRIGGER_SOFTWARE;
    adc.AINP            = ADC0_AINP_AIN1;
    adc.AINM            = ADC0_AINM_AIN0;
    adc.PGA             = ADC_PGA_GAIN_1;
    adc.FS              = ADC_SPS_7813;
    adc.Code            = ADC_CODE_BIPOLAR;
    adc.ReferenceSelect = ADC_REF_REFP_to_REFN;
    adc.REF_BUFP        = ENABLE;
    adc.REF_BUFM        = ENABLE;
    adc.REF_Precharge   = DISABLE;
    adc.Reserved        = 0U;
    adc.Reference       = 2500.0f;

    if (LHL_ADC_Init(ADC_0, &adc) != LHL_OK)
    {
        printf("[ERR] DIAG LHL_ADC_Init failed\r\n");
        while (1)
        {
        }
    }

    if ((pADC->ADC_STATUS_0 & ADC_FLAG_RDY) != 0UL)
    {
        (void)LHL_ADC_GetData(ADC_0);
    }

    CycleCounter_Start();
    LHL_ADC_Start(ADC_0);
    if (LHL_ADC_PollForConversion(ADC_0, LHL_MAX_TIMEOUT) == LHL_OK)
    {
        cyc = CycleCounter_Stop();
        raw = LHL_ADC_GetData(ADC_0);
        printf("[DIAG] ADC0 single-conv = %lu us (%lu cyc), raw=0x%06lX\r\n",
               (unsigned long)(cyc / 32UL),
               (unsigned long)cyc,
               (unsigned long)(raw & 0x00FFFFFFUL));
    }
    else
    {
        (void)CycleCounter_Stop();
        printf("[DIAG] ADC0 single-conv TIMEOUT (STATUS_0=0x%08lX)\r\n",
               (unsigned long)pADC->ADC_STATUS_0);
    }
}

/* Dump DMA/ADC/XLINK/TIM1 registers on capture timeout */
static void Print_DMA_Timeout_Diag(uint32_t round, const char *phase)
{
    DMA_DES_N_TypeDef *des0 = (DMA_DES_N_TypeDef *)(DMA_DES_N_BASE + 32U * (uint32_t)DMA_CHANNEL_0);
    uint32_t daddr = LHL_DMA_GetDestAddress(DMA_CHANNEL_0);
    uint32_t done  = 0UL;

    if (daddr >= (uint32_t)g_ws.adc_raw)
    {
        done = (daddr - (uint32_t)g_ws.adc_raw) / 4UL;
    }

    printf("[ERR] Round %lu %s DMA timeout (moved=%lu/%u)\r\n",
           (unsigned long)round, phase, (unsigned long)done, (unsigned int)FFT_N);
    printf("      DES0 CITER=%u, BITER=%u, CSR=0x%04X, DADDR=0x%08lX\r\n",
           (unsigned int)(des0->DMA_DESN_CITER_ELINKYES & DMA_CITER_ELINKNO_CITER_Msk),
           (unsigned int)(des0->DMA_DESN_BITER_ELINKYES & DMA_BITER_ELINKNO_BITER_Msk),
           (unsigned int)des0->DMA_DESN_CSR,
           (unsigned long)daddr);
    printf("      DMA  ES=0x%08lX, ERR=0x%08lX, INT=0x%08lX, ERQ=0x%08lX\r\n",
           (unsigned long)pDMA_CONTROL->DMA_ES,
           (unsigned long)pDMA_CONTROL->DMA_ERR,
           (unsigned long)pDMA_CONTROL->DMA_INT,
           (unsigned long)pDMA_CONTROL->DMA_ERQ);
    printf("      ADC0 STAT=0x%08lX, CTRL=0x%08lX, DMA_MODE=0x%08lX\r\n",
           (unsigned long)pADC->ADC_STATUS_0,
           (unsigned long)pADC->ADC_CONTROL_0,
           (unsigned long)pADC->DMA_MODE);
    printf("      XLK  SEL2=0x%08lX | TIM1 CR1=0x%04lX, CR2=0x%04lX, CNT=%lu\r\n",
           (unsigned long)pCROSSLINK->CROSS_LINK0_SEL2,
           (unsigned long)pTIM1->CR1,
           (unsigned long)pTIM1->CR2,
           (unsigned long)pTIM1->CNT);
}

/* Print cycle count, time in ms (integer fixed-point), and speedup ratio */
static void Print_Cycle_Metrics(const char *tag, uint32_t sw_cyc, uint32_t macl_cyc)
{
    uint32_t sw_us      = sw_cyc / 32UL;
    uint32_t macl_us    = macl_cyc / 32UL;
    uint32_t ratio_x100 = 0UL;

    if (macl_cyc > 0UL)
    {
        ratio_x100 = (uint32_t)(((uint64_t)sw_cyc * 100ULL) / (uint64_t)macl_cyc);
    }

    printf("[%s] SW=%lu cyc (%lu.%03lu ms), MACL=%lu cyc (%lu.%03lu ms), Speedup=%lu.%02lux\r\n",
           tag,
           (unsigned long)sw_cyc,
           (unsigned long)(sw_us / 1000UL),
           (unsigned long)(sw_us % 1000UL),
           (unsigned long)macl_cyc,
           (unsigned long)(macl_us / 1000UL),
           (unsigned long)(macl_us % 1000UL),
           (unsigned long)(ratio_x100 / 100UL),
           (unsigned long)(ratio_x100 % 100UL));
}

static void Print_MACL_OverflowStatus(uint32_t cfr)
{
    uint32_t dmvf = (cfr & MACL_CFS_DMVF_Msk) ? 1UL : 0UL;
    uint32_t acvf = (cfr & MACL_CFS_ACVF_Msk) ? 1UL : 0UL;

    printf("MACL CFR   : 0x%08lX (DMVF=%lu, ACVF=%lu) -> %s\r\n",
           (unsigned long)cfr,
           (unsigned long)dmvf,
           (unsigned long)acvf,
           ((dmvf == 0UL) && (acvf == 0UL)) ? "NO OVERFLOW" : "OVERFLOW!");
}

/* Output all 512 power spectrum bins (k=0..511, f=0..511 Hz) in compact CSV */
static void Print_PowerSpectrum(const FFT_Workspace_t *ws)
{
    uint16_t k;

    printf("Power Spectrum (k=0..%u, f=k*%uHz):\r\n",
           (unsigned int)(FFT_HALF_N - 1U),
           (unsigned int)FFT_FREQ_RES_HZ);
    for (k = 0U; k < FFT_HALF_N; k++)
    {
        if ((k & 0x07U) == 0U)
        {
            printf("k[%3u:%3uHz]: ",
                   (unsigned int)k,
                   (unsigned int)(k * FFT_FREQ_RES_HZ));
        }

        printf("%lu%s",
               (unsigned long)ws->mag_sq[k],
               ((k & 0x07U) == 0x07U) ? "\r\n" : ",");
    }
}

/* SysTick cycle counter (24-bit down-counter extended by g_systick_ovf) */
static void CycleCounter_Start(void)
{
    SysTick->CTRL = 0UL;
    SysTick->LOAD = SYSTICK_RELOAD_MAX;
    SysTick->VAL  = 0UL;
    g_systick_ovf = 0UL;
    SCB->ICSR     = SCB_ICSR_PENDSTCLR_Msk;

    NVIC_SetPriority(SysTick_IRQn, 3U);
    SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk |
                    SysTick_CTRL_TICKINT_Msk   |
                    SysTick_CTRL_ENABLE_Msk;
}

static uint32_t CycleCounter_Stop(void)
{
    uint32_t val;
    uint32_t ovf;
    uint32_t countflag;
    uint32_t reload_span = SYSTICK_RELOAD_MAX + 1UL;

    __disable_irq();
    val       = SysTick->VAL;
    ovf       = g_systick_ovf;
    countflag = SysTick->CTRL & SysTick_CTRL_COUNTFLAG_Msk;
    SysTick->CTRL = 0UL;
    __enable_irq();

    /* Guard against wrap occurring just before disabling SysTick */
    if ((countflag != 0UL) && (val > (SYSTICK_RELOAD_MAX / 2UL)))
    {
        ovf++;
    }

    return (ovf * reload_span) + (SYSTICK_RELOAD_MAX - val);
}

/* Configure system clock: internal HSI 32 MHz, no prescaling */
static void SystemClock_Config(void)
{
    RCC_ClockInitTypeDef clk;

    clk.SYSCLKSource   = RCC_SYSCLK_SRC_HSI_DIV1; /* 32 MHz HSI */
    clk.AHBCLKDivider  = RCC_SYSCLK_DIV1;         /* HCLK  = 32 MHz */
    clk.APB1CLKDivider = RCC_HCLK_DIV1;           /* PCLK1 = 32 MHz */
    clk.APB2CLKDivider = RCC_HCLK_DIV1;           /* PCLK2 = 32 MHz */

    if (LHL_RCC_ClockConfig(&clk, LHL_NRM_TIMEOUT) != LHL_OK)
    {
        while (1)
        {
        }
    }
}

/* Configure UART0: P0.1 RX / P0.2 TX, 115200-8N1 */
static void UART0_Config(void)
{
    GPIO_InitTypeDef gpio;
    UART_InitTypeDef uart;

    gpio.Pin            = UART0_RX_PIN;
    gpio.Mode           = GPIO_MODE_INPUT;
    gpio.Current        = GPIO_CURRENT_4mA;
    gpio.Pull           = GPIO_NOPULL;
    gpio.SchmittTrigger = ENABLE;
    gpio.Alternate      = GPIO0_1_AF_SIN0;
    LHL_GPIO_Init(UART0_PORT, &gpio);

    gpio.Pin            = UART0_TX_PIN;
    gpio.Mode           = GPIO_MODE_OUTPUT_PP;
    gpio.Current        = GPIO_CURRENT_4mA;
    gpio.Pull           = GPIO_NOPULL;
    gpio.SchmittTrigger = DISABLE;
    gpio.Alternate      = GPIO0_2_AF_SOUT0;
    LHL_GPIO_Init(UART0_PORT, &gpio);

    uart.UART_BaudRate             = UART0_BAUDRATE;
    uart.UART_WordLength           = UART_WordLength_8b;
    uart.UART_StopBits             = UART_StopBits_1;
    uart.UART_Parity               = UART_Parity_None;
    uart.USART_HardwareFlowControl = 0U;

    if (LHL_UART_Init(pUART0, &uart) != LHL_OK)
    {
        while (1)
        {
        }
    }

    /* Drain any stale RX bytes (LHL_UART_FlushData is not implemented in SDK) */
    while ((pUART0->LSR & UART_FLAG_DR) != 0U)
    {
        (void)LHL_UART_ReadData(pUART0);
    }
}

/* Configure AFE internal 2.5V reference and ADC0 differential input AIN1(+)/AIN0(-) */
static void ADC0_REF_Config(void)
{
    REF_InitTypeDef ref;
    ADC_InitTypeDef adc;

    /* 1. AFE REF_CTRL (+0x1C): REF0_EN=1, REF0_Mode=b00 (2.5V internal) */
    ref.VREF         = REF_INTERNAL_2P5V;
    ref.VREF_Boost   = DISABLE;
    ref.VDRIVE       = REF_INTERNAL_OFF;
    ref.VDRIVE_Boost = DISABLE;
    if (LHL_REF_Init(&ref) != LHL_OK)
    {
        printf("[ERR] LHL_REF_Init failed\r\n");
        while (1)
        {
        }
    }

    /* Allow internal 2.5 V reference to settle (~20 ms) */
    LHL_Delay_uS(20000UL);

    /* 2. ADC0:
     *    CHANNEL_CFG_0 (+0x28): AINP[9:5]=0x1 (AIN1), AINM[4:0]=0x0 (AIN0)
     *    CONFIGURATION_0 (+0x2C): BIPOLAR=1, REF_SEL=b00, PGA_BYPASS=0, PGA=b000 (x1)
     *    FILTER_0.FS=0 (7812.5 SPS native, fast single conversion for 1024 Hz trigger)
     *    Mode=SINGLE_CONVERSION, Trigger=HARDWARE (TRIG_SRC_SEL=b01)
     *    Do NOT initialize AIN0/AIN1 as digital GPIOs.
     *    Note: If board REFN is floating instead of AGND, change ReferenceSelect
     *          to ADC_REF_REFP_to_AVSS.
     */
    adc.Mode            = ADC_MODE_SINGLE_CONVERSION;
    adc.Trigger         = ADC_TRIGGER_HARDWARE;
    adc.AINP            = ADC0_AINP_AIN1;
    adc.AINM            = ADC0_AINM_AIN0;
    adc.PGA             = ADC_PGA_GAIN_1;
    adc.FS              = ADC_SPS_7813;
    adc.Code            = ADC_CODE_BIPOLAR;
    adc.ReferenceSelect = ADC_REF_REFP_to_REFN;
    adc.REF_BUFP        = ENABLE;
    adc.REF_BUFM        = ENABLE;
    adc.REF_Precharge   = DISABLE;
    adc.Reserved        = 0U;
    adc.Reference       = 2500.0f; /* mV */

    if (LHL_ADC_Init(ADC_0, &adc) != LHL_OK)
    {
        printf("[ERR] LHL_ADC_Init failed\r\n");
        while (1)
        {
        }
    }

    /* DMA_MODE (+0x0C): ADC_CTRL_0 = 1 */
    LHL_ADC_DMACmd(ADC_0, ENABLE);
}

/* Configure TIM1 OC1REF (62.5 us high pulse @ 1024.000 Hz) + XLINK -> ADC0_TRIG */
static void Trigger_Timer_XLink_Config(void)
{
    TIM_InitTypeDef    tim;
    TIM_PWMInitTypeDef pwm;
    XLINK_InitTypeDef  xlink;

    /* TIM1 on APB2 (32 MHz): 32,000,000 / 125 / 250 = 1024.000 Hz exact */
    tim.Prescaler         = TIM1_PRESCALER_1024HZ;
    tim.Period            = TIM1_PERIOD_1024HZ;
    tim.CounterMode       = TIM_COUNTERMODE_UP;
    tim.AutoReloadPreload = ENABLE;
    tim.ClockDivision     = TIM_CKD_DIV1;
    LHL_TIM_Init(pTIM1, &tim);

    /* Internal OC1REF PWM pulse (no GPIO pin needed): 62.5 us high, 425.78 us low */
    pwm.PWMMode     = TIM_PWMMODE_PWM1;
    pwm.PWMPolarity = TIM_PWMPOLARITY_ACTIVE_HIGH;
    pwm.PWMFastMode = DISABLE;
    pwm.PWMPreload  = ENABLE;
    pwm.Pulse       = TIM1_PULSE_62P5US;
    LHL_TIM_PWM_Init(pTIM1, &pwm, TIM_CHANNEL_1);

    LHL_TIM_SetOutputTrigger(pTIM1, TIM_TRGOSOURCE_OC1REF);

    /* XLINK0: TIM1_TRGO -> ADC0_TRIG */
    xlink.XLink_0_Input  = XLINK0_INPUT_TIM1_TRGO;
    xlink.XLink_1_Input  = XLINK1_INPUT_TIM1_TRGO;
    xlink.XLink_0_Output = XLINK0_OUTPUT_ADC0_TRIG;
    xlink.Logic_Unit     = 0U;
    xlink.Edge_Detection = 0U;
    LHL_XLINK_Init(&xlink);
}

/* Workaround for SDK bug in lh32m0g3x_dma.c:226-227:
 * DMA_DIRECT_MODE masks BITER/CITER with ~(ELINK_Msk | LINKCH_Msk) = ~0x8600,
 * which silently clears bits [10:9] (e.g., Repetition=1024=0x0400 -> 0x0000),
 * triggering hardware NCE error (CITER == 0) immediately upon start.
 */
static void DMA_FixDirectRepetition(DMA_CHANNEL_t ch, uint16_t rep)
{
    DMA_DES_N_TypeDef *des = (DMA_DES_N_TypeDef *)(DMA_DES_N_BASE + 32U * (uint32_t)ch);
    uint16_t cnt = (uint16_t)(rep & DMA_BITER_ELINKNO_BITER_Msk);

    des->DMA_DESN_BITER_ELINKYES = cnt;
    des->DMA_DESN_CITER_ELINKYES = cnt;
    pDMA_CONTROL->DMA_CERR       = (uint8_t)ch;
}

/* Configure DMAMUX CH0 (SOURCE=25 adc_dma_0) and DMA1 CH0 (1024 x 32-bit) */
static void DMAMUX_DMA_Config(void)
{
    DMAMUX_InitTypeDef dmamux;

    dmamux.DMA_Channel      = DMA_CHANNEL_0;
    dmamux.Request_Source   = REQUEST_SOURCE_ADC0; /* 25 */
    dmamux.Periodic_Trigger = DISABLE;             /* TRIG = 0 */
    dmamux.Cmd              = ENABLE;              /* ENBL = 1 */
    if (LHL_DMAMUX_Init(&dmamux) != LHL_OK)
    {
        printf("[ERR] LHL_DMAMUX_Init failed\r\n");
        while (1)
        {
        }
    }

    g_hdma_adc0.Channel           = DMA_CHANNEL_0;
    g_hdma_adc0.Mode              = DMA_DIRECT_MODE;
    g_hdma_adc0.Request           = DMA_HARDWARE_REQUEST;
    g_hdma_adc0.TCD_Count         = 0U;
    g_hdma_adc0.TCD_List          = NULL;
    g_hdma_adc0.TCD_Init          = NULL;
    g_hdma_adc0.Init.Direction    = DMA_PERIPH_TO_MEMORY;
    g_hdma_adc0.Init.Src_Address  = (uint32_t)(&pADC->ADC_DATA_0); /* 0x4001289C */
    g_hdma_adc0.Init.Dest_Address = (uint32_t)g_ws.adc_raw;
    g_hdma_adc0.Init.Data_Width   = DMA_DATA_WIDTH_4B;
    g_hdma_adc0.Init.Data_Size    = 1U;            /* Minor Loop = 4 bytes */
    g_hdma_adc0.Init.Repetition   = FFT_N;         /* Major Loop = 1024 */
    g_hdma_adc0.Init.Trans_Mode   = DMA_SINGLE_TRANSMISSION;

    if (LHL_DMA_Init(&g_hdma_adc0) != LHL_OK)
    {
        printf("[ERR] LHL_DMA_Init failed\r\n");
        while (1)
        {
        }
    }
    DMA_FixDirectRepetition(DMA_CHANNEL_0, FFT_N);

    /* Direct mode requires explicit LHL_DMA_ITConfig(..., ENABLE) */
    LHL_DMA_ITConfig(&g_hdma_adc0, DMA_IT_MAJOR, ENABLE);
    NVIC_SetPriority(DMA1_CH0_IRQn, 1U);
    NVIC_EnableIRQ(DMA1_CH0_IRQn);
}

/* Arm a clean single-shot 1024-sample DMA capture triggered by TIM1 @ 1024 Hz */
static uint8_t Start_ADC0_DMA_Capture(void)
{
    /* Stop trigger timer, reset counter, and flush any stale ADC data */
    LHL_TIM_Stop(pTIM1);
    LHL_TIM_SetCounter(pTIM1, 0U);
    if ((pADC->ADC_STATUS_0 & ADC_FLAG_RDY) != 0UL)
    {
        (void)LHL_ADC_GetData(ADC_0);
    }

    LHL_DMA_Stop(&g_hdma_adc0);
    if (LHL_DMA_Init(&g_hdma_adc0) != LHL_OK)
    {
        return 1U;
    }
    DMA_FixDirectRepetition(DMA_CHANNEL_0, FFT_N);
    LHL_DMA_ITConfig(&g_hdma_adc0, DMA_IT_MAJOR, ENABLE);

    sample_done_flag = 0U;
    LHL_DMA_Start(&g_hdma_adc0);
    LHL_TIM_Start(pTIM1);
    return 0U;
}

static uint8_t Wait_Capture_Done(uint32_t timeout_loops)
{
    while (sample_done_flag == 0U)
    {
        if (timeout_loops-- == 0UL)
        {
            return 1U;
        }
    }
    return 0U;
}

/*********************************End of File**********************************/
