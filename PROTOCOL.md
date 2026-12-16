# Fish 视频帧协议（USB / WiFi 共用）

> **USB CDC 和 WiFi/TCP 用同一份数据格式。** 配网后的无线传输直接复用这套帧协议，
> 只是底层从 USB 串口换成 TCP socket（或后续的 UDP 分片）。

## 帧格式

一帧 = **18 字节头 + payload**，全部**小端序**。

| 偏移 | 长度 | 字段 | 说明 |
|---|---|---|---|
| 0 | 4 | magic | `"FISH"` = `0x46 0x49 0x53 0x48` |
| 4 | 1 | version | 协议版本，当前 `1` |
| 5 | 1 | type | `1` = JPEG，`2` = RGB565 原始像素（预留） |
| 6 | 2 | width | 图像宽，单位像素（uint16 LE） |
| 8 | 2 | height | 图像高，单位像素（uint16 LE） |
| 10 | 4 | seq | 帧序号（uint32 LE），用于丢帧统计 |
| 14 | 4 | len | payload 字节数（uint32 LE） |
| 18 | len | payload | 图像数据 |

当前要求：`type = 1`、`payload = JPEG 文件字节`；`width/height` 是 **JPEG 的实际尺寸**，
可以是 240/120/60/30（设备按 2 的幂放大到 240×240）。

> 240 满分辨率也可以发；设备端 `VIDEO_JPEG_SCALE` 可让 TJpgDec 先缩小解码再放大
> （0=1:1，1=1/2 …）。发 120 比发 240 再缩小解码更省 USB 带宽和解码时间。

## 接收端行为

1. 在字节流里搜索 `"FISH"` magic（逐字节扫描，错位自动重同步）
2. 读满 18 字节头，校验 version
3. 读 `len` 字节 payload
4. `type == 1` → JPEG 解码 → 写入帧缓冲 → 双缓冲 DMA 刷屏

payload 上限当前 128 KB（实际 240×240 JPEG 通常 8~20 KB）。

## 流控（ACK）

设备每处理完一帧，向 PC 回 **1 字节 `0xA5`**（`VPROTO_ACK`）。PC 收到 ACK 后再发下一帧。

- 目的：解码/刷屏速度跟不上时，避免 PC 灌满设备 USB 接收缓冲导致帧数据被截断
- 实测：无流控时 20 fps 会出现“画面/黑”交替（帧被截断 → 解码失败 → 填黑）；加流控后稳定
- 发送脚本默认按 ACK 节奏；`--fps N` 是“最高帧率”上限

## USB 通路

- 物理接口：ESP32-S3 原生 USB（GPIO19 D- / GPIO20 D+），USB Serial/JTAG
- 电脑侧看到的是一个 **COM 口**（VID:PID `303a:1001`），免驱
- PC 只需往这个串口**写字节流**；设备把日志写回同一个口，方向不同互不影响
- 建议 PC 端开后台线程把设备回传的日志读走，避免设备 printf 阻塞

PC 侧发送脚本：[`tools/send_video.py`](./tools/send_video.py)

```
pip install pyserial pillow
python tools/send_video.py COM28            # 截屏左上角 240x240，20 fps
python tools/send_video.py COM28 --fps 30
python tools/send_video.py COM28 --image test.jpg
```

## WiFi 通路（后续）

- 配网（3 键 + 网页/App）完成后，设备开 TCP server（或连 PC 的 server）
- **数据格式与 USB 完全一致**：同一个 `"FISH"` 帧头 + 同样的 payload
- 固件里共用 `video_stream.c` 的 `video_show_jpeg()`，只把“从哪里读字节”换成 socket

## 固件侧文件

| 文件 | 作用 |
|---|---|
| `main/video_proto.h` | 协议常量 + `vproto_parse_header()` |
| `main/jpeg_dec.c/.h` | ROM TJpgDec 解码，RGB888 → RGB565，按大端写入帧缓冲 |
| `main/video_stream.c/.h` | USB 接收任务、帧同步、调用解码与刷屏 |
| `main/lcd.c/.h` | 显示驱动（双缓冲、PSRAM、DMA） |
