/*
 * 鱼缸场景（移植自 LegacyMemoryPool / GPL-3.0）
 *
 *  - 水面：water.cpp 的 32 节点弹簧波（heights/speeds/slope）
 *  - 海床：render.cpp bottom() 的沙地、石头、水草（weedPoint 摆动）
 *  - 气泡：graphics.cpp Canvas::bubble 的环形位图
 *  - 颗粒：render.cpp particles()
 * 屏幕 240×240；上游是 320×240，x 按 0.75 缩放（水草/石头）。
 */
#include <string.h>
#include <stdio.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "esp_random.h"

#include "lcd.h"
#include "tank_scene.h"

#define LW              240
#define LH              240
#define WATER_NODES     32
#define AIR_DEPTH       14.0f
#define NUM_BUBBLES     16
#define SCENE_BUBBLES   18

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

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

static uint16_t rgb565(unsigned r, unsigned g, unsigned b)
{
    return (uint16_t)(((r & 248) << 8) | ((g & 252) << 3) | (b >> 3));
}

static uint16_t fade565(uint16_t c, unsigned a)
{
    if (a > 255) a = 255;
    return (uint16_t)((((c >> 11) * a / 255) << 11) |
                      ((((c >> 5) & 63) * a / 255) << 5) |
                      ((c & 31) * a / 255));
}

static inline uint16_t swap16(uint16_t v)
{
    return (uint16_t)((v >> 8) | (v << 8));
}

static void px(uint16_t *fb, int x, int y, uint16_t color)
{
    if ((unsigned)x < LW && (unsigned)y < LH) {
        fb[y * LW + x] = swap16(color);
    }
}

static void line2(uint16_t *fb, int x0, int y0, int x1, int y1, uint16_t color)
{
    int dx = x1 > x0 ? x1 - x0 : x0 - x1;
    int dy = y1 > y0 ? y1 - y0 : y0 - y1;
    int sx = x0 < x1 ? 1 : -1;
    int sy = y0 < y1 ? 1 : -1;
    int err = dx - dy;
    for (;;) {
        px(fb, x0, y0, color);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err * 2;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 < dx) { err += dx; y0 += sy; }
    }
}

/* ---------------- 颜色（区域 0 / 水域 0） ---------------- */

static uint16_t s_primary, s_secondary, s_crest, s_reflect;
static bool s_colors_ready = false;

static void scene_colors_init(void)
{
    if (s_colors_ready) return;
    s_primary = rgb565(0, 243, 255);
    s_secondary = rgb565(37, 107, 136);
    s_crest = rgb565(46, 151, 255);
    s_reflect = rgb565(52, 107, 207);
    s_colors_ready = true;
}

/* ---------------- 水面（water.cpp） ---------------- */

static float w_height[WATER_NODES];
static float w_speed[WATER_NODES];
static float w_gap[WATER_NODES];
static float w_slope = 0, w_target = 0, w_vel = 0;
static uint32_t w_clock = 0, w_remainder = 0;
static bool w_started = false;

static int colx(int i)
{
    return (i * (LW - 1) + (WATER_NODES - 1) / 2) / (WATER_NODES - 1);
}

static float surface_at(float x)
{
    if (x <= 0.0f) return w_gap[0];
    if (x >= (float)(LW - 1)) return w_gap[WATER_NODES - 1];
    float spacing = (float)(LW - 1) / (float)(WATER_NODES - 1);
    int i = (int)(x / spacing);
    if (i < 0) i = 0;
    if (i > WATER_NODES - 2) i = WATER_NODES - 2;
    while (i > 0 && x < (float)colx(i)) i--;
    while (i < WATER_NODES - 2 && x >= (float)colx(i + 1)) i++;
    int l = colx(i), r = colx(i + 1);
    if (r <= l) return w_gap[i];
    return w_gap[i] + (w_gap[i + 1] - w_gap[i]) * (x - (float)l) / (float)(r - l);
}

