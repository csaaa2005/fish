/*
 * 鱼（移植自 LegacyMemoryPool / GPL-3.0）
 *
 * 画面：无视频流时显示鱼缸里的鱼（像素鱼，4 帧，按 tailPhase 选帧 + 尾巴弯曲）
 * 游动：tailPhase 由 swimBeat[species] 推进；swimPose 给出身体倾角和尾摆；
 *       draw 时按源列弯曲（与上游 render.cpp fish() 一致）。
 * 保存：NVS 命名空间 "fishtank"。
 */
#include <string.h>
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <stdbool.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "esp_random.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "nvs_flash.h"
#include "nvs.h"

#include "lcd.h"
#include "menu.h"
#include "video_stream.h"
#include "fish_legacy.h"
#include "legacy_types.h"
#include "fish_db.h"
#include "tank_scene.h"
#include "mic.h"

#define TAG "fish_legacy"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define LW              240
#define LH              240
#define LEGACY_MAX      16         /* 鱼缸最多 16 条 */
#define LEGACY_HIST     64         /* historySize */
#define LEGACY_ADULT    600000u    /* adultGrowth */
#define LEGACY_IDLE_US  (3 * 1000 * 1000)
#define LEGACY_PERIOD_MS 33        /* ~30 fps */
#define NVS_NS          "fishtank"
#define NVS_KEY         "roster"

typedef struct { float x, y; } lpt_t;

typedef struct {
    uint8_t used;
    uint8_t species, variant, shiny, marked;
    uint32_t id, growth;
    float x, y, vx, vy;
    float depth, goal_x, cruise;
    float kick, activity, social;
    float tail_phase;
    int8_t facing_right;
    uint32_t next_turn;
    uint8_t head;
    lpt_t path[LEGACY_HIST];
} legacy_fish_t;

#define LEGACY_FOODS 12

typedef struct {
    float x, y;
    bool live;
    uint8_t kind;
    float rest;
} legacy_food_t;

static legacy_food_t s_food[LEGACY_FOODS];
/* 手绘自定义鱼 */
#define CUSTOM_SPECIES 0xFF
#define CUSTOM_MAX 8
#define SPR_SLOT_SIZE 4096
static uint8_t s_custom_w[CUSTOM_MAX];
static uint8_t s_custom_h[CUSTOM_MAX];
static uint16_t *s_custom[CUSTOM_MAX];

static void custom_load(void);

static uint32_t s_startle_until = 0;
static bool s_sleep = false;
static legacy_fish_t s_fish[LEGACY_MAX];
static uint32_t s_next_id = 1;
static bool s_started = false;
static uint8_t s_form = 3;      /* 1 字符 / 2 轮廓 / 3 像素 */
static uint8_t s_speed_level = 2;
static const float s_speed_mult[5] = { 0.35f, 0.6f, 1.0f, 1.5f, 2.2f };

static void save_roster(void);   /* 在 update_fish 里吃食后保存 */
static void draw_custom_fish(uint16_t *fb, const legacy_fish_t *f);   /* 手绘鱼绘制（定义在后面） */

/* ---------------- 小工具 ---------------- */

static inline float clampf(float n, float lo, float hi)
{
    return n < lo ? lo : (n > hi ? hi : n);
}

static float wave(float a)
{
    const float pi = 3.14159265359f;
    a -= (float)((int)(a / (2.0f * pi))) * (2.0f * pi);
    if (a > pi) a -= 2.0f * pi;
    if (a < -pi) a += 2.0f * pi;
    float v = 1.27323954f * a - 0.405284735f * a * fabsf(a);
    return v + 0.225f * (v * fabsf(v) - v);
}

/* 有正水平分母的 atan 近似（上游 aquarium.cpp courseAngle） */
static float course_angle(float v)
{
    float a = fabsf(v);
    float r = a > 1.0f ? 1.0f / a : a;
    float angle = r * (0.78539816f + 0.273f * (1.0f - r));
    if (a > 1.0f) {
        angle = 1.57079633f - angle;
    }
    return v < 0 ? -angle : angle;
}

static float fish_scale_growth(uint32_t growth)
{
    return 0.72f + 0.28f * ((float)growth / (float)LEGACY_ADULT);
}

static float swim_effort(const legacy_fish_t *f)
{
    return clampf((fabsf(f->vx) + 0.5f * fabsf(f->vy)) / 52.0f, 0.0f, 1.0f);
}

static float swim_beat(uint8_t species)
{
    static const float beats[] = {
        10.4f, 5.4f, 13.f, 13.f, 5.4f, 5.4f, 10.4f, 5.4f, 13.f, 5.4f, 10.4f, 13.f, 9.3f, 7.6f,
        11.4f, 4.8f, 9.2f, 9.8f, 6.8f, 4.6f, 5.6f, 3.9f, 5.2f, 7.4f, 6.f, 7.7f, 5.2f, 4.2f,
    };
    if (species >= sizeof(beats) / sizeof(beats[0])) {
        return 8.0f;
    }
    return beats[species];
}

static inline uint16_t swap16(uint16_t v)
{
    return (uint16_t)((v >> 8) | (v << 8));
}

static uint16_t fade565(uint16_t c, unsigned a)
{
    if (a > 255) {
        a = 255;
    }
    return (uint16_t)((((c >> 11) * a / 255) << 11) |
                      ((((c >> 5) & 63) * a / 255) << 5) |
                      ((c & 31) * a / 255));
}

static void put_px(uint16_t *fb, int x, int y, uint16_t color);

static uint16_t rgb565(unsigned r, unsigned g, unsigned b)
{
    return (uint16_t)(((r & 248) << 8) | ((g & 252) << 3) | (b >> 3));
}

