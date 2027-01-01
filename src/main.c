/* main.c — STM32F103C8T6 音乐频谱灯入口 */
#include "stm32f1xx.h"
#include "board_config.h"
#include "bsp_clock.h"
#include "bsp_gpio.h"
#include "bsp_uart.h"
#include "wdt.h"
#include "app_main.h"

int main(void)
{
    if (!bsp_clock_init()) {
        while (1) { }
    }
    (void)bsp_gpio_init();
    (void)bsp_uart_init();
    wdt_init();
    app_init();
    for (;;) {
        app_poll();
        if (app_health_check()) {
            wdt_feed();
        }
        /* 健康检查失败时不喂狗, 由 IWDG 复位并累计连续复位次数 */
    }
}
