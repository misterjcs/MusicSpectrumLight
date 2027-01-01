/* bsp_i2s.c — 用 SPI2 标准 SPI 模式模拟 I2S 主机, 驱动 INMP441/国产兼容数字麦克风
 *
 * 背景(实测): 本板 MCU 的 SPI2 I2S 扩展寄存器 I2SCFGR(0x4000381C)/I2SPR(0x40003820)
 * 写入后恒读 0(普通 SPI 寄存器 CR1/CR2/DMA 均正常), 即该芯片没有可用的 I2S 外设。
 * 因此改用普通 SPI 外设 + DMA 构造 I2S 波形, 不需要 I2S 寄存器, 也不改接线:
 *   PB13 = SPI2_SCK  -> 麦克风 SCK, 主模式连续时钟 1.125MHz (PCLK1 36MHz / 32)
 *   PB15 = SPI2_MOSI -> 麦克风 SD, 配置为 1-line 双向只收(BIDIMODE=1, BIDIOE=0),
 *                       MOSI 引脚此时作为数据输入, 与 SPI2 原位 MOSI 引脚一致
 *   PB12 = GPIO 输出 -> 麦克风 WS, 在每个 32bit 槽边界翻转一次
 *                       Fs = 1.125MHz / 64 = 17578.125Hz, 左/右各 32bit
 * 时序对齐:
 *   SPI2 16bit 帧连续收发, DMA1_Channel4 以 2 个半字(32bit)循环接收并在 TC 中断里
 *   翻转 WS -> WS 跳变固定落在 32bit 槽边界之后约 0.3~0.4us(SCK 周期 0.889us 的中段),
 *   所以 "32bit 槽" 与麦克风的 I2S 半帧天然对齐, 不需要额外相位搜索。
 *   I2S 标准: WS 跳变后延迟 1 个 SCK 是 MSB, 24bit 数据, 其余高阻;
 *   实测该国产麦的槽内位序: 16bit 样本位于 32bit 槽的 bits23..8(高/低各 8 位填充 0),
 *   样本 = (int16_t)(slot >> CFG_MIC_SLOT_SHIFT), CFG_MIC_SLOT_SHIFT=8。
 * 连续时钟:
 *   DMA1_Channel5 循环向 SPI2->DR 写 1 个哑元半字, 维持 TXE->DR 写->SCK 连续输出,
 *   避免 SCK 停顿造成麦克风进入 standby; BIDIOE=0 时 MOSI 不输出, 不会与 SD 冲突。
 * 声道自适应:
 *   国产兼容麦克风的 L/R 接法不确定, 左/右槽交替采样, 按两槽能量自动跟踪有数据的声道。
 * DMA1 通道分配: Ch3=SPI1_TX(WS2812), Ch4=SPI2_RX(本模块), Ch5=SPI2_TX(本模块)。
 * 中断优先级: Ch4=0 最高, 保证 WS 翻转准时; WS2812(Ch3)=2, SysTick=3。
 */
#include <stddef.h>
#include "stm32f1xx.h"
#include "board_config.h"
#include "bsp_clock.h"
#include "bsp_i2s.h"

#define PIN_WS_PORT      GPIOB
#define PIN_WS_PIN       12U

#define DMA_CH4_CLEAR_ALL  (DMA_IFCR_CGIF4 | DMA_IFCR_CTCIF4 | \
                            DMA_IFCR_CHTIF4 | DMA_IFCR_CTEIF4)
#define DMA_CH5_CLEAR_ALL  (DMA_IFCR_CGIF5 | DMA_IFCR_CTCIF5 | \
                            DMA_IFCR_CHTIF5 | DMA_IFCR_CTEIF5)

/* 16bit 帧, 主机, SSM/SSI 软件 NSS, 波特率 PCLK1/32 = 1.125MHz (BR=100),
 * 双向 1 线只收(BIDIMODE=1, BIDIOE=0), CPOL=0/CPHA=0(上升沿采样, 同 I2S) */
#define SPI2_CR1_CONF   (SPI_CR1_MSTR | SPI_CR1_SSM | SPI_CR1_SSI | \
                         SPI_CR1_DFF | SPI_CR1_BR_2 | \
                         SPI_CR1_BIDIMODE)

