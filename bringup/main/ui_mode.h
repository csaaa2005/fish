/*
 * 屏幕功能模式（UP/DN 键切换）：养鱼 / 播放视频 / 截屏（PC 镜像）
 */
#ifndef UI_MODE_H
#define UI_MODE_H

#ifdef __cplusplus
extern "C" {
#endif

#define UI_MODE_FISH    0
#define UI_MODE_VIDEO   1
#define UI_MODE_MIRROR  2

int ui_mode_get(void);
void ui_mode_set(int m);
/* dir = +1/-1 循环切换 */
void ui_mode_step(int dir);
const char *ui_mode_name(void);

#ifdef __cplusplus
}
#endif

#endif /* UI_MODE_H */
