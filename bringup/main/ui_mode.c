/*
 * 屏幕功能模式（UP/DN 键切换）：
 *   0 = 养鱼（像素鱼缸，音乐频谱 + 语音声控有效）
 *   1 = 播放视频（flash 里的视频，无声音；音乐频谱/语音声控暂停）
 *   2 = 截屏（PC 推来的画面）
 */
#include <stdio.h>
#include "ui_mode.h"

static volatile int s_mode = UI_MODE_FISH;

int ui_mode_get(void)
{
    return s_mode;
}

void ui_mode_set(int m)
{
    if (m < UI_MODE_FISH || m > UI_MODE_MIRROR) {
        return;
    }
    if (s_mode != m) {
        s_mode = m;
        printf("ui_mode: %d (%s)\n", m, ui_mode_name());
    }
}

void ui_mode_step(int dir)
{
    int m = s_mode + (dir >= 0 ? 1 : -1);
    if (m > UI_MODE_MIRROR) {
        m = UI_MODE_FISH;
    }
    if (m < UI_MODE_FISH) {
        m = UI_MODE_MIRROR;
    }
    ui_mode_set(m);
}

const char *ui_mode_name(void)
{
    switch (s_mode) {
    case UI_MODE_VIDEO:  return "Play video";
    case UI_MODE_MIRROR: return "Screen mirror";
    default:             return "Fish tank";
    }
}