#define RING_MASK       (CFG_MIC_RING_SIZE - 1U)

static volatile uint16_t s_slot[2];             /* DMA 循环接收 2 个半字 = 1 个 32bit 槽 */
static volatile uint16_t s_tx_dummy = 0U;       /* SPI2 TX 哑元: 只用来产生连续 SCK */
static volatile int16_t  s_ring[CFG_MIC_RING_SIZE];
static volatile uint16_t s_head = 0U;
static volatile uint16_t s_tail = 0U;
static volatile uint32_t s_overrun_cnt = 0U;
static volatile uint32_t s_slot_cnt = 0U;
static volatile uint32_t s_last_slot_ms = 0U;
static volatile uint8_t  s_ws_level = 0U;       /* 当前 WS 输出电平: 0=左声道槽, 1=右声道槽 */
static volatile uint8_t  s_active_ch = 0U;      /* 当前选用的声道槽 */
static uint32_t s_acc[2] = {0U, 0U};
static uint16_t s_acc_n = 0U;

bool bsp_i2s_init(void)
{
    /* 1. 停下本模块的 DMA 与 SPI */
    DMA1_Channel4->CCR &= ~DMA_CCR_EN;
    DMA1_Channel5->CCR &= ~DMA_CCR_EN;
    DMA1->IFCR = DMA_CH4_CLEAR_ALL | DMA_CH5_CLEAR_ALL;
    SPI2->CR1 &= ~SPI_CR1_SPE;
    SPI2->CR2 = 0U;
    SPI2->CR1 = 0U;
    (void)SPI2->SR;
    (void)SPI2->DR;

    /* 2. 引脚: PB12=WS GPIO 输出(初始低=左声道), PB13=SCK 复用推挽 50MHz,
     *    PB15=SD 输入下拉(高阻位读 0, 避免悬空噪声影响声道判别) */
    PIN_WS_PORT->BRR = (uint16_t)(1U << PIN_WS_PIN);
    GPIOB->CRH = (GPIOB->CRH & ~(0xFUL << 16)) | (0x2UL << 16);   /* PB12: 通用推挽 2MHz */
    GPIOB->CRH = (GPIOB->CRH & ~(0xFUL << 20)) | (0xBUL << 20);   /* PB13: 复用推挽 50MHz */
    GPIOB->CRH = (GPIOB->CRH & ~(0xFUL << 28)) | (0x8UL << 28);   /* PB15: 输入上/下拉 */
    GPIOB->BRR = (uint16_t)(1U << 15);                            /* PB15 ODR=0 -> 下拉 */

    /* 3. 状态清零 */
    s_head = 0U;
    s_tail = 0U;
    s_overrun_cnt = 0U;
    s_slot_cnt = 0U;
    s_ws_level = 0U;
    s_active_ch = 0U;
    s_acc[0] = 0U;
    s_acc[1] = 0U;
    s_acc_n = 0U;
    s_last_slot_ms = bsp_get_tick();

    /* 4. DMA1_Channel5 = SPI2_TX: 循环写 1 个哑元半字维持 SCK 连续
     *    PL=very high | MSIZE=16bit | PSIZE=16bit | Mem->Periph | CIRC | EN */
    DMA1_Channel5->CPAR  = (uint32_t)&SPI2->DR;
    DMA1_Channel5->CMAR  = (uint32_t)&s_tx_dummy;
    DMA1_Channel5->CNDTR = 1U;
    DMA1_Channel5->CCR   = DMA_CCR_EN | DMA_CCR_PL | DMA_CCR_MSIZE_0 | \
                           DMA_CCR_PSIZE_0 | DMA_CCR_DIR | DMA_CCR_CIRC;

    /* 5. DMA1_Channel4 = SPI2_RX: 循环接收 2 个半字(32bit), 每次回绕(TC)中断
     *    PL=very high | MSIZE=16bit | PSIZE=16bit | Periph->Mem | MINC | CIRC | TCIE | EN */
    DMA1_Channel4->CPAR  = (uint32_t)&SPI2->DR;
    DMA1_Channel4->CMAR  = (uint32_t)s_slot;
    DMA1_Channel4->CNDTR = 2U;
    DMA1_Channel4->CCR   = DMA_CCR_EN | DMA_CCR_PL | DMA_CCR_MSIZE_0 | \
                           DMA_CCR_PSIZE_0 | DMA_CCR_MINC | DMA_CCR_CIRC | \
                           DMA_CCR_TCIE;

    NVIC_SetPriority(DMA1_Channel4_IRQn, 0U);   /* WS 翻转必须准时, 最高优先级 */
    NVIC_EnableIRQ(DMA1_Channel4_IRQn);

    /* 6. SPI2 配置并启动: RX/TX DMA 均使能, 先写配置再 SPE */
    SPI2->CR2 = SPI_CR2_RXDMAEN | SPI_CR2_TXDMAEN;
    SPI2->CR1 = SPI2_CR1_CONF;
    SPI2->CR1 |= SPI_CR1_SPE;
    return true;
}

