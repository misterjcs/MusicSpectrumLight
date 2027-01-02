# 音乐频谱灯 · STM32F103C8T6

一根 **96 颗 WS2812 螺旋灯柱** + **INMP441 数字麦克风** 构成的桌面音乐频谱灯：实时采集音频做 256 点 FFT，驱动灯柱以瀑布、分频段柱、重力球三种频谱灯效随音乐律动，另有一个免 FFT 的时域响度表和常亮、流动两种氛围模式；单颗按键完成全部操作，参数掉电保存。

- MCU：STM32F103C8T6（72 MHz，64 KB Flash / 20 KB SRAM，LQFP48）
- 显示：WS2812 × 96（每圈 6 颗 × 16 圈，螺旋缠绕，GRB）
- 采集：INMP441 全向数字麦克风（I2S，3.3 V）
- 交互：单颗按键，**电容触摸模块（TTP223）或普通轻触按键均可**（单 / 双 / 长 / 超长按）
- 固件：裸机 C99（CMSIS，无 RTOS），PlatformIO 构建，**v4.24.1**

> **文档说明**：本 [`README`](README.md)、[`CHANGELOG`](CHANGELOG.md) 与[发布说明](releases/v4.24.1/RELEASE_NOTES.md)由 AI 助手（WorkBuddy）依据源码与开发记录整理生成、经作者审核；硬件方案、固件实现与实测数据均来自作者。

## 实物效果

| 套上灯罩点亮 | 裸灯柱与底座（未装外壳） |
|---|---|
| <img src="docs/images/01_dune_lamp_lit.jpg" width="330" alt="实物照片：套上沙丘灯罩点亮"> | <img src="docs/images/02_led_column_bare.jpg" width="330" alt="实物照片：84 颗 WS2812 螺旋灯柱与底座"> |