/* 鱼食（上游 scene_objects.cpp morsel() 的 stage 3） */
static void draw_food(uint16_t *fb)
{
    static const uint8_t stencil[4][7] = {
        {0x1c, 0x3e, 0x7f, 0x7f, 0x7f, 0x3e, 0x1c},
        {0x03, 0x0f, 0x1f, 0x3e, 0x7c, 0x78, 0x60},
        {0x1f, 0x3f, 0x70, 0x60, 0x60, 0x73, 0x3e},
        {0x08, 0x1c, 0x3e, 0x7f, 0x3e, 0x1c, 0x08},
    };
    for (int i = 0; i < LEGACY_FOODS; i++) {
        const legacy_food_t *fd = &s_food[i];
        if (!fd->live) {
            continue;
        }
        uint16_t ink;
        switch (fd->kind) {
        case 0: ink = rgb565(255, 195, 61); break;
        case 1: ink = rgb565(113, 246, 107); break;
        case 2: ink = rgb565(255, 111, 116); break;
        default: ink = rgb565(162, 145, 255); break;
        }
        const uint16_t fill = fade565(ink, 205);
        const int x = (int)fd->x, y = (int)fd->y;
        for (int row = 0; row < 7; row++) {
            const unsigned band = stencil[fd->kind][row];
            for (int col = 0; col < 7; col++) {
                const unsigned bit = 1u << col;
                if (!(band & bit)) {
                    continue;
                }
                const bool inner = row > 0 && row < 6 && col > 0 && col < 6 &&
                                   (stencil[fd->kind][row - 1] & bit) &&
                                   (stencil[fd->kind][row + 1] & bit) &&
                                   (band & (bit >> 1)) && (band & (bit << 1));
                put_px(fb, x + col - 3, y + row - 3, inner ? fill : ink);
            }
        }
    }
}

static void put_px(uint16_t *fb, int x, int y, uint16_t color)
{
    if ((unsigned)x < LW && (unsigned)y < LH) {
        fb[y * LW + x] = swap16(color);
    }
}

/* ---------------- 绘制（上游 render.cpp fish() 的移植） ---------------- */

static void draw_fish(uint16_t *fb, const legacy_fish_t *f, uint32_t now, int slot)
{
    if (!f->used) {
        return;
    }
    if (f->species == CUSTOM_SPECIES) {
        draw_custom_fish(fb, f);
        return;
    }
    const legacy_species_t *sp = &fish_db[f->species];

    const float growth = fish_scale_growth(f->growth);
    const float body = 1.48f * growth;
    const int face = f->facing_right ? 1 : -1;
    const float effort = swim_effort(f);

    const float angle = clampf(0.56f * course_angle(f->vy * face / (24.0f + fabsf(f->vx))),
                               -0.5f, 0.5f);
    float draw_angle = angle;
    const float bob = wave(f->tail_phase - 0.9f) * (1.4f + 1.4f * effort);
    const float px = f->x, py = f->y + bob;
    /* 注意：cs 必须是 cos（wave(a+π/2)），sn 是 sin（wave(a)）—— 写反会让整条鱼转 90° */
    const float cs = wave(draw_angle + 1.57079633f), sn = wave(draw_angle);
    const float tail = wave(f->tail_phase) * (3.5f + 3.5f * effort);

    const unsigned cw = ((f->variant <= 2 ? f->variant : 0) * 2) + (f->shiny ? 1 : 0);
    const uint16_t *ramp = sp->colourways[cw];

    /* 稀有鱼的尾迹 */
    if (sp->rarity >= 2) {
        for (unsigned i = 3; i < 24; i += 4) {
            const lpt_t *p = &f->path[(f->head + LEGACY_HIST - i) & (LEGACY_HIST - 1)];
            put_px(fb, (int)p->x, (int)p->y + ((i & 4) ? 5 : -5),
                   fade565(ramp[3], 190 - i * 6));
        }
    }

    const unsigned frame = ((unsigned)(f->tail_phase * 4.0f / 6.2831853f)) & 3;
    const uint16_t *pixels = sp->sprites + frame * sp->width * sp->height;

    /* 形态：1 字符 / 2 轮廓 / 3 像素（上游 render.cpp fish() 的 stage） */
    const uint32_t phase = now / 125u + (uint32_t)slot * 3u;
    const unsigned blink = phase % 12u;
    const uint16_t ink = (sp->rarity == 1)
                                 ? fade565(ramp[2], 179u + (blink < 6 ? blink : 11 - blink) * 14u)
                                 : ramp[2];
    const uint16_t accent = ramp[3];
    uint16_t glyph_ink[6];
    glyph_ink[0] = 0;
    glyph_ink[1] = fade565(ink, 185);
    glyph_ink[2] = fade565(accent, 196);
    glyph_ink[3] = ink;
    glyph_ink[4] = accent;
    glyph_ink[5] = 0xf7ff;
    const uint8_t *marks = sp->characters +
        (frame + (f->facing_right ? 0u : 4u)) * ((unsigned)sp->width * sp->height / 2u);

    const float inv_size = 1.0f / body;
    const float inv_w = 1.0f / (float)sp->width;
    const float half_w = sp->width * body * 0.5f;
    const float half_h = sp->height * body * 0.5f;
    const float flex = fabsf(tail) * growth;
    const int dx = (int)(half_w * fabsf(cs) + (half_h + flex) * fabsf(sn)) + 3;
    const int dy = (int)(half_w * fabsf(sn) + (half_h + flex) * fabsf(cs)) + 3;

    int first_y = (int)py - dy, last_y = (int)py + dy;
    int first_x = (int)px - dx, last_x = (int)px + dx;
    if (first_y < 0) first_y = 0;
    if (first_x < 0) first_x = 0;
    if (last_y > LH - 1) last_y = LH - 1;
    if (last_x > LW - 1) last_x = LW - 1;

    /* 尾巴弯曲量按“源列”计算（不是目标像素） */
    float bend[64];
    for (int sx = 0; sx < sp->width && sx < 64; sx++) {
        const float spine = (float)sx - sp->width * 0.5f;
        const float rear = clampf((-spine * inv_w - 0.18f) * 3.125f, 0.0f, 1.0f);
        bend[sx] = tail * rear * rear * growth;
    }

    for (int y = first_y; y <= last_y; y++) {
        const float yy = (float)y - py;
        for (int x = first_x; x <= last_x; x++) {
            const float xx = (float)x - px;
            const float along = (xx * cs + yy * sn) * face;
            const float sample_x = along * inv_size + sp->width * 0.5f + 0.5f;
            if (sample_x < 0.0f || sample_x >= (float)sp->width) {
                continue;
            }
            const int sx = (int)sample_x;
            const float offset = (yy * cs - xx * sn) - bend[sx];
            const float sample_y = offset * inv_size + sp->height * 0.5f + 0.5f;
            if (sample_y < 0.0f || sample_y >= (float)sp->height) {
                continue;
            }
            const int sy = (int)sample_y;
            /* 鲸鱼（5 号 利维坦GC巨鲸）上下方向反：垂直翻转采样 */
            const int syv = (f->species == 5) ? (sp->height - 1 - sy) : sy;
            const int pidx = syv * sp->width + sx;
            uint16_t color;
            if (s_form == 1) {
                /* 字符形态：4bit 字符图 → 6 色（0 透明） */
                const uint8_t packed = marks[pidx >> 1];
                const uint8_t nib = (uint8_t)((packed >> ((pidx & 1) ? 4 : 0)) & 15);
                color = (nib < 6) ? glyph_ink[nib] : 0;
            } else if (s_form == 2) {
                /* 轮廓形态：边缘描线，内部只留稀疏闪烁 */
                color = pixels[pidx];
                if (color == 0) {
                    continue;
                }
                const bool edge = (sx == 0) || (syv == 0) || (sx + 1 == sp->width) ||
                                  (syv + 1 == sp->height) ||
                                  pixels[pidx - 1] == 0 || pixels[pidx + 1] == 0 ||
                                  pixels[pidx - sp->width] == 0 || pixels[pidx + sp->width] == 0;
                if (color == 0xf7ff) {
                    /* 白色（眼睛等）保留 */
                } else if (edge) {
                    color = (syv < sp->height / 2) ? ink : accent;
                } else if (((pidx + phase * 3u) % 29u) == 0) {
                    color = fade565(accent, 145);
                } else {
                    continue;
                }
            } else {
                color = pixels[pidx];
                if (color == 0) {
                    continue;
                }
                /* 色型替换（上游 stage 3） */
                if (cw && color != 0xf7ff) {
                    for (unsigned shade = 0; shade < 5; shade++) {
                        if (color == sp->colourways[0][shade]) {
                            color = ramp[shade];
                            break;
                        }
                    }
                }
            }
            if (color == 0) {
                continue;
            }
            fb[y * LW + x] = swap16(color);
        }
    }
}

