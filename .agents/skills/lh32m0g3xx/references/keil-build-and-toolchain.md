# 工程布局与 Keil/IAR 构建

新建/改造工程前先实读当前工作区最接近的既有工程（含 `KEIL/*.uvprojx` 或 `IAR/*.ewp`），不预设固定例程清单、不局限单一模板。

## 1. 布局深度

- **基础例程** `Example/LH32M0G3x/<Name>/`（典型 4 级回溯 `..\..\..\..\`）：三件套 `main.c`+`lh32m0xx_it.c`+`lh32m0xx_lhl.h`，`KEIL/<Name>.uvprojx`（部分附 `IAR/*.ewp`）。IncludePath：`..\..\..\..\Device\LH32M0G3X;..\..\..\..\Drivers\CMSIS\Core\Include;..\..\..\..\Drivers\LHL\LH32M0G3x\inc;..\`（子模块目录按需加；实际相对回溯层级以 `.uvprojx` 相对 `Drivers/` 与 `Device/` 的位置为准）。
- **应用工程** `Application/LH32M0Gx/<App>/.../`（典型 5 级回溯）：FreeRTOS/demo 组 `user,startup,lhl,freertos/src,freertos/port`，`IROM=0x08000000/0x1D000`；IAP Boot `IROM=0x08000000/0x4000`+`ymodem` 组，App1/App2 `IROM=0x08004000/0x10000`。
- 文件组：单模块通常为 `user+lhl+startup`；多模块按业务拆组（如 `log`/`rtd`/`modbus`/`nvr`/`SEGGER_RTT` 等）。

## 2. 配置要点（非常识项）

- `uAC6=1`（ARMCLANG v6，常见 V6.21/V6.24；个别旧工程可能仍为 AC5，即 `uAC6=0`）；`pCCUsed` 须与本机 ARMCLANG 兼容。
- `useUlib=1`（MicroLIB，支撑 `LHL_UART_PRINTF` 重定向）；Define 通常为空，封装宏写在 `lh32m0xx_lhl.h`。
- `PackID=LegendSemi.LH32M0G3x_DFP.1.0.2`（旧例程 1.0.0），装 `Patch/Keil/LegendSemi.LH32M0G3x_DFP.1.0.2.pack`。
- IAR 向量以 `Device/LH32M0G3x/IAR/startup_lh32m0g3x.s` 为准（`QSPI_IRQHandler` 无尾 `n`）。

## 3. lhl 组缺件（模板默认未含，按需手动补）

基础模板的 `lhl` 组通常含常见 21 个 `.c`（adc/btim/crc/dac/dma/dmamux/eeprom/exti/flash/gpio/i2c/iwdg/lhl/lptim/mcal/power/rcc/rtc/spi/timer/uart），默认常缺以下 3 项，用到时须按实际相对路径补入 `.uvprojx`：
- `lh32m0g3x_mio.c`（调用 `LHL_MIO_*` 或 `MIO->` 时）
- `lh32m0g3x_xlink.c`（调用 `LHL_XLINK_*` 时）
- `qfplib-m0-full.a`（包含 `qfplib-m0-full.h` 时以 `FileType=4` 加入）

## 4. 脚手架新建工程

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\New-ExampleFromTemplate.ps1 -Name MyProject
```
若仓库提供 `tools/New-ExampleFromTemplate.ps1` 与 `Template_Minimal`，优先使用该命令生成（`Name` 仅 `^[A-Za-z0-9_]+$` 且不重名）；否则复制当前仓库既有基础工程并改写 `<OutputName>`（UTF-8 无 BOM）。建完用 MIO/XLINK/qfplib 须按 §3 补组。

## 5. 命令行编译与退出码

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\.agents\skills\lh32m0g3xx\scripts\Build-KeilProject.ps1 -ProjectPath <path\to\project.uvprojx>
```
UV4 退出码：`0` 0 错 0 警；`1` 成功带警告；`2` 编译失败；`3` 命令行/路径/配置错误；找不到 `UV4.exe` 脚本返回 `127`，交付须声明“未经 Keil 编译验证”。
日志出现 `L9511E` 或 `CreateProcess failed ... ArmCC`：本机 MDK/ARMCLANG 安装残缺、License 未配或 `pCCUsed` 版本不一致，修复工具链后再上板，交付标注未编译验证。

## 6. Patch 与清理警告

- `Patch/Keil/` Pack/SVD（安装路径勿含中文/空格）；`Patch/JLink/JLink_V7.62_and_Above/JLinkDevices/` 复制到 `%APPDATA%\SEGGER`；`Patch/IAR/arm/` 器件/调试/Flashloader/icf。
- **若仓库含 `CleanTarget.bat`，会递归删 `Objects/`、`Listings/` 等构建目录及 `*.log`、`*.bak`、`*.o`、`*.axf`、`*.hex` 等中间文件**（不删 `*.py`，保护 `.git/`、`.agents/` 等目录）：临时日志统一写 `$env:TEMP`。
