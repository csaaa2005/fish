/*
 * 移植自 LegacyMemoryPool（GPL-3.0）的鱼：
 *   - 28 种鱼 × 4 帧像素图 + 6 套色型（fish_db.h）
 *   - 游动：尾摆相位 + swimPose + 像素图尾巴弯曲（与上游相同算法）
 *   - 鱼名单存 NVS，重启不丢
 *   - 无视频流时显示（同 fish_anim 的触发规则）
 */
#ifndef FISH_LEGACY_H
#define FISH_LEGACY_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

bool fish_legacy_start(void);

/* 加一条鱼：species 0..27，size 0..4（0=最小 1=… 4=成体），colour 0..2（原色/暖/冷） */
bool fish_legacy_add(uint8_t species, uint8_t size, uint8_t colour);

/* 清空（也清 NVS 里的名单） */
void fish_legacy_clear(void);

uint8_t fish_legacy_count(void);

/* 读/删某条鱼（slot 0..7，对应 NVS 里的槽位） */
bool fish_legacy_get(uint8_t slot, uint8_t *species, uint8_t *size, uint8_t *colour);
bool fish_legacy_remove(uint8_t slot);
/* 生成列表文本：FISHL\\n<slot> <species> <size> <colour>\\n...#END\\n，返回长度 */
int fish_legacy_format_list(char *buf, size_t len);

/* 全局游动速度档位 0..4（很慢..很快），存 NVS */
/* 显示形态：1=字符, 2=轮廓, 3=像素（存 NVS） */
bool fish_legacy_set_form(uint8_t form);
uint8_t fish_legacy_form(void);
bool fish_legacy_set_speed(uint8_t level);
uint8_t fish_legacy_speed(void);

/* 喂食（kind 0..3）*/
bool fish_legacy_feed(uint8_t kind);
/* 手绘鱼像素图：data = [w][h][size][0] + w*h*2 RGB565(LE)，存 NVS 并加一条鱼 */
bool fish_legacy_upload_sprite(const uint8_t *data, size_t len);
/* 读出某条手绘鱼：buf = SPR <w> <h> / 十六进制像素 / #END，返回长度（0=失败/非手绘鱼） */
int fish_legacy_format_sprite(uint8_t fish_slot, char *buf, size_t len);
/* 受惊（声控等以后调用）：鱼四处乱窜约 1.5 秒 */
void fish_legacy_startle(void);
/* 睡觉开关（声控等以后调用）*/
void fish_legacy_set_sleep(bool sleep);
bool fish_legacy_sleeping(void);
/* 区域 0..3（青蓝/紫/珊瑚/白光），存 NVS */
bool fish_legacy_set_region(uint8_t region);
uint8_t fish_legacy_region(void);

#ifdef __cplusplus
}
#endif

#endif /* FISH_LEGACY_H */
