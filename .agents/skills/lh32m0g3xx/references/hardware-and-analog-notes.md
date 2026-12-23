# 硬件引脚、模拟信号链与板级确认要点

> 本册聚焦代码本身看不见、必须与原理图/跳线/板级电路同步核对的硬约束。完整 GPIO AF 矩阵见 `docs/01_芯片资源与冲突检查表.md`。

## 1. 封装、调试口与开发板默认占用

| 项 | 规则与注意 |
| :--- | :--- |
| **封装宏选择** | 在 `lh32m0xx_lhl.h` 末尾 `#include "lh32m0g3x_lhl_config.h"` **之前**三选一：`QFN48_PKG` / `QFN40_PKG`（常见默认） / `QFN32_PKG` |
| **SWD 调试口** | `P2.3` 默认 `AF0 = SWCLK`，`P2.4` 默认 `AF0 = SWDIO`。除非明确释放调试口（配 `GPIO2_3_AF_GPIO` / `GPIO2_4_AF_GPIO`），否则严禁分配给普通外设或 MIO/XLINK |
| **开发板默认约定** | `P0.0` = 板载 LED，`P0.1` = `UART0_RX (GPIO0_1_AF_SIN0)`，`P0.2` = `UART0_TX (GPIO0_2_AF_SOUT0)`，`P0.3` = 常用 KEY1 |
| **TM1622B LCD 驱动** | 按 `docs/31_LH32M0G_MIO.md` 方案：`P1.4=DATA`、`P1.5=WR`、`P1.6=RD`、`P1.7=CS`（只写）；因按 `PCLK2` 算分频，必须在 `SystemClock_Config()` **之后**初始化 |

## 2. 24-bit Sigma-Delta ADC / IEXC / RTD 关键硬件约束

1. **模拟脚免数字初始化**：`AIN0 ~ AIN11` 为专用模拟脚，不要调用 `LHL_GPIO_Init()`。
2. **`ADC_0` 与 `ADC_1` 通道分工**：
   - `ADC_0` 仅支持外部 `AIN0 ~ AIN11`、`AVSS`、`REFP`。
   - **仅 `ADC_1` 独享内部诊断通道**：片温（`TEMPP/TEMPN`）、DAC 回读（`DACP/DACN`）、环路回读（`LOOPP/LOOPN`）、电源监测（`AVDDP/AVDDN`、`IOVDDP/IOVDDN`）。
