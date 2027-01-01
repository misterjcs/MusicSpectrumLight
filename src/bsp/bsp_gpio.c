/* bsp_gpio.c — 引脚模式配置, 未用引脚统一模拟输入降功耗 */
#include "stm32f1xx.h"
#include "board_config.h"
#include "bsp_gpio.h"

/* CRL/CRH: MODE[1:0] 00=输入 01=10MHz 10=2MHz 11=50MHz
 *          CNF[1:0]  输入: 00=模拟 01=浮空 10=上拉/下拉 11=保留
 *                    输出: 00=推挽 01=开漏 10=复用推挽 11=复用开漏 */
static void gpio_cfg(GPIO_TypeDef *port, uint16_t pin, uint8_t mode, uint8_t cnf)
{
    volatile uint32_t *cr = (pin < 8U) ? &port->CRL : &port->CRH;
    uint32_t shift = (uint32_t)(pin & 7U) * 4U;
    uint32_t bits = (uint32_t)(((mode & 3U) << 2U) | (cnf & 3U));
    *cr = (*cr & ~(0xFUL << shift)) | (bits << shift);
}

static void gpio_all_analog_except(GPIO_TypeDef *port, uint16_t keep_mask)
{
    for (uint16_t pin = 0U; pin < 16U; pin++) {
        if ((keep_mask & (uint16_t)(1U << pin)) == 0U) {
            gpio_cfg(port, pin, 0U, 0U);   /* 模拟输入 */
        }
    }
}

bool bsp_gpio_init(void)
{
    /* 关闭 JTAG 保留 SWD, 释放 PB3/PB4 备用;
     * 麦克风引脚(PB12/PB13/PB15)先按 I2S 默认配置, 实际方向/上下拉在
     * bsp_i2s_init(SPI2 模拟 I2S)里统一定稿 */
    AFIO->MAPR = (AFIO->MAPR & ~AFIO_MAPR_SWJ_CFG) | AFIO_MAPR_SWJ_CFG_JTAGDISABLE;

    /* PB12=I2S2_WS, PB13=I2S2_CK: 复用推挽 50MHz */
    gpio_cfg(PIN_MIC_WS_PORT,  PIN_MIC_WS_PIN,  3U, 2U);
    gpio_cfg(PIN_MIC_CK_PORT,  PIN_MIC_CK_PIN,  3U, 2U);
    /* PB15=I2S2_SD: 浮空输入 (外设输入) */
    gpio_cfg(PIN_MIC_SD_PORT,  PIN_MIC_SD_PIN,  0U, 1U);
    /* PB14=I2S2_EXTSD 未用: 模拟输入 */
    gpio_cfg(GPIOB, 14U, 0U, 0U);

    /* PA7=SPI1_MOSI: 复用推挽 50MHz (2N7002 共栅极同相电平转换) */
    gpio_cfg(PIN_WS2812_PORT, PIN_WS2812_PIN, 3U, 2U);

    /* PB0: 电容触摸模块输出(TTP223 等)。触摸高有效: 内部下拉; 低有效: 内部上拉 */
    gpio_cfg(PIN_KEY_PORT, PIN_KEY_PIN, 0U, 2U);
#if (CFG_KEY_TOUCH_ACTIVE_HIGH != 0)
    PIN_KEY_PORT->BRR = (uint16_t)(1U << PIN_KEY_PIN);   /* ODR=0 -> 下拉 */
#else
    PIN_KEY_PORT->BSRR = (uint16_t)(1U << PIN_KEY_PIN);  /* ODR=1 -> 上拉 */
#endif

    /* PA9=USART1_TX: 复用推挽 50MHz */
    gpio_cfg(PIN_UART_TX_PORT, PIN_UART_TX_PIN, 3U, 2U);

    /* PC13=板载状态灯: 开漏 2MHz, 低有效 */
    gpio_cfg(PIN_STATUS_PORT, PIN_STATUS_PIN, 2U, 1U);
    GPIOC->ODR |= (uint16_t)(1U << PIN_STATUS_PIN);

    /* PA13/PA14 是 SWD, 必须保留复用功能, 否则烧录后会丢失调试连接 */
    gpio_all_analog_except(GPIOA, (uint16_t)((1U << PIN_WS2812_PIN) |
                                             (1U << PIN_UART_TX_PIN) |
                                             (1U << 13U) | (1U << 14U)));
    gpio_all_analog_except(GPIOB, (uint16_t)((1U << PIN_MIC_WS_PIN) |
                                             (1U << PIN_MIC_CK_PIN) |
                                             (1U << PIN_MIC_SD_PIN) |
                                             (1U << 14U) |
                                             (1U << PIN_KEY_PIN)));
    gpio_all_analog_except(GPIOC, (uint16_t)(1U << PIN_STATUS_PIN));
    return true;
}

void bsp_status_led_on(void)
{
    GPIOC->BRR = (uint16_t)(1U << PIN_STATUS_PIN);
}

void bsp_status_led_off(void)
{
    GPIOC->BSRR = (uint16_t)(1U << PIN_STATUS_PIN);
}

void bsp_status_led_toggle(void)
{
    GPIOC->ODR ^= (uint16_t)(1U << PIN_STATUS_PIN);
}
