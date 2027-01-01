#!/usr/bin/env python3
"""Record the same scripted playthrough in this emulator and in snes9x and
compare the pictures checkpoint by checkpoint.

    tools/gameplay.py record --rom game.sfc --tag smw --game run --frames 28800 \
                             --stride 300
    tools/gameplay.py compare --tag smw --stride 300
    tools/gameplay.py montage --tag smw --stride 300 --at 3000 6000

Both recorders get the identical INPUT_SCRIPT, so a difference in the pictures
comes from the emulation, not from different button presses. FRAME_STRIDE keeps
every Nth frame, so an eight minute run is a few megabytes instead of gigabytes.
The play styles are the button patterns a player uses to get into gameplay and
then keep moving: platformers run and jump, RPGs walk and talk, menus confirm.
"""
import argparse
import json
import os
import subprocess

import numpy as np
from PIL import Image, ImageDraw

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WORK = os.environ.get("GP_DIR", "/workspace/work/gp")
BIN = os.environ.get("GP_BIN", "/workspace/work/bin")
CORE = os.environ.get("SNES9X_CORE", "/workspace/ref/snes9x/libretro/snes9x_libretro.so")
WIDTH, HEIGHT = 256, 224

B, Y, SEL, START = 0x8000, 0x4000, 0x2000, 0x1000
UP, DOWN, LEFT, RIGHT = 0x0800, 0x0400, 0x0200, 0x0100
A, X, L, R = 0x0080, 0x0040, 0x0020, 0x0010


def hold(start, end, mask, out):
    # INPUT_HOLD is 2 frames, so a press every other frame keeps the button down.
    for frame in range(start, end, 2):
        out.append((frame, mask))
    return out


def intro(end, out, start=300, step=60):
    for frame in range(start, end, step):
        out.append((frame, START))
    return out


def confirm(end, out, start, step=30):
    for frame in range(start, end, step):
        out.append((frame, A))
    return out


def play(end, out, start, style):
    frame = start
    while frame < end:
        if style == "run":  # platformer: run right, jump, run back
            hold(frame, frame + 100, RIGHT, out)
            hold(frame, frame + 120, B, out)
            hold(frame + 60, frame + 72, A, out)
            hold(frame + 120, frame + 220, LEFT, out)
            hold(frame + 120, frame + 240, B, out)
            hold(frame + 180, frame + 192, A, out)
            frame += 240
        elif style == "walk":  # RPG: walk around and talk
            hold(frame, frame + 90, RIGHT, out)
            hold(frame + 60, frame + 70, A, out)
            hold(frame + 120, frame + 210, DOWN, out)
            hold(frame + 180, frame + 190, A, out)
            frame += 240
        elif style == "menu":  # business sim: walk the menus
            hold(frame, frame + 6, DOWN, out)
            hold(frame + 20, frame + 26, A, out)
            hold(frame + 60, frame + 66, RIGHT, out)
            hold(frame + 80, frame + 86, A, out)
            frame += 120
        elif style == "board":  # shogi: move the cursor and confirm
            hold(frame, frame + 8, DOWN, out)
            hold(frame + 20, frame + 26, RIGHT, out)
            hold(frame + 40, frame + 46, A, out)
            hold(frame + 80, frame + 86, A, out)
            frame += 120
    return out


def build_script(style, end):
    out = []
    if style == "idle":  # hands off after the title: the game's own demo runs
        intro(1800, out, 300, 50)
        confirm(2000, out, 1800, 40)
    elif style == "run":
        intro(1500, out)
        confirm(2100, out, 1500)
    else:
        intro(1800, out, 300, 50)
        confirm(2400, out, 1800, 40)
    if style != "idle":
        play(end, out, 2400, style)
    merged = {}
    for frame, mask in out:
        merged[frame] = merged.get(frame, 0) | mask
    return ";".join("%d:%d" % (frame, mask) for frame, mask in sorted(merged.items()))


def build(name, sources, extra=()):
    out = os.path.join(BIN, name)
    os.makedirs(BIN, exist_ok=True)
    if not os.path.exists(out):
        subprocess.run(["g++", "-std=c++17", "-O2", *sources, "-o", out, *extra], check=True)
    return out


def run(rom, tag, frames, stride, script):
    os.makedirs(WORK, exist_ok=True)
    # An eight minute script is megabytes of presses, well past the argument
    # list limit, so it always travels as a file.
    script_path = os.path.join(WORK, tag + "-script.txt")
    with open(script_path, "w") as handle:
        handle.write(script)
    record = build("record", [os.path.join(ROOT, "tools", "record.cpp")], ["-I" + os.path.join(ROOT, "src")])
    refrec = build("refrec", [os.path.join(ROOT, "tools", "refrec.cpp")], ["-ldl"])
    for cmd in ([record, rom, os.path.join(WORK, tag + "-ours"), str(frames)],
                [refrec, CORE, rom, os.path.join(WORK, tag + "-ref"), str(frames)]):
        os.makedirs(cmd[-2], exist_ok=True)
        env = dict(os.environ, FRAMES_FROM="0", FRAMES_TO=str(frames),
                   FRAME_STRIDE=str(stride), INPUT_SCRIPT="@" + script_path,
                   INPUT_HOLD="2")
        subprocess.run(cmd, check=True, env=env, stdout=subprocess.DEVNULL)


