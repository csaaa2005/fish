# Fish 副屏 · Android App（WiFi 版）

手机 App：**只走 WiFi**（手机自带 WiFi，和鱼缸连在同一个路由器/局域网）。
不选连接方式、不用 USB。配网用 PC 版 FishPC 通过 USB 完成（设备连上后记住）。

- 自动：**UDP 7000 广播** `FISH_DISCOVER` → 设备回 `FISHDEV fish-screen <ip> 8888 <ver>` → 自动连上
- 然后 TCP 8888 发 FISH 帧（与 PC 同一套协议，18 字节小端头 + payload，每帧 ACK 0xA5）
- 固件侧（本次同步改了）：WiFi TCP 直接走 `video_rx` 的完整解析 —— CFG 文本回复（`\n#END\n` + ACK）、
  手绘鱼 type 5、视频上传 type 6、OTA type 4 都可用，和 USB 完全一样。

## 已实现（第一版）

| 功能 | 说明 |
|---|---|
| 自动发现 / 自动连接 | 启动即广播；断开自动重新搜索 |
| 鱼缸 tab | `FISHLIST` 列表、`FISHDEL <slot>` 删除、`FISH <sp> <sz> <col>` 加鱼、`FEED 0` 喂食 |
| 设置 tab | `FORM 1..3`、`REGION 0..3`、`SPEED 0..4`、`MIC 0/1`、`MICTH n`、`SENSGET` / `MUSSENS n` / `ASRSENS n` |
| 投屏 tab | `MediaProjection` 截屏 → 240×240 → JPEG q70 → type 1 发送（等 ACK 流控） |

### 还没移植的（后续）

- 手绘鱼编辑（type 5）
- 视频：推流原视频（type 1）/ 存到设备（type 6，FVID 打包）
- ASR 联网语音设置（ASRGET / ASRCFG / ASREN）
- OTA、WiFi 名/密码配置（配网按设计在 PC 上做）

## 构建

需要 **Android Studio**（自带 JDK + Android SDK），或 `JAVA_HOME`(JDK 17) + Android SDK 35。

- Android Studio → Open → 选 `android/` 目录 → 等 Gradle 同步 → Run。
- 命令行（装了 Android SDK 的话）：`gradlew.bat assembleDebug`
  （`local.properties` 里的 `sdk.dir=...` 由 Android Studio 自动生成）

配置：AGP 8.7.3 / Kotlin 2.0.21 / Compose BOM 2024.11.00 / compileSdk 35 / minSdk 26。

## 注意

- 手机和鱼缸要在**同一个 WiFi**；路由器别开 AP 隔离。
- 投屏（MediaProjection）每次会弹系统授权框。Android 14+ 需要前台服务 —— `MirrorService` 已带
  （`FOREGROUND_SERVICE_MEDIA_PROJECTION`）。**投屏前设备要用 UP/DN 切到 `Screen mirror` 模式**。
- `VER` 等 CFG 文本是设备回 TCP 的：`FISHVER 1.0.0\n#END\n` + ACK。
- 设备没配网时广播搜不到 —— 先用 PC 的 WiFi 分组（USB）配网。
