/*
 * 按键菜单（3 键: SET / UP / DN，低有效）
 *
 * 长按 SET 打开/关闭菜单；菜单里 UP/DN 移动，SET 确认，长按 SET 返回/退出。
 * 菜单打开时 video_show_jpeg 不再画视频，屏幕留给菜单。
 */
#ifndef MENU_H
#define MENU_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void menu_start(void);
bool menu_is_active(void);

/* 屏幕上弹一条提示（几秒后自动消失；菜单已打开时不打断） */
void menu_toast(const char *text, uint32_t ms);

#ifdef __cplusplus
}
#endif

#endif /* MENU_H */
