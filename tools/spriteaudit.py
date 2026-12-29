#!/usr/bin/env python3
"""Sprite by sprite audit against a reference recording.

Both sides are recorded with the same frame count: the reference (snes9x
through its libretro core) has to be shifted by the lead measured beforehand,
so our frame f is compared with the reference frame f + lead.

Inputs per side:
  frames565.raw  256x224 RGB565 little endian, one frame after another
  oam.bin        544 bytes of OAM per frame (ours also carries 4 register
                 bytes: OBSEL, BGMODE, TM, OAMADDH)
  oam_ref.bin    reference side, 544 bytes of OAM per frame

For every visible OAM entry the tool cuts the same rectangle out of both
frames and classifies it:

  same       the two patches agree
  shifted    our patch matches the reference one at a small offset
  missing    our patch is flat (the sprite is simply not drawn)
  different  there is something there, but it is not the reference sprite

The point of doing it per sprite instead of per frame is that a frame error
of one or two points hides the sprite problem: a handful of pixels out of
57,344 barely moves the mean.
"""

import argparse
import struct
from collections import Counter, defaultdict

import numpy as np

SPRITE_SIZES = [
    (8, 8, 16, 16), (8, 8, 32, 32), (8, 8, 64, 64), (16, 16, 32, 32),
    (16, 16, 64, 64), (32, 32, 64, 64), (16, 32, 32, 64), (16, 32, 32, 64),
]

SAME_TOLERANCE = 8.0
FLAT_SPREAD = 3.0
MAX_SHIFT = 8


def load_frames(path, count):
    data = np.fromfile(path, dtype='<u2')
    frame = 256 * 224
    usable = min(len(data), count * frame) // frame
    rgb = np.empty((usable, 224, 256, 3), dtype=np.int16)
    planes = data[:usable * frame].reshape(usable, 224, 256)
    rgb[..., 0] = ((planes >> 11) & 0x1F) * 255 // 31
    rgb[..., 1] = ((planes >> 5) & 0x3F) * 255 // 63
    rgb[..., 2] = (planes & 0x1F) * 255 // 31
    return rgb


def load_oam(path, stride):
    data = np.frombuffer(open(path, 'rb').read(), dtype=np.uint8)
    usable = len(data) // stride
    return data[:usable * stride].reshape(usable, stride)


def sprites(frame_oam, objsel):
    """Yield (index, x, y, w, h, tile, attr, priority) for visible entries."""
    size_code = (objsel >> 5) & 7
    out = []
    for i in range(128):
        x, y, tile, attr = (int(v) for v in frame_oam[i * 4:i * 4 + 4])
        high = int(frame_oam[0x200 + (i >> 2)])
        shift = (i & 3) * 2
        x |= ((high >> shift) & 1) << 8
        big = (high >> (shift + 1)) & 1
        w = SPRITE_SIZES[size_code][2 if big else 0]
        h = SPRITE_SIZES[size_code][3 if big else 1]
        tile |= (attr & 1) << 8
        if y >= 224 or x >= 256:
            continue
        out.append((i, x, y, w, h, tile, attr, (attr >> 4) & 3))
    return out


def cut(frame, x, y, w, h):
    x0, y0 = max(0, x), max(0, y)
    x1, y1 = min(256, x + w), min(224, y + h)
    if x1 <= x0 or y1 <= y0:
        return None, x0, y0
    return frame[y0:y1, x0:x1], x0, y0


def classify(ours, ref, patch, x0, y0):
    diff = float(np.abs(patch - ref).mean())
    if diff <= SAME_TOLERANCE:
        return 'same', diff, (0, 0)
    best = (diff, 0, 0)
    h, w = ref.shape[0], ref.shape[1]
    for dy in range(-MAX_SHIFT, MAX_SHIFT + 1):
        for dx in range(-MAX_SHIFT, MAX_SHIFT + 1):
            if dx == 0 and dy == 0:
                continue
            sx, sy = x0 + dx, y0 + dy
            if sx < 0 or sy < 0 or sx + w > 256 or sy + h > 224:
                continue
            shifted = ours[sy:sy + h, sx:sx + w]
            if shifted.shape != ref.shape:
                continue
            d = float(np.abs(shifted - ref).mean())
            if d < best[0]:
                best = (d, dx, dy)
    if best[0] <= SAME_TOLERANCE:
        return 'shifted', best[0], (best[1], best[2])
    spread = float(patch.reshape(-1, patch.shape[2]).std(axis=0).max())
    if spread <= FLAT_SPREAD:
        return 'missing', diff, (0, 0)
    return 'different', diff, (0, 0)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('ours')
    ap.add_argument('ref')
    ap.add_argument('--lead', type=int, required=True,
                    help='reference frame = ours + lead (ours lead when negative)')
    ap.add_argument('--frames', type=int, default=0)
    ap.add_argument('--csv')
    args = ap.parse_args()

    frames = load_frames(args.ours + '/frames565.raw', args.frames or 10 ** 9)
    ref_frames = load_frames(args.ref + '/frames565.raw', args.frames or 10 ** 9)
    ours_oam = load_oam(args.ours + '/oam.bin', 0x220 + 4)
    ref_oam = load_oam(args.ref + '/oam.bin', 0x220)
    count = min(len(frames), len(ours_oam))
    if args.frames:
        count = min(count, args.frames)

    totals = Counter()
    shifts = Counter()
    missing_by = Counter()
    rows = []
    oam_mismatch = 0
    for f in range(count):
        r = f + args.lead
        if r < 0 or r >= len(ref_frames) or r >= len(ref_oam):
            continue
        reg = ours_oam[f][0x220:]
        objsel = int(reg[0])
        if not np.array_equal(ours_oam[f][:0x220], ref_oam[r]):
            oam_mismatch += 1
        for index, x, y, w, h, tile, attr, prio in sprites(ours_oam[f][:0x220], objsel):
            patch, x0, y0 = cut(frames[f], x, y, w, h)
            ref_patch, rx0, ry0 = cut(ref_frames[r], x, y, w, h)
            if patch is None or ref_patch is None or patch.shape != ref_patch.shape:
                continue
            if patch.size == 0:
                continue
            kind, diff, shift = classify(frames[f], ref_patch, patch, x0, y0)
            totals[kind] += 1
            if kind == 'shifted':
                shifts[shift] += 1
            if kind in ('missing', 'different'):
                missing_by[(w, h, prio, tile & 0xFF)] += 1
            rows.append((f, index, x, y, w, h, tile, attr, prio, kind,
                         round(diff, 2), shift[0], shift[1]))

    total = sum(totals.values())
    print('sprites inspected: %d over %d frames' % (total, count))
    for kind in ('same', 'shifted', 'missing', 'different'):
        n = totals[kind]
        print('  %-9s %6d  %5.1f%%' % (kind, n, 100.0 * n / max(1, total)))
    print('frames whose OAM differs from the reference: %d' % oam_mismatch)
    if shifts:
        print('shifts seen:', ', '.join('%+d,%+d x%d' % (dx, dy, n)
                                        for (dx, dy), n in shifts.most_common(6)))
    if missing_by:
        print('worst offenders (w,h,priority,tile low byte):')
        for key, n in missing_by.most_common(8):
            print('   %2dx%-2d prio %d tile $%02X  %d sprites' % (key + (n,)))
    if args.csv:
        with open(args.csv, 'w') as out:
            out.write('frame,index,x,y,w,h,tile,attr,priority,kind,diff,dx,dy\n')
            for row in rows:
                out.write(','.join(str(v) for v in row) + '\n')


if __name__ == '__main__':
    main()
