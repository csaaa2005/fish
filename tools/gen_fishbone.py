# -*- coding: utf-8 -*-
"""
生成鱼骨动画素材（部件 alpha 掩码 + 打包 + C 数组）+ 静态拼装预览。

输出（在 fish/assets/fishbone/ 下）：
  parts/<name>.png    部件预览（白色不透明）
  preview.png         拼装效果预览
  fishbone.bin        运行时资源包
  fishbone_data.c/.h  嵌入固件的 C 数组

用法： python tools/gen_fishbone.py
"""
import os
import struct
import sys

try:
    from PIL import Image, ImageDraw
except ImportError:
    print("PIL not installed")
    sys.exit(1)

SS = 4  # 超采样倍数

BASE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(BASE, "assets", "fishbone")


def new_mask(w, h):
    return Image.new("L", (w * SS, h * SS), 0)


def down(img, w, h):
    return img.resize((w, h), Image.LANCZOS)


def stroke(d, pts, width, fill=255):
    """折线（超采样坐标）带圆头"""
    P = [(int(x * SS), int(y * SS)) for x, y in pts]
    d.line(P, fill=fill, width=int(width * SS), joint="curve")
    r = width * SS / 2.0
    for x, y in P:
        d.ellipse([x - r, y - r, x + r, y + r], fill=fill)


def ellipse_outline(d, box, width):
    x0, y0, x1, y1 = [int(v * SS) for v in box]
    d.ellipse([x0, y0, x1, y1], outline=255, width=int(width * SS))


def bezier(p0, p1, p2, n=24):
    pts = []
    for i in range(n + 1):
        t = i / float(n)
        x = (1 - t) ** 2 * p0[0] + 2 * (1 - t) * t * p1[0] + t * t * p2[0]
        y = (1 - t) ** 2 * p0[1] + 2 * (1 - t) * t * p1[1] + t * t * p2[1]
        pts.append((x, y))
    return pts


# ---------------- 部件 ----------------

def make_head(w=48, h=42):
    img = new_mask(w, h)
    d = ImageDraw.Draw(img)
    # 头骨主体（左侧朝前）
    ellipse_outline(d, (12, 6, 44, 28), 3.2)
    # 眼窝
    ellipse_outline(d, (18, 11, 29, 22), 2.8)
    # 吻部 / 上颌
    stroke(d, [(13, 15), (3, 21), (2, 24)], 3.0)
    # 下颌
    stroke(d, [(30, 29), (16, 34), (5, 31)], 3.0)
    # 鳃盖
    stroke(d, [(38, 12), (40, 20), (36, 27)], 2.4)
    return down(img, w, h)


def make_vertebra(w=14, h=14):
    img = new_mask(w, h)
    d = ImageDraw.Draw(img)
    # 横向椎体 + 上下棘
    stroke(d, [(2, 7), (12, 7)], 2.6)
    stroke(d, [(7, 1), (7, 13)], 2.2)
    # 两端小球
    d.ellipse([int(1 * SS), int(5.6 * SS), int(3.6 * SS), int(8.4 * SS)], fill=255)
    d.ellipse([int(10.4 * SS), int(5.6 * SS), int(13 * SS), int(8.4 * SS)], fill=255)
    return down(img, w, h)


def make_rib(w=26, h=44):
    img = new_mask(w, h)
    d = ImageDraw.Draw(img)
    pts = bezier((5, 3), (24, 16), (17, 41))
    stroke(d, pts, 3.4)
    # 末端小钩
    stroke(d, [(17, 41), (20, 43)], 2.4)
    # 起点小关节
    d.ellipse([int(2.5 * SS), int(0.5 * SS), int(7.5 * SS), int(5.5 * SS)], fill=255)
    return down(img, w, h)


def make_tail(w=46, h=48):
    img = new_mask(w, h)
    d = ImageDraw.Draw(img)
    apex = (4, 24)
    # 扇形尾鳍：多根鳍条
    tips = [(43, 3), (46, 13), (47, 24), (46, 35), (43, 45)]
    for t in tips:
        stroke(d, [apex, t], 2.6)
    # 外沿弧
    stroke(d, [(42, 4), (46, 14), (47, 24), (46, 34), (42, 44)], 2.0)
    # 根部关节
    d.ellipse([int(1 * SS), int(20.5 * SS), int(7 * SS), int(27.5 * SS)], fill=255)
    return down(img, w, h)


def make_dorsal(w=30, h=22):
    img = new_mask(w, h)
    d = ImageDraw.Draw(img)
    apex = (5, 19)
    for t in [(28, 3), (25, 10), (21, 15)]:
        stroke(d, [apex, t], 2.2)
    stroke(d, [(27, 4), (25, 10), (22, 15)], 1.6)
    d.ellipse([int(2.5 * SS), int(16.5 * SS), int(8 * SS), int(21.5 * SS)], fill=255)
    return down(img, w, h)