bool bsp_i2s_take_half(int16_t *out_samples, uint16_t *out_count)
{
    if ((out_samples == NULL) || (out_count == NULL)) {
        return false;
    }
    uint16_t n = 0U;
    uint16_t tail = s_tail;
    while ((n < 64U) && (tail != s_head)) {
        out_samples[n++] = s_ring[tail];
        tail = (uint16_t)((tail + 1U) & RING_MASK);
    }
    s_tail = tail;
    *out_count = n;
    return (n > 0U);
}

uint32_t bsp_i2s_overrun_count(void)
{
    return s_overrun_cnt;
}

bool bsp_i2s_is_alive(void)
{
    /* 无符号相减在 s_last_slot_ms 比 tick 略新时会回绕成 0xFFFFFFFF;
     * 主线程读 tick 后可能被 SysTick/DMA ISR 抢占使 lastslot 前进 1ms,
     * 若用无符号比较会误判为"断流"并进 FAULT 清屏。用有符号差值:
     * 正常断流为 +200ms 以上, 这种轻微超前为 -1ms, 不会误触发。 */
    int32_t d = (int32_t)(bsp_get_tick() - s_last_slot_ms);
    return (d < 200);
}

void DMA1_Channel4_IRQHandler(void)
{
    if ((DMA1->ISR & DMA_ISR_TCIF4) != 0U) {
        DMA1->IFCR = DMA_IFCR_CTCIF4;

        uint16_t w0 = s_slot[0];
        uint16_t w1 = s_slot[1];
        uint32_t slot = ((uint32_t)w0 << 16) | w1;

        uint8_t ch = s_ws_level;
        if (ch == 0U) {
            PIN_WS_PORT->BSRR = (uint16_t)(1U << PIN_WS_PIN);
        } else {
            PIN_WS_PORT->BRR = (uint16_t)(1U << PIN_WS_PIN);
        }
        s_ws_level = (uint8_t)(ch ^ 1U);

        /* 实测位流对齐: 16bit 样本位于 32bit 槽 bits23..8(高/低各 8 位填充), 右移取高 16bit */
        int16_t sample = (int16_t)(slot >> CFG_MIC_SLOT_SHIFT);

        /* 声道自动判别: 高阻槽读 0, 有数据槽带噪声/音频能量 */
        uint32_t mag = (sample < 0) ? (uint32_t)(-(int32_t)sample) : (uint32_t)sample;
        s_acc[ch] += mag;
        if (++s_acc_n >= CFG_MIC_CH_DETECT_SLOTS) {
            uint32_t el = s_acc[0];
            uint32_t er = s_acc[1];
            if ((el + er) > 64U) {
                if (el > er) {
                    s_active_ch = 0U;
                } else {
                    s_active_ch = 1U;
                }
            }
            s_acc[0] = 0U;
            s_acc[1] = 0U;
            s_acc_n = 0U;
        }

        s_slot_cnt++;
        s_last_slot_ms = bsp_get_tick();

        if (ch == s_active_ch) {
            uint16_t next = (uint16_t)((s_head + 1U) & RING_MASK);
            if (next != s_tail) {
                s_ring[s_head] = sample;
                s_head = next;
            } else if (s_overrun_cnt < 0xFFFFFFFFUL) {
                s_overrun_cnt++;
            }
        }
    }
}

