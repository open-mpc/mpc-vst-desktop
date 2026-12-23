#!/usr/bin/env python3
"""Lay a plugin's controls out afresh, as a synthesizer's front panel and not as MPC pages (used by desktop_panel.py arrange and build;
docs/DESKTOP_PANEL.md, "A new layout").

On an MPC a page holds what fits 1280 x 628 and six or eight Q-Links, so one filter may be spread over two tabs and an unrelated knob
fills a hole. Here every control is a loose part: Tile takes its picture (knob, switch, display) off the tab; names, scales and values
are printed new, in one hand and one size. arrange() sorts the parts by what they do into modules, in the order the sound takes.
All sizes are screen pixels at 100 %.
"""
import re

import numpy as np

KNOB, BIG = 52, 64                       # a knob, and one the skin draws larger
SLIDER_H, SLIDER_W, WIDE = 118, 96, 330  # an upright slider's height, a lying one's width, a display's width
NAME, VALUE = 18, 17                     # the lines above and below a control
GAP_X, GAP_Y, CELL = 12, 10, 66          # between cells, and the least width of one
PAD, HEAD, FOOT = 14, 34, 12             # inside a module's frame
RING = 13                                # room for the scale around a knob


# ---- controls as loose parts ------------------------------------------------------------------------------------------
def label(mask):
    """Connected areas of a mask (8 neighbours): (labels, 0 = none; [[x0, y0, x1, y1]] by label - 1)."""
    out, boxes, parent, last = np.zeros(mask.shape, dtype=np.int32), [], [0], []

    def root(a):
        while parent[a] != a:
            parent[a] = parent[parent[a]]
            a = parent[a]
        return a
    rows = []
    for y in range(mask.shape[0]):
        d = np.flatnonzero(np.diff(np.concatenate([[0], mask[y].view(np.int8), [0]])))
        now, j = [], 0
        for x0, x1 in zip(d[::2], d[1::2]):
            n = 0
            while j < len(last) and last[j][1] < x0:
                j += 1
            i = j
            while i < len(last) and last[i][0] <= x1:
                r = root(last[i][2])
                if n:
                    parent[max(n, r)] = min(n, r)
                    n = min(n, r)
                else:
                    n = r
                i += 1
            if not n:
                n = len(parent)
                parent.append(n)
            now.append((x0, x1, n))
        rows.append(now)
        last = now
    names = {}
    for y, runs in enumerate(rows):
        for x0, x1, n in runs:
            k = names.setdefault(root(n), len(names) + 1)
            if k > len(boxes):
                boxes.append([x0, y, x1, y + 1])
            b = boxes[k - 1]
            b[0], b[2], b[3] = min(b[0], x0), max(b[2], x1), y + 1
            out[y, x0:x1] = k
    return out, boxes


def grow(mask, rx, ry):
    for axis, r in ((1, rx), (0, ry)):
        c = np.cumsum(np.concatenate([np.zeros_like(mask.take([0], axis), dtype=np.int32), mask.astype(np.int32)], axis), axis)
        n = mask.shape[axis]
        i = np.arange(n)
        mask = c.take(np.minimum(i + r + 1, n), axis) > c.take(np.maximum(i - r, 0), axis)
    return mask


def words(mask):
    """How much lettering a mask holds: single letters, or words whose letters run together."""
    _, boxes = label(mask.copy()) if mask.size and mask.any() else (None, [])
    size = [(b[2] - b[0], b[3] - b[1]) for b in boxes]
    return sum(5 <= h <= 26 and 1 <= w <= 26 for w, h in size) + 2 * sum(8 <= h <= 24 and 2 * h < w <= 150 for w, h in size)


def ground(items):
    return [min(i["x"] for i in items), min(i["y"] for i in items), max(i["x"] + i["w"] for i in items), max(i["y"] + i["h"] for i in items)]


def whole(cover, box, share=.8):
    """The print inside a box, without what only reaches into it (a neighbour's name, a connecting line): a mask the size of cover.
    share: how much of a mark must lie inside."""
    x0, y0, x1, y1 = (int(v) for v in box)
    X0, Y0 = max(0, x0 - 80), max(0, y0 - 80)
    part = np.s_[Y0:y1 + 80, X0:x1 + 80]
    names, boxes = label((cover[part][..., 0] > .35).copy())
    n = np.bincount(names.ravel(), minlength=len(boxes) + 1)
    into = np.bincount(names[max(0, y0) - Y0:y1 - Y0, max(0, x0) - X0:x1 - X0].ravel(), minlength=len(boxes) + 1)
    keep = into >= share * np.maximum(n, 1)
    keep[0] = False
    out = np.zeros(cover.shape[:2], dtype=bool)
    out[part] = keep[names]
    return grow(out, 2, 2)


