/******************************************************************************
 * 版权所有：苏州领慧立芯科技有限公司
 * Copyright (c) 2020-2025 Suzhou Legendsemi Technology Co., Ltd.
 ******************************************************************************
 * All rights reserved. Distributed under MIT license.
 * The file is encoded in UTF-8 without signature.
 * @file    macl_fft.h
 * @brief   8 kB SRAM in-place union workspace, MACL Q15 inline primitives,
 *          and 1024-point radix-2 DIT fixed-point FFT / power spectrum API.
 ******************************************************************************/

#ifndef __MACL_FFT_H
#define __MACL_FFT_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "lh32m0xx_lhl.h"

/* FFT Configuration ---------------------------------------------------------*/
#define FFT_N                   1024U
#define FFT_HALF_N              (FFT_N / 2U)
#define FFT_LOG2_N              10U
#define FFT_SAMPLE_RATE_HZ      1024U
#define FFT_FREQ_RES_HZ         (FFT_SAMPLE_RATE_HZ / FFT_N) /* 1 Hz/bin */
#define FFT_MACL_QN_Q15         15U

/* MACL Q15 Operation Address Macros (following lh32m0g3x_mcal.h style) ------*/
/* Reuse official macros:
 *   MACL_A0 (0x40024000), MACL_A1 (0x40024004), MACL_B0 (0x40024008),
 *   MACL_B1 (0x4002400C), MACL_CFR (0x40024010), MACL_CLR (0x40024014),
 *   MACL_SIGN_CFG (0x0), MACL_FRA_CFG (0x800),
 *   MACL_MUL_A0A1 (0x20, Func=1), MACL_MULC_A0A1B0 (0x80, Func=4),
 *   MACL_SQU_A0 (0x300, Func=24), MACL_SQUC_A0 (0x380, Func=28).
 * Note: Never use obsolete ADDR_MACL_* (0x400234xx) or MACL_sfmula0a1().
 */
#ifndef MACL_OP_MULTA_FUNC
#define MACL_OP_MULTA_FUNC      (MACL_MUL_A0A1)       /* Func = 1  (0x020): a0*a1 / 2^15 -> {b1,b0} */
#endif
#ifndef MACL_OP_MACA_FUNC
#define MACL_OP_MACA_FUNC       (MACL_MULC_A0A1B0)    /* Func = 4  (0x080): a0*a1 / 2^15 + {b1,b0} -> {b1,b0} */
#endif
#ifndef MACL_OP_SQUA0_FUNC
#define MACL_OP_SQUA0_FUNC      (MACL_SQU_A0)         /* Func = 24 (0x300): a0*a0 / 2^15 -> {b1,b0} */
#endif
#ifndef MACL_OP_SQUCA0_FUNC
#define MACL_OP_SQUCA0_FUNC     (MACL_SQUC_A0)        /* Func = 28 (0x380): a0*a0 / 2^15 + {b1,b0} -> {b1,b0} */
#endif

#define MACL_ADDR_MULTA_Q15     (MACL_A1 | MACL_OP_MULTA_FUNC  | MACL_SIGN_CFG | MACL_FRA_CFG)
#define MACL_ADDR_MACA_Q15      (MACL_A1 | MACL_OP_MACA_FUNC   | MACL_SIGN_CFG | MACL_FRA_CFG)
#define MACL_ADDR_SQUA0_Q15     (MACL_A0 | MACL_OP_SQUA0_FUNC  | MACL_SIGN_CFG | MACL_FRA_CFG)
#define MACL_ADDR_SQUCA0_Q15    (MACL_A0 | MACL_OP_SQUCA0_FUNC | MACL_SIGN_CFG | MACL_FRA_CFG)

/* Clear A0/A1/B0/B1 and DRDYF/DZF/DMVF/ACVF flags */
#define MACL_CLR_ALL_MASK       (0x000F0F00UL)

/* 8 kB SRAM In-Place Reused Workspace (exactly 4096 bytes) ------------------*/
typedef union
{
    uint32_t adc_raw[FFT_N];          /* 4096 B: DMA CH0 raw 24-bit ADC0 samples */
    struct
    {
        int16_t re[FFT_N];            /* 2048 B: Q15 real part (offset 0..2047) */
        int16_t im[FFT_N];            /* 2048 B: Q15 imag part (offset 2048..4095) */
    } fft;
    uint32_t mag_sq[FFT_HALF_N];      /* 2048 B: |X[k]|^2 for k=0..511 (offset 0..2047) */
} FFT_Workspace_t;

/* MACL Q15 Single-Cycle Volatile Inline Primitives --------------------------*/
static inline void MACL_Q15_MultA(int32_t a0, int32_t a1)
{
    *(volatile uint32_t *)(MACL_A0) = (uint32_t)a0;
    *(volatile uint32_t *)(MACL_ADDR_MULTA_Q15) = (uint32_t)a1;
}

static inline void MACL_Q15_MacA(int32_t a0, int32_t a1)
{
    *(volatile uint32_t *)(MACL_A0) = (uint32_t)a0;
    *(volatile uint32_t *)(MACL_ADDR_MACA_Q15) = (uint32_t)a1;
}

static inline void MACL_Q15_SquA0(int32_t a0)
{
    *(volatile uint32_t *)(MACL_ADDR_SQUA0_Q15) = (uint32_t)a0;
}

static inline void MACL_Q15_SqucA0(int32_t a0)
{
    *(volatile uint32_t *)(MACL_ADDR_SQUCA0_Q15) = (uint32_t)a0;
}

static inline int32_t MACL_ReadB0_S32(void)
{
    return (int32_t)(*(volatile uint32_t *)(MACL_B0));
}

static inline uint32_t MACL_ReadB0_U32(void)
{
    return *(volatile uint32_t *)(MACL_B0);
}

static inline uint32_t MACL_ReadCFR(void)
{
    return *(volatile uint32_t *)(MACL_CFR);
}

static inline void MACL_ClearFlags(void)
{
    /* Clear A0/A1/B0/B1 and status flags; CFR.QN remains 15 */
    *(volatile uint32_t *)(MACL_CLR) = MACL_CLR_ALL_MASK;
}

/* Public Function Prototypes ------------------------------------------------*/
void     MACL_Q15_Init(void);
void     FFT_Preprocess_ADC24_To_Q15(FFT_Workspace_t *ws);
void     FFT_GenerateTestSine_Q15(FFT_Workspace_t *ws, uint16_t bin_k, int16_t amp_q15);
void     FFT_Radix2_Q15_SW(FFT_Workspace_t *ws);
void     FFT_Radix2_Q15_MACL(FFT_Workspace_t *ws);
void     FFT_PowerSpectrum_MACL_InPlace(FFT_Workspace_t *ws);
uint16_t FFT_FindPeakBin(const FFT_Workspace_t *ws, uint32_t *out_peak_val);

#ifdef __cplusplus
}
#endif

#endif /* __MACL_FFT_H */

/*********************************End of File**********************************/
