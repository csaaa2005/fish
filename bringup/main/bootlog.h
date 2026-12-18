/*
 * 启动日志缓冲（RTC 保留内存）
 *
 * 用途：USB 模式下没有串口/控制台，无法看日志。
 * 把 USB 模式启动过程的每一步写进 RTC noinit 内存；
 * 下次上电（或复位）时，在切换 USB 之前先把上一次的日志打到串口上，
 * 这样按住 SET 以调试模式上电，就能看到上一次 USB 模式跑到哪一步/哪里崩的。
 */
#ifndef BOOTLOG_H
#define BOOTLOG_H

#ifdef __cplusplus
extern "C" {
#endif

/* 打印上一次启动残留的日志，然后清空（本次启动重新记录） */
void bootlog_dump_and_reset(void);

/* 追加一行日志（写到 RTC 保留内存） */
void bootlog_printf(const char *fmt, ...);

#ifdef __cplusplus
}
#endif

#endif /* BOOTLOG_H */
