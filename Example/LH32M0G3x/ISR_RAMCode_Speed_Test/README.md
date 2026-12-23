# ISR_RAMCode_Speed_Test

基于 `LHL_FW_LH32M0_V4.0.0`（LH32M0G3x / Cortex-M0+）的 Keil MDK 测试用例工程，用于对比高频 `ADC0_IRQHandler` 在以下两种模式下的中断响应与执行耗时差异：

- **优化前对照组（`USE_RAM_ISR == 0`）**：中断服务函数驻留默认 Flash 代码段，内部调用标准 LHL 外设库函数。
- **优化后实验组（`USE_RAM_ISR == 1`，默认）**：中断服务函数通过 `__attribute__((section("RAMCODE")))` 放入 SRAM 零等待执行，并全程直接操作寄存器，消除函数调用与跨区跳转（`Long Thumb to Thumb Veneer`）。

---

## 一、工程文件清单

```text
Example/LH32M0G3x/ISR_RAMCode_Speed_Test/
├── main.c                              # 外设初始化（IWDG/32MHz 时钟/SysTick/P0.0/UART0/ADC0）与 1s 统计打印
├── lh32m0xx_it.c                       # Cortex-M0+ 异常入口与 A/B 双模式 ADC0_IRQHandler 实现
├── lh32m0xx_lhl.h                      # 工程配置头、USE_RAM_ISR 开关宏与跨文件变量声明
├── README.md                           # 本说明与实测对比归档文档
└── KEIL/
    ├── ISR_RAMCode_Speed_Test.sct      # 自定义分散加载文件（RW_IRAM1 中配置 *.o (RAMCODE)）
    ├── ISR_RAMCode_Speed_Test.uvprojx  # Keil MDK 工程（ARMCLANG V6.24，已关闭自动内存布局）
    └── ISR_RAMCode_Speed_Test.uvoptx   # Keil MDK 工程选项文件
```

---

## 二、Keil 与分散加载配置要点

1. **自定义分散加载文件 `KEIL/ISR_RAMCode_Speed_Test.sct`**：
   - `LR_IROM1` / `ER_IROM1`：`0x08000000 0x00020000`（与芯片 128 KB Flash 起始地址与容量一致）。
   - `RW_IRAM1 0x20000000 UNINIT 0x00002000`：显式包含 `*.o (RAMCODE)`，确保 `RAMCODE` 段由启动代码 `__scatterload_copy` 从 Flash 搬运至 SRAM 执行。
2. **防止 `.sct` 被覆盖（`KEIL/ISR_RAMCode_Speed_Test.uvprojx`）**：
   - Linker 中已取消勾选 `Use Memory Layout from Target Dialog`（`<umfTarg>0</umfTarg>`）。
   - `<ScatterFile>` 指向 `.\ISR_RAMCode_Speed_Test.sct`。
   - `<OCR_RVCT4>` 同步为 `0x08000000 / 0x20000`，`<PackID>` 为 `LegendSemi.LH32M0G3x_DFP.1.0.2`，开启 `Use MicroLIB`（支撑 `LHL_UART_PRINTF`）。
3. **`UNINIT` RAM 显式初始化**：
   - 由于 `RW_IRAM1` 声明为 `UNINIT`，启动不会自动清零 `.bss`，因此 `main()` 开头已显式清零 `uTick`、`g_adc0_raw`、`g_adc0_isr_count`、`g_adc0_rdy_flag`。

---

## 三、A/B 对比开关与实现要点

在 `lh32m0xx_lhl.h` 中切换宏后重新全量编译即可一键对比：

```c
#define USE_RAM_ISR             1   /* 0: Flash + 标准库函数, 1: SRAM RAMCODE + 寄存器直操 */
```

- **优化前（`USE_RAM_ISR == 0`）**：
  - `ADC0_IRQHandler` 保留在默认 Flash `.text.ADC0_IRQHandler` 段。
  - 入口与出口调用 `LHL_GPIO_WritePin(pGPIO0, GPIO_PIN_0, ...)` 拉高/拉低 `P0.0`。
  - **SDK 缺陷绕行**：`lh32m0g3x_adc.c` 中 `LHL_ADC_GetPending()` 对非 `ADC_IT_ERR` 参数恒返 `SET`（会触发静态检查 `BUG-ADC-GETPEND`）。因此对照组改用同样驻留 Flash 的标准库函数 `LHL_ADC_PollForConversion(ADC_0, LHL_MIN_TIMEOUT)` 真实查询 `RDYN`，再调用 `LHL_ADC_GetData(ADC_0)` 读取数据（硬件读 `ADC_DATA_0` 自动清除 `RDYN` 中断标志）。
