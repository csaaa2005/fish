# Fish 桌面副屏 · PC 端工具

把电脑屏幕实时发送到 **ESP32-S3 + 240×240 屏**（Fish 项目）的 Windows 端工具。

## 文件

| 文件 | 说明 |
|---|---|
| `fish_pc.py` | 窗口程序：截取屏幕发送、最小化到系统托盘、检测版本升级 |
| `send_video.py` | 命令行版发送工具，便于调试/测帧率 |
| `PROTOCOL.md` | 视频帧协议（USB 与 WiFi 共用） |

## 安装依赖

```bash
pip install pyserial pillow pystray
pip install mss        # 可选：更快的截屏；没有则用 PIL.ImageGrab
```

## 窗口程序

```bash
python fish_pc.py
```

- **设备**：按 VID:PID `303A:1001` 自动识别 ESP32 串口，也可手动选
- **截取屏幕**：范围可选「左上 240×240」或「全屏（缩放）」；分辨率 60/120/240；JPEG 质量可调
- **最小化到托盘**：关闭/最小化窗口隐藏到任务栏通知区；托盘右键可「显示主窗口 / 截取屏幕 / 退出」
- **检测版本升级**：读取 `fish_pc.py` 里的 `UPDATE_URL` 返回的 JSON
  （`{"version": "0.2.0", "url": "https://...", "notes": "说明"}`）；留空则只提示当前版本

## 命令行版

```bash
python send_video.py COM28                 # 左上 240x240 → 120x120 发送
python send_video.py COM28 --full          # 全屏缩放
python send_video.py COM28 --res 240       # 240 满分辨率
python send_video.py COM28 --image test.jpg
```

设备每处理完一帧回 1 字节 ACK（`0xA5`），脚本按 ACK 控制节奏；`--fps` 是最高帧率上限。

## 说明

- 串口号是 Windows 给 USB CDC 设备分配的虚拟 COM 口，换 USB 口后可能变化；
  窗口程序会自动识别。
- 数据格式见 [PROTOCOL.md](PROTOCOL.md)。
- 设备端固件在 Fish 主工程里（不在本仓库）。
