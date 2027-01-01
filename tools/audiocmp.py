#!/usr/bin/env python3
"""Compare the sound of the two recordings, sample by sample.

    tools/audiocmp.py <tag> [--window 0.25]

Both recorders write audio.raw (interleaved 16-bit stereo) and a marks.txt with
the running sample count at the end of every frame, so this reports three
things that fail apart:

* the sample rate per frame - the APU clock. A mismatch here shifts the sound
  against the picture over time even when the DSP itself is right.
* the best alignment between the two waveforms, searched over +-4096 samples.
* the residual after aligning: RMS of (ours - ref) against the RMS of the
  reference, in dB, and the same number per block of frames. A single bad DSP
  voice shows up as one block that is loud where the others are silent.
"""
import argparse
import os
import sys

import numpy as np


def load(directory):
    audio = np.fromfile(os.path.join(directory, "audio.raw"), dtype="<i2").astype(np.float64)
    audio = audio.reshape(-1, 2)
    marks = []
    path = os.path.join(directory, "marks.txt")
    if os.path.exists(path):
        with open(path) as handle:
            for line in handle:
                first = line.split()[0] if line.split() else ""
                if first.isdigit():
                    marks.append(int(first))
    return audio, marks


def rate_per_frame(marks, samples):
    """ours counts samples, snes9x only numbers its frames; derive the rate from
    whichever the marks file happens to hold."""
    if len(marks) < 2:
        return None
    span = marks[-1] - marks[0]
    if span > 3 * len(marks):          # running sample count
        return span / (len(marks) - 1)
    return samples / marks[-1] if marks[-1] else None


def best_offset(ours, ref, limit=4096):
    """Offset of ours against ref that minimises the difference."""
    length = min(len(ours), len(ref), 1 << 18)
    a = ours[:length].mean(axis=1)
    b = ref[:length].mean(axis=1)
    scores = []
    for offset in range(-limit, limit + 1, 8):
        if offset >= 0:
            x, y = a[offset:], b[:length - offset]
        else:
            x, y = a[:length + offset], b[-offset:]
        n = min(len(x), len(y))
        if n < 1024:
            continue
        scores.append((float(np.mean((x[:n] - y[:n]) ** 2)), offset))
    if not scores:
        return 0
    _, rough = min(scores)
    fine = []
    for offset in range(rough - 8, rough + 9):
        if offset >= 0:
            x, y = a[offset:], b[:length - offset]
        else:
            x, y = a[:length + offset], b[-offset:]
        n = min(len(x), len(y))
        if n < 1024:
            continue
        fine.append((float(np.mean((x[:n] - y[:n]) ** 2)), offset))
    return min(fine)[1] if fine else rough


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("tag")
    ap.add_argument("--blocks", type=int, default=8)
    args = ap.parse_args()
    ours, our_marks = load("/tmp/%s_our" % args.tag)
    ref, ref_marks = load("/tmp/%s_ref" % args.tag)

    our_rate = rate_per_frame(our_marks, len(ours))
    ref_rate = rate_per_frame(ref_marks, len(ref))
    print("samples: ours %d, reference %d" % (len(ours), len(ref)))
    if our_rate and ref_rate:
        print("rate:    ours %.3f samples/frame, reference %.3f (%.4f%% apart)"
              % (our_rate, ref_rate, 100.0 * (our_rate - ref_rate) / ref_rate))

    offset = best_offset(ours, ref)
    if offset >= 0:
        a, b = ours[offset:], ref
    else:
        a, b = ours, ref[-offset:]
    n = min(len(a), len(b))
    a, b = a[:n], b[:n]
    print("offset:  ours is %+d samples from the reference" % offset)
    if n == 0:
        return 1
    residual = np.mean((a - b) ** 2) ** 0.5
    level = np.mean(b ** 2) ** 0.5
    if level > 0:
        print("residual: %.1f dB below the reference level (rms %.1f vs %.1f)"
              % (20.0 * np.log10(max(level / max(residual, 1e-9), 1e-9)), residual, level))
    else:
        print("residual: both silent")
    print("per block: best local offset and the residual at it, so a drift in")
    print("the APU clock (offset moving) is told apart from wrong samples")
    block = 533 * 20
    previous = offset
    drifted = 0
    for start in range(0, max(1, n - block), block):
        block_a = a[start:start + block]
        block_b = b[start:start + block]
        scores = []
        for candidate in range(previous - 120, previous + 121):
            if candidate >= 0:
                x, y = ours[candidate:], ref
            else:
                x, y = ours, ref[-candidate:]
            skip = start
            seg_x = x[skip:skip + block]
            seg_y = y[skip:skip + block]
            m = min(len(seg_x), len(seg_y))
            if m < 512:
                continue
            scores.append((float(np.mean((seg_x[:m] - seg_y[:m]) ** 2)), candidate))
        if not scores:
            break
        _, best = min(scores)
        if best >= 0:
            x, y = ours[best:], ref
        else:
            x, y = ours, ref[-best:]
        seg_x, seg_y = x[start:start + block], y[start:start + block]
        m = min(len(seg_x), len(seg_y))
        seg_x, seg_y = seg_x[:m], seg_y[:m]
        level = float(np.mean(seg_y ** 2)) ** 0.5
        diff = float(np.mean((seg_x - seg_y) ** 2)) ** 0.5
        if level < 1.0 and diff < 1.0:
            continue
        ratio = 20.0 * np.log10(max(level / max(diff, 1e-9), 1e-9))
        if best != previous:
            drifted += 1
        print("  frames %4d-%4d  ref %7.1f  diff %7.1f  %+6.1f dB  offset %+5d"
              % (start // 533, (start + block) // 533, level, diff, ratio, best))
        previous = best
    print("blocks where the offset moved: %d" % drifted)
    return 0


if __name__ == "__main__":
    sys.exit(main())
