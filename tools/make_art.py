#!/usr/bin/env python3
"""Writes the plugin's generated art into res/:

- res/knobs/<style>_<body|pointer>_<L|S>.svg: the knobs of OpenRB-338's panel (303, 808 red,
  909), from the drawing code of its orb-ui-art crate (crates/orb-ui-art/src/parts.rs:
  knob_body, knobs; GPL-3.0, the project's own art drawn in code). Adapted for Rack's SVG
  renderer, which draws no filters, clip paths or dashes: the 303 top's blurred reflections
  are stacked wedges cut at the top's radius, and the knurled rings are short radial strokes.
  Every knob is centred in a square of the same size per class (L 15 mm, S 11 mm), so the
  themes can swap them in place; the body (ticks, cast shadow, wall, top) stays still and the
  pointer turns, +-135 degrees as the ticks.
- res/wood/<style>.svg: the wood trims along a panel's top and bottom edges, after OpenRB-338's
  wood borders (assets/ui/wood_left*.svg: their gradients; the grain, a turbulence filter there,
  is drawn here as thin wavy strokes, which Rack's renderer can draw), turned horizontal: 300 mm
  by 3 mm, the grain running along it, cut to the module's width when drawn.
- res/<Module>-grain.svg, res/<Module>-light-grain.svg: the panels without their background
  color, for the grain background the module draws under them (OpenRB-338's rack_grain, a
  turbulence filter there, is a noise texture made in code: src/Theme.hpp).
- res/<Module>-light.svg: the light metal panels, made from the dark ones (res/<Module>.svg)
  by swapping their colors; the step editor and the readouts stay dark, as displays.

Run from the repository: python3 tools/make_art.py
"""

import math
import os
import random
import re

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
RES = os.path.join(ROOT, "res")

# the class sizes (mm) and the wall's share of them
SIZES = {"L": 15.0, "S": 11.0}
WALL_SHARE = 0.6


def n(x):
    s = f"{x:.3f}".rstrip("0").rstrip(".")
    return "0" if s in ("-0", "") else s


def ticks(r0, r1, count, stroke, w, opacity):
    d = ""
    for i in range(count):
        a = math.radians(-135.0 + 270.0 * i / (count - 1))
        sn, c = math.sin(a), -math.cos(a)
        d += f"M{n(r0 * sn)} {n(r0 * c)} L{n(r1 * sn)} {n(r1 * c)}"
    return (f'<path d="{d}" fill="none" stroke="{stroke}" stroke-width="{n(w)}" '
            f'stroke-linecap="round" opacity="{n(opacity)}"/>')


def shadow(dx, dy, w0, a0, w1, a1):
    return "".join(
        f'<path d="M0 0 L{n(dx)} {n(dy)}" fill="none" stroke="#000" stroke-width="{n(w)}" '
        f'stroke-linecap="round" opacity="{n(a)}"/>'
        for w, a in ((w0, a0), (w1, a1)))


def circle(r, fill, extra=""):
    return f'<circle cx="0" cy="0" r="{n(r)}" fill="{fill}" {extra}/>'


def wedge(r, mid, half):
    a0, a1 = math.radians(mid - half), math.radians(mid + half)
    return (f"M0 0 L{n(r * math.sin(a0))} {n(-r * math.cos(a0))} A{n(r)} {n(r)} 0 0 1 "
            f"{n(r * math.sin(a1))} {n(-r * math.cos(a1))} Z")


def soft_wedges(r, wedges, fill, opacity):
    """The blurred reflections as stacked wedges, narrower and adding up towards the middle."""
    out = ""
    for k in (1.0, 0.8, 0.6, 0.4):
        d = " ".join(wedge(r, mid, half * k) for mid, half in wedges)
        out += f'<path d="{d}" fill="{fill}" opacity="{n(opacity * 0.3)}"/>'
    return out


def knurl(radius, width, color, opacity, dash, gap):
    """A knurled ring: short radial strokes where the original draws a dashed circle."""
    count = int(round(2 * math.pi * radius / (dash + gap)))
    r0, r1 = radius - width / 2, radius + width / 2
    d = ""
    for i in range(count):
        a = 2 * math.pi * i / count
        sn, c = math.sin(a), -math.cos(a)
        d += f"M{n(r0 * sn)} {n(r0 * c)} L{n(r1 * sn)} {n(r1 * c)}"
    return (f'<path d="{d}" fill="none" stroke="{color}" stroke-width="{n(dash)}" '
            f'opacity="{n(opacity)}"/>')


