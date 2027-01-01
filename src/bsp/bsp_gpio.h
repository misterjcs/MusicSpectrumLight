#ifndef BSP_GPIO_H
#define BSP_GPIO_H

#include <stdbool.h>

bool bsp_gpio_init(void);
void bsp_status_led_on(void);
void bsp_status_led_off(void);
void bsp_status_led_toggle(void);

#endif
