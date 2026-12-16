#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
Fish 桌面副屏 —— PC 端窗口程序

功能：
  - 截取屏幕（区域 240x240 或全屏）经 USB 串口发送到 ESP32-S3
  - 最小化到系统托盘
  - 检测版本升级

依赖：
  pip install pyserial pillow mss pystray
  （mss 可选，没有则用 PIL.ImageGrab；pystray 可选，没有则不能最小化到托盘）

用法：
  python fish_pc.py
"""
import io
import json
import struct
import sys
import threading
import time
import urllib.request

import tkinter as tk
from tkinter import ttk, messagebox

APP_NAME = "Fish 副屏"
APP_VERSION = "0.1.0"

# 版本检查地址：返回 JSON，例如
#   {"version": "0.2.0", "url": "https://.../download", "notes": "更新说明"}
# 留空则点击“检测版本升级”只提示当前版本
UPDATE_URL = ""

ACK = 0xA5
VID = 0x303A
PID = 0x1001

try:
    import serial
    from serial.tools import list_ports
except ImportError:
    serial = None
    list_ports = None

try:
    import mss
except ImportError:
    mss = None

try:
    import pystray
except ImportError:
    pystray = None

from PIL import Image, ImageDraw


# ============================ 截屏发送 ============================
class Streamer:
    """后台线程：截屏 -> JPEG -> 写串口 -> 等 ACK"""

    def __init__(self):
        self._thread = None
        self._stop = threading.Event()
        self._cond = threading.Condition()
        self._acks = 0
        self.fps = 0.0
        self.size = 0
        self.error = None

    def running(self):
        return self._thread is not None and self._thread.is_alive()

    def start(self, port, res, quality, full):
        if self.running():
            return
        self._stop.clear()
        self.error = None
        self.fps = 0.0
        self._thread = threading.Thread(
            target=self._run, args=(port, res, quality, full), daemon=True)
        self._thread.start()

    def stop(self):
        self._stop.set()

    def _drain(self, ser):
        while not self._stop.is_set():
            try:
                n = ser.in_waiting
                data = ser.read(n if n > 0 else 1)
            except Exception:
                break
            if not data:
                continue
            for b in data:
                if b == ACK:
                    with self._cond:
                        self._acks += 1
                        self._cond.notify_all()

    def _grab(self, sct, res, quality, full):
        if full:
            if sct is not None:
                shot = sct.grab(sct.monitors[1])
                img = Image.frombytes("RGB", shot.size, shot.rgb)
            else:
                from PIL import ImageGrab
                img = ImageGrab.grab()
            w, h = img.size
            s = min(res / w, res / h)
            nw, nh = max(1, int(w * s)), max(1, int(h * s))
            img = img.resize((nw, nh), Image.BILINEAR)
            canvas = Image.new("RGB", (res, res), (0, 0, 0))
            canvas.paste(img, ((res - nw) // 2, (res - nh) // 2))
            img = canvas
        else:
            if sct is not None:
                shot = sct.grab({"left": 0, "top": 0, "width": 240, "height": 240})
                img = Image.frombytes("RGB", shot.size, shot.rgb)
            else:
                from PIL import ImageGrab
                img = ImageGrab.grab(bbox=(0, 0, 240, 240))
            if img.size != (res, res):
                img = img.resize((res, res), Image.BILINEAR)

        buf = io.BytesIO()
        img.convert("RGB").save(buf, format="JPEG", quality=quality)
        return buf.getvalue()

    def _run(self, port, res, quality, full):
        try:
            ser = serial.Serial(port, 115200, timeout=0.05)
        except Exception as e:
            self.error = "打开端口失败: %s" % e
            return

        with self._cond:
            self._acks = 0
        threading.Thread(target=self._drain, args=(ser,), daemon=True).start()

        sct = mss.mss() if mss is not None else None
        seq = 0
        last_t = time.time()
        last_n = 0

        try:
            jpg = self._grab(sct, res, quality, full)
            while not self._stop.is_set():
                with self._cond:
                    target = self._acks + 1

                hdr = struct.pack("<4sBBHHII", b"FISH", 1, 1, res, res,
                                  seq & 0xFFFFFFFF, len(jpg))
                ser.write(hdr + jpg)
                seq += 1
                self.size = len(jpg)

                # 设备在解码时，先把下一帧准备好
                jpg_next = self._grab(sct, res, quality, full)

                with self._cond:
                    self._cond.wait_for(lambda: self._acks >= target, timeout=2.0)
                jpg = jpg_next

                now = time.time()
                if now - last_t >= 1.0:
                    self.fps = (seq - last_n) / (now - last_t)
                    last_n = seq
                    last_t = now
        except Exception as e:
            self.error = str(e)
        finally:
            try:
                ser.close()
            except Exception:
                pass


# ============================ 窗口程序 ============================
class App:
    def __init__(self, root):
        self.root = root
        self.streamer = Streamer()
        self.tray = None

        root.title("%s v%s" % (APP_NAME, APP_VERSION))
        root.geometry("430x320")
        root.resizable(False, False)

        # 菜单栏
        menubar = tk.Menu(root)
        m_tool = tk.Menu(menubar, tearoff=0)
        m_tool.add_command(label="截取屏幕（开始/停止）", command=self.toggle_stream)
        m_tool.add_command(label="检测版本升级", command=self.check_update)
        menubar.add_cascade(label="工具", menu=m_tool)
        m_file = tk.Menu(menubar, tearoff=0)
        m_file.add_command(label="隐藏到托盘", command=self.hide_window)
        m_file.add_command(label="退出", command=self.quit_app)
        menubar.add_cascade(label="文件", menu=m_file)
        root.config(menu=menubar)

        # ---- 设备 ----
        f_dev = ttk.LabelFrame(root, text="设备")
        f_dev.pack(fill="x", padx=10, pady=6)

        self.port_var = tk.StringVar()
        self.port_cb = ttk.Combobox(f_dev, textvariable=self.port_var, width=30)
        self.port_cb.grid(row=0, column=0, padx=6, pady=6, sticky="w")
        ttk.Button(f_dev, text="刷新", width=6,
                   command=self.refresh_ports).grid(row=0, column=1, padx=4)
        self.refresh_ports()

        # ---- 截屏 ----
        f_cap = ttk.LabelFrame(root, text="截取屏幕")
        f_cap.pack(fill="x", padx=10, pady=6)

        self.mode_var = tk.StringVar(value="region")
        ttk.Radiobutton(f_cap, text="左上 240×240", variable=self.mode_var,
                        value="region").grid(row=0, column=0, padx=6, pady=4, sticky="w")
        ttk.Radiobutton(f_cap, text="全屏（缩放）", variable=self.mode_var,
                        value="full").grid(row=0, column=1, padx=6, pady=4, sticky="w")

        ttk.Label(f_cap, text="分辨率").grid(row=1, column=0, padx=6, pady=4, sticky="e")
        self.res_var = tk.StringVar(value="120")
        ttk.Combobox(f_cap, textvariable=self.res_var, values=("60", "120", "240"),
                     width=6, state="readonly").grid(row=1, column=1, pady=4, sticky="w")

        ttk.Label(f_cap, text="JPEG 质量").grid(row=1, column=2, padx=(17, 4), pady=4, sticky="e")
        self.q_var = tk.StringVar(value="70")
        ttk.Spinbox(f_cap, from_=20, to=100, textvariable=self.q_var,
                    width=5).grid(row=1, column=3, pady=4, sticky="w")

        self.btn_var = tk.StringVar(value="开始截屏")
        ttk.Button(f_cap, textvariable=self.btn_var,
                   command=self.toggle_stream).grid(row=2, column=0, columnspan=4,
                                                    pady=6, sticky="w", padx=6)

        self.status_var = tk.StringVar(value="未开始")
        ttk.Label(f_cap, textvariable=self.status_var).grid(
            row=3, column=0, columnspan=4, sticky="w", padx=6, pady=(0, 6))

        # ---- 版本 ----
        f_ver = ttk.LabelFrame(root, text="版本")
        f_ver.pack(fill="x", padx=10, pady=6)
        ttk.Label(f_ver, text="当前版本 v%s" % APP_VERSION).grid(
            row=0, column=0, padx=6, pady=6, sticky="w")
        ttk.Button(f_ver, text="检测版本升级",
                   command=self.check_update).grid(row=0, column=1, padx=6, pady=6)

        # ---- 状态栏 ----
        self.bar_var = tk.StringVar(value="就绪")
        ttk.Label(root, textvariable=self.bar_var, relief="sunken",
                  anchor="w").pack(fill="x", side="bottom")

        # 最小化 / 关闭 到托盘
        root.protocol("WM_DELETE_WINDOW", self.hide_window)
        root.bind("<Unmap>", self._on_unmap)

        self._start_tray()

        # 定时刷新状态
        root.after(300, self._tick)

    # ---------------- 端口 ----------------
    def refresh_ports(self):
        if list_ports is None:
            self.port_cb["values"] = ()
            return
        names = []
        auto = ""
        for p in list_ports.comports():
            names.append(p.device)
            if p.vid == VID and p.pid == PID:
                auto = p.device
        self.port_cb["values"] = names
        if auto:
            self.port_var.set(auto)
        elif names and not self.port_var.get():
            self.port_var.set(names[0])

    # ---------------- 截屏 ----------------
    def toggle_stream(self):
        if self.streamer.running():
            self.streamer.stop()
            self.btn_var.set("开始截屏")
            return
        if serial is None:
            messagebox.showerror("错误", "未安装 pyserial：pip install pyserial")
            return
        port = self.port_var.get().strip()
        if not port:
            messagebox.showwarning("提示", "请先选择串口（点“刷新”）")
            return
        try:
            res = int(self.res_var.get())
            quality = int(self.q_var.get())
        except ValueError:
            messagebox.showerror("错误", "分辨率/质量不是数字")
            return
        if quality < 10 or quality > 100:
            messagebox.showerror("错误", "JPEG 质量应在 10~100")
            return
        full = (self.mode_var.get() == "full")
        self.streamer.start(port, res, quality, full)
        self.btn_var.set("停止截屏")

    def _tick(self):
        if self.streamer.error:
            self.status_var.set("错误: %s" % self.streamer.error)
            self.streamer.error = None
            self.btn_var.set("开始截屏")
        elif self.streamer.running():
            self.status_var.set("发送中 %.1f fps  (%d B/帧)" %
                                (self.streamer.fps, self.streamer.size))
        elif self.btn_var.get() == "停止截屏":
            self.status_var.set("已停止")
            self.btn_var.set("开始截屏")
        self.root.after(300, self._tick)

    # ---------------- 版本升级 ----------------
    def check_update(self):
        threading.Thread(target=self._check_update, daemon=True).start()

    def _check_update(self):
        if not UPDATE_URL:
            self.root.after(0, lambda: messagebox.showinfo(
                "版本升级", "当前版本 v%s\n\n未配置更新地址（UPDATE_URL 为空）" % APP_VERSION))
            return
        try:
            with urllib.request.urlopen(UPDATE_URL, timeout=6) as r:
                data = json.loads(r.read().decode("utf-8"))
            latest = str(data.get("version", ""))
            url = str(data.get("url", ""))
            notes = str(data.get("notes", ""))
        except Exception as e:
            self.root.after(0, lambda e=e: messagebox.showerror(
                "版本升级", "检查失败: %s" % e))
            return

        def vt(v):
            return tuple(int(x) for x in v.strip().split(".") if x.isdigit())

        if latest and vt(latest) > vt(APP_VERSION):
            msg = "发现新版本 v%s（当前 v%s）\n\n%s" % (latest, APP_VERSION, notes)
            if url:
                msg += "\n\n下载地址:\n%s" % url
            self.root.after(0, lambda: messagebox.showinfo("版本升级", msg))
        else:
            self.root.after(0, lambda: messagebox.showinfo(
                "版本升级", "当前已是最新版本 v%s" % APP_VERSION))

    # ---------------- 托盘 ----------------
    def _start_tray(self):
        if pystray is None:
            self.bar_var.set("就绪（未安装 pystray，无法最小化到托盘）")
            return

        img = Image.new("RGB", (64, 64), (20, 60, 90))
        d = ImageDraw.Draw(img)
        d.rectangle((18, 26, 46, 42), fill=(0, 200, 180))
        d.polygon([(46, 26), (56, 34), (46, 42)], fill=(0, 200, 180))

        menu = pystray.Menu(
            pystray.MenuItem("显示主窗口",
                             lambda icon, item: self.root.after(0, self.show_window),
                             default=True),
            pystray.MenuItem("截取屏幕（开始/停止）",
                             lambda icon, item: self.root.after(0, self.toggle_stream)),
            pystray.MenuItem("退出",
                             lambda icon, item: self.root.after(0, self.quit_app)),
        )
        self.tray = pystray.Icon("fish_pc", img, APP_NAME, menu)
        threading.Thread(target=self.tray.run, daemon=True).start()

    def _on_unmap(self, event):
        if event.widget is self.root and self.root.state() == "iconic":
            self.hide_window()

    def hide_window(self):
        if self.tray is not None:
            self.root.withdraw()
        else:
            self.root.iconify()

    def show_window(self):
        self.root.deiconify()
        self.root.lift()
        self.root.focus_force()

    def quit_app(self):
        self.streamer.stop()
        if self.tray is not None:
            try:
                self.tray.stop()
            except Exception:
                pass
        self.root.destroy()


def main():
    if serial is None:
        print("请先安装 pyserial: pip install pyserial")
    root = tk.Tk()
    App(root)
    root.mainloop()


if __name__ == "__main__":
    main()
