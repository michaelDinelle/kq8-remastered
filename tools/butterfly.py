"""Replaces the spinning mask with art/butterfly.png (drawn from butterfly.svg, 660 wide), cast in the same bronze.
Usage: butterfly.py GAMEFOLDER OUTFOLDER [PREVIEW.png]. Reads the game's own files and writes only the ones that change."""

import os
import struct
import sys

import numpy as np
import pictures
from PIL import Image, ImageDraw, ImageFilter

game, out = sys.argv[1] + '/', sys.argv[2] + '/'
N, SIZE, W, SS = 16, 57, 60, 8  # frames, their size, the length of a row in the file, drawn this much larger


def palette(name):
    return pictures.palette(game + 'GAME/' + name).astype(float)


b = bytearray(open(game + 'GAME/8Gui/Mskcur.pba', 'rb').read())
step = (len(b) - 24) // N
at = [24 + i * step + 44 for i in range(N)]
for q in at:
    assert b[q - 44 : q - 40] == b'PBMP' and struct.unpack_from('<2I', b, q - 24) == (SIZE, SIZE), q
mask = np.stack([np.frombuffer(bytes(b[q : q + W * SIZE]), np.uint8).reshape(SIZE, W)[:, :SIZE] for q in at])

# --- the relief, in units of the drawing: raised ribs around sunken, finely engraved wings, on a thick plate ---
ribs = Image.open(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'art', 'butterfly.png')).getchannel('A')
w, h = ribs.size
rib = np.array(ribs, float) / 255
flood = ribs.point(lambda v: 255 if v > 127 else 0)
ImageDraw.floodfill(flood, (0, 0), 128)
solid = np.array(flood) != 128
blur = lambda a, r: np.array(Image.fromarray((np.clip(a, 0, 1) * 255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(r)), float) / 255


def smooth(a):  # the blur works in 256 steps
    for _ in range(3):
        a = sum(np.roll(a, d, x) for d in (-1, 0, 1) for x in (0, 1)) / 6
    return a


Y, X = np.mgrid[0:h, 0:w].astype(float)
x, y = X - w / 2, Y - 247 * w / 660
THICK = 22
body = np.exp(-((x / 17) ** 2) - ((y + 5) / 62) ** 4)
height = smooth(26 * blur(rib, 5) * rib + 12 * blur(solid, 9) + 26 * body + 1.6 * np.sin(np.hypot(x, y) / 7) * (1 - rib) * solid)
bright = (rib + body).clip(0, 1)
light = np.array([-0.42, -0.62, 0.66])
light /= np.linalg.norm(light)

parts = []  # points: place, direction faced, how polished, how lit
for side in (1, -1):
    z = side * (THICK + height * (1 if side > 0 else 0.5))
    gy, gx = np.gradient(z)
    parts.append(
        np.stack([x, y, z, -gx * side, -gy * side, np.full_like(z, side), bright, np.full_like(z, 1 if side > 0 else 0.42)])[:, solid]
    )
gy, gx = np.gradient(smooth(blur(solid, 3)))
rim = solid & ~np.all([np.roll(solid, d, a) for d in (-1, 1) for a in (0, 1)], 0)  # the rim, rounded
for t in np.linspace(-1, 1, 4 * THICK):
    parts.append(
        np.stack(
            [
                x,
                y,
                x * 0 + t * THICK,
                -gx / (np.hypot(gx, gy) + 1e-9),
                -gy / (np.hypot(gx, gy) + 1e-9),
                x * 0 + t * 0.8,
                x * 0 + 0.8,
                x * 0 + 0.75 + 0.15 * t,
            ]
        )[:, rim]
    )
px, py, pz, nx, ny, nz, shine, lit = np.concatenate(parts, 1)
size = np.sqrt(nx * nx + ny * ny + nz * nz)
nx, ny, nz = nx / size, ny / size, nz / size


def frame(i):
    a = 2 * np.pi * i / N
    c, s = np.cos(a), np.sin(a)
    big = SIZE * SS
    k = 54 / w * SS
    mx, mz = nx * c + nz * s, nz * c - nx * s
    dif = np.clip(mx * light[0] + ny * light[1] + mz * light[2], 0, 1)
    half = np.clip(mx * -0.22 + ny * -0.34 + mz * 0.91, 0, 1)
    v = (0.1 + 0.74 * dif * (0.3 + 0.7 * shine) + 0.5 * half**24 * shine) * lit
    o = np.argsort(pz * c - px * s, kind='stable')
    u = ((px * c + pz * s)[o] * k + big / 2).astype(int).clip(0, big - 1)
    j = (py[o] * k + big / 2 + 2 * SS).astype(int).clip(0, big - 1) * big + u
    col = np.zeros(big * big)
    cover = np.zeros(big * big)
    col[j] = v[o]
    cover[j] = 1
    box = lambda q: q.reshape(SIZE, SS, SIZE, SS).sum((1, 3))
    n = box(cover)
    return box(col) / np.maximum(n, 1), n / SS / SS > 0.45


frames = [frame(i) for i in range(N)]

# --- the mask's metal: its own colours, without stray specks, from dark to bright ---
menus = palette('8Gui/Menus.ppl')
used, n = np.unique(mask[mask > 0], return_counts=True)
metal = menus[used[n > n.sum() / 400]]
LUM = np.array([0.3, 0.59, 0.11])
lum = metal @ LUM
metal = metal[metal[:, 0] - metal[:, 1] < 12 + 0.3 * lum]
metal = metal[np.argsort(metal @ LUM)]
lum = metal @ LUM

# Every picture has a palette of its own; some worlds change theirs on the way, so a colour must suit both. A world's patch folder
# comes before its packed files, where the mask is the "please wait" pointer.
R = 'Resource/'
worlds = dict(
    barren=['Barren'],
    castled=['castle'],
    daventry=['Daventry'],
    deadcity=['Newdead'],
    gnome=['Gnome', 'Dwarf'],
    iceworld=['Ice', 'Icelord'],
    snowexit=['exit'],
    swamp=['swamp'],
    temple1=['temple01'],
    temple2=['temple02'],
    temple3=['temple03'],
    temple4=['temple04'],
)
assert set(worlds) == {d.lower() for d in os.listdir(game + 'data') if os.path.isdir(game + 'data/' + d)}
jobs = {
    'GAME/8Gui/Mskcur.pba': ['8Gui/Menus.ppl'],
    'GAME/8Gui/mskicng.pba': ['8Gui/Menus.ppl'],
    'GAME/8Gui/sl_mskcn.pba': [R + 'Saveload.ppl'],
} | {d + '/patch/mskicn.pba': [R + p + '.ppl' for p in ps] for d, ps in worlds.items()}
view = lambda p, f: np.where(f[..., None] > 0, p[f], (60, 60, 80))
show = [view(menus, mask)]
for name, pals in jobs.items():
    pals = [palette(p) for p in pals]
    far = np.max([np.abs(metal[:, None] - p[None, 10:246]).sum(-1) for p in pals], 0)
    ramp = far.argmin(1) + 10
    new = []  # 0 to 9 and 246 to 255 belong to Windows
    for q, (v, inside) in zip(at, frames):
        f = np.where(inside, ramp[np.abs((np.clip(v, 0, 1) ** 0.9 * lum[-1])[..., None] - lum).argmin(-1)], 0)
        full = np.pad(inside, 1)
        f[~inside & (full[:-2, 1:-1] | full[2:, 1:-1] | full[1:-1, :-2] | full[1:-1, 2:])] = ramp[0]  # the mask's dark outline
        b[q : q + W * SIZE] = np.pad(f, ((0, 0), (0, W - SIZE))).astype(np.uint8).tobytes()
        new.append(f)
    os.makedirs(os.path.dirname(out + name), exist_ok=True)
    open(out + name, 'wb').write(b)
    show += [view(p, np.stack(new)) for p in pals]
    print(f'{name}: colours off by {far.min(1).mean():.0f} on average, {far.min(1).max():.0f} at most (of 765)')
if len(sys.argv) > 3:
    im = Image.fromarray(np.concatenate([np.concatenate(list(s), 1) for s in show]).astype(np.uint8))
    im.resize((im.width * 2, im.height * 2), 0).save(sys.argv[3])
