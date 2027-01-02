#ifndef BOARD_CONFIG_H
#define BOARD_CONFIG_H

#include <stdint.h>

/* ============================================================================
 * board_config.h — 全工程唯一硬件与业务配置入口
 * 目标芯片: STM32F103C8T6 (LQFP48, 64KB Flash, 20KB SRAM, 72MHz)
 * 功能: INMP441 硬件 I2S2 麦克风 + WS2812 螺旋柱状灯带 + 电容触摸按键
 *
 * 硬件事实 (已按 STM32F103xB CMSIS 头文件及 RM0008 表59核对):
 *   C8 属 Medium-density，具备硬件 I2S2 (SPI2)，引脚固定无重映射:
 *   PB12=I2S2_WS, PB13=I2S2_CK, PB15=I2S2_SD。
 *
 * DMA1 通道分配 (无冲突):
 *   Channel4 = I2S2_RX/SPI2_RX   -> 循环接收 INMP441 数据流 (HT/TC 中断)
 *   Channel3 = SPI1_TX           -> 搬运 WS2812 位流到 SPI1->DR (TC 中断)
 * ============================================================================ */

/* ---------------------------- 固件版本 ---------------------------- */
#define FW_VERSION_MAJOR        4U
#define FW_VERSION_MINOR        24U
#define FW_VERSION_PATCH        1U
#define FW_VERSION_STR          "4.24.1"
#define HW_VERSION_STR          "C8-I2S2-TOUCH-SPI"

/* ---------------------------- 时钟树 ------------------------------
 * HSE 8MHz -> PLL x9 = SYSCLK 72MHz
 * AHB = 72MHz, APB1 = 36MHz, APB2 = 72MHz (USART1 / SPI1)
 * I2S2CLK = SYSCLK = 72MHz (F103 无独立 I2S PLL)
 * 采样: SPI2 模拟 I2S, PCLK1/32 = 1.125MHz -> Fs = 1.125MHz/64 = 17578.125Hz
 * SPI1 = 72MHz / 8 = 9MHz -> 每个 WS2812 bit 12 个 SPI bit = 1.3333us
 * ------------------------------------------------------------------ */
#define CFG_HSE_VALUE_HZ        8000000UL
#define CFG_SYSCLK_HZ           72000000UL
#define CFG_MIC_SAMPLE_RATE_HZ  17578U
#define CFG_MIC_SCK_HZ          1125000UL       /* SPI2 SCK = PCLK1(36MHz)/32 */
#define CFG_FFT_DECIM           2U              /* 抽取倍数: 17578 -> 8789 Hz */
#define CFG_FFT_SAMPLE_RATE_HZ  8789U           /* 有效采样率, FFT bin = 34.33 Hz */

/* ---------------------------- 引脚定义 ----------------------------
 * 信号          | MCU 引脚 | 外设/模式          | 上下拉  | 备注
 * ------------------------------------------------------------------
 * INMP441_WS   | PB12    | I2S2_WS 复用推挽   | 无      | 字选择, 低=左声道
 * INMP441_SCK  | PB13    | I2S2_CK 复用推挽   | 无      | 3.0MHz 位时钟
 * INMP441_SD   | PB15    | I2S2_SD 浮空输入   | 无      | 24bit I2S 数据
 * INMP441_L/R  | GND     | —                  | —       | 选左声道
 * INMP441_VDD  | 3.3V    | —                  | —       | 勿接 5V
 * WS2812_DIN   | PA7     | SPI1_MOSI 复用推挽 | 无      | 2N7002 同相源极跟随电平转换(G=3V3,R3 2.2k上拉6V,R4 330R)
 * WS2812_5V    | 外部5V  | —                  | —       | 勿从 MCU 取电, 共地
 * KEY/TCH      | PB0     | GPIO 输入          | 内部上拉| 电容触摸模块(TTP223 点动)输出, 触摸=低电平
 * DBG_UART_TX  | PA9     | USART1_TX 复用推挽 | 无      | 115200 日志
 * LED_STATUS   | PC13    | GPIO 开漏输出      | 无      | 板载灯, 低有效
 * ------------------------------------------------------------------ */
#define PIN_MIC_WS_PORT         GPIOB
#define PIN_MIC_WS_PIN          12U
#define PIN_MIC_CK_PORT         GPIOB
#define PIN_MIC_CK_PIN          13U
#define PIN_MIC_SD_PORT         GPIOB
#define PIN_MIC_SD_PIN          15U

#define PIN_WS2812_PORT         GPIOA
#define PIN_WS2812_PIN          7U

#define PIN_KEY_PORT            GPIOB
#define PIN_KEY_PIN             0U

#define PIN_UART_TX_PORT        GPIOA
#define PIN_UART_TX_PIN         9U

#define PIN_STATUS_PORT         GPIOC
#define PIN_STATUS_PIN          13U

