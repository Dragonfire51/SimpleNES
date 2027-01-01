#!/usr/bin/env python3
"""Dump a run of frames from both recordings as one montage.

    tools/framepng.py <tag> <first> <last> <step> [--out FILE]

Rows are ours then the reference; columns are the frames. Same 256x224 RGB565
layout as tools/imgdiff.py, so both tools see the same pixels.
"""
import argparse

import numpy as np
from PIL import Image

WIDTH, HEIGHT = 256, 224
FRAME_BYTES = WIDTH * HEIGHT * 2


def load(path, count):
    data = np.memmap(path, dtype=np.uint8, mode="r")
    count = min(count, len(data) // FRAME_BYTES)
    frames = data[: count * FRAME_BYTES].reshape(count, HEIGHT, WIDTH, 2)
    v = frames[:, :, :, 0].astype(np.uint16) | (frames[:, :, :, 1].astype(np.uint16) << 8)
    r = ((v >> 11) & 0x1F) * 255 // 31
    g = ((v >> 5) & 0x3F) * 255 // 63
    b = (v & 0x1F) * 255 // 31
    return np.stack([r, g, b], axis=-1).astype(np.uint8)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("tag")
    ap.add_argument("first", type=int)
    ap.add_argument("last", type=int)
    ap.add_argument("step", type=int, nargs="?", default=1)
    ap.add_argument("--out", default="")
    args = ap.parse_args()

    ours = load("/tmp/%s_our/frames565.raw" % args.tag, args.last + 1)
    ref = load("/tmp/%s_ref/frames565.raw" % args.tag, args.last + 1)
    picks = list(range(args.first, args.last + 1, args.step))
    top = np.concatenate([ours[f] for f in picks], axis=1)
    bottom = np.concatenate([ref[f] for f in picks], axis=1)
    sheet = np.concatenate([top, bottom], axis=0)
    out = args.out or "/tmp/%s_frames_%04d_%04d.png" % (args.tag, args.first, args.last)
    Image.fromarray(sheet).save(out)
    print("%s: %s on top, reference below, frames %s" % (out, args.tag, picks))


if __name__ == "__main__":
    main()
