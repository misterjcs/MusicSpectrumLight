/* bsp_clock.c — HSE 8MHz -> PLL 72MHz, SysTick 1ms */
#include <stddef.h>
#include "stm32f1xx.h"
#include "board_config.h"
#include "bsp_clock.h"

static volatile uint32_t s_tick_ms = 0U;

bool bsp_clock_init(void)
{
    uint32_t timeout;

    /* 复位时钟配置 */
    RCC->CR |= RCC_CR_HSION;
    timeout = 100000UL;
    while (((RCC->CR & RCC_CR_HSIRDY) == 0UL) && (timeout-- != 0UL)) { }
    if ((RCC->CR & RCC_CR_HSIRDY) == 0UL) {
        return false;
    }

    RCC->CFGR = 0U;
    RCC->CR &= ~(RCC_CR_PLLON | RCC_CR_CSSON | RCC_CR_HSEBYP);

    /* 开启 HSE 并等待就绪 */
    RCC->CR |= RCC_CR_HSEON;
    timeout = 1000000UL;
    while (((RCC->CR & RCC_CR_HSERDY) == 0UL) && (timeout-- != 0UL)) { }
    if ((RCC->CR & RCC_CR_HSERDY) == 0UL) {
        return false;
    }

    /* FLASH: 72MHz 需要 2 个等待周期, 开启预取缓冲 */
    FLASH->ACR = FLASH_ACR_LATENCY_2 | FLASH_ACR_PRFTBE;

    /* AHB=72MHz, APB1=36MHz, APB2=72MHz, PLL=HSE*9=72MHz, ADC=PCLK2/6=12MHz */
    RCC->CFGR = (RCC_CFGR_PPRE1_DIV2 | RCC_CFGR_PPRE2_DIV1 |
                 RCC_CFGR_ADCPRE_DIV6 | RCC_CFGR_PLLSRC |
                 RCC_CFGR_PLLMULL9);

    RCC->CR |= RCC_CR_PLLON;
    timeout = 1000000UL;
    while (((RCC->CR & RCC_CR_PLLRDY) == 0UL) && (timeout-- != 0UL)) { }
    if ((RCC->CR & RCC_CR_PLLRDY) == 0UL) {
        return false;
    }

    /* 切换系统时钟到 PLL */
    RCC->CFGR &= ~RCC_CFGR_SW;
    RCC->CFGR |= RCC_CFGR_SW_PLL;
    timeout = 100000UL;
    while (((RCC->CFGR & RCC_CFGR_SWS) != RCC_CFGR_SWS_PLL) && (timeout-- != 0UL)) { }
    if ((RCC->CFGR & RCC_CFGR_SWS) != RCC_CFGR_SWS_PLL) {
        return false;
    }
    /* CMSIS 的 SystemCoreClock 默认仍为 HSI 8MHz, 不更新会使 SysTick 快 9 倍,
     * 进而导致全工程所有按键/刷新/流动/超时毫秒时基全部失准。 */
    SystemCoreClock = CFG_SYSCLK_HZ;

    /* 外设时钟: AFIO, GPIOA/B/C, DMA1, SPI2(I2S2), TIM3, USART1 */
    RCC->APB2ENR = RCC_APB2ENR_AFIOEN | RCC_APB2ENR_IOPAEN |
                   RCC_APB2ENR_IOPBEN | RCC_APB2ENR_IOPCEN |
                   RCC_APB2ENR_USART1EN;
    RCC->APB1ENR = RCC_APB1ENR_SPI2EN | RCC_APB1ENR_TIM3EN;
    RCC->AHBENR  = RCC_AHBENR_DMA1EN;

    /* SysTick 1ms 中断 (72MHz / 1000 - 1) */
    SysTick->LOAD = (SystemCoreClock / 1000UL) - 1UL;
    SysTick->VAL  = 0UL;
    SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk |
                    SysTick_CTRL_TICKINT_Msk |
                    SysTick_CTRL_ENABLE_Msk;

    NVIC_SetPriority(SysTick_IRQn, 3U);   /* F103 仅 4 位优先级, 数值越小越高 */
    return true;
}

uint32_t bsp_get_tick(void)
{
    return s_tick_ms;
}

void SysTick_Handler(void)
{
    s_tick_ms++;
}
