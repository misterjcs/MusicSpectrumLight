#ifndef APP_LIGHT_H
#define APP_LIGHT_H

#include <stdint.h>
#include "ws2812.h"

void app_light_solid(ws2812_palette_t palette);
void app_light_flow(ws2812_palette_t palette, uint32_t now_ms);

#endif