LIN = '<linearGradient id="{id}" x1="0.15" y1="0.1" x2="0.85" y2="0.9">{stops}</linearGradient>'
LIN_V = '<linearGradient id="{id}" x1="0" y1="0" x2="0" y2="1">{stops}</linearGradient>'


def stops(*s):
    return "".join(
        f'<stop offset="{o}" stop-color="{c}"' + (f' stop-opacity="{a}"' if a is not None else "") + "/>"
        for o, c, a in s)


RIM = LIN.format(id="gRimLight", stops=stops((0, "#fff", 0.55), (0.5, "#fff", 0.05), (1, "#000", 0.35)))

# style: (wall radius, defs, body, pointer (y0, y1, color, width))
STYLES = {}

# 303: a machined aluminum cylinder seen from above (parts.rs, "knob_303")
r, t = 10.0, 8.5
STYLES["303"] = (
    r,
    LIN.format(id="g303Wall", stops=stops((0, "#8f9398", None), (0.45, "#4a4d51", None), (1, "#17181a", None)))
    + LIN.format(id="g303Edge", stops=stops((0, "#ffffff", None), (0.5, "#d0d2d5", None), (1, "#5c5f63", None))),
    ticks(11.9, 14.5, 11, "#26282a", 1.25, 1.0)
    + shadow(1.7, 2.1, 2 * r + 1.4, 0.09, 2 * r, 0.24)
    + circle(r, "url(#g303Wall)", 'stroke="#141516" stroke-width="0.45"')
    + knurl((r + t) / 2, r - t - 0.3, "#e8eaec", 0.55, 0.42, 0.6)
    + circle(t, "#d9dbde")
    + soft_wedges(t, [(315.0, 34.0), (135.0, 30.0)], "#ffffff", 1.0)
    + soft_wedges(t, [(45.0, 26.0), (225.0, 28.0)], "#878b90", 0.62)
    + circle(t, "none", 'stroke="url(#g303Edge)" stroke-width="0.55"')
    + circle(t - 0.75, "none", 'stroke="#000" stroke-width="0.35" stroke-opacity="0.10"')
    + circle(0.9, "#8b8e93", 'opacity="0.5"'),
    (-1.6, -8.0, "#151617", 1.4),
)

# 303 on a dark panel: the same knob with light ticks, as the 808's and 909's
_wall, _defs, _body, _ptr = STYLES["303"]
STYLES["303d"] = (_wall, _defs,
                  _body.replace(ticks(11.9, 14.5, 11, "#26282a", 1.25, 1.0), ticks(11.9, 14.5, 11, "#a9a9a2", 1.25, 0.9)),
                  _ptr)

# 808 red: a glossy red cap in a black collar ("knob_808_red"), with light ticks added (the
# original's scale is printed on its panel) so the position reads on a dark panel
r, t = 5.75, 4.7
STYLES["808"] = (
    r,
    LIN_V.format(id="g808RedF", stops=stops((0, "#f6473a", None), (1, "#d41f15", None)))
    + LIN.format(id="g808Collar", stops=stops((0, "#2c2c2a", None), (0.5, "#0d0d0c", None), (1, "#000000", None)))
    + RIM,
    ticks(6.6, 8.0, 11, "#a9a9a2", 0.55, 0.9)
    + shadow(1.3, 1.6, 2 * r + 1.6, 0.16, 2 * r, 0.42)
    + circle(r, "url(#g808Collar)")
    + circle(t, "url(#g808RedF)")
    + circle(t - 0.2, "none", 'stroke="url(#gRimLight)" stroke-width="0.4"'),
    (-2.1, -4.8, "#210403", 1.2),
)

