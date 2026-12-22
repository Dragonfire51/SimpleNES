#!/usr/bin/env python3
"""Build src/snes.ico from the Super Famicom photo in assets/.

The photo is cut out of its white background and composited over a Frutiger Aero
backdrop: sky gradient, glow, glass swoosh, bubbles and a floor reflection.
Small icon sizes get a tighter crop so the console stays readable at 16 px.

Usage: python3 tools/make_icon.py [--preview out.png]
"""
import argparse
import math
import os
import random

import numpy as np
from PIL import Image, ImageChops, ImageDraw, ImageEnhance, ImageFilter

ASSET = os.path.join("assets", "super_famicom.jpg")
ICON = os.path.join("src", "snes.ico")
SIZES = (16, 24, 32, 48, 64, 128, 256)
CANVAS = 1024


def cut_out(path):
    """Remove the white studio background, keeping soft edges."""
    image = Image.open(path).convert("RGB")
    filled = image.copy()
    for seed in ((0, 0), (image.width - 1, 0), (0, image.height - 1),
                 (image.width - 1, image.height - 1)):
        ImageDraw.floodfill(filled, seed, (255, 0, 255), thresh=36)

    pixels = np.asarray(filled).astype(np.int16)
    background = (np.abs(pixels[:, :, 0] - 255) < 8) & (pixels[:, :, 1] < 8) & (pixels[:, :, 2] > 247)
    alpha = Image.fromarray(np.where(background, 0, 255).astype(np.uint8), "L")
    # Flood fill leaves a hard edge; blur it a little so the cut-out is not jagged.
    alpha = alpha.filter(ImageFilter.GaussianBlur(1.2))

    rgba = image.convert("RGBA")
    rgba.putalpha(alpha)
    bbox = rgba.getbbox()
    return rgba.crop(bbox)


def sky_gradient(size):
    top = np.array([18, 96, 178], dtype=np.float32)
    mid = np.array([126, 214, 246], dtype=np.float32)
    bottom = np.array([236, 252, 255], dtype=np.float32)
    ramp = np.zeros((size, size, 3), dtype=np.float32)
    for y in range(size):
        t = y / (size - 1)
        if t < 0.55:
            colour = top + (mid - top) * (t / 0.55)
        else:
            colour = mid + (bottom - mid) * ((t - 0.55) / 0.45)
        ramp[y, :, :] = colour
    return Image.fromarray(ramp.astype(np.uint8), "RGB")


def radial_glow(size, centre, radius, strength):
    glow = Image.new("L", (size, size), 0)
    draw = ImageDraw.Draw(glow)
    steps = 24
    for step in range(steps, 0, -1):
        r = radius * step / steps
        value = int(strength * (1 - step / steps) ** 1.6 * 255)
        draw.ellipse([centre[0] - r, centre[1] - r, centre[0] + r, centre[1] + r], fill=value)
    return glow.filter(ImageFilter.GaussianBlur(radius * 0.06))


