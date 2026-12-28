#!/usr/bin/env python3
"""Compare two headless recordings made by tools/record (ours) and by the same
idea driven through snes9x's libretro core.

    compare.py <ours-dir> <ref-dir> [--frames N]

Prints the frame lag between the two picture timelines, the mean pixel error at
that lag, and how well the audio envelopes line up. Both sides must have been
recorded with the same ROM, the same scripted input and the same frame count.
"""
import sys
import numpy as np

W, H = 128, 112


def half(path):
    a = np.fromfile(path, dtype=np.uint8)
    return a.reshape(-1, H, W, 3).astype(np.int16).reshape(-1, H * W * 3)


def audio(d):
    pcm = np.fromfile(d + "/audio.raw", dtype=np.int16).astype(np.float32).reshape(-1, 2)
    marks = np.array([int(x) for x in open(d + "/audio_marks.txt")], dtype=np.int64)
    env, prev = [], 0
    for m in marks:
        seg = pcm[prev:m]
        env.append(np.sqrt((seg ** 2).mean()) if len(seg) else 0.0)
        prev = m
    return pcm, np.array(env)


def main(argv):
    ours, ref = argv[1], argv[2]
    a, b = half(ours + "/half.raw"), half(ref + "/half.raw")
    best = min(((float(np.abs(a[max(0, k):len(a) + min(0, k)] -
                          b[max(0, -k):len(b) + min(0, -k)][:min(len(a), len(b)) - abs(k)]).mean()), k)
                for k in range(0, 40)), key=lambda x: x[0])
    print("video: ours leads ref by %d frames, mean |diff| %.2f of 255" % (best[1], best[0]))
    pa, ea = audio(ours)
    pb, eb = audio(ref)
    n = min(len(ea), len(eb))
    corr = [(-9e9, 0)]
    for lag in range(-20, 21):
        x = ea[max(0, lag):n + min(0, lag)]
        y = eb[max(0, -lag):n + min(0, -lag)]
        m = min(len(x), len(y))
        if m < 30 or x[:m].std() < 1 or y[:m].std() < 1:
            continue
        corr.append((float(np.corrcoef(x[:m], y[:m])[0, 1]), lag))
    c, lag = max(corr)
    print("audio: %d vs %d samples, envelope corr %.4f at lag %+d frames, rms %.1f vs %.1f"
          % (len(pa), len(pb), c, lag, ea.mean(), eb.mean()))


if __name__ == "__main__":
    main(sys.argv)