3. **IEXC 激励电流源引脚限制**：`IEXC_CHANNEL_t` 仅支持 **`AIN2, AIN3, AIN4, AIN5, AIN7, AIN8, AIN10, AIN11`**（`AIN0/1/6/9` 不支持）。`EXC_CURRENT_DUAL` 将 SRC0+SRC1 并联到同一引脚（最高 2000uA）。
4. **RTD 比例测量（推荐工程法）**：激励电流经 `Rref` 回 `AGND` 产生 `REFP-REFN`，`ReferenceSelect = ADC_REF_REFP_to_REFN`，`Reference = Rref_Ohms`（以欧姆为单位，抵消 IDAC 温漂）；每次切换激励引脚斩波后必须等待外部 RC 建立时间再发起单次转换。
5. **基准源与换算口径核对（高风险）**：`LHL_REF_Init()`（内部 `1.25V/2.048V/2.5V/4.096V`）、外部参考（`EXTREFP-EXTREFN`）与 RTD 比例参考三者选型必须先与原理图确认；`ReferenceSelect` 与 `ADC_InitTypeDef.Reference` 须与板级实际基准严格一致（测温 `LHL_ADC_GetTemperature()` 须传 **mV** 如 `2500.0f`；`LHL_ADC_GetVoltage()` 返回值与 `Reference` 同单位，按伏换算填 **V** 如 `2.5f`、与测温不可共用同一数值；比例基准传 `Rref` 欧姆值），配错或单位混用会导致全部读数系统性偏差。
6. **内部参考 `ReferenceSelect` 与 `REFN` 接地硬约束**：启用片上内部参考（`LHL_REF_Init()`）时，若 `ReferenceSelect = ADC_REF_REFP_to_REFN`，板级硬件 **`REFN` 引脚必须接 `AGND`**；若硬件未接或无法将 `REFN` 接 `AGND`，必须改配为 **`ADC_REF_REFP_to_AVSS`**。否则 ADC 采集值会持续饱和在满量程（等于参考源电压），仅信号短接时为 `0`，输入其他任意信号均为满值。
7. **回流路径物理隔离**：IEXC 激励电流经传感器和参考电阻回片外 **`AGND`**；DAC 4-20mA 电流环回流走 **`Loop- / LOOPN`**，两者在 PCB 上严禁混接。
8. **硬件触发单次转换速率上限与触发脉宽约束**：`ADC_MODE_SINGLE_CONVERSION` + `ADC_TRIGGER_HARDWARE` 下每次触发都会复位内部调制器和 Sinc 滤波器；实测即使配最高原生档 `ADC_SPS_7813`，单次冷启动建立时间也超过 `488.28 us`，`2048 Hz` 触发会隔拍丢脉冲导致实际采样率腰斩为 `1024 Hz`。零丢点硬件触发单次采样率建议控制在 `<= 1024 Hz`（周期 `>= 976.56 us`；更高采样率改用连续转换模式）；且触发脉冲避免使用 `LPTIM1 (HCLK=32MHz, DIV1)` 的 `31.25 ns` 超窄脉冲，推荐改用 `TIM1/TIM2` 的 `OC1REF` PWM（如 `62.5 us` 高脉宽，无需占用 GPIO）经 `XLINK` 触发。

## 3. 16-bit DAC：电压模式 vs 4-20mA 电流环 / HART 通路

### 3.1 共通铁律
- **结构体初始化**：`LHL_DAC_Init()` 将 8 个成员无掩码覆写进 `pDAC->CTRL`，必须先 `memset` 清零并填满全部 8 个字段。
- **写入钥匙**：直接写或 DMA 写 `pDAC->DATA` 时高 16 位必须固定为 `DAC_KEY (0x6E940000)`；调用 `LHL_DAC_SetData(code)` 内部已自动拼接，勿重复拼接。
- **复用互斥**：DAC 输出脚（pin17，DAC/OWI1）启用 `DAC_OUTPUT` 时，不能同时作 `OWI_OUTPUT`。

### 3.2 电压输出模式 (`DAC_VOLTAGE_MODE`)
- **FB 反馈（pin23 = AIN9/FB）**：电压模式下须片外将 `FB` 短接到 DAC 输出作为跟随器反馈，短接后 **`AIN9` 不可再作 ADC 输入**。
- **5V 绝对档门限**：`DAC_VOLTAGE_RANGE_5V` 要求 **`AVDD > 5.02V`**；若 `AVDD = 5.0V` 且输出目标 ≤ 4.5V 时须留足裕量核查。`DAC_VOLTAGE_RANGE_AVDD` 枚举值为 `3u`（勿信 `lh32m0g3x.h` 注释里的笔误 `0x1`）。
- **容性负载枚举不连续**：`DAC_CLOAD_0_to_100pF`=`0u`，`0_to_25nF`=`4u`，`25_to_50nF`=`5u`，`50_to_75nF`=`6u`，`75_to_100nF`=`7u`（不可按 0/1/2/3 顺序猜）。高频输出时应设 `Filter = DISABLE`。

