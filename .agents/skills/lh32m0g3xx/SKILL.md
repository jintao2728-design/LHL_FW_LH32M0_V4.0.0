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

## 真相源优先级（冲突时以上层为唯一真源，生成/审查符号前先实读）

1. **工程底层源码**：`Drivers/LHL/LH32M0G3x/{inc/*.h,lib/*.c}`、`Device/LH32M0G3x/{lh32m0g3x.h,system_lh32m0g3x.c,KEIL|IAR/startup_lh32m0g3x.s}`。
2. **源码核对文档**：`docs/` 专题参考（见 [docs-and-examples-map.md](./references/docs-and-examples-map.md)）。
3. **当前仓库例程/既有工程**：优先实读当前工作区实际存在的例程或目标工程（如 `Example/LH32M0G3x/*`、`Application/LH32M0Gx/*` 或用户指定工程目录），按最接近的外设/业务形态参考，不预设固定例程名、不局限单一模板。
4. **手册**：`docs/LHLX-3-RM-001 LH32M0G3XX Reference Manual_CN_PreB.pdf`；封装脚位/电气极限仓库未载明时显式标注假设，禁止凭 M0+/STM32 经验编造。

## 9 条硬红线

1. **IWDG/低功耗防锁死**：IWDG 上电默认使能、约 **20 秒复位**，`main()` 第一条有效语句须 `LHL_IWDG_Stop()` 或显式喂狗；`DeepSleep`/`Shutdown` 最开头保留 `LHL_Delay_uS(1000000)` 防烧录口锁死。
2. **库隔离**：应用层统一 `#include "lh32m0xx_lhl.h"`；严禁 STM32 HAL/SPL 符号；**永不修改 `Drivers/LHL/**` 与 `Device/**`**，SDK Bug 应用层绕行。
3. **工程与编码**：若仓库提供 `tools/New-ExampleFromTemplate.ps1` 与 `Template_Minimal`，新工程优先用该脚手架生成；否则沿用当前仓库既有工程结构与 `.uvprojx` 模板。标准应用三件套为 `lh32m0xx_lhl.h`+`main.c`+`lh32m0xx_it.c`，**UTF-8 无 BOM**。printf 宏是 **`LHL_UART_PRINTF`**（非 `USE_LHL_PRINTF`），Keil 须开 `Use MicroLIB`。
4. **禁踩 SDK 缺陷/断链符号**：禁调有声明无实现函数（如 `LHL_UART_FlushData`、`LHL_LPTIM_PWM_Init`、`LHL_SPI_Transmit`、`LHL_I2C_Config`、`LHL_DMA_SGAInit`）及缺陷路径（裸调 `LHL_EEPROM_Init`、多字 `LHL_FLASH_Program`、`LHL_ADC_GetPending`、`pMIO`、`Reference` 单位混用：`GetTemperature` 须 mV、`GetVoltage` 按 V）。黑名单与绕行见 [sdk-errata-and-blocklist.md](./references/sdk-errata-and-blocklist.md)。
5. **中断纪律**：IRQHandler 名与启动文件逐字符一致——**`QSPI_IRQHandlern`**（Keil 带 `n`、IAR 无）、**`DMA1_CH2_3_IRQHandler`**（枚举 `DMA1_CH2_CH3_IRQn`）、`TIM5_IRQHandler`=`BTIMER_0`、`TIM6_IRQHandler`=`BTIMER_1`。共享中断（`EXTI0_1`/`2_3`/`4_7`、`DMA1_CH2_3`、`UARTx`）先判源再清标志；ISR 共享变量 `volatile`，ISR 内禁 `LHL_Delay()`/`printf`；`LHL_Delay()` 前须先 `LHL_SysTick_Init()`。
6. **初始化顺序**：基础链 `[低功耗软延时]`→`IWDG`→`SystemClock_Config()`→`GPIO`/`UART`；模拟链 `[LHL_REF_Init()]`→`LHL_ADC_Init()`→`[IEXC/Burnout/Bias/TempSensor]`（可选辅助不自动开 `AFEEN`，须在 REF/ADC Init 之后）；搬运链 外设 Init→`LHL_DMAMUX_Init()`→`LHL_DMA_Init()`→`NVIC`→`LHL_DMA_Start()`；`LHL_DAC_Init()` 前清零并填满全部 8 字段（内部无掩码覆写 `CTRL`）。
7. **引脚/回流**：保留 `P2.3(SWCLK)`/`P2.4(SWDIO)`；模拟脚（`AIN0~11`、`FB`、`FILTER`、`DAC`、`LOOPN`）不做数字 GPIO 初始化；`IEXC` 仅 `AIN2/3/4/5/7/8/10/11`；IEXC 回流 `AGND` 与 DAC 环路回流 `LOOPN` 物理分离。详见 [hardware-and-analog-notes.md](./references/hardware-and-analog-notes.md)。
8. **寄存器直操**：OWI（无 `lh32m0g3x_owi.c`、**无任何 `LHL_OWI_*` API**）、DAC 管脚监测、ADC 比较器阈值、绕行 SDK Bug 时，先核 `lh32m0g3x.h` 位宏并标注寄存器/手册依据，不自创 `LHL_*` 名。
9. **返回值必查**：返回 `LHL_StatusTypeDef` 的 `LHL_*_Init/Config/Start` 必须查返回值（`!= LHL_OK` 停机/重试/报错），禁裸调、禁 `(void)` 丢弃；`LHL_SysTick_Init`、`LHL_UART_Init` 同样适用。

