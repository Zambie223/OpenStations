"""Makes the build menu icons, Tools/icons/Icon_<menu entry>.png, from the renders in Tools/icons/renders.

  python Tools/make_build_icons.py                    (Pillow; rewrites every icon from the renders)
  python Tools/make_build_icons.py --from <dir>       (first takes the renders from a dev icons run's pictures)

The renders are made in a dev test run from the real placed pieces (-OpenStationsDevIcons, Tools/tests/icons_test.ps1):
256 x 256, transparent background, view y35p25 (35 degrees around, 25 up), with the track under the bases. --from picks
Icon_<name>_y35p25t.png (bases) or Icon_<name>_y35p25.png (pieces, which have no track view) and copies it to
renders/Icon_<name>.png. Re-render whenever a piece's look changes.

On top of the render (badges are original artwork, drawn here):
- Under bases (FreightUnder, FluidUnderSide, ...): their pit walls are a black material, so the darks are lifted until the
  box is as bright on average as the plain base of its type (its shape reads instead of a black block).
- Footbridge and stairs (WALKWAY_LIKE): mostly dark steel and gratings, lifted the same way to the Gantry Walkway's mean.
- Type badge, bottom right: a droplet for fluid, a crate for freight (bases, gantries and spans alike).
- Placement badge, bottom left: down arrow = Under/Below, up arrow = Over/Up, side arrow = the Side versions.
The corners are the emptiest ones over all renders (bottom left: 4.5% covered on average).
"""
import argparse
import glob
import math
import os
import re
import shutil

from PIL import Image, ImageDraw

TOOLS = os.path.dirname(os.path.abspath(__file__))
ICONS = os.path.join(TOOLS, "icons")
RENDERS = os.path.join(ICONS, "renders")
VIEW = "y35p25"
SIZE = 256
SS = 4  # badges drawn 4x and scaled down for clean edges

BADGE = 76  # diameter at 256 px (about 19 px in a 64 px menu slot)
MARGIN = 3
DISC = (24, 27, 33, 235)
RING = (250, 149, 73, 255)
WHITE = (240, 240, 240, 255)
WATER = (92, 182, 242, 255)

BASE = re.compile(r"^(Station|Empty|Freight|Fluid)(.*)$")
PLACEMENT = {"": None, "Right": None, "Below": "down", "Under": "down", "Up": "up", "Over": "up",
             "OverSide": "side", "UnderSide": "side"}
WALKWAY_LIKE = ("Bridge", "Stairs", "Link", "Ground")


def kind_of(name):
    """(cargo type, placement suffix) of a menu entry, e.g. FluidUnderSide -> ("Fluid", "UnderSide")."""
    if name in ("Walkway", "Screen") or name in WALKWAY_LIKE:
        return None, None
    if "_" in name:  # pieces: Gantry_Fluid, Span_Freight
        return name.rsplit("_", 1)[1], None
    match = BASE.match(name)
    if not match:
        raise SystemExit(f"unknown menu entry {name}")
    if match.group(2) not in PLACEMENT:
        raise SystemExit(f"unknown placement {match.group(2)!r} in {name}")
    return match.group(1), match.group(2)


def take_renders(source):
    os.makedirs(RENDERS, exist_ok=True)
    taken = 0
    for path in sorted(glob.glob(os.path.join(source, f"Icon_*_{VIEW}*.png"))):
        stem = os.path.basename(path)[:-4]
        name, view = stem[5:].rsplit("_", 1)
        if name.startswith("Mod_"):  # whole stations for the mod icon (make_icons.py)
            continue
        has_track = os.path.exists(os.path.join(source, f"Icon_{name}_{VIEW}t.png"))
        if view == (f"{VIEW}t" if has_track else VIEW):
            shutil.copyfile(path, os.path.join(RENDERS, f"Icon_{name}.png"))
            taken += 1
    if not taken:
        raise SystemExit(f"no {VIEW} pictures in {source}")
    print(f"took {taken} renders from {source}")


def linear(value):
    value /= 255.0
    return value / 12.92 if value <= 0.04045 else ((value + 0.055) / 1.055) ** 2.4


LINEAR = [linear(v) for v in range(256)]


def mean_luminance(image):
    """Mean linear luminance of the covered (alpha >= 128) pixels."""
    total = count = 0
    data = image.tobytes()  # RGBA bytes (getdata is deprecated in Pillow 13)
    for i in range(0, len(data), 4):
        r, g, b, a = data[i], data[i + 1], data[i + 2], data[i + 3]
        if a >= 128:
            total += 0.2126 * LINEAR[r] + 0.7152 * LINEAR[g] + 0.0722 * LINEAR[b]
            count += 1
    return total / max(count, 1)


def lift_darks(image, target):
    """Gamma on the colour channels (alpha untouched) until the mean luminance reaches target."""
    def lifted(gamma):
        table = [round(255 * (v / 255.0) ** (1.0 / gamma)) for v in range(256)]
        r, g, b, a = image.split()
        return Image.merge("RGBA", (r.point(table), g.point(table), b.point(table), a))
    low, high = 1.0, 4.0
    if mean_luminance(image) >= target:
        return image, 1.0
    for _ in range(18):
        mid = (low + high) / 2
        if mean_luminance(lifted(mid)) < target:
            low = mid
        else:
            high = mid
    return lifted(high), high


def disc(draw, centre, radius):
    x, y = centre
    draw.ellipse([x - radius, y - radius, x + radius, y + radius], fill=DISC, outline=RING, width=4 * SS)


