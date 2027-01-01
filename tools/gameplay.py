#!/usr/bin/env python3
"""Record the same scripted playthrough in this emulator and in snes9x and
compare the pictures checkpoint by checkpoint.

    tools/gameplay.py record --rom game.sfc --tag smw --game run --frames 28800 \
                             --stride 300
    tools/gameplay.py compare --tag smw --stride 300
    tools/gameplay.py montage --tag smw --stride 300 --at 3000 6000
    tools/gameplay.py state --rom game.sfc --tag smw --frame 6000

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


def clusters(indices, gap=16, limit=6):
    """Group differing byte offsets into ranges so a 12 KiB block reads as one
    line instead of twelve thousand."""
    if not len(indices):
        return []
    runs, start, prev = [], indices[0], indices[0]
    for i in indices[1:]:
        if i - prev > gap:
            runs.append((start, prev))
            start = i
        prev = i
    runs.append((start, prev))
    runs.sort(key=lambda r: r[1] - r[0], reverse=True)
    return runs[:limit]


def state(rom, tag, frame, game, out, script=None):
    """Dump the whole machine state at one frame from both cores and diff it.

    The picture says *that* two emulators disagree; this says *what* disagrees,
    which is the part that points at a cause. VRAM, WRAM, CGRAM, OAM and the
    $2100-$213F register file are compared separately, and the WRAM differences
    are grouped so a decompressed block shows up as one range.
    """
    script = script or build_script(game, frame + 1)
    os.makedirs(WORK, exist_ok=True)
    script_path = os.path.join(WORK, tag + "-state-script.txt")
    with open(script_path, "w") as handle:
        handle.write(script)
    record = build("record", [os.path.join(ROOT, "tools", "record.cpp")], ["-I" + os.path.join(ROOT, "src")])
    refrec = build("refrec", [os.path.join(ROOT, "tools", "refrec.cpp")], ["-ldl"])
    ours = os.path.join(out, "our")
    theirs = os.path.join(out, "ref")
    for path in (ours, theirs):
        os.makedirs(path, exist_ok=True)
    common = dict(os.environ, FRAMES_FROM="0", FRAMES_TO=str(frame + 1),
                  FRAME_STRIDE=str(max(frame, 1)), INPUT_SCRIPT="@" + script_path, INPUT_HOLD="2")
    subprocess.run([record, rom, ours, str(frame + 1)], check=True,
                   env=dict(common, RAM_DUMP_FRAME=str(frame), VRAM_DUMP_FRAME=str(frame)),
                   stdout=subprocess.DEVNULL)
    subprocess.run([refrec, CORE, rom, theirs, str(frame + 1)], check=True,
                   env=dict(common, REG_FRAME=str(frame)), stdout=subprocess.DEVNULL)

    def read(path):
        return np.fromfile(path, dtype=np.uint8) if os.path.exists(path) else None

    report = [f"state frame {frame} ({tag})"]
    for name, our_bytes, ref_bytes in (
            ("vram", read(f"{ours}/vram.bin"), read(f"{theirs}/vram.bin")),
            ("wram", read(f"{ours}/ram.bin"), read(f"{theirs}/ram.bin"))):
        if our_bytes is None or ref_bytes is None:
            report.append(f"  {name:<6} missing dump")
            continue
        diff = np.nonzero(our_bytes != ref_bytes)[0]
        line = f"  {name:<6} {diff.size} of {our_bytes.size} bytes differ"
        if diff.size:
            line += ": " + ", ".join(f"${a:05X}-${b:05X} ({b - a + 1})" for a, b in clusters(diff))
        report.append(line)

    # CGRAM travels as one 512 byte record per frame on our side and as a single
    # snapshot on the reference's, so only the last record is comparable.
    our_cg = read(f"{ours}/cgram.bin")
    ref_cg = read(f"{theirs}/cgram.bin")
    if our_cg is not None and ref_cg is not None and our_cg.size >= 512 and ref_cg.size == 512:
        ours_last = our_cg[-512:].reshape(256, 2)
        refs = ref_cg.reshape(256, 2)
        bad = np.nonzero((ours_last != refs).any(axis=1))[0]
        line = f"  cgram  {bad.size} of 256 entries differ"
        if bad.size:
            line += ": " + ", ".join(f"{a}-{b}" for a, b in clusters(bad, gap=2))
        report.append(line)

    # One 548 byte OAM record per frame on our side (544 bytes of OAM plus four
    # sprite registers), a single 544 byte dump on the reference's.
    our_oam = read(f"{ours}/oam.bin")
    ref_oam = read(f"{theirs}/oam.bin")
    if our_oam is not None and ref_oam is not None and our_oam.size >= 548:
        ours_last = our_oam[-548:-4]
        if ref_oam.size >= 544:
            bad = np.nonzero(ours_last != ref_oam[:544])[0]
            report.append(f"  oam    {bad.size} of 544 bytes differ")

    our_regs = read(f"{ours}/ppu.bin")
    fill = read(f"{theirs}/fillram.bin")
    if our_regs is not None and fill is not None and fill.size >= 0x2140:
        # snes9x does not mirror $2123-$2125 into FillRAM, so those three would
        # always read back as zero; the rest of this set only ever holds the last
        # value written, so it says where the cores stopped, not what they drew.
        skip = {0x23, 0x24, 0x25}
        last = {0x04, 0x05, 0x16, 0x17, 0x18, 0x19, 0x20, 0x39, 0x3A}
        for label, group in (("regs", [i for i in range(0x40) if i not in skip | last]),
                             ("last", sorted(last))):
            bad = [i for i in group if our_regs[i] != fill[0x2100 + i]]
            line = f"  {label:<6} {len(bad)} of {len(group)} differ"
            if bad:
                line += ": " + ", ".join(f"${0x2100 + i:04X} {our_regs[i]:02X}/{fill[0x2100 + i]:02X}" for i in bad[:8])
            report.append(line)
    print("\n".join(report))
    return report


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
    st = sub.add_parser("state")
    st.add_argument("--rom", required=True)
    st.add_argument("--tag", required=True)
    st.add_argument("--frame", type=int, required=True)
    st.add_argument("--game", default="idle", choices=["run", "walk", "menu", "board", "idle"])
    st.add_argument("--out", default=None)
    st.add_argument("--script", default=None, help="inline presses, or @file")
    args = ap.parse_args()

    if args.cmd == "record":
        script = args.script if args.script else build_script(args.game, args.frames)
        run(args.rom, args.tag, args.frames, args.stride, script)
    elif args.cmd == "compare":
        rows = compare(args.tag, args.stride)
        if args.json:
            with open(args.json, "w") as handle:
                json.dump(rows, handle)
    elif args.cmd == "montage":
        for path in montage(args.tag, args.stride, args.at, args.out or os.path.join(ROOT, "captures", args.tag)):
            print(path)
    else:
        state(args.rom, args.tag, args.frame, args.game,
              args.out or os.path.join(WORK, "state", f"{args.tag}-{args.frame}"), args.script)


if __name__ == "__main__":
    main()