- 左：套上 3D 打印「沙丘」灯罩后的点亮效果（彩色渐变 + 柔光波浪纹）；右：84 颗 WS2812 沿柱面螺旋缠绕（每圈 6 颗 × 14 圈）立在底座上，未装灯罩时可直接看到灯珠排列与色温 / 配色变化。
- 结构件来源与打印文件见 [2.4 结构件与 3D 打印](#24-结构件与-3d-打印)。

**演示视频**：安装完成后实测，**多巴胺配色 · 频谱1（瀑布）**，时长 18 s，720 × 1280，H.264 + AAC，约 1.1 MB。

[<img src="docs/images/03_demo_video_poster.jpg" width="300" alt="演示视频封面：安装完成后，多巴胺配色，频谱1 瀑布">](docs/video/demo_dopamine_spectrum1.mp4)

点击封面播放（或打开仓库中的 [`docs/video/demo_dopamine_spectrum1.mp4`](docs/video/demo_dopamine_spectrum1.mp4)，GitHub 网页内可直接播放；也可在 [Release 附件](https://github.com/misterjcs/MusicSpectrumLight/releases/tag/v4.22.0) 页查看）。

## 1. 项目概述

### 1.1 功能与模式

双击循环切换 6 种模式：

| 顺序 | 模式 | 说明 |
|---|---|---|
| 1 | 常亮 | 整柱常亮，6 种色温 / 配色可选，彩色沿柱高渐变 |
| 2 | 流动 | 彩色：色相约 5.76 s 沿螺旋流动一圈；白色：一条暗谷带约 2.4 s 扫过，首尾闭合无跳变 |
| 3 | **响度 · 音量表**（v4.24.0 新增） | 免 FFT：直接对 PCM 帧算时域 RMS 当总响度（Parseval 定理下与全频段频谱能量等价），整圈 6 颗同亮显示一根 16 圈单柱；**在线自适应底噪**（最小统计法 + 噪声峰值包络 + 绝对阈值兜底），环境变化自动跟随；大音量下按滑动 min/max 窗口贴合真实动态范围，柱体不起零；包络上升 80 ms / 下降 200 ms |
| 4 | **频谱1 · 瀑布** | 6 频段 × 16 行：列 = 低→高 6 个对数频段（约 69 Hz ~ 4.29 kHz），行 = 时间历史；每 55 ms 上移一行（约 0.88 s 历史），越旧越暗；自适应量程（真峰值保持 + 3 s 慢落）+ 相对峰值 1/3 门限拉开层次，底圈始终保持约 20% 微亮基础亮灯；只在步进出新行（或配色 / 亮度档变化）时重绘刷新灯带（约 18 Hz），不重发相同画面 |
| 5 | **频谱2 · 6 根分频段柱**（v4.24.0 重做） | 一圈 6 颗 = 6 根竖直频段柱，每根独立套用单柱全套算法（中值滤波 / 噪声门 / 独立自适应量程 / 对数映射 / 低端迟滞 / 包络 / 峰值环 / 基础亮灯），只是信号源换成各自频段的 FFT 值；彩色配色按列取色（与频谱1 一致）；包络上升 80 ms / 下降 200 ms，噪声门关门延时 600 ms |
| 6 | **频谱3 · 重力球** | 6 频段各占一列，每列一颗球：目标高度 = 频段电平 × 200%（钳位柱顶），回落时按 g = 80 圈/s² 自由落体、触底按恢复系数 0.45 弹跳，带余晖拖尾；落底保持约 20% 常亮 |

6 种配色（单击循环）：暖白 3000K → 中性白 4500K → 冷白 6500K → 彩虹 → 马卡龙（6 色）→ 多巴胺（5 色）。白色配色下频谱用色温显示，彩色配色按列（频段）或高度取色。

### 1.2 按键操作（单颗按键，PB0）

| 手势 | 判定 | 功能 |
|---|---|---|
| 单击 | 按下 < 0.9 s，松开后等 0.35 s 双击窗口超时确认 | 配色循环 |
| 双击 | 两次按下间隔 < 0.35 s | 模式六态循环 |
| 长按 | 按住 0.9 ~ 3.5 s 后松开生效 | 亮度 5 档循环：20 / 40 / 60 / 80 / 100 % |
| 超长按 | 按住 ≥ 3.5 s 即时生效 | 灯带总开关（熄灯 / 点亮） |

- 每次手势只触发一个事件，互不串扰；熄灯状态下任意手势先点亮。
- 按键为低电平有效（PB0 内部上拉）：接 TTP223 电容触摸模块输出，或直接接一颗轻触按键到 GND，两者通用、无需改固件。
- 板载 PC13 指示灯做事件应答（单击 1 闪 / 双击 2 闪 / 长按 3 闪 / 超长按 4 闪，各 100 ms），无串口也能核对按键识别。
- 配色、模式、亮度、熄灯状态写入 Flash 双备份区，掉电保持；落盘做了**延迟合并**（手势只标记脏位，距上次手势 1.5 s 才写 Flash，内容未变则跳过）——F103 擦一页 Flash 约 20 ms，期间 CPU 被硬件 stall、音频中断全被阻塞，合并后连点配色 / 连切模式只擦 1 次。

### 1.3 关键指标（v4.24.1）

| 项目 | 数值 |
|---|---|
| 采样 / FFT | 17,578 Hz 原始采样 → 2:1 抽取 8,789 Hz → 256 点 FFT（34.33 Hz/bin），滑窗 hop 44 → **≈ 200 帧/s** |
| 显示刷新 | 频谱2 / 频谱3 / 响度 200 Hz（5 ms），与 FFT 内容帧同频；频谱1 随瀑布步进约 18 Hz（不重发相同画面）；整帧发送约 2.7 ms，DMA 后台完成 |
| 主循环 | 实测约 200 次/s，单次 FFT ≈ 2 ms（SRAM 执行）；**响度模式跳过 FFT**，只做 256 点整数 RMS |
| 资源 | Flash 18,700 B（28.5 %），RAM 9,888 B（48.3 %），另有 688 B FFT 热代码常驻 SRAM |
| 可靠性 | IWDG 2 s、麦克风自检 / 断流恢复、Flash CRC32 双备份、分级串口日志 |

## 2. 硬件方面

### 2.1 物料清单（BOM）

| 部件 | 数量 | 备注 |
|---|---|---|
| STM32F103C8T6 最小系统板（BluePill 等，含 8 MHz 晶振与 3.3 V LDO） | 1 | SWD 下载，PA9 引出串口日志 |
| INMP441 数字麦克风模块 | 1 | 3.3 V 供电，I2S 输出（L/R 选声道） |
| WS2812 5 V 灯珠 / 灯带 | 96 | 每圈 6 颗 × 16 圈，螺旋绕在圆柱外壁 |
| 按键（二选一）：TTP223 单通道电容触摸模块 **或** 普通轻触按键 | 1 | 均接 PB0–GND、低电平有效；触摸模块为点动输出（未触摸为高），轻触按键直接短接到 GND（内部上拉） |
| 2N7002 N 沟道 MOSFET + 2.2 kΩ / 10 kΩ / 330 Ω 电阻 | 各 1 | WS2812 数据电平转换，见 2.3 |
| ST-Link V2（SWD） | 1 | 烧录与调试 |
| USB-TTL 3.3 V 串口模块 | 可选 | 查看 PA9 日志（115200-8N1） |
| 3D 打印结构件：灯罩 + 接线底座 | 各 1 | 灯罩按 [2.4](#24-结构件与-3d-打印) 的 MakerWorld 模型打印；接线底座见 [`docs/3d/base_wiring_mount.3mf`](docs/3d/base_wiring_mount.3mf) |
| 5 V 电源 | 1 | 灯带独立供电、与 MCU 共地；电源容量按灯珠手册与全亮电流留余量。**本方案实物未接储能电容**（直接供电，见 [2.3](#23-关键设计说明)；如全亮瞬间有闪烁可自行在灯带近端并 470~1000 µF 电解电容，属可选改进） |

### 2.2 接线表

| 信号 | MCU 引脚 | 外设 / 模式 | 说明 |
|---|---|---|---|
| INMP441_WS | PB12 | GPIO 输出 | 每 32 bit 槽翻转一次，Fs = 17,578 Hz |
| INMP441_SCK | PB13 | SPI2_SCK（复用推挽） | 1.125 MHz（PCLK1 36 MHz / 32），连续时钟 |
| INMP441_SD | PB15 | SPI2_MOSI（1 线双向只收） | 16 bit 样本位于槽 bits23..8，右移 8 位提取 |
| INMP441_L/R | GND 或 VDD | — | **必须接 GND 或 VDD，悬空 = 无输出**；固件双槽都收并自动跟踪有数据的声道 |
| INMP441_VDD | 3.3 V | — | 勿接 5 V |
| WS2812_DIN | PA7 | SPI1_MOSI | 经 2N7002 同相电平转换后到 DIN，见 [2.3](#23-关键设计说明) |
| WS2812_5V | 外部 5 V | — | 勿从 MCU 取电，与 MCU 共地 |
| TCH / KEY | PB0 | GPIO 输入（内部上拉） | 接触摸模块输出或轻触按键一端（另一端 GND），按下 = 低电平；PB1 悬空未用 |
| DBG_TX | PA9 | USART1_TX | 115200 日志（可选） |
| LED_STATUS | PC13 | GPIO 开漏输出 | 板载 LED，低有效 |
| SWDIO / SWCLK | PA13 / PA14 | SWD | 烧录调试（固件用 JTAG-DP Disabled + SW-DP Enabled，SWD 始终可用） |

### 2.3 关键设计说明

**麦克风：SPI2 模拟 I2S**。本板 MCU 的 I2S 扩展寄存器（`SPI2->I2SCFGR/I2SPR`）写入恒读 0，没有可用 I2S 外设。改用 SPI2 普通模式构造 I2S 时序：

- PB13 输出 1.125 MHz 连续 SCK（`DMA1_Channel5` 循环写 1 个哑元半字维持时钟，不产生 MOSI 输出）；
- PB15 配置为 1 线双向只收（`BIDIMODE=1, BIDIOE=0`，即 MOSI 引脚当数据输入）；
- PB12 由 `DMA1_Channel4` 每收满 2 个半字（32 bit 槽）的 TC 中断翻转一次 WS；
- 得 Fs = 1.125 MHz / 64 = **17,578.125 Hz**；实测该麦槽内位序为 `sample = (int16_t)(slot >> 8)`。

**WS2812：SPI1 + DMA 码流**。SPI1 工作在 9 MHz（PCLK2/8），每个 WS2812 位用 12 个 SPI bit 表示：

| WS 位 | SPI 码流 | 高 / 低电平时间 |
|---|---|---|
| 0 | `111100000000b` | 0.444 µs / 0.889 µs |
| 1 | `111111110000b` | 0.889 µs / 0.444 µs |

- 每像素 3 字节 GRB × 12 = 36 字节，96 颗 = 3,072 字节，帧尾 72 字节 `0x00`（64 µs 复位低），`DMA1_Channel3` 搬运，主循环后台完成发送；
- 查表编码（256×12 B 码表）+ 4 字节对齐缓冲，整帧编码约 0.05 ms；
- 帧首第 1 个码元少发 1 个高比特（0 码 3 高 / 1 码 7 高），补偿 SPI 启动首个码元被拉长的瞬态，消除低亮度下首颗灯珠偶发突亮。

**电平转换**：PA7 经 2N7002 共栅极同相变换（G = 3.3 V，S = PA7 且 10 kΩ 下拉，D 经 2.2 kΩ 上拉 6 V 后串 330 Ω 到 DIN）。实板为 6 V 上拉，复刻时也可按所用灯珠 VIH 选 5 V 上拉，保证高电平不低于灯珠 VIH 即可。

**DMA1 通道分配（无冲突）**：

| 通道 | 用途 | 优先级 |
|---|---|---|
| Ch3 | SPI1_TX → WS2812 位流 | Medium（让 Ch4 优先，避免发灯期间丢采样） |
| Ch4 | SPI2_RX → 麦克风 32 bit 槽 | Very High |
| Ch5 | SPI2_TX → 麦克风哑元时钟 | Very High |

**供电**：WS2812 5 V 独立供电、与 MCU 共地；实测 96 颗全亮时板载 3.3 V 会被拉低，因此灯带电源需单独走线。**本方案实物未接储能电容**，5 V 电源直接给灯带供电（作者实板即如此工作）；若在 100 % 亮度全白或低频重音处出现闪烁、灯色偏暗，可在灯带 5 V 与 GND 之间近端并 470~1000 µF 电解电容、加粗供电走线（可选改进，非必需）。INMP441 由 3.3 V 供电，SCK / WS / SD 三线与 MCU 需实测导通，SD 建议直接从焊盘飞线。

**Flash 参数区**：占用最后两页 `0x0800FC00` / `0x0800FE00`（各 1 KB）；链接脚本 [`ld/STM32F103C8TX_FLASH.ld`](ld/STM32F103C8TX_FLASH.ld) 将程序区限制为 62 KB。

### 2.4 结构件与 3D 打印

| 部件 | 文件 / 来源 | 说明 |
|---|---|---|
| 灯罩（外壳） | MakerWorld **「沙丘」台灯套装版**（作者 JustPrintIt，2025-04-03 发布）：<https://makerworld.com.cn/zh/models/1099397-sha-qiu-tai-deng-tao-zhuang-ban> | 原模型为配合 Bambu Lamp Kit 001 设计；本项目用其打印灯罩套在 96 颗灯柱外，波浪纹让光带出柔和的沙丘纹理（见[上方实物效果图](#实物效果)）。**模型文件与许可协议以 MakerWorld 页面为准，本仓库不再分发其文件**，打印请前往原页面下载 |
| 接线底座 | [`docs/3d/base_wiring_mount.3mf`](docs/3d/base_wiring_mount.3mf)（作者自绘，3MF，标题「频谱灯」） | 外形约 Ø70 mm × 高 18 mm（Z 0 ~ 18 mm，含 0.5 mm 打印底边），装在灯柱底部用于支撑灯柱、收纳麦克风 / 电源与灯带接线；PLA 常规 0.2 mm 层高打印即可 |

装配顺序：底座接好麦克风与灯带线 → 96 颗灯柱固定在底座上 → 盖上「沙丘」灯罩 → 上电（灯带 5 V 与 MCU 共地）。

> 许可提醒：本仓库根 [`LICENSE`](LICENSE)（MIT）适用于本项目固件源码、文档与作者自绘的接线底座；「沙丘」灯罩为第三方模型，遵循其 MakerWorld 页面标注的许可，不在 MIT 授权范围内。

## 3. 软件方面

### 3.1 架构与目录

```mermaid
flowchart TB
    subgraph HW["硬件"]
        MIC["INMP441 数字麦克风"]
        KEY["按键（触摸模块 / 轻触）"]
        LED["WS2812 螺旋灯柱 96 颗"]
    end
    subgraph BSP["bsp 板级层"]
        I2S["bsp_i2s：SPI2 模拟 I2S + DMA"]
        WSB["bsp_ws2812：SPI1 + DMA"]
        CLK["bsp_clock / gpio / uart"]
    end
    subgraph MW["drivers / middleware"]
        INMP["inmp441：2:1 抽取 + 滑窗"]
        FFT["fft_q15：256 点 FFT + 频段"]
        KEYM["key：四手势识别"]
        PARAM["param：Flash 双备份 + CRC32"]
        WDT["wdt：IWDG + 复位计数"]
    end
    subgraph APP["app 业务层"]
        MAIN["app_main：状态机 + 按键 + 渲染调度"]
        SPEC["app_spectrum：频谱1 / 2 / 3 / 响度"]
        LIGHT["app_light：常亮 / 流动"]
    end
    MIC --> I2S --> INMP --> FFT --> SPEC --> WSB --> LED
    KEY --> CLK --> KEYM --> MAIN
    MAIN --> SPEC
    MAIN --> LIGHT --> WSB
    MAIN --> PARAM
    MAIN --> WDT
```

| 路径 | 职责 |
|---|---|
| [`include/board_config.h`](include/board_config.h) | 唯一硬件 / 业务配置入口：版本号、引脚、采样与 FFT 参数、WS2812 参数、时序阈值、Flash 参数页地址 |
| [`src/main.c`](src/main.c) | 入口：时钟 → GPIO → UART → IWDG → `app_init()`，主循环 `app_poll()` + 健康检查喂狗 |
| [`src/bsp/`](src/bsp/) | `bsp_clock`（HSE×9=72 MHz、SysTick 1 ms）、`bsp_gpio`、`bsp_uart`、`bsp_i2s`（SPI2 模拟 I2S + 槽中断）、`bsp_ws2812`（SPI1 + DMA 发送） |
| [`src/drivers/`](src/drivers/) | `inmp441`（滑窗、抽取、就绪帧）、`ws2812`（像素缓存、配色、Gamma、查表编码） |
| [`src/middleware/`](src/middleware/) | `fft_q15`（定点 FFT + 频段聚合 + 汉宁窗表）、`key`（按键四手势）、`param`（双备份参数页）、`wdt`（看门狗）、`log`（分级日志） |
| [`src/app/`](src/app/) | `app_main`（状态机、渲染调度、手势动作、自检/故障）、`app_spectrum`（频谱1/2/3、响度）、`app_light`（常亮/流动）、[`spectrum_tone_table.inc`](src/app/spectrum_tone_table.inc)（亮度档明暗映射表） |

### 3.2 数据链路

```mermaid
flowchart LR
    A["INMP441<br/>1.125 MHz SCK<br/>17,578 Hz"] --> B["2:1 抽取<br/>8,789 Hz"]
    B --> C["256 点滑窗<br/>hop 44<br/>≈200 帧/s"]
    C --> D["去直流 + 汉宁窗<br/>256 点 Q15 FFT"]
    D --> E["幅度 → 6 个对数频段<br/>频段平均 × 粉噪补偿"]
    E --> F["中值 / 底噪 / 增益<br/>对数映射 / 对比度<br/>按 dt 包络"]
    C --> R["响度模式: 时域 RMS<br/>(免 FFT, Parseval 等价)"]
    R --> F2["自适应底噪 + 噪声门<br/>滑动 min/max 窗口"]
    F --> G["频谱1 瀑布 / 频谱2 六柱 / 频谱3 重力球"]
    F2 --> G2["响度 单柱音量表"]
    G --> H["亮度档补偿<br/>Gamma 反查"]
    H --> I["WS2812 SPI 码流<br/>200 Hz 刷新"]
```

**关键实现：**

- **采样与滑窗**（[`bsp_i2s.c`](src/bsp/bsp_i2s.c) / [`inmp441.c`](src/drivers/inmp441.c)）：DMA 环形缓冲 512 样本（约 29 ms）；`inmp441_poll()` 2:1 平均抽取到 8,789 Hz，写入 256 点环形滑窗；每推进 `CFG_FFT_HOP=44` 个新样本输出一帧（帧率 8,789/44 ≈ 199.75 Hz，与 200 Hz 显示刷新同频）。
- **FFT**（[`fft_q15.c`](src/middleware/fft_q15.c)）：Q15 基 2、汉宁窗、块浮点防溢出；int32 蝶形工作区 + 级内惰性移位 + 无饱和分支；函数放 `.ramfunc`（SRAM）执行，`-O2` + 函数级 `#pragma GCC optimize("O3")`，单次约 2 ms。频段边界 `s_band_edge={2,4,7,15,30,62,126}`（约 69 Hz ~ 4.29 kHz），粉噪补偿 `s_band_pink={100,100,105,115,130,155}%`（见 [`fft_tables.inc`](src/middleware/fft_tables.inc)）。
- **频谱 1 / 3 共用频段电平链**（[`app_spectrum.c`](src/app/app_spectrum.c) 的 `band_levels_update`）：3 帧中值去尖峰 → 减各频段底噪基线 `s_noise_floor[6]={2800,1500,1500,850,350,100}` → 逐段增益 `s_band_gain[6]={100,100,120,150,200,300}` → 共享自适应量程（全频段最大值的真峰值保持 + 3 s 慢释放，下限 2500）→ 相对峰值 1/3 门限 + 对数映射（`[峰值/3, 峰值]` 铺到 0..240，最小跨度 3 八度、低端死区 64）→ **按 dt 积分的非对称包络**（起 35 ms / 落 180 ms，与帧率无关）。
- **频谱 1 瀑布**：`s_hist[16][6]` 每 55 ms 整体上移一行并写入新电平；列 = 频段（低→高），行 0 最新，顶部按 0.53 衰减。只有步进出新行（或配色 / 亮度档变化）才重绘并刷新灯带（约 18 Hz），中间的 200 Hz 内容帧只推进电平链（包络 / 峰值积分与帧率无关）。
- **频谱 2 六根分频段柱**（v4.24.0 重做，原为全频段平均的单柱）：每根柱一个频段的 FFT 值 → 通用柱体链 `bar_ch_update()`：3 帧中值 → 噪声门双阈值迟滞（floor±180，关门延时 600 ms）→ 减各频段定值底噪 → 逐段增益 → 独立自适应量程（真峰值保持，下限 700 保证小声人声可见）→ 对数映射 `[峰值/4, 峰值]` → 低端迟滞（>70 亮 / <40 灭）→ 包络（上升 80 ms / 下降 200 ms）→ Q8 亚级柱高 + 底 0.66× 顶 1.0× 渐变；峰值环按 g = 8 圈/s² 自由落体，顶到柱顶后保持 250 ms 再下落。
- **响度模式**（v4.24.0 新增）：时域 RMS（`isqrt32(Σ(x²>>8))`，满幅不溢出、钳位到 uint16）替代 FFT → 同一套 `bar_ch_update()`，但底噪改为**在线自适应**：最小统计法（250 ms 子窗 × 8 = 2 s 滑动最小，无偏补偿 ×150%，下降快 0.5 s / 上升极慢 30 s，音乐期间冻结）+ **噪声峰值包络**（门限要挡住噪声峰值而不只是最安静瞬间）+ **绝对阈值兜底**（仿 FastLED PR #2322：静音判断不能只依赖自适应估计）；门限 = `max(底噪×2.0, 包络×1.10)` 且不低于绝对下限。映射窗口额外跟踪"近期最小值" `win_lo`（下降 300 ms / 上升 2 s，钳位在 `[峰值/4, 峰值×0.84]`），窗口收窄时输出下限抬到 4 圈——大音量/压缩音乐下窗口自动贴合真实动态范围，柱体行程从约 2.3 圈放大到 6.3 圈且不起零。
- **量程双速释放**（仅响度 / 频谱2，各自独立量程）：信号低于峰值 ×0.25（已落在相对门限之下、映射输出本来就是 0 的背景区）时，量程释放时间常数从 3 s 改为 800 ms——音量骤降后 1~2 秒重新收拢，而不是暗上近 10 秒；其余情况仍是 3 s 慢释放。频谱1 / 3 是 6 频段**共享**峰值，双速会让释放速度随 `fmax` 在阈值附近波动而反复切换、实灯表现为 6 列整体抖动，因此频谱1 / 3 恒用 3 s 慢释放（v4.24.1 实灯反馈后撤回）。
- **频谱 3 重力球**：6 列各一球，目标高度 = 频段电平；下落按 g = 80 圈/s²、触底恢复系数 0.45、速度 < 0.23 圈/s 即停；余晖按 dt 指数衰减（τ = 101 ms）；球在空中保持高亮、贴地后随电平变暗直至熄灭。
- **亮度档补偿与 Gamma**：`s_tone_tab[5][256]` 按 20/40/60/80/100 % 亮度档做明暗对比补偿，再经 `ws2812_gamma_encode()` 反查 gamma 表编码，使视觉亮度近似线性于等级。
- **渲染与刷新调度**（[`app_main.c`](src/app/app_main.c)）：音频链路只产生内容（`s_render_dirty`）；`render_frame()` 在各模式中统一消费脏标记并触发一次 `ws2812_refresh()`；`ws2812_is_busy()` 时直接返回不丢帧。频谱2 / 3 / 响度每个内容帧都会变化，按 200 Hz 刷新；频谱1 的画面只在瀑布步进（55 ms）时变化，`app_spectrum_update()` 返回"本次是否产生新画面"（新行 / 配色或亮度档变化 / 切换后首帧），没有新画面时不重绘也不刷新（约 18 Hz），避免每 5 ms 重发同一帧。频谱模式没有内容帧时不刷屏，断流 200 ms 时按 200 Hz 喂全 0 让柱高 / 峰值 / 球自然回落（补零限流用独立时刻，不依赖刷新节流）。

### 3.3 状态机与可靠性

```mermaid
stateDiagram-v2
    [*] --> INIT
    INIT --> SELF_TEST : 频谱模式
    INIT --> RUN : 常亮 / 流动
    SELF_TEST --> RUN : 800 ms 内收到 ≥10 帧
    SELF_TEST --> FAULT : 800 ms 无数据
    RUN --> FAULT : 频谱模式下断流 / 断链
    FAULT --> SELF_TEST : 3 s 后重试（重试次数 1~2）
    FAULT --> SAFE : 重试 3 次仍失败
    SAFE --> SELF_TEST : 双击切换到频谱
    SAFE --> RUN : 双击切换到常亮 / 流动
```

- **自检**：切到频谱模式先重置 I2S 与麦克风滑窗，800 ms 内收到 ≥ 10 帧即通过。
- **故障**：FAULT 清屏熄灭；3 s 后重初始化 I2S + 麦克风状态再自检，失败 3 次进入 SAFE。
- **安全模式**：仅将亮度限制在 ≤ 40 %，不锁死功能与配色（短按 / 长按仍有效）；由 `wdt_safe_mode_required()` 独立判定。
- **看门狗**：IWDG 2 s（LSI 40 kHz / 64 × 1250）；主循环健康检查失败时不喂狗；`DBGMCU->CR |= DBG_IWDG_STOP` 使 SWD halt 时不误复位；复位原因与连续 IWDG 复位次数存 `.noinit`（掉电不清），连续 3 次 IWDG 复位进入 SAFE 限亮。
- **参数存储**：`magic + version + seq + body + CRC32`，A/B 双页交替写入（16 bit 半字编程），任一份有效即可恢复；模式号越界自动回落常亮；落盘延迟合并（见 [1.2](#12-按键操作单颗按键pb0)）。
- **日志**：PA9 单向输出，`[级别][标签] 内容`，中断 + 256 B 环形缓冲不阻塞主循环；`LOG_LEVEL=2`（E/W/I）。

### 3.4 可调参数一览

| 位置 | 参数 | 默认 | 作用 |
|---|---|---|---|
| [`board_config.h`](include/board_config.h) | `WS2812_COUNT` / `WS2812_PER_TURN` | 96 / 6 | 灯珠总数与每圈颗数（须整除；`CFG_FFT_BANDS` 必须等于每圈颗数，编译期 `#error` 校验） |
| [`board_config.h`](include/board_config.h) | `CFG_FFT_N` / `CFG_FFT_HOP` | 256 / 44 | FFT 点数与滑窗步进（帧率 = 8789 / hop） |
| [`board_config.h`](include/board_config.h) | `CFG_MIC_RING_SIZE` | 512 | 采样环形缓冲（2 的幂） |
| [`board_config.h`](include/board_config.h) | `WS2812_REFRESH_MS` | 5 | 显示刷新周期（200 Hz） |
| [`board_config.h`](include/board_config.h) | `PIN_*` | 见 [2.2](#22-接线表) | 改接线只改这里 |
| [`app_spectrum.c`](src/app/app_spectrum.c) | `s_noise_floor[6]` / `s_band_gain[6]` | 见 [3.2](#32-数据链路) | 各频段底噪门限 / 增益均衡（按实测环境标定） |
| [`app_spectrum.c`](src/app/app_spectrum.c) | `WATERFALL_STEP_MS` | 55 | 瀑布滚动间隔 |
| [`app_spectrum.c`](src/app/app_spectrum.c) | `BAND_ATTACK_TAU_MS` / `BAND_RELEASE_TAU_MS` | 35 / 180 | 频段包络时间常数（ms，按 dt 与帧率无关） |
| [`app_spectrum.c`](src/app/app_spectrum.c) | `BAR_TAU_UP_MS` / `BAR_TAU_DN_MS` / `BAR_PEAK_HOLD_MS` | 80 / 200 / 250 | 柱体包络（上升 / 下降）与峰值保持 |
| [`app_spectrum.c`](src/app/app_spectrum.c) | `BAR_GATE_HOLD_MS` / `BAR_GATE_HYST` | 600 / 180 | 噪声门关门延时与迟滞 |
| [`app_spectrum.c`](src/app/app_spectrum.c) | `LOUD_GATE_OPEN_PCT` / `LOUD_GATE_OPEN_MS` / `LOUD_PEAK_ENV_*` / `LOUD_GATE_ABS_*` | 200 / 70 / 见源码 / 5500·3500 | 响度模式自适应噪声门限（门限系数、开门持续、噪声峰值包络、绝对下限兜底） |
| [`app_spectrum.c`](src/app/app_spectrum.c) | `LOUD_WIN_*` / `LOUD_TAU_UP_MS` / `LOUD_TAU_DN_MS` | 见源码 / 80 / 200 | 响度模式滑动窗口与包络 |
| [`app_spectrum.c`](src/app/app_spectrum.c) | `BAR_FAST_REL_RATIO_Q8` / `BAR_FAST_RELEASE_TAU_MS` | 64 / 800 | 量程双速释放（背景区快放；仅响度 / 频谱2，频谱1 / 3 恒 3 s） |
| [`app_spectrum.c`](src/app/app_spectrum.c) | `GRAV_G_Q8` / `GRAV_BOUNCE_NUM` / `GRAV_TRAIL_TAU_MS` | 20480 / 116 / 101 | 重力球加速度 / 弹性 / 余晖 |
| [`fft_tables.inc`](src/middleware/fft_tables.inc) | `s_band_edge[7]` / `s_band_pink[6]` | 见 [3.2](#32-数据链路) | 频段边界与粉噪补偿 |
| [`board_config.h`](include/board_config.h) | `CFG_AUDIO_TEST_SIGNAL` | 关闭 | 打开后用内部合成三音测试信号（约 225 / 900 / 2700 Hz 三角波，轮换门控）绕过麦克风验证显示链路 |

### 3.5 性能优化要点（v4.18.0 起）

- 200 Hz 内容帧与 200 Hz 刷新统一：`process_audio()` 只算 FFT + 频段并置脏标记，`render_frame()` 统一消费并刷新，`ws2812_is_busy()` 时整帧跳过不丢内容。
- FFT 重写 + `.ramfunc`（链接脚本新增 `.ramfunc > RAM AT> FLASH`，`app_init()` 拷贝）+ `-O2`：单次 6.0 ms → 约 2.0 ms。
- WS2812 编码由逐字节拼接改为查表 + 4×uint32 直接拷贝：约 1.1 ms → 约 0.05 ms；发送期间只清帧尾复位区。
- 时序相关参数（包络、余晖、峰值下落）一律按 `dt` 积分，帧率变化不影响观感。

## 4. 复刻说明

### 4.1 步骤

1. **备料**：按 [2.1](#21-物料清单bom) 的 BOM 采购；灯带按 96 颗剪好，绕柱时保证序号沿螺旋自下而上递增、每圈 6 颗。3D 打印件：[`docs/3d/base_wiring_mount.3mf`](docs/3d/base_wiring_mount.3mf)（接线底座）与 [2.4 节](#24-结构件与-3d-打印)链接的 MakerWorld「沙丘」灯罩。
2. **接线**：按 [2.2 接线表](#22-接线表) 接线。重点检查：INMP441 的 **L/R 必须接 GND 或 VDD**（悬空无输出），VDD 只接 3.3 V；WS2812 数据经 2N7002 电平转换到 PA7；灯带 5 V 独立供电并与 MCU 共地；按键接 PB0–GND（电容触摸模块或普通轻触按键均可）。
3. **准备环境**：VS Code + PlatformIO IDE 插件（推荐扩展见 [`.vscode/extensions.json`](.vscode/extensions.json)），或命令行 `pip install platformio`。已验证组合：PlatformIO 6.1.18、平台 `ststm32` 20.1.0、`arm-none-eabi-gcc` 7.2.1。
4. **编译**：
   ```bash
   pio run
   ```
   产物：`.pio/build/bluepill_f103c8/firmware.bin`（也可直接用 [`releases/v4.24.1/`](releases/v4.24.1/) 下的固件或 [Release 附件](https://github.com/misterjcs/MusicSpectrumLight/releases/tag/v4.24.1) 里的 `.bin`，写入地址 `0x08000000`）。
5. **烧录**：ST-Link 接 SWDIO(PA13) / SWCLK(PA14) / GND / 3.3 V：
   ```bash
   pio run -t upload
   ```
   若用串口 Bootloader：`platformio.ini` 的 `upload_protocol` 改 `serial`，BOOT0 = 1 后复位再烧。
6. **上电检查**：接 USB-TTL 到 PA9（115200-8N1，仅 RX 与 GND 即可）看日志：
   ```text
   [I][APP] boot fw=4.24.1 hw=C8-I2S2-TOUCH-SPI wdt_cause=0 reset_cnt=0
   ```
7. **手势核对**：上电等约 0.6 s（触摸模块需自校准；用普通轻触按键无此等待，固件仍按 600 ms 屏蔽上电抖动），单击 / 双击 / 长按 / 超长按，PC13 应分别闪 1 / 2 / 3 / 4 次；切到频谱模式日志应出现 `self test PASS, mic frames=…`，随后灯柱随声音律动。
8. **按环境微调**（可选）：若安静时灯不灭或小声不亮，调整 [`app_spectrum.c`](src/app/app_spectrum.c) 的 `s_noise_floor[6]`；若灯珠数量或每圈颗数不同，改 [`board_config.h`](include/board_config.h) 的 `WS2812_COUNT` / `WS2812_PER_TURN`（须保持 `CFG_FFT_BANDS == WS2812_PER_TURN`）。

### 4.2 上板需确认的配置项

全部在 [`include/board_config.h`](include/board_config.h)：

1. `WS2812_COUNT` / `WS2812_PER_TURN`：默认 96 颗 / 每圈 6 颗；`WS2812_COUNT % WS2812_PER_TURN` 必须为 0。
2. `PIN_*` 引脚宏：实际接线不同时只改这里，业务层无裸端口号。
3. `CFG_KEY_TOUCH_ACTIVE_HIGH`：默认 0（低电平有效），电容触摸模块与普通轻触按键都适用；若所用触摸模块为高有效输出改为 1。
4. `CFG_IWDG_RELOAD`：默认 2 s（LSI 典型 40 kHz，偏差大时调整）。
5. `CFG_AUDIO_TEST_SIGNAL`：无麦克风时打开，用内部三音信号验证显示链路（见 [3.4](#34-可调参数一览)）。

### 4.3 常见问题

| 现象 | 排查 |
|---|---|
| 频谱模式不亮 / 日志 `INMP441 no data` | 检查 L/R 是否接 GND/VDD、VDD 是否 3.3 V、SCK(PB13)/WS(PB12)/SD(PB15) 是否导通；SD 建议从焊盘飞线 |
| 频谱不随声音变化但日志自检 PASS | 检查麦克风声道（固件自动跟踪）、遮挡麦克风拾音孔；必要时打开 `CFG_AUDIO_TEST_SIGNAL` 区分采集与渲染问题 |
| 安静时灯柱仍亮 / 小声不亮 | 调 `s_noise_floor[6]`（底噪门限）或 `s_band_gain[6]` |
| 首颗灯珠偶发闪亮 / 低亮度发白 | 确认 `WS2812_REFRESH_MS=5`、PA7 电平转换电阻 330 Ω 正常；固件已对帧首码元做补偿 |
| 灯带全亮时 MCU 复位 / 颜色偏暗 | 灯带 5 V 供电不足或被 3.3 V 共用拉低；灯带独立供电、加粗走线。本方案未接储能电容，若全亮瞬间仍偶发闪烁，可在灯带近端并 470~1000 µF 电解电容（可选） |
| 看门狗/安全模式 | 连续 3 次 IWDG 复位会限亮 40 %；上电重刷或断电清 `.noinit` 计数 |
| `Error: open failed` / `OpenOCD init failed`（烧录报错） | 多为 ST-Link 驱动或占用问题：关闭 CubeProgrammer/Keil 等占用程序；设备管理器中将 ST-Link 更新为 WinUSB 驱动（或用 Zadig 替换）；检查 SWD 接线与目标板 3.3 V 供电；无 NRST 时可按住 RESET 点上传再松开 |
| 串口无日志 | 仅接 PA9→USB-TTL 的 RX 与 GND；波特率 115200、8N1、无流控；不要接 RS232 电平 |

> **无麦克风联调**：在 [`board_config.h`](include/board_config.h) 打开 `#define CFG_AUDIO_TEST_SIGNAL` 后，`inmp441_poll()` 改用内部合成的三音测试信号（约 225 / 900 / 2700 Hz 三角波，轮换门控），可绕过 INMP441 单独验证 FFT → 频段 → 灯柱渲染链路；默认关闭。

## 5. 目录结构

```
MusicSpectrumLight/
├── README.md                        # 本文档
├── CHANGELOG.md                     # v4.1.0 ~ v4.24.1 完整开发与调参记录
├── LICENSE                          # MIT License（Copyright (c) 2026 misterjcs）
├── platformio.ini                   # PlatformIO 工程配置（bluepill_f103c8，ST-Link）
├── include/
│   └── board_config.h               # 唯一硬件/业务配置入口（引脚、参数、阈值、版本）
├── ld/
│   └── STM32F103C8TX_FLASH.ld       # 62 KB 程序区 + 末尾 2 KB 参数双备份区
├── docs/
│   ├── images/                      # 实物照片（点灯效果 / 裸灯柱与底座 / 演示视频封面）
│   ├── video/demo_dopamine_spectrum1.mp4  # 实测演示视频（多巴胺配色 · 频谱1 瀑布）
│   └── 3d/base_wiring_mount.3mf     # 接线底座 3D 打印件（作者自绘，随 MIT 授权）
├── src/
│   ├── main.c                       # 入口：时钟/GPIO/UART/IWDG 初始化 + 主循环喂狗
│   ├── bsp/                         # bsp_clock / gpio / uart / i2s / ws2812
│   ├── drivers/                     # inmp441（抽取+滑窗）/ ws2812（配色+Gamma+码流）
│   ├── middleware/                  # fft_q15 / key / param / wdt / log
│   └── app/                         # app_main 状态机 / app_spectrum / app_light
├── releases/
│   ├── v4.24.1/                     # 当前版本归档（固件 bin/elf、源码快照、SHA256、发布说明）
│   ├── v4.24.0/                     # 历史归档（响度模式 + 频谱2 六柱首发）
│   └── v4.23.16/ · v4.22.0/         # 更早归档
└── .vscode/extensions.json          # 推荐扩展（PlatformIO IDE）
```

> 目录总览：仓库首页可直接浏览 [`src/`](src/) · [`include/`](include/) · [`ld/`](ld/) · [`docs/`](docs/) · [`releases/v4.24.1/`](releases/v4.24.1/)。

## 6. 验证情况

- **编译**：PlatformIO 6.1.18 + ststm32 20.1.0 + arm-none-eabi-gcc 7.2.1，0 error / 0 warning；固件 `4.24.1` / `C8-I2S2-TOUCH-SPI`。
- **资源**：Flash 18,700 B（28.5 %）/ RAM 9,888 B（48.3 %），`.ramfunc` 688 B（v4.23.0 灯柱 84→96 颗扩容、v4.23.1~16 频谱观感迭代、v4.24.0 响度模式与六柱重做、v4.24.1 抗脚步修正与工程梳理后重编）。
- **上板验证**（v4.22.0 及此前版本）：
  - WS2812 整条 84 颗单色无杂色，帧首码元补偿后低亮度无首颗闪烁；
  - SPI2 模拟 I2S 采样链路闭环：槽计数约 35.16 k/s（Fs 17.58 kHz），滑窗 FFT 帧率实测约 200 FPS，`overrun=0`；
  - 频谱1 / 2 / 3 渲染、各手势、Flash 参数保存与回读、断流补 0、FAULT 重试、SAFE 限亮、频谱3 余晖按 dt 衰减（注入 200 运行 100 ms 后读回 75，理论 e⁻¹≈72）均已上板读 RAM 核对。
- **v4.24.0 读 RAM 实测**（ST-Link halt + dump，全程零溢出、帧率 199.8 Hz）：
  - 响度模式：安静环境 30/30 帧噪声门全关、柱体全灭（噪声点不亮）；小声音乐能顶开门（门限 6377）；大音量行程 6.3 圈、0/24 帧落零、底噪完全冻结不被音乐顶高；
  - 响度模式量程双速释放：一次峰值 12191 在约 2 秒内回落到 3530（改动前同幅度需约 10 秒）；
  - 全工程走查：修掉 `log2_q8(0)` 死循环隐患、Flash 擦除阻塞音频、RMS 溢出截断、底噪子窗全掉帧污染统计等 4 处。
- **v4.24.1 修正与走查**（详见 [CHANGELOG](CHANGELOG.md)）：
  - 响度模式抗脚步：41 s 逐帧 RMS 离线仿真定位到底噪估计塌陷，绝对下限 4000→5500 / 2500→3500、开门持续 70 ms，同一份数据开门 6 次 → **0 次**；幅度门限系数退回 2.0/1.25，小声音乐起柱不变；
  - 频谱1/3 去抖：共享峰值恒用 3 s 慢释放（撤回双速），双速只留独立量程的响度/频谱2；
  - 频谱1 渲染节流：只在瀑布步进（55 ms）/ 配色或亮度档变化时重绘刷新（约 18 Hz），中间 200 Hz 内容帧只推进电平链；
  - 走查修 3 处边界缺陷（首帧 dt 虚高、断流补零限流与刷新节流耦合、FAULT 清屏每轮 memset）+ 删死代码 `fft_q15_range_avg()`、统一 `paint_pixel()`。
- **未覆盖**：频谱2 / 频谱1 / 频谱3 的定值底噪 `s_noise_floor` 仍需按现场重标（响度模式已改为在线自适应）；未适配 C8 以外型号。

## 7. 版本与发布

- **当前版本**：`v4.24.1`（六态模式：常亮 / 流动 / **响度** / 频谱1 / **频谱2 六柱** / 频谱3；96 颗 / 16 圈）。
- **发布归档**：[`releases/v4.24.1/`](releases/v4.24.1/)（当前版本快照，已发布）
  - [`music-spectrum-light_v4.24.1_c8t6.bin`](releases/v4.24.1/music-spectrum-light_v4.24.1_c8t6.bin)、[`.elf`](releases/v4.24.1/music-spectrum-light_v4.24.1_c8t6.elf)、[`source_v4.24.1.zip`](releases/v4.24.1/source_v4.24.1.zip)、[`SHA256SUMS.txt`](releases/v4.24.1/SHA256SUMS.txt)、[`RELEASE_NOTES.md`](releases/v4.24.1/RELEASE_NOTES.md)
- **历史归档**：[`releases/v4.24.0/`](releases/v4.24.0/)（响度模式 + 频谱2 六柱首发）、[`releases/v4.23.16/`](releases/v4.23.16/)（五态模式，频谱2 单柱定版）、[`releases/v4.22.0/`](releases/v4.22.0/)（84 颗 / 14 圈终版）
- **源码仓库**：<https://github.com/misterjcs/MusicSpectrumLight>
- **GitHub Release**：<https://github.com/misterjcs/MusicSpectrumLight/releases/tag/v4.24.1>（已发布 2027-01-02）；上一发布页 <https://github.com/misterjcs/MusicSpectrumLight/releases/tag/v4.22.0>。
- **完整版本记录**：见 [CHANGELOG.md](CHANGELOG.md)。
- **设计参考**：频谱频段聚合 / 粉噪补偿 / 噪声门 / 快起慢落 / 2D GEQ 渲染思路参考了开源项目 [WLED](https://github.com/wled/WLED) 的 audioreactive 与 2DGEQ 实现，本工程为独立 C 语言实现（无浮点、全部定点）。

## 8. 许可

本项目固件源码、文档与作者自绘的 [`docs/3d/base_wiring_mount.3mf`](docs/3d/base_wiring_mount.3mf) 采用 **MIT License**，详见 [LICENSE](LICENSE)（Copyright (c) 2026 misterjcs）。

3D 打印灯罩来自 MakerWorld 第三方模型「沙丘」台灯套装版（作者 JustPrintIt），不随本仓库分发，其使用与再分发遵循原模型页面标注的许可。

文档说明：[`README.md`](README.md)、[`CHANGELOG.md`](CHANGELOG.md) 与 [`RELEASE_NOTES.md`](releases/v4.24.1/RELEASE_NOTES.md) 等说明材料由 **AI 助手（WorkBuddy）** 根据项目源码、调试记录与作者说明整理生成，并经作者审核；文中硬件连接、时序参数与实测数据均来自作者实板验证。
