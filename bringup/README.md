# Fish 点亮测试固件

> 已用本机 ESP-IDF v5.5.6 编译完成，直接烧录即可。
> 生成日期：2026-12-15

## 这个固件测什么

| # | 测试项 | 现象 |
|---|---|---|
| 1 | USB Serial/JTAG 控制台 | 串口打印芯片信息 |
| 2 | Flash 容量 | 打印 `flash : 16 MB` |
| 3 | PSRAM（R8 的 8 MB） | 打印 `psram : 8192 KB` |
| 4 | README / MAC | 打印 MAC 地址 |
| 5 | ST7789 240×240 屏 | 每 1 秒循环红→绿→蓝→白→黑 |
| 6 | 三个按键 | 按下时打印 `keys: SET=.. UP=.. DN=..` |

## 文件

| 文件 | 说明 |
|---|---|
| `fish_bringup_merged.bin` | **合并好的固件，单文件烧到 0x0 即可** |
| `main/main.c` | 源码 |
| `sdkconfig.defaults` | 配置（USB console / 16MB Flash / Octal PSRAM） |
| `build/` | 完整构建产物 |

## 烧录方法

### 方式 A：单文件（推荐）

先把芯片置于下载模式：

```
J1 的 BOOT 脚（pin5）短接到 GND，按一下复位（或插拔 USB）
```

然后：

```bash
esptool.py --chip esp32s3 --port COM28 write_flash 0x0 fish_bringup_merged.bin
```

烧完：**松开 BOOT**，按一下复位。

### 方式 B：用 idf.py

```powershell
. C:\Espressif\frameworks\esp-idf-v5.5.6\export.ps1
cd C:\deepseek\fish\bringup
idf.py -p COM28 flash
```

## 预期串口输出（115200，COM 口为 USB Serial/JTAG）

```
========================================
 Fish bring-up test
========================================
chip      : ESP32-S3 (model=9) rev=... cores=2
flash     : 16 MB
psram     : 8192 KB
mac       : XX:XX:XX:XX:XX:XX
free heap : 350000+
========================================
lcd init : OK
frame 0: RED   (heap=...)
frame 1: GREEN
frame 2: BLUE
frame 3: WHITE
frame 4: BLACK
...
```

屏幕：每 1 秒整屏刷一种颜色。

## 结果对照

| 现象 | 结论 / 下一步 |
|---|---|
| 串口有日志、PSRAM 8192KB、屏循环变色 | ✅ **板子全通** |
| 串口有日志但 `lcd init : FAILED` | 查 SPI 接线（SCK=12、MOSI=11、RST=14、DC=9） |
| 串口有日志但屏不亮 | 量背光：GPIO21 应为高，Q1 三极管是否焊好 |
| PSRAM 显示 0 KB | 确认买的是 **ESP32-S3R8**（不是 S3），或 sdkconfig 里 SPIRAM 未生效 |
| 没有任何串口输出 | 确认串口软件选了正确的 COM 口、波特率 115200 |
| 烧录后仍反复重枚举 | 固件在崩溃重启；把串口日志发我 |

## 注意

- 本固件把控制台放在 **USB Serial/JTAG**（`CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=y`），所以**不需要接 UART0**
- 屏的 **CS 在板上接地**（常选中），固件不控制 CS
- 屏的颜色若红绿互换，改 `main.c` 里 `lcd_cmd(0x36)` 后的 `0x00` 为 `0x08`（BGR）

---

## v5 点屏版（恢复正常流程）

顶部开关：

```c
#define SCK_GPIO_TEST   0
#define SCK_SPI_TEST    0     /* 关掉诊断，走正常点屏流程 */
#define LCD_SPI_CLK_HZ  (10 * 1000 * 1000)   /* 改成你实测干净的那个频率 */
```

- 把 `LCD_SPI_CLK_HZ` 改成你测到波形干净的那个频率
- 编译烧录，串口应出现 `lcd init : OK`
- **连续刷屏**：一帧接一帧（红→绿→蓝→白→黑循环），中间只 `vTaskDelay(1)` 让出 CPU
- 每 50 帧打印一次 `frames: N`