/* 音乐时叠加频谱柱（底部 16 根，柱高 0..15 → 每级 3 像素，最高 45） */
static void draw_spectrum(uint16_t *fb)
{
    uint8_t bars[MIC_BAND_COUNT];
    const int n = mic_get_spectrum(bars, MIC_BAND_COUNT);
    if (n <= 0) {
        return;
    }
    static const uint8_t stops[5][3] = {
        {0, 110, 255}, {0, 255, 220}, {80, 255, 60}, {255, 230, 0}, {255, 60, 60}
    };
    const int bw = LW / n;
    for (int b = 0; b < n; b++) {
        const int h = (int)bars[b] * 3;
        if (h <= 0) {
            continue;
        }
        const float t = (float)b / (float)(n - 1) * 4.0f;
        const int s0 = (int)t;
        const int s1 = (s0 + 1 < 5) ? s0 + 1 : s0;
        const float f = t - (float)s0;
        const uint16_t c = rgb565(
            (unsigned)(stops[s0][0] + (stops[s1][0] - stops[s0][0]) * f),
            (unsigned)(stops[s0][1] + (stops[s1][1] - stops[s0][1]) * f),
            (unsigned)(stops[s0][2] + (stops[s1][2] - stops[s0][2]) * f));
        for (int x = b * bw; x < b * bw + bw - 1 && x < LW; x++) {
            for (int y = LH - 1; y > LH - 1 - h && y >= 0; y--) {
                put_px(fb, x, y, c);
            }
        }
    }
}
/* ---------------- 游动（上游 aquarium.cpp swim() 的简化移植） ---------------- */

