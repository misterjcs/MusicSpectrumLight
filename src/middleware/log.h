#ifndef LOG_H
#define LOG_H

#include <stdint.h>

#define LOG_LVL_ERROR 0
#define LOG_LVL_WARN  1
#define LOG_LVL_INFO  2
#define LOG_LVL_DEBUG 3

#ifndef LOG_LEVEL
#define LOG_LEVEL 2
#endif

void log_write(uint8_t level, const char *tag, const char *fmt, ...);

#define LOG_E(tag, fmt, ...) do { if (LOG_LEVEL >= LOG_LVL_ERROR) log_write(LOG_LVL_ERROR, tag, fmt, ##__VA_ARGS__); } while (0)
#define LOG_W(tag, fmt, ...) do { if (LOG_LEVEL >= LOG_LVL_WARN)  log_write(LOG_LVL_WARN,  tag, fmt, ##__VA_ARGS__); } while (0)
#define LOG_I(tag, fmt, ...) do { if (LOG_LEVEL >= LOG_LVL_INFO)  log_write(LOG_LVL_INFO,  tag, fmt, ##__VA_ARGS__); } while (0)
#define LOG_D(tag, fmt, ...) do { if (LOG_LEVEL >= LOG_LVL_DEBUG) log_write(LOG_LVL_DEBUG, tag, fmt, ##__VA_ARGS__); } while (0)

#endif
