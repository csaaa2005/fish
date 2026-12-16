# Fish 桌面副屏 · PC 端工具

把电脑屏幕实时发送到 **ESP32-S3 + 240×240 屏**（Fish 项目）的 Windows 端工具。

## 主程序：Delphi（Win32 VCL）

位于 `delphi/` 目录，Delphi XE8 编写的正式 Windows 程序：

| 文件 | 说明 |
|---|---|
| `FishPC.dpr` | 工程文件（Delphi 打开它即可） |
| `FishPCMain.pas` / `.dfm` | 主窗口：界面、托盘、版本检查、连接方式选择 |
| `FishStream.pas` | 后台发送线程（截屏 → JPEG → 发送 → 等 ACK） |
| `FishCapture.pas` | 屏幕截取 + 缩放 + JPEG 编码（GDI + VCL） |
| `FishSerial.pas` | 串口收发（Win32 API，调试模式用） |
| `FishWinUsb.pas` | WinUSB 收发（USB 模式用，按 DeviceInterfaceGUID 找设备） |
| `FishPC.rc` / `FishPC.res` | 版本信息资源 |

**编译**：用 Delphi（XE8 或更高）打开 `delphi/FishPC.dpr`，Build 即可（纯 VCL，无第三方控件）。
`delphi/FishPC.exe` 是已编译好的 Win32 程序，可直接运行。

### 功能

- **截取屏幕**：范围「区域 240×240」或「全屏（缩放）」；分辨率 60/120/240；JPEG 质量可调
  - 区域模式：点「开始截屏」后红框**跟着鼠标走**（鼠标在红框右下角），**左键点一下**确定位置 →
    红框消失并开始发送；位置存到注册表 `HKCU\Software\Fish\FishPC`（CaptureX/CaptureY），下次启动自动恢复
  - 停止后红框回到该位置，再点「开始截屏」可重新选位置
- **最小化到托盘**：关闭/最小化窗口隐藏到任务栏通知区；托盘双击或右键「显示主窗口」恢复
- **检测版本升级**：读取 `FishPCMain.pas` 中的 `UPDATE_URL` 返回的 JSON
  （`{"version": "0.2.0", "url": "https://...", "notes": "说明"}`）；留空则只提示当前版本
- **连接方式**（左上角下拉框）：
  - **USB (WinUSB)**：设备直接上电（USB 模式）时使用，无 COM 口，
    按 DeviceInterfaceGUID `5A3B2C1D-4E6F-4A7B-8C9D-0E1F2A3B4C5D` 枚举（VID `303A` / PID `8001`）
  - **串口 (COM)**：设备按住 SET 上电（调试模式，USB Serial/JTAG）时使用，串口从注册表枚举

### 协议

与设备端一致（`FISH` 帧，见 [PROTOCOL.md](PROTOCOL.md)）：

```
"FISH" | ver=1 | type=1(JPEG) | width u16 | height u16 | seq u32 | len u32 | JPEG
```

设备每处理完一帧回 1 字节 ACK（`0xA5`），程序按 ACK 节流。

## 命令行工具：Python（调试用）

`send_video.py` 便于快速测帧率，依赖 pyserial/pillow/mss：

```bash
pip install pyserial pillow mss
python send_video.py COM28            # 左上 240x240 -> 120x120
python send_video.py COM28 --res 240  # 满分辨率
python send_video.py COM28 --full     # 全屏缩放
```

## 说明

- 串口号是 Windows 给 USB CDC 设备分配的虚拟 COM 口，换 USB 口后可能变化。
- 设备端固件在 Fish 主工程里（不在本仓库）。