# 909: a dark flat cap with an orange pointer ("knob_909"); the ticks lighter than on the
# original's pale panel, to read on a dark one
r, t = 5.25, 4.55
STYLES["909"] = (
    r,
    LIN.format(id="g909Wall", stops=stops((0, "#4a4a47", None), (1, "#141413", None)))
    + LIN.format(id="g909Top", stops=stops((0, "#5a5a56", None), (1, "#343431", None)))
    + RIM,
    ticks(5.7, 7.0, 11, "#a9a9a2", 0.5, 0.9)
    + shadow(1.1, 1.4, 2 * r + 1.2, 0.08, 2 * r, 0.25)
    + circle(r, "url(#g909Wall)", 'stroke="#0c0c0b" stroke-width="0.3"')
    + circle(t, "url(#g909Top)")
    + circle(t - 0.15, "none", 'stroke="url(#gRimLight)" stroke-width="0.35" opacity="0.7"'),
    (-1.9, -4.4, "#ff7a1c", 1.25),
)


def scale(r0, long_r, short_r, count, color, w, opacity):
    """A scale of long and short ticks, alternating, over the knob's 270 degrees."""
    d = ""
    for i in range(count):
        a = math.radians(-135.0 + 270.0 * i / (count - 1))
        r1 = long_r if i % 2 == 0 else short_r
        sn, c = math.sin(a), -math.cos(a)
        d += f"M{n(r0 * sn)} {n(r0 * c)} L{n(r1 * sn)} {n(r1 * c)}"
    return (f'<path d="{d}" fill="none" stroke="{color}" stroke-width="{n(w)}" '
            f'stroke-linecap="round" opacity="{n(opacity)}"/>')


# ReBirth 2.0's silver knob, after its screenshots: a scale of long and short ticks, a light
# bezel, a dark ring, a white skirt, a knurled ring and a brushed top whose sheen runs from upper
# right to lower left; the pointer is a short bar at the edge. "rbd": light ticks, for dark panels.
R_BEZEL, R_RING, R_SKIRT, R_TOP = 10.8, 9.9, 9.3, 6.6
RB_DEFS = (LIN.format(id="gRbBezel", stops=stops((0, "#eceef0", None), (0.6, "#bfc2c6", None), (1, "#8f9398", None)))
           + LIN.format(id="gRbSkirt", stops=stops((0, "#ffffff", None), (0.55, "#e6e8ea", None), (1, "#b3b7bc", None)))
           + LIN.format(id="gRbTop", stops=stops((0, "#d5d8db", None), (0.5, "#f2f3f4", None), (1, "#c3c7cb", None))))


def rb_body(tick, opacity):
    return (scale(11.8, 14.8, 13.4, 21, tick, 0.6, opacity)
            + shadow(1.2, 1.6, 2 * R_BEZEL + 1.0, 0.08, 2 * R_BEZEL, 0.2)
            + circle(R_BEZEL, "url(#gRbBezel)")
            + circle(R_RING, "#26272a")
            + circle(R_SKIRT, "url(#gRbSkirt)")
            + knurl(R_TOP + 0.85, 1.2, "#7c8086", 0.55, 0.22, 0.32)
            + circle(R_TOP + 0.2, "none", 'stroke="#9a9ea3" stroke-width="0.25" opacity="0.7"')
            + circle(R_TOP, "url(#gRbTop)")
            + soft_wedges(R_TOP, [(45.0, 24.0), (225.0, 24.0)], "#ffffff", 1.0)
            + soft_wedges(R_TOP, [(315.0, 30.0), (135.0, 30.0)], "#a9adb2", 0.5))


RB_POINTER = '<rect x="-0.8" y="-9.5" width="1.6" height="4.3" rx="0.3" fill="#3c3f42" stroke="#f4f4f4" stroke-width="0.35"/>'
# the wall: the knob fills the same share of its square as the others (10, as the 303's)
STYLES["rb"] = (10.0, RB_DEFS, rb_body("#2a2b2d", 1.0), RB_POINTER)
STYLES["rbd"] = (10.0, RB_DEFS, rb_body("#a9a9a2", 0.9), RB_POINTER)