static void update_fish(legacy_fish_t *f, float dt, uint32_t now, int slot)
{
    if (!f->used) {
        return;
    }
    const legacy_species_t *sp = &fish_db[f->species < 28 ? f->species : 0];
    const float growth = fish_scale_growth(f->growth);
    const float size = 1.48f * growth;
    const float half_w = size * sp->width * 0.5f;
    const float half_h = size * sp->height * 0.5f;
    const float margin = half_w + 3.0f;
    const float vert = half_h + 4.0f;

    if (now >= f->next_turn || fabsf(f->x - f->goal_x) < 9.0f) {
        if ((esp_random() % 100) < 22) {
            f->facing_right = !f->facing_right;
        }
        /* 目标可以超出屏幕：鱼会游出边界，再从另一侧进入 */
        f->goal_x = f->x + (f->facing_right ? 1.0f : -1.0f) * (58.0f + (float)(esp_random() % 100));
        f->next_turn = now + 1950 + esp_random() % 3600;
        f->cruise = 0.72f + 0.006f * (float)(esp_random() % 101);
        f->depth = 64.0f + (float)(esp_random() % 110);
    }

    const float phase = (float)(now % 240000) * 0.001f + (float)slot * 2.17f;
    float speed = 23.0f + (float)sp->rarity * 5.0f + (float)slot;
    float ty = f->depth + 7.0f * wave(phase * (1.0f + (float)sp->rarity * 0.15f));

    /* 物种特有的水层 / 速度（上游 swim() 的 switch 摘录） */
    switch (f->species) {
    case 0: ty = 71.0f + slot * 8.0f + 3.0f * wave(phase); break;
    case 1: speed = wave(phase * 0.66f) > 0.56f ? 3.0f : 25.0f;
            ty = f->depth + 16.0f * wave(phase * 0.78f); break;
    case 7: speed = wave(phase * 1.6f) > 0.37f ? 0.0f : 23.0f; ty = 217.0f; break;
    case 9: speed = 37.0f; ty = f->depth + 22.0f * wave(phase * 0.41f); break;
    case 12: ty = 145.0f + 16.0f * wave(phase * 0.56f); speed = 26.0f; break;
    case 13: ty = 161.0f + 12.0f * wave(phase * 0.87f); speed = 20.0f; break;
    case 14: ty = 119.0f + 27.0f * wave(phase * 0.47f); speed = 31.0f; break;
    case 15: ty = 123.0f + 36.0f * wave(phase * 0.25f); speed = 17.0f; break;
    case 16: ty = 188.0f + 6.0f * wave(phase * 0.6f); speed = 24.0f; break;
    case 17: ty = 76.0f + 10.0f * wave(phase * 0.73f); speed = 34.0f; break;
    case 18: ty = 124.0f + 8.0f * wave(phase * 0.51f); speed = 23.0f; break;
    case 19: ty = f->depth + 9.0f * wave(phase * 0.88f); speed = 18.0f + 17.0f * swim_effort(f); break;
    case 20: ty = 181.0f + 8.0f * wave(phase * 0.42f); speed = 20.0f; break;
    case 21: ty = 164.0f + 13.0f * wave(phase * 0.48f); speed = 14.0f; break;
    case 22: ty = f->depth + 9.0f * wave(phase * 0.57f); speed = 21.0f; break;
    case 23: ty = 132.0f + 18.0f * wave(phase * 0.48f); speed = 32.0f; break;
    case 24: ty = 188.0f + 6.0f * wave(phase * 0.6f); speed = 17.0f; break;
    case 25: ty = f->depth + 6.0f * wave(phase * 0.68f); speed = 22.0f; break;
    case 26: ty = 146.0f + 12.0f * wave(phase * 0.37f); speed = 28.0f; break;
    case 27: ty = f->depth + 16.0f * wave(phase * 0.32f); speed = 18.0f; break;
    default: break;
    }

    /* 上游：kick → stroke 控制速度起伏；activity / cruise 也参与 */
    f->kick += dt * (2.65f + f->activity * 0.58f);
    if (f->kick > 6.2831853f) {
        f->kick -= 6.2831853f;
    }
    const float stroke = clampf(wave(f->kick), 0.0f, 1.0f);
    speed *= f->activity * f->cruise * (0.77f + 0.82f * stroke * stroke);
    speed *= s_speed_mult[s_speed_level];

    /* 喂食 / 受惊 / 睡觉 的目标 */
    float tx = f->goal_x;
    int food = -1;
    if (s_sleep) {
        tx = f->x;
        ty = 174.0f + (float)slot * 4.0f;
        speed = 6.0f;
    } else if (now < s_startle_until) {
        tx = (f->x > (float)LW / 2.0f) ? 12.0f : (float)(LW - 12);
        ty = 60.0f + (float)slot * 10.0f;
        speed = 112.0f;
    } else {
        float best = 1e9f;
        for (int i = 0; i < LEGACY_FOODS; i++) {
            if (!s_food[i].live) {
                continue;
            }
            const float dx = s_food[i].x - f->x, dy = s_food[i].y - f->y;
            const float d2 = dx * dx + dy * dy;
            if (d2 < best) {
                best = d2;
                food = i;
            }
        }
        if (food >= 0) {
            tx = s_food[food].x;
            ty = s_food[food].y;
            speed = 92.0f;
        }
    }
    /* 避让 / 同行（上游 swim() 的 steering 循环） */
    float steer_x = 0.0f, steer_y = 0.0f;
    for (int j = 0; j < LEGACY_MAX; j++) {
        if (j == slot || !s_fish[j].used) {
            continue;
        }
        const legacy_fish_t *o = &s_fish[j];
        const legacy_species_t *osp = &fish_db[o->species];
        const float dx = f->x - o->x, dy = f->y - o->y;
        const float closing = (o->vx - f->vx) * (dx >= 0 ? 1.0f : -1.0f);
        const float ahead = clampf(fabsf(dx) - clampf(closing, 0.0f, 160.0f) * .34f, 0.0f, 320.0f);
        const float osize = 1.48f * fish_scale_growth(o->growth);
        const float clearance = 22.0f + half_w + .5f * osize * osp->width;
        const float lane = clampf(6.0f + half_h + .5f * osize * osp->height, 24.0f, 58.0f);
        if (ahead < clearance && fabsf(dy) < lane) {
            const float wgt = (1.0f - ahead / clearance) * (1.0f - fabsf(dy) / lane);
            steer_y += (dy > 0.0f || (dy == 0.0f && slot > j) ? 48.0f : -48.0f) * wgt;
            steer_x += dx * wgt;
        } else if (f->species == o->species && fabsf(dx) < 92.0f && fabsf(dy) < 55.0f) {
            steer_x += (o->vx - f->vx) * .19f * f->social;
            steer_y -= dy * .25f * f->social;
        }
    }

    const float vx_t = steer_x + clampf((tx - f->x) * 1.3f, -speed, speed);
    f->vx += (vx_t - f->vx) * (dt * 3.7f);
    if (fabsf(f->vx) > 5.0f) {
        f->facing_right = f->vx > 0.0f;
    }
    const float vy_t = steer_y + clampf((ty - f->y) * 1.4f, -speed, speed);
    f->vy += (vy_t - f->vy) * (dt * 2.9f);

    f->x += f->vx * dt;
    f->y += f->vy * dt;
    /* 穿出边界 → 从另一侧再进来 */
    if (f->x > (float)LW + margin + 8.0f) {
        f->x = -margin - 8.0f;
        for (int k = 0; k < LEGACY_HIST; k++) { f->path[k].x = f->x; f->path[k].y = f->y; }
    } else if (f->x < -margin - 8.0f) {
        f->x = (float)LW + margin + 8.0f;
        for (int k = 0; k < LEGACY_HIST; k++) { f->path[k].x = f->x; f->path[k].y = f->y; }
    }
    f->y = clampf(f->y, vert, (float)LH - vert - 6.0f);
    if (food >= 0 && s_food[food].live) {
        const float dx = s_food[food].x - f->x, dy = s_food[food].y - f->y;
        const float reach = 9.0f * growth;
        if (dx * dx + dy * dy < reach * reach) {
            s_food[food].live = false;
            f->growth += 35000;
            if (f->growth > LEGACY_ADULT) {
                f->growth = LEGACY_ADULT;
            }
            save_roster();
            printf("fish: eat species=%u growth=%u\n", (unsigned)f->species, (unsigned)f->growth);
        }
    }

    /* 随时间长大（上游 growth += elapsed，成体 = 600000 ≈ 10 分钟；吃食另加 35000） */
    if (f->growth < LEGACY_ADULT) {
        f->growth += (uint32_t)(dt * 1000.0f);
        if (f->growth > LEGACY_ADULT) {
            f->growth = LEGACY_ADULT;
        }
    }

    const float effort = swim_effort(f);
    f->tail_phase += dt * swim_beat(f->species) * (0.9f + 0.75f * effort) * s_speed_mult[s_speed_level];
    if (f->tail_phase >= 6.2831853f) {
        f->tail_phase -= 6.2831853f;
    }

    f->head = (uint8_t)((f->head + 1) & (LEGACY_HIST - 1));
    f->path[f->head].x = f->x;
    f->path[f->head].y = f->y;
}