- **优化后（`USE_RAM_ISR == 1`）**：
  - 使用 `__attribute__((section("RAMCODE")))` 修饰 `ADC0_IRQHandler`。
  - 严禁调用任何 Flash 库函数、浮点运算或整型除/取模，避免链接器生成 `Long Thumb to Thumb Veneer` 或引用 `__aeabi_*`。
  - 严格依据 `Device/LH32M0G3x/lh32m0g3x.h` 真实寄存器名直操：
    - `GPIO_TypeDef` 无 `OUT` 成员，使用单指令原子寄存器 `pGPIO0->OSET = GPIO_PIN_0;` / `pGPIO0->OCLR = GPIO_PIN_0;` 控制 `P0.0`。
    - ADC0/ADC1 共用控制块 `pADC`（无 `pADC0`），直接判断 `(pADC->ADC_STATUS_0 & ADC_SUBSYS_USER_ADC_STATUS_0_RDYN_Msk) != 0U`，读取 `pADC->ADC_DATA_0` 并同步硬件自动清 `RDYN`。

---

## 四、静态检查、编译与 `.map` 验证结果

- **工具链**：Keil MDK / ARMCLANG V6.24（`uAC6=1`）。
- **静态检查**（`Check-Lh32Project.ps1`）：扫描 3 个源文件、1 个 `.uvprojx`，结果 **`Errors: 0, Warnings: 0`**。

| 验证项 | `USE_RAM_ISR == 0`（对照组） | `USE_RAM_ISR == 1`（实验组 / 默认） |
| :--- | :--- | :--- |
| 编译结果 | `0 Error(s), 1 Warning(s)`（仅预期 `L6314W: No section matches pattern *.o(RAMCODE)`） | **`0 Error(s), 0 Warning(s)`** |
| `Program Size` | `Code=3980 RO-data=588 RW-data=16 ZI-data=2072` | `Code=3872 RO-data=604 RW-data=16 ZI-data=2072`（Total ROM 4492 B） |
| `ADC0_IRQHandler` 入口地址 | **`0x08000205`**（Flash） | **`0x20000001`**（SRAM） |
| 所属段 | `lh32m0xx_it.o(.text.ADC0_IRQHandler)` | **`lh32m0xx_it.o(RAMCODE)`**（Load `0x08001148` → Exec `0x20000000`） |
| ISR 本体机器码大小 | `64 B`（段总计 `0x50` B，另调 3 个 Flash 库函数） | **`36 B`**（段总计 `0x38` B，含常量池） |
| `Long Thumb to Thumb Veneer` / `$Ven$` | 无 | **0 匹配**（已全局核验 `.map`） |

`USE_RAM_ISR == 1` 关键 `.map` 摘录：

```text
ADC0_IRQHandler   0x20000001   Thumb Code    36  lh32m0xx_it.o(RAMCODE)

Execution Region RW_IRAM1 (Exec base: 0x20000000, Load base: 0x08001148, Size: 0x00000860, Max: 0x00002000, ABSOLUTE, UNINIT)
0x20000000   0x08001148   0x00000038   Code   RO   26   RAMCODE   lh32m0xx_it.o
```

---

## 五、硬件测试条件与实测对比数据

### 5.1 测试环境与资源分配

| 项目 | 配置 |
| :--- | :--- |
| 芯片 / 主频 | LH32M0G3x，`HSI_DIV1` = **`32 MHz`**（`HCLK = PCLK1 = PCLK2 = 32 MHz`） |
| ADC0 配置 | `AIN0/AIN1` 差分，`ADC_SPS_7813` 连续转换（理论周期 ~128 µs），`ADC_REF_REFP_to_AVSS`，`ADC0_IRQn` 优先级 `0` |
| SysTick 配置 | 1 ms 时基，优先级 `3`（最低，避免抢占高频 `ADC0_IRQn`） |
| 脉宽抓取引脚 | **`P0.0`**（推挽输出 `16mA`）→ Saleae Logic Pro 8 **CH7**（`GND` 共地） |
| 调试串口 | **`UART0`**（`P0.1` RX / `P0.2` TX，`115200-8N1`），每秒打印中断累计次数与实测频率 |

### 5.2 实测串口输出摘要

**优化前（`USE_RAM_ISR == 0`）**：

```text
Mode            : FLASH Mode (USE_RAM_ISR=0, Flash + Lib)
SYSCLK/HCLK     : 32000000 Hz (PCLK1=32000000 Hz, PCLK2=32000000 Hz)
ADC0_IRQHandler : 0x08000205
ADC0 Rate       : 7813 SPS (continuous, ~128 us period)
Probe Pin       : P0.0 (Logic Pro 8 CH7)
[FLASH] total=7806, rate=7806 Hz, last_raw=0x19A7DA
[FLASH] total=15619, rate=7813 Hz, last_raw=0x19928A
[FLASH] total=23431, rate=7812 Hz, last_raw=0x199689
...
[FLASH] total=93744, rate=7813 Hz, last_raw=0x199F32
```

**优化后（`USE_RAM_ISR == 1`）**：