# The bar knob, after ReBirth's: a round silver base lit from the upper left, and a raised bar
# across it that turns, a dark L notch at its top end marking the value. "bard": light ticks.
R_BAR_BASE = 10.0
BAR_W, BAR_L = 5.2, 9.3
BAR_DEFS = (LIN.format(id="gBarBase", stops=stops((0, "#f4f5f6", None), (0.55, "#c9ccd0", None), (1, "#7e8287", None))))
BAR_GRAD = ('<linearGradient id="gBar" x1="0" y1="0" x2="1" y2="0">'
            + stops((0, "#8a8e93", None), (0.18, "#ffffff", None), (0.45, "#e4e6e8", None), (0.75, "#b4b8bc", None),
                    (1, "#6d7176", None))
            + '</linearGradient>')


def bar_body(tick, opacity):
    r = R_BAR_BASE
    return (ticks(11.9, 14.5, 11, tick, 1.1, opacity)
            + shadow(1.5, 1.9, 2 * r + 1.2, 0.09, 2 * r, 0.25)
            + circle(r, "#3a3c3f")
            + circle(r - 0.5, "url(#gBarBase)")
            + soft_wedges(r - 0.5, [(315.0, 40.0)], "#ffffff", 0.8)
            + soft_wedges(r - 0.5, [(135.0, 40.0)], "#5e6267", 0.5))


# the bar (it turns, so it carries its own gradient): its shadow on the base, the bar, an inner
# highlight and the notch
BAR_POINTER = (
    f"<defs>{BAR_GRAD}</defs>"
    f'<rect x="{n(-BAR_W / 2 + 0.7)}" y="{n(-BAR_L + 0.8)}" width="{n(BAR_W)}" height="{n(2 * BAR_L)}" rx="2.2" fill="#000" opacity="0.28"/>'
    f'<rect x="{n(-BAR_W / 2)}" y="{n(-BAR_L)}" width="{n(BAR_W)}" height="{n(2 * BAR_L)}" rx="2.2" fill="url(#gBar)" stroke="#4a4d51" stroke-width="0.35"/>'
    f'<rect x="{n(-BAR_W / 2 + 0.6)}" y="{n(-BAR_L + 1)}" width="{n(BAR_W - 1.2)}" height="{n(2 * BAR_L - 2)}" rx="1.6" fill="none" stroke="#fff" stroke-width="0.3" opacity="0.6"/>'
    f'<path d="M-0.6 {n(-BAR_L + 0.9)} L-0.6 {n(-BAR_L + 4.2)} M-0.6 {n(-BAR_L + 0.9)} L1.2 {n(-BAR_L + 0.9)}" stroke="#2a2b2d" stroke-width="0.7" fill="none" stroke-linecap="square"/>')
STYLES["bar"] = (R_BAR_BASE, BAR_DEFS, bar_body("#26282a", 1.0), BAR_POINTER)
STYLES["bard"] = (R_BAR_BASE, BAR_DEFS, bar_body("#a9a9a2", 0.9), BAR_POINTER)

HEADER = "<!-- Generated by tools/make_art.py from OpenRB-338's knob art (orb-ui-art). Do not edit. -->\n"


def svg(size_mm, view, content):
    h = view / 2
    return (f'<?xml version="1.0" encoding="UTF-8"?>\n{HEADER}'
            f'<svg xmlns="http://www.w3.org/2000/svg" width="{n(size_mm)}mm" height="{n(size_mm)}mm" '
            f'viewBox="{n(-h)} {n(-h)} {n(view)} {n(view)}">{content}</svg>\n')


def write(path, text):
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)


def knobs():
    os.makedirs(os.path.join(RES, "knobs"), exist_ok=True)
    for name, (wall, defs, body, pointer) in STYLES.items():
        # the square in the knob's units: the wall fills WALL_SHARE of it
        view = 2 * wall / WALL_SHARE
        if isinstance(pointer, str):
            ptr = pointer
        else:
            y0, y1, color, w = pointer
            ptr = f'<line x1="0" y1="{n(y0)}" x2="0" y2="{n(y1)}" stroke="{color}" stroke-width="{n(w)}"/>'
        for cls, size in SIZES.items():
            write(os.path.join(RES, "knobs", f"{name}_body_{cls}.svg"),
                  svg(size, view, f"<defs>{defs}</defs>{body}"))
            write(os.path.join(RES, "knobs", f"{name}_pointer_{cls}.svg"), svg(size, view, ptr))


