/* param.c — Flash 双备份参数页 (0x0800FC00 / 0x0800FE00), magic+version+seq+CRC32 */
#include <stddef.h>
#include <string.h>
#include "stm32f1xx.h"
#include "board_config.h"
#include "param.h"

static param_page_t s_active;
static bool s_valid = false;

static uint32_t crc32_calc(const uint8_t *data, uint32_t len)
{
    uint32_t crc = 0xFFFFFFFFUL;
    for (uint32_t i = 0U; i < len; i++) {
        crc ^= data[i];
        for (uint8_t b = 0U; b < 8U; b++) {
            crc = (crc >> 1) ^ ((crc & 1UL) != 0UL ? 0xEDB88320UL : 0UL);
        }
    }
    return ~crc;
}

static bool page_is_valid(const param_page_t *p)
{
    if ((p == NULL) || (p->magic != PARAM_MAGIC) || (p->version != PARAM_VERSION)) {
        return false;
    }
    return (crc32_calc((const uint8_t *)p, offsetof(param_page_t, crc32)) == p->crc32);
}

static bool flash_wait_ready(void)
{
    for (uint32_t i = 0U; i < 200000UL; i++) {
        if ((FLASH->SR & FLASH_SR_BSY) == 0UL) {
            return true;
        }
    }
    return false;
}

static bool flash_erase_page(uint32_t addr)
{
    if (!flash_wait_ready()) {
        return false;
    }
    if ((FLASH->CR & FLASH_CR_LOCK) != 0UL) {
        FLASH->KEYR = FLASH_KEY1;
        FLASH->KEYR = FLASH_KEY2;
    }
    FLASH->CR |= FLASH_CR_PER;
    FLASH->AR = addr;
    FLASH->CR |= FLASH_CR_STRT;
    bool ok = flash_wait_ready();
    FLASH->CR &= ~FLASH_CR_PER;
    if ((FLASH->SR & FLASH_SR_EOP) != 0UL) {
        FLASH->SR = FLASH_SR_EOP;
    }
    FLASH->CR |= FLASH_CR_LOCK;
    return ok;
}

static bool flash_program_halfwords(uint32_t addr, const uint16_t *hw, uint32_t count)
{
    if (!flash_wait_ready()) {
        return false;
    }
    if ((FLASH->CR & FLASH_CR_LOCK) != 0UL) {
        FLASH->KEYR = FLASH_KEY1;
        FLASH->KEYR = FLASH_KEY2;
    }
    FLASH->CR |= FLASH_CR_PG;
    for (uint32_t i = 0U; i < count; i++) {
        *(volatile uint16_t *)(addr + i * 2UL) = hw[i];  /* F103 仅支持 16bit 编程 */
        if (!flash_wait_ready()) {
            FLASH->CR &= ~FLASH_CR_PG;
            FLASH->CR |= FLASH_CR_LOCK;
            return false;
        }
    }
    FLASH->CR &= ~FLASH_CR_PG;
    if ((FLASH->SR & FLASH_SR_EOP) != 0UL) {
        FLASH->SR = FLASH_SR_EOP;
    }
    FLASH->CR |= FLASH_CR_LOCK;
    return true;
}

void param_load(void)
{
    const param_page_t *pa = (const param_page_t *)PARAM_PAGE_A;
    const param_page_t *pb = (const param_page_t *)PARAM_PAGE_B;
    bool va = page_is_valid(pa);
    bool vb = page_is_valid(pb);

    if (va && vb) {
        s_active = (pa->seq >= pb->seq) ? *pa : *pb;
        s_valid = true;
    } else if (va) {
        s_active = *pa;
        s_valid = true;
    } else if (vb) {
        s_active = *pb;
        s_valid = true;
    } else {
        memset(&s_active, 0, sizeof(s_active));
        s_active.magic = PARAM_MAGIC;
        s_active.version = PARAM_VERSION;
        s_active.seq = 0U;
        s_active.body.func = 0U;
        s_active.body.palette = 3U;
        s_active.body.brightness = CFG_DEFAULT_BRIGHT;
        s_active.body.lamp_off = 0U;
        s_active.crc32 = crc32_calc((const uint8_t *)&s_active,
                                    offsetof(param_page_t, crc32));
        s_valid = true;
    }
}

const param_body_t *param_get(void)
{
    return &s_active.body;
}

bool param_save(const param_body_t *body)
{
    if (body == NULL) {
        return false;
    }
    const param_page_t *pa = (const param_page_t *)PARAM_PAGE_A;
    const param_page_t *pb = (const param_page_t *)PARAM_PAGE_B;
    uint32_t target = PARAM_PAGE_A;

    if (page_is_valid(pa) && page_is_valid(pb)) {
        target = (pa->seq <= pb->seq) ? PARAM_PAGE_A : PARAM_PAGE_B;
    } else if (page_is_valid(pa)) {
        target = PARAM_PAGE_B;
    } else if (page_is_valid(pb)) {
        target = PARAM_PAGE_A;
    }

    param_page_t page;
    page.magic = PARAM_MAGIC;
    page.version = PARAM_VERSION;
    page.seq = s_active.seq + 1U;
    page.body = *body;
    page.crc32 = crc32_calc((const uint8_t *)&page, offsetof(param_page_t, crc32));

    if (!flash_erase_page(target)) {
        return false;
    }
    if (!flash_program_halfwords(target, (const uint16_t *)&page,
                                 sizeof(page) / 2UL)) {
        return false;
    }
    s_active = page;
    return page_is_valid((const param_page_t *)target);
}