def add_bubbles(base, rng):
    layer = Image.new("RGBA", base.size, (0, 0, 0, 0))
    draw = ImageDraw.Draw(layer)
    count = max(3, min(16, base.width // 24))
    for _ in range(count):
        radius = max(2, int(base.width * rng.uniform(0.02, 0.08)))
        x = rng.randint(radius, base.width - radius)
        y = rng.randint(0, int(base.height * 0.62))
        # Keep the middle clear: that is where the console sits.
        if abs(x - base.width / 2) < base.width * 0.24 and y > base.height * 0.18:
            continue
        box = [x - radius, y - radius, x + radius, y + radius]
        draw.ellipse(box, fill=(255, 255, 255, 26), outline=(255, 255, 255, 120),
                     width=max(1, radius // 8))
        draw.ellipse([x - radius * 0.45, y - radius * 0.62, x - radius * 0.1, y - radius * 0.28],
                     fill=(255, 255, 255, 170))
    return Image.alpha_composite(base, layer)


def glass_swoosh(size):
    layer = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    draw = ImageDraw.Draw(layer)
    draw.ellipse([-size * 0.45, -size * 0.72, size * 1.45, size * 0.34],
                 fill=(255, 255, 255, 46))
    draw.ellipse([-size * 0.30, -size * 0.66, size * 1.30, size * 0.20],
                 fill=(255, 255, 255, 40))
    return layer.filter(ImageFilter.GaussianBlur(size * 0.02))


def glass_band(size):
    """Diagonal glass highlight across the upper left, the classic Aero sheen."""
    layer = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    draw = ImageDraw.Draw(layer)
    draw.polygon([(-size * 0.1, size * 0.52), (size * 1.05, -size * 0.12),
                  (size * 1.05, size * 0.06), (size * 0.1, size * 0.66)],
                 fill=(255, 255, 255, 22))
    return layer.filter(ImageFilter.GaussianBlur(size * 0.012))


def floor_reflection(subject, scale, offset, size):
    flipped = subject.transpose(Image.FLIP_TOP_BOTTOM)
    fade = np.linspace(1.0, 0.0, flipped.height)[:, None] ** 1.5
    alpha = np.asarray(flipped.split()[3], dtype=np.float32) * fade * 0.11
    flipped.putalpha(Image.fromarray(alpha.astype(np.uint8), "L"))
    flipped = flipped.filter(ImageFilter.GaussianBlur(5))
    layer = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    layer.alpha_composite(flipped, (offset[0], offset[1] + int(subject.height * scale * 0.94)))
    return layer


def glossy_overlay(subject):
    """A translucent white sweep over the top of the subject, for the glass look."""
    width, height = subject.size
    pixels = np.zeros((height, width), dtype=np.uint8)
    rows = np.linspace(0, 1, height)[:, None]
    pixels[:] = (np.clip(1.0 - rows * 2.4, 0, 1) ** 0.9 * 16).astype(np.uint8)
    sheen = Image.fromarray(pixels, "L")
    white = Image.new("RGBA", (width, height), (255, 255, 255, 255))
    white.putalpha(ImageChops.multiply(sheen, subject.split()[3]))
    return Image.alpha_composite(subject, white)


def rim_light(subject, colour=(150, 230, 255)):
    """A soft glow just outside the silhouette, which separates it from the sky."""
    alpha = subject.split()[3]
    grown = alpha.filter(ImageFilter.MaxFilter(9)).filter(ImageFilter.GaussianBlur(6))
    ring = ImageChops.subtract(grown, alpha)
    glow = Image.new("RGBA", subject.size, colour + (255,))
    glow.putalpha(ring.point(lambda v: int(v * 0.55)))
    layer = Image.new("RGBA", subject.size, (0, 0, 0, 0))
    layer.alpha_composite(glow)
    layer.alpha_composite(subject)
    return layer


def compose(subject, size, scale, offset, rng, with_reflection=True):
    canvas = sky_gradient(size).convert("RGBA")

    glow = radial_glow(size, (size * 0.5, size * 0.42), size * 0.52, 0.85)
    canvas = Image.composite(Image.new("RGBA", (size, size), (255, 255, 255, 255)), canvas,
                             glow.point(lambda v: int(v * 0.55)))

    canvas = Image.alpha_composite(canvas, glass_swoosh(size))
    canvas = Image.alpha_composite(canvas, glass_band(size))
    canvas = add_bubbles(canvas, rng)

    scaled = subject.resize((max(1, int(subject.width * scale)),
                             max(1, int(subject.height * scale))), Image.LANCZOS)
    scaled = rim_light(glossy_overlay(scaled))

    if with_reflection:
        canvas = Image.alpha_composite(canvas, floor_reflection(scaled, 1.0, offset, size))

    shadow = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    blob = Image.new("L", scaled.size, 0)
    ImageDraw.Draw(blob).ellipse([scaled.width * 0.06, scaled.height * 0.72,
                                  scaled.width * 0.94, scaled.height * 1.02], fill=120)
    shadow.paste((6, 30, 60, 255), (offset[0], offset[1]), blob.filter(
        ImageFilter.GaussianBlur(scaled.height * 0.05)))
    canvas = Image.alpha_composite(canvas, shadow)

    canvas.alpha_composite(scaled, offset)

    vignette = Image.new("L", (size, size), 0)
    draw = ImageDraw.Draw(vignette)
    draw.ellipse([-size * 0.18, -size * 0.18, size * 1.18, size * 1.18], fill=255)
    vignette = vignette.filter(ImageFilter.GaussianBlur(size * 0.08))
    dark = Image.new("RGBA", (size, size), (4, 18, 42, 90))
    dark.putalpha(ImageChops.invert(vignette).point(lambda v: int(v * 0.32)))
    canvas = Image.alpha_composite(canvas, dark)

    rgb = ImageEnhance.Color(canvas.convert("RGB")).enhance(1.18)
    rgb = ImageEnhance.Contrast(rgb).enhance(1.06)
    return rgb.convert("RGBA")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--preview", default="")
    args = parser.parse_args()

    subject = cut_out(ASSET)
    print(f"cut-out: {subject.size}")

    # Full scene (console plus controller) for the large sizes.
    scene_scale = (CANVAS * 0.94) / subject.width
    scene_offset = (int((CANVAS - subject.width * scene_scale) / 2),
                    int(CANVAS * 0.52 - subject.height * scene_scale * 0.5))

    # Console only, for the sizes where the controller would turn into a blob.
    console_alpha = np.asarray(subject.split()[3])
    columns = np.where(console_alpha.sum(axis=0) > console_alpha.shape[0] * 3)[0]
    split = int(subject.width * 0.40)
    console_box = (split, 0, subject.width, subject.height)
    console = subject.crop(console_box)

    images = {}
    for size in SIZES:
        rng = random.Random(size)
        if size <= 48:
            scale = (size * 0.98) / console.width
            offset = (int((size - console.width * scale) / 2),
                      int((size - console.height * scale) / 2))
            frame = compose(console, size, scale, offset, rng, with_reflection=False)
        else:
            scale = (size * 1.04) / subject.width
            offset = (int((size - subject.width * scale) / 2),
                      int(size * 0.50 - subject.height * scale * 0.5))
            frame = compose(subject, size, scale, offset, rng)
        images[size] = frame.convert("RGB")

    if args.preview:
        images[256].save(args.preview)

    images[256].save(ICON, format="ICO",
                     sizes=[(s, s) for s in SIZES if s <= 256],
                     append_images=[images[s] for s in SIZES if s != 256])
    print(f"wrote {ICON}")


if __name__ == "__main__":
    main()
