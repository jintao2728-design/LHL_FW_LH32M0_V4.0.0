# 文档、驱动源码与例程定位指南

开发前先定位驱动源码、参考文档与当前工作区实存的最接近工程实读，不凭记忆写代码，也不预设固定例程清单。

## 全局文档（若当前仓库含 `docs/`，优先必读）

- `docs/README.md` — 总览与 SDK 缺陷/禁用符号汇总
- `docs/00_系统底座与编码规范.md` — 编码红线、模板、默认时钟、SysTick/Delay/RingBuffer/printf
- `docs/01_芯片资源与冲突检查表.md` — 实例指针/时钟域、P0~P2 AF 表、DMAMUX 27 请求源、32 路 NVIC/共享中断、EXTI 0~13
- `docs/02_外设互联.md` — DMA 4 模式与 SGA TCD、XLINK0/1 路由、PWR 5 模式与 EXTI 唤醒链
- `docs/03_典型多外设组合配方库.md` — 6 套组合配方（定时采集、UART 空闲+ADC、多通道定序、DeepSleep2 唤醒、RTD+DAC+Modbus、MIO+XLINK）
- `docs/LHLX-3-RM-001 LH32M0G3XX Reference Manual_CN_PreB.pdf` — 参考手册 PreB（寄存器/模拟前端/信号链）

## 外设文档与驱动源码规律

`docs/10~32_LH32M0G_<外设>.md` 按外设编号：10 UART、11 ADC、12 DAC、13 GPIO、14 EXTI、15 RCC、16 POWER、17 IWDG、18 TIM、19 BTIM、20 LPTIM、21 RTC、22 SPI、23 I2C、24 DMA、25 DMAMUX、26 XLINK、27 FLASH、28 EEPROM、29 CRC、30 MCAL、31 MIO、32 OWI。驱动源码对应 `Drivers/LHL/LH32M0G3x/{inc,lib}/lh32m0g3x_<外设>.h/.c`（TIM 例外为 `lh32m0g3x_timer.h/.c`；OWI 只有 `.h` 无 `.c`；MCAL 另有 `qfplib-m0-full.h/.a`；MIO 另有 `sdk_mio_common.h`；底座另有 `lh32m0g3x_lhl_config.h` / `lh32m0g3x_lhl.c`）。

## 例程与工程动态发现原则

- **以当前仓库实存为准**：不同项目仓的 `Example/LH32M0G3x/`、`Application/LH32M0Gx/` 或业务目录不尽相同；开发前先列举当前工作区实际目录，按外设关键词（如 `ADC`、`DAC`、`UART`、`PWR`、`XLINK`/`CROSS_LINK`、`MIO`、`FreeRTOS`、`IAP` 等）检索最接近工程。
- **引用前先验真**：借鉴任意例程前须先实读其 `main.c` 与 `.uvprojx`，确认已含目标外设业务代码而非未填充的空模板骨架。
- **通用注意事项**：
  - 原生虚拟 EEPROM 例程常直接调用 `LHL_EEPROM_Init()`，新代码务必改用 `EEPROM_SafeInit()`（见 [sdk-errata-and-blocklist.md](./sdk-errata-and-blocklist.md)）。
  - OWI 无 `.c` 驱动与官方例程，外部 1-Wire 传感器请用 GPIO 开漏替代。
- **无 `docs/` 或无对应例程时的回退**：直接以 `Drivers/LHL/LH32M0G3x/{inc,lib}`、`Device/LH32M0G3x/` 源码及芯片参考手册为唯一真源。
