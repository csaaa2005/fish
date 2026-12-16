#!/usr/bin/env python3
"""
Fish 视频流发送工具（PC -> ESP32-S3，经 USB CDC 串口）

协议（小端）：
  帧头: "FISH" | ver=1 | type=1(JPEG) | width u16 | height u16 | seq u32 | len u32
  载荷: JPEG 字节
  流控: 设备每处理完一帧回 1 字节 ACK (0xA5)，PC 收到后再发下一帧。

用法：
  pip install pyserial pillow
  python send_video.py COM28                 # 120x120 JPEG，设备自动放大到 240
  python send_video.py COM28 --res 240       # 满分辨率
  python send_video.py COM28 --image test.jpg
  python send_video.py COM28 --fps 5         # 最高 5 fps
"""
import argparse
import io
import struct
import sys
import threading
import time

ACK = 0xA5


def make_jpeg(img, size, quality):
    if img.size != (size, size):
        img = img.resize((size, size))
    buf = io.BytesIO()
    img.convert("RGB").save(buf, format="JPEG", quality=quality)
    return buf.getvalue()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("port", help="串口名，如 COM28")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--fps", type=float, default=0,
                    help="最高帧率，0=不限（由设备 ACK 控制节奏）")
    ap.add_argument("--image", help="用这张图片循环发送（默认截屏）")
    ap.add_argument("--full", action="store_true",
                    help="截取整个主屏并等比缩放到方形（默认只截左上 240x240）")
    ap.add_argument("--res", type=int, default=120,
                    help="发送的图像边长：240/120/60（设备按 2 的幂放大到 240）")
    ap.add_argument("--quality", type=int, default=70)
    ap.add_argument("--timeout", type=float, default=2.0,
                    help="等待设备 ACK 的超时（秒）")
    args = ap.parse_args()

    try:
        import serial
    except ImportError:
        sys.exit("需要 pyserial：pip install pyserial")

    from PIL import Image

    ser = serial.Serial(args.port, args.baud, timeout=0.05)

    cond = threading.Condition()
    acks = 0
    stop = False

    def drain():
        nonlocal acks
        while not stop:
            try:
                # 用 in_waiting：收到多少就立刻读多少，避免 read(1024) 等满或超时
                n = ser.in_waiting
                data = ser.read(n if n > 0 else 1)
            except Exception:
                break
            if not data:
                continue
            for b in data:
                if b == ACK:
                    with cond:
                        acks += 1
                        cond.notify_all()
                elif b in (10, 13) or 32 <= b < 127:
                    sys.stdout.write(chr(b))
                    sys.stdout.flush()

    threading.Thread(target=drain, daemon=True).start()

    src_img = None
    sct = None
    ImageGrab = None
    if args.image:
        src_img = Image.open(args.image).convert("RGB")
    else:
        try:
            import mss            # 比 PIL.ImageGrab 快很多
            sct = mss.mss()
        except ImportError:
            from PIL import ImageGrab
            print("[warn] 未安装 mss，用 PIL.ImageGrab 截屏（约 45 ms）。"
                  "建议: pip install mss", file=sys.stderr)

    period = 1.0 / args.fps if args.fps > 0 else 0
    seq = 0
    last_report = time.time()
    sent_since = 0
    cap_s = 0.0     # 截屏 + JPEG 编码
    send_s = 0.0    # 写串口
    wait_s = 0.0    # 等设备 ACK
    last_size = 0

    def grab():
        if src_img is not None:
            img = src_img
        elif args.full:
            # 整块主屏 → 等比缩放到 size×size 的方形画布（黑边）
            if sct is not None:
                shot = sct.grab(sct.monitors[1])
                img = Image.frombytes("RGB", shot.size, shot.rgb)
            else:
                img = ImageGrab.grab()
            w, h = img.size
            s = min(args.res / w, args.res / h)
            nw, nh = max(1, int(w * s)), max(1, int(h * s))
            # BILINEAR 比 LANCZOS 快很多，适合实时缩屏
            img = img.resize((nw, nh), Image.BILINEAR)
            canvas = Image.new("RGB", (args.res, args.res), (0, 0, 0))
            canvas.paste(img, ((args.res - nw) // 2, (args.res - nh) // 2))
            img = canvas
        elif sct is not None:
            shot = sct.grab({"left": 0, "top": 0, "width": 240, "height": 240})
            img = Image.frombytes("RGB", shot.size, shot.rgb)
        else:
            img = ImageGrab.grab(bbox=(0, 0, 240, 240))
        return make_jpeg(img, args.res, args.quality)

    try:
        jpg = grab()
        while True:
            t0 = time.time()
            with cond:
                target = acks + 1

            hdr = struct.pack("<4sBBHHII", b"FISH", 1, 1, args.res, args.res,
                              seq & 0xFFFFFFFF, len(jpg))
            ser.write(hdr + jpg)
            seq += 1
            sent_since += 1
            last_size = len(jpg)
            t1 = time.time()

            # 设备正在解码/刷屏：趁这段时间准备下一帧（截屏 + 编码）
            next_jpg = grab()
            t2 = time.time()

            with cond:
                ok = cond.wait_for(lambda: acks >= target, timeout=args.timeout)
            if not ok:
                print("[timeout waiting ACK]", file=sys.stderr)
            t3 = time.time()

            send_s += t1 - t0
            cap_s  += t2 - t1
            wait_s += t3 - t2

            now = time.time()
            if now - last_report >= 1.0:
                n = sent_since
                print(f"\rrate: {n / (now - last_report):.1f} fps "
                      f"(cap {cap_s / n * 1000:.0f} ms, send {send_s / n * 1000:.0f} ms, "
                      f"wait {wait_s / n * 1000:.0f} ms, {last_size} B) ",
                      end="", file=sys.stderr)
                last_report = now
                sent_since = 0
                cap_s = send_s = wait_s = 0.0

            jpg = next_jpg

            dt = time.time() - t0
            if period and dt < period:
                time.sleep(period - dt)
    except KeyboardInterrupt:
        pass
    finally:
        stop = True
        ser.close()


if __name__ == "__main__":
    main()
