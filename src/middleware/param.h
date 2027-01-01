#ifndef PARAM_H
#define PARAM_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint8_t func;
    uint8_t palette;
    uint8_t brightness;
    uint8_t lamp_off;
} param_body_t;

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t seq;
    param_body_t body;
    uint32_t crc32;
} param_page_t;

void param_load(void);
const param_body_t *param_get(void);
bool param_save(const param_body_t *body);

#endif
