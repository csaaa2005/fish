/*
 * LegacyMemoryPool 鱼种数据结构（GPL-3.0，移植自 firmware/core/species.h + graphics.h）
 */
#ifndef LEGACY_TYPES_H
#define LEGACY_TYPES_H

#include <stdint.h>

typedef uint16_t LegacyColor;

typedef struct {
    uint8_t region, rarity, affinity, width, height;
    LegacyColor primary, accent;
    uint32_t glyphs[10];
    uint8_t glyphCount;
    const LegacyColor *sprites;             /* 4 帧 RGB565，每帧 width*height */
    const uint8_t *characters;              /* 字符图（2 个 4bit/字节），本移植暂未用 */
    const LegacyColor (*colourways)[6];     /* 6 套色型（3 色 × 普通/珍珠） */
} legacy_species_t;

#endif /* LEGACY_TYPES_H */
