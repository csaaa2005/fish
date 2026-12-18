/*
 * 固件 OTA（写入另一个 OTA 分区，重启后从新分区启动）
 *
 * PC 端流程（FISH 协议，走 USB Vendor / 串口）：
 *   1. CFG 帧 文本 "OTA_BEGIN <总字节数>"   → 设备回 "OTAOK\n#END\n" 或 "OTAERR\n#END\n"
 *   2. 若干 type=4 (OTA) 帧，payload 为固件分片（每片 <= 64KB）→ 设备写 flash、回 ACK 0xA5
 *   3. CFG 帧 文本 "OTA_END"               → 设备校验/切换到新分区并重启
 */
#ifndef FISH_OTA_H
#define FISH_OTA_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

bool fish_ota_begin(uint32_t total_size);
bool fish_ota_write(const uint8_t *data, uint32_t len);
bool fish_ota_finish(void);
void fish_ota_abort(void);

#ifdef __cplusplus
}
#endif

#endif /* FISH_OTA_H */
