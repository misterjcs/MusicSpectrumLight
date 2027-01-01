#ifndef BSP_I2S_H
#define BSP_I2S_H

#include <stdbool.h>
#include <stdint.h>

bool bsp_i2s_init(void);
bool bsp_i2s_take_half(int16_t *out_samples, uint16_t *out_count);
uint32_t bsp_i2s_overrun_count(void);
bool bsp_i2s_is_alive(void);

#endif
