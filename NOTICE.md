# 第三方 / 开源说明（NOTICE）

## 1. 从 LegacyMemoryPool 移植的代码与数据（GPL-3.0）

本项目固件包含从 **LegacyMemoryPool**（<https://github.com/orange-sy/LegacyMemoryPool>）
移植的代码与数据，该项目以 **GNU General Public License v3.0** 发布：

- `bringup/main/fish_legacy.c` / `fish_legacy.h` — 游动算法、绘制、喂食/成长等
- `bringup/main/fish_db.h`、`legacy_types.h` — 28 种鱼的像素图 / 字符图 / 色型数据
- `bringup/main/tank_scene.c` / `tank_scene.h` — 水面、海床、水草、气泡、底栖生物等布景
- `bringup/main/fish_anim.c` / `fishbone_data.c` 等（部分素材/思路）

按 GPL-3.0，本项目相应部分同样以 **GPL-3.0** 发布（见 `LICENSE`）。
对应源码即本仓库。GPL-3.0 全文：<https://www.gnu.org/licenses/gpl-3.0.txt>

## 2. 其他组件

| 组件 | 用途 | 许可 |
|---|---|---|
| ESP-IDF 5.5.x | ESP32-S3 固件框架 | Apache-2.0 |
| TinyUSB | USB Vendor（WinUSB）模式 | MIT |
| cJSON | JSON 解析（语音识别响应） | MIT |
| Python 3.7（发布包随带） | 视频转码脚本运行 | PSF License |
| NumPy 1.21（发布包随带） | OpenCV 依赖 | BSD-3-Clause |
| OpenCV (opencv-python-headless)（发布包随带） | 视频解码 / 缩放 | Apache-2.0 |

以上组件各自保留其原始版权与许可证；随包分发时请一并保留其许可文件。