# 部件定义：name -> (mask, pivot_x, pivot_y)
# pivot = 旋转/连接的支点（部件图片坐标，1x）
PARTS = {
    "head":     (make_head(),     42, 21),
    "vertebra": (make_vertebra(),  7,  7),
    "rib":      (make_rib(),       5,  3),
    "tail":     (make_tail(),      4, 24),
    "dorsal":   (make_dorsal(),    5, 19),
}


def preview():
    """静态拼装预览：240x240 黑底，白色鱼骨（按 pivot 拼装）"""
    W, H = 240, 240
    canvas = Image.new("L", (W, H), 0)
    spine_x = 62
    spine_y = 122
    seg = 24

    def place(name, px_pivot_at, py_pivot_at):
        img, px, py = PARTS[name]
        canvas.paste(img, (int(px_pivot_at - px), int(py_pivot_at - py)), img)

    # 头：pivot 在脖子处
    place("head", spine_x, spine_y)
    # 脊椎 6 节
    for i in range(6):
        jx = spine_x + i * seg
        place("vertebra", jx, spine_y)
    # 肋骨：挂在第 1~3 节（向下）
    for i in (1, 2, 3):
        place("rib", spine_x + i * seg, spine_y)
    # 背鳍：挂在第 2 节上方向
    place("dorsal", spine_x + 2 * seg, spine_y - 6)
    # 尾鳍：最后一节末端
    place("tail", spine_x + 5 * seg + 12, spine_y)
    return canvas


def rot(mask, deg):
    return mask.rotate(deg, resample=Image.BILINEAR, expand=True)


# ---------------- 打包 ----------------

def write_pack(parts, bin_path, c_path, h_path):
    """资源包：
    magic "FBON" | u16 ver=1 | u16 nparts | u16 reserved[2]
    每个部件: char name[16] | u16 w | u16 h | u8 pivot_x | u8 pivot_y | u16 reserved
              | u32 data_off | u32 data_len
    之后是 alpha 数据 (w*h, 8bit)
    """
    names = sorted(parts.keys())
    header_size = 12 + 32 * len(names)
    blob = bytearray()
    records = []
    off = header_size
    for n in names:
        img, px, py = parts[n]
        w, h = img.size
        data = img.tobytes()
        rec = struct.pack("<16sHHBBHII", n.encode("ascii")[:15], w, h, px, py, 0, off, len(data))
        records.append(rec)
        blob += data
        off += len(data)
    # 完整包 = 包头 + 部件表 + alpha 数据（bin 和 C 数组用同一份）
    header = b"FBON" + struct.pack("<HHHH", 1, len(names), 0, 0)
    data_all = header + b"".join(records) + bytes(blob)
    with open(bin_path, "wb") as f:
        f.write(data_all)

    # C 数组
    arr = []
    for i in range(0, len(data_all), 16):
        arr.append("    " + ", ".join("0x%02X" % b for b in data_all[i:i + 16]) + ",")
    c = []
    c.append('#include "fishbone_data.h"\n\n')
    c.append("/* 由 tools/gen_fishbone.py 自动生成，请勿手改 */\n")
    c.append("const uint8_t fishbone_data[] = {\n")
    c.extend(arr)
    c.append("\n};\n")
    c.append("const unsigned int fishbone_data_len = %d;\n" % len(data_all))
    with open(c_path, "w", encoding="utf-8") as f:
        f.write("".join(c))
    with open(h_path, "w", encoding="utf-8") as f:
        f.write("#ifndef FISHBONE_DATA_H\n#define FISHBONE_DATA_H\n\n"
                "#include <stdint.h>\n\n"
                "extern const uint8_t fishbone_data[];\n"
                "extern const unsigned int fishbone_data_len;\n\n"
                "#endif\n")
    return len(data_all)


def main():
    os.makedirs(os.path.join(OUT, "parts"), exist_ok=True)
    for n, (img, px, py) in PARTS.items():
        img.save(os.path.join(OUT, "parts", "%s.png" % n))
        print("part %-9s %dx%d pivot=(%d,%d)" % (n, img.width, img.height, px, py))
    pv = preview()
    pv.save(os.path.join(OUT, "preview.png"))
    print("preview ->", os.path.join(OUT, "preview.png"))
    n = write_pack(PARTS, os.path.join(OUT, "fishbone.bin"),
                   os.path.join(BASE, "bringup", "main", "fishbone_data.c"),
                   os.path.join(BASE, "bringup", "main", "fishbone_data.h"))
    print("pack bytes:", n)


if __name__ == "__main__":
    main()
