<#
.SYNOPSIS
    Static checker for Legendsemi LH32M0G3x (LHL_FW_LH32M0_V4.0.0) projects.
.DESCRIPTION
    Scans C/H source files (after stripping comments while preserving line numbers)
    and Keil .uvprojx configuration for known SDK errata, unimplemented symbols,
    spelling traps, chip-level rules (IWDG/DeepSleep/SysTick/BOM), and missing
    driver/library links in .uvprojx.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true, Position = 0)]
    [string]$ProjectDir,

    [switch]$Strict
)

$ErrorActionPreference = 'Stop'

if (-not (Test-Path $ProjectDir -PathType Container)) {
    Write-Error "Project directory not found: $ProjectDir"
    exit 2
}

$resolvedDir = (Resolve-Path $ProjectDir).Path
$script:Findings = New-Object System.Collections.Generic.List[object]

function Add-Finding {
    param(
        [ValidateSet('ERROR', 'WARNING')]
        [string]$Severity,
        [string]$RuleId,
        [string]$File,
        [int]$Line,
        [string]$Message,
        [string]$Fix
    )
    $script:Findings.Add([PSCustomObject]@{
        Severity = $Severity
        RuleId   = $RuleId
        File     = $File
        Line     = $Line
        Message  = $Message
        Fix      = $Fix
    })
}

function Remove-CCommentsPreserveLines {
    param([string]$Text)

    $sb = New-Object System.Text.StringBuilder($Text.Length)
    $len = $Text.Length
    $i = 0
    $inBlock = $false
    $inLine = $false
    $inStr = $false
    $inChar = $false

    while ($i -lt $len) {
        $ch = $Text[$i]
        $next = if ($i + 1 -lt $len) { $Text[$i + 1] } else { [char]0 }

        if ($inBlock) {
            if ($ch -eq '*' -and $next -eq '/') {
                [void]$sb.Append('  ')
                $inBlock = $false
                $i += 2
                continue
            }
            if ($ch -eq "`r" -or $ch -eq "`n") {
                [void]$sb.Append($ch)
            } else {
                [void]$sb.Append(' ')
            }
            $i++
            continue
        }

        if ($inLine) {
            if ($ch -eq "`r" -or $ch -eq "`n") {
                [void]$sb.Append($ch)
                $inLine = $false
            } else {
                [void]$sb.Append(' ')
            }
            $i++
            continue
        }

        if ($inStr) {
            [void]$sb.Append($ch)
            if ($ch -eq '\' -and $i + 1 -lt $len) {
                [void]$sb.Append($next)
                $i += 2
                continue
            }
            if ($ch -eq '"') {
                $inStr = $false
            }
            $i++
            continue
        }

        if ($inChar) {
            [void]$sb.Append($ch)
            if ($ch -eq '\' -and $i + 1 -lt $len) {
                [void]$sb.Append($next)
                $i += 2
                continue
            }
            if ($ch -eq "'") {
                $inChar = $false
            }
            $i++
            continue
        }

        if ($ch -eq '/' -and $next -eq '*') {
            [void]$sb.Append('  ')
            $inBlock = $true
            $i += 2
            continue
        }

        if ($ch -eq '/' -and $next -eq '/') {
            [void]$sb.Append('  ')
            $inLine = $true
            $i += 2
            continue
        }

        if ($ch -eq '"') {
            [void]$sb.Append($ch)
            $inStr = $true
            $i++
            continue
        }

        if ($ch -eq "'") {
            [void]$sb.Append($ch)
            $inChar = $true
            $i++
            continue
        }

        [void]$sb.Append($ch)
        $i++
    }

    return $sb.ToString()
}

function Get-LineNumberAtIndex {
    param([string]$Text, [int]$Index)
    if ($Index -le 0) { return 1 }
    $prefix = $Text.Substring(0, $Index)
    return ([regex]::Matches($prefix, "`n").Count + 1)
}

function Test-PatternInCode {
    param(
        [string]$StrippedText,
        [string]$Pattern,
        [string]$Severity,
        [string]$RuleId,
        [string]$RelPath,
        [string]$Message,
        [string]$Fix
    )
    $matches = [regex]::Matches($StrippedText, $Pattern)
    foreach ($m in $matches) {
        $line = Get-LineNumberAtIndex -Text $StrippedText -Index $m.Index
        Add-Finding -Severity $Severity -RuleId $RuleId -File $RelPath -Line $line -Message $Message -Fix $Fix
    }
}