/* ---------------- NVS 保存 ---------------- */

static void save_roster(void)
{
    uint8_t count = 0;
    for (int i = 0; i < LEGACY_MAX; i++) {
        if (s_fish[i].used) {
            count++;
        }
    }
    uint8_t buf[1 + LEGACY_MAX * 8];
    buf[0] = count;
    int o = 1;
    for (int i = 0; i < LEGACY_MAX; i++) {
        const legacy_fish_t *f = &s_fish[i];
        if (!f->used) {
            continue;
        }
        buf[o + 0] = f->species;
        buf[o + 1] = f->variant;
        buf[o + 2] = f->shiny;
        buf[o + 3] = f->marked;
        memcpy(&buf[o + 4], &f->growth, 4);
        o += 8;
    }
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    nvs_set_blob(h, NVS_KEY, buf, (size_t)o);
    nvs_commit(h);
    nvs_close(h);
}

static void load_speed(void)
{
    uint8_t v = 2;
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    size_t len = sizeof(v);
    if (nvs_get_u8(h, "speed", &v) == ESP_OK && v <= 4) {
        s_speed_level = v;
    }
    nvs_close(h);
}

static void save_speed(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    nvs_set_u8(h, "speed", s_speed_level);
    nvs_commit(h);
    nvs_close(h);
}

static void load_roster(void)
{
    memset(s_fish, 0, sizeof(s_fish));
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    uint8_t buf[1 + LEGACY_MAX * 8];
    size_t len = sizeof(buf);
    esp_err_t err = nvs_get_blob(h, NVS_KEY, buf, &len);
    nvs_close(h);
    if (err != ESP_OK || len < 1) {
        return;
    }
    uint8_t count = buf[0];
    if (count > LEGACY_MAX) {
        count = LEGACY_MAX;
    }
    for (int i = 0; i < count && (size_t)(1 + i * 8 + 8) <= len; i++) {
        const uint8_t *p = buf + 1 + i * 8;
        legacy_fish_t *f = &s_fish[i];
        f->used = 1;
        f->species = p[0];
        f->variant = p[1];
        f->shiny = p[2];
        f->marked = p[3];
        memcpy(&f->growth, p + 4, 4);
        if (f->species >= 28 && f->species != CUSTOM_SPECIES) {
            f->species = 0;
        }
        if (f->species == CUSTOM_SPECIES) {
            /* 手绘鱼的 variant = 像素图槽位 0..CUSTOM_MAX-1 */
            if (f->variant >= CUSTOM_MAX) {
                f->variant = 0;
            }
        } else if (f->variant > 2) {
            f->variant = 0;
        }
        if (f->growth > LEGACY_ADULT) {
            f->growth = LEGACY_ADULT;
        }
        f->id = s_next_id++;
        f->x = 40.0f + (float)(esp_random() % 160);
        f->y = 70.0f + (float)(esp_random() % 110);
        f->depth = f->y;
        f->goal_x = f->x;
        f->facing_right = (esp_random() & 1) ? 1 : 0;
        f->cruise = 0.85f;
        f->tail_phase = (float)(esp_random() % 628) * 0.01f;
        f->kick = f->tail_phase;
        f->activity = 0.75f + (float)(esp_random() % 51) * 0.01f;
        f->social = 0.25f + (float)(esp_random() % 76) * 0.01f;
        f->head = 0;
        for (int k = 0; k < LEGACY_HIST; k++) {
            f->path[k].x = f->x;
            f->path[k].y = f->y;
        }
    }
}

/* ---------------- 对外接口 ---------------- */

bool fish_legacy_set_form(uint8_t form)
{
    if (form < 1 || form > 3) {
        return false;
    }
    s_form = form;
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "form", form);
        nvs_commit(h);
        nvs_close(h);
    }
    printf("fish: form=%u\n", (unsigned)form);
    return true;
}

uint8_t fish_legacy_form(void)
{
    return s_form;
}
bool fish_legacy_set_speed(uint8_t level)
{
    if (level > 4) {
        return false;
    }
    s_speed_level = level;
    save_speed();
    return true;
}

uint8_t fish_legacy_speed(void)
{
    return s_speed_level;
}

bool fish_legacy_get(uint8_t slot, uint8_t *species, uint8_t *size, uint8_t *colour)
{
    if (slot >= LEGACY_MAX || !s_fish[slot].used) {
        return false;
    }
    if (species) *species = s_fish[slot].species;
    if (size) {
        uint8_t s = (uint8_t)(s_fish[slot].growth / (LEGACY_ADULT / 4));
        if (s > 4) s = 4;
        *size = s;
    }
    if (colour) *colour = s_fish[slot].variant;
    return true;
}

