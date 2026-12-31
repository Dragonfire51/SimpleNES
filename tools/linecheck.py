#!/usr/bin/env python3
"""Check the per-line timing of the frame loop against snes9x.

Builds the three ROMs from tools/mkline.py, records each on both cores and
compares every frame from the second one on. Frame 0 is skipped: snes9x's first
frame still holds its power-on state, so it never matches.

    python3 tools/linecheck.py [frames]

Needs the instrumented snes9x core, the same one tools/refrun.sh uses:

    SNES9X_CORE=/workspace/ref/snes9x/libretro/snes9x_libretro.so \
        python3 tools/linecheck.py

Exit code 0 means every frame matched; anything else prints the first differing
rows and fails.
"""
import os
import subprocess
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
VARIANTS = ('plain', 'hdma', 'irq')
WIDTH, HEIGHT = 256, 224


def build_rom(variant):
    path = '/tmp/linecheck_%s.sfc' % variant
    subprocess.run([sys.executable, os.path.join(HERE, 'mkline.py'), variant, path],
                   check=True, stdout=subprocess.DEVNULL)
    return path


def binary(name, command):
    path = '/tmp/' + name
    if not os.access(path, os.X_OK):
        subprocess.run(command, check=True, cwd=ROOT, stdout=subprocess.DEVNULL)
    return path


def record(rom, tag, frames):
    ours = binary('record', ['g++', '-std=c++17', '-O2', '-I', 'src',
                             'tools/record.cpp', '-o', '/tmp/record'])
    ref = binary('refrec', ['g++', '-std=c++17', '-O2', 'tools/refrec.cpp',
                            '-o', '/tmp/refrec', '-ldl'])
    core = os.environ.get('SNES9X_CORE', '/tmp/snes9x/libretro/snes9x_libretro.so')
    env = dict(os.environ, FRAMES_FROM='0', FRAMES_TO=str(frames))
    for which, command in (('our', [ours, rom, '/tmp/%s_our' % tag, str(frames)]),
                           ('ref', [ref, core, rom, '/tmp/%s_ref' % tag, str(frames)])):
        os.makedirs('/tmp/%s_%s' % (tag, which), exist_ok=True)
        subprocess.run(command, check=True, env=env, cwd=ROOT,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    def load(which):
        path = '/tmp/%s_%s/frames565.raw' % (tag, which)
        data = np.memmap(path, dtype=np.uint16, mode='r')
        return data.reshape(-1, HEIGHT, WIDTH).astype(np.int32)
    return load('our'), load('ref')


def lit_rows(frame):
    return [y for y in range(HEIGHT) if (frame[y] > 0).any()]


def main():
    frames = int(sys.argv[1]) if len(sys.argv) > 1 else 6
    failures = 0
    for variant in VARIANTS:
        rom = build_rom(variant)
        ours, ref = record(rom, 'linecheck_' + variant, frames)
        errors = [float(np.abs(ours[f] - ref[f]).mean()) for f in range(len(ours))]
        worst = max(errors[1:]) if len(errors) > 1 else 0.0
        status = 'ok' if worst == 0.0 else 'FAIL'
        print('%-5s frames %s  worst from frame 1: %.2f  %s'
              % (variant, ' '.join('%.2f' % e for e in errors), worst, status))
        if worst != 0.0:
            failures += 1
            for f in range(1, len(ours)):
                diff = np.abs(ours[f] - ref[f])
                rows = sorted({int(y) for y in np.nonzero(diff.any(axis=1))[0]})
                if rows:
                    print('  frame %d differs on rows %s (ours lit %s, ref lit %s)'
                          % (f, rows[:8], lit_rows(ours[f])[:8], lit_rows(ref[f])[:8]))
                    break
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
