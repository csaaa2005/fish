# -*- coding: utf-8 -*-
# FishPC video helper: video -> 240x240 JPEG frames -> pack FVID for device flash
#   FishVideo.py extract <video> <outdir> <fps> <quality> <maxsec>
#   FishVideo.py pack <indir> <outfile> <fps>
# Prints key=value lines (ok=1, frames=, fps=, total= ...) for FishPC to parse.
import sys, os, glob, struct

W = H = 240
MAX_TOTAL = 0xBD8000      # VIDEO_FLASH_MAX (assets 0x8000.. partition end)

def emit(**kw):
    for k, v in kw.items():
        print('%s=%s' % (k, v))

def extract(src, outdir, fps, quality, maxsec, mode='fit'):
    try:
        import numpy as np
        import cv2
    except Exception as e:
        emit(ok=0, err='cv2 missing: %s' % e)
        return 1
    cap = cv2.VideoCapture(src)
    if not cap.isOpened():
        emit(ok=0, err='cannot open video')
        return 1
    src_fps = cap.get(cv2.CAP_PROP_FPS)
    if not src_fps or src_fps <= 0 or src_fps > 240:
        src_fps = 25.0
    out_fps = float(fps)
    if out_fps <= 0:
        out_fps = 12.0
    keep = int(round(src_fps / out_fps))
    if keep < 1:
        keep = 1
    actual_fps = src_fps / keep
    if actual_fps > out_fps * 1.5:
        actual_fps = out_fps

    try:
        os.makedirs(outdir, exist_ok=True)
    except Exception as e:
        emit(ok=0, err='makedirs %s: %s' % (outdir, e))
        return 1
    for f in glob.glob(os.path.join(outdir, 'f*.jpg')):
        os.remove(f)

    maxframes = int(maxsec * out_fps) if maxsec > 0 else 0
    i = 0
    nout = 0
    total = 0
    while True:
        ok, fr = cap.read()
        if not ok:
            break
        i += 1
        if (i % keep) != 0:
            continue
        h, w = fr.shape[:2]
        if mode == 'crop':
            # 截取最大方形区域（居中），保持比例，直接缩放到 240x240
            side = min(w, h)
            x0 = (w - side) // 2
            y0 = (h - side) // 2
            sq = fr[y0:y0 + side, x0:x0 + side]
            canvas = cv2.resize(sq, (W, H), interpolation=cv2.INTER_AREA)
        else:
            # 等比例缩小到 240x240 内，留黑边
            sc = min(float(W) / w, float(H) / h)
            nw, nh = max(1, int(round(w * sc))), max(1, int(round(h * sc)))
            small = cv2.resize(fr, (nw, nh), interpolation=cv2.INTER_AREA)
            canvas = np.zeros((H, W, 3), dtype=np.uint8)
            x = (W - nw) // 2
            y = (H - nh) // 2
            canvas[y:y + nh, x:x + nw] = small
        ok2, buf = cv2.imencode('.jpg', canvas, [int(cv2.IMWRITE_JPEG_QUALITY), int(quality)])
        if not ok2:
            continue
        data = buf.tobytes()
        try:
            with open(os.path.join(outdir, 'f%05d.jpg' % nout), 'wb') as o:
                o.write(data)
        except Exception as e:
            cap.release()
            emit(ok=0, err='write %s: %s' % (outdir, e))
            return 1
        total += len(data)
        nout += 1
        if maxframes and nout >= maxframes:
            break
    cap.release()
    if nout == 0:
        emit(ok=0, err='no frames')
        return 1
    emit(ok=1, frames=nout, fps=round(actual_fps, 3), bytes=total)
    return 0

def pack(indir, outfile, fps):
    files = sorted(glob.glob(os.path.join(indir, 'f*.jpg')))
    frames = len(files)
    if frames == 0:
        emit(ok=0, err='no frames in dir')
        return 1
    if frames > 65535:
        emit(ok=0, err='too many frames')
        return 1
    data_offset = 32 + 4 * (frames + 1)
    index = []
    pos = data_offset
    for f in files:
        sz = os.path.getsize(f)
        index.append(pos)
        pos += sz
    total = pos
    index.append(total)
    if total > MAX_TOTAL:
        emit(ok=0, err='file too big: %d > %d' % (total, MAX_TOTAL), total=total, frames=frames)
        return 1
    hdr = struct.pack('<4sBBHHHHHIIII', b'FVID', 1, 0, W, H, int(fps), frames, 0,
                      data_offset, total, 0, 0)
    with open(outfile, 'wb') as o:
        o.write(hdr)
        o.write(struct.pack('<%dI' % len(index), *index))
        for f in files:
            with open(f, 'rb') as i:
                o.write(i.read())
    emit(ok=1, frames=frames, fps=fps, total=total, data_offset=data_offset)
    return 0

def main():
    if len(sys.argv) < 2:
        emit(ok=0, err='usage')
        return 2
    cmd = sys.argv[1]
    if cmd == 'extract':
        if len(sys.argv) < 7:
            emit(ok=0, err='usage: extract src outdir fps quality maxsec')
            return 2
        mode = sys.argv[7] if len(sys.argv) > 7 else 'fit'
        return extract(sys.argv[2], sys.argv[3], float(sys.argv[4]), int(sys.argv[5]), float(sys.argv[6]), mode)
    if cmd == 'pack':
        if len(sys.argv) < 5:
            emit(ok=0, err='usage: pack indir outfile fps')
            return 2
        return pack(sys.argv[2], sys.argv[3], int(sys.argv[4]))
    emit(ok=0, err='unknown cmd')
    return 2

if __name__ == '__main__':
    try:
        sys.exit(main())
    except Exception as e:
        emit(ok=0, err=str(e))
        sys.exit(1)