bool fish_legacy_remove(uint8_t slot)
{
    if (slot >= LEGACY_MAX || !s_fish[slot].used) {
        return false;
    }
    s_fish[slot].used = 0;
    save_roster();
    printf("fish: removed slot %u\n", (unsigned)slot);
    return true;
}

int fish_legacy_format_list(char *buf, size_t len)
{
    if (buf == NULL || len < 16) {
        return 0;
    }
    size_t n = 0;
    n += (size_t)snprintf(buf + n, len - n, "FISHL\n");
    for (int i = 0; i < LEGACY_MAX && n < len - 1; i++) {
        if (!s_fish[i].used) {
            continue;
        }
        uint8_t sp = 0, sz = 0, co = 0;
        fish_legacy_get((uint8_t)i, &sp, &sz, &co);
        n += (size_t)snprintf(buf + n, len - n, "%d %u %u %u\n", i, sp, sz, co);
    }
    if (n < len - 1) {
        n += (size_t)snprintf(buf + n, len - n, "#END\n");
    }
    buf[len - 1] = '\0';
    return (int)n;
}
/* ---------------- 鱼食 / 受惊 / 睡觉 ---------------- */

static void food_update(float dt)
{
    for (int i = 0; i < LEGACY_FOODS; i++) {
        legacy_food_t *fd = &s_food[i];
        if (!fd->live) {
            continue;
        }
        if (fd->y < 214.0f) {
            fd->y += 24.0f * dt;      /* 下沉 */
            if (fd->y >= 214.0f) {
                fd->y = 214.0f;
                fd->rest = 3.8f;
            }
        } else {
            fd->rest -= dt;
            if (fd->rest <= 0.0f) {
                fd->live = false;
            }
        }
    }
}

bool fish_legacy_set_region(uint8_t region)
{
    if (region > 3) {
        return false;
    }
    tank_scene_set_region(region);
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "region", region);
        nvs_commit(h);
        nvs_close(h);
    }
    printf("fish: region=%u\n", (unsigned)region);
    return true;
}

uint8_t fish_legacy_region(void)
{
    return tank_scene_region();
}
bool fish_legacy_feed(uint8_t kind)
{
    if (kind > 3) {
        kind = 0;
    }
    int n = 0;
    for (int i = 0; i < LEGACY_FOODS && n < 4; i++) {
        if (!s_food[i].live) {
            s_food[i].x = 30.0f + (float)(esp_random() % 180);
            s_food[i].y = 4.0f;
            s_food[i].kind = kind;
            s_food[i].rest = 0.0f;
            s_food[i].live = true;
            n++;
        }
    }
    printf("fish: feed kind=%u n=%d\n", (unsigned)kind, n);
    return n > 0;
}

void fish_legacy_startle(void)
{
    s_startle_until = (uint32_t)(esp_timer_get_time() / 1000) + 1500;
    s_sleep = false;
    printf("fish: startle\n");
}

void fish_legacy_set_sleep(bool sleep)
{
    s_sleep = sleep;
    printf("fish: sleep=%d\n", (int)sleep);
}

bool fish_legacy_sleeping(void)
{
    return s_sleep;
}
/* ---------------- 手绘自定义鱼（多槽，存 assets 分区） ---------------- */

static const esp_partition_t *s_spr_part = NULL;
static bool s_spr_part_checked = false;

static const esp_partition_t *spr_partition(void)
{
    if (!s_spr_part_checked) {
        s_spr_part_checked = true;
        s_spr_part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
                                              ESP_PARTITION_SUBTYPE_DATA_SPIFFS, "assets");
        if (!s_spr_part) {
            printf("fish: no assets partition for sprites\n");
        }
    }
    return s_spr_part;
}

static bool spr_store(int id, uint8_t w, uint8_t h, const uint16_t *px)
{
    const esp_partition_t *part = spr_partition();
    if (!part || id < 0 || id >= CUSTOM_MAX) {
        return false;
    }
    const size_t size = (size_t)w * h * 2;
    if (size + 8 > SPR_SLOT_SIZE) {
        return false;
    }
    const size_t off = (size_t)id * SPR_SLOT_SIZE;
    if (esp_partition_erase_range(part, off, SPR_SLOT_SIZE) != ESP_OK) {
        return false;
    }
    const uint8_t hdr[8] = { 'S', 'P', 'R', '1', w, h, 0, 0 };
    if (esp_partition_write(part, off, hdr, 8) != ESP_OK) {
        return false;
    }
    if (esp_partition_write(part, off + 8, px, size) != ESP_OK) {
        return false;
    }
    return true;
}

static void custom_load(void)
{
    const esp_partition_t *part = spr_partition();
    if (!part) {
        return;
    }
    for (int id = 0; id < CUSTOM_MAX; id++) {
        uint8_t hdr[8];
        if (esp_partition_read(part, (size_t)id * SPR_SLOT_SIZE, hdr, 8) != ESP_OK) {
            continue;
        }
        if (memcmp(hdr, "SPR1", 4) != 0) {
            continue;
        }
        const uint8_t w = hdr[4], h = hdr[5];
        if (w < 4 || w > 32 || h < 4 || h > 32) {
            continue;
        }
        const size_t size = (size_t)w * h * 2;
        if (size + 8 > SPR_SLOT_SIZE) {
            continue;
        }
        uint16_t *px = (uint16_t *)malloc(size);
        if (!px) {
            continue;
        }
        if (esp_partition_read(part, (size_t)id * SPR_SLOT_SIZE + 8, px, size) != ESP_OK) {
            free(px);
            continue;
        }
        free(s_custom[id]);
        s_custom[id] = px;
        s_custom_w[id] = w;
        s_custom_h[id] = h;
        printf("fish: sprite %d loaded (%ux%u)\n", id, (unsigned)w, (unsigned)h);
    }
}

