/******************************************************************************
 * 版权所有：苏州领慧立芯科技有限公司
 * Copyright (c) 2020-2025 Suzhou Legendsemi Technology Co., Ltd.
 ******************************************************************************
 * All rights reserved. Distributed under MIT license.
 * The file is encoded in UTF-8 without signature.
 * @file    macl_fft.h
 * @brief   8 kB SRAM in-place union workspace (4096 B), MACL Q31 volatile
 *          inline primitives, 1024-point Real Q31 FFT (via 512-pt complex
 *          radix-2 DIT + in-place unpack), in-place power spectrum, and
 *          13th-order Q31 sin(pi*x) Horner polynomial API.
 ******************************************************************************/

#ifndef __MACL_FFT_H
#define __MACL_FFT_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "lh32m0xx_lhl.h"

/* FFT & MACL Configuration --------------------------------------------------*/
#define FFT_N                   1024U
#define FFT_HALF_N              (FFT_N / 2U)        /* 512 */
#define FFT_QUARTER_N           (FFT_N / 4U)        /* 256 */
#define FFT_LOG2_HALF_N         9U
#define FFT_SAMPLE_RATE_HZ      1024U
#define FFT_FREQ_RES_HZ         (FFT_SAMPLE_RATE_HZ / FFT_N) /* 1 Hz/bin */

#define FFT_MACL_QN_Q31         31U
#define FFT_MACL_QN_SIN_SCALE   28U

#ifndef FFT_MACL_USE_RAMCODE
#define FFT_MACL_USE_RAMCODE    1U
#endif

#if (FFT_MACL_USE_RAMCODE != 0U)
#define FFT_RAMCODE             __attribute__((section("RAMCODE")))
#else
#define FFT_RAMCODE
#endif

/* MACL Q31 Operation Address Macros (reusing official lh32m0g3x_mcal.h) -----*/
/* Official base/offsets:
 *   MACL_A0 (0x40024000), MACL_A1 (0x40024004), MACL_B0 (0x40024008),
 *   MACL_B1 (0x4002400C), MACL_CFR (0x40024010), MACL_CLR (0x40024014),
 *   MACL_SIGN_CFG (0x0), MACL_FRA_CFG (0x800),
 *   MACL_MUL_A0A1 (0x20, Func=1), MACL_MULC_A0A1B0 (0x80, Func=4),
 *   MACL_SQU_A0 (0x300, Func=24), MACL_SQUC_A0 (0x380, Func=28).
 * Note: Never use obsolete ADDR_MACL_* (0x400234xx) or MACL_sfmula0a1().
 */
#define MACL_ADDR_MULTA_Q31     (MACL_A1 | MACL_MUL_A0A1    | MACL_SIGN_CFG | MACL_FRA_CFG) /* 0x40024824 */
#define MACL_ADDR_MACA_Q31      (MACL_A1 | MACL_MULC_A0A1B0 | MACL_SIGN_CFG | MACL_FRA_CFG) /* 0x40024884 (+0x60) */
#define MACL_ADDR_SQUA0_Q31     (MACL_A0 | MACL_SQU_A0      | MACL_SIGN_CFG | MACL_FRA_CFG) /* 0x40024B00 */
#define MACL_ADDR_SQUCA0_Q31    (MACL_A0 | MACL_SQUC_A0     | MACL_SIGN_CFG | MACL_FRA_CFG) /* 0x40024B80 */

/* Clear A0/A1/B0/B1 and DRDYF/DZF/DMVF/ACVF flags */
#define MACL_CLR_ALL_MASK       (0x000F0F00UL)

/* Q31 Complex / Twiddle Types -----------------------------------------------*/
typedef struct
{
    int32_t re;
    int32_t im;
} ComplexQ31_t;

typedef struct
{
    int32_t wr;
    int32_t wi;
} TwiddleQ31_t;

/* 8 kB SRAM In-Place Reused Workspace (exactly 4096 bytes) ------------------*/
typedef union
{
    uint32_t     adc_raw[FFT_N];      /* 4096 B: DMA CH0 raw 24-bit ADC0 samples */
    int32_t      real_q31[FFT_N];     /* 4096 B: Q31 real samples scaled to [-0.5, +0.5) */
    ComplexQ31_t c[FFT_HALF_N];       /* 4096 B: 512-pt interleaved complex z[m]=x[2m]+j*x[2m+1] */
    uint32_t     mag_sq[FFT_HALF_N];  /* 2048 B: |X[k]|^2 for k=0..511 (offset 0..2047) */
} FFT_Workspace_t;

typedef char fft_ws_size_chk[(sizeof(FFT_Workspace_t) == 4096U) ? 1 : -1];

/* MACL Q31 Volatile Inline Primitives ---------------------------------------*/
static inline void MACL_SetQN(uint32_t qn)
{
    volatile uint32_t * const cfr = (volatile uint32_t *)(MACL_CFR);
    uint32_t reg = *cfr;
    reg = (reg & (~MACL_CFS_QN_Msk)) | (qn & MACL_CFS_QN_Msk);
    *cfr = reg;
}

static inline void MACL_Q31_MultA(int32_t a0, int32_t a1)
{
    *(volatile uint32_t *)(MACL_A0) = (uint32_t)a0;
    *(volatile uint32_t *)(MACL_ADDR_MULTA_Q31) = (uint32_t)a1;
}

static inline void MACL_Q31_MacA(int32_t a0, int32_t a1)
{
    *(volatile uint32_t *)(MACL_A0) = (uint32_t)a0;
    *(volatile uint32_t *)(MACL_ADDR_MACA_Q31) = (uint32_t)a1;
}

static inline void MACL_Q31_SquA0(int32_t a0)
{
    *(volatile uint32_t *)(MACL_ADDR_SQUA0_Q31) = (uint32_t)a0;
}

static inline void MACL_Q31_SqucA0(int32_t a0)
{
    *(volatile uint32_t *)(MACL_ADDR_SQUCA0_Q31) = (uint32_t)a0;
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
    /* Clear A0/A1/B0/B1 and status flags; CFR.QN and IE/DRE bits remain intact */
    *(volatile uint32_t *)(MACL_CLR) = MACL_CLR_ALL_MASK;
}

/* Public Function Prototypes ------------------------------------------------*/
void     MACL_Q31_Init(void);
void     FFT_Preprocess_ADC24_To_Q31(FFT_Workspace_t *ws);
void     FFT_GenerateTestSine_Q31(FFT_Workspace_t *ws, uint16_t bin_k, int32_t amp_q31);
void     FFT_Real1024_Q31_SW(FFT_Workspace_t *ws);
void     FFT_Real1024_Q31_MACL(FFT_Workspace_t *ws);
void     FFT_PowerSpectrum_Q31_SW_InPlace(FFT_Workspace_t *ws);
void     FFT_PowerSpectrum_Q31_MACL_InPlace(FFT_Workspace_t *ws);
int32_t  SW_Sin_Q31(int32_t x);
int32_t  MACL_Sin_Q31(int32_t x);
uint16_t FFT_FindPeakBin(const FFT_Workspace_t *ws, uint32_t *out_peak_val);

#ifdef __cplusplus
}
#endif

#endif /* __MACL_FFT_H */

/*********************************End of File**********************************/
