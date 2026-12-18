#include <stdio.h>
#include <stdarg.h>
#include <stdint.h>
#include <string.h>

#include "esp_attr.h"
#include "bootlog.h"

#define BOOTLOG_MAGIC   0x424C4F47u     /* 'BLOG' */
#define BOOTLOG_BUF     1024

typedef struct {
    uint32_t magic;
    uint32_t len;
    char     buf[BOOTLOG_BUF];
} bootlog_t;

/* RTC 保留内存：软件复位/看门狗复位/panic 复位后内容还在；断电会丢 */
RTC_NOINIT_ATTR static bootlog_t s_blog;

void bootlog_dump_and_reset(void)
{
    if (s_blog.magic == BOOTLOG_MAGIC && s_blog.len > 0 && s_blog.len < BOOTLOG_BUF) {
        printf("\n---- previous boot log (%lu bytes) ----\n",
               (unsigned long)s_blog.len);
        printf("%.*s", (int)s_blog.len, s_blog.buf);
        printf("\n---------------------------------------\n");
    }

    s_blog.magic = BOOTLOG_MAGIC;
    s_blog.len = 0;
    s_blog.buf[0] = '\0';
}

void bootlog_printf(const char *fmt, ...)
{
    va_list ap;
    int n;

    if (s_blog.magic != BOOTLOG_MAGIC) {
        s_blog.magic = BOOTLOG_MAGIC;
        s_blog.len = 0;
    }
    if (s_blog.len >= BOOTLOG_BUF - 1) {
        return;
    }

    va_start(ap, fmt);
    n = vsnprintf(s_blog.buf + s_blog.len, BOOTLOG_BUF - s_blog.len, fmt, ap);
    va_end(ap);

    if (n > 0) {
        s_blog.len += (uint32_t)n;
        if (s_blog.len >= BOOTLOG_BUF) {
            s_blog.len = BOOTLOG_BUF - 1;
        }
    }
}
