/* log.c — 轻量分级日志, 仅支持 %s %u %lu %d %ld %x %%, 避免链接完整 printf */
#include <stdarg.h>
#include <stddef.h>
#include "bsp_uart.h"
#include "log.h"

static const char s_prefix[4] = {'E', 'W', 'I', 'D'};

static uint16_t append_str(char *buf, uint16_t pos, uint16_t cap, const char *s)
{
    while ((*s != '\0') && (pos + 1U < cap)) {
        buf[pos++] = *s++;
    }
    return pos;
}

static uint16_t append_num(char *buf, uint16_t pos, uint16_t cap,
                           uint32_t v, bool negative, uint8_t base, bool upper)
{
    char tmp[12];
    uint8_t n = 0U;
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    do {
        tmp[n++] = digits[v % base];
        v /= base;
    } while ((v != 0U) && (n < sizeof(tmp)));
    if (negative && (pos + 1U < cap)) {
        buf[pos++] = '-';
    }
    while ((n > 0U) && (pos + 1U < cap)) {
        buf[pos++] = tmp[--n];
    }
    return pos;
}

void log_write(uint8_t level, const char *tag, const char *fmt, ...)
{
    if ((level > LOG_LEVEL) || (fmt == NULL)) {
        return;
    }
    char buf[160];
    uint16_t pos = 0U;
    const uint16_t cap = (uint16_t)sizeof(buf);

    buf[pos++] = '[';
    buf[pos++] = s_prefix[level & 3U];
    buf[pos++] = ']';
    buf[pos++] = '[';
    pos = append_str(buf, pos, cap, (tag != NULL) ? tag : "");
    pos = append_str(buf, pos, cap, "] ");

    va_list ap;
    va_start(ap, fmt);
    for (const char *p = fmt; (*p != '\0') && (pos + 2U < cap); p++) {
        if (*p != '%') {
            buf[pos++] = *p;
            continue;
        }
        p++;
        if (*p == '\0') {
            break;
        }
        if (*p == '%') {
            buf[pos++] = '%';
            continue;
        }
        bool long_arg = false;
        if (*p == 'l') {
            long_arg = true;
            p++;
            if (*p == '\0') {
                break;
            }
        }
        switch (*p) {
        case 's': {
            const char *s = va_arg(ap, const char *);
            pos = append_str(buf, pos, cap, (s != NULL) ? s : "(null)");
            break;
        }
        case 'u': {
            uint32_t v = long_arg ? va_arg(ap, uint32_t) : (uint32_t)va_arg(ap, unsigned int);
            pos = append_num(buf, pos, cap, v, false, 10U, false);
            break;
        }
        case 'd': {
            int32_t v = long_arg ? va_arg(ap, int32_t) : (int32_t)va_arg(ap, int);
            bool neg = (v < 0);
            pos = append_num(buf, pos, cap, neg ? (uint32_t)(-v) : (uint32_t)v, neg, 10U, false);
            break;
        }
        case 'x': {
            uint32_t v = long_arg ? va_arg(ap, uint32_t) : (uint32_t)va_arg(ap, unsigned int);
            pos = append_num(buf, pos, cap, v, false, 16U, false);
            break;
        }
        case 'X': {
            uint32_t v = long_arg ? va_arg(ap, uint32_t) : (uint32_t)va_arg(ap, unsigned int);
            pos = append_num(buf, pos, cap, v, false, 16U, true);
            break;
        }
        default:
            buf[pos++] = '%';
            if (pos + 2U < cap) {
                buf[pos++] = *p;
            }
            break;
        }
    }
    va_end(ap);

    if (pos + 2U < cap) {
        buf[pos++] = '\r';
        buf[pos++] = '\n';
    }
    (void)bsp_uart_write((const uint8_t *)buf, pos);
}
