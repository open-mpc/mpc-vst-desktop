#!/usr/bin/env python3
"""Turn an MPC skin's tabs into one desktop panel (docs/DESKTOP_PANEL.md, skill mpc-vst-desktop).

    desktop_panel.py propose <skin> <params.h> <desktop.json> [--tabs]   find the sections on every tab, write a plan to edit
                                                                 (--tabs: keep the MPC tabs as pages, for a very dense plugin)
    desktop_panel.py arrange <skin> <params.h> <desktop.json>    lay the plan's controls out afresh as a synthesizer's panel: modules by
                                                                 what they do, in the order the sound takes (desktop_arrange.py)
    desktop_panel.py sheet   <skin> <params.h> <out.png> [plan]  every tab with its sections outlined and named
    desktop_panel.py check   <skin> <params.h> <desktop.json>    is every control placed exactly once?
    desktop_panel.py build   <skin> <params.h> <desktop.json> <out folder>   compose: desktop.skin + images
    desktop_panel.py preview <skin> <params.h> <desktop.json> <out.png> [--show presets|settings|save|menu:<key>] [--zoom 150]
                             [--page 1] [--set key=0..1]         the window as the plugin will draw it (needs a C compiler)

<skin> is a folder with TUI.json (or its parent): a gen_vst.py skin, or an SDK plugin's skins/. params.h is the generated one
(gen_vst.py --params-h, or tools/sdk_vst.py), which gives keys, names and options. Needs Pillow and numpy.

desktop.json, the plan (keys not listed here are refused; colours are RRGGBB):
    "view": 1280               window width at 100 %, in screen pixels (proposed so that the window is at most 800 high)
    "gap": 0                   space between sections, in MPC pixels
    "colors": {"bg", "panel", "ink", "dim", "accent"}   the bar, sheets and redrawn sections; proposed from the skin
    "plain": {"tab": 0, "rect": [x, y, w, h]}   a bare piece of the panel: its material fills the space between sections
    "light": 1                 how strong the one light over the whole panel is (0: evenly lit; each tab's own shading always goes)
    "frames": "box"            around sections with "controls": "box", or "none"
    "divider": "c8c8c0"        a line between sections that come from different tabs, for a skin whose tabs draw such lines
    "rails": {"tab": 0, "top": 28, "bottom": 0, "left": 0, "right": 0}   the frame every tab repeats (wood, rack ears), in MPC
                               pixels: left out of the sections and drawn once around the whole panel
    "sections": {"osc": {...}} name -> either a piece of a tab's artwork:
                                 {"tab": 0, "rect": [x, y, w, h]}   scaled to fill its row; with a "title", in a titled frame
                                                                    (a tab without a heading of its own: the SDK's generated grids)
                               or controls drawn afresh in the panel's colours:
                                 {"redraw": ["key", ...], "title": "LFO 1", "cols": 4}
                               or the skin's own knobs and switches on a new grid, with names, scales and values printed afresh:
                                 {"controls": [["cutoff", "reso"], ["drive", null]], "title": "FILTER"}   rows of keys; null: a gap;
                                 "a+b": values that share one display; "names": {"reso": "EMPHASIS"} other lettering;
                                 "lines": ["1", "2"] what stands before each row; "role": what "arrange" took it for (shortens names)
                               the first two may have "drop": ["key", ...]: controls there on purpose not taken
    "pages": [{"name": "SYNTH", "rows": [["osc", "mixer"], ["filter", ["env", "lfo"]]]}]
                               rows top to bottom, sections left to right; a list inside a row is a stack of sections
    "settings": ["key", ...]   set-once parameters, for the settings sheet (the gear); "# TEXT" is a heading
    "hidden": ["key", ...]     parameters left out on purpose (a drawn keyboard, screen flags, save buttons)
    "presets": true            the preset bar (previous / next, browser, save)
"""
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile

import numpy as np
from PIL import Image, ImageDraw, ImageFont

TOOLS = os.path.dirname(os.path.abspath(__file__))
PLUGINS = os.environ.get("MPC_VST_PLUGINS") or os.path.join(TOOLS, "..", "mpc-vst-plugins")
FONTS = os.path.join(PLUGINS, "tools", "html_art", "fonts")
sys.path[:0] = [TOOLS, os.path.join(PLUGINS, "tools")]
import desktop_arrange  # noqa: E402
import desktop_light  # noqa: E402
import desktop_skin  # noqa: E402

PLAN_KEYS = {"view", "gap", "colors", "plain", "light", "divider", "frames", "rails", "sections", "pages", "settings", "hidden", "presets"}
SECTION_KEYS = {"controls", "names", "lines", "role", "tab", "rect", "redraw", "title", "cols", "drop"}
SETTINGS_TAB = re.compile(r"\b(settings?|setup|config|global|system|midi|mpe|options|prefs)\b", re.I)
PRESET_TAB = re.compile(r"\b(presets?|patch(es)?|browser?|library|programs?|banks?|sounds)\b", re.I)
OPEN_H = 800                                       # the tallest window propose opens, in screen pixels
BIGGEST = 1.4                                      # how far a row may enlarge artwork to fill the width
CELL_W, CELL_H, TITLE_H, PAD = 92, 100, 30, 10     # a redrawn control's cell, in screen pixels at 100 %
CARD_PAD, CARD_TITLE = 18, 52                      # around a section of artwork that has a "title", in MPC pixels


# ---- reading ----------------------------------------------------------------------------------------------------------
def read_params(path):
    """params.h -> [{key, name, opts, momentary, readout, popup_of, def}] in VST order."""
    src = open(path, encoding="utf-8").read()
    s = r'"((?:[^"\\]|\\.)*)"'
    un = lambda t: re.sub(r"\\(.)", r"\1", t)
    opts = {int(m.group(1)): [un(x) for x in re.findall(s, m.group(2))]
            for m in re.finditer(r"OPTS_(\d+)\[\] = \{(.*?)\};", src)}
    out = []
    table = src[src.index("PARAMS[] = {"):]
    for m in re.finditer(r'^    \{%s, %s, %s, (.*)\},$' % (s, s, s), table, re.M):
        f = [x.strip() for x in m.group(4).split(",")]
        # min max def nopts opts momentary string_display int_display step_target step_delta popup_of ...
        out.append({"key": un(m.group(1)), "name": un(m.group(2)), "unit": un(m.group(3)), "min": float(f[0].rstrip("f")),
                    "max": float(f[1].rstrip("f")), "def": float(f[2].rstrip("f")), "opts": opts.get(len(out), []),
                    "momentary": f[5] == "1", "readout": f[6] == "1", "int": f[7] == "1", "step": int(f[8]) >= 0, "popup_of": int(f[10])})
    if not out:
        sys.exit("%s: no PARAMS table" % path)
    return out


def read_skin(skin_dir, tmp):
    """-> (w, h, [{"name", "items": [dict]}]): desktop_skin.py's flat list, parsed. Images land in tmp."""
    desktop_skin.convert(skin_dir, tmp)
    pages, w, h = [], 1280, 628
    for line in open(os.path.join(tmp, "desktop.skin"), encoding="utf-8"):
        f = line.rstrip("\n").split("\t")
        d = {"kind": f[0]}
        for kv in f[1:]:
            k, _, v = kv.partition("=")
            k = "lkind" if k == "kind" else k          # a label's own kind (value or name)
            d[k] = int(v) if k in ("x", "y", "w", "h", "param", "frames", "id", "n") else v
        if f[0] == "size":
            w, h = d["w"], d["h"]
        elif f[0] == "tab":
            pages.append({"name": d["name"], "items": []})
        elif pages:
            d["cond"] = [tuple(int(x) for x in c.split(":")) for c in d.pop("if", "").split(",") if c]
            pages[-1]["items"].append(d)
    for p in pages:
        p["items"], p["screen"] = drawn_lists_to_menus(p["items"])
    drop_repeated_tabs(pages)
    return w, h, pages


def drawn_lists_to_menus(items):
    """MPC skins draw their own pick-lists: a tap sets a screen-only flag, and the option buttons show while it is set. A desktop
    has real menus: the tap becomes a menu of the parameter those options set, and the drawn list goes.
    -> (items, {screen-only parameters})"""
    by_flag = {}
    for it in items:
        for c in it["cond"]:
            by_flag.setdefault(c, []).append(it)
    target = {}
    for (flag, idx), shown in by_flag.items():
        radios = [i for i in shown if i["kind"] == "hit" and i["mode"] == "radio" and i["param"] != flag]
        knobs = [i for i in shown if i["kind"] == "hit" and i["mode"] == "drag"]
        params = {i["param"] for i in radios}
        if len(params) == 1 and len(radios) >= 2 and not knobs:
            target[(flag, idx)] = params.pop()
    flags = {f for f, _ in target}
    out = []
    for it in items:
        if any(c[0] in flags for c in it["cond"]):
            continue
        if it.get("param") in flags:
            if it["kind"] == "hit":
                q = target.get((it["param"], 1 if it["mode"] == "toggle" else it["id"]))
                if q is None:
                    continue
                it = dict(it, param=q, mode="menu", id=0, n=0)
            elif it["kind"] == "btn":      # the closed field's own picture
                if not it["off"]:
                    continue
                it = {"kind": "img", "x": it["x"], "y": it["y"], "w": it["w"], "h": it["h"], "src": it["off"], "cond": it["cond"]}
            else:
                continue
        out.append(it)
    return out, flags


def controls(page):
    """The page's touchable or value-following items: what has to end up somewhere on the desktop."""
    return [i for i in page["items"] if i.get("param", -1) >= 0]


