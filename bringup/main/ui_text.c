#include <string.h>
#include <stdint.h>

#include "ui_text.h"
#include "font8x16.h"

void ui_fill_rect(uint16_t *fb, int x, int y, int w, int h, uint16_t color)
{
    if (fb == NULL) {
        return;
    }
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > UI_W) { w = UI_W - x; }
    if (y + h > UI_H) { h = UI_H - y; }
    if (w <= 0 || h <= 0) {
        return;
    }

    for (int yy = y; yy < y + h; yy++) {
        uint16_t *row = fb + yy * UI_W + x;
        for (int xx = 0; xx < w; xx++) {
            row[xx] = color;
        }
    }
}

void ui_text_draw(uint16_t *fb, int x, int y, const char *s,
                  uint16_t fg, uint16_t bg)
{
    if (fb == NULL || s == NULL) {
        return;
    }

    for (; *s != '\0'; s++, x += UI_CHAR_W) {
        unsigned char ch = (unsigned char)*s;
        if (ch < 0x20 || ch > 0x7E) {
            ch = '?';
        }
        const uint8_t *glyph = font8x16[ch - 0x20];

        for (int gy = 0; gy < 16; gy++) {
            int py = y + gy;
            if (py < 0 || py >= UI_H) {
                continue;
            }
            uint8_t bits = glyph[gy];
            for (int gx = 0; gx < 8; gx++) {
                int px = x + gx;
                if (px < 0 || px >= UI_W) {
                    continue;
                }
                fb[py * UI_W + px] = (bits & (0x80 >> gx)) ? fg : bg;
            }
        }
    }
}