# the wood styles of OpenRB-338's borders: the gradient across the strip and the grain's
# darkness (ebony's grain is finer and fainter)
WOODS = {
    "original": (("#5a3b2e", "#8a5d47", "#7a503c", "#4e3227"), 1.0, 11),
    "oak": (("#7d5b35", "#a87850", "#996941", "#5c3a27"), 1.1, 5),
    "walnut": (("#3e2a20", "#6a4430", "#5d3422", "#2c1912"), 0.9, 23),
    "cherry": (("#6a2e2a", "#a04038", "#8f3028", "#4a1a18"), 0.9, 31),
    "ebony": (("#1f1209", "#3a1f0f", "#301408", "#120a05"), 0.7, 47),
}
WOOD_W, WOOD_H = 300.0, 3.0


def wood_strip(colors, grain, seed, w=WOOD_W, h=WOOD_H, plate=False):
    """A wood surface `w` by `h` mm, the grain along it. The strip's gradient runs across its
    height, as the border's across its width; a plate, taller, gets bands of the same colors."""
    rnd = random.Random(seed)
    if plate:
        offs = [i / 7 for i in range(8)]
        cols = [colors[1 + (i % 2)] if i % 3 else colors[0] for i in range(8)]
        stops_ = "".join(f'<stop offset="{n(o)}" stop-color="{c}"/>' for o, c in zip(offs, cols))
    else:
        stops_ = "".join(f'<stop offset="{o}" stop-color="{c}"/>' for o, c in zip((0, 0.25, 0.6, 1), colors))
    out = [f'<defs><linearGradient id="g" x1="0" y1="0" x2="0" y2="1">{stops_}</linearGradient></defs>',
           f'<rect x="0" y="0" width="{n(w)}" height="{n(h)}" fill="url(#g)"/>']
    # the grain: long strokes along the strip, wandering slowly up and down, dark and light
    lines = 46 if not plate else int(46 * h / WOOD_H * 0.5)
    step = 3.0 if not plate else 2.0
    for i in range(lines):
        y0 = rnd.uniform(-0.2, h + 0.2)
        amp = rnd.uniform(0.04, 0.35) * (1 if not plate else 2.5)
        k1, k2 = rnd.uniform(0.01, 0.05), rnd.uniform(0.08, 0.25)
        p1, p2 = rnd.uniform(0, 6.3), rnd.uniform(0, 6.3)
        x = rnd.uniform(-40.0, w * 0.6)
        length = rnd.uniform(min(60.0, w / 2), w + 40.0)
        pts = []
        t = x
        while t <= min(x + length, w + 2.0):
            y = y0 + amp * math.sin(k1 * t + p1) + 0.3 * amp * math.sin(k2 * t + p2)
            pts.append(f"{n(max(t, -2.0))} {n(y)}")
            t += step
        if len(pts) < 2:
            continue
        dark = rnd.random() < 0.7
        color = "#000" if dark else "#fff"
        a = (rnd.uniform(0.12, 0.38) if dark else rnd.uniform(0.04, 0.12)) * grain
        sw = rnd.uniform(0.03, 0.16) * (1 if not plate else 1.5)
        out.append(f'<path d="M{" L".join(pts)}" fill="none" stroke="{color}" stroke-width="{n(sw)}" '
                   f'opacity="{n(a)}"/>')
    # pores: short dark flecks along the grain
    d = ""
    for i in range(int(260 * (w * h) / (WOOD_W * WOOD_H))):
        x, y = rnd.uniform(0, w), rnd.uniform(0.1, h - 0.1)
        d += f"M{n(x)} {n(y)} L{n(x + rnd.uniform(0.4, 1.6))} {n(y)}"
    out.append(f'<path d="{d}" fill="none" stroke="#000" stroke-width="0.05" opacity="{n(0.35 * grain)}"/>')
    if not plate:
        # the edges: a dark line on each and a faint highlight under the top one
        out.append(f'<rect x="0" y="0" width="{n(w)}" height="0.18" fill="#000" opacity="0.45"/>')
        out.append(f'<rect x="0" y="{n(h - 0.18)}" width="{n(w)}" height="0.18" fill="#000" opacity="0.55"/>')
        out.append(f'<rect x="0" y="0.18" width="{n(w)}" height="0.12" fill="#fff" opacity="0.12"/>')
    return "".join(out)