static void draw_custom_fish(uint16_t *fb, const legacy_fish_t *f)
{
    const int id = f->variant < CUSTOM_MAX ? f->variant : 0;
    if (!s_custom[id] || s_custom_w[id] == 0 || s_custom_h[id] == 0) {
        return;
    }
    const float growth = fish_scale_growth(f->growth);
    const float body = 1.48f * growth;
    const int face = f->facing_right ? 1 : -1;
    const float effort = swim_effort(f);
    const float angle = clampf(0.56f * course_angle(f->vy * face / (24.0f + fabsf(f->vx))), -0.5f, 0.5f);
    const float bob = wave(f->tail_phase - 0.9f) * (1.4f + 1.4f * effort);
    const float px = f->x, py = f->y + bob;
    const float cs = wave(angle + 1.57079633f), sn = wave(angle);
    const float tail = wave(f->tail_phase) * (3.5f + 3.5f * effort);
    const int w = s_custom_w[id], h = s_custom_h[id];
    const uint16_t *pixels = s_custom[id];
    const float inv_size = 1.0f / body, inv_w = 1.0f / (float)w;
    const float half_w = w * body * 0.5f, half_h = h * body * 0.5f;
    const float flex = fabsf(tail) * growth;
    const int dx = (int)(half_w * fabsf(cs) + (half_h + flex) * fabsf(sn)) + 3;
    const int dy = (int)(half_w * fabsf(sn) + (half_h + flex) * fabsf(cs)) + 3;
    int fy0 = (int)py - dy, fy1 = (int)py + dy, fx0 = (int)px - dx, fx1 = (int)px + dx;
    if (fy0 < 0) fy0 = 0;
    if (fx0 < 0) fx0 = 0;
    if (fy1 > LH - 1) fy1 = LH - 1;
    if (fx1 > LW - 1) fx1 = LW - 1;
    float bend[64];
    for (int sx = 0; sx < w && sx < 64; sx++) {
        const float spine = (float)sx - w * 0.5f;
        const float rear = clampf((-spine * inv_w - 0.18f) * 3.125f, 0.0f, 1.0f);
        bend[sx] = tail * rear * rear * growth;
    }
    for (int y = fy0; y <= fy1; y++) {
        const float yy = (float)y - py;
        for (int x = fx0; x <= fx1; x++) {
            const float xx = (float)x - px;
            const float along = (xx * cs + yy * sn) * face;
            const float sample_x = along * inv_size + w * 0.5f + 0.5f;
            if (sample_x < 0.0f || sample_x >= (float)w) continue;
            const int sx = (int)sample_x;
            const float offset = (yy * cs - xx * sn) - bend[sx];
            const float sample_y = offset * inv_size + h * 0.5f + 0.5f;
            if (sample_y < 0.0f || sample_y >= (float)h) continue;
            const int sy = (int)sample_y;
            const uint16_t color = pixels[sy * w + sx];
            if (color) put_px(fb, x, y, color);
        }
    }
}

/* data = [slot][w][h][size][0] + w*h*2 RGB565(LE)；slot 0xFF = 自动找空槽 */
bool fish_legacy_upload_sprite(const uint8_t *data, size_t len)
{
    if (!data || len < 5) {
        return false;
    }
    int slot = data[0];
    const uint8_t w = data[1], h = data[2], size = data[3];
    if (w < 4 || w > 32 || h < 4 || h > 32) {
        return false;
    }
    if (len < 5 + (size_t)w * h * 2) {
        return false;
    }
    if (slot == 0xFF) {
        slot = 0;
        for (int i = 0; i < CUSTOM_MAX; i++) {
            if (!s_custom[i]) {
                slot = i;
                break;
            }
        }
    }
    if (slot < 0 || slot >= CUSTOM_MAX) {
        return false;
    }
    uint16_t *px = (uint16_t *)malloc((size_t)w * h * 2);
    if (!px) {
        return false;
    }
    memcpy(px, data + 5, (size_t)w * h * 2);
    if (!spr_store(slot, w, h, px)) {
        free(px);
        return false;
    }
    free(s_custom[slot]);
    s_custom[slot] = px;
    s_custom_w[slot] = w;
    s_custom_h[slot] = h;

    int fish_slot = -1, free_slot = -1;
    for (int i = 0; i < LEGACY_MAX; i++) {
        if (s_fish[i].used && s_fish[i].species == CUSTOM_SPECIES && s_fish[i].variant == (uint8_t)slot) {
            fish_slot = i;
            break;
        }
        if (!s_fish[i].used && free_slot < 0) {
            free_slot = i;
        }
    }
    if (fish_slot < 0) {
        fish_slot = free_slot;
    }
    if (fish_slot < 0) {
        printf("fish: tank full for custom\n");
        return true;
    }
    legacy_fish_t *f = &s_fish[fish_slot];
    if (!f->used) {
        memset(f, 0, sizeof(*f));
        f->used = 1;
        f->species = CUSTOM_SPECIES;
        f->variant = (uint8_t)slot;
        f->shiny = 0;
        f->id = s_next_id++;
        f->x = 40.0f + (float)(esp_random() % 160);
        f->y = 70.0f + (float)(esp_random() % 110);
        f->depth = f->y;
        f->goal_x = f->x;
        f->facing_right = (esp_random() & 1) ? 1 : 0;
        f->cruise = 0.85f;
        f->tail_phase = (float)(esp_random() % 628) * 0.01f;
        f->kick = f->tail_phase;
        f->activity = 0.75f + (float)(esp_random() % 51) * 0.01f;
        f->social = 0.25f + (float)(esp_random() % 76) * 0.01f;
        for (int k = 0; k < LEGACY_HIST; k++) {
            f->path[k].x = f->x;
            f->path[k].y = f->y;
        }
    }
    f->growth = (uint32_t)(size > 4 ? 4 : size) * (LEGACY_ADULT / 4);
    save_roster();
    printf("fish: sprite %d (%ux%u) -> fish slot %d\n", slot, (unsigned)w, (unsigned)h, fish_slot);
    return true;
}