def load(path):
    data = np.fromfile(path, dtype="<u2")
    count = data.size // (WIDTH * HEIGHT)
    return data[: count * WIDTH * HEIGHT].reshape(count, HEIGHT, WIDTH)


def to_rgb(frame565):
    v = frame565.astype(np.uint32)
    r = ((v >> 11) & 0x1F) * 255 // 31
    g = ((v >> 5) & 0x3F) * 255 // 63
    b = (v & 0x1F) * 255 // 31
    return np.stack([r, g, b], axis=-1).astype(np.uint8)


def best_lag(ours, ref, i, lag=4):
    best = (0, WIDTH * HEIGHT)
    for d in range(-lag, lag + 1):
        j = i + d
        if j < 0 or j >= len(ref):
            continue
        diff = int(np.count_nonzero(ours[i] != ref[j]))
        if diff < best[1]:
            best = (d, diff)
    return best


def compare(tag, stride, lag=4, quiet=False):
    ours = load(os.path.join(WORK, tag + "-ours", "frames565.raw"))
    ref = load(os.path.join(WORK, tag + "-ref", "frames565.raw"))
    rows = []
    for i in range(min(len(ours), len(ref))):
        d, diff = best_lag(ours, ref, i, lag)
        rows.append({"frame": i * stride, "lag": d, "percent": 100.0 * diff / (WIDTH * HEIGHT)})
        if not quiet:
            print("%-8s %6d  lag %+d  %6.2f%%" % (tag, i * stride, d, rows[-1]["percent"]))
    return rows


def montage(tag, stride, at, outdir):
    ours = load(os.path.join(WORK, tag + "-ours", "frames565.raw"))
    ref = load(os.path.join(WORK, tag + "-ref", "frames565.raw"))
    os.makedirs(outdir, exist_ok=True)
    paths = []
    for frame in at:
        i = frame // stride
        if i >= len(ours) or i >= len(ref):
            continue
        lag, _ = best_lag(ours, ref, i)
        j = min(len(ref) - 1, max(0, i + lag))
        a, b = to_rgb(ours[i]), to_rgb(ref[j])
        differ = np.any(a != b, axis=-1)
        canvas = Image.new("RGB", (WIDTH * 2 + 8, HEIGHT + 18), (0, 0, 0))
        canvas.paste(Image.fromarray(a), (0, 18))
        canvas.paste(Image.fromarray(b), (WIDTH + 8, 18))
        draw = ImageDraw.Draw(canvas)
        draw.text((2, 3), "SimpleNES frame %d" % frame, fill=(255, 255, 255))
        draw.text((WIDTH + 10, 3),
                  "snes9x %5.2f%% differ (lag %+d)" % (100.0 * differ.mean(), lag),
                  fill=(255, 255, 255))
        path = os.path.join(outdir, "frame_%06d.png" % frame)
        canvas.save(path)
        paths.append(path)
    return paths


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    rec = sub.add_parser("record")
    rec.add_argument("--rom", required=True)
    rec.add_argument("--tag", required=True)
    rec.add_argument("--game", default="walk", choices=["run", "walk", "menu", "board", "idle"])
    rec.add_argument("--frames", type=int, default=28800)
    rec.add_argument("--stride", type=int, default=300)
    rec.add_argument("--script", default=None, help="inline presses, or @file")
    cmp_ = sub.add_parser("compare")
    cmp_.add_argument("--tag", required=True)
    cmp_.add_argument("--stride", type=int, default=300)
    cmp_.add_argument("--json", default=None)
    mon = sub.add_parser("montage")
    mon.add_argument("--tag", required=True)
    mon.add_argument("--stride", type=int, default=300)
    mon.add_argument("--at", type=int, nargs="+", required=True)
    mon.add_argument("--out", default=None)
    args = ap.parse_args()

    if args.cmd == "record":
        script = args.script if args.script else build_script(args.game, args.frames)
        run(args.rom, args.tag, args.frames, args.stride, script)
    elif args.cmd == "compare":
        rows = compare(args.tag, args.stride)
        if args.json:
            with open(args.json, "w") as handle:
                json.dump(rows, handle)
    else:
        for path in montage(args.tag, args.stride, args.at, args.out or os.path.join(ROOT, "captures", args.tag)):
            print(path)


if __name__ == "__main__":
    main()