def drop_repeated_tabs(pages):
    """A sub-page that repeats another tab's controls in the same places (a second Q-Link bank) shows nothing new."""
    seen = []
    for p in pages:
        sig = {(i["kind"], i["param"], i["x"], i["y"]) for i in controls(p)}
        p["repeat"] = bool(sig) and any(sig <= s for s in seen)
        seen.append(sig)


def load_png(tmp, name, cache={}):
    k = os.path.join(tmp, os.path.basename(name))
    if k not in cache:
        cache[k] = Image.open(k).convert("RGBA") if name and os.path.exists(k) else None
    return cache[k]


def paste(dst, im, x, y, w, h):
    if im is None or w <= 0 or h <= 0:
        return
    if im.size != (w, h):
        im = im.resize((w, h), Image.LANCZOS)
    dst.alpha_composite(im, (0, 0)) if (x, y) == (0, 0) and im.size == dst.size else dst.paste(im, (x, y), im)


def still(page, w, h, tmp):
    """The page's artwork: every unconditional still image, as MPC layers them."""
    im = Image.new("RGBA", (w, h), (0, 0, 0, 255))
    for i in page["items"]:
        if i["kind"] == "img" and not i["cond"]:
            paste(im, load_png(tmp, i["src"]), i["x"], i["y"], i["w"], i["h"])
    return im


def frame_of(im, frames, norm):
    n = frames if frames > 0 else 127
    if im.height == (n + 1) * im.width:
        n += 1
    fh = im.height / n
    k = round(min(1, max(0, norm)) * (n - 1))
    return im.crop((0, round(k * fh), im.width, round((k + 1) * fh)))


def option_on(p, it):
    return round(p["def"] * (it["n"] - 1)) == it["id"] if it["n"] > 1 else p["def"] > 0.5


def shown(it, params):
    for flag, idx in it["cond"]:
        n = max(2, len(params[flag]["opts"])) if flag < len(params) else 2
        if flag >= len(params) or round(params[flag]["def"] * (n - 1)) != idx:
            return False
    return True


def render(page, w, h, tmp, params):
    """The page as it opens (default values, no live text): for the sheet."""
    im = still(page, w, h, tmp)
    for i in page["items"]:
        if i.get("param", -1) >= len(params) or not shown(i, params):
            continue
        if i["kind"] == "film" and load_png(tmp, i["src"]):
            paste(im, frame_of(load_png(tmp, i["src"]), i["frames"], params[i["param"]]["def"] if i["param"] >= 0 else 0), i["x"], i["y"], i["w"], i["h"])
        elif i["kind"] == "btn":
            paste(im, load_png(tmp, i["on"] if option_on(params[i["param"]], i) else i["off"]), i["x"], i["y"], i["w"], i["h"])
    return im


# ---- finding the sections ------------------------------------------------------------------------------------------------
def runs(mask, gap=0):
    """[(start, end)] of the True runs of a 1-D mask, joined over gaps of up to `gap`."""
    idx = np.flatnonzero(mask)
    out = []
    for i in idx:
        if out and i - out[-1][1] <= gap + 1:
            out[-1][1] = int(i)
        else:
            out.append([int(i), int(i)])
    return [tuple(r) for r in out]


