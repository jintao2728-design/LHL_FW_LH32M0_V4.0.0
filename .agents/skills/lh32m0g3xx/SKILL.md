---
name: lh32m0g3xx
description: >-
  Use when developing, reviewing, porting, building, or troubleshooting
  Legendsemi LH32M0G3x / LH32M0G314 (Cortex-M0+, LHL_FW_LH32M0_V4.0.0)
  firmware, Keil/IAR projects, or peripherals (24-bit Sigma-Delta ADC,
  IEXC, 16-bit DAC / 4-20mA / HART, UART/RS485/Modbus, DMA/DMAMUX, XLINK,
  TIM/BTIM/LPTIM, SPI/I2C, MIO/TM1622B, RTC, FLASH/EEPROM, IWDG,
  DeepSleep, FreeRTOS, IAP).
---

# LH32M0G3x (LHL_FW_LH32M0_V4.0.0) 开发技能

为苏州领慧立芯 `LH32M0G3x`（`LH32M0G314` 等 Cortex-M0+ 器件）基于当前 `LHL_FW_LH32M0_V4.0.0` 工程进行固件开发、多外设组合、代码审查、故障排查与 Keil 命令行编译。

## 真相源优先级（Evidence Order）

生成或审查任何符号前，按以下顺序实读核验，冲突时以上层为唯一真源：

1. **工程底层源码**：`Drivers/LHL/LH32M0G3x/{inc/*.h,lib/*.c}` 与 `Device/LH32M0G3x/{lh32m0g3x.h,system_lh32m0g3x.c,KEIL|IAR/startup_lh32m0g3x.s}`。
2. **源码核对文档**：`docs/` 下逐行核对 V4.0.0 源码的专题参考文档（见 [docs-and-examples-map.md](./references/docs-and-examples-map.md)）。
3. **官方工程与模板**：`Example/LH32M0G3x/*` 与 `Application/LH32M0Gx/{FreeRTOS,IAP_Bootloader}` 目录下对应的具体例程与工程（按最接近的外设/业务形态直接实读参考，勿局限于单一模板）。
4. **芯片参考手册与 Datasheet**：`docs/LHLX-3-RM-001 LH32M0G3XX Reference Manual_CN_PreB.pdf`（寄存器原理与预发布版手册参考）；若具体封装脚位或电气极限未在仓库载明，必须显式标注假设，禁止凭通用 M0+/STM32 经验编造。

## 9 条芯片与 SDK 硬红线