static void water_project(void)
{
    for (int i = 0; i < WATER_NODES; i++) {
        float h = AIR_DEPTH + w_height[i] + w_slope * ((float)colx(i) - 119.5f);
        if (h < 0.5f) h = 0.5f;
        if (h > (float)(LH - 2)) h = (float)(LH - 2);
        w_gap[i] = h;
    }
}

/* 上游 Water::inject：在 x 处给水面一个冲量（激起涟漪） */
static void water_inject(int x, float impulse)
{
    if (x < 0 || x >= LW) return;
    const float spacing = (float)(LW - 1) / (float)(WATER_NODES - 1);
    const int center = (int)(x / spacing + 0.5f);
    for (int i = center - 2; i <= center + 2; i++) {
        if (i < 0 || i >= WATER_NODES) continue;
        const int distance = i > center ? i - center : center - i;
        w_speed[i] += impulse * (3 - distance) / 3.0f;
    }
}

static void water_step(uint32_t now)
{
    uint32_t elapsed = w_started ? now - w_clock : 16;
    w_started = true;
    w_clock = now;
    w_remainder += elapsed > 112 ? 112 : elapsed;
    const float damping = 0.96f;
    const float slope_damping = .90f + .45f * (damping - .92f);
    const float wave_damping = .965f + .30f * (damping - .92f);

    while (w_remainder >= 16) {
        w_remainder -= 16;
        w_vel = (w_vel + (w_target - w_slope) * .014f) * slope_damping;
        w_slope += w_vel;
        if ((w_target - w_slope) * (w_target - w_slope) < 1e-10f && w_vel * w_vel < 1e-10f) {
            w_slope = w_target;
            w_vel = 0;
        }
        if (w_slope > 1.28f || w_slope < -1.28f) {
            w_slope = w_slope > 0 ? 1.28f : -1.28f;
            w_vel *= .12f;
        }
        for (int i = 0; i < WATER_NODES; i++) {
            float left = w_height[i == 0 ? i : i - 1];
            float right = w_height[i == WATER_NODES - 1 ? i : i + 1];
            float restoring = -.024f * w_height[i] + .19f * (left + right - 2.f * w_height[i]);
            w_speed[i] = (w_speed[i] + restoring) * wave_damping;
        }
        for (int i = 0; i < WATER_NODES; i++) {
            w_height[i] += w_speed[i];
            if (w_height[i] * w_height[i] + w_speed[i] * w_speed[i] < 1e-8f) {
                w_height[i] = w_speed[i] = 0;
            }
            if (w_height[i] < -14.f || w_height[i] > 14.f) {
                w_height[i] = w_height[i] < 0 ? -14.f : 14.f;
                w_speed[i] *= -.25f;
            }
        }
        water_project();
    }
}

static void water_draw(uint16_t *fb, uint32_t now)
{
    const unsigned crest = s_crest, reflect = s_reflect;
    for (int i = 0; i < WATER_NODES - 1; i++) {
        int left = colx(i), right = colx(i + 1);
        float a = surface_at((float)left), b = surface_at((float)right);
        if (a <= .5f && b <= .5f) {
            line2(fb, left, 0, right, 0, fade565(reflect, 138));
            continue;
        }
        if (a >= (float)(LH - 1) - .5f && b >= (float)(LH - 1) - .5f) {
            line2(fb, left, LH - 1, right, LH - 1, fade565(reflect, 138));
            continue;
        }
        int start = left, stop = right;
        while (a <= .5f && left < right) a = surface_at((float)(++left));
        while (b <= .5f && left < right) b = surface_at((float)(--right));
        if (left > start) line2(fb, start, 0, left - 1, 0, fade565(reflect, 138));
        if (right < stop) line2(fb, right + 1, 0, stop, 0, fade565(reflect, 138));
        line2(fb, left, (int)(a + .5f), right, (int)(b + .5f), crest);
        if (((i + (int)(now / 150)) & 3) == 0 && right - left >= 6 &&
            a < (float)(LH - 6) && b < (float)(LH - 6)) {
            int x = (left + right) / 2;
            px(fb, x - 2, (int)surface_at((float)(x - 2)) + 3, fade565(crest, 142));
            line2(fb, x, (int)surface_at((float)x) + 5, x + 3,
                  (int)surface_at((float)(x + 3)) + 5, fade565(reflect, 174));
        }
        if (left == 0 || right == LW - 1) {
            int wall = left == 0 ? left : right;
            int along = wall ? -1 : 1;
            int y = (int)surface_at((float)wall);
            line2(fb, wall, y >= 2 ? y - 2 : 0, wall + 2 * along, y, fade565(crest, 198));
            if (y + 3 < LH) px(fb, wall, y + 3, fade565(reflect, 160));
        }
    }
}

