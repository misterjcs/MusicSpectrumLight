#ifndef KEY_H
#define KEY_H

#include <stdint.h>

typedef enum {
    KEY_NONE = 0,
    KEY_SHORT,      /* 单击: 色彩模式循环 */
    KEY_DOUBLE,     /* 双击: 流动模式 开/关 */
    KEY_LONG,       /* 长按: 亮度档位循环 */
    KEY_XLONG       /* 超长按: 灯带总开关(熄灯/点亮) */
} key_event_t;

void key_init(void);
void key_poll(void);
key_event_t key_take_event(void);

#endif
