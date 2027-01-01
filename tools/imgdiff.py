#!/usr/bin/env python3
"""Frame-by-frame picture diff between our recording and the reference.

    tools/imgdiff.py <tag> [--top N] [--from A] [--to B] [--out DIR]

Reads /tmp/<tag>_our/frames565.raw and /tmp/<tag>_ref/frames565.raw (one 256x224
RGB565 frame each, written by tools/record.cpp and tools/refrec.cpp), reports the
frames that differ most and writes PNGs of the worst ones - ours, the reference
and the absolute difference side by side - so a cause can be seen instead of
guessed. Each reported frame also carries its best (dx, dy) shift: a picture that
is exact one row down is a row offset, not a drawing bug.
"""
import argparse
import os
import sys

import numpy as np
from PIL import Image

WIDTH, HEIGHT = 256, 224
FRAME_BYTES = WIDTH * HEIGHT * 2


def load(path, count):
    data = np.memmap(path, dtype=np.uint8, mode="r")
    frames = data[: count * FRAME_BYTES].reshape(count, HEIGHT, WIDTH, 2)
    v = frames[:, :, :, 0].astype(np.uint16) | (frames[:, :, :, 1].astype(np.uint16) << 8)
    r = ((v >> 11) & 0x1F) * 255 // 31
    g = ((v >> 5) & 0x3F) * 255 // 63
    b = (v & 0x1F) * 255 // 31
    return np.stack([r, g, b], axis=-1).astype(np.uint8)


def lag_error(ours, ref, frame, lag):
    other = frame + lag
    if other < 0 or other >= len(ref):
        return 1e9
    return float(np.abs(ours[frame].astype(np.int16) - ref[other].astype(np.int16)).mean())


def shift_error(ours, ref, dx, dy):
    a = ours[max(0, dy):HEIGHT + min(0, dy), max(0, dx):WIDTH + min(0, dx)].astype(np.int16)
    b = ref[max(0, -dy):HEIGHT + min(0, -dy), max(0, -dx):WIDTH + min(0, -dx)].astype(np.int16)
    return float(np.abs(a - b).mean())


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("tag")
    ap.add_argument("--top", type=int, default=6)
    ap.add_argument("--from", dest="first", type=int, default=0)
    ap.add_argument("--to", dest="last", type=int, default=0)
    ap.add_argument("--out", default="/tmp/imgdiff")
    ap.add_argument("--lag", action="store_true",
                    help="also report which lag explains each frame, so a picture "
                         "that is merely late is not mistaken for a drawing bug")
    args = ap.parse_args()

    our_path = "/tmp/%s_our/frames565.raw" % args.tag
    ref_path = "/tmp/%s_ref/frames565.raw" % args.tag
    count = min(os.path.getsize(our_path), os.path.getsize(ref_path)) // FRAME_BYTES
    ours = load(our_path, count)
    ref = load(ref_path, count)
    last = args.last or count
    os.makedirs(args.out, exist_ok=True)

    err = np.abs(ours[args.first:last].astype(np.int16)
                 - ref[args.first:last].astype(np.int16)).mean(axis=(1, 2, 3))
    order = np.argsort(err)[::-1]
    print("%d frames compared, mean %.2f, exact %d, above 1.00: %d"
          % (last - args.first, err.mean(), int((err == 0).sum()), int((err > 1).sum())))
    if args.lag:
        # A frame that matches some other frame exactly is a pacing difference,
        # not a rendering one: only frames that match nothing are ours to fix.
        unexplained = 0
        for frame in range(args.first, last):
            best = min(lag_error(ours, ref, frame, l) for l in range(-6, 7))
            if best > 0.5:
                unexplained += 1
        print("frames not explained by any lag in -6..+6: %d" % unexplained)

    shown = 0
    for idx in order:
        frame = args.first + int(idx)
        if err[idx] <= 0.5 or shown >= args.top:
            break
        best = min(((shift_error(ours[frame], ref[frame], dx, dy), dx, dy)
                    for dy in (-2, -1, 0, 1, 2) for dx in (-2, -1, 0, 1, 2)))
        lag = min(((lag_error(ours, ref, frame, l), l) for l in range(-4, 5)))
        print("frame %4d  error %7.2f   best shift (dx=%+d, dy=%+d) -> %.2f   "
              "best lag %+d -> %.2f"
              % (frame, err[idx], best[1], best[2], best[0], lag[1], lag[0]))
        pair = np.concatenate([ours[frame], ref[frame]], axis=1)
        diff = np.abs(ours[frame].astype(np.int16) - ref[frame].astype(np.int16)).astype(np.uint8)
        diff = np.repeat(diff.max(axis=2, keepdims=True), 3, axis=2)
        sheet = np.concatenate([pair, np.concatenate([diff, diff], axis=1)], axis=0)
        Image.fromarray(sheet).resize((sheet.shape[1] * 2, sheet.shape[0] * 2),
                                      Image.NEAREST).save(
            os.path.join(args.out, "%s_%04d.png" % (args.tag, frame)))
        shown += 1
    if shown:
        print("wrote %d sheets to %s (ours | reference on top, difference below)"
              % (shown, args.out))


if __name__ == "__main__":
    sys.exit(main())