/* ---------------- 海床 / 石头 / 水草（render.cpp bottom） ---------------- */

static const float weed_roots[6] = { 20, 42, 92, 179, 246, 293 };
static const float weed_heights[6] = { 55, 73, 33, 20, 52, 66 };

static float seabed_y(int x)
{
    return 228.0f + wave((float)x * .037f) * 3.0f + wave((float)x * .095f) * 1.7f;
}

static void stone_draw(uint16_t *fb, int x, int y, int w, int h, uint16_t lit, uint16_t dark)
{
    int left = x - w / 2, right = x + w / 2, shoulder = y + h / 3;
    line2(fb, left, y + h - 2, left + 2, shoulder, dark);
    line2(fb, left + 2, shoulder, x - w / 8, y, lit);
    line2(fb, x - w / 8, y, x + w / 7, y + 1, lit);
    line2(fb, x + w / 7, y + 1, right - 2, shoulder + 1, dark);
    line2(fb, right - 2, shoulder + 1, right, y + h - 2, fade565(dark, 171));
    line2(fb, left + 3, y + h, x - w / 6, y + h, fade565(dark, 145));
    line2(fb, x - w / 8, y + 3, x - w / 4, y + h / 2, fade565(lit, 150));
}

/* 一根草在 0..1 处的坐标（上游 regionalWeedPoint 的移植，region 0、grass=55、无环境加成） */
static void weed_point(unsigned id, float t, float phase, uint32_t now, float *ox, float *oy)
{
    const float scale = (float)LW / 320.0f;
    unsigned clump = id / 3, stalk = id % 3;
    float side = (float)((int)stalk - 1);
    float height = weed_heights[clump] * (stalk == 1 ? 1.0f : (stalk == 0 ? .69f : .83f));
    height *= 1.18f;
    float current = clampf(w_slope, -.35f, .35f) * 42.0f;
    float sway = wave(phase * 1.47f + clump * .95f - t * 2.1f) * 6.0f +
                 wave(phase * .73f + stalk) * 2.0f;
    float x = weed_roots[clump] * scale + side * 4.0f + side * 16.0f * t + (sway + current) * t * t;
    float lean = stalk == 0 ? -.20f : (stalk == 2 ? .23f : (clump % 2 ? -.18f : .17f));
    float bow = clampf(height * lean, -17.0f, 17.0f);
    float clamped = clampf(x + bow, 2.0f, 237.0f);
    x += (clamped - x) * (4.0f * t * (1.0f - t));
    *ox = x;
    *oy = 232.0f - (float)((clump % 2) * 3) - height * t;
    (void)now;
}