# the plates' wood (the warm plates take it with a wood trim), large enough for any of them
PLATE_W, PLATE_H = 200.0, 30.0


def woods():
    os.makedirs(os.path.join(RES, "wood"), exist_ok=True)
    for name, (colors, grain, seed) in WOODS.items():
        for suffix, w, h, plate in (("", WOOD_W, WOOD_H, False), ("-plate", PLATE_W, PLATE_H, True)):
            write(os.path.join(RES, "wood", f"{name}{suffix}.svg"),
                  f'<?xml version="1.0" encoding="UTF-8"?>\n'
                  f"<!-- Generated by tools/make_art.py after OpenRB-338's wood borders. Do not edit. -->\n"
                  f'<svg xmlns="http://www.w3.org/2000/svg" width="{n(w)}mm" height="{n(h)}mm" '
                  f'viewBox="0 0 {n(w)} {n(h)}">{wood_strip(colors, grain, seed + len(suffix), w, h, plate)}</svg>\n')


# dark panel color -> light metal panel paint
LIGHT = {
    "#1d1e23": "url(#metal)",  # the panel
    "#2a2c33": "#d2d6db",      # the plates
    "#3a2a1e": "#e2cdb4",      # the warm plates (outputs, transport, Random)
    "#3a3d46": "#9ea4ab",      # the dividers
}


def light_panel(name):
    with open(os.path.join(RES, f"{name}.svg"), encoding="utf-8") as f:
        s = f.read()
    m = re.search(r'viewBox="0 0 ([\d.]+) ([\d.]+)"', s)
    w, h = float(m.group(1)), float(m.group(2))
    for dark, light in LIGHT.items():
        if dark in ("#1d1e23", "#3a3d46"):
            s = s.replace(f'fill="{dark}"', f'fill="{light}"')
        else:
            # the plates get a bevel: a light top edge and a darker outline
            s = s.replace(f'fill="{dark}"', f'fill="{light}" stroke="#a9afb6" stroke-width="0.25"')
    defs = ('<defs><linearGradient id="metal" x1="0" y1="0" x2="0.35" y2="1">'
            '<stop offset="0" stop-color="#eceef0"/><stop offset="0.5" stop-color="#d6d9dd"/>'
            '<stop offset="1" stop-color="#c3c7cc"/></linearGradient></defs>')
    # a brushed finish: faint horizontal hairlines over the panel
    brush = "".join(
        f'<rect x="0" y="{n(y)}" width="{n(w)}" height="0.18" fill="{c}" opacity="0.10"/>'
        for i, y in enumerate(x * 1.1 + 3.4 for x in range(int((h - 7) / 1.1)))
        for c in (["#ffffff", "#8a9097"][i % 2],))
    s = s.replace("<!--", "<!-- Light metal panel generated by tools/make_art.py from the dark one.\n     ", 1)
    first = s.index("<rect", s.index("<svg"))
    end = s.index("/>", first) + 2
    grain = s[:first] + defs + s[end:]
    s = s[:first] + defs + s[first:end] + brush + s[end:]
    write(os.path.join(RES, f"{name}-light.svg"), s)
    # the grain variant: no panel color or brushing, the module draws its grain under the plates
    write(os.path.join(RES, f"{name}-light-grain.svg"), grain)


def grain_panel(name):
    """res/<Module>-grain.svg: the dark panel without its background color, for the grain."""
    with open(os.path.join(RES, f"{name}.svg"), encoding="utf-8") as f:
        s = f.read()
    s = s.replace("<!--", "<!-- Grain variant generated by tools/make_art.py from the dark one: no background.\n     ", 1)
    first = s.index("<rect", s.index("<svg"))
    end = s.index("/>", first) + 2
    write(os.path.join(RES, f"{name}-grain.svg"), s[:first] + s[end:])


if __name__ == "__main__":
    knobs()
    woods()
    for p in ("OrbBass", "OrbFx", "OrbPcf", "OrbVinyl", "OrbBcsh", "OrbWalk", "OrbMix"):
        light_panel(p)
        grain_panel(p)
