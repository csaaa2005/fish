# Fish 桌面副屏 · 240×240 小屏

**一块 240×240 的小屏幕：养鱼、投屏、播放视频。**

项目主页（GEEKTONE）：<https://geektone.net/fish/>

设备端 ESP32-S3R8 + ST7789 240×240；PC 端（Windows / Delphi）负责投屏、配置、手绘鱼和视频。

> **许可证：GPL-3.0**（见 [LICENSE](LICENSE)）。
> 鱼缸部分移植自 [LegacyMemoryPool](https://github.com/orange-sy/LegacyMemoryPool)（GPL-3.0）；
> 其它第三方组件见 [NOTICE.md](NOTICE.md)。

---

## 功能

### 设备端（固件，`bringup/`）

- **像素鱼缸**（移植自 LegacyMemoryPool，GPL-3.0）
  - 28 种鱼 × 4 帧像素动画 × 3 套色型；游动 / 摆尾 / 避让 / 同行
  - 4 个区域（青蓝 / 紫 / 珊瑚 / 白光，存 NVS）；水面波浪、海床、水草、气泡、底栖（寄居蟹、蜗牛）
  - 喂食与成长（约 10 分钟长到成体，喂食加速）；最多 16 条鱼
  - 显示形态：字符 / 轮廓 / 像素
- **手绘鱼**：32×32 RGB565 手绘（PC 端调色板、字符印章、粘贴剪贴板位图），最多 8 个图槽，可重新编辑，重启保留
- **声音**（PDM 麦克风，I2S0，16 kHz，CLK=GPIO38 / DATA=GPIO39）
  - 音乐 → 屏幕底部 40 根彩色频谱柱（带平滑）
  - 拍手 / 敲击 → 鱼受惊；久静 45 秒 → 睡觉；有声音 → 醒
  - 联网语音指令（百度短语音 / OpenAI 兼容 Whisper API）：“喂鱼”等 → 喂鱼 / 受惊 / 睡觉 / 醒来
    （关键词列表、灵敏度在 PC 对话框里设置）
- **投屏**：PC 截屏 → JPEG → USB（WinUSB）或 WiFi TCP 8888 → 设备显示
- **视频**：PC 实时推流原视频（240×240 帧）；或把 ≤30 秒的视频存进设备 flash（FVID 格式，assets 分区 0x8000 之后，约 11.9 MB），本地循环播放（无声音）
- **WiFi 配网**（PC 下发 SSID/密码，连上/失败屏幕提示）、**OTA 升级**、**按键菜单**
- **按键**：SET=GPIO4，UP=GPIO5，DN=GPIO6
  - 菜单关闭时：短按 SET = 喂食；长按 SET = 打开菜单；短按 UP/DN = 切换模式（养鱼 → 播放视频 → 截屏）
  - 菜单里：UP/DN 移动，SET 确认，长按 SET 返回；15 秒无操作自动退出

### PC 端（`delphi/`，Windows）

- 屏幕镜像推流（USB / COM / WiFi）、WiFi 配网、OTA
- 鱼缸面板：放鱼 / 列表 / 删除 / 编辑 / 喂食、速度、区域、形态
- 手绘鱼编辑器
- 联网语音识别设置（供应商 / URL / Key / 指令列表）+ 灵敏度滑块
- 视频：播放视频文件（实时推流）、保存视频到设备（≤30 秒，带进度条）、
  裁剪方式（等比例缩小留黑边 / 截取最大方形居中）
- 显示“截屏 / 播放视频 / 养鱼”：由设备 UP/DN 键切换模式

---

## 硬件

| 项 | 连接 |
|---|---|
| MCU | ESP32-S3R8（8 MB PSRAM），16 MB flash |
| LCD | ST7789 240×240，SPI2：SCK=GPIO12，MOSI=GPIO11，DC=GPIO9，RST=GPIO14，BL=GPIO21 |
| 按键 | SET=GPIO4，UP=GPIO5，DN=GPIO6（低有效，10k 上拉） |
| 麦克风 | PDM（MSM261S4030H0 / MP34DT01-M）：CLK=GPIO38（串 33Ω），DATA=GPIO39，SEL=GND，3.3V 加 100nF+1µF |
| USB | TinyUSB Vendor（WinUSB，VID 303A / PID 8001）；按住 SET 上电 = USB Serial/JTAG 调试串口 |

分区：`nvs`(24KB) / `otadata`(8KB) / `phy_init` / `ota_0`(2MB) / `ota_1`(2MB) / `assets`(~12MB)；
`assets` 前 32KB 是手绘鱼图槽，之后是视频 FVID。

---

## 仓库结构

| 路径 | 说明 |
|---|---|
| `bringup/` | ESP-IDF 5.5 固件工程（`main/*.c,h`、`partitions.csv`、`sdkconfig`） |
| `delphi/` | PC 端 Delphi（XE8）源码 + 编译好的 FishPC.exe / FishPCUpdater.exe |
| `tools/` | 辅助脚本 |
| `assets/` | 鱼骨素材 |
| `PROTOCOL.md` | FISH 帧协议（USB / WiFi 共用） |
| `send_video.py` + `requirements.txt` | Python 调试用发帧工具及其依赖（pyserial / pillow / mss） |

---

## 构建

### 固件（ESP-IDF 5.5.x）

```
cd bringup
idf.py build
idf.py -p COMx flash
```

产物：`build/fish_bringup.bin`（应用 / OTA 用）、`build/bootloader/bootloader.bin`、
`build/partition_table/partition-table.bin`、`build/ota_data_initial.bin`。

### PC 端（Delphi XE8+）

用 Delphi 打开 `delphi/FishPC.dpr` → Build（纯 VCL，无第三方控件）。

视频功能需要 **Python 3 + numpy + OpenCV**（`delphi/FishVideo.py`）：

- FishPC 会自动找 exe 同目录的 `python\python.exe`，或本机安装的 Python；
- 发布包（Release 附件）带了便携 Python + numpy + OpenCV（`app/python/`）；
  旧版 exe 可用 `app\启动FishPC.bat` 启动（把随包 python 加进 PATH）。

### Python 工具

```
pip install -r requirements.txt
```

---

## 发布包 / 烧录

GitHub **Releases** 里的 `FishScreen_v1.0.0_*.zip`：

- `app/`：FishPC.exe、FishPCUpdater.exe、FishVideo.py、便携 python（numpy + OpenCV）
- `firmware/`：`fish_bringup.bin`（写 0x20000）、`FishScreen_merged.bin`（整片写 0x0）、bootloader / 分区表 / otadata
- `docs/`：硬件接线、视频协议、升级说明、第三方许可
- `source/`：对应源码

整片烧录（首次）：

```
esptool --chip esp32s3 -p COMx -b 460800 write_flash --flash_mode dio --flash_freq 80m --flash_size 16MB 0x0 firmware\FishScreen_merged.bin
```

只升级应用：写 `0x20000 firmware\fish_bringup.bin`，或在 FishPC 里“检测版本升级”（走 OTA）。

---

## 协议（FISH 帧，见 [PROTOCOL.md](PROTOCOL.md)）

```
"FISH" | ver=1 | type | width u16 | height u16 | seq u32 | len u32 | payload
type: 1=JPEG  2=RGB565  3=CFG(文本命令)  4=OTA 固件  5=手绘鱼像素  6=视频上传
```

设备每处理完一帧回 1 字节 ACK（`0xA5`），PC 按 ACK 节流。

---

## 许可

**GPL-3.0** — 见 [LICENSE](LICENSE)。

- `fish_legacy.*`、`fish_db.h`、`tank_scene.*` 等移植自 LegacyMemoryPool（GPL-3.0）→ 本项目相应部分以 GPL-3.0 发布。
- ESP-IDF（Apache-2.0）、TinyUSB（MIT）、cJSON（MIT）、Python（PSF）、numpy（BSD）、OpenCV（Apache-2.0）见 [NOTICE.md](NOTICE.md)。
- 再分发请保留版权与许可声明；分发二进制时须提供对应源码。