/* ---------------------------- 采样与 FFT --------------------------
 * 本板 MCU 无可用 I2S 外设(I2SCFGR/I2SPR 恒读 0), 改用 SPI2 模拟 I2S(v4.0.0):
 *   PB13=SCK 1.125MHz (PCLK1/32), PB15=SD(SPI2_MOSI 双向只收), PB12=WS(GPIO)
 *   Fs = 1.125MHz / 64 = 17578.125Hz, 每 32bit 槽 = 通道数据
 * DMA1_Ch4 每 32bit 触发中断: 翻转 WS + 抽出 16bit 样本到环形缓冲
 * inmp441_poll 内做 2:1 抽取(两点平均) -> 有效采样率 8789.06Hz
 * 滑窗重叠: 256 点窗每推进 CFG_FFT_HOP=44 个新样本出一帧 -> 更新率 ≈ 200Hz,
 * 与灯带 WS2812_REFRESH_MS=5(200Hz) 同频, 画面每个显示帧都是新内容
 * (v4.17.1 前每 256 样本一帧仅 34.3Hz); 256 点 FFT bin 宽仍 34.33Hz, 覆盖约 34Hz~4.36kHz
 * 业务层按 CFG_FFT_MIN_INTERVAL_MS 节流
 * ------------------------------------------------------------------ */
#define CFG_MIC_SLOT_SHIFT      8U              /* 实测位流: 32bit 槽内数据位于 bits23..8 (高/低各 8 位填充), 右移 8 取高 16bit */
#define CFG_MIC_RING_SIZE       512U            /* 样本环形缓冲(2 的幂), 约 29ms */
#define CFG_MIC_CH_DETECT_SLOTS 128U            /* 左右槽能量统计窗口(槽数), 用于自动选声道 */
#define CFG_FFT_N               256U            /* 必须为 2 的幂 */
#define CFG_FFT_HOP             44U             /* 滑窗步进(新样本数): 8789/44 ≈ 199.75Hz, 与 WS2812 200Hz 刷新同频 */
#define CFG_FFT_BANDS           6U              /* 6 个对数频段 = 瀑布图 6 列(WS2812_PER_TURN) */
#define CFG_FFT_MIN_INTERVAL_MS 4U              /* FFT 最小间隔(仅防重入, 不节流 200Hz 帧率) */

/* ---------------------------- WS2812 灯带 --------------------------
 * 细高圆柱外壁缠绕一条螺旋灯带(自下而上), 序号 i 沿螺旋线递增。
 * 细高柱每圈不足 6 颗, 高度方向绕多圈: 第 r 圈的灯珠为
 *   i = r*WS2812_PER_TURN .. (r+1)*WS2812_PER_TURN - 1
 * 频谱(v4.12.0 瀑布图): 固定 pos 的 16 颗在同一竖直母线上 -> 6 列 freq 频段,
 * 16 圈为时间历史(ring0 最新、向上变旧), 每 WATERFALL_STEP_MS(55ms) 整体上移一行并写入新电平。
 * 6 个对数频段约 69Hz~4.29kHz(低->高), 每列颜色由配色决定, 亮度=该格电平。
 * 默认: 每圈 6 颗 x 16 圈 = 96 颗 -> 6 频段 x 16 行时间滚动。
 * ------------------------------------------------------------------ */
#define WS2812_COUNT            96U
#define WS2812_PER_TURN         6U
#define WS2812_RINGS            (WS2812_COUNT / WS2812_PER_TURN)
#if CFG_FFT_BANDS != WS2812_PER_TURN
#error "CFG_FFT_BANDS must equal WS2812_PER_TURN (one band per column)"
#endif
/* WS2812 驱动已改用 SPI1_MOSI(PA7) + DMA1_Channel3（v3.0.0）。
 * 现场电路: Q2 2N7002 共栅极同相电平转换(G=3V3, S=PA7/R5 10k下拉,
 *   D=R3 2.2k上拉6V -> R4 330R -> DIN)。PA7 高 -> Q2 截止 -> DIN 高;
 *   PA7 低 -> Q2 导通 -> DIN 低(复位)。同相, 空闲低。
 * 波形对照 ESP32-C3 小智AI led_strip(WS2812 RMT 10MHz, GRB):
 *   先高后低, 帧间空闲恒低, RESET>=50us。
 * SPI1: PCLK2/8 = 9MHz, 1 SPI bit = 0.1111us,
 *   每个 WS2812 bit 用 12 个 SPI bit (1.3333us, 750kHz):
 *     0码 = 111100000000b -> DIN 高 0.4444us / 低 0.8889us
 *     1码 = 111111110000b -> DIN 高 0.8889us / 低 0.4444us
 *   四项均落在 WS2812B 规格内(0码 0.25-0.55/0.70-1.00, 1码 0.65-0.95/0.30-0.60)。
 * 帧尾 72 字节 0x00 -> 低电平 64us 复位锁存。
 * 实测: 84 颗整条纯绿无杂色 (WS2812-TEST-1.29)。 */