若此时仍有 `task_wdt` 告警，说明点屏循环里某处长时间不让出 CPU（通常是 printf 到 USB 阻塞或 SPI 传输卡住），把日志发我。

---

## v4 诊断模式：SPI 连续输出（`SCK_SPI_TEST = 1`）

文件顶部：

```c
#define SCK_GPIO_TEST   0
#define SCK_SPI_TEST    1    // 1 = SPI 连续输出，不初始化屏
```

行为：

- 只初始化 SPI2（SCK=12、MOSI=11，10 MHz，mode 0，无 CS）
- 死循环连续发送 256 字节（每 64 次 `vTaskDelay(1)` 让出 CPU，避免任务看门狗）
- 串口打印：`SPI continuous test: actual clock = 10000 kHz`

预期：SCK 上看到**连续不断**的 10 MHz 方波（不是每秒一次），可完整观察边沿/顶部/占空比。

> 之前日志里的 `task_wdt: IDLE0 ... not reset` 说明 main 在某处长时间不让出 CPU（很可能卡在 SPI 传输或 printf）。
> 本测试每 ~13 ms 会 `vTaskDelay(1)` 一次；如果仍然触发看门狗，说明 SPI 传输本身卡住了——这本身就是重要线索。

---

## v3 诊断模式：GPIO12 普通 IO 输出 10 kHz 方波

文件顶部加了一个开关：

```c
#define SCK_GPIO_TEST   1    // 1 = 只输出方波；0 = 正常点屏流程
```

`SCK_GPIO_TEST=1` 时：

- 不初始化 SPI、不点屏
- GPIO12 配成**普通 GPIO 输出**（默认驱动能力，**不设 CAP_3**）
- 死循环：高 50 µs / 低 50 µs → 约 **10 kHz** 方波

串口会打印：

```
SCK GPIO12: 10 kHz square wave (plain GPIO, default drive)
```

**判据**：

| 示波器上 GPIO12 | 结论 |
|---|---|
| 干净的 0↔3.3 V 方波 | pad / 走线没问题 → 问题在 SPI 侧（驱动配置/时钟） |
| 还是乱 / 高电平不够 | pad、走线或负载问题（与 SPI 无关） |

由于 `gpio_set_level` 和循环开销，实际频率会略低于 10 kHz（约 9.9 kHz），正常。

测完把 `SCK_GPIO_TEST` 改回 `0` 即可恢复正常点屏流程。

---

## v2 修改（2026-12-15，针对 SCK 高电平只有 1.8V）

原代码的两处缺陷：

| # | 缺陷 | 影响 |
|---|---|---|
| 1 | 没有设置 GPIO 驱动能力（默认中间档） | 40MHz + 排线电容时，高电平侧驱动不足，顶部容易塌 |
| 2 | SPI 时钟 40MHz，正好是 IOMUX 直连的上限 | 没有余量，信号完整性一差高电平就上不去 |

v2 改动：

1. **新增 `sck_static_test()`**：上电先用普通 GPIO 把 SCK 拉高 2 秒、拉低 2 秒，
   方便用万用表/示波器确认**引脚本身**能不能到 3.3V（排除 SPI 高频因素）
2. **驱动能力拉到最大**：SCK / MOSI / DC / RST / BL 全部设为 `GPIO_DRIVE_CAP_3`
3. **SPI 时钟 40MHz → 10MHz**（先保证点亮，之后再往上调）
4. 打印实际时钟：`SPI actual clock : xxxx kHz`

编译后观察：

```
SCK static test: HIGH for 2s ...
SCK static test: LOW for 2s
SPI actual clock : 10000 kHz
```

- 静态测试期间 SCK 能到 **3.3V**、但 SPI 时仍只有 1.8V → 高频负载/信号完整性
- 静态测试就只有 1.8V → 引脚/走线问题（虚焊、漏电）

