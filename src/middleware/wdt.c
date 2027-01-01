/* wdt.c — IWDG 独立看门狗 + 复位原因/连续复位统计(掉电不复位 RAM) */
#include "stm32f1xx.h"
#include "board_config.h"
#include "wdt.h"

#define WDT_KEY_RELOAD   0xAAAAUL
#define WDT_KEY_ENABLE   0xCCCCUL
#define WDT_KEY_UNLOCK   0x5555UL
#define WDT_SAFE_LIMIT   3UL

static uint32_t s_reset_cause = 0UL;
static uint32_t s_iwdg_resets __attribute__((section(".noinit")));

void wdt_init(void)
{
    uint32_t csr = RCC->CSR;
    s_reset_cause = 0UL;
    if ((csr & RCC_CSR_IWDGRSTF) != 0UL) {
        s_reset_cause |= 1UL;
        if (s_iwdg_resets < 0xFFFFUL) {
            s_iwdg_resets++;
        }
    } else if ((csr & (RCC_CSR_PORRSTF | RCC_CSR_PINRSTF)) != 0UL) {
        s_iwdg_resets = 0UL;
    }
    RCC->CSR |= RCC_CSR_RMVF;

    /* SWD 调试/烧录 halt 时暂停 IWDG, 避免调试器暂停内核期间看门狗复位,
     * 误累计连续复位次数而进入 SAFE 限亮模式 */
    DBGMCU->CR |= DBGMCU_CR_DBG_IWDG_STOP;

    IWDG->KR = WDT_KEY_UNLOCK;
    IWDG->PR = CFG_IWDG_PR_VALUE;
    IWDG->RLR = CFG_IWDG_RELOAD;
    IWDG->KR = WDT_KEY_RELOAD;
    IWDG->KR = WDT_KEY_ENABLE;
}

void wdt_feed(void)
{
    IWDG->KR = WDT_KEY_RELOAD;
}

uint32_t wdt_reset_cause(void)
{
    return s_reset_cause;
}

uint32_t wdt_consecutive_iwdg_resets(void)
{
    return s_iwdg_resets;
}

bool wdt_safe_mode_required(void)
{
    return (s_iwdg_resets >= WDT_SAFE_LIMIT);
}
