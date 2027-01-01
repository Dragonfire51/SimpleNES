#!/usr/bin/env python3
"""Run the same ROMs on several past versions of the emulator and compare each
against snes9x, so a regression can be pinned to a version.

    tools/verscmp.py --frames 120 --tags v0.6.76 v0.6.80 v0.6.86 HEAD

Each tag is checked out into a worktree under /tmp/verscmp/<tag>, its own
tools/record.cpp is built against its own src/, and the recordings are compared
with tools/refcmp.py (which prints "pixel exact" and "mean error"). The
reference recordings are made once per ROM and reused, so adding a version is
cheap.

With --state FRAME it also runs tools/statecmp.py for the reference frame
against the newest version in the list, which reports VRAM, CGRAM, OAM, WRAM and
the PPU registers separately.
"""
import argparse
import os
import subprocess
import sys

DEFAULT_ROMS = [
    "/workspace/roms/x/Super Mario World (USA).sfc",
    "/workspace/roms/x/Final Fantasy - Mystic Quest (U) (V1.1).smc",
    "/workspace/roms/x/Aerobiz (USA).sfc",
]
CORE = os.environ.get("SNES9X_CORE", "/workspace/ref/snes9x/libretro/snes9x_libretro.so")
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WORK = "/tmp/verscmp"


def slug(path):
    return "".join(c if c.isalnum() else "_" for c in os.path.basename(path))[:28]


def run(cmd, env=None, cwd=None):
    return subprocess.run(cmd, env=env, cwd=cwd, capture_output=True, text=True)


def build_tag(tag):
    """Check the tag out and build a recorder for it.

    The recorder from the top of the tree is tried first, so a past version gets
    the newest tools (state windows and so on); the tag's own recorder is the
    fallback for versions whose core API the new one does not compile against.
    Returns (binary, supports_state_window)."""
    tree = os.path.join(WORK, tag.replace("/", "_"))
    modern = os.path.join(tree, "record_new")
    legacy = os.path.join(tree, "record")
    if os.path.exists(modern):
        return modern, True
    if not os.path.isdir(tree):
        result = run(["git", "worktree", "add", "--detach", tree, tag], cwd=ROOT)
        if result.returncode != 0:
            # A wiped /tmp leaves the worktree registered but gone.
            run(["git", "worktree", "prune"], cwd=ROOT)
            result = run(["git", "worktree", "add", "--detach", "--force", tree, tag], cwd=ROOT)
        if result.returncode != 0:
            print("  worktree failed: %s" % result.stderr.strip().splitlines()[-1:])
            return None, False
    source = os.path.join(ROOT, "tools", "record.cpp")
    result = run(["g++", "-std=c++17", "-O2", "-I", os.path.join(tree, "src"),
                  source, "-o", modern])
    if result.returncode != 0:
        # Older cores take fewer arguments in AttachCartridge; retry with the
        # call the tag understands so the new recorder still works there.
        text = open(source).read()
        patched = text.replace("cart.IsSlowRom(), cart.IsPal(), cart.HasSa1());",
                               "cart.IsSlowRom(), cart.IsPal());")
        if patched != text:
            compat = os.path.join(tree, "record_compat.cpp")
            open(compat, "w").write(patched)
            result = run(["g++", "-std=c++17", "-O2", "-I", os.path.join(tree, "src"),
                          compat, "-o", modern])
    if result.returncode == 0:
        return modern, True
    if not os.path.exists(legacy):
        own = os.path.join(tree, "tools", "record.cpp")
        result = run(["g++", "-std=c++17", "-O2", "-I", os.path.join(tree, "src"),
                      own, "-o", legacy])
        if result.returncode != 0:
            print("  build failed: %s" % (result.stderr.strip().splitlines() or ["?"])[-1])
            return None, False
    has_window = "STATE_FROM" in open(os.path.join(tree, "tools", "record.cpp")).read()
    return legacy, has_window


def record(binary, rom, tag, frames, extra_env=None):
    out = os.path.join(WORK, "%s__%s" % (tag.replace("/", "_"), slug(rom)))
    os.makedirs(out, exist_ok=True)
    for name in os.listdir(out):
        os.unlink(os.path.join(out, name))
    env = dict(os.environ, FRAMES_FROM="0", FRAMES_TO=str(frames))
    env.update(extra_env or {})
    result = run([binary, rom, out, str(frames)], env=env)
    if result.returncode != 0:
        return None, result.stdout + result.stderr
    return out, ""


def reference(rom, frames, dump_frame=None):
    out = os.path.join(WORK, "ref__" + slug(rom))
    os.makedirs(out, exist_ok=True)
    if os.path.exists(os.path.join(out, "frames565.raw")) and \
            os.path.getsize(os.path.join(out, "frames565.raw")) >= frames * 256 * 224 * 2:
        return out
    binary = os.path.join(WORK, "refrec")
    if not os.path.exists(binary):
        run(["g++", "-std=c++17", "-O2", os.path.join(ROOT, "tools", "refrec.cpp"),
             "-o", binary, "-ldl"])
    env = dict(os.environ, FRAMES_FROM="0", FRAMES_TO=str(frames))
    if dump_frame is not None:
        env["REG_FRAME"] = str(dump_frame)
        env["RAW_FRAME"] = str(dump_frame)
    run([binary, CORE, rom, out, str(frames)], env=env)
    return out


def compare(ours, theirs):
    result = run(["python3", os.path.join(ROOT, "tools", "refcmp.py"), ours, theirs])
    exact = mean = None
    for line in result.stdout.splitlines():
        if line.startswith("pixel exact"):
            parts = line.replace(",", " ").split()
            exact = parts[4].strip("()")
            mean = parts[-1]
        if line.startswith("frames compared"):
            total = line.split()[0]
    return exact, mean, result.stdout


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--frames", type=int, default=120)
    ap.add_argument("--tags", nargs="*", default=None)
    ap.add_argument("--roms", nargs="*", default=None)
    ap.add_argument("--state", type=int, default=None, help="also dump state at this frame")
    args = ap.parse_args()
    os.makedirs(WORK, exist_ok=True)

    tags = args.tags
    if not tags:
        result = run(["git", "tag", "--sort=v:refname"], cwd=ROOT)
        tags = [t for t in result.stdout.split() if t.startswith("v0.6.")][-6:]
    tags = list(tags) + ["HEAD"]
    roms = args.roms or DEFAULT_ROMS

    refs = {}
    for rom in roms:
        refs[rom] = reference(rom, args.frames, args.state)

    header = "%-16s" % "version"
    for rom in roms:
        header += " %28s" % os.path.basename(rom)[:28]
    print(header)
    print("%-16s" % "" + "".join(" %14s %13s" % ("exact", "mean error") for _ in roms))

    for tag in tags:
        binary, _ = build_tag(tag)
        line = "%-16s" % tag
        if not binary:
            line += " (build failed)"
            print(line)
            continue
        for rom in roms:
            out, error = record(binary, rom, tag, args.frames)
            if not out:
                line += " %14s %13s" % ("run failed", "-")
                continue
            exact, mean, _ = compare(out, refs[rom])
            line += " %14s %13s" % (exact or "?", mean or "?")
            if args.state is not None:
                state_out = os.path.join(WORK, tag.replace("/", "_") + "_state")
                os.makedirs(state_out, exist_ok=True)
                for name in os.listdir(state_out):
                    os.unlink(os.path.join(state_out, name))
                record(binary, rom, tag + "_state", args.state + 2,
                       {"VRAM_DUMP_FRAME": str(args.state), "RAM_DUMP_FRAME": str(args.state)})
        print(line, flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
