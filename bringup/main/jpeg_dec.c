/*
 * JPEG 解码 —— 使用 ESP32-S3 ROM 中的 TJpgDec
 *
 * ROM 版 tjpgd 的配置（见 esp_rom/esp32s3/.../rom/tjpgd.h）：
 *   JD_FORMAT  = 0  → 输出 RGB888（3 字节/像素）
 *   JD_USE_SCALE = 1
 * 所以输出回调里把 RGB888 转成 RGB565，并按 ST7789 需要的大端字节序写入。
 */
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include <stdint.h>

#include "rom/tjpgd.h"
#include "jpeg_dec.h"

/* TJpgDec 工作区（内部 RAM） */
#define JPEG_WORK_SIZE  8192
static uint8_t s_work[JPEG_WORK_SIZE] __attribute__((aligned(4)));

typedef struct {
    const uint8_t *data;
    size_t  len;
    size_t  pos;
    uint16_t *dst;
    int     dst_w;
    int     dst_h;
    int     factor;     /* 放大倍数 = 1 << scale */
    uint32_t rects;     /* 输出块计数（调试用） */
} jpeg_ctx_t;

static UINT jpeg_in(JDEC *jd, BYTE *buff, UINT n)
{
    jpeg_ctx_t *c = (jpeg_ctx_t *)jd->device;
    size_t left = c->len - c->pos;
    if (left < n) {
        n = (UINT)left;
    }
    if (buff) {
        memcpy(buff, c->data + c->pos, n);
    }
    c->pos += n;
    return n;
}

static UINT jpeg_out(JDEC *jd, void *bitmap, JRECT *rect)
{
    jpeg_ctx_t *c = (jpeg_ctx_t *)jd->device;
    const uint8_t *src = (const uint8_t *)bitmap;
    int w = (int)rect->right  - (int)rect->left + 1;
    int h = (int)rect->bottom - (int)rect->top  + 1;
    int f = c->factor;

    if (f == 1) {
        /* 快速路径：1:1，直接写一行 */
        for (int y = 0; y < h; y++) {
            int dy = (int)rect->top + y;
            if (dy >= c->dst_h) continue;
            uint16_t *row = c->dst + (size_t)dy * c->dst_w + rect->left;
            const uint8_t *sp = src + (size_t)y * w * 3;
            for (int x = 0; x < w; x++) {
                const uint8_t *p = sp + (size_t)x * 3;
                uint16_t v = (uint16_t)(((p[0] >> 3) << 11) |
                                        ((p[1] >> 2) << 5)  |
                                         (p[2] >> 3));
                row[x] = (uint16_t)((v >> 8) | (v << 8));      /* 大端给 ST7789 */
            }
        }
        c->rects++;
        return 1;
    }

    /* 放大路径：解码用 scale 缩小后，在这里放大 f×f 倍填满整屏 */
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            const uint8_t *p = src + (size_t)(y * w + x) * 3;   /* RGB888 */
            uint16_t v = (uint16_t)(((p[0] >> 3) << 11) |
                                    ((p[1] >> 2) << 5)  |
                                     (p[2] >> 3));
            v = (uint16_t)((v >> 8) | (v << 8));                /* 大端给 ST7789 */

            int dx = ((int)rect->left + x) * f;
            int dy = ((int)rect->top  + y) * f;
            for (int j = 0; j < f; j++) {
                int yy = dy + j;
                if (yy >= c->dst_h) break;
                uint16_t *row = c->dst + (size_t)yy * c->dst_w;
                for (int i = 0; i < f; i++) {
                    if (dx + i < c->dst_w) {
                        row[dx + i] = v;
                    }
                }
            }
        }
    }
    c->rects++;
    return 1;
}

bool jpeg_decode_rgb565(const uint8_t *jpg, size_t len,
                        uint16_t *dst, int dst_w, int dst_h, int scale)
{
    if (jpg == NULL || dst == NULL || len == 0) {
        return false;
    }
    if (scale < 0 || scale > 3) {
        scale = 0;
    }

    jpeg_ctx_t ctx = {
        .data   = jpg,
        .len    = len,
        .pos    = 0,
        .dst    = dst,
        .dst_w  = dst_w,
        .dst_h  = dst_h,
        .factor = 1 << scale,
        .rects  = 0,
    };
    JDEC jd;

    JRESULT res = jd_prepare(&jd, jpeg_in, s_work, sizeof(s_work), &ctx);
    if (res != JDR_OK) {
        printf("jpeg: jd_prepare failed (%d)\n", (int)res);
        return false;
    }

    int dec_scale = 0;      /* TJpgDec 解码缩放 */
    int factor = 1;         /* 输出回调放大倍数 */

    if ((int)jd.width == dst_w && (int)jd.height == dst_h) {
        /* 原图就是目标尺寸：可按 max_scale 缩小解码，再放大回来 */
        dec_scale = scale;
        factor = 1 << dec_scale;
    } else {
        /* 原图可能已经是缩小后的尺寸（120/60/30…），按需放大到目标尺寸 */
        while ((int)jd.width * factor < dst_w && factor < 8) {
            factor <<= 1;
        }
        if ((int)jd.width * factor != dst_w ||
            (int)jd.height * factor != dst_h) {
            printf("jpeg: size %ux%u cannot fit %dx%d\n",
                   (unsigned)jd.width, (unsigned)jd.height, dst_w, dst_h);
            return false;
        }
        dec_scale = 0;
    }
    ctx.factor = factor;

    res = jd_decomp(&jd, jpeg_out, (BYTE)dec_scale);
    if (res != JDR_OK) {
        printf("jpeg: jd_decomp failed (%d) after %lu rects\n",
               (int)res, (unsigned long)ctx.rects);
        return false;
    }
    return true;
}