```text
Mode            : RAM Mode (USE_RAM_ISR=1, RAMCODE + Reg)
SYSCLK/HCLK     : 32000000 Hz (PCLK1=32000000 Hz, PCLK2=32000000 Hz)
ADC0_IRQHandler : 0x20000001
ADC0 Rate       : 7813 SPS (continuous, ~128 us period)
Probe Pin       : P0.0 (Logic Pro 8 CH7)
[RAM  ] total=7806, rate=7806 Hz, last_raw=0x199F87
[RAM  ] total=15618, rate=7812 Hz, last_raw=0x19ADD9
[RAM  ] total=23431, rate=7813 Hz, last_raw=0x199135
...
[RAM  ] total=93743, rate=7812 Hz, last_raw=0x198AE2
```

### 5.3 Logic Pro 8 CH7 实测 A/B 对比表

| 对比指标 | 优化前（`USE_RAM_ISR == 0`，Flash + 库函数） | 优化后（`USE_RAM_ISR == 1`，RAMCODE + 寄存器） | 对比变化 |
| :--- | :--- | :--- | :--- |
| **`ADC0_IRQHandler` 入口地址** | `0x08000205`（Flash） | `0x20000001`（SRAM `RAMCODE`） | Flash → SRAM 零等待 |
| **ISR 本体机器码大小** | `64 B`（另调 3 个 Flash 库函数） | `36 B`（无库函数调用，0 处 Veneer） | 本体缩减 **43.8%** |
| **串口实测中断频率 (`rate`)** | `7812 ~ 7813 Hz` | `7812 ~ 7813 Hz` | 全速无丢点 |
| **CH7 中断周期 (`Period`)** | `128.81 µs`（`7.763 kHz`） | `128.776 µs`（`7.765 kHz`） | 一致（偏差仅 0.03%） |
| **CH7 低电平脉宽 (`T_low`)** | `121.786 µs` | `127.83 µs` | 主循环可用时间大幅增加 |
| **CH7 高电平脉宽（单次 ISR 耗时）** | **`7.024 µs`**（`128.81 - 121.786`） | **`0.946 µs`**（`128.776 - 127.83`） | **提速 `7.42×`（缩短 `86.5%`）** |
| **折合 32 MHz 时钟周期数** | 约 **225 Cycles** | 约 **30 Cycles** | 减少约 **195 Cycles** |
| **CPU 中断占用率 (`Duty`)** | **`5.45 %`** | **`0.73 %`** | 降低 **4.72 个百分点** |

> 注：对照组高电平脉宽 `7.024 µs` 与 `128.81 × 5.45% = 7.020 µs` 交叉验证一致；实测周期与理论 128 µs 偏差约 0.6%，属片内 HSI RC 频偏。

---

## 六、实测结论与原因拆解

在 32 MHz 主频、7813 SPS 高频连续采集条件下，将 `ADC0_IRQHandler` 迁入 SRAM `RAMCODE` 并改为寄存器直操后，**单次中断执行耗时由 `7.024 µs` 降至 `0.946 µs`，提速 `7.42×`（缩短 `86.5%`）**，CPU 中断占用率由 `5.45%` 降至 `0.73%`（降低 `4.72` 个百分点）：

1. **SRAM 零等待取指且零跨区跳板**：LH32M0G3x 复位默认 `FLASH_CTRL.CACHE_EN = 1`（关闭 Flash Cache），32 MHz 下从 Flash 取指与访问常量池存在等待周期；迁入 `0x20000001` SRAM 且 `.map` 验证无任何 `Long Thumb to Thumb Veneer` 跳回 Flash，取指与常量池全部零等待完成。
2. **消除函数调用与外设库分支开销**：对照组在一次中断内执行了 4 次 Flash 库函数调用（`LHL_GPIO_WritePin × 2`、`LHL_ADC_PollForConversion`、`LHL_ADC_GetData`），带来压栈/出栈、`BL` 跳转与参数分支判断；实验组单指令直写 `pGPIO0->OSET` / `OCLR`、直读 `pADC->ADC_STATUS_0` / `ADC_DATA_0`，整段仅耗约 30 个时钟周期（已含访问 APB2 总线上 `pADC` 的硬件周期）。

---

## 七、复现步骤

1. 打开 `KEIL/ISR_RAMCode_Speed_Test.uvprojx`，在 `lh32m0xx_lhl.h` 中将 `USE_RAM_ISR` 设为 `0`（对照组）或 `1`（实验组），执行 Rebuild 并烧录复位。
2. 串口（`115200-8N1`）确认启动横幅中 `Mode`、`ADC0_IRQHandler` 地址（`0x0800xxxx` / `0x20000001`）与每秒 `rate ≈ 7812~7813 Hz`。
3. Saleae Logic 2 连接 `CH7` → `P0.0`（共地），以高数字采样率（建议 ≥ 100 MS/s，最高 500 MS/s）在 `CH7` 上升沿触发抓波，观察 `Period`、`T_low`、`Positive Pulse Width` 与 `Duty`。
