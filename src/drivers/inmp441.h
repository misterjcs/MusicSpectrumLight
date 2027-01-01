#ifndef INMP441_H
#define INMP441_H

#include <stdbool.h>
#include <stdint.h>

void inmp441_init(void);
bool inmp441_poll(int16_t *frame_out, uint16_t frame_len);
uint32_t inmp441_frame_count(void);
uint32_t inmp441_overrun_count(void);
bool inmp441_is_alive(void);

#endif
