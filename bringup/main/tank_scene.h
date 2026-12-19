/*
 * 场景（移植自 LegacyMemoryPool / GPL-3.0 的 render.cpp / water.cpp / graphics.cpp）：
 *   水面波动、海床、石头、水草、气泡、悬浮颗粒。区域 = 0（青蓝水域）。
 */
#ifndef TANK_SCENE_H
#define TANK_SCENE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void tank_scene_set_region(uint8_t region);
uint8_t tank_scene_region(void);
void tank_scene_update(uint32_t now_ms);
void tank_scene_draw(uint16_t *fb, uint32_t now_ms);

#ifdef __cplusplus
}
#endif

#endif /* TANK_SCENE_H */
