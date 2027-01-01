#ifndef WDT_H
#define WDT_H

#include <stdbool.h>
#include <stdint.h>

void wdt_init(void);
void wdt_feed(void);
uint32_t wdt_reset_cause(void);
uint32_t wdt_consecutive_iwdg_resets(void);
bool wdt_safe_mode_required(void);

#endif