def droplet(draw, centre, size):
    x0, y0 = centre
    points = []
    for step in range(121):
        t = 2 * math.pi * step / 120
        px = math.sin(t) * math.sin(t / 2) ** 1.1 * 0.78
        py = -math.cos(t)
        points.append((x0 + px * size, y0 + (py + 0.1) * size))
    draw.polygon(points, fill=WATER)
    # a small highlight on the left
    draw.ellipse([x0 - 0.42 * size, y0 + 0.15 * size, x0 - 0.22 * size, y0 + 0.45 * size], fill=(210, 236, 252, 255))


def crate(draw, centre, size):
    x0, y0 = centre
    s = 0.84 * size
    width = round(0.17 * size)
    draw.rectangle([x0 - s, y0 - s, x0 + s, y0 + s], outline=WHITE, width=width)
    band = 0.48 * size
    draw.line([(x0 - s, y0 - band), (x0 + s, y0 - band)], fill=WHITE, width=width)
    draw.line([(x0 - s, y0 + band), (x0 + s, y0 + band)], fill=WHITE, width=width)
    draw.line([(x0 - s + width / 2, y0 + band), (x0 + s - width / 2, y0 - band)], fill=WHITE, width=width)


def arrow(draw, centre, size, direction):
    x0, y0 = centre
    # pointing up (unit box), then turned for down/side
    shape = [(-0.2, 0.85), (0.2, 0.85), (0.2, -0.05), (0.62, -0.05), (0, -0.85), (-0.62, -0.05), (-0.2, -0.05)]
    shape = [(px * size, py * size) for px, py in shape]
    if direction == "down":
        shape = [(px, -py) for px, py in shape]
    elif direction == "side":
        shape = [(-py, px) for px, py in shape]
    draw.polygon([(x0 + px, y0 + py) for px, py in shape], fill=WHITE)


def badges(cargo, placement):
    """The badge layer (RGBA, SIZE x SIZE) for one icon."""
    big = SIZE * SS
    layer = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    draw = ImageDraw.Draw(layer)
    radius = BADGE * SS / 2
    glyph = radius * 0.62
    low = big - (MARGIN * SS + radius)
    if cargo in ("Fluid", "Freight"):
        centre = (big - (MARGIN * SS + radius), low)
        disc(draw, centre, radius)
        (droplet if cargo == "Fluid" else crate)(draw, centre, glyph)
    direction = PLACEMENT.get(placement) if placement is not None else None
    if direction:
        centre = (MARGIN * SS + radius, low)
        disc(draw, centre, radius)
        arrow(draw, centre, glyph, direction)
    return layer.resize((SIZE, SIZE), Image.LANCZOS)


def tab_icon():
    """The Open Stations build menu tab's glyph (Tools/icons/Tab_OpenStations.png): plain white on transparent, like the
    vanilla tabs'. A side loader, seen along the track: the base's box with its doorway, and the loader's arm reaching out
    to grip the container on the car beside it. Original artwork."""
    size, ss = 128, 8
    image = Image.new("RGBA", (size * ss, size * ss), (0, 0, 0, 0))
    draw = ImageDraw.Draw(image)
    white, clear = (255, 255, 255, 255), (0, 0, 0, 0)

    def box(x0, y0, x1, y1, fill):
        draw.rectangle([x0 * ss, y0 * ss, x1 * ss, y1 * ss], fill=fill)
    box(2, 106, 56, 112, white)                       # the deck
    box(6, 20, 50, 106, white)                        # the base's box
    box(30, 34, 50, 100, clear)                       # its doorway, open toward the track
    box(60, 96, 124, 101, white)                      # the car's flatbed
    for x in (72, 112):                               # its wheels
        draw.ellipse([(x - 6) * ss, 101 * ss, (x + 6) * ss, 113 * ss], fill=white)
    box(58, 115, 126, 119, white)                     # the rail
    box(66, 54, 120, 92, white)                       # the container on the car
    for k in (1, 2, 3):                               # its ribs
        x = 66 + 54 * k / 4
        box(x - 2, 60, x + 2, 86, clear)
    box(30, 36, 120, 42, white)                       # the loader's arm, out of the doorway
    for x in (66, 116):                               # its grips on the container's top corners
        box(x, 42, x + 4, 60, white)
    image.resize((size, size), Image.LANCZOS).save(os.path.join(ICONS, "Tab_OpenStations.png"), optimize=True)
    print("Tab_OpenStations.png")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--from", dest="source", help="a dev icons run's picture folder to take the renders from")
    args = parser.parse_args()
    if args.source:
        take_renders(args.source)
    renders = {os.path.basename(p)[5:-4]: p for p in sorted(glob.glob(os.path.join(RENDERS, "Icon_*.png")))}
    if not renders:
        raise SystemExit(f"no renders in {RENDERS}")
    plain_mean = {}
    for plain in ("Freight", "Fluid", "Walkway"):
        if plain in renders:
            plain_mean[plain] = mean_luminance(Image.open(renders[plain]).convert("RGBA"))
    for name, path in renders.items():
        image = Image.open(path).convert("RGBA")
        if image.size != (SIZE, SIZE):
            raise SystemExit(f"{path} is {image.size}, want {SIZE} x {SIZE}")
        cargo, placement = kind_of(name)
        note = ""
        like = "Walkway" if name in WALKWAY_LIKE else cargo if placement in ("Under", "UnderSide") else None
        if like in plain_mean:
            before = mean_luminance(image)
            image, gamma = lift_darks(image, plain_mean[like])
            note = f", darks lifted (gamma {gamma:.2f}, mean {before:.3f} -> {mean_luminance(image):.3f})"
        image = Image.alpha_composite(image, badges(cargo, placement))
        image.save(os.path.join(ICONS, f"Icon_{name}.png"), optimize=True)
        print(f"Icon_{name}.png{note}")
    print(f"{len(renders)} icons in {ICONS}")
    tab_icon()


if __name__ == "__main__":
    main()