### 3.3 4-20mA 电流环与 HART 通路 (`DAC_CURRENT_MODE`)
- **理论换算口径**：16-bit 码值 `0 ~ 65535` 对应 `0 ~ 24mA`，即 `ILOOP = DAC_DATA / 65536.0f * 24.0f`（或 `65535`）；**量产变送器必须存 4mA / 20mA 两点标定值**，不能仅靠理论值。
- **板级供电与环路**：电流环需外部环路电源（如 9V~24V 接 `LOOP+` / `LOOP-`）与外置 NPN + 50Ω 采样电阻 + `FB` 回路；3 线制评估板跳线（常见如 `JP23/JP18/JP24/JP15/JP19/JP8`）须以目标板卡原理图及当前仓库实存例程为准。
- **HART 注入通路**：当需从外部 HART Modem（如 LHE2700 `HART_OUT`）注入 FSK 调制时，须配置 `Filter = ENABLE`（`FILTER_EN=1`），并在板级确认 `CHART(1nF)` 耦合至 `FILTER(pin24)` 与 `CFILTER(47nF)` 对 `AGND`；仅直流 4-20mA 测试时可设 `Filter = DISABLE`。

## 4. 低功耗与工业通信板级核对项

- **UART RX 上拉防浮空**：常见基础模板默认将 `UART0_RX` 配为 `Pull = GPIO_NOPULL` + `SchmittTrigger = ENABLE`（已验证基础模板口径）；但在板级无外部上拉、线缆可插拔或低功耗唤醒场景下，建议将 RX 改为 `GPIO_PULLUP` 防止悬空干扰或误唤醒。
- **RS485 半双工方向切换**：切回接收态（拉低 DE/RE）前必须轮询 `while (LHL_UART_GetFlag(pUARTx, UART_FLAG_TEMT) == RESET);`，不可只等 `THRE`/`TXE`。
- **DeepSleep 功耗与唤醒**：
  - 休眠前先 `LHL_GPIO_DeInit()` 复位无用脚防漏电；
  - `LPTIM1`/`RTC` 唤醒中断须**双清标志**（清外设 pending + 清 `EXTI_LINE_10` / `EXTI_LINE_9`）；
  - 串口唤醒波特率上限：`DeepSleep1 <= 19200bps`，`DeepSleep2 <= 4800bps`，且 RX 引脚所绑定的 `EXTI` 中断优先级必须高于对应 `UARTx_IRQn`；
  - `IWDG` 在 `DeepSleep1/2` 下仍由 `LSI` 驱动继续计数，长休眠须按需定时唤醒喂狗或停狗。
- **Flash / 虚拟 EEPROM 参数区**：使用末尾页（如 `FLASH_PAGE_28`/`29`）存标定参数时，必须在 Keil Target 中把 `IROM1` Size 从 `0x1E000` (120KB) 缩减至 `0x1C000` (112KB)，并在 `EEPROM` GC / `FLASH` 擦写前喂狗。

## 5. 片上时钟频偏与 MACL 加速选型实测边界

- **未校准内部 32 MHz HSI 频偏**：实板测频与逻辑分析仪交叉验证表明，片内未校准 HSI RC 实际偏慢约 `0.56% ~ 0.6%`（约 `31.82 MHz`），导致定时采样与 FFT 频点出现同比例偏移及非相干频谱泄漏。高精度测频/计量场景须使用外部 HSE 或按 `RCC_HSI_Calibration` 方案以 LSE 在线校准 HSI。
- **Cortex-M0+ 单周期 `MULS` vs `MACL` 适用边界**：实板 `1024` 点 Q15 FFT 基准实测（32 MHz，`-O1`）表明本芯片 Cortex-M0+ 具备单周期 32-bit `MULS` 硬件乘法器——在 **Q15（16×16→32-bit）** 运算中，`MACL` 因每次乘加需多次 AHB 总线读写，实测速度反慢于纯软件（`SW = 56.05 ms` vs `MACL = 76.21 ms`，约 `0.73x`）。`MACL` 的核心加速场景是 **Q31 / 64-bit 乘加（M0+ 无 `SMULL`/`SMLAL`）、长序列 FIR 累加以及 64/32 硬件除法**。