## 模式路由

- **开发/生成**：查 docs-map 定位文档/驱动并扫描当前仓库实存例程 → 查 `docs/01_芯片资源与冲突检查表.md`（若存在）落时钟/引脚 AF/DMA/NVIC → 新工程按仓库脚手架或既有模板创建，用 MIO/XLINK/qfplib 按 keil 册补 `.uvprojx` → 验证闭环。
- **代码审查**：跑 `scripts/Check-Lh32Project.ps1` → 对照 9 红线与 errata 册 → 分「必须修复/建议改进」输出带行号与替代方案，不擅自重写未要求改的模块。
- **故障排查**：跑 Check 脚本 → 对照 errata 册症状速查与复位源 → 回对应 `docs/` 核时序/时钟域/跳线。

## 资源（按需加载）

- [sdk-errata-and-blocklist.md](./references/sdk-errata-and-blocklist.md) — 致命/严重 Bug、禁用符号、拼写陷阱、症状速查、七遍增补
- [docs-and-examples-map.md](./references/docs-and-examples-map.md) — docs/例程路由
- [hardware-and-analog-notes.md](./references/hardware-and-analog-notes.md) — 封装/SWD、ADC/IEXC/RTD、DAC/HART、低功耗/RS485
- [keil-build-and-toolchain.md](./references/keil-build-and-toolchain.md) — 布局、脚手架、补文件、编译退出码、CleanTarget
- [Check-Lh32Project.ps1](./scripts/Check-Lh32Project.ps1) — 静态体检（禁用符号/缺陷/拼写/BOM/IWDG/uvprojx 联动）
- [Build-KeilProject.ps1](./scripts/Build-KeilProject.ps1) — UV4 命令行编译汇总

> **警示**：若根目录含 `CleanTarget.bat`，会递归删构建产物目录与 `*.log`/`*.hex` 等中间文件（不删 `*.py`，且保护 `.agents/` 等目录），编译日志统一写 `$env:TEMP`。

## 验证闭环与交付

1. **静态体检**：`powershell -NoProfile -ExecutionPolicy Bypass -File .\.agents\skills\lh32m0g3xx\scripts\Check-Lh32Project.ps1 -ProjectDir <ProjectDir>`（要求 0 Error）。
2. **真实编译**：`powershell -NoProfile -ExecutionPolicy Bypass -File .\.agents\skills\lh32m0g3xx\scripts\Build-KeilProject.ps1 -ProjectPath <path\to\project.uvprojx>`（无 `UV4.exe` 须声明“未编译”并给 PC 端路径）。
3. **交付**：(a) 硬件资源/引脚冲突摘要；(b) 须板级确认事项（模拟回流、FB/FILTER/CHART、5V AVDD 门槛、RS485 方向等）；(c) 静态检查与编译实测结果（或未编译/未上板边界）。
