/*
 * 设备本地视频播放（FVID = 头部 + 帧索引 + JPEG 帧序列，存 assets 分区）
 */
#ifndef VIDEO_PLAY_H
#define VIDEO_PLAY_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 视频存 assets 分区偏移 0x8000 之后（前 32KB 是 8 个手绘像素槽） */
#define VIDEO_FLASH_BASE   0x8000u
#define VIDEO_FLASH_MAX    0xBD8000u    /* 0xBE0000 - 0x8000 */

bool video_play_start(void);
/* 上传视频中（让显示任务让出 CPU） */
bool video_play_uploading(void);
bool video_play_check(void);            /* 读 header 校验；返回是否可播 */
void video_play_upload(uint32_t off, uint32_t total, const uint8_t *data, size_t len);
int  video_play_frames(void);
int  video_play_fps(void);
uint32_t video_play_size(void);
void video_play_delete(void);

#ifdef __cplusplus
}
#endif

#endif /* VIDEO_PLAY_H */
