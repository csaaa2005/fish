/*
 * 鱼骨动画（内置素材模式）
 *
 * 素材来自 PC 工具 tools/gen_fishbone.py 生成的 fishbone_data.c：
 *   "FBON" 包头 + 部件表（名称/宽高/枢轴/偏移）+ 每个部件的 8bit alpha 掩码
 *
 * 固件把鱼骨看成一条脊柱链：
 *   head → vertebra × 6（肋/背鳍挂在其中几节上）→ tail
 * 每节按 y = amp * sin(phase - i*0.9) 弯曲 → 游动波；尾鳍再叠一个摆动。
 */
#include <string.h>
#include <stdio.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "esp_log.h"

#include "lcd.h"
#include "menu.h"
#include "video_stream.h"
#include "fishbone_data.h"
#include "fish_anim.h"
#include "fish_legacy.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define TAG "fish_anim"

static bool s_drawn = false;
#define ANIM_PERIOD_MS   66                 /* ~15 fps */
#define ANIM_IDLE_US     (3 * 1000 * 1000)  /* 无视频流 3 秒后开始 */
#define ANIM_SPINE_N     6
#define ANIM_SPINE_LEN   24.0f

#define RGB565(r, g, b)  ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))
#define BONE_COLOR       RGB565(232, 226, 202)

/* ---------------- 素材包 ---------------- */

typedef struct {
    uint16_t w, h;
    uint8_t px, py;          /* 枢轴（图片坐标） */
    const uint8_t *data;     /* alpha 掩码 w*h */
} fb_part_t;

static fb_part_t s_head, s_vert, s_rib, s_tail, s_dorsal;

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool parse_pack(void)
{
    const uint8_t *p = fishbone_data;
    if (fishbone_data_len < 12 || memcmp(p, "FBON", 4) != 0) {
        ESP_LOGE(TAG, "bad pack");
        return false;
    }
    uint16_t n = rd16(p + 6);
    const uint8_t *rec = p + 12;
    for (uint16_t i = 0; i < n; i++, rec += 32) {
        if (12 + (i + 1) * 32 > fishbone_data_len) {
            break;
        }
        fb_part_t *dst = NULL;
        if (strcmp((const char *)rec, "head") == 0) {
            dst = &s_head;
        } else if (strcmp((const char *)rec, "vertebra") == 0) {
            dst = &s_vert;
        } else if (strcmp((const char *)rec, "rib") == 0) {
            dst = &s_rib;
        } else if (strcmp((const char *)rec, "tail") == 0) {
            dst = &s_tail;
        } else if (strcmp((const char *)rec, "dorsal") == 0) {
            dst = &s_dorsal;
        }
        if (dst != NULL) {
            dst->w = rd16(rec + 16);
            dst->h = rd16(rec + 18);
            dst->px = rec[20];
            dst->py = rec[21];
            dst->data = p + rd32(rec + 24);
        }
    }
    if (s_head.data == NULL || s_vert.data == NULL) {
        ESP_LOGE(TAG, "pack missing head/vertebra");
        return false;
    }
    return true;
}

/* ---------------- 绘制 ---------------- */

/* ST7789 要的是大端像素（高字节先发）；帧缓冲里存的是字节交换后的值 */
static inline uint16_t swap16(uint16_t v)
{
    return (uint16_t)((v >> 8) | (v << 8));
}

static inline uint16_t blend565(uint16_t bg, uint16_t fg, uint8_t a)
{
    int br = (bg >> 11) & 0x1F, bgc = (bg >> 5) & 0x3F, bb = bg & 0x1F;
    int fr = (fg >> 11) & 0x1F, fgc = (fg >> 5) & 0x3F, fb = fg & 0x1F;
    int r = br + ((fr - br) * a) / 255;
    int g = bgc + ((fgc - bgc) * a) / 255;
    int b = bb + ((fb - bb) * a) / 255;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

/* 在 (wx, wy)（世界坐标，对应部件枢轴）处按 angle 旋转绘制部件 */
static void draw_part(uint16_t *fb, const fb_part_t *p, float wx, float wy,
                      float angle, uint16_t color)
{
    if (p->data == NULL || p->w == 0 || p->h == 0) {
        return;
    }
    float c = cosf(angle), s = sinf(angle);
    int w = p->w, h = p->h;

    /* 枢轴到四角的最大距离 → 包围圆半径 */
    float dx0 = -(float)p->px, dy0 = -(float)p->py;
    float dx1 = (float)(w - p->px), dy1 = (float)(h - p->py);
    float r2 = dx0 * dx0 + dy0 * dy0;
    float t = dx0 * dx0 + dy1 * dy1;  if (t > r2) r2 = t;
    t = dx1 * dx1 + dy0 * dy0;        if (t > r2) r2 = t;
    t = dx1 * dx1 + dy1 * dy1;        if (t > r2) r2 = t;
    int rad = (int)sqrtf(r2) + 1;

    int x0 = (int)floorf(wx) - rad, x1 = (int)ceilf(wx) + rad;
    int y0 = (int)floorf(wy) - rad, y1 = (int)ceilf(wy) + rad;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > LCD_W - 1) x1 = LCD_W - 1;
    if (y1 > LCD_H - 1) y1 = LCD_H - 1;

    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            float ddx = (float)x - wx, ddy = (float)y - wy;
            /* 逆旋转到部件坐标 */
            float u = c * ddx + s * ddy + (float)p->px;
            float v = -s * ddx + c * ddy + (float)p->py;
            if (u < 0.0f || v < 0.0f || u >= (float)w || v >= (float)h) {
                continue;
            }
            uint8_t a = p->data[(int)v * w + (int)u];
            if (a == 0) {
                continue;
            }
            uint16_t *dst = &fb[y * LCD_W + x];
            uint16_t bg = swap16(*dst);
            *dst = swap16(blend565(bg, color, a));
        }
    }
}