# Collect source files (exclude Keil/IAR build artifact directories and copied vendor LHL headers)
$sourceFiles = Get-ChildItem -Path $resolvedDir -Recurse -File -Include '*.c', '*.h' | Where-Object {
    $_.FullName -notmatch '[\\/](Objects|Listings|Debug|Release|Output|settings)[\\/]' -and
    $_.Name -notmatch '^(lh32m0g3x_|sdk_mio_common|qfplib-m0-full|core_cm0plus)'
}

if ($sourceFiles.Count -eq 0) {
    Write-Error "No .c or .h files found under $resolvedDir"
    exit 2
}

$patternRules = @(
    # Unimplemented / commented-out symbols in LHL V4.0.0
    @{ Sev = 'ERROR'; Id = 'UNIMPL-UART-FLUSH'; Pat = '\bLHL_UART_FlushData\s*\('; Msg = 'LHL_UART_FlushData() is declared in .h but commented out in .c (linker error).'; Fix = 'Drain RX with: while (pUARTx->LSR & UART_FLAG_DR) { (void)LHL_UART_ReadData(pUARTx); }' },
    @{ Sev = 'ERROR'; Id = 'UNIMPL-ADC-MV'; Pat = '\bLHL_ADC_GetmVoltage\s*\('; Msg = 'LHL_ADC_GetmVoltage() is not implemented in .c.'; Fix = 'Use LHL_ADC_GetVoltage() (Reference in V returns V, in mV returns mV; do not share Reference with LHL_ADC_GetTemperature() which requires mV).' },
    @{ Sev = 'ERROR'; Id = 'UNIMPL-ADC-SEQ0'; Pat = '\bLHL_ADC_ChannelSequencer0Init\s*\('; Msg = 'LHL_ADC_ChannelSequencer0Init() is deprecated/unimplemented.'; Fix = 'Use LHL_ADC_SingleChannelSequencerInit() or DualChannelSequencerInit().' },
    @{ Sev = 'ERROR'; Id = 'UNIMPL-DMA-SGA'; Pat = '\bLHL_DMA_SGAInit\s*\('; Msg = 'LHL_DMA_SGAInit() is commented out in .c (linker error).'; Fix = 'Use LHL_DMA_Init() with Mode = DMA_SCATTER_GATHER_MODE.' },
    @{ Sev = 'ERROR'; Id = 'UNIMPL-SPI-TXRX'; Pat = '\bLHL_SPI_(Transmit|Receive)\s*\('; Msg = 'LHL_SPI_Transmit()/Receive() are unimplemented in .c (linker error).'; Fix = 'Use LHL_SPI_TransmitReceive() or SPI_FLAG_TXE/RXNE polling.' },
    @{ Sev = 'ERROR'; Id = 'UNIMPL-I2C-CFG'; Pat = '\bLHL_I2C_Config\s*\('; Msg = 'LHL_I2C_Config() is unimplemented in .c (linker error).'; Fix = 'Use LHL_I2C_Init(I2C_HandleTypeDef*).' },
    @{ Sev = 'ERROR'; Id = 'UNIMPL-LPTIM-PWM'; Pat = '\bLHL_LPTIM_PWM_Init\s*\('; Msg = 'LHL_LPTIM_PWM_Init() is unimplemented in .c (linker error).'; Fix = 'Use LHL_LPTIM_Init() + LHL_LPTIM_PWM_Start().' },
    @{ Sev = 'ERROR'; Id = 'UNIMPL-LPTIM-STM32'; Pat = '\bLPTIM_(OC_ConfigTypeDef|IC_ConfigTypeDef|FLAG_|IT_|DMA_|TRIGSOURCE_)\w*\b'; Msg = 'Leftover STM32 LPTIM symbols do not match LH32M0G3x CSR/PSR/CMR/ARR registers.'; Fix = 'Use pLPTIMx->CSR/CMR/ARR and LHL_LPTIM_* APIs (see docs/20_LH32M0G_LPTIM.md).' },
    @{ Sev = 'ERROR'; Id = 'UNIMPL-RCC-DEINIT'; Pat = '\b(LHL_RCC_DeInit|RCC_BackupResetCmd)\s*\('; Msg = 'LHL_RCC_DeInit()/RCC_BackupResetCmd() are unimplemented in .c.'; Fix = 'Remove call or use documented RCC reset registers.' },
    @{ Sev = 'ERROR'; Id = 'UNIMPL-IWDG-FLAG'; Pat = '\bIWDG_GetFlagStatus\s*\('; Msg = 'IWDG_GetFlagStatus() is commented out/unimplemented.'; Fix = 'Check pIWDG->SR & (IWDG_SR_PVU_Msk | IWDG_SR_RVU_Msk) directly.' },
    @{ Sev = 'ERROR'; Id = 'UNIMPL-BTIM-CNT'; Pat = '\bLHL_BTIM_GetCounter\s*\('; Msg = 'LHL_BTIM_GetCounter() is commented out/unimplemented.'; Fix = 'Read pBTIM->CVAL_0 or pBTIM->CVAL_1 directly.' },
    @{ Sev = 'ERROR'; Id = 'UNIMPL-TIM-LEGACY'; Pat = '\b(LHL_TIM_IC_Start|LHL_TIM_OC_Start|TIM_PWMIConfig|TIM_EncoderInterfaceConfig|TIM_ETRClockMode[12]Config)\s*\('; Msg = 'Deprecated/unimplemented TIM function.'; Fix = 'Use LHL_TIM_IC_Init/OC_Init/SMInit + LHL_TIM_Start().' },
    @{ Sev = 'ERROR'; Id = 'UNIMPL-TIM-EXT2'; Pat = '\bTIM_SLAVEMODE_EXTERNAL2\b'; Msg = 'TIM_SLAVEMODE_EXTERNAL2 is commented out in header.'; Fix = 'Use TIM_SLAVEMODE_EXTERNAL1 or supported slave modes.' },
    @{ Sev = 'ERROR'; Id = 'UNIMPL-PWR-SPEC'; Pat = '\bPWR_MODE_SPECIAL\b'; Msg = 'PWR_MODE_SPECIAL is deprecated and removed in V4.0.0.'; Fix = 'Use PWR_MODE_SLEEP / DEEP_SLEEP_1 / DEEP_SLEEP_2 / SNOOZE / SHUTDOWN.' },
    @{ Sev = 'ERROR'; Id = 'UNIMPL-MIO-FLEXIO'; Pat = '\b(MIO_SetShifterConfig|MIO_SetTimerConfig|MIO_GetShifterBufferAddress|MIO_RegisterHandleIRQ|MIO_UnregisterHandleIRQ|MIO_SetPinConfig)\s*\('; Msg = 'Old FlexIO-style MIO_* API is unimplemented in .c (linker error).'; Fix = 'Use LHL_MIO_* APIs or MIO->... registers.' },
    @{ Sev = 'ERROR'; Id = 'UNIMPL-SDK-COMMON'; Pat = '\b(SDK_Malloc|SDK_Free|SDK_DelayAtLeastUs)\s*\('; Msg = 'sdk_mio_common.h helper has no .c implementation.'; Fix = 'Use LHL_Delay_uS() instead of SDK_DelayAtLeastUs().' },
    @{ Sev = 'ERROR'; Id = 'UNIMPL-OWI-FUNC'; Pat = '\bLHL_OWI_\w+\s*\('; Msg = 'No LHL_OWI_* functions exist (lh32m0g3x_owi.c is absent).'; Fix = 'Use GPIO open-drain bit-banging for 1-Wire sensors or pOWI registers.' },
    @{ Sev = 'ERROR'; Id = 'UNIMPL-GPIO-SPEED'; Pat = '\bGPIO_Speed_(2|25|50|100)MHz\b'; Msg = 'GPIO_Speed_* legacy macros (gpio.h:44-47) expand to undefined GPIO_*_Speed symbols and fail compilation.'; Fix = 'Use GPIO_InitTypeDef.Current = GPIO_CURRENT_2mA/4mA/8mA/16mA.' },
    @{ Sev = 'WARNING'; Id = 'UNIMPL-GPIO-PIN'; Pat = '\bGPIO_PIN_([89]|1[0-5]|All)\b'; Msg = 'GPIO_PIN_8~15/All are defined in gpio.h:108-116, but LH32M0G3x ports have no physical pins 8~15 and LHL_GPIO_Init() shifts pinpos*4 >= 32 (UB).'; Fix = 'Use GPIO_PIN_0 ~ GPIO_PIN_7.' },

    # Fatal / Severe SDK Bugs
    @{ Sev = 'ERROR'; Id = 'BUG-FLASH-PROG'; Pat = '\bLHL_FLASH_Program\s*\('; Msg = 'LHL_FLASH_Program() clears PROGRAM_EN and re-enables IRQs inside wait loop (fails for Size > 1).'; Fix = 'Use FLASH_ProgramWords_Safe() wrapping LHL_FLASH_ProgramWord() (see docs/27_LH32M0G_FLASH.md).' },
    @{ Sev = 'ERROR'; Id = 'BUG-FLASH-CACHE-EN'; Pat = 'pFLASH->CTRL\s*&=\s*~?\s*FLASH_CTRL_CACHE_EN_Msk'; Msg = 'Clearing pFLASH->CTRL.CACHE_EN (enabling 128 B Flash cache) causes instruction runaway/jump-to-reset at 32 MHz XIP on LH32M0G3x.'; Fix = 'Remove CACHE_EN clearing and keep reset default (1 = disabled); place hot ISRs/functions in SRAM RAMCODE/.ramfunc instead.' },
    @{ Sev = 'ERROR'; Id = 'BUG-ADC-GETPEND'; Pat = '\bLHL_ADC_GetPending\s*\('; Msg = 'LHL_ADC_GetPending() unconditionally returns SET for RDY and uses wrong mask for ERR.'; Fix = 'Check (pADC->ADC_STATUS_0 & ADC_FLAG_RDY) or ADC_STATUS_1 directly.' },
    @{ Sev = 'ERROR'; Id = 'BUG-DMA-ITDIS'; Pat = '\bLHL_DMA_ITConfig\s*\([^;\)]*,\s*DISABLE\s*\)'; Msg = 'LHL_DMA_ITConfig(..., DISABLE) misses ~ and clears other CSR control bits.'; Fix = 'Use NVIC_DisableIRQ() or reg->DMA_DESN_CSR &= ~DMA_IT.' },
    @{ Sev = 'ERROR'; Id = 'BUG-TIM-TRIG'; Pat = '\bLHL_TIM_SetInputTrigger\s*\('; Msg = 'LHL_TIM_SetInputTrigger() misses TS bit shift and corrupts SMS bits.'; Fix = 'Use LHL_TIM_SMInit().' },
    @{ Sev = 'ERROR'; Id = 'BUG-BTIM-STOP'; Pat = '\bLHL_BTIM_Stop\s*\(\s*BTIMER\s*\)'; Msg = 'LHL_BTIM_Stop(BTIMER) uses %= instead of &= and cannot stop BTIMER_1.'; Fix = 'Call LHL_BTIM_Stop(BTIMER_0); LHL_BTIM_Stop(BTIMER_1); separately.' },
    @{ Sev = 'ERROR'; Id = 'BUG-BTIM-PEND'; Pat = '\bLHL_BTIM_GetPending\s*\(\s*BTIMER\s*\)'; Msg = 'LHL_BTIM_GetPending(BTIMER) reads TFLG_0 instead of TFLG_1.'; Fix = 'Pass BTIMER_1 in chained-mode ISR.' },
    @{ Sev = 'ERROR'; Id = 'BUG-PMIO-PTR'; Pat = '\bpMIO\b'; Msg = 'pMIO in lh32m0g3x.h casts to deleted MIO_TypeDef and fails compilation.'; Fix = 'Use MIO (defined in lh32m0g3x_mio.h).' },
    @{ Sev = 'ERROR'; Id = 'BUG-SPI-ITOR'; Pat = '\bLHL_SPI_ITConfig\s*\([^;\)]*\|'; Msg = 'LHL_SPI_ITConfig() decodes a single encoded byte (itpos = SPI_IT >> 4); bitwise OR loses RXNE/other flags.'; Fix = 'Call LHL_SPI_ITConfig() separately for each SPI_IT_* source.' },
    @{ Sev = 'ERROR'; Id = 'BUG-RCC-CAL32M'; Pat = '\bLHL_RCC_CalibrateHSI\s*\([^;\)]*32000000'; Msg = 'LHL_RCC_CalibrateHSI(..., 32000000) overflows uint32 multiplication.'; Fix = 'Calibrate at 16 MHz (HSI/2) or scale both arguments to <= 16000000.' },
    @{ Sev = 'ERROR'; Id = 'BUG-MACL-ADDR'; Pat = '\bADDR_MACL_\w+\b'; Msg = 'ADDR_MACL_* (0x400234xx) at end of lh32m0g3x.h is wrong/obsolete.'; Fix = 'Use pMACL / MACL_BASE (0x40024000).' },
    @{ Sev = 'ERROR'; Id = 'BUG-GPIO-INTSEL'; Pat = '\bpGPIO[0-4]\s*->\s*INT_SEL\b'; Msg = 'GPIO_TypeDef.INT_SEL has wrong offset 0x3C (manual is 0x13C).'; Fix = 'Use pINT_SEL->INT_SEL (INT_SEL_ADDR = 0x4001093C) instead.' },
    @{ Sev = 'WARNING'; Id = 'BUG-GPIO-SMT-RESET'; Pat = '\bGPIO_SMT_RESET\b'; Msg = 'GPIO_SMT_RESET is 0 in lh32m0g3x.h (manual reset value is 0xFF); writing it disables all 8 Schmitt triggers.'; Fix = 'Use 0xFFU when resetting pGPIOx->SMT.' },
    @{ Sev = 'WARNING'; Id = 'BUG-DMA-COPYTCD'; Pat = '\bLHL_DMA_CopyTCD\s*\('; Msg = 'LHL_DMA_CopyTCD() writes CSR before BITER; unsafe with Auto_Start / Scatter-Gather.'; Fix = 'Write BITER before CSR (with START last), or avoid SG + Auto_Start.' },
    @{ Sev = 'WARNING'; Id = 'BUG-RCC-FREQ'; Pat = '\bLHL_RCC_Get(SystemClock|Clocks)Freq\s*\('; Msg = 'LHL_RCC_GetSystemClockFreq/GetClocksFreq miss >> RCC_CFGR_SWS_Pos for HSE/LSI/LSE.'; Fix = 'Use SystemCoreClockUpdate() + LHL_RCC_GetHCLKFreq()/GetPCLK1Freq()/GetPCLK2Freq().' },
    @{ Sev = 'WARNING'; Id = 'BUG-MCAL-DEMO'; Pat = '\bMACL_[su][if]mula0a1\s*\('; Msg = 'SDK MACL_*mul* functions do not enable MCALEN clock, lack volatile, and only printf.'; Fix = 'Use register wrapper in docs/30_LH32M0G_MCAL.md.' },

    # Spelling traps & cross-SDK pollution
    @{ Sev = 'ERROR'; Id = 'SPELL-QSPI-IRQ'; Pat = '\bvoid\s+QSPI_IRQHandler\s*\('; Msg = 'Keil startup_lh32m0g3x.s defines QSPI_IRQHandlern (with trailing n).'; Fix = 'Rename ISR to QSPI_IRQHandlern (for Keil toolchain).' },
    @{ Sev = 'ERROR'; Id = 'SPELL-DMA23-IRQ'; Pat = '\bvoid\s+DMA1_CH2_CH3_IRQHandler\s*\('; Msg = 'Startup vector name is DMA1_CH2_3_IRQHandler (not CH2_CH3).'; Fix = 'Rename ISR to DMA1_CH2_3_IRQHandler and check pDMA_CONTROL->DMA_INT.' },
    @{ Sev = 'ERROR'; Id = 'SPELL-XLINK-INV'; Pat = '\bLHL_XLINK_InvertSignal\b'; Msg = 'SDK symbol is misspelled LHL_XLINK_InvertSingal.'; Fix = 'Use LHL_XLINK_InvertSingal().' },
    @{ Sev = 'ERROR'; Id = 'SPELL-XLINK-LPT0'; Pat = '\bXLINK0_INPUT_LPTIM0_INT\b'; Msg = 'XLINK0_INPUT_LPTIM0_INT does not exist in V4.0.0.'; Fix = 'Use XLINK0_INPUT_LPTIM1_INT or XLINK0_INPUT_LPTIM2_INT.' },
    @{ Sev = 'ERROR'; Id = 'SPELL-CROSSBAR'; Pat = '\bRCC_APB2(ENR|RSTR)_CROSSBAR(EN|RST)_Msk\b'; Msg = 'SDK header spells it CORSSBAR (not CROSSBAR).'; Fix = 'Use RCC_APB2ENR_CORSSBAREN_Msk / CORSSBARRST_Msk.' },
    @{ Sev = 'ERROR'; Id = 'SPELL-DMA-FIFO'; Pat = '\bDMA_MEMORY_TO_FIFO\b'; Msg = 'SDK enum is misspelled DMA_MEMROY_TO_FIFO (and acts like M2M).'; Fix = 'Use DMA_MEMORY_TO_PERIPH for peripheral TX.' },
    @{ Sev = 'ERROR'; Id = 'SPELL-LPTIM-PULSE'; Pat = '\bLPTIM_MODE_PULSE_COUNTER\b'; Msg = 'SDK enum is misspelled LPTIM_MODE_PLUSE_COUNTER.'; Fix = 'Use LPTIM_MODE_PLUSE_COUNTER.' },
    @{ Sev = 'ERROR'; Id = 'SPELL-FLASH-VER'; Pat = '\bFLASH_FLAG_VERIFYERROR\b'; Msg = 'SDK enum is misspelled FALSH_FLAG_VERIFYERROR.'; Fix = 'Use FALSH_FLAG_VERIFYERROR.' },
    @{ Sev = 'ERROR'; Id = 'SPELL-IWDG-CASE'; Pat = '\bIWDG_Prescaler_\d+\b'; Msg = 'V4.0.0 uses uppercase IWDG_PRESCALER_*.'; Fix = 'Use IWDG_PRESCALER_*.' },
    @{ Sev = 'ERROR'; Id = 'POLLUTE-STM32'; Pat = '\bHAL_(GPIO|UART|ADC|DAC|TIM|SPI|I2C|DMA|RCC|PWR|RTC|FLASH)_\w+\b'; Msg = 'STM32 HAL symbol detected in LH32M0G3x project.'; Fix = 'Replace with LHL_* APIs.' },
    @{ Sev = 'WARNING'; Id = 'MACRO-PRINTF'; Pat = '#\s*define\s+USE_LHL_PRINTF\b'; Msg = 'lh32m0g3x_lhl.c checks LHL_UART_PRINTF (not USE_LHL_PRINTF).'; Fix = 'Use #define LHL_UART_PRINTF pUART0 (or pUART1) with MicroLIB enabled.' }
)

