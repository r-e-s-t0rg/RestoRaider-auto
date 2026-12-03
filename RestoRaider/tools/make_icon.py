"""Generates res/RestoRaider.ico (original artwork: a half-lit sun on a dark tile).
Frames <=128 px are stored as 32-bit BMP (DIB) for maximum compatibility with the notification
area / LoadImage; the 256 px frame is PNG, as Windows Vista+ expects.
Usage: python tools/make_icon.py   (needs Pillow)"""
import io, math, struct
from PIL import Image, ImageDraw

S = 1024  # supersampled master

def master():
    im = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    # rounded dark tile with a subtle vertical gradient
    tile = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    grad = Image.new("RGBA", (S, S))
    gd = ImageDraw.Draw(grad)
    for y in range(S):
        t = y / S
        gd.line([(0, y), (S, y)], fill=(int(24 + 18 * t), int(30 + 22 * t), int(52 + 34 * t), 255))
    mask = Image.new("L", (S, S), 0)
    ImageDraw.Draw(mask).rounded_rectangle([32, 32, S - 32, S - 32], radius=210, fill=255)
    im.paste(grad, (0, 0), mask)
    d = ImageDraw.Draw(im)
    cx = cy = S // 2
    # rays
    for k in range(12):
        a = math.radians(k * 30)
        r0, r1, w = 345, 425 if k % 2 == 0 else 395, 34
        x0, y0, x1, y1 = cx + r0 * math.cos(a), cy + r0 * math.sin(a), cx + r1 * math.cos(a), cy + r1 * math.sin(a)
        d.line([(x0, y0), (x1, y1)], fill=(255, 196, 61, 255), width=w)
        for (px, py) in ((x0, y0), (x1, y1)):
            d.ellipse([px - w / 2, py - w / 2, px + w / 2, py + w / 2], fill=(255, 196, 61, 255))
    # disc: right half bright, left half dark (dark scene | bright scene)
    R = 280
    d.ellipse([cx - R, cy - R, cx + R, cy + R], fill=(255, 214, 102, 255))
    half = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    hd = ImageDraw.Draw(half)
    hd.pieslice([cx - R, cy - R, cx + R, cy + R], 90, 270, fill=(70, 86, 140, 255))
    im.alpha_composite(half)
    d = ImageDraw.Draw(im)
    d.ellipse([cx - R, cy - R, cx + R, cy + R], outline=(255, 244, 214, 255), width=14)
    return im

def bmp_frame(img):
    w, h = img.size
    px = img.convert("RGBA").tobytes()
    rows = []
    for y in range(h - 1, -1, -1):  # bottom-up BGRA
        row = px[y * w * 4:(y + 1) * w * 4]
        rows.append(b"".join(bytes((row[i + 2], row[i + 1], row[i], row[i + 3])) for i in range(0, len(row), 4)))
    xor = b"".join(rows)
    and_stride = ((w + 31) // 32) * 4
    andmask = b"\x00" * (and_stride * h)  # alpha channel carries transparency
    hdr = struct.pack("<IiiHHIIiiII", 40, w, h * 2, 1, 32, 0, len(xor) + len(andmask), 0, 0, 0, 0)
    return hdr + xor + andmask

def main():
    m = master()
    sizes = [16, 20, 24, 32, 40, 48, 64, 128, 256]
    frames = []
    for s in sizes:
        img = m.resize((s, s), Image.LANCZOS)
        if s == 256:
            buf = io.BytesIO(); img.save(buf, "PNG"); data = buf.getvalue()
        else:
            data = bmp_frame(img)
        frames.append((s, data))
    out = struct.pack("<HHH", 0, 1, len(frames))
    off = 6 + 16 * len(frames)
    entries, blobs = b"", b""
    for s, data in frames:
        entries += struct.pack("<BBBBHHII", 0 if s == 256 else s, 0 if s == 256 else s, 0, 0, 1, 32, len(data), off)
        off += len(data); blobs += data
    with open("res/RestoRaider.ico", "wb") as f:
        f.write(out + entries + blobs)
    m.resize((256, 256), Image.LANCZOS).save("/tmp/icon_preview.png")
    print("wrote res/RestoRaider.ico", off, "bytes,", len(frames), "frames")

main()