class Tile:
    """One control: the items that are its picture, where they stand on the tab, and the size it gets. load: file name -> RGBA picture."""
    def __init__(self, tab, param, items, p, cover, load):
        # a filmstrip without a drag is a switch's lever or lamp when the control is tapped, else a drawing of what a knob does
        drag = any(i["kind"] == "hit" and i["mode"] == "drag" for i in items)
        tapped = not drag and any(i["kind"] in ("hit", "btn") for i in items)
        films = [i for i in items if i["kind"] == "film"]
        if drag and len(films) > 1:      # the knob itself is the one the touch area lies on; its drawings stay on the MPC
            hit = next(i for i in items if i["kind"] == "hit" and i["mode"] == "drag")
            lap = lambda f: (max(0, min(f["x"] + f["w"], hit["x"] + hit["w"]) - max(f["x"], hit["x"]))
                             * max(0, min(f["y"] + f["h"], hit["y"] + hit["h"]) - max(f["y"], hit["y"])), f["frames"])
            main = max(films, key=lap)
            items = [i for i in items if i["kind"] != "film" or i is main]
        lever = tapped and bool(films)
        self.tab, self.param, self.items, self.p = tab, param, items, p
        self.bare, self.glass = None, False
        self.pictures = [i for i in items if i["kind"] in ("film", "btn", "img")]
        self.hits = [i for i in items if i["kind"] == "hit"]
        self.texts = [i for i in items if i["kind"] == "label" and (i["param"] < 0 or not self.pictures)]
        self.body = ground([i for i in items if i["kind"] in ("film", "btn")] or self.pictures or self.hits or items)
        seen = []                        # the part of its pictures that shows
        for i in self.pictures if lever or not films else []:
            for name in {i.get("src"), i.get("on"), i.get("off")} - {None, ""}:
                im = load(name)
                if im and i["kind"] == "film":
                    im = im.crop((0, 0, im.width, im.height // max(1, i["frames"])))
                box = im and im.getchannel("A").point(lambda v: 255 * (v > 90)).getbbox()
                if box and im.width > 4:
                    fx, fy = i["w"] / im.width, i["h"] / im.height
                    seen.append({"x": i["x"] + box[0] * fx, "y": i["y"] + box[1] * fy, "w": (box[2] - box[0]) * fx, "h": (box[3] - box[1]) * fy, "im": im})
        zones = max(len({i["id"] for i in items if i["kind"] == "btn"}), len(self.hits))
        x0, y0, x1, y1 = (max(0, int(v)) for v in self.body)
        lettering = words((cover[..., 0] > .4)[y0:y1, x0:x1] & whole(cover, self.body)[y0:y1, x0:x1]) if zones > 1 or lever else 0
        printed = lettering >= (1 if lever else 4)

        def lettered(im):                # words in a button's picture: what differs from its middle tone, away from its rim
            a = np.asarray(im, dtype=np.float32)
            h, w = a.shape[:2]
            a = a[h // 4:h - h // 4, w // 10:w - w // 10]
            g = a[..., :3].mean(2)
            return a.size and w > h and words((np.abs(g - np.median(g)) > 22) & (a[..., 3] > 90)) >= 3
        self.captioned = bool(lever and printed) or zones > 1 and bool(printed or sum(i["param"] < 0 for i in self.texts) >= 2 or (len(seen) >= zones and all(lettered(q["im"]) for q in seen)))
        if seen and not printed:         # a switch's body is what shows of it, not its touch area, unless its captions are printed in there
            self.body = ground(seen)
        film = None if lever else next((i for i in items if i["kind"] == "film"), None)
        if self.body[2] - self.body[0] > 420:                    # a display with its glass and frame
            names, boxes = label((cover[..., 0] > .5).copy())
            hit = np.bincount(names[y0:y1, x0:x1].ravel(), minlength=len(boxes) + 1)[1:]
            if len(hit) and hit.max() > .3 * (y1 - y0) * (x1 - x0):
                b = boxes[int(hit.argmax())]
                self.body = [min(self.body[0], b[0]), min(self.body[1], b[1]), max(self.body[2], b[2]), max(self.body[3], b[3])]
                self.glass = True
        elif film and film["w"] == film["h"]:                    # a knob whose frames also hold the print around it
            bare = bare_knob(load(film["src"], film), film["frames"])
            if bare:
                self.bare = bare[0]
                c, r = film["w"] / 2, bare[1] * film["w"] / bare[2] / 2
                self.body = [film["x"] + c - r, film["y"] + c - r, film["x"] + c + r, film["y"] + c + r]
        self.print = whole(cover, self.body, .8 if printed or not seen else .97) if self.pictures and self.body[2] - self.body[0] <= 420 else None
        x0, y0, x1, y1 = (max(0, int(v)) for v in self.body)
        self.drawn = bool(seen)          # False: the switch itself is printed on the tab, only its touch area is an item
        self.speaks = self.captioned or (not seen and self.print is not None and words((cover[..., 0] > .4)[y0:y1, x0:x1] & self.print[y0:y1, x0:x1]) >= 3)
        self.w, self.h = self.body[2] - self.body[0], self.body[3] - self.body[1]
        shape = self.w / max(1, self.h)
        self.kind = ("display" if self.w > 420 or (not self.pictures and not self.hits) else "knob" if film and .8 < shape < 1.25 else "slider" if film
                     else "buttons" if self.pictures else "field")
        ring = 0
        if self.kind == "knob":
            yy, xx = np.mgrid[0:cover.shape[0], 0:cover.shape[1]]
            d = np.hypot(xx - (x0 + x1) / 2, yy - (y0 + y1) / 2)
            zone = (d > self.w * .52) & (d < self.w * .52 + 18)
            ring = float((cover[..., 0][zone] > .4).mean()) if zone.any() else 0
        self.scale = ring > .04          # the skin prints a scale around it
        self.k = 1.0

    def size(self):
        return self.w * self.k, self.h * self.k


def tiles(tab, page, cover, params, load):
    """-> {param index: Tile} for one tab. cover: desktop_light.lift()'s."""
    by = {}
    for i in page["items"]:
        if 0 <= i.get("param", -1) < len(params) and not i["cond"]:
            by.setdefault(i["param"], []).append(i)
    for i in page["items"]:              # one of two controls that take turns in one place (a rate, or its division): here both have room
        if i.get("param", -1) in by or not i["cond"] or not 0 <= i.get("param", -1) < len(params) or params[i["param"]]["popup_of"] >= 0:
            continue
        mine = [dict(q, cond=[]) for q in page["items"] if q.get("param", -1) == i["param"] and q["cond"] == i["cond"]]
        if any(q["kind"] in ("film", "btn") for q in mine) or len(i["cond"]) == 1:
            by[i["param"]] = mine
    for p, items in by.items():          # its lamps and lever positions, shown by its value, and the words written on it
        g = ground([i for i in items if i["kind"] != "label"] or items)
        for i in page["items"]:
            cx, cy = i["x"] + i["w"] / 2, i["y"] + i["h"] / 2
            if i.get("param", -1) < 0 and i["kind"] in ("img", "label") and g[0] <= cx <= g[2] and g[1] <= cy <= g[3] and \
                    ((i["kind"] == "label" and not i["cond"]) or (i["cond"] and all(c[0] == p for c in i["cond"]))):
                items.append(i)
    by = {p: [i for i in items if i["kind"] != "film" or load(i["src"])] for p, items in by.items()}       # a skin may name a missing picture
    return {p: Tile(tab, p, items, params[p], cover, load) for p, items in by.items() if items}


def settle(parts):
    """One size for one kind of thing, whatever the pages made them."""
    knobs = sorted(t.w for t in parts.values() if t.kind == "knob")
    usual = knobs[len(knobs) // 2] if knobs else 90
    films = sorted(i["w"] for t in parts.values() if t.kind == "knob" for i in t.items if i["kind"] == "film")
    k0 = min(.6, KNOB / films[len(films) // 2]) if films else .6         # switches keep the size they had beside the knobs
    for t in parts.values():
        if t.kind == "knob":
            t.k = (BIG if t.w > 1.17 * usual else KNOB) / t.w
        elif t.kind == "slider":
            t.k = SLIDER_H / t.h if t.h > t.w else SLIDER_W / t.w
        elif t.kind == "display" and t.w > 420:
            t.k = WIDE / t.w
        else:
            t.k = k0 * (1.1 if t.h * k0 < 26 else 1)


WORDS = {"vol": "volume", "lvl": "level", "freq": "frequency", "amt": "amount", "dec": "decay", "reso": "resonance", "sw": "", "ctrl": "control", "kbd": "keyboard",
         "cut": "cutoff", "div": "division", "rnd": "", "env": "env", "porta": "portamento", "retrig": "retrigger", "filt": "filter"}
FRONT = {"osc": r"(osc\w*|dco)\s*\d?", "lfo": r"(lfo\s*\d?|l\d)", "fenv": r"(f|filt|filter|vcf|env\s*1?)", "aenv": r"(l|a|amp|vca|env\s*2?)", "env": r"env", "filter": r"(filt|filter|vcf)",
         "fold": r"fold", "vco": r"vco", "mvco": r"mod", "arp": r"arp", "random": r"rnd", "amp": r"(amp|vca)", "out": r"out", "fx": r"fx"}


def caption(key, p, names, module=""):
    """A control's printed name: the plan's, or the parameter's without what the module's title says already."""
    if key in (names or {}):
        return names[key]
    if "+" in key:
        return ""
    text = p["name"].strip()
    front = FRONT.get(re.sub(r"\d", "", module))
    if front:
        short = re.sub(r"^%s\b[\s.\-]*" % front, "", text, flags=re.I)
        text = short if len(short) > 1 else text
    text = re.sub(r"^\W+", "", text)
    out = " ".join(WORDS.get(w.lower(), w) for w in text.split())
    return " ".join(out.split()).upper() or text.upper()


def cell(t, text, measure):
    """(width, height above the middle, height below) of a control with what is printed around it."""
    w, h = t.size()
    ring = RING if t.scale else 0
    side = max(w + 2 * ring, measure(text), CELL)
    if t.kind == "buttons" and not t.captioned and len(t.p["opts"]) > 2:       # captions beside or under the buttons
        side = max(side, w + 2 * (8 + max(measure(o.upper()) for o in t.p["opts"]))) if h > w else side
    below = VALUE if valued(t) else 0
    return side, h / 2 + ring * .8 + NAME, h / 2 + max(ring * .5, 2) + below


def valued(t):
    """Does a live value belong under it? Not under a lamp or a row of buttons, which show it themselves."""
    if t.kind in ("knob", "slider"):
        return True
    o = [x.lower() for x in t.p["opts"]]
    return t.kind == "buttons" and len(o) == 2 and len(t.hits) < 2 and not t.speaks and "off" not in o and not t.p["momentary"]


def grid(sec, parts, params_of, measure):
    """A module's cells -> (width, height, {key: (x, y) of the control's middle}, row label width). One line per row; every column as
    wide as its widest cell; None leaves a cell empty."""
    rows, names = sec["controls"], sec.get("names", {})
    side = max([measure(x) for x in sec.get("lines", [])] + [0])
    side += 12 if side else 0
    n = max(len(r) for r in rows)
    wide, ups, downs = [0.0] * n, [], []
    for r in rows:
        u = d = 0
        for c, k in enumerate(r):
            if k:
                t = parts[k.split("+")[0]]
                w, a, b = cell(t, caption(k, t.p, names, sec.get("role", "")), measure)
                wide[c], u, d = max(wide[c], w), max(u, a), max(d, b)
        ups.append(max(u, KNOB / 2 + NAME))
        downs.append(max(d, KNOB / 2 + 4))
    at, y = {}, 0
    for r, u, d in zip(rows, ups, downs):
        x = side
        for c, k in enumerate(r):
            if k:
                at[k] = (x + wide[c] / 2, y + u)
            x += wide[c] + GAP_X
        y += u + d + GAP_Y
    return side + sum(wide) + GAP_X * (n - 1), y - GAP_Y, at, side


def lines_up(row, parts):
    """How far above the middle a row's names stand: one line for all, unless a control is much lower."""
    ups = [parts[k.split("+")[0]] for k in row if k]
    return max([t.size()[1] / 2 + (RING * .8 if t.scale else 0) for t in ups] + [0])


def natural(sec, parts, measure):
    w, h, at, side = grid(sec, parts, None, measure)
    return max(w, measure(sec.get("title", "")) * 1.35 + 40) + 2 * PAD, h + HEAD + FOOT


# ---- what goes where ---------------------------------------------------------------------------------------------------
STAGE = r"(attack|decay|sustain|release|hold_time|atk|dec|sus|rel|[adsr])"
# (module, title, band, place in the band, pattern on the key). The first that fits wins. Band 0 makes the sound, 1 moves and plays it.
ROLES = [
    ("random", "RANDOMISE", 1, 70, r"^(rnd|rand|random)"),
    ("lfo#", "LFO #", 1, 10, r"^lfo_?(\d?)"),
    ("arp", "ARPEGGIO", 1, 40, r"^arp"),
    ("mixer", "MIXER", 0, 30, r"^(?!mod_mix|osc_mod)(osc|vco|dco|sub|noise|ext|ring|mod)_?\d?_?(vol|volume|lvl|level|on|mix|sw|type|tone|in)$|^(noise|patch|sub|dco_(sub|noise))\b|^(noise|ext)_|_sub$|_noise$"),
    ("fenv", "FILTER ENV", 0, 60, r"^(filter|filt|vcf|f|env1|eg1|contour)_?%s$" % STAGE),
    ("aenv", "AMP ENV", 0, 61, r"^(loudness|amp|vca|env2|eg2|a)_?%s$" % STAGE),
    ("env", "ENVELOPE", 0, 62, r"^(env|eg|adsr)\d?_(?!am|depth)|^(attack|decay|sustain|release)$"),
    ("osc", "OSCILLATORS", 0, 10, r"^(osc|dco|pwm|pulse|saw|octave|wave|tri|square)"),
    ("vco", "VCO", 0, 10, r"^(vco|fm_depth)"),
    ("mvco", "MOD VCO", 0, 20, r"^(mod_(freq|eg\d|key)|fm_eg)"),
    ("fold", "WAVEFOLDER", 0, 40, r"^(fold|vcw)|^(blend|route)$"),
    ("filter", "FILTER", 0, 50, r"^(cutoff|reso|emphasis|vcf|filt|filter|hpf|lpf|contour|key(board)?_(control|trac)|bass_comp|env\d?_(am|depth))"),
    ("amp", "AMP", 0, 70, r"^(amp|vca|velocity)"),
    ("fx", "EFFECTS", 1, 50, r"^(chorus|delay|reverb|phaser|flanger|fx|echo)"),
    ("stereo", "STEREO", 1, 60, r"^(spread|width|inner|double|detune|played_as|placement|pan|stereo)"),
    ("voice", "VOICES", 1, 30, r"^(mode|voices?|poly|unison|entropy|quality|note_priority|priority|retrig\w*|legato|mono\w*|hold|transpose)$"),
    ("ctl", "CONTROLLERS", 1, 20, r"^(tun|master_tune|fine|glide|porta|mod_|osc_mod|pitch_|bend|midi_bend|decay_on|wheel)"),
    ("out", "OUTPUT", 1, 90, r"^(drive|sat|volume|level|master|out|gain|auto_|a440|main_)"),
]


def role(key, name=""):
    for text in (key.lower(), re.sub(r"\W+", "_", name.lower())):
        for what, title, band, place, pat in ROLES:
            m = re.search(pat, text)
            if m:
                n = m.group(1) if "#" in what else ""
                return what.replace("#", n or ""), title.replace("#", n or "").strip(), band, place + (int(n) if n else 0) * .1
    return None


def family(keys):
    """osc1_range, osc1_wave, osc2_range ... -> (rows by number, columns by what is left of the name; the others; the numbers), or None."""
    got, rest = {}, []
    for k in keys:
        m = re.match(r"^(\D*?)(\d)_?(.+)$", k)
        got.setdefault(m.group(3), {}).__setitem__(int(m.group(2)), k) if m else rest.append(k)
    numbers = sorted({n for d in got.values() for n in d})
    if not 2 <= len(numbers) <= 4 or max(len(d) for d in got.values()) < 2 or len(rest) > sum(len(d) for d in got.values()):
        return None
    cols = sorted(got, key=lambda s: (-len(got[s]), keys.index(min(got[s].values(), key=keys.index))))
    return [[got[c].get(n) for c in cols] for n in numbers], rest, numbers


def channels(keys, parts):
    """osc1_volume, osc1_on, noise_volume, noise_on ... -> a column per source, its level above its switch; and the others."""
    got = {}
    for k in keys:
        a, _, b = k.rpartition("_")
        if a:
            got.setdefault(a, {})[b] = k
    what = [q for q in dict.fromkeys(b for d in got.values() for b in d) if sum(q in d for d in got.values()) >= 2]
    src = [a for a in got if sum(q in got[a] for q in what) >= 2]
    if len(what) < 2 or len(src) < 2:
        return None
    src.sort(key=lambda a: (not re.search(r"\d", a), a if re.search(r"\d", a) else ""))
    what.sort(key=lambda q: min(parts[got[a][q]].kind not in ("knob", "slider") for a in src if q in got[a]))
    rows = [[got[a].get(q) for a in src] for q in what]
    used = {k for r in rows for k in r}
    return rows, [k for k in keys if k not in used]


def rings(keys, parts):
    """Voices, rings, operators: several of a kind with the same controls, named A Steps, A Pitch, B Steps ... or Op1 Level, Op2 Level.
    -> (rows, what stands before each row) or None."""
    got = {}
    for k in keys:
        m = re.match(r"^((?:[A-Za-z]+ ?)?\d{1,2}|[A-H])[ _:.-]+(.+)$", parts[k.split("+")[0]].p["name"])
        if m and not re.match(r"(l ?\d|lfo|osc|vco|dco|env|eg)", m.group(1), re.I):
            got.setdefault(m.group(1), {}).setdefault(m.group(2), k)
    cols = list(dict.fromkeys(q for d in got.values() for q in d))
    cols = [q for q in cols if sum(q in d for d in got.values()) >= 2]
    who = [a for a in got if sum(q in got[a] for q in cols) >= 3]
    if len(who) < 2 or len(who) > 8 or len(cols) > 12:
        return None
    return [[got[a].get(q) for q in cols] for a in who], who


def modules(keys, parts, near, home):
    """-> [{"role", "title", "band", "place", "keys"}]. near: key -> the keys of its section on the MPC page, for a control whose name
    says nothing; home: key -> that section's title."""
    found = {}
    twins = rings(keys, parts)
    if twins:
        keys = [k for k in keys if k not in {q for r in twins[0] for q in r}]
    named = {k: role(k, parts[k.split("+")[0]].p["name"]) for k in keys}
    for what in ("fenv", "aenv", "env"):                         # one "decay" is no envelope
        ks = [k for k in keys if named[k] and named[k][0] == what]
        if what == "env" and len(ks) == 1:
            named[ks[0]] = None
    for k in keys:
        r = named[k]
        if r is None:                    # goes with the company it kept
            mates = [named[q] for q in near.get(k, []) if named.get(q)]
            r = max(mates, key=mates.count) if len(mates) > 1 else ("other " + home.get(k, ""), home.get(k, "") or "MORE", 0 if twins else 1, 5 if twins else 80)
        found.setdefault(r[0], (r, []))[1].append(k)
    envs = [n for n in ("fenv", "aenv") if n in found and len(found[n][1]) == 1]
    if len(envs) == 2:                   # one knob for each envelope: one module for both
        found["env"] = (("env", "ENVELOPES", 0, 60), sum((found.pop(n)[1] for n in envs), []))
    out = [{"role": r[0], "title": r[1], "band": r[2], "place": r[3], "keys": ks} for r, ks in found.values()]
    for m in sorted(out, key=lambda m: len(m["keys"])):          # a single control is no module: it joins a neighbour
        others = [o for o in out if o is not m and o["band"] == m["band"]]
        if len(m["keys"]) == 1 and others:
            o = min(others, key=lambda o: abs(o["place"] - m["place"]))
            o["keys"] += m["keys"]
            out.remove(m)
    if twins:
        title = home.get(twins[0][0][0], "")
        title = re.sub(r"\W+%s$" % re.escape(twins[1][0].upper()), "S", title)       # RING A, RING B ... are the RINGS
        out.append({"role": "rings", "title": title, "band": 0, "place": 20, "keys": [k for r in twins[0] for k in r if k], "rows": twins})
    order = {"attack": 0, "atk": 0, "decay": 1, "dec": 1, "sustain": 2, "sus": 2, "release": 3, "rel": 3, "a": 0, "d": 1, "s": 2, "r": 3}
    for m in out:
        if m["role"] in ("fenv", "aenv", "env"):
            m["keys"].sort(key=lambda k: order.get(re.split(r"_", k.lower())[-1], 9))
    return sorted(out, key=lambda m: (m["band"], m["place"]))


def ways(m, parts, most):
    """The ways to set a module in at most so many rows: [{"controls", "lines"}]."""
    if "rows" in m:
        names = {k: caption(k, parts[k].p, None) for k in m["keys"]}
        for line, who in zip(*m["rows"]):
            names.update({k: re.sub(r"^%s\W+" % re.escape(who.upper()), "", names[k]) for k in line if k})
        return [{"controls": m["rows"][0], "lines": m["rows"][1], "names": names}] if len(m["rows"][0]) <= most else []
    f = channels(m["keys"], parts) if m["role"] == "mixer" else None
    if f and len(f[0]) + bool(f[1]) <= most:
        return [{"controls": f[0] + ([f[1]] if f[1] else [])}]
    f = family(m["keys"]) if m["role"] in ("osc", "vco", "lfo", "other") else None
    if f and len(f[0]) <= most:
        rows, rest, numbers = [list(r) for r in f[0]], f[1], f[2]
        per = -(-len(rest) // len(rows))
        for n in range(len(rows)):
            while rows[n] and rows[n][-1] is None:
                rows[n].pop()
            rows[n] += rest[n * per:(n + 1) * per]
        return [{"controls": rows, "lines": [str(n) for n in numbers]}]
    keys, out = m["keys"], []
    if m["role"] in ("fenv", "aenv", "env") and len(keys) <= 5:
        return [{"controls": [keys]}] + ([{"controls": [[k] for k in keys]}] if len(keys) == 2 <= most and all(parts[k].kind == "knob" for k in keys) else [])
    turn = [k for k in keys if parts[k.split("+")[0]].kind in ("knob", "slider")]
    push = [k for k in keys if k not in turn]
    split = lambda l, n: [l[i:i + -(-len(l) // n)] for i in range(0, len(l), -(-len(l) // n))]
    for n in range(1, min(most, len(keys)) + 1):
        if n > 1 and len(turn) > 1 and len(push) > 1:            # knobs above, switches below
            out += [{"controls": split(turn, a) + split(push, n - a)} for a in range(1, n)]
        else:
            out.append({"controls": split(turn + push, n)})
    return out


def band_of(mods, parts, deep, measure):
    """Modules side by side, low ones on top of each other, no higher than so many rows -> (width, height, [[module]], filled area)."""
    import itertools
    sized = []
    for m in mods:
        l = []
        for w in ways(m, parts, deep):
            s = dict(w, title=m["title"], role=m["role"])
            l.append((natural(s, parts, measure), s))
        if not l:
            return None
        sized.append(l)
    room = max(HEAD + FOOT + deep * (KNOB + NAME + VALUE + RING + 4) + (deep - 1) * GAP_Y, max(min(o[0][1] for o in l) for l in sized))
    n = len(mods)
    best = [(0, [])] + [None] * n
    for j in range(1, n + 1):
        for i in range(max(0, j - 3), j):
            if best[i] is None:
                continue
            for combo in itertools.product(*sized[i:j]):
                h = sum(c[0][1] for c in combo) + 6 * (j - i - 1)
                if h > room * 1.03:
                    continue
                w = max(c[0][0] for c in combo)
                empty = w * room - sum(c[0][0] * c[0][1] for c in combo)
                cost = best[i][0] + w + .6 * empty / room
                if best[j] is None or cost < best[j][0]:
                    best[j] = (cost, best[i][1] + [[c for c in combo]])
    if best[n] is None:
        return None
    cols = best[n][1]
    return sum(max(c[0][0] for c in s) for s in cols), max(sum(c[0][1] for c in s) for s in cols), [[c[1] for c in s] for s in cols], sum(c[0][0] * c[0][1] for s in cols for c in s)


def arrange(keys, parts, near, home, measure, shape=1.85):
    """-> (sections {name: {...}}, rows for the page). keys: what goes on the panel, in reading order."""
    settle(parts)
    mods = modules(keys, parts, near, home)
    bands = [b for b in ([m for m in mods if m["band"] == n] for n in (0, 1)) if b]
    if len(bands) == 2 and min(len(b) for b in bands) == 1 and len(mods) > 3:
        bands = [mods[:len(mods) // 2], mods[len(mods) // 2:]]
    choice = [[r for r in (band_of(b, parts, d, measure) for d in range(1, 7)) if r] for b in bands]
    best = None
    import itertools
    for combo in itertools.product(*choice):
        W, H = max(c[0] for c in combo), sum(c[1] for c in combo)
        cost = 1.6 * abs(np.log(W / H / shape)) + 2.5 * (1 - sum(c[3] for c in combo) / (W * H)) + .6 * max(0, W / 1500 - 1) + 4 * max(0, H / 760 - 1)
        if best is None or cost < best[0]:
            best = (cost, combo)
    sections, page = {}, []
    for band in best[1]:
        row = []
        for s in band[2]:
            names = []
            for m in s:
                name = re.sub(r"\W+", "-", m["title"].lower())
                while name in sections:
                    name += "b"
                sections[name] = {k: v for k, v in m.items() if v}
                names.append(name)
            row.append(names if len(names) > 1 else names[0])
        page.append(row)
    return sections, page


def bare_knob(pic, frames):
    """A knob's picture that also shows what the tab prints around the knob: only the knob. None when there is nothing around it."""
    n = frames if frames > 0 else 127
    if pic.height == (n + 1) * pic.width:
        n += 1
    fh = pic.height // n
    if n < 8 or fh != pic.width:
        return None
    a = np.asarray(pic, dtype=np.float32).copy()
    f = np.stack([a[round(q * (n - 1)) * fh:round(q * (n - 1)) * fh + fh] for q in (0, .2, .4, .6, .8, 1)])
    yy, xx = np.mgrid[0:fh, 0:fh]
    d = np.hypot(xx - fh / 2 + .5, yy - fh / 2 + .5).astype(int)
    moves = np.ptp(f[..., :3].mean(3) * f[..., 3] / 255, axis=0) > 24
    solid = np.bincount(d.ravel(), (f[0, ..., 3] > 60).ravel()) / np.bincount(d.ravel())
    if not moves.any():
        return None
    r = int(d[moves].max())
    gap = next((q for q in range(r + 1, len(solid)) if solid[q] < .12), None)
    if gap is None or not (solid[gap:] > .02).any():
        return None
    keep = np.clip(gap + .5 - np.hypot(xx - fh / 2 + .5, yy - fh / 2 + .5), 0, 1)
    a[:n * fh, :, 3] *= np.tile(keep, (n, 1))
    return a.clip(0, 255).astype(np.uint8), 2 * gap, fh


def unlettered(pic):
    """A switch's picture without scraps of the tab's lettering at its rim, in the glow around a lit button; None when it has none."""
    a = np.asarray(pic, dtype=np.float32).copy()
    h, w = a.shape[:2]
    lo, hi = a[..., :3].min(2), a[..., :3].max(2)
    names, boxes = label((a[..., 3] > 60) & (hi > 95) & (hi - lo < 45))
    scraps = [n + 1 for n, (x0, y0, x1, y1) in enumerate(boxes) if (x0 < 4 or y0 < 4 or x1 > w - 4 or y1 > h - 4) and x1 - x0 < .4 * w and y1 - y0 < .4 * h
              and min(x1 - x0, y1 - y0) < .22 * min(w, h)]
    if not scraps:
        return None
    hole = grow(np.isin(names, scraps), 2, 2)
    fill, weight = a * ~hole[..., None], (~hole).astype(np.float32)
    for axis in (0, 1):
        k = np.ones(13) / 13
        fill = np.apply_along_axis(np.convolve, axis, fill, k, "same")
        weight = np.apply_along_axis(np.convolve, axis, weight, k, "same")
    a[hole] = (fill / np.maximum(weight, 1e-3)[..., None])[hole]
    return a.clip(0, 255).astype(np.uint8)


def sweep(pic, frames):
    """The angles a knob's mark turns between, clockwise from the top in degrees: read from its frames."""
    n = frames if frames > 0 else 127
    if pic.height == (n + 1) * pic.width:
        n += 1
    fh = pic.height // n
    if n < 8:
        return -135.0, 135.0
    a = np.stack([np.asarray(pic.crop((0, round(q * (n - 1)) * fh, pic.width, round(q * (n - 1)) * fh + fh)).convert("L"), dtype=np.float32) for q in (0, .12, .25, .37, .5, .63, .75, .88, 1)])
    mid = np.median(a, axis=0)
    yy, xx = np.mgrid[0:fh, 0:pic.width]
    out = []
    for f in (a[0], a[-1]):
        d = np.abs(f - mid)
        d[d < .5 * d.max()] = 0
        if d.max() < 20:
            return -135.0, 135.0
        out.append(float(np.degrees(np.arctan2((d * (xx - pic.width / 2)).sum(), -(d * (yy - fh / 2)).sum()))))
    lo, hi = out
    return (lo, hi) if -170 < lo < -95 and 95 < hi < 170 else (-135.0, 135.0)
