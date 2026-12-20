/*
 * PDM 数字麦克风（MSM261S4030H0 / MP34DT01-M）+ 声音分析
 *   I2S0 PDM RX：CLK=GPIO38，DATA=GPIO39，16 kHz / 16 bit / 单声道
 *   功能：拍手/敲击 → 鱼受惊；持续声音判为音乐 → 屏幕显示频谱；长时间安静 → 鱼睡觉
 * 引脚按 docs/hardware_wiring.md 9.2 节。
 */
#ifndef MIC_H
#define MIC_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MIC_BAND_COUNT 16

/* 启动 PDM 麦克风 + 声音分析任务（失败返回 false，不影响其它功能） */
bool mic_start(void);

/* 声控开关（默认开） */
void mic_set_enabled(bool en);
bool mic_enabled(void);

/* RMS 触发阈值（默认 900）；喊/拍手即可触发 */
void mic_set_threshold(float th);
float mic_threshold(void);

/* 灵敏度 0..100（50 默认），存 NVS：音乐触发 / 语音识别(ASR 录音触发) */
void mic_set_music_sens(int v);
int mic_get_music_sens(void);
void mic_set_voice_sens(int v);
int mic_get_voice_sens(void);

/* 是否判定为“音乐”（持续有声），用于主画面叠加频谱 */
bool mic_music_active(void);

/* 取当前频谱：bars 写入 MIC_BAND_COUNT 个 0..15 的柱高，返回写入个数 */
int mic_get_spectrum(uint8_t *bars, int n);

#ifdef __cplusplus
}
#endif

#endif /* MIC_H */