$projectCodeMap = @{}
$allStrippedText = New-Object System.Text.StringBuilder

foreach ($file in $sourceFiles) {
    $rel = $file.FullName.Substring($resolvedDir.Length).TrimStart('\', '/')
    $bytes = [System.IO.File]::ReadAllBytes($file.FullName)
    if ($bytes.Length -ge 3 -and $bytes[0] -eq 0xEF -and $bytes[1] -eq 0xBB -and $bytes[2] -eq 0xBF) {
        Add-Finding -Severity 'WARNING' -RuleId 'ENC-UTF8-BOM' -File $rel -Line 1 -Message 'File has UTF-8 BOM; SDK convention is UTF-8 without BOM.' -Fix 'Save file as UTF-8 without BOM.'
    }

    $raw = [System.IO.File]::ReadAllText($file.FullName, [System.Text.Encoding]::UTF8)
    $stripped = Remove-CCommentsPreserveLines -Text $raw
    $projectCodeMap[$rel] = $stripped
    [void]$allStrippedText.AppendLine($stripped)

    foreach ($rule in $patternRules) {
        Test-PatternInCode -StrippedText $stripped -Pattern $rule.Pat -Severity $rule.Sev -RuleId $rule.Id -RelPath $rel -Message $rule.Msg -Fix $rule.Fix
    }

    # Contextual per-file checks
    if ($stripped -match '\bLHL_TIM_OC_Init\s*\([^;\)]*TIM_CHANNEL_2' -and $stripped -notmatch '\bLHL_TIM_OC_SetCompare\s*\([^;\)]*TIM_CHANNEL_2') {
        $m = [regex]::Match($stripped, '\bLHL_TIM_OC_Init\s*\([^;\)]*TIM_CHANNEL_2')
        $line = Get-LineNumberAtIndex -Text $stripped -Index $m.Index
        Add-Finding -Severity 'WARNING' -RuleId 'BUG-TIM-OC-CH2' -File $rel -Line $line -Message 'LHL_TIM_OC_Init(TIM_CHANNEL_2) writes CCR1 instead of CCR2 in SDK.' -Fix 'Call LHL_TIM_OC_SetCompare(TIMx, TIM_CHANNEL_2, pulse) after LHL_TIM_OC_Init().'
    }

    if ($stripped -match '\bLHL_XLINK_Init\b' -and $stripped -match '\bXLINK0_OUTPUT_LPTIM2_CL\b') {
        $m = [regex]::Match($stripped, '\bXLINK0_OUTPUT_LPTIM2_CL\b')
        $line = Get-LineNumberAtIndex -Text $stripped -Index $m.Index
        Add-Finding -Severity 'ERROR' -RuleId 'BUG-XLINK-LPT2' -File $rel -Line $line -Message 'LHL_XLINK_Init() truncates XLINK0_OUTPUT_LPTIM2_CL (0x0010 & 0x0F -> 0x00) and overwrites ED0.' -Fix 'Write pCROSSLINK->CROSS_LINK0_SEL4 directly with ((uint32_t)input & 0x1FU) (see docs/26_LH32M0G_XLINK.md).'
    }

    # DMA Direct Mode Repetition bits [10:9] cleared by SDK lh32m0g3x_dma.c:226-227
    if ($stripped -match 'DMA_DIRECT_MODE') {
        $repMatches = [regex]::Matches($stripped, '\.Repetition\s*=\s*([0-9]+|0x[0-9a-fA-F]+)\s*[UuLl]*\s*;')
        foreach ($rm in $repMatches) {
            $repVal = [System.Convert]::ToInt64($rm.Groups[1].Value, $(if ($rm.Groups[1].Value -match '^0x') { 16 } else { 10 }))
            if (($repVal -band 0x600) -ne 0 -and $stripped -notmatch 'DMA_DESN_BITER_ELINKYES') {
                $line = Get-LineNumberAtIndex -Text $stripped -Index $rm.Index
                Add-Finding -Severity 'WARNING' -RuleId 'BUG-DMA-DIRECT-REP' -File $rel -Line $line -Message "DMA Direct Mode Repetition=$($rm.Groups[1].Value) sets bits [10:9], which lh32m0g3x_dma.c:226-227 silently clears (~0x8600), causing NCE error (CITER=0)." -Fix 'Restore 15-bit DESn->DMA_DESN_BITER_ELINKYES and DMA_DESN_CITER_ELINKYES after LHL_DMA_Init() and clear pDMA_CONTROL->DMA_CERR.'
            }
        }
    }

    # ADC Reference value check (< 50 suggests Volts like 2.5f instead of mV 2500.0f)
    $refMatches = [regex]::Matches($stripped, '\b\w+\.Reference\s*=\s*([0-9]+(?:\.[0-9]+)?)\s*f?\s*;')
    foreach ($rm in $refMatches) {
        $val = [double]$rm.Groups[1].Value
        if ($val -gt 0 -and $val -lt 50) {
            $line = Get-LineNumberAtIndex -Text $stripped -Index $rm.Index
            $usesTemp = ($stripped -match '\bLHL_ADC_GetTemperature\b' -or $stripped -match '\bADC1_AINP_TEMPP\b')
            if ($usesTemp) {
                Add-Finding -Severity 'ERROR' -RuleId 'BUG-ADC-REF-UNIT' -File $rel -Line $line -Message "ADC Reference=$($rm.Groups[1].Value) looks like Volts; LHL_ADC_GetTemperature() requires Reference in mV (e.g. 2500.0f)." -Fix 'Use 2500.0f (mV) for LHL_ADC_GetTemperature(); do not share Reference with LHL_ADC_GetVoltage() if it expects V.'
            } else {
                Add-Finding -Severity 'WARNING' -RuleId 'BUG-ADC-REF-UNIT' -File $rel -Line $line -Message "ADC Reference=$($rm.Groups[1].Value) is in Volts (LHL_ADC_GetVoltage() returns V; official ADC_Single_Polling passes mV to get mV; LHL_ADC_GetTemperature() requires mV - verify unit consistency and never share across GetVoltage/GetTemperature)." -Fix 'Confirm expected unit: V for LHL_ADC_GetVoltage() in Volts, mV for LHL_ADC_GetTemperature() or mV output, or Rref in Ohms for ratiometric RTD.'
            }
        }
    }
}

$allCode = $allStrippedText.ToString()

# Project-wide checks
if ($allCode -match '\bLHL_EEPROM_Init\s*\(' -and $allCode -notmatch '\bEEPROM_PAGE_VALID\b') {
    foreach ($kv in $projectCodeMap.GetEnumerator()) {
        $m = [regex]::Match($kv.Value, '\bLHL_EEPROM_Init\s*\(')
        if ($m.Success) {
            $line = Get-LineNumberAtIndex -Text $kv.Value -Index $m.Index
            Add-Finding -Severity 'ERROR' -RuleId 'BUG-EEPROM-INIT' -File $kv.Key -Line $line -Message 'Bare LHL_EEPROM_Init() without pre-formatting check causes HardFault on blank Flash.' -Fix 'Wrap with EEPROM_SafeInit() checking EEPROM_PAGE_VALID (see docs/28_LH32M0G_EEPROM.md).'
        }
    }
}

$mainFiles = $projectCodeMap.Keys | Where-Object { $_ -match '(^|[\\/])main\.c$' }
foreach ($mf in $mainFiles) {
    $mc = $projectCodeMap[$mf]
    if ($mc -notmatch '\bLHL_IWDG_(Stop|Start|Reload|SetReload)\s*\(') {
        Add-Finding -Severity 'ERROR' -RuleId 'RULE-IWDG' -File $mf -Line 1 -Message 'IWDG is enabled at power-on (~20s reset), but main.c has no LHL_IWDG_Stop/Start/Reload call.' -Fix 'Call LHL_IWDG_Stop() (or configure IWDG + periodic Reload) as the first step in main().'
    }
    if (($allCode -match '\bPWR_MODE_(DEEP_SLEEP_1|DEEP_SLEEP_2|SNOOZE|SHUTDOWN)\b') -and ($mc -notmatch '\bLHL_Delay_uS\s*\(')) {
        Add-Finding -Severity 'WARNING' -RuleId 'RULE-PWR-DELAY' -File $mf -Line 1 -Message 'Low-power mode detected without startup LHL_Delay_uS() guard in main.c.' -Fix 'Add LHL_Delay_uS(1000000) before sleep entry to avoid locking out SWD.'
    }
}

if (($allCode -match '\bLHL_Delay\s*\(') -and ($allCode -notmatch '\bLHL_SysTick_Init\s*\(')) {
    Add-Finding -Severity 'WARNING' -RuleId 'RULE-SYSTICK' -File '(project)' -Line 0 -Message 'LHL_Delay() is called without LHL_SysTick_Init() in project sources (risk of infinite loop).' -Fix 'Call LHL_SysTick_Init(LHL_TICK_PRIO_LOWEST) and ensure SysTick_Handler calls LHL_IncTick().'
}

if (($allCode -match '\bLHL_DAC_Init\s*\(') -and ($allCode -notmatch '\bLHL_DAC_Start\s*\(') -and ($allCode -notmatch '\bDAC_CTRL_DAC_EN_Msk\b')) {
    Add-Finding -Severity 'WARNING' -RuleId 'BUG-DAC-NO-START' -File '(project)' -Line 0 -Message 'LHL_DAC_Init() does not set DAC_EN; call LHL_DAC_Start() to output.' -Fix 'Call LHL_DAC_Start() after LHL_DAC_Init().'
}

# .uvprojx consistency checks
$uvprojxFiles = Get-ChildItem -Path $resolvedDir -Recurse -File -Filter '*.uvprojx'
foreach ($uv in $uvprojxFiles) {
    $uvRel = $uv.FullName.Substring($resolvedDir.Length).TrimStart('\', '/')
    $uvText = [System.IO.File]::ReadAllText($uv.FullName, [System.Text.Encoding]::UTF8)

    if (($allCode -match '\bLHL_MIO_\w+\s*\(' -or $allCode -match '\bMIO->') -and ($uvText -notmatch 'lh32m0g3x_mio\.c')) {
        Add-Finding -Severity 'ERROR' -RuleId 'UVPROJX-MIO' -File $uvRel -Line 0 -Message 'Code uses MIO, but .uvprojx does not include lh32m0g3x_mio.c.' -Fix 'Add Drivers\LHL\LH32M0G3x\lib\lh32m0g3x_mio.c (using the project relative path) to the lhl group.'
    }
    if (($allCode -match '\bLHL_XLINK_\w+\s*\(') -and ($uvText -notmatch 'lh32m0g3x_xlink\.c')) {
        Add-Finding -Severity 'ERROR' -RuleId 'UVPROJX-XLINK' -File $uvRel -Line 0 -Message 'Code uses LHL_XLINK_*, but .uvprojx does not include lh32m0g3x_xlink.c.' -Fix 'Add Drivers\LHL\LH32M0G3x\lib\lh32m0g3x_xlink.c (using the project relative path) to the lhl group.'
    }
    if (($allCode -match 'qfplib-m0-full\.h') -and ($uvText -notmatch 'qfplib-m0-full\.a')) {
        Add-Finding -Severity 'ERROR' -RuleId 'UVPROJX-QFPLIB' -File $uvRel -Line 0 -Message 'Code includes qfplib-m0-full.h, but .uvprojx does not link qfplib-m0-full.a.' -Fix 'Add Drivers\LHL\LH32M0G3x\lib\qfplib-m0-full.a (FileType=4, using the project relative path) to the project.'
    }
    if (($allCode -match '#\s*define\s+LHL_UART_PRINTF\b') -and ($uvText -match '<useUlib>0</useUlib>')) {
        Add-Finding -Severity 'WARNING' -RuleId 'UVPROJX-MICROLIB' -File $uvRel -Line 0 -Message 'LHL_UART_PRINTF is defined while Keil Use MicroLIB is disabled (<useUlib>0</useUlib>).' -Fix 'Enable Use MicroLIB in Keil Target options.'
    }
}

$errors = @($script:Findings | Where-Object { $_.Severity -eq 'ERROR' })
$warnings = @($script:Findings | Where-Object { $_.Severity -eq 'WARNING' })

Write-Host "=== LH32M0G3x Static Check: $resolvedDir ==="
Write-Host ("Scanned {0} source file(s), {1} .uvprojx file(s). Errors: {2}, Warnings: {3}" -f $sourceFiles.Count, $uvprojxFiles.Count, $errors.Count, $warnings.Count)

foreach ($f in ($script:Findings | Sort-Object Severity, File, Line)) {
    $loc = if ($f.Line -gt 0) { "$($f.File):$($f.Line)" } else { $f.File }
    Write-Host ("[{0}] {1} ({2}): {3}" -f $f.Severity, $f.RuleId, $loc, $f.Message)
    Write-Host ("         Fix: {0}" -f $f.Fix)
}

if ($errors.Count -gt 0) {
    exit 1
}
if ($Strict -and $warnings.Count -gt 0) {
    exit 1
}
exit 0
