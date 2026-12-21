"""Makes the Open Stations mod icon, Resources/Icon128.png: an over-track and an under-track base side by side (the
8 m track pitch) on a dark rounded tile.

  python Tools/make_icons.py                       (from the kept renders in Tools/icons/mod)
  python Tools/make_icons.py --from <dir>          (first takes the renders from a dev icons run's pictures)
  python Tools/make_icons.py --view y145p40        (another of the run's views: y35p25 y35p40 y145p25 y145p40)

The renders come from the dev icons run (-OpenStationsDevIcons, Tools/tests/icons_test.ps1): Mod_Pair (both bases and
their tracks) and Mod_PairUnder (the under-track base alone, framed with the pair's camera). The under-track base's pit
walls are a black material, so where Mod_PairUnder covers the picture its darks are lifted until it is as bright on
average as the over-track base; nothing stands in front of the under-track base in these views, so the mask is exact.
Needs Pillow.
"""
import argparse
import os
import shutil

from PIL import Image, ImageDraw

TOOLS = os.path.dirname(os.path.abspath(__file__))
MOD_DIR = os.path.dirname(TOOLS)
RENDERS = os.path.join(TOOLS, "icons", "mod")
SIZE = 128
SCALE = 8  # the tile is drawn large and scaled down for clean corners
BACKGROUND = (28, 33, 40, 255)
MARGIN = 6  # around the pair inside the tile, at 128 px
LIFT = 1.4  # the under-track base's target mean, as a share of the over-track base's


def take_renders(source, view):
    os.makedirs(RENDERS, exist_ok=True)
    for name in ("Mod_Pair", "Mod_PairUnder"):
        path = os.path.join(source, f"Icon_{name}_{view}.png")
        if not os.path.isfile(path):
            raise SystemExit(f"no {path}")
        shutil.copyfile(path, os.path.join(RENDERS, f"{name}.png"))
    print(f"took the {view} renders from {source}")


def linear(value):
    value /= 255.0
    return value / 12.92 if value <= 0.04045 else ((value + 0.055) / 1.055) ** 2.4


LINEAR = [linear(v) for v in range(256)]


def mean_luminance(data, weights):
    """Mean linear luminance of RGBA bytes, weighted per pixel."""
    total = weight = 0.0
    for i, w in enumerate(weights):
        if w > 0.0:
            r, g, b = data[4 * i], data[4 * i + 1], data[4 * i + 2]
            total += w * (0.2126 * LINEAR[r] + 0.7152 * LINEAR[g] + 0.0722 * LINEAR[b])
            weight += w
    return total / weight if weight else 0.0


def lifted(data, mask, gamma):
    """The colour channels raised to 1/gamma, blended in by the mask's coverage (alpha untouched)."""
    table = [255 * (v / 255.0) ** (1.0 / gamma) for v in range(256)]
    out = bytearray(data)
    for i, m in enumerate(mask):
        if m > 0.0:
            for c in range(3):
                v = data[4 * i + c]
                out[4 * i + c] = round(v + (table[v] - v) * m)
    return bytes(out)


def brighten_under(pair, under, lift=1.0):
    data = pair.tobytes()
    alpha = pair.getchannel("A").tobytes()
    mask = [a / 255.0 for a in under.getchannel("A").tobytes()]
    over = [1.0 if a >= 128 and m < 0.5 else 0.0 for a, m in zip(alpha, mask)]
    target = mean_luminance(data, over) * lift
    before = mean_luminance(data, mask)
    if before >= target:
        return pair, 1.0, before, target
    low, high = 1.0, 4.0
    for _ in range(16):
        mid = (low + high) / 2
        if mean_luminance(lifted(data, mask, mid), mask) < target:
            low = mid
        else:
            high = mid
    return Image.frombytes("RGBA", pair.size, lifted(data, mask, high)), high, before, target


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--from", dest="source", help="a dev icons run's picture folder to take the renders from")
    parser.add_argument("--view", default="y35p40", help="the run's view to take with --from (default y35p40)")
    parser.add_argument("--lift", type=float, default=LIFT, help=f"the under-track base's target brightness as a share of the over-track base's (default {LIFT})")
    args = parser.parse_args()
    if args.source:
        take_renders(args.source, args.view)
    pair = Image.open(os.path.join(RENDERS, "Mod_Pair.png")).convert("RGBA")
    under = Image.open(os.path.join(RENDERS, "Mod_PairUnder.png")).convert("RGBA")
    if pair.size != under.size:
        raise SystemExit(f"Mod_Pair is {pair.size}, Mod_PairUnder {under.size}: not from the same run")
    pair, gamma, before, target = brighten_under(pair, under, args.lift)
    print(f"under-track base: darks lifted (gamma {gamma:.2f}, mean {before:.3f} -> {target:.3f}, {args.lift:.2f} x the over-track base's)")
    box = pair.getchannel("A").point(lambda a: 255 if a >= 16 else 0).getbbox()
    if not box:
        raise SystemExit("Mod_Pair.png is empty")
    art = pair.crop(box)

    big = SIZE * SCALE
    tile = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    ImageDraw.Draw(tile).rounded_rectangle([0, 0, big - 1, big - 1], radius=22 * SCALE, fill=BACKGROUND)
    tile = tile.resize((SIZE, SIZE), Image.LANCZOS)
    room = SIZE - 2 * MARGIN
    scale = min(room / art.width, room / art.height)
    art = art.resize((max(1, round(art.width * scale)), max(1, round(art.height * scale))), Image.LANCZOS)
    tile.alpha_composite(art, ((SIZE - art.width) // 2, (SIZE - art.height) // 2))
    path = os.path.join(MOD_DIR, "Resources", "Icon128.png")
    tile.save(path, optimize=True)
    print(f"wrote {path}")


if __name__ == "__main__":
    main()
