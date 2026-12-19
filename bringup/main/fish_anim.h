/*
 * 鱼骨动画：PC 生成的素材（fishbone_data.c 部件 alpha 掩码）+ 固件做骨骼游动动画
 *
 * - 无视频流 3 秒后自动显示；视频帧来了立即让位
 * - 菜单打开时不画（屏幕归菜单）
 * - fish_anim_set_params 供交互（按键 / PC 参数 / 麦克风等）驱动
 */
#ifndef FISH_ANIM_H
#define FISH_ANIM_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

bool fish_anim_start(void);

/* 交互参数：
 *   speed  px/s（正数 = 向左游）
 *   amp    脊柱每节摆角幅度（弧度，默认 0.16）
 *   freq   摆动频率 Hz（默认 1.1）
 *   wag    尾鳍额外摆幅（弧度，默认 0.45）
 */
void fish_anim_set_params(float speed, float amp, float freq, float wag);

#ifdef __cplusplus
}
#endif

#endif /* FISH_ANIM_H */