def find_rails(arts):
    """The frame every tab repeats: rows (and columns) at the edge that are the same on all tabs and unlike the panel."""
    if len(arts) < 2:
        return {"tab": 0, "top": 0, "bottom": 0, "left": 0, "right": 0}
    a = np.stack([np.asarray(i.convert("RGB"), dtype=np.int16) for i in arts])
    h, w = a.shape[1:3]
    same = np.abs(a - a[0]).max(axis=(0, 3)) < 10
    mid = np.median(a[0][h // 4:3 * h // 4, w // 4:3 * w // 4], axis=(0, 1))
    unlike = np.abs(a[0] - mid).max(axis=2) > 14

    def edge(s, u, limit):
        n = last = 0
        while n < limit and s[n] > 0.97:
            n += 1
            if u[n - 1] > 0.5:
                last = n
            elif n - last > 12:       # plain panel again: what follows is printed on it (a title, a frame's edge)
                break
        return last
    rs, ru, cs, cu = same.mean(1), unlike.mean(1), same.mean(0), unlike.mean(0)
    out = {"tab": 0, "top": edge(rs, ru, h // 8), "bottom": edge(rs[::-1], ru[::-1], h // 8),
           "left": edge(cs, cu, w // 12), "right": edge(cs[::-1], cu[::-1], w // 12)}
    band = {"top": a[0][:out["top"]], "bottom": a[0][h - out["bottom"]:], "left": a[0][:, :out["left"]], "right": a[0][:, w - out["right"]:]}
    for side, b in band.items():       # a plain margin is not worth keeping
        if b.size and b.reshape(-1, 3).std(axis=0).max() < 3:
            out[side] = 0
    return out


def header_of(arts, rails, pages):
    """How far down a heading that every tab repeats (the plugin's name) reaches: once is enough, and the bar has it. 0 without one."""
    if len(arts) < 2:
        return 0
    a = np.stack([np.asarray(i.convert("L"), dtype=np.int16) for i in arts])
    h, w = a.shape[1:]
    a = a[:, :, rails["left"] + 4:w - rails["right"] - 4]
    y = top = rails["top"]
    limit = min([h // 5] + [c["y"] for p in pages for c in controls(p)])
    while y < limit and (np.abs(a[:, y] - a[0, y]).max(axis=0) < 10).mean() > 0.995:
        y += 1
    band = a[0][top:y]
    if y - top < 12 or (np.abs(band - np.median(band, axis=1, keepdims=True)) > 70).mean() < 0.002:
        return 0
    printed = np.flatnonzero((np.abs(band - np.median(band, axis=1, keepdims=True)) > 70).any(axis=1))
    return int(min(y, top + printed[-1] + 4))


def plainest(strip):
    """The longest stretch of a rail's strip without anything printed on it: (x0, x1)."""
    a = np.asarray(strip.convert("L"), dtype=np.int16)
    odd = (np.abs(a - np.median(a, axis=1, keepdims=True)) > 60).any(axis=0)
    best = max(runs(~odd), key=lambda r: r[1] - r[0], default=(0, 0))
    return (best[0], best[1] + 1) if best[1] - best[0] >= 100 else (0, strip.width)


def find_lines(lum, box):
    """Drawn vertical lines inside box: [(x0, x1, y0, y1)], at least 30 % of the box high."""
    x0, y0, x1, y1 = box
    d = np.zeros(lum.shape, dtype=bool)
    d[:, 5:-5] = (np.abs(lum[:, 5:-5] - lum[:, :-10]) > 16) & (np.abs(lum[:, 5:-5] - lum[:, 10:]) > 16)
    out = []
    for x in range(max(x0, 5), min(x1, lum.shape[1] - 5)):
        best = max(runs(d[y0:y1, x], 3), key=lambda r: r[1] - r[0], default=None)
        if best and best[1] - best[0] >= 0.3 * (y1 - y0) and d[y0 + best[0]:y0 + best[1] + 1, x].mean() > 0.9:
            r0, r1 = best[0] + y0, best[1] + y0
            if out and x - out[-1][1] <= 4 and abs(out[-1][2] - r0) < 12:
                out[-1] = (out[-1][0], x, min(out[-1][2], r0), max(out[-1][3], r1))
            else:
                out.append((x, x, r0, r1))
    return [l for l in out if l[1] - l[0] <= 8]


def h_line(lum, y, x0, x1):
    """Is there a drawn horizontal line near y from x0 to x1 (a frame's edge, which a title may interrupt)?"""
    for yy in range(max(6, y - 4), min(lum.shape[0] - 6, y + 5)):
        seg = (np.abs(lum[yy, x0:x1] - lum[yy - 5, x0:x1]) > 14) & (np.abs(lum[yy, x0:x1] - lum[yy + 5, x0:x1]) > 14)
        if seg.mean() > 0.45:
            return True
    return False


def find_sections(page, art, rails, w, h):
    """[rect] of the page's sections, left to right: between drawn lines and frames, else the page's plate."""
    lum = np.asarray(art.convert("L"), dtype=np.int16)
    x0, y0, x1, y1 = rails["left"], max(rails["top"], rails.get("header", 0)), w - rails["right"], h - rails["bottom"]
    # the plate: without the flat surround a panel picture sits in
    corner = lum[y0 + 2, x0 + 2]
    flat = np.abs(lum[y0:y1, x0:x1] - corner) <= 3
    surround = flat.mean() > 0.12
    if flat.mean(axis=1)[:4].min() > 0.99 and flat.mean() > 0.12:
        rows, cols = np.flatnonzero(~(flat.mean(1) > 0.99)), np.flatnonzero(~(flat.mean(0) > 0.99))
        if len(rows) and len(cols):
            x0, x1, y0, y1 = x0 + int(cols[0]), x0 + int(cols[-1]) + 1, y0 + int(rows[0]), y0 + int(rows[-1]) + 1
    ctl = controls(page)
    if not ctl:
        return []
    # never cut a control off: the plate reaches at least around them all
    x0, y0 = min([x0] + [c["x"] for c in ctl]), min([y0] + [c["y"] for c in ctl])
    x1, y1 = max([x1] + [c["x"] + c["w"] for c in ctl]), max([y1] + [c["y"] + c["h"] for c in ctl])
    x0, y0, x1, y1 = max(0, x0), max(0, y0), min(w, x1), min(h, y1)
    lines = find_lines(lum, (x0, y0, x1, y1))
    knobs = [c for c in ctl if c["kind"] in ("film", "hit")]
    lines = [l for l in lines if not any(c["x"] + 6 < l[0] and l[1] < c["x"] + c["w"] - 6 and c["y"] < l[3] and c["y"] + c["h"] > l[2] for c in knobs)]
    empty = lambda a, b: not any(a <= c["x"] + c["w"] / 2 < b for c in ctl)
    while lines and lines[-1][1] > x1 - 60 and empty(lines[-1][1], x1):       # a line drawn just inside the plate's edge
        lines.pop()
    while lines and lines[0][0] < x0 + 60 and empty(x0, lines[0][0]):
        lines.pop(0)
    cuts = [(x0, x0, y0, y1)] + lines + [(x1, x1, y0, y1)]
    out = []
    for a, b in zip(cuts, cuts[1:]):
        inside = [c for c in ctl if a[1] <= c["x"] + c["w"] / 2 < b[0]]
        if not inside:
            continue
        inside += [c for c in page["items"] if c["kind"] == "label" and c["param"] < 0 and a[1] <= c["x"] + c["w"] / 2 < b[0]]     # printed text
        framed = False
        ry0, ry1 = y0, y1
        l, r = a[0], b[1]
        if a in lines and b in lines and abs(a[2] - b[2]) < 8 and abs(a[3] - b[3]) < 8 and h_line(lum, a[2], a[1] + 6, b[0] - 6):
            ry0, ry1 = max(0, a[2] - 16), min(h, a[3] + 5)       # a frame, with the title on its top edge
            l, r, framed = a[0] - 3, b[1] + 4, True
        ry0, ry1 = min([ry0] + [c["y"] for c in inside]), max([ry1] + [c["y"] + c["h"] for c in inside])
        l, r, ry0, ry1 = int(max(0, l)), int(min(w, r)), int(max(0, ry0)), int(min(h, ry1))
        if surround and not framed:       # a piece lower than its neighbours carries some of the surround
            bare = lambda v: (np.abs(v - corner) <= 3).mean() > 0.97
            while ry0 < min(c["y"] for c in inside) and bare(lum[ry0, l:r]):
                ry0 += 1
            while ry1 > max(c["y"] + c["h"] for c in inside) and bare(lum[ry1 - 1, l:r]):
                ry1 -= 1
            left = [x for x in range(l, min(c["x"] for c in inside)) if bare(lum[ry0:ry1, x])]
            right = [x for x in range(r - 1, max(c["x"] + c["w"] for c in inside) - 1, -1) if bare(lum[ry0:ry1, x])]
            if left and left[-1] - l < len(left) + 12:       # the surround, perhaps after a sliver of the neighbour
                l = left[-1] + 1
            if right and r - right[-1] < len(right) + 12:
                r = right[-1]
        out.append([int(l), int(max(0, ry0)), int(r - l), int(min(h, ry1) - max(0, ry0))])
    return out


def layout_frames(params_h, npages):
    """A wrapper port's own frames, [[(rect, title)] per tab], from the layout.conf beside build/params.h; None without one."""
    port = os.path.dirname(os.path.dirname(os.path.abspath(params_h)))
    try:
        conf = json.load(open(os.path.join(port, "vst.json"))).get("layout")
    except (OSError, ValueError):
        return None
    if not conf or not os.path.exists(os.path.join(port, conf)):
        return None
    import shadow_skin
    out = []
    for tab in shadow_skin.parse_layout(os.path.join(port, conf))[0]:
        fr = [([f["x"], f["y"] - shadow_skin.Y_OFF, f["w"], f["h"]], f.get("title", "")) for f in tab["widgets"] if f["kind"] == "frame"]
        fr = [f for f in fr if not any(g is not f and contains(g[0], f[0]) for g in fr)]      # outermost only
        out += [fr] * max(1, len(tab["qlinks"]))        # each qlinks line is a page of its own
    return out if len(out) == npages else None


def contains(a, b):
    return a != b and a[0] <= b[0] and a[1] <= b[1] and a[0] + a[2] >= b[0] + b[2] and a[1] + a[3] >= b[1] + b[3]


def sections_of(page, art, rails, w, h, frames):
    """[(rect, title)]: the layout's frames (and one more section for controls beside them), else what the artwork shows."""
    ctl = controls(page)
    fr = []
    for (x, y, fw, fh), title in frames or []:
        x0, y0, x1, y1 = max(0, x - 3), max(0, y - 3), min(w, x + fw + 3), min(h, y + fh + 3)
        if any(in_rect(c, (x0, y0, x1 - x0, y1 - y0)) for c in ctl):
            fr.append(([x0, y0, x1 - x0, y1 - y0], title))
    if not fr:
        return [(r, "") for r in find_sections(page, art, rails, w, h)]
    rest = [c for c in ctl if not any(in_rect(c, r) for r, _ in fr)]
    if rest:
        x0, y0 = min(c["x"] for c in rest), min(c["y"] for c in rest)
        x1, y1 = max(c["x"] + c["w"] for c in rest), max(c["y"] + c["h"] for c in rest)
        fr.append(([max(0, x0 - 12), max(0, y0 - 12), min(w, x1 + 12) - max(0, x0 - 12), min(h, y1 + 12) - max(0, y0 - 12)], ""))
    return fr


def hexcol(c):
    return "%02x%02x%02x" % tuple(int(v) for v in c[:3])


def pick_colors(arts, tmp, pages):
    a = np.concatenate([np.asarray(i.convert("RGB")).reshape(-1, 3)[::37] for i in arts]).astype(int)
    panel = np.median(a, axis=0)
    lum = a @ np.array([.3, .59, .11])
    sat = a.max(1) - a.min(1)
    ctl = []
    for p in pages:
        for i in p["items"]:
            im = load_png(tmp, i.get("on") or "") if i["kind"] == "btn" else None
            if im:
                q = np.asarray(im).reshape(-1, 4)[::11]
                ctl.append(q[q[:, 3] > 200][:, :3])
    c = np.concatenate(ctl).astype(int) if ctl else a
    c = np.concatenate([c, a[sat > 90]])
    s = c.max(1) - c.min(1)
    vivid = c[(s > 90) & (c.max(1) > 130)]
    if len(vivid) > 20:      # the commonest vivid hue
        hue = np.array([(np.argmax(v) * 2 + (v[np.argsort(v)[1]] > (v.max() + v.min()) / 2)) for v in vivid])
        accent = np.median(vivid[hue == np.bincount(hue).argmax()], axis=0)
    else:
        accent = np.array([232, 134, 43])
    dark = panel @ np.array([.3, .59, .11]) < 128
    bright = a[lum > np.percentile(lum, 99.5)] if dark else a[lum < np.percentile(lum, 0.5)]
    ink = np.median(bright, axis=0) if len(bright) else np.array([235, 235, 230])
    if abs(float((ink - panel) @ np.array([.3, .59, .11]))) < 110:
        ink = np.array([236, 236, 230]) if dark else np.array([24, 24, 26])
    return {"bg": hexcol(panel * 0.6), "panel": hexcol(panel), "ink": hexcol(ink), "dim": hexcol(ink * 0.55 + panel * 0.45), "accent": hexcol(accent)}


def find_plain(pages, arts, panel):
    """A bare piece of the panel, {"tab", "rect"}: its material (brushed metal, paint, grain) fills the space between sections."""
    best = None
    for t, (p, art) in enumerate(zip(pages, arts)):
        a = np.asarray(art.convert("RGB"), dtype=np.float32)
        lum = a @ np.array([.3, .59, .11], dtype=np.float32)
        h, w = lum.shape
        free = np.ones((h, w), dtype=bool)
        for c in controls(p):
            free[max(0, c["y"] - 2):c["y"] + c["h"] + 2, max(0, c["x"] - 2):c["x"] + c["w"] + 2] = False
        for bw, bh in ((220, 90), (150, 60), (90, 40)):
            for y in range(4, h - bh, 10):
                for x in range(4, w - bw, 20):
                    if not free[y:y + bh, x:x + bw].all():
                        continue
                    q = lum[y:y + bh, x:x + bw]
                    off = np.abs(a[y:y + bh, x:x + bw].mean(axis=(0, 1)) - panel).max()
                    if off > 14 or np.abs(q - np.median(q)).max() > 45:      # another colour, or something printed on it
                        continue
                    slope = max(abs(q[:, :10].mean() - q[:, -10:].mean()), abs(q[:10].mean() - q[-10:].mean()))
                    score = off + 3 * slope - min(8, q.std()) + (0 if bw == 220 else 6 if bw == 150 else 12)
                    if best is None or score < best[0]:
                        best = (score, {"tab": t, "rect": [x, y, bw, bh]})
    return best and best[1]


def slug(s):
    return re.sub(r"[^a-z0-9]+", "-", s.lower()).strip("-") or "tab"


def in_rect(i, r):
    cx, cy = i["x"] + i["w"] / 2, i["y"] + i["h"] / 2
    return r[0] <= cx < r[0] + r[2] and r[1] <= cy < r[1] + r[3]


def unprinted(art, r):
    """Is the artwork under a section one flat colour (its controls are drawn by the skin, and nothing says what they belong to)?"""
    a = np.asarray(art.crop((r[0], r[1], r[0] + r[2], r[1] + r[3])).convert("L"), dtype=np.int16)
    return bool((np.abs(a - np.median(a)) <= 3).mean() > 0.97)


def trim_cheeks(art, r, page):
    """A strip of metal or wood down the side of some tabs only (the first and the last, say) would stand in the middle of the whole
    panel: left out of the section."""
    a = np.asarray(art.convert("RGB"), dtype=np.float32)[r[1] + r[3] // 5:r[1] + r[3] * 4 // 5]
    panel = np.median(a[:, r[0]:r[0] + r[2]].reshape(-1, 3), axis=0)
    x0, x1 = r[0], r[0] + r[2]
    off = np.abs(np.median(a, axis=0) - panel).max(1) > 45
    left = next((n for n in range(41) if not off[min(n, len(off) - 1)]), 0) if x0 == 0 else 0
    right = next((n for n in range(41) if not off[len(off) - 1 - n]), 0) if x1 == a.shape[1] else 0
    left, right = (n + 1 if 5 <= n <= 40 else 0 for n in (left, right))
    if any(in_rect(c, r) and (c["x"] < x0 + left or c["x"] + c["w"] > x1 - right) for c in controls(page)):
        return r
    return [x0 + left, r[1], x1 - right - x0 - left, r[3]]


def save_plan(plan, path):
    text = json.dumps(plan, indent=1)
    text = re.sub(r"\[\s+([^\[\]{}]*?)\s+\]", lambda m: "[" + re.sub(r"\s*\n\s*", " ", m.group(1)) + "]", text)
    open(path, "w").write(text + "\n")


def propose(skin, params_h, out, tabs=False):
    params = read_params(params_h)
    with tempfile.TemporaryDirectory() as tmp:
        w, h, pages = read_skin(skin, tmp)
        arts = [still(p, w, h, tmp) for p in pages]
        rails = find_rails([a for a, p in zip(arts, pages) if not p["repeat"]])
        seen = dict(rails, header=header_of([a for a, p in zip(arts, pages) if not p["repeat"]], rails, pages))
        frames = layout_frames(params_h, len(pages)) or [None] * len(pages)
        sections, settings, hidden, order = {}, [], [], []
        screen = set().union(*[p["screen"] for p in pages])
        for t, (p, art) in enumerate(zip(pages, arts)):
            if p["repeat"]:
                continue
            keys = [params[i]["key"] for i in dict.fromkeys(c["param"] for c in controls(p)) if i < len(params)]
            always = {c["param"] for c in controls(p) if not c["cond"]}      # not a drawn keyboard that opens over the page
            if SETTINGS_TAB.search(p["name"]):
                settings += ["# " + p["name"]] + [k for k in keys if k not in settings]
                continue
            if PRESET_TAB.search(p["name"]) and len(always) <= 12:
                hidden += keys + [params[f]["key"] for f in sorted({f for i in p["items"] for f, _ in i["cond"]}) if f < len(params) and params[f]["key"] not in keys]
                continue
            found = sections_of(p, art, seen, w, h, frames[t]) if not tabs else [([rails["left"], rails["top"], w - rails["left"] - rails["right"], h - rails["top"] - rails["bottom"]], p["name"])]
            for n, (r, title) in enumerate(found):
                name = slug(title) if title else slug(p["name"]) + ("-%d" % (n + 1) if len(found) > 1 else "")
                while name in sections:
                    name += "b"
                sections[name] = {"tab": t, "rect": trim_cheeks(art, r, p)}
                if len(found) == 1 and not tabs and unprinted(art, r):
                    sections[name]["title"] = p["name"]
                order.append(name)
        colors = pick_colors([arts[s["tab"]] for s in sections.values()] or arts, tmp, pages)
        plan = {"view": 1280, "gap": 0, "colors": colors, "plain": find_plain(pages, arts, np.array([int(colors["panel"][i:i + 2], 16) for i in (0, 2, 4)])), "rails": rails,
                "sections": sections, "pages": [{"name": pages[sections[n]["tab"]]["name"], "rows": [[n]]} for n in order] if tabs else [{"name": "MAIN", "rows": pack(order, sections)}], "settings": settings,
                "hidden": hidden + [params[i]["key"] for i in sorted(screen) if i < len(params)], "presets": True}
        if any("title" in s for s in sections.values()):
            plan["gap"] = 12
            plan["pages"][0]["rows"] = pack(order, sections)
        if sections:          # open as large as a laptop screen shows whole
            pw, ph, _ = layout_page(plan["pages"][0], plan, 1.5)
            plan["view"] = int(max(960, min(1440, (OPEN_H - 40) * pw / ph)) // 20 * 20)
        shown_on = {params[c["param"]]["key"] for s in sections.values() for c in controls(pages[s["tab"]]) if c["param"] < len(params) and in_rect(c, s["rect"])}
        plan["settings"] = [k for k in settings if k not in shown_on]
        missing = coverage(plan, params, pages)[0]
        spare = [k for k in missing if re.match(r"(reserved|unused|spare)", k, re.I)]
        plan["hidden"] += spare
        missing = [k for k in missing if k not in spare]
        if missing:       # on no tab at all, or only where no section reaches: offered as settings
            plan["settings"] += ["# MORE"] + missing
    save_plan(plan, out)
    print("%s: %d sections from %d tabs, %d settings, %d hidden" % (out, len(sections), len(pages), len([s for s in plan["settings"] if s[0] != "#"]), len(plan["hidden"])))
    if missing:
        print("not on any section, put under settings (\"# MORE\"): " + ", ".join(missing))


def pack(order, sections, gap=0):
    """Reading order kept: split into rows, and short neighbours into stacks, so that every row can fill the panel's width with all
    the artwork at nearly one scale, on a panel near 16:10."""
    if not order:
        return []
    rect = {n: [0, 0] + list(natural(sections[n], 1.5)) for n in order}

    def columns(names):       # every way to group a row's sections into columns of up to three
        if not names:
            yield []
        for k in range(1, min(3, len(names)) + 1):
            for rest in columns(names[k:]):
                yield [names[:k]] + rest

    def row_cost(names, width):
        best = (float("inf"), None)
        for cols in columns(names):
            cost = 0.0
            slope = [sum(rect[n][3] / rect[n][2] for n in c) for c in cols]
            high = width / sum(1 / b for b in slope)
            for c, b in zip(cols, slope):
                if len(c) > 1:       # a stack of unrelated things reads worse than a row
                    cost += 0.004 * (len(c) - 1) if len({sections[n]["tab"] for n in c}) == 1 else 0.03 * (len(c) - 1)
                for n in c:
                    k = np.log(high / b / rect[n][2])
                    cost += 2 * k ** 2 * (rect[n][2] * rect[n][3] / area) ** 0.3 + 6 * max(0, k - np.log(BIGGEST), np.log(0.62) - k)
            if cost < best[0]:
                best = (cost, cols, high)
        return best
    area = sum(r[2] * r[3] for r in rect.values())
    best = None
    for aspect in np.linspace(1.3, 3.2, 14):
        width = (area * aspect) ** 0.5
        done = [(0.0, [], 0.0)]
        for end in range(1, len(order) + 1):       # the best rows for the first `end` sections
            tries = []
            for start in range(max(0, end - 8), end):
                c = row_cost(order[start:end], width)
                tries.append((done[start][0] + c[0], done[start][1] + [c[1]], done[start][2] + c[2]))
            done.append(min(tries, key=lambda t: t[0]))
        cost = done[-1][0] + 1.5 * np.log(width / done[-1][2] / 1.7) ** 2      # a screen is wide
        if best is None or cost < best[0]:
            best = (cost, done[-1][1])
    return [[c if len(c) > 1 else c[0] for c in r] for r in best[1]]


# ---- checking ------------------------------------------------------------------------------------------------------------
def flat_names(rows):
    return [n for r in rows for c in r for n in (c if isinstance(c, list) else [c])]


def section_params(sec, pages):
    if "redraw" in sec:
        return None
    return [c["param"] for c in controls(pages[sec["tab"]]) if in_rect(c, sec["rect"])]


def coverage(plan, params, pages):
    """-> (keys placed nowhere, keys placed twice, section keys unknown, controls cut by a section's edge)"""
    idx = {p["key"]: i for i, p in enumerate(params)}
    placed, unknown, cut = {}, [], []

    def put(i, where):
        placed.setdefault(i, set()).add(where)
    for name in flat_names([r for pg in plan["pages"] for r in pg["rows"]]):
        s = plan["sections"].get(name)
        if s is None:
            unknown.append("section " + name)
            continue
        drop = {idx.get(k) for k in s.get("drop", [])}
        if "rect" not in s:
            for k in s.get("redraw") or [q for r in s["controls"] for k in r if k for q in k.split("+")]:
                put(idx[k], name) if k in idx else unknown.append(k)
            continue
        r = s["rect"]
        for c in controls(pages[s["tab"]]):
            if c["param"] in drop:
                continue
            if in_rect(c, r):
                put(c["param"], name)
                over = max(r[0] - c["x"], c["x"] + c["w"] - r[0] - r[2], r[1] - c["y"], c["y"] + c["h"] - r[1] - r[3])
                if c["kind"] != "label" and over > 6:
                    cut.append("%s in %s (%d px)" % (params[c["param"]]["key"], name, over))
    for k in plan.get("settings", []) + plan.get("hidden", []):
        if not k.startswith("#"):
            put(idx[k], "settings") if k in idx else unknown.append(k)
    missing = [p["key"] for i, p in enumerate(params) if i not in placed and p["popup_of"] < 0]
    twice = ["%s (%s)" % (params[i]["key"], ", ".join(sorted(v))) for i, v in placed.items() if len(v) > 1]
    return missing, twice, unknown, cut


def load_plan(path):
    plan = json.load(open(path))
    bad = set(plan) - PLAN_KEYS
    for n, s in plan.get("sections", {}).items():
        bad |= {"%s.%s" % (n, k) for k in set(s) - SECTION_KEYS}
        if sum(k in s for k in ("redraw", "rect", "controls")) != 1:
            sys.exit('%s: section %s needs one of "tab" and "rect", "controls", or "redraw"' % (path, n))
    if bad:
        sys.exit("%s: unknown keys: %s" % (path, ", ".join(sorted(bad))))
    return plan


def check(plan, params, pages):
    """Prints problems; True when the panel may be built. A missing control is an error: nothing gets lost on the way."""
    missing, twice, unknown, cut = coverage(plan, params, pages)
    unused = set(plan["sections"]) - set(flat_names([r for p in plan["pages"] for r in p["rows"]]))
    for what, l in (("error: no such section or parameter", unknown),
                    ('error: placed nowhere (a section, "settings" or "hidden")', missing), ("warning: placed twice", twice),
                    ("warning: cut by the section's edge", cut), ("warning: section not on any page", sorted(unused))):
        if l:
            print("%s: %s" % (what, ", ".join(l)))
    return not unknown and not missing


# ---- composing -----------------------------------------------------------------------------------------------------------
class Out:
    def __init__(self, tmp, folder):
        self.tmp, self.folder, self.lines, self.images = tmp, folder, [], set()

    def image(self, name):
        if name:
            self.images.add(os.path.basename(name))
        return os.path.basename(name)

    def add(self, what, **f):
        self.lines.append("\t".join([what] + ["%s=%s" % (k.rstrip("_"), desktop_skin.clean(v)) for k, v in f.items() if v is not None]))


def natural(sec, unit):
    """A section's own size in panel pixels."""
    if "controls" in sec:
        return sec["size"][0] * unit, sec["size"][1] * unit
    if "redraw" in sec:
        n = len(sec["redraw"])
        cols = sec.get("cols") or min(n, 4)
        rows = -(-n // cols)
        return (cols * CELL_W + 2 * PAD) * unit, (rows * CELL_H + (TITLE_H if sec.get("title") else 0) + 2 * PAD) * unit
    if sec.get("title"):
        return sec["rect"][2] + 2 * CARD_PAD, sec["rect"][3] + CARD_TITLE + CARD_PAD
    return sec["rect"][2], sec["rect"][3]


def layout_page(page, plan, unit, width=None):
    """-> (width, height, [(section name, x, y, w, h)]). Every row fills the width: a row's artwork is scaled to one height, stacks
    to one width, and redrawn sections keep their size and take what is left. Without a width: the one that leaves artwork at about
    its own scale."""
    gap, secs = plan.get("gap", 0), plan["sections"]
    rows = [[c if isinstance(c, list) else [c] for c in r] for r in page["rows"]]
    size = {n: natural(secs[n], unit) for r in rows for c in r for n in c}
    drawn = lambda n: "rect" not in secs[n]

    def solve(row, W):       # a column's width is (high - fixed) / slope when it has artwork, else its own
        room, slope, fixed = W - gap * (len(row) - 1), [], []
        for c in row:
            slope.append(sum(size[n][1] / size[n][0] for n in c if not drawn(n)))
            fixed.append(sum(size[n][1] for n in c if drawn(n)) + gap * (len(c) - 1))
        free = sum(max(size[n][0] for n in c) for c, b in zip(row, slope) if not b)
        art = [(b, f) for b, f in zip(slope, fixed) if b]
        if not art:
            return max(fixed), [max(size[n][0] for n in c) * room / free for c in row]
        high = (room - free + sum(f / b for b, f in art)) / sum(1 / b for b, _ in art)
        big = min(BIGGEST * max(size[n][0] for n in c) * b + f for c, b, f in zip(row, slope, fixed) if b)
        high = max(min(high, big), max([f for b, f in zip(slope, fixed) if not b] + [0]))
        ws = [(high - f) / b if b else max(size[n][0] for n in c) for c, b, f in zip(row, slope, fixed)]
        # what artwork at its largest leaves over goes to the redrawn sections, or between the columns
        spare = room - sum(ws)
        if spare > 0 and free:
            ws = [w if b else w * (free + spare) / free for w, b in zip(ws, slope)]
        return high, ws

    def off_scale(W):
        cost = 0
        for r in rows:
            for c, w in zip(r, solve(r, W)[1]):
                cost += sum(np.log(max(w, 1) / size[n][0]) ** 2 * size[n][0] * size[n][1] for n in c if not drawn(n))
        return cost
    if width is None:
        least = max(sum(max(size[n][0] for n in c) * (1 if any(drawn(n) for n in c) else 0.5) for c in r) + gap * (len(r) - 1) for r in rows)
        most = max(sum(max(size[n][0] for n in c) for c in r) + gap * (len(r) - 1) for r in rows)
        width = least if all(drawn(n) for n in size) else min(np.linspace(least, max(least, most) * 1.2, 120), key=off_scale)
    out, y = [], 0
    for r in rows:
        high, ws = solve(r, width)
        space = max(0, width - gap * (len(r) - 1) - sum(ws)) / len(r)
        x = 0
        for c, cw in zip(r, ws):
            hs = [size[n][1] if drawn(n) else cw * size[n][1] / size[n][0] for n in c]
            extra = max(0, high - sum(hs) - gap * (len(c) - 1))
            stretch = [n for n in c if drawn(n)]
            yy = y + (0 if stretch else extra / 2)
            for n, hh in zip(c, hs):
                hh += extra / len(stretch) if drawn(n) else 0
                out.append((n, x + space / 2, yy, cw, hh))
                yy += hh + gap
            x += cw + space + gap
        y += high + gap
    return width, y - gap, out


def split_rails(art, rails, rgb):
    """What every tab repeats is a frame (wood, metal) and, inside it, bare panel (a margin, the heading's band). -> the frame alone,
    and the margin to leave inside it: that part is panel, under the one light."""
    a = np.asarray(art, dtype=np.float32)
    h, w = a.shape[:2]
    frame, margin = dict(rails), {}
    mid = {"top": a[:, w // 4:w * 3 // 4], "left": a[h // 4:h * 3 // 4].transpose(1, 0, 2)}
    for side in ("top", "bottom", "left", "right"):
        lines = mid["top" if side in ("top", "bottom") else "left"]
        lines = (lines if side in ("top", "left") else lines[::-1])[:rails[side]]
        med = np.median(lines, axis=1) if len(lines) else np.zeros((0, 3))
        k = len(med)
        while k and np.abs(med[k - 1] - rgb).max() < 45 and np.ptp(med[k - 1] - rgb) < 14:
            k -= 1
        k = 0 if k < 4 else k
        frame[side], margin[side] = k, min(rails[side] - k, 22)
    return frame, margin


def tiled(strip, size, axis):
    """strip stretched along itself to fill size, or repeated, every other one mirrored, when that is too far for its grain."""
    if strip.size[axis] < size[axis] <= 2.6 * strip.size[axis]:
        return strip.resize(size, Image.LANCZOS)
    out = Image.new("RGB", size)
    pos, flip = 0, False
    while pos < size[axis]:
        s = strip.transpose(Image.FLIP_LEFT_RIGHT if axis == 0 else Image.FLIP_TOP_BOTTOM) if flip else strip
        out.paste(s, (pos, 0) if axis == 0 else (0, pos))
        pos += strip.size[axis]
        flip = not flip
    return out


def card(bg, box, title, k, col):
    """A thin frame with the title in it, printed on the panel."""
    d = ImageDraw.Draw(bg)
    mix = tuple((int(col["panel"][i:i + 2], 16) * 2 + int(col["dim"][i:i + 2], 16)) // 3 for i in (0, 2, 4))
    d.rounded_rectangle([box[0] + 2, box[1] + 2, box[2] - 3, box[3] - 3], radius=10 * k, outline=mix, width=max(2, round(2 * k)))
    font = ImageFont.truetype(os.path.join(FONTS, "TitilliumWeb-Bold.ttf"), max(12, round(24 * k)))
    if title:
        d.text((box[0] + CARD_PAD * k, box[1] + 26 * k), title.upper(), font=font, fill="#" + col["ink"], anchor="lm")


def compose(plan, params, w, h, pages, tmp, folder):
    idx = {p["key"]: i for i, p in enumerate(params)}
    out = Out(tmp, folder)
    col = dict({"bg": "101012", "panel": "1a1a1c", "ink": "ecece6", "dim": "8c8c88", "accent": "e8862b"}, **plan.get("colors", {}))
    rails = dict({"tab": 0, "top": 0, "bottom": 0, "left": 0, "right": 0}, **plan.get("rails", {}))
    view = plan.get("view", 1280)
    rgb = tuple(int(col["panel"][i:i + 2], 16) for i in (0, 2, 4))
    arts, lifted, seen = {}, {}, set()
    art = lambda t: arts[t] if t in arts else arts.setdefault(t, still(pages[t], w, h, tmp).convert("RGB"))
    rails, margin = split_rails(art(rails["tab"]), rails, rgb)
    wx, wy = margin["left"] + margin["right"], margin["top"] + margin["bottom"]
    parts = {}
    if any("controls" in s for s in plan["sections"].values()):
        parts = loose_parts(pages, art, rails, rgb, lifted, params, tmp)
        desktop_arrange.settle(parts)
        for n, s in plan["sections"].items():
            for k in [q for r in s.get("controls", []) for k in r if k for q in k.split("+") if q not in parts]:
                sys.exit("%s in %s is on no MPC tab: put it in a section with \"redraw\", or in \"settings\"" % (k, n))
            if "controls" in s:
                s["size"] = desktop_arrange.natural(s, parts, text_width)
    # the unit (panel pixels per screen pixel) depends on the panel's width, which depends on redrawn sections: settle it
    unit = 1.5
    fresh = all("rect" not in s for s in plan["sections"].values())       # nothing to scale: the unit is free, and the window as wide as asked
    if fresh:
        unit = 1.75
    for _ in range(8):
        wide = max(layout_page(p, plan, unit)[0] for p in plan["pages"])
        if fresh:
            wide = max(wide, view * unit - rails["left"] - rails["right"] - wx)
            view = int(round((wide + rails["left"] + rails["right"] + wx) / unit))
        size = [layout_page(p, plan, unit, wide) for p in plan["pages"]]
        pw = wide + rails["left"] + rails["right"] + wx
        unit = pw / view
    ph = max(s[1] for s in size) + rails["top"] + rails["bottom"] + wy
    PW, PH = int(round(pw)), int(round(ph))
    out.lines.append("mpcskin\t2")
    out.add("size", w=PW, h=PH, view=view)
    out.add("theme", **{k: "ff" + col[k].lower() for k in ("bg", "panel", "ink", "dim", "accent")})
    out.add("bar", presets=int(bool(plan.get("presets", True))))
    for k in plan.get("settings", []):
        out.add("heading", text=k[1:].strip()) if k.startswith("#") else out.add("setting", param=idx[k])
    crop = lambda t, r: art(t).crop((r[0], r[1], r[0] + r[2], r[1] + r[3]))
    pic = lambda a, size: np.stack([np.asarray(Image.fromarray(a[..., c]).resize(size, Image.LANCZOS)) for c in range(a.shape[2])], 2)

    def emit(i, t, to, k):
        """One of the skin's items at its new place."""
        for src in {i.get("src"), i.get("on"), i.get("off")} - {None, ""} - seen:       # once: its picture without the old panel
            seen.add(src)
            im = load_png(tmp, src)
            cut = im and desktop_light.cut_out(im, i["frames"] if i["kind"] == "film" else 1, crop(t, [i[q] for q in "xywh"]), rgb)
            if cut:
                cut.save(os.path.join(tmp, src))
        d = {f: int(round(v)) for f, v in (("x", to(i["x"], i["y"])[0]), ("y", to(i["x"], i["y"])[1]), ("w", i["w"] * k), ("h", i["h"] * k))}
        cond = ",".join("%d:%d" % c for c in i["cond"]) or None
        if i["kind"] == "img":
            out.add("img", **d, src=out.image(i["src"]), if_=cond)
        elif i["kind"] == "film":
            out.add("film", **d, src=out.image(i["src"]), param=i["param"], frames=i["frames"], if_=cond)
        elif i["kind"] == "btn":
            out.add("btn", **d, on=out.image(i["on"]), off=out.image(i["off"]), param=i["param"], id=i["id"], n=i["n"], if_=cond)
        elif i["kind"] == "label":
            out.add("label", **d, param=i["param"], kind_=i["lkind"], text=i["text"], just=i["just"],
                    upper=i["upper"], colour=i["colour"], size="%g" % (float(i["size"]) * k), style=i["style"], if_=cond)
        else:
            out.add("hit", **d, param=i["param"], mode=i["mode"], id=i["id"], n=i["n"], if_=cond)

    for n, (page, (sw, sh, places)) in enumerate(zip(plan["pages"], size)):
        # the bare panel in one piece; what the tabs print on it goes on top, and one light over everything (desktop_light.py)
        flat = np.empty((PH, PW, 3), dtype=np.float32)
        flat[:] = rgb
        face = flat * (desktop_light.surface(crop(plan["plain"]["tab"], plan["plain"]["rect"]), (PW, PH), rgb) if plan.get("plain") else 1)
        ink = Image.new("RGBA", (PW, PH), (0, 0, 0, 0))      # frames, titles and dividers of our own
        ox = rails["left"] + margin["left"] + (PW - rails["left"] - rails["right"] - wx - sw) / 2
        oy = rails["top"] + margin["top"]
        out.add("tab", name=page["name"])
        bgname = "panel%d.png" % (n + 1)
        out.add("img", x=0, y=0, w=PW, h=PH, src=bgname)
        for name, x, y, sw_, sh_ in places:
            sec = plan["sections"][name]
            X, Y = ox + x, oy + y
            if "controls" in sec:
                module(face, flat, ink, out, sec, parts, lifted, (X, Y, sw_, sh_), plan.get("frames", "box"), unit, col, emit, tmp)
                continue
            if "redraw" in sec:
                card(ink, (X, Y, X + sw_, Y + sh_), sec.get("title", ""), unit * .72, col)
                redraw(out, dict(sec, ink=col["ink"]), params, idx, X, Y, sw_, sh_, unit, pages)
                continue
            t, r = sec["tab"], sec["rect"]
            if t not in lifted:
                lifted[t] = desktop_light.lift(art(t), rails, rgb)
            k = sw_ / natural(sec, unit)[0]
            if sec.get("title"):
                card(ink, (X, Y, X + sw_, Y + sh_), sec["title"], k, col)
                X, Y = X + CARD_PAD * k, Y + CARD_TITLE * k
            box = (int(round(X)), int(round(Y)), int(round(X + r[2] * k)), int(round(Y + r[3] * k)))
            paint, cover = (pic(q[r[1]:r[1] + r[3], r[0]:r[0] + r[2]], (box[2] - box[0], box[3] - box[1])) for q in lifted[t])
            cover = desktop_light.drop_edges(paint, np.clip(cover, 0, 1))
            fy, fx = max(0, -box[1]), max(0, -box[0])
            y1, x1 = min(PH, box[3]), min(PW, box[2])
            at = np.s_[box[1] + fy:y1, box[0] + fx:x1]
            paint, cover = paint[fy:y1 - box[1], fx:x1 - box[0]], cover[fy:y1 - box[1], fx:x1 - box[0]]
            face[at] = face[at] * (1 - cover) + np.maximum((flat[at] + 1) * np.maximum(paint, 0) - 1, 0) * cover
            drop = {idx[q] for q in sec.get("drop", [])}
            for i in pages[t]["items"]:
                if (i["kind"] == "img" and not i["cond"]) or i.get("param", -1) in drop or not in_rect(i, r):
                    continue
                emit(i, t, lambda x, y: (X + (x - r[0]) * k, Y + (y - r[1]) * k), k)
        if plan.get("divider"):
            tab_of = lambda q: plan["sections"][q].get("tab", -1)
            for (a, ax, ay, aw, ah), (b, bx, by, bw, bh) in zip(places, places[1:]):
                if ay < by + bh and by < ay + ah and bx >= ax + aw - 2 and tab_of(a) != tab_of(b):
                    x, y = ox + (ax + aw + bx) / 2, oy + max(ay, by)
                    ImageDraw.Draw(ink).rectangle([round(x) - 1, round(y + 10 * unit), round(x) + 1, round(y + min(ah, bh) - 10 * unit)], fill="#" + plan["divider"])
        i = np.asarray(ink, dtype=np.float32)
        face = face * (1 - i[..., 3:] / 255) + i[..., :3] * i[..., 3:] / 255
        bg = Image.fromarray(np.clip(desktop_light.shine(face, (PW, PH), rails, rgb, float(plan.get("light", 1))) + .5, 0, 255).astype(np.uint8))
        if any(rails[s] for s in ("top", "bottom", "left", "right")):
            a = art(rails["tab"])
            wood = Image.new("RGB", (PW, PH))
            if rails["left"]:
                wood.paste(tiled(a.crop((0, rails["top"], rails["left"], h - rails["bottom"])), (rails["left"], PH), 1), (0, 0))
            if rails["right"]:
                wood.paste(tiled(a.crop((w - rails["right"], rails["top"], w, h - rails["bottom"])), (rails["right"], PH), 1), (PW - rails["right"], 0))
            m0, m1 = (rails["left"] * 3 // 2 + 8, w - rails["right"] * 3 // 2 - 8) if rails["left"] or rails["right"] else (0, w)
            for side, top, y in (("top", 0, 0), ("bottom", h - rails["bottom"], PH - rails["bottom"])):       # between the side rails
                if rails[side]:
                    p0, p1 = plainest(a.crop((m0, top, m1, top + rails[side])))
                    wood.paste(tiled(a.crop((m0 + p0, top, m0 + p1, top + rails[side])), (PW - rails["left"] - rails["right"], rails[side]), 0), (rails["left"], y))
            lit = desktop_light.light((PW, PH), dict.fromkeys(("top", "bottom", "left", "right"), 0), .7 * float(plan.get("light", 1)))
            wood = Image.fromarray(np.clip(np.asarray(wood, dtype=np.float32) * lit, 0, 255).astype(np.uint8))
            wood.paste(bg.crop((rails["left"], rails["top"], PW - rails["right"], PH - rails["bottom"])), (rails["left"], rails["top"]))
            bg = wood
        bg.save(os.path.join(folder, bgname))
    for im in sorted(out.images):
        src = os.path.join(tmp, im)
        if os.path.exists(src):
            shutil.copyfile(src, os.path.join(folder, im))
        else:
            print("warning: %s is missing" % im)
    open(os.path.join(folder, "desktop.skin"), "w", encoding="utf-8").write("\n".join(out.lines) + "\n")
    print("desktop panel: %d page(s), %d x %d, %d sections, opens %d px wide" % (len(plan["pages"]), PW, PH, sum(len(s[2]) for s in size), view))


def text_width(text, size=11.5):
    return ImageFont.truetype(os.path.join(FONTS, "TitilliumWeb-SemiBold.ttf"), 40).getlength(text) * size / 40


def loose_parts(pages, art, rails, rgb, lifted, params, tmp):
    """Every control of every tab that is shown: {key: desktop_arrange.Tile}."""
    def load(name, film=None):
        """A picture; a knob's without the square of old panel in it."""
        im = load_png(tmp, name)
        if film and im:
            x, y, w, h = (film[q] for q in "xywh")
            im = desktop_light.cut_out(im, film["frames"], art(t).crop((x, y, x + w, y + h)), rgb) or im
        return im
    out = {}
    for t, p in enumerate(pages):
        if not p["repeat"]:
            if t not in lifted:
                lifted[t] = desktop_light.lift(art(t), rails, rgb)
            for i, tile in desktop_arrange.tiles(t, p, lifted[t][1], params, load).items():
                out.setdefault(params[i]["key"], tile)
    for key, tile in out.items():
        if tile.kind == "buttons" and not tile.speaks:
            for n, i in enumerate(tile.pictures):
                for f in ("src", "on", "off"):
                    im = i.get(f) and load(i[f], dict(i, frames=1))
                    clean = desktop_arrange.unlettered(im) if im and im.width > 8 else None
                    if clean is not None:
                        i = tile.pictures[n] = dict(i, **{f: "clean_%s_%d_%s.png" % (key, n, f)})
                        Image.fromarray(clean, "RGBA").save(os.path.join(tmp, i[f]))
        if tile.bare is not None:
            Image.fromarray(tile.bare, "RGBA").save(os.path.join(tmp, "bare_%s.png" % key))
            tile.pictures = [dict(i, src="bare_%s.png" % key) if i["kind"] == "film" else i for i in tile.pictures]
    return out


def module(face, flat, ink, out, sec, parts, lifted, box, frames, unit, col, emit, tmp):
    """A section of loose controls: frame, title, and each control with its picture moved and everything around it printed new."""
    A = desktop_arrange
    X, Y, W, H = box
    ri = lambda v: int(round(v))
    d = ImageDraw.Draw(ink)
    face_of = lambda weight, size: ImageFont.truetype(os.path.join(FONTS, "TitilliumWeb-%s.ttf" % weight), max(9, ri(size * unit)))
    font, small, big = face_of("SemiBold", 11.5), face_of("SemiBold", 9.5), face_of("Bold", 14.5)
    ink_, dim = "#" + col["ink"], "#" + col["dim"]
    title = sec.get("title", "").upper()
    if frames == "box":
        x0, y0, x1, y1 = X + 3 * unit, Y + 12 * unit, X + W - 3 * unit, Y + H - 2 * unit
        d.rounded_rectangle([x0, y0, x1, y1], radius=4 * unit, outline=dim, width=max(1, ri(unit)))
        if title:
            tw = d.textlength(title, font=big)
            d.rectangle([X + W / 2 - tw / 2 - 8 * unit, y0 - 2, X + W / 2 + tw / 2 + 8 * unit, y0 + 2 * unit], fill=(0, 0, 0, 0))
    if title:
        d.text((X + W / 2, Y + 12 * unit), title, font=big, fill=ink_, anchor="mm")
    gw, gh, at, side = A.grid(sec, parts, None, text_width)
    cols, rows = max(len(r) for r in sec["controls"]), len(sec["controls"])
    gx = max(0, W / unit - 2 * A.PAD - gw) / cols          # room to spare goes between the controls, not around them
    gy = max(0, H / unit - A.HEAD - A.FOOT - gh) / rows
    marks = []
    for r, line in enumerate(sec["controls"]):
        for c, key in enumerate(line):
            if not key:
                continue
            first = key.split("+")[0]
            t = parts[first]
            cx, cy = X + (A.PAD + at[key][0] + gx * (c + .5)) * unit, Y + (A.HEAD + at[key][1] + gy * (r + .5)) * unit
            if c == next(n for n, q in enumerate(line) if q) and r < len(sec.get("lines", [])):
                d.text((X + (A.PAD + 2) * unit, cy), sec["lines"][r], font=big, fill=ink_, anchor="lm")
            k = t.k * unit
            w, h = t.w * k, t.h * k
            # what the tab prints right under the control: its shadow, a display's glass, a switch's plate and captions
            m = 3 if t.kind in ("display", "field") else 0
            x0, y0, x1, y1 = (max(0, int(t.body[0]) - m), max(0, int(t.body[1]) - m), min(1280, int(t.body[2]) + m), min(628, int(t.body[3]) + m))
            paint, cover = (q[y0:y1, x0:x1].copy() for q in lifted[t.tab])
            if t.glass:           # dark glass can be as dark as the panel: it is no hole
                cover[5:-5, 5:-5] = 1
            if t.print is not None:
                cover *= t.print[y0:y1, x0:x1, None]
            if t.kind == "buttons" and t.drawn and not t.speaks:             # its shadow or plate, but no scraps of the lettering beside it
                cover *= ~desktop_arrange.grow((paint.max(2) > 1.25) & (cover[..., 0] > .1), 3, 3)[..., None]
            if t.kind == "knob":
                yy, xx = np.mgrid[y0:y1, x0:x1]
                cover *= (np.hypot(xx - (t.body[0] + t.body[2]) / 2, yy - (t.body[1] + t.body[3]) / 2) < t.w * .5)[..., None]
            if t.kind != "slider" and (cover > .05).any():
                size = (max(1, ri((x1 - x0) * k)), max(1, ri((y1 - y0) * k)))
                paint, cover = (np.stack([np.asarray(Image.fromarray(q[..., n]).resize(size, Image.LANCZOS)) for n in range(q.shape[2])], 2) for q in (paint, cover))
                cover = np.clip(cover, 0, 1)
                px, py = ri(cx + (x0 - (t.body[0] + t.body[2]) / 2) * k), ri(cy + (y0 - (t.body[1] + t.body[3]) / 2) * k)
                area = np.s_[max(0, py):py + size[1], max(0, px):px + size[0]]
                paint, cover = paint[max(0, -py):, max(0, -px):], cover[max(0, -py):, max(0, -px):]
                fh, fw = face[area].shape[:2]
                paint, cover = paint[:fh, :fw], cover[:fh, :fw]
                face[area] = face[area] * (1 - cover) + np.maximum((flat[area] + 1) * np.maximum(paint, 0) - 1, 0) * cover
            to = lambda a, b: (cx + (a - (t.body[0] + t.body[2]) / 2) * k, cy + (b - (t.body[1] + t.body[3]) / 2) * k)
            for q in key.split("+"):
                for i in parts[q].pictures + parts[q].texts:
                    emit(i, t.tab, to, k)
            opts = t.p["opts"] if len(t.hits) != 1 or t.kind == "knob" else []
            ring = A.RING if t.scale else 0
            up, down = cy - h / 2 - ring * .8 * unit, cy + h / 2 + max(ring * .5, 2) * unit
            level = cy - A.lines_up(line, parts) * unit          # names in a row stand on one line
            up = level if up - level < 16 * unit else up
            if t.scale:
                film = next(i for i in t.items if i["kind"] == "film")
                lo, hi = A.sweep(load_png(tmp, film["src"]), film["frames"])
                n = len(opts) if 2 <= len(opts) <= 12 else 11
                around = len(opts) if 2 <= len(opts) <= 8 and max(len(o) for o in opts) <= 3 else 0
                for q in range(n):
                    a = np.radians(lo + (hi - lo) * q / (n - 1))
                    r0, r1 = w / 2 + 2 * unit, w / 2 + (7 if q in (0, n // 2, n - 1) or opts else 5) * unit
                    sx, sy = np.sin(a), -np.cos(a)
                    if around:
                        d.text((cx + sx * (r0 + 6 * unit), cy + sy * (r0 + 6 * unit)), opts[q].upper(), font=small, fill=ink_, anchor="mm")
                    else:
                        marks.append((cx + sx * r0, cy + sy * r0, cx + sx * r1, cy + sy * r1))
            name = A.caption(key, t.p, sec.get("names"), sec.get("role", ""))
            if name:
                d.text((cx, up - 8 * unit), name, font=font, fill=ink_, anchor="mm")
            if t.kind == "buttons" and not t.captioned and len(t.hits) == len(opts) > 1:
                for b, o in zip(sorted(t.hits, key=lambda i: i["id"]), opts):
                    bx, by = to(b["x"] + b["w"] / 2, b["y"] + b["h"] / 2)
                    if t.h > t.w:
                        d.text((cx + w / 2 + 6 * unit, by), o.upper(), font=small, fill=ink_, anchor="lm")
                    else:
                        d.text((bx, cy + h / 2 + 7 * unit), o.upper(), font=small, fill=ink_, anchor="mm")
            if A.valued(t):
                out.add("label", x=ri(cx - 45 * unit), y=ri(down), w=ri(90 * unit), h=ri(15 * unit), param=t.param, kind_="value", text="", just="c", upper=0,
                        colour="ff" + col["dim"], size="%g" % (16 * unit), style="SemiBold")
            for i in t.hits:
                if t.kind in ("knob", "slider"):
                    out.add("hit", x=ri(cx - w / 2 - 6 * unit), y=ri(cy - h / 2 - 4 * unit), w=ri(w + 12 * unit), h=ri(h + 20 * unit), param=t.param, mode=i["mode"], id=i["id"], n=i["n"])
                else:
                    emit(i, t.tab, to, k)
    if marks:             # thin slanted lines: drawn large and reduced, for even edges
        ox, oy = max(0, ri(X)), max(0, ri(Y))
        big_ = Image.new("L", (4 * ri(W), 4 * ri(H)), 0)
        q = ImageDraw.Draw(big_)
        for a in marks:
            q.line([4 * (v - (oy if n % 2 else ox)) for n, v in enumerate(a)], fill=255, width=ri(4 * unit))
        big_ = big_.resize((ri(W), ri(H)), Image.LANCZOS)
        layer = Image.new("RGBA", big_.size, ink_)
        layer.putalpha(big_)
        ink.alpha_composite(layer, (ox, oy))


def arrange(skin, params_h, plan_path):
    """The plan's artwork sections taken apart and laid out as a new panel; "redraw" sections, settings and the rest stay."""
    params, plan = read_params(params_h), load_plan(plan_path)
    idx = {p["key"]: i for i, p in enumerate(params)}
    col = plan.get("colors", {}).get("panel", "1a1a1c")
    rgb = tuple(int(col[i:i + 2], 16) for i in (0, 2, 4))
    with tempfile.TemporaryDirectory() as tmp:
        w, h, pages = read_skin(skin, tmp)
        arts = {}
        art = lambda t: arts[t] if t in arts else arts.setdefault(t, still(pages[t], w, h, tmp).convert("RGB"))
        rails = dict({"tab": 0, "top": 0, "bottom": 0, "left": 0, "right": 0}, **plan.get("rails", {}))
        parts = loose_parts(pages, art, split_rails(art(rails["tab"]), rails, rgb)[0], rgb, {}, params, tmp)
        keys, near, home, keep, seen = [], {}, {}, {}, set()
        for name in flat_names([r for p in plan["pages"] for r in p["rows"]]):
            s = plan["sections"][name]
            if "redraw" in s:
                keep[name] = s
                continue
            mine = [q for r in s["controls"] for k in r if k for q in k.split("+")] if "controls" in s else \
                [params[c["param"]]["key"] for c in sorted(controls(pages[s["tab"]]), key=lambda c: (c["y"] // 40, c["x"])) if in_rect(c, s["rect"])
                 and params[c["param"]]["key"] not in s.get("drop", [])]
            mine = [k for k in dict.fromkeys(mine) if k in parts and k not in seen]
            aside = [k for k in mine if k in plan.get("settings", []) + plan.get("hidden", []) and not parts[k].hits]        # a lamp for a setting
            mine = [k for k in mine if k not in aside]
            seen |= set(mine)
            for k in list(mine):             # values that share one display are one thing
                same = [q for q in mine if q in parts and k in parts and parts[q].body == parts[k].body]
                if len(same) > 1 and k == same[0]:
                    mine = ["+".join(same) if q == k else q for q in mine if q not in same[1:]]
            for k in mine:
                near[k] = [q for q in mine if q != k]
                home[k] = s.get("title") or (pages[s["tab"]]["name"].upper() if "tab" in s else "")
            keys += mine
        sections, rows = desktop_arrange.arrange(keys, parts, near, home, text_width)
        for name, s in keep.items():
            sections[name] = s
            rows[-1].append(name)
        plan["sections"], plan["pages"], plan["gap"] = sections, [{"name": "MAIN", "rows": rows}], 4
        plan.pop("divider", None)
        for s in sections.values():
            if "controls" in s:
                s["size"] = desktop_arrange.natural(s, parts, text_width)
        pw, ph, _ = layout_page(plan["pages"][0], plan, 1)
        for s in sections.values():
            s.pop("size", None)
        plan["view"] = int(-(-(pw + 40) // 20) * 20)
    save_plan(plan, plan_path)
    print("%s: %d controls in %d modules" % (plan_path, len(keys), sum("controls" in s for s in sections.values())))


def redraw(out, sec, params, idx, X, Y, W, H, unit, pages):
    """A section drawn by the editor itself (panel_ui.h "widget"): a grid of controls, sharp at any zoom.
    A knob or slider the skin has a picture for keeps it, so the section looks like the rest of the panel."""
    ri = lambda v: int(round(v))
    films = {i["param"]: i for t in pages for i in sorted(reversed(t["items"]), key=lambda i: i.get("frames") or 0) if i["kind"] == "film" and not i["cond"] and i["w"] <= 1.6 * i["h"]}
    keys = sec["redraw"]
    cols = sec.get("cols") or min(len(keys), 4)
    rows = -(-len(keys) // cols)
    top = PAD * unit + (TITLE_H * unit if sec.get("title") else 0)
    cw, ch = (W - 2 * PAD * unit) / cols, min((H - top - PAD * unit) / rows, 1.35 * CELL_H * unit)
    y0 = Y + top + (H - top - PAD * unit - ch * rows) / 2
    for n, k in enumerate(keys):
        p = params[idx[k]]
        kind = ("readout" if p["readout"] else "push" if p["momentary"] or p["step"] else "switch" if len(p["opts"]) == 2 and {o.lower() for o in p["opts"]} <= {"off", "on"}
                else "list" if p["opts"] else "knob")
        film = films.get(idx[k]) if kind == "knob" else None
        if film:
            cx, cy = X + PAD * unit + (n % cols + .5) * cw, y0 + (n // cols) * ch
            q = min(1, 54 * unit / film["h"], cw / film["w"])
            text = dict(x=ri(cx - cw / 2), w=ri(cw), h=ri(17 * unit), param=idx[k], just="c", upper=0, style="SemiBold", size="%g" % (12.5 * unit))
            out.add("label", **dict(text, y=ri(cy + 3 * unit)), kind_="name", text=p["name"], colour="ff" + sec["ink"])
            out.add("film", x=ri(cx - film["w"] * q / 2), y=ri(cy + 50 * unit - film["h"] * q / 2), w=ri(film["w"] * q), h=ri(film["h"] * q), src=out.image(film["src"]), param=idx[k], frames=film["frames"])
            out.add("label", **dict(text, y=ri(cy + 79 * unit)), kind_="value", text="", colour="ff" + sec["ink"])
            out.add("hit", x=ri(cx - cw / 2), y=ri(cy + 20 * unit), w=ri(cw), h=ri(76 * unit), param=idx[k], mode="drag", id=0, n=0)
            continue
        out.add("widget", x=ri(X + PAD * unit + (n % cols) * cw), y=ri(y0 + (n // cols) * ch), w=ri(cw), h=ri(ch), param=idx[k], mode=kind,
                text=p["name"], id=int(p["min"] < 0 < p["max"] and abs(p["min"] + p["max"]) < 1e-6))


def build(skin, params_h, plan_path, folder):
    params, plan = read_params(params_h), load_plan(plan_path)
    with tempfile.TemporaryDirectory() as tmp:
        w, h, pages = read_skin(skin, tmp)
        if not check(plan, params, pages):
            sys.exit("%s: not built" % plan_path)
        shutil.rmtree(folder, ignore_errors=True)
        os.makedirs(folder)
        compose(plan, params, w, h, pages, tmp, folder)


def preview(skin, params_h, plan_path, png, args):
    """build into a temporary folder and draw it with the plugin window's own code (tools/panel_preview.c)."""
    with tempfile.TemporaryDirectory() as tmp:
        folder, exe = os.path.join(tmp, "skin"), os.path.join(tmp, "preview")
        build(skin, params_h, plan_path, folder)
        for f in ("Regular", "SemiBold", "Bold"):
            shutil.copy(os.path.join(FONTS, "TitilliumWeb-%s.ttf" % f), folder)
        subprocess.check_call([os.environ.get("CC", "cc"), "-O2", "-w", "-std=gnu11", "-I" + os.path.join(TOOLS, "..", "wrapper"), "-I" + os.path.dirname(os.path.abspath(params_h)),
                               os.path.join(TOOLS, "panel_preview.c"), "-lm", "-o", exe])
        subprocess.check_call([exe, folder, png] + args)


def sheet(skin, params_h, out, plan_path=None):
    """Every tab at its defaults with the plan's sections (or the ones propose would find) outlined: what to look at when editing."""
    params = read_params(params_h)
    plan = load_plan(plan_path) if plan_path else None
    font = ImageFont.truetype(os.path.join(FONTS, "TitilliumWeb-Bold.ttf"), 26)
    with tempfile.TemporaryDirectory() as tmp:
        w, h, pages = read_skin(skin, tmp)
        arts = [still(p, w, h, tmp) for p in pages if not p["repeat"]]
        rails = find_rails(arts)
        rails["header"] = header_of(arts, rails, pages)
        frames = layout_frames(params_h, len(pages)) or [None] * len(pages)
        cols = 2
        cell = (w // 2 + 8, h // 2 + 26)
        im = Image.new("RGB", (cols * cell[0], -(-len(pages) // cols) * cell[1]), (40, 40, 46))
        for t, p in enumerate(pages):
            pic = render(p, w, h, tmp, params).convert("RGB")
            d = ImageDraw.Draw(pic)
            secs = ({n: s["rect"] for n, s in plan["sections"].items() if s.get("tab") == t} if plan
                    else {title or str(n + 1): r for n, (r, title) in enumerate(sections_of(p, still(p, w, h, tmp), rails, w, h, frames[t]))})
            for n, r in secs.items():
                d.rectangle([r[0] + 2, r[1] + 2, r[0] + r[2] - 3, r[1] + r[3] - 3], outline=(255, 0, 200), width=4)
                tw = d.textlength(n, font=font)
                d.rectangle([r[0] + 6, r[1] + 6, r[0] + 18 + tw, r[1] + 40], fill=(255, 0, 200))
                d.text((r[0] + 12, r[1] + 4), n, font=font, fill=(255, 255, 255))
            x, y = (t % cols) * cell[0] + 4, (t // cols) * cell[1]
            ImageDraw.Draw(im).text((x, y - 4), "tab %d  %s%s" % (t, p["name"], "  (repeats an earlier tab)" if p["repeat"] else ""), font=font.font_variant(size=20), fill=(255, 255, 255))
            im.paste(pic.resize((w // 2, h // 2), Image.LANCZOS), (x, y + 24))
        im.save(out)
    print(out)


def main(a):
    if len(a) >= 4 and a[0] == "propose":
        propose(*a[1:4], tabs="--tabs" in a[4:])
    elif len(a) == 4 and a[0] == "arrange":
        arrange(*a[1:4])
    elif len(a) >= 5 and a[0] == "preview":
        preview(*a[1:5], a[5:])
    elif len(a) >= 4 and a[0] == "sheet":
        sheet(*a[1:5])
    elif len(a) == 4 and a[0] == "check":
        params, plan = read_params(a[2]), load_plan(a[3])
        with tempfile.TemporaryDirectory() as tmp:
            ok = check(plan, params, read_skin(a[1], tmp)[2])
        print("ok: every parameter is placed" if ok else "not ok")
        sys.exit(not ok)
    elif len(a) == 5 and a[0] == "build":
        build(*a[1:5])
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main(sys.argv[1:])