1. **上电 IWDG 与低功耗防锁死**：IWDG 上电默认使能且约 **20 秒复位**，`main()` 第一条有效语句必须是 `LHL_IWDG_Stop()` 或显式喂狗；涉及 `DeepSleep`/`Shutdown` 时，最开头须保留 `LHL_Delay_uS(1000000)` 防止烧录口锁死。
2. **库隔离与头文件唯一入口**：应用层（`main.c`、`lh32m0xx_it.c`）统一 `#include "lh32m0xx_lhl.h"`；严禁混用 STM32 HAL/SPL 符号；**永不修改 `Drivers/LHL/**` 与 `Device/**`**（SDK Bug 一律在应用层绕行）。
3. **工程结构与编码**：新工程使用 `tools/New-ExampleFromTemplate.ps1` 基于 `Template_Minimal` 生成，标准三件套为 `lh32m0xx_lhl.h` + `main.c` + `lh32m0xx_it.c`，一律 **UTF-8 无 BOM**。`printf` 重定向宏是 **`LHL_UART_PRINTF`**（非 `USE_LHL_PRINTF`），且 Keil 须开启 `Use MicroLIB`。
4. **严禁踩中 SDK 缺陷与断链符号**：禁止调用 `.h` 有声明但 `.c` 未实现的函数（如 `LHL_UART_FlushData`、`LHL_LPTIM_PWM_Init`、`LHL_SPI_Transmit`、`LHL_I2C_Config`、`LHL_DMA_SGAInit`）及致命/严重缺陷路径（如裸调 `LHL_EEPROM_Init`、多字调 `LHL_FLASH_Program`、`LHL_ADC_GetPending`、`pMIO`、`ADC_InitTypeDef.Reference` 单位混用（`GetTemperature` 须 mV、`GetVoltage` 按 V，不可混用））。完整黑名单与绕行方案见 [sdk-errata-and-blocklist.md](./references/sdk-errata-and-blocklist.md)。
5. **中断与共享向量纪律**：IRQHandler 名称必须与启动文件逐字符一致——注意 **`QSPI_IRQHandlern`**（Keil 版末尾带 `n`，IAR 版无 `n`）、**`DMA1_CH2_3_IRQHandler`**（枚举为 `DMA1_CH2_CH3_IRQn`）、`TIM5_IRQHandler`（对应 `BTIMER_0`）、`TIM6_IRQHandler`（对应 `BTIMER_1`）。共享中断（`EXTI0_1`/`2_3`/`4_7`、`DMA1_CH2_3`、`UARTx`）必须先判源再清标志；ISR 共享变量加 `volatile`，ISR 内禁 `LHL_Delay()`/`printf`；调用 `LHL_Delay()` 前必须先调用 `LHL_SysTick_Init()`。
6. **依赖链初始化顺序**：
   - 基础链：`[低功耗软延时]` → `IWDG` 处理 → `SystemClock_Config()` → `GPIO`/`UART`
   - 模拟链（均按需选配）：`[LHL_REF_Init()]`（用内部基准时）→ `LHL_ADC_Init()` → `[IEXC/Burnout/Bias/TempSensor]`（仅当启用这些可选辅助功能时才配置，且因其内部不自动开 `AFEEN` 时钟，必须在 `LHL_REF_Init()` 或 `LHL_ADC_Init()` 之后调用）
   - 搬运链：外设 `Init` → `LHL_DMAMUX_Init()` → `LHL_DMA_Init()` → `NVIC` → `LHL_DMA_Start()`
   - `LHL_DAC_Init()` 前须清零或显式填满全部 8 个字段（内部无掩码覆写 `CTRL`）。
7. **引脚与模拟回流防冲突**：保留 `P2.3(SWCLK)` / `P2.4(SWDIO)`；模拟脚（`AIN0~11`、`FB`、`FILTER`、`DAC`、`LOOPN`）不做数字 GPIO 初始化；`IEXC` 仅支持 `AIN2/3/4/5/7/8/10/11`；`IEXC` 回流（`AGND`）与 DAC 4-20mA 环路回流（`LOOPN`）必须物理分离。详见 [hardware-and-analog-notes.md](./references/hardware-and-analog-notes.md)。
8. **无 API 功能的寄存器直操**：对于 OWI（`pOWI` 无 `.c` 驱动，**无任何 `LHL_OWI_*` API**）、DAC 管脚监测、ADC 比较器阈值或绕行 SDK Bug 时，先核对 `Device/LH32M0G3x/lh32m0g3x.h` 位宏并标注寄存器/手册依据，不自创 `LHL_*` 函数名。
9. **返回值必查**：凡返回 `LHL_StatusTypeDef` 的 `LHL_*_Init/Config/Start` 调用，必须检查返回值（`!= LHL_OK` 时停机、重试或显式报错），禁止裸调、禁止 `(void)` 丢弃；`LHL_SysTick_Init`、`LHL_UART_Init` 等基础初始化同样适用，不得因「不会失败」豁免。

## 模式路由