/* 读某条手绘鱼的像素：输出 "SPR <w> <h>\n<hex>\n#END\n" */
int fish_legacy_format_sprite(uint8_t fish_slot, char *buf, size_t len)
{
    if (fish_slot >= LEGACY_MAX || !s_fish[fish_slot].used ||
        s_fish[fish_slot].species != CUSTOM_SPECIES) {
        return 0;
    }
    const int id = s_fish[fish_slot].variant;
    if (id >= CUSTOM_MAX || !s_custom[id]) {
        return 0;
    }
    const int w = s_custom_w[id], h = s_custom_h[id];
    int n = snprintf(buf, len, "SPR %d %d\n", w, h);
    const uint16_t *px = s_custom[id];
    for (int i = 0; i < w * h && (size_t)(n + 2) < len; i++) {
        n += snprintf(buf + n, len - n, "%04x", (unsigned)px[i]);
    }
    n += snprintf(buf + n, len - n, "\n#END\n");
    return n;
}
bool fish_legacy_add(uint8_t species, uint8_t size, uint8_t colour)
{
    if (species >= 28) {
        return false;
    }
    if (size > 4) {
        size = 4;
    }
    if (colour > 2) {
        colour = 0;
    }
    int slot = -1;
    for (int i = 0; i < LEGACY_MAX; i++) {
        if (!s_fish[i].used) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        return false;
    }
    legacy_fish_t *f = &s_fish[slot];
    memset(f, 0, sizeof(*f));
    f->used = 1;
    f->species = species;
    f->variant = colour;
    f->shiny = 0;
    f->marked = 0;
    f->growth = (uint32_t)size * (LEGACY_ADULT / 4);
    f->id = s_next_id++;
    f->x = 40.0f + (float)(esp_random() % 160);
    f->y = 70.0f + (float)(esp_random() % 110);
    f->depth = f->y;
    f->goal_x = f->x;
    f->facing_right = (esp_random() & 1) ? 1 : 0;
    f->cruise = 0.85f;
    f->tail_phase = (float)(esp_random() % 628) * 0.01f;
    f->kick = f->tail_phase;
    f->activity = 0.75f + (float)(esp_random() % 51) * 0.01f;
    f->social = 0.25f + (float)(esp_random() % 76) * 0.01f;
    for (int k = 0; k < LEGACY_HIST; k++) {
        f->path[k].x = f->x;
        f->path[k].y = f->y;
    }
    save_roster();
    printf("fish: add species=%u size=%u colour=%u -> slot %d\n", species, size, colour, slot);
    return true;
}

void fish_legacy_clear(void)
{
    memset(s_fish, 0, sizeof(s_fish));
    uint8_t buf[1] = { 0 };
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_blob(h, NVS_KEY, buf, 1);
        nvs_commit(h);
        nvs_close(h);
    }
}

uint8_t fish_legacy_count(void)
{
    uint8_t n = 0;
    for (int i = 0; i < LEGACY_MAX; i++) {
        if (s_fish[i].used) {
            n++;
        }
    }
    return n;
}

/* ---------------- 任务 ---------------- */

static void legacy_task(void *arg)
{
    (void)arg;
    int64_t boot_us = esp_timer_get_time();
    int64_t last_us = boot_us;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(LEGACY_PERIOD_MS));
        const int64_t now_us = esp_timer_get_time();
        float dt = (float)(now_us - last_us) / 1000000.0f;
        last_us = now_us;
        if (dt > 0.1f) {
            dt = 0.1f;
        }
        const int64_t vf = video_stream_last_frame_us();
        const bool idle = (vf == 0) ? ((now_us - boot_us) > LEGACY_IDLE_US)
                                    : ((now_us - vf) > LEGACY_IDLE_US);
        if (!idle || menu_is_active()) {
            continue;
        }
        const uint32_t now_ms = (uint32_t)(now_us / 1000);
        static uint32_t s_last_save_ms = 0;
        if ((uint32_t)(now_ms - s_last_save_ms) >= 30000u) {
            s_last_save_ms = now_ms;
            save_roster();   /* 把成长进度定期写回 NVS */
        }
        tank_scene_update(now_ms);
        food_update(dt);
        for (int i = 0; i < LEGACY_MAX; i++) {
            update_fish(&s_fish[i], dt, now_ms, i);
        }
        uint16_t *fb = lcd_get_buffer();
        if (fb == NULL) {
            continue;
        }
        memset(fb, 0, LW * LH * 2);
        /* 布景：水面、海床、水草、气泡、颗粒（上游 render.cpp 的移植） */
        tank_scene_draw(fb, now_ms);
        for (int i = 0; i < LEGACY_MAX; i++) {
            draw_fish(fb, &s_fish[i], now_ms, i);
        }
        draw_food(fb);
        if (mic_music_active()) {
            draw_spectrum(fb);   /* 音乐：底部叠加频谱 */
        }
        lcd_flush();
    }
}

bool fish_legacy_start(void)
{
    if (s_started) {
        return true;
    }
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }
    {
        uint8_t fm = 3;
        nvs_handle_t h;
        if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
            size_t len = sizeof(fm);
            nvs_get_u8(h, "form", &fm);
            nvs_close(h);
        }
        if (fm < 1 || fm > 3) fm = 3;
        s_form = fm;
    }
    load_speed();
    {
        uint8_t region = 0;
        nvs_handle_t h;
        if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
            size_t len = sizeof(region);
            nvs_get_u8(h, "region", &region);
            nvs_close(h);
        }
        if (region > 3) region = 0;
        tank_scene_set_region(region);
    }
    custom_load();
    load_roster();
    printf("fish: loaded %u fish from NVS, speed=%u\n", fish_legacy_count(), s_speed_level);
    s_started = true;
    return xTaskCreate(legacy_task, "fish_legacy", 6144, NULL, 3, NULL) == pdPASS;
}
