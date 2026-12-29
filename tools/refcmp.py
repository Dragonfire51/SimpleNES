#!/usr/bin/env python3
"""Compare a recording of this core against one from snes9x, frame by frame.

    tools/refcmp.py <ours_dir> <ref_dir> [--lag N] [--threshold T]

Both directories come from tools/record.cpp and tools/refrec.cpp and hold
frames565.raw, one 256x224 RGB565 frame per emulated frame. The report is the
mean absolute difference per frame, in 0-255 units, the best matching frame
offset for each frame (a lead or lag of the reference), and the frames that are
still wrong, so a change can be measured instead of eyeballed. Frames are read
through a memory map, so a ten minute recording does not have to fit in RAM.
"""
import argparse
import os
import sys

import numpy as np

WIDTH, HEIGHT = 256, 224


def load(directory):
    path = os.path.join(directory, 'frames565.raw')
    count = os.path.getsize(path) // (WIDTH * HEIGHT * 2)
    return np.memmap(path, dtype=np.uint16, mode='r', shape=(count, HEIGHT, WIDTH))


def expand(frame):
    r = (frame >> 11) & 0x1F
    g = (frame >> 5) & 0x3F
    b = frame & 0x1F
    # Expand the same way the frontends do, so both sides are compared in 8 bits.
    return np.stack([(r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)],
                    axis=-1).astype(np.int16)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('ours')
    parser.add_argument('ref')
    parser.add_argument('--lag', type=int, default=3,
                        help='frames of lead/lag to search for the frames that are wrong')
    parser.add_argument('--threshold', type=float, default=1.0,
                        help='mean difference above which a frame counts as wrong')
    parser.add_argument('--worst', type=int, default=10)
    args = parser.parse_args()

    ours = load(args.ours)
    ref = load(args.ref)
    count = min(len(ours), len(ref))
    if count == 0:
        print('no frames to compare')
        return 1

    rows = []
    for f in range(count):
        mine = expand(ours[f])
        error = float(np.abs(mine - expand(ref[f])).mean())
        best, bestError = 0, error
        # The lag search costs one full frame comparison per lag, so it only
        # runs on the frames that are already known to be wrong.
        if error > args.threshold:
            for lag in range(-args.lag, args.lag + 1):
                g = f + lag
                if lag and 0 <= g < len(ref):
                    e = float(np.abs(mine - expand(ref[g])).mean())
                    if e < bestError:
                        best, bestError = lag, e
        rows.append((f, error, best, bestError))

    exact = sum(1 for r in rows if r[1] == 0.0)
    wrong = [r for r in rows if r[1] > args.threshold]
    print('%d frames compared (%d ours, %d reference)' % (count, len(ours), len(ref)))
    print('pixel exact: %d (%.1f%%)   mean error: %.2f   worst: %.2f'
          % (exact, 100.0 * exact / count, float(np.mean([r[1] for r in rows])),
             max(r[1] for r in rows)))
    print('frames above %.2f: %d' % (args.threshold, len(wrong)))
    if wrong:
        print('worst frames:')
        for r in sorted(rows, key=lambda r: -r[1])[:args.worst]:
            print('  frame %4d  error %6.2f   best lag %+d (%.2f)' % r)
    print('mean error per 50 frames:')
    for start in range(0, count, 50):
        chunk = [r[1] for r in rows[start:start + 50]]
        print('  %4d-%4d  %6.2f' % (start, start + len(chunk) - 1, float(np.mean(chunk))))
    return 1 if wrong else 0


if __name__ == '__main__':
    sys.exit(main())