static void bottom_draw(uint16_t *fb, uint32_t now)
{
    const uint16_t stem = rgb565(46, 126, 89);
    const uint16_t leaf = rgb565(111, 210, 136);
    const uint16_t tip = rgb565(191, 235, 151);
    const float s = (float)LW / 320.0f;
    const float phase = (float)(now % 360000) * .001f;

    /* 沙地 */
    for (int x = 0; x < LW; x += 4) {
        int y = (int)seabed_y(x);
        line2(fb, x, y, x + 4, (int)seabed_y(x + 4), fade565(s_secondary, 162));
        if ((x * 17) % 13 < 5) px(fb, x + 1, y + 3, fade565(tip, 100));
        if (x % 12 == 0) line2(fb, x, y + 7, x + 3, y + 7, fade565(stem, 115));
    }

    /* 石头（区域 0） */
    stone_draw(fb, (int)(28 * s), 212, (int)(47 * s), 16, fade565(leaf, 160), fade565(s_secondary, 145));
    stone_draw(fb, (int)(81 * s), 218, (int)(29 * s), 11, fade565(leaf, 135), fade565(s_secondary, 130));
    stone_draw(fb, (int)(224 * s), 216, (int)(40 * s), 15, fade565(leaf, 135), fade565(s_secondary, 140));
    stone_draw(fb, (int)(286 * s), 208, (int)(56 * s), 22, fade565(leaf, 155), fade565(s_secondary, 158));

    /* 水草 18 根（6 丛 × 3 根） */
    for (unsigned i = 0; i < 18; i++) {
        float bx, by, cx, cy;
        weed_point(i, 0.0f, phase, now, &bx, &by);
        weed_point(i, 1.0f, phase, now, &cx, &cy);
        bool front = (i % 3) == 1;
        uint16_t shadow = fade565(stem, 175);
        uint16_t blade = fade565(leaf, front ? 195 : 150);
        uint16_t edge = fade565(tip, front ? 177 : 149);
        float breadth = (front ? 2.65f : 1.9f) * (.65f + 55 * .004f);
        int steps = (int)((by - cy) / 7.0f) + 2;
        float lastx = bx, lasty = by;
        for (int k = 1; k <= steps; k++) {
            float t = (float)k / (float)steps;
            float ex, ey;
            weed_point(i, t, phase, now, &ex, &ey);
            int sy = (int)(lasty + .5f), eyi = (int)(ey + .5f);
            if (sy > eyi) {
                for (int yy = sy; yy > eyi; --yy) {
                    float along = (by - (float)yy) / (by - cy);
                    float u = lasty == ey ? 0.0f : clampf((lasty - (float)yy) / (lasty - ey), 0.0f, 1.0f);
                    int xx = (int)(lastx + (ex - lastx) * u + .5f);
                    float profile = clampf(4.0f * along * (1.0f - along) * (.68f + .58f * along), 0.0f, 1.0f);
                    int width = 1 + (int)(breadth * profile);
                    int left = xx - width / 2;
                    line2(fb, left, yy, left + width - 1, yy, along < .18f ? shadow : blade);
                    if (width > 1 && along > .31f && along < .68f) {
                        px(fb, (i % 3) == 0 ? left : left + width - 1, yy, edge);
                    }
                }
            }
            lastx = ex;
            lasty = ey;
        }
        px(fb, (int)cx, (int)cy, edge);
    }
}

/* ---------------- 气泡 ---------------- */

typedef struct {
    float x, y, speed, phase;
    bool live;
} bubble_t;

static bubble_t s_bubbles[NUM_BUBBLES];
static uint32_t s_bubble_due = 0;

static void bubble_draw(uint16_t *fb, int x, int y, bool large, uint16_t rim, uint16_t glint)
{
    static const uint8_t small_ring[] = { 14, 17, 17, 17, 14 };
    static const uint8_t large_ring[] = { 28, 34, 65, 65, 65, 34, 28 };
    int radius = large ? 3 : 2;
    if (x < radius) radius = x;
    if (LW - 1 - x < radius) radius = LW - 1 - x;
    if (y < radius) radius = y;
    if (LH - 1 - y < radius) radius = LH - 1 - y;
    if (radius < 0) return;
    if (radius <= 1) {
        if (!radius) { px(fb, x, y, rim); return; }
        uint16_t edge = fade565(rim, 80);
        for (int dy = -1; dy <= 1; dy++) {
            for (int dx = -1; dx <= 1; dx++) {
                if (dx || dy) {
                    px(fb, x + dx, y + dy, (dx && dy) ? edge : (dy < 0 ? glint : rim));
                }
            }
        }
        return;
    }
    const uint8_t *ring = (radius == 3) ? large_ring : small_ring;
    for (int dy = -radius; dy <= radius; dy++) {
        uint8_t row = ring[dy + radius];
        for (int dx = -radius; dx <= radius; dx++) {
            if (row & (1u << (dx + radius))) {
                bool hl = dy < 0 && dx <= 0 && dx >= -radius + 1;
                px(fb, x + dx, y + dy, hl ? glint : rim);
            }
        }
    }
}

