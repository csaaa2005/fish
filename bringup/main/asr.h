/*
 * 联网语音识别（由 PC app 配置：服务商 / 参数由用户自己选）
 *   供应商 0：OpenAI 兼容 /v1/audio/transcriptions（OpenAI、Groq、硅基流动、自建 whisper.cpp 等）
 *   供应商 1：百度短语音识别（API Key + Secret Key）
 *   设备录一段话 → HTTPS 上传 → 返回文字 → 含关键词 → 喂鱼
 */
#ifndef ASR_H
#define ASR_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

bool asr_start(void);
bool asr_enabled(void);
void asr_set_enabled(bool en);

/* cfg: "prov|url|key|secret|model|lang|kw"；prov: 0=OpenAI兼容 1=百度 */
bool asr_set_config(const char *cfg);

/* 读回：写 "en|prov|url|key|secret|model|lang|kw" 到 buf */
void asr_format_config(char *buf, size_t len);

/* mic 提交一段 16 kHz / 16 bit / 单声道 PCM；本函数不阻塞 */
void asr_submit(const int16_t *pcm, int n);

#ifdef __cplusplus
}
#endif

#endif /* ASR_H */