/* ---------------- 动画参数 ---------------- */

typedef struct {
    volatile float speed;   /* px/s */
    volatile float amp;     /* 每节摆角幅度 rad */
    volatile float freq;    /* 摆频 Hz */
    volatile float wag;     /* 尾鳍额外摆幅 rad */
} fish_params_t;

static fish_params_t s_param = { 28.0f, 0.16f, 1.1f, 0.45f };

void fish_anim_set_params(float speed, float amp, float freq, float wag)
{
    s_param.speed = speed;
    s_param.amp = amp;
    s_param.freq = freq;
    s_param.wag = wag;
}

/* ---------------- 帧绘制 ---------------- */

static void draw_fish(uint16_t *fb, float x, float phase)
{
    memset(fb, 0, LCD_W * LCD_H * 2);

    float y = 122.0f + 12.0f * sinf(phase * 0.45f);
    float ang = 0.06f * sinf(phase * 0.5f);

    /* 头（枢轴 = 脖子，链的起点） */
    draw_part(fb, &s_head, x, y, ang, BONE_COLOR);

    float px = x, py = y;
    for (int i = 0; i < ANIM_SPINE_N; i++) {
        draw_part(fb, &s_vert, px, py, ang, BONE_COLOR);
        if (i >= 1 && i <= 3) {
            draw_part(fb, &s_rib, px, py, ang, BONE_COLOR);
        }
        if (i == 2) {
            draw_part(fb, &s_dorsal, px, py, ang, BONE_COLOR);
        }
        /* 脊柱弯曲：沿链路向前相位递减 → 行波 */
        ang += s_param.amp * sinf(phase - (float)i * 0.9f);
        px += ANIM_SPINE_LEN * cosf(ang);
        py += ANIM_SPINE_LEN * sinf(ang);
    }
    /* 尾鳍 */
    draw_part(fb, &s_tail, px, py,
              ang + s_param.wag * sinf(phase - (float)ANIM_SPINE_N * 0.9f + 0.6f),
              BONE_COLOR);
}

/* ---------------- 任务 ---------------- */

static void fish_anim_task(void *arg)
{
    (void)arg;
    if (!parse_pack()) {
        ESP_LOGE(TAG, "pack parse failed");
        vTaskDelete(NULL);
        return;
    }
    printf("fish_anim: pack ok (head %ux%u, vertebra %ux%u, rib %ux%u, tail %ux%u)\n",
           s_head.w, s_head.h, s_vert.w, s_vert.h, s_rib.w, s_rib.h, s_tail.w, s_tail.h);

    int64_t boot_us = esp_timer_get_time();
    int64_t last_t = boot_us;
    float x = 62.0f;
    float phase = 0.0f;

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(ANIM_PERIOD_MS));

        int64_t now = esp_timer_get_time();
        float dt = (float)(now - last_t) / 1000000.0f;
        last_t = now;
        if (dt > 0.2f) {
            dt = 0.2f;
        }

        int64_t vf = video_stream_last_frame_us();
        bool idle = (vf == 0) ? ((now - boot_us) > ANIM_IDLE_US)
                              : ((now - vf) > ANIM_IDLE_US);
        if (!idle || menu_is_active() || fish_legacy_display_mode() != 0) {
            continue;
        }

        uint16_t *fb = lcd_get_buffer();
        if (fb == NULL) {
            continue;
        }

        phase += 2.0f * (float)M_PI * s_param.freq * dt;
        if (phase > 10000.0f) {
            phase -= 10000.0f;      /* 防止 float 精度变差 */
        }
        x -= s_param.speed * dt;
        if (x < -210.0f) {
            x = (float)LCD_W + 20.0f;
        }

        bool first = !s_drawn;
        s_drawn = true;
        draw_fish(fb, x, phase);
        lcd_flush();
        if (first) {
            printf("fish_anim: first frame drawn\n");
        }
    }
}

bool fish_anim_start(void)
{
    BaseType_t r = xTaskCreate(fish_anim_task, "fish_anim", 6144, NULL, 3, NULL);
    return r == pdPASS;
}
