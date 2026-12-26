# -*- coding: utf-8 -*-
"""把黑底立绘抠成透明 PNG，并生成图标。

用法: python scripts/make_assets.py <source.png> [output_dir]
默认输出到仓库的 assets/ 目录。
"""
import os
import sys
from collections import deque
from PIL import Image

if len(sys.argv) < 2:
    raise SystemExit("usage: python scripts/make_assets.py <source.png> [output_dir]")
SRC = sys.argv[1]
OUT_DIR = sys.argv[2] if len(sys.argv) > 2 else os.path.join(
    os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "assets")
os.makedirs(OUT_DIR, exist_ok=True)

im = Image.open(SRC).convert("RGB")
w, h = im.size
px = im.load()

# 1) 从四边泛洪，标记与边缘连通的近黑区域
BG = 46
visited = bytearray(w * h)
q = deque()
for x in range(w):
    for y in (0, h - 1):
        r, g, b = px[x, y]
        if max(r, g, b) <= BG:
            q.append((x, y)); visited[y * w + x] = 1
for y in range(h):
    for x in (0, w - 1):
        r, g, b = px[x, y]
        if max(r, g, b) <= BG and not visited[y * w + x]:
            q.append((x, y)); visited[y * w + x] = 1
while q:
    x, y = q.popleft()
    for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
        nx, ny = x + dx, y + dy
        if 0 <= nx < w and 0 <= ny < h:
            idx = ny * w + nx
            if visited[idx]:
                continue
            r, g, b = px[nx, ny]
            if max(r, g, b) <= BG:
                visited[idx] = 1
                q.append((nx, ny))

rgba = Image.new("RGBA", (w, h))
out = rgba.load()
for y in range(h):
    for x in range(w):
        r, g, b = px[x, y]
        if visited[y * w + x]:
            out[x, y] = (0, 0, 0, 0)
        else:
            out[x, y] = (r, g, b, 255)

# 2) 边缘羽化：透明区外一圈且偏暗的像素按亮度给 alpha，并按 alpha 反预乘去黑边
edge = {}
for y in range(1, h - 1):
    for x in range(1, w - 1):
        if visited[y * w + x]:
            continue
        if (visited[y * w + x - 1] or visited[y * w + x + 1] or
                visited[(y - 1) * w + x] or visited[(y + 1) * w + x]):
            edge[(x, y)] = True
for (x, y) in edge:
    r, g, b = px[x, y]
    lum = max(r, g, b)
    a = int(max(0.0, min(1.0, (lum - 18) / 60.0)) * 255)
    if a <= 6:
        out[x, y] = (0, 0, 0, 0)
        continue
    af = a / 255.0
    rr = min(255, int(r / af)); gg = min(255, int(g / af)); bb = min(255, int(b / af))
    out[x, y] = (rr, gg, bb, a)

bbox = rgba.getbbox()
print("bbox", bbox, "size", rgba.size)
rgba = rgba.crop((max(0, bbox[0] - 4), max(0, bbox[1] - 4),
                  min(w, bbox[2] + 4), min(h, bbox[3] + 4)))
# 底部柔和淡出，避免桌面上出现生硬的截断边
w2, h2 = rgba.size
fade = int(h2 * 0.09)
pix = rgba.load()
for y in range(h2 - fade, h2):
    k = (h2 - 1 - y) / float(fade)
    k = k * k * (3 - 2 * k)
    a = int(255 * k)
    for x in range(w2):
        r, g, b, al = pix[x, y]
        pix[x, y] = (r, g, b, min(al, a))
rgba.save(os.path.join(OUT_DIR, "sora_placeholder.png"))
print("saved", rgba.size)

# 3) 图标：取上半身居中方形
iw, ih = rgba.size
side = min(iw, ih)
icon = rgba.crop(((iw - side) // 2, 0, (iw + side) // 2, side)).resize((256, 256), Image.LANCZOS)
icon.save(os.path.join(OUT_DIR, "icon.png"))
print("icon ok")
