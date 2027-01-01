/* key.c — 电容触摸单键四手势(单击/双击/长按/超长按), 基于 SysTick 真实毫秒
 *
 * 硬件: TTP223 等单通道触摸模块 OUT -> PB0, 触摸时输出高电平(CFG_KEY_TOUCH_ACTIVE_HIGH)
 * 显式三态机: IDLE -> PRESSED -> WAIT_DBL -> IDLE
 * 关键约束: 一次物理手势只产生一个事件。
 *   - 双击在第二次按下稳定时立即产生 KEY_DOUBLE, 并进入 IGNORE 态,
 *     第二次松开绝不设置 WAIT_DBL, 因此不会再补发 KEY_SHORT。
 *   - 长按改为"松开时确认": 按住达到 LONG 后继续按住不会立即发事件,
 *     到 XLONG 先触发 KEY_XLONG(即时), 松开后不再补发 KEY_LONG;
 *     若在 [LONG, XLONG) 之间松开则松开瞬间发 KEY_LONG。
 *     旧版在按住 0.9s 就发 KEY_LONG, 继续按到 3.5s 又发 KEY_XLONG,
 *     导致超长按总是先把亮度/色彩改一次。
 *   - 上电 CFG_KEY_POWERON_IGNORE_MS 内忽略输入, 等触摸模块自校准完成。
 */
#include <string.h>
#include "stm32f1xx.h"
#include "board_config.h"
#include "bsp_clock.h"
#include "key.h"

typedef enum {
    KS_IDLE = 0,      /* 空闲, 等待按下 */
    KS_PRESSED,       /* 已稳定按下, 计时按住时长 */
    KS_WAIT_DBL,      /* 短按松开, 等待双击窗口 */
    KS_IGNORE         /* 双击第二次按下: 本次按压全程不产生事件 */
} key_phase_t;

typedef struct {
    uint8_t   stable;          /* 0=按下, 1=释放 (已按极性归一) */
    uint8_t   last_raw;        /* 最近一次采到的原始电平(判"新跳变"用) */
    uint8_t   phase;           /* key_phase_t */
    uint32_t  last_edge_ms;    /* 原始电平最近一次跳变时刻, 消抖窗口起点 */
    uint32_t  press_start_ms;  /* 按下稳定时刻 */
    uint32_t  release_ms;      /* 短按松开稳定时刻, 双击窗口起点 */
    uint8_t   xlong_fired;
} key_state_t;

static key_state_t s_key;
static volatile uint8_t s_event = KEY_NONE;
static uint32_t s_init_ms = 0U;

/* 归一化为 0=按下 / 1=释放, 状态机不关心模块输出极性 */
static uint8_t key_read(void)
{
    uint8_t level = ((PIN_KEY_PORT->IDR & (uint16_t)(1U << PIN_KEY_PIN)) != 0U) ? 1U : 0U;
#if (CFG_KEY_TOUCH_ACTIVE_HIGH != 0)
    return (uint8_t)(level ? 0U : 1U);   /* 高电平=触摸按下 */
#else
    return level;                        /* 低电平=按下(上拉+接地) */
#endif
}

static void key_emit(uint8_t ev)
{
    __disable_irq();
    if (s_event == (uint8_t)KEY_NONE) {
        s_event = ev;   /* 已有未消费事件时不覆盖 */
    }
    __enable_irq();
}

void key_init(void)
{
    memset(&s_key, 0, sizeof(s_key));
    s_key.stable = 1U;
    s_key.last_raw = 1U;
    s_key.phase = (uint8_t)KS_IDLE;
    s_init_ms = bsp_get_tick();
    s_key.last_edge_ms = s_init_ms;
    s_event = (uint8_t)KEY_NONE;
}

void key_poll(void)
{
    key_state_t *st = &s_key;
    uint32_t now = bsp_get_tick();

    /* 触摸模块上电自校准期间输出可能抖动, 维持释放态不产生事件 */
    if ((now - s_init_ms) < CFG_KEY_POWERON_IGNORE_MS) {
        st->stable = 1U;
        st->last_raw = 1U;
        st->phase = (uint8_t)KS_IDLE;
        st->last_edge_ms = now;
        return;
    }

    uint8_t raw = key_read();

    /* 消抖: 原始电平任何变化都重置窗口, 电平偏离稳定值持续
     * CFG_KEY_DEBOUNCE_MS 才确认。
     * 旧实现(v4.23.12 前)首次跳变即确认(last_edge_ms 还是上一次确认沿
     * 的旧时刻, 窗口早已超时) -> 单次毛刺/触摸第一个抖动沿会直接当真;
     * v4.23.12 首版只在 raw != stable 分支内更新 last_raw, 电平弹回
     * 稳定值时窗口不重置 -> "按下->弹回->再按下"第二次仍按旧时刻立即
     * 确认。此处统一: last_raw/last_edge_ms 跟随任何原始电平变化。 */
    if (raw != st->last_raw) {
        st->last_raw = raw;
        st->last_edge_ms = now;
    }
    if (raw != st->stable) {
        if ((now - st->last_edge_ms) < CFG_KEY_DEBOUNCE_MS) {
            return;                      /* 电平尚未稳定 */
        }
        st->stable = raw;
        st->last_edge_ms = now;

        if (raw == 0U) {
            /* 按下稳定 */
            if ((st->phase == (uint8_t)KS_WAIT_DBL) &&
                ((now - st->release_ms) <= CFG_KEY_DOUBLE_MS)) {
                st->phase = (uint8_t)KS_IGNORE;
                key_emit((uint8_t)KEY_DOUBLE);
            } else {
                st->phase = (uint8_t)KS_PRESSED;
                st->press_start_ms = now;
                st->xlong_fired = 0U;
            }
        } else {
            /* 松开稳定 */
            if (st->phase == (uint8_t)KS_PRESSED) {
                uint32_t held = now - st->press_start_ms;
                if (st->xlong_fired != 0U) {
                    st->phase = (uint8_t)KS_IDLE;      /* 超长按已触发, 松开不补发 */
                } else if (held >= CFG_KEY_LONG_MS) {
                    st->phase = (uint8_t)KS_IDLE;      /* 长按松开确认 */
                    key_emit((uint8_t)KEY_LONG);
                } else {
                    st->phase = (uint8_t)KS_WAIT_DBL;
                    st->release_ms = now;
                }
            } else {
                /* KS_IGNORE 的松开: 不启动双击窗口, 不补发任何事件 */
                st->phase = (uint8_t)KS_IDLE;
            }
        }
        return;
    }

    /* 电平无变化 -> 超时判定 */
    if (st->phase == (uint8_t)KS_WAIT_DBL) {
        if ((now - st->release_ms) > CFG_KEY_DOUBLE_MS) {
            st->phase = (uint8_t)KS_IDLE;
            key_emit((uint8_t)KEY_SHORT);
        }
    } else if (st->phase == (uint8_t)KS_PRESSED) {
        /* 按住期间只判超长按; 长按推迟到松开时确认, 两者不会同时触发 */
        if ((st->xlong_fired == 0U) && ((now - st->press_start_ms) >= CFG_KEY_XLONG_MS)) {
            st->xlong_fired = 1U;
            key_emit((uint8_t)KEY_XLONG);
        }
    }
}

key_event_t key_take_event(void)
{
    __disable_irq();
    uint8_t ev = s_event;
    s_event = (uint8_t)KEY_NONE;
    __enable_irq();
    return (key_event_t)ev;
}
