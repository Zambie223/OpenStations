"""Draws the Open Stations mod icon (original artwork, no game assets) into Resources/Icon128.png.

  python Tools/make_icons.py

Design: a top-down track (two rails and sleepers) between two platform slabs, with an orange gantry arch whose end
stop closes it off: the mod's two headline features.
"""
import os

from PIL import Image, ImageDraw

MOD_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SCALE = 8  # draw large, downsample for clean edges
SIZE = 128

BACKGROUND = (28, 33, 40, 255)
SLAB = (92, 104, 118, 255)
SLAB_EDGE = (150, 162, 176, 255)
RAIL = (205, 210, 216, 255)
SLEEPER = (70, 58, 48, 255)
ORANGE = (250, 149, 73, 255)


def draw(size):
    s = size / 128.0
    image = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    d = ImageDraw.Draw(image)
    d.rounded_rectangle([0, 0, size - 1, size - 1], radius=int(22 * s), fill=BACKGROUND)
    # platform slabs on both sides of the track (track runs top to bottom)
    for x0, x1 in ((14, 44), (84, 114)):
        d.rectangle([x0 * s, 16 * s, x1 * s, 112 * s], fill=SLAB)
    d.rectangle([44 * s - 2 * s, 16 * s, 44 * s, 112 * s], fill=SLAB_EDGE)
    d.rectangle([84 * s, 16 * s, 84 * s + 2 * s, 112 * s], fill=SLAB_EDGE)
    # sleepers and rails
    for y in range(20, 112, 9):
        d.rectangle([50 * s, y * s, 78 * s, (y + 4) * s], fill=SLEEPER)
    for x in (55, 71):
        d.rectangle([x * s, 16 * s, (x + 3) * s, 112 * s], fill=RAIL)
    # gantry: two beams across the track, joined by the end stop on the top side
    for y in (30, 58):
        d.rectangle([10 * s, y * s, 118 * s, (y + 7) * s], fill=ORANGE)
    d.rectangle([10 * s, 30 * s, 17 * s, 65 * s], fill=ORANGE)
    d.rectangle([111 * s, 30 * s, 118 * s, 65 * s], fill=ORANGE)
    return image


def main():
    out_dir = os.path.join(MOD_DIR, "Resources")
    os.makedirs(out_dir, exist_ok=True)
    big = draw(SIZE * SCALE)
    icon = big.resize((SIZE, SIZE), Image.LANCZOS)
    path = os.path.join(out_dir, "Icon128.png")
    icon.save(path)
    print(f"wrote {path}")


if __name__ == "__main__":
    main()