static void bubbles_update(uint32_t now, float dt)
{
    for (int i = 0; i < NUM_BUBBLES; i++) {
        bubble_t *b = &s_bubbles[i];
        if (!b->live) continue;
        b->phase += dt * 2.7f;
        b->x += wave(b->phase) * 8.0f * dt;
        b->y -= b->speed * dt;
        if (b->y < surface_at(b->x)) b->live = false;
    }
    if (now >= s_bubble_due) {
        s_bubble_due = now + 1350 + esp_random() % 750;
        unsigned id = esp_random() % 18;
        float tx, ty;
        weed_point(id, 1.0f, (float)(now % 360000) * .001f, now, &tx, &ty);
        for (int i = 0; i < NUM_BUBBLES; i++) {
            if (!s_bubbles[i].live) {
                s_bubbles[i].x = tx;
                s_bubbles[i].y = ty;
                s_bubbles[i].speed = 14.0f + (float)(esp_random() % 15);
                s_bubbles[i].phase = (float)(esp_random() % 628) * .01f;
                s_bubbles[i].live = true;
                break;
            }
        }
    }
}

static void bubbles_draw(uint16_t *fb)
{
    for (int i = 0; i < NUM_BUBBLES; i++) {
        const bubble_t *b = &s_bubbles[i];
        if (!b->live) continue;
        int x = (int)(b->x + .5f), y = (int)(b->y + .5f);
        bool large = b->speed > 22;
        if ((float)y - (large ? 3.0f : 2.0f) < surface_at((float)x)) continue;
        bubble_draw(fb, x, y, large, fade565(s_primary, 144), fade565(0xf7ff, 173));
    }
}

/* ---------------- 悬浮颗粒（render.cpp particles，region 0） ---------------- */

static void particles_draw(uint16_t *fb, uint32_t now)
{
    for (unsigned i = 0; i < 24; i++) {
        int y = 220 - (int)((i * 37 + now / 155) % 166);
        int x = (int)((i * 97) % 234) + 3;
        x += (int)(wave((float)(now % 12000) * .001f + (float)i) * 7.0f);
        if ((float)y - 2.0f < surface_at((float)x)) continue;
        uint16_t ink = fade565((i % 2) ? s_secondary : s_primary, 97);
        uint16_t glint = fade565((i % 2) ? s_primary : s_secondary, 126);
        px(fb, x, y, ink);
        if (i % 5 == 0) px(fb, x + 2, y - 2, glint);
    }
}

/* ---------------- 对外接口 ---------------- */

void tank_scene_update(uint32_t now_ms)
{
    scene_colors_init();
    static uint32_t last = 0;
    static bool has_last = false;
    float dt = has_last ? (float)(now_ms - last) / 1000.0f : 0.0f;
    has_last = true;
    last = now_ms;
    if (dt > 0.1f) dt = 0.1f;
    /* 没有 IMU / 触摸：用缓慢的倾斜 + 不定期的冲量驱动水面，让水面有波浪（上游靠抬手/倾斜） */
    static uint32_t s_wave_due = 0;
    w_target = 0.075f * wave((float)now_ms * 0.0009f) +
               0.03f * wave((float)now_ms * 0.0021f + 1.3f);
    if (now_ms >= s_wave_due) {
        s_wave_due = now_ms + 900 + esp_random() % 1500;
        water_inject((int)(esp_random() % LW), (esp_random() & 1) ? 5.0f : -5.0f);
    }
    water_step(now_ms);
    bubbles_update(now_ms, dt);
}

void tank_scene_draw(uint16_t *fb, uint32_t now_ms)
{
    scene_colors_init();
    water_draw(fb, now_ms);
    bottom_draw(fb, now_ms);
    particles_draw(fb, now_ms);
    bubbles_draw(fb);
}