#define WS2812_SPI_BAUD_HZ      9000000UL       /* PCLK2/8, 1 bit = 0.1111us */
#define WS2812_SPI_CODE_BITS    12U             /* 每个 WS2812 bit 对应 12 个 SPI bit */
#define WS2812_SPI_RESET_BYTES  72U             /* 72*8/9MHz = 64us 复位低 */
#define WS2812_RESET_US         80U             /* 帧间锁存低电平 > 50us */
#define WS2812_REFRESH_MS       5U              /* 最大刷新率 200Hz */

/* ---------------------------- 电容触摸按键 (四手势) ----------------
 * 硬件: 单通道电容触摸模块(TTP223 等) OUT -> PB0, 点动模式, 触摸输出低电平
 *   模块 AHLB 跳线选低有效: 未触摸 OUT 高(上拉), 触摸 OUT 拉低, 松手回高
 *   上电后模块自校准约 0.5s, 期间输出可能抖动 -> CFG_KEY_POWERON_IGNORE_MS 屏蔽
 *   CFG_KEY_TOUCH_ACTIVE_HIGH: 1=触摸为高, 0=触摸为低(当前硬件, 低有效/机械键兼容)
 * 手势映射:
 *   单击(松开后等双击窗口超时)  : 色彩模式循环 暖白->中性白->冷白->彩虹->马卡龙->多巴胺
 *   双击(两次触摸间隔<0.35s)    : 模式六态循环 常亮 -> 流动 -> 响度(单柱 RMS) -> 频谱1(瀑布) -> 频谱2(6 根分频段柱) -> 频谱3(重力球) -> 常亮
 *   长按(按住0.9~3.5s 后松开生效): 亮度 5 档循环 20/40/60/80/100%
 *   超长按(按住>=3.5s 即时生效) : 灯带总开关 (熄灯/点亮)
 * 注: 每次手势只产生一个事件, 双击第二次松开不补发单击;
 *     长按改为"松开时判定", 避免按住到超长按时先触发长按;
 *     超长按触发后松开不再补发长按/单击。
 * ------------------------------------------------------------------ */
#define CFG_KEY_TOUCH_ACTIVE_HIGH 0
#define CFG_KEY_POWERON_IGNORE_MS 600U
#define CFG_KEY_DEBOUNCE_MS     30U
#define CFG_KEY_DOUBLE_MS       350U
#define CFG_KEY_LONG_MS         900U
#define CFG_KEY_XLONG_MS        3500U
#define CFG_KEY_POLL_MS         1U

/* ---------------------------- 亮度与色温 -------------------------- */
#define CFG_BRIGHT_LEVELS       5U
#define CFG_BRIGHT_STEP         20U             /* 20/40/60/80/100%, 步进须能整除 100 - MIN */
#define CFG_BRIGHT_MIN          20U
#define CFG_DEFAULT_BRIGHT      100U

/* ---------------------------- 看门狗 ------------------------------
 * STM32F1 LSI 典型 40kHz, 分频 64 -> 625Hz, 重装 1250 -> 2.0s
 * ------------------------------------------------------------------ */
#define CFG_IWDG_PR_VALUE       0x04U           /* IWDG_PR[2:0]=100 -> 分频 64 */
#define CFG_IWDG_RELOAD         1250U
#define CFG_WDT_TIMEOUT_MS      2000U

/* ---------------------------- Flash 参数区 ------------------------
 * F103C8 64KB Flash, 页大小 1KB, 最后两页 0x0800FC00 / 0x0800FE00
 * 链接脚本 ld/STM32F103C8TX_FLASH.ld 已将程序区限制为 62KB
 * ------------------------------------------------------------------ */
#define PARAM_PAGE_A            0x0800FC00UL
#define PARAM_PAGE_B            0x0800FE00UL
#define PARAM_PAGE_SIZE         1024U
#define PARAM_MAGIC             0x5350434CUL    /* 'SPCL' */
#define PARAM_VERSION           2U              /* C8 版参数布局升级 */

/* ---------------------------- 日志 -------------------------------- */
#ifndef LOG_LEVEL
#define LOG_LEVEL               2               /* 0=ERROR 1=WARN 2=INFO 3=DEBUG */
#endif
#define CFG_UART_BAUD           115200UL
#define CFG_LOG_TX_BUF_SIZE     256U            /* 必须为 2 的幂 */

/* ---------------------------- 特征开关 ---------------------------- */
/* #define CFG_ENABLE_SLEEP */                   /* 保留低功耗扩展 */
/* 无麦克风联调: 打开后跳过 I2S, 用内部合成 3 音测试信号验证频谱渲染链路 */
/* #define CFG_AUDIO_TEST_SIGNAL 1 */          /* 无麦克风联调开关, 默认关 */

#endif /* BOARD_CONFIG_H */
