/*
 * PDM 数字麦克风声控输入（MSM261S4030H0 / MP34DT01-M）
 *   I2S0 PDM RX：CLK=GPIO38，DATA=GPIO39，16 kHz / 16 bit / 单声道
 *   用途：大声（拍手/说话）→ 鱼受惊；长时间安静 → 鱼睡觉
 * 引脚按 docs/hardware_wiring.md 9.2 节。
 */
#ifndef MIC_H
#define MIC_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 启动 PDM 麦克风 + 声控任务（失败返回 false，不影响其它功能） */
bool mic_start(void);

/* 声控开关（默认开） */
void mic_set_enabled(bool en);
bool mic_enabled(void);

/* RMS 触发阈值（默认 900）；喊/拍手即可触发 */
void mic_set_threshold(float th);
float mic_threshold(void);

#ifdef __cplusplus
}
#endif

#endif /* MIC_H */
