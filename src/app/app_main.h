#ifndef APP_MAIN_H
#define APP_MAIN_H

#include <stdbool.h>

typedef enum {
    APP_FUNC_SPECTRUM = 0,   /* 频谱1: 6 频段 x 16 行瀑布图 */
    APP_FUNC_SOLID,
    APP_FUNC_FLOW,
    APP_FUNC_SPECTRUM2,      /* 频谱2: 单频段 16 级能量柱(全频段平均) */
    APP_FUNC_SPECTRUM3,      /* 频谱3: 6 频段重力球 (Gravfreq) */
    APP_FUNC_COUNT
} app_func_t;

void app_init(void);
void app_poll(void);
bool app_health_check(void);

#endif
