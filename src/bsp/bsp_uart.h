#ifndef BSP_UART_H
#define BSP_UART_H

#include <stdbool.h>
#include <stdint.h>

bool bsp_uart_init(void);
uint16_t bsp_uart_write(const uint8_t *data, uint16_t len);

#endif