| 模式 | 触发场景 | 执行路径 |
|---|---|---|
| **开发/生成** | 新建例程、新增驱动、多外设组合 | 1. 查 [docs-and-examples-map.md](./references/docs-and-examples-map.md) 实读对应 `docs/` 与最接近例程；<br>2. 查 `docs/01_芯片资源与冲突检查表.md` 落时钟、引脚 AF、DMA/DMAMUX、NVIC 分配；<br>3. 新工程先跑 `tools/New-ExampleFromTemplate.ps1`，用到 `MIO`/`XLINK`/`qfplib` 时按 [keil-build-and-toolchain.md](./references/keil-build-and-toolchain.md) 补齐 `.uvprojx`；<br>4. 写代码后执行“验证闭环”。 |
| **代码审查** | Review 现有工程或补丁 | 1. 运行 `scripts/Check-Lh32Project.ps1`；<br>2. 对照 9 条硬红线与 [sdk-errata-and-blocklist.md](./references/sdk-errata-and-blocklist.md) 逐项核查；<br>3. 分「必须修复 / 建议改进」输出带文件行号与替代方案的结论，不擅自重写未要求改动的模块。 |
| **故障排查** | 复位、HardFault、无数据、链接报错 | 1. 先运行 `scripts/Check-Lh32Project.ps1`；<br>2. 对照 [sdk-errata-and-blocklist.md](./references/sdk-errata-and-blocklist.md) 症状速查表与复位源排查；<br>3. 回到对应 `docs/` 章节核对时序、时钟域与硬件跳线。 |

## 按需加载参考与工具

| 资源 | 用途 |
|---|---|
| [sdk-errata-and-blocklist.md](./references/sdk-errata-and-blocklist.md) | 2 项致命 Bug、严重源码 Bug、断链禁用符号、拼写陷阱、症状速查与七遍复核增补 |
| [docs-and-examples-map.md](./references/docs-and-examples-map.md) | `docs/` 参考文档与手册、`Example/LH32M0G3x/`、`FreeRTOS`/`IAP` 具体例程路由索引 |
| [hardware-and-analog-notes.md](./references/hardware-and-analog-notes.md) | 封装/SWD/默认脚位、ADC/IEXC/RTD、DAC 电压与 4-20mA/HART、低功耗/RS485 核对项 |
| [keil-build-and-toolchain.md](./references/keil-build-and-toolchain.md) | 工程布局规律、`New-ExampleFromTemplate.ps1`、`.uvprojx` 补文件、Keil 编译与 `CleanTarget.bat` |
| [Check-Lh32Project.ps1](./scripts/Check-Lh32Project.ps1) | 工程静态体检脚本（去注释匹配禁用符号、SDK 缺陷、拼写错误、BOM、IWDG、`.uvprojx` 联动） |
| [Build-KeilProject.ps1](./scripts/Build-KeilProject.ps1) | 调用本机 Keil `UV4.exe` 命令行编译并汇总错误、警告与 `Program Size` |

> **工程脚本警示**：根目录 `CleanTarget.bat` 会执行 `del *.py /s` 与 `del *.log /s`，**禁止在仓库内放置 `.py` 文件**，且编译日志默认应写到 `$env:TEMP`。

## 验证闭环与交付要求

1. **静态体检**：`powershell -NoProfile -ExecutionPolicy Bypass -File .\.agents\skills\lh32m0g3xx\scripts\Check-Lh32Project.ps1 -ProjectDir Example\LH32M0G3x\<Name>`（要求 0 Error）。
2. **真实编译**：`powershell -NoProfile -ExecutionPolicy Bypass -File .\.agents\skills\lh32m0g3xx\scripts\Build-KeilProject.ps1 -ProjectPath Example\LH32M0G3x\<Name>\KEIL\<Name>.uvprojx`（若环境未安装 `UV4.exe`，必须明确声明“未编译”并给出 PC 端编译路径）。
3. **交付内容**：在回答中明确给出（a）硬件资源与引脚冲突检查摘要、（b）须板级/跳线/硬件确认的事项（如模拟回流、FB/FILTER/CHART、5V AVDD 门槛、RS485 方向等）、（c）静态检查与 Keil 编译实测结果（或未编译/未上板边界说明）。
