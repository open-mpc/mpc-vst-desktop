#!/usr/bin/env python3
"""One surface and one light for a desktop panel (used by desktop_panel.py; docs/DESKTOP_PANEL.md, "One panel, one light").

Every MPC tab is drawn as a complete picture: its own brushed metal, its own falloff from bright to dark, its own shadow along the
frame. Put side by side, each piece starts that light again and the panel reads as a row of tiles. So the artwork is taken apart:

    cut_out()  the same for a control's own picture, when it was cut out with a square of the panel around it
    lift()     a tab -> what is printed on or casts a shadow on the panel, without the panel: (ratio to the bare surface, coverage)
    surface()  the bare material, made anew in one piece at the size of the whole panel (no tile, no mirror, no seam)
    light()    one light over all of it: from the top left, falling off to the far corner, with shade along the frame
    shine()    that light, a sheen and readable lettering, put on the finished panel
"""
import numpy as np
from PIL import Image


def _box(a, r, axis):
    n = a.shape[axis]
    c = np.cumsum(np.concatenate([np.zeros_like(a.take([0], axis)), a], axis), axis, dtype=np.float64)
    i = np.arange(n)
    hi, lo = np.minimum(i + r + 1, n), np.maximum(i - r, 0)
    shape = [1] * a.ndim
    shape[axis] = n
    return ((c.take(hi, axis) - c.take(lo, axis)) / (hi - lo).reshape(shape)).astype(np.float32)


def blur(a, sigma):
    """About a Gaussian: three box blurs, the edges averaged over what is there."""
    r = max(1, int(round(sigma)))
    for _ in range(3):
        a = _box(_box(a, r, 0), r, 1)
    return a


def smooth(x, a, b):
    t = np.clip((x - a) / (b - a), 0, 1)
    return t * t * (3 - 2 * t)


LUM = np.array([.3, .59, .11], dtype=np.float32)


def tab_light(a, inside, panel):
    """The light one tab was drawn with: a smooth curve through what is bare panel, so a display or a painted field, however large, does
    not pull it along. -> (h, w, 3), and the bare panel's grain (a spread of log brightness)."""
    h, w = a.shape[:2]
    ys, xs = np.mgrid[2:h - 2:5, 2:w - 2:5]
    keep = inside[ys, xs]
    ys, xs = ys[keep], xs[keep]
    q = np.log(blur(a, 1)[ys, xs])
    want = np.log(np.asarray(panel, dtype=np.float32) + 1)
    terms = [(i, j) for i in range(5) for j in range(5) if i + j <= 4]
    grid = lambda y, x: np.stack([(2 * x / w - 1) ** i * (2 * y / h - 1) ** j for i, j in terms], -1).astype(np.float32)
    A = grid(ys, xs)
    off = np.abs(q - want).max(1)
    use, fit = off < max(.35, np.percentile(off, 30)), None
    if use.sum() < 200 or float(np.max(panel)) < 8:       # nothing bare to go by, or a black tab: there is no light to take off
        return np.broadcast_to(np.asarray(panel, dtype=np.float32) + 1, a.shape).copy(), use, (ys, xs)
    for n in range(12):
        few = [k for k, (i, j) in enumerate(terms) if i + j <= min(4, 1 + n // 2)]        # a slope first, then the curve
        fit = np.zeros((len(terms), 3), dtype=np.float32)
        fit[few] = np.linalg.lstsq(A[use][:, few], q[use], rcond=None)[0]
        off = np.abs(q - A @ fit).max(1)
        spread = max(.012, 1.48 * float(np.median(off[use])))
        now = off < max(.06, 2.5 * spread)
        if now.sum() < 200:
            break
        use = now
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    lo, hi = q[use].min(0), q[use].max(0)
    return np.exp(np.clip((grid(yy.ravel(), xx.ravel()) @ fit).reshape(h, w, 3), lo, hi)), use, (ys, xs)


def lift(art, rails, panel):
    """-> (paint, cover): art as float RGB relative to the bare panel under it, and how much of each pixel is not bare panel.
    panel: the panel's colour, which tells the panel from a large painted area."""
    a = np.asarray(art.convert("RGB"), dtype=np.float32) + 1
    h, w = a.shape[:2]
    y0, y1, x0, x1 = rails["top"], h - rails["bottom"], rails["left"], w - rails["right"]
    inside = np.zeros((h, w), dtype=bool)
    inside[y0 + 4:y1 - 4, x0 + 4:x1 - 4] = True
    base, use, (ys, xs) = tab_light(a, inside, panel)
    ratio = a / base
    lr = np.log(ratio @ LUM)
    tint = np.abs(ratio / ratio.mean(2, keepdims=True) - 1).max(2)
    soft = blur(lr[..., None], 3)[..., 0]                   # a shadow is wide and weak: the grain averages out of it
    wide = lambda q, least: max(least, 1.48 * float(np.median(np.abs(q[ys[use], xs[use]])))) if use.any() else least
    s1, s2 = wide(lr, .02), wide(soft, .012)
    cover = np.maximum(smooth(np.abs(lr), 3.5 * s1, 5 * s1 + .06), smooth(np.abs(soft), 3 * s2, 5 * s2 + .05))
    cover = np.maximum(cover, smooth(tint, .25, .5) * smooth(a @ LUM, 24, 44))
    cover = np.maximum(cover, blur(cover[..., None], 1)[..., 0])
    # the shade a tab has along its own frame belongs to that tab's light
    edge = np.full((h, w), 1e9, dtype=np.float32)
    yy, xx = np.mgrid[0:h, 0:w]
    for r, d in ((rails["top"], yy - y0), (rails["bottom"], y1 - 1 - yy), (rails["left"], xx - x0), (rails["right"], x1 - 1 - xx)):
        if r:
            edge = np.minimum(edge, d)
    cover = np.where(lr < 0, cover * smooth(edge, 4, 26), cover)
    even = (base @ LUM)[..., None] / float((np.asarray(panel, dtype=np.float32) + 1) @ LUM)       # paint keeps its own hue
    return a / even / (np.asarray(panel, dtype=np.float32) + 1), cover[..., None]


def drop_edges(paint, cover):
    """A piece cut to a tab's edge may bring a dark line along that edge, where the screen ended: no part of the panel."""
    dark = (paint @ LUM < .8) & (cover[..., 0] > .5)
    cover = cover.copy()
    for d, c in ((dark, cover), (dark[::-1], cover[::-1]), (dark.T, cover.transpose(1, 0, 2)), (dark.T[::-1], cover.transpose(1, 0, 2)[::-1])):
        k = 0
        while k < min(9, len(d)) and d[k].mean() > .85:
            k += 1
        if k:
            c[:k] = 0
    return cover


def cut_out(pic, frames, under, panel):
    """A control's picture that carries a square of its tab's panel along: that square made transparent. pic: RGBA, frames below each
    other; under: the bare artwork where it stands. -> the picture, or None when it has no such square."""
    p = np.asarray(pic, dtype=np.float32)
    n = frames if frames > 0 else 127
    if p.shape[0] == (n + 1) * p.shape[1]:
        n += 1
    if p.shape[0] % n or min(p.shape[0] // n, p.shape[1]) < 12:
        return None
    q = p.reshape(n, -1, p.shape[1], 4)
    b = np.asarray(under.convert("RGB").resize((q.shape[2], q.shape[1]), Image.LANCZOS), dtype=np.float32)
    ys, xs = np.nonzero(q[0, ..., 3] > 0)
    if not len(ys) or min(np.ptp(ys), np.ptp(xs)) < 12:
        return None
    box = np.s_[ys.min():ys.max() + 1, xs.min():xs.max() + 1]      # the square may have a clear margin of its own
    rim = np.zeros(b.shape[:2], dtype=bool)
    rim[box] = True
    rim[ys.min() + 2:ys.max() - 1, xs.min() + 2:xs.max() - 1] = False
    near = 5 + .12 * float(np.max(panel))                                     # a black button on a black panel is not a square of panel
    if np.abs(b - np.asarray(panel, dtype=np.float32)).max(2)[rim].mean() > 40 or (np.abs(q[0, ..., :3] - b).max(2)[rim] < near).mean() < .3:
        b[:] = np.median(q[0, ..., :3][rim], axis=0)                          # nothing like it on the tab: go by its own rim
    like = (np.abs(q[0, ..., :3] - b).max(2) < near) & (np.abs(b - np.asarray(panel, dtype=np.float32)).max(2) < 2 * near)
    if (q[0, ..., 3][rim] > 250).mean() < .9 or like[rim].mean() < .3:
        return None
    lr = np.log((q[..., :3] + 1) @ LUM / ((b + 1) @ LUM))
    lr[q[..., 3] < 8] = 0
    grain = 1.48 * float(np.median(np.abs(lr[:, rim]))) + .02
    out = q.copy()
    for k in range(n):
        off = np.abs(q[k, ..., :3] - b).max(2)
        cover = np.maximum(smooth(np.abs(blur(lr[k][..., None], 2)[..., 0]), 2 * grain, 4 * grain + .05), smooth(off, 14, 30))
        out[k, ..., 3] = q[k, ..., 3] * np.maximum(cover, blur(cover[..., None], 1)[..., 0])
        out[k, ..., 3][rim & (lr[k] < .3)] = 0                                 # the square's own soft edge
    return Image.fromarray(out.reshape(p.shape).clip(0, 255).astype(np.uint8), "RGBA")


def shine(face, size, rails, panel, strength=1.0):
    """The finished panel, float RGB in and out: the light on it, a faint sheen that a black panel shows too, and lettering that
    stays readable where it is dark."""
    f = light(size, rails, strength)
    w, h = size
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    sheen = np.exp(-(((xx / w - .3) / .5) ** 2 + ((yy / h - .02) / .55) ** 2))[..., None] * 13 * strength
    up = smooth(face.max(2) - float(np.max(panel)), 25, 90)[..., None]
    return face * (f * (1 - up) + np.maximum(f, 1 - .35 * (1 - f)) * up) + sheen * (1 - up) * np.minimum(f, 1)


def surface(patch, size, panel, seed=7):
    """The material of a bare patch over size (w, h), in one piece: the patch's grain with every phase drawn at random, which keeps
    brushing, leather or noise as they look and never repeats. As a ratio around 1, one channel."""
    w, h = size
    a = np.asarray(patch.convert("RGB"), dtype=np.float32).mean(2) + 1
    a = a / np.maximum(blur(a[..., None], 24)[..., 0], 1) - 1
    dev = float(a.std())
    if dev < .004:
        return np.ones((h, w, 1), dtype=np.float32)
    ph, pw = a.shape
    a = (a - a.mean()) * np.outer(np.hanning(ph + 2)[1:-1], np.hanning(pw + 2)[1:-1]) ** .5
    H, W = h + ph, w + pw
    noise = np.random.default_rng(seed).standard_normal((H, W)).astype(np.float32)
    out = np.fft.irfft2(np.fft.rfft2(noise) * np.fft.rfft2(a, (H, W)), (H, W))[ph:, pw:]
    return (1 + out * dev / out.std()).astype(np.float32)[..., None]


def light(size, rails, strength=1.0):
    """The light on the whole panel, (h, w, 1), about 1 on average."""
    w, h = size
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    u, v = xx / w, yy / h
    key = np.exp(-(((u - .3) / .62) ** 2 + ((v + .08) / .85) ** 2))          # a lamp above, left of the middle
    f = .82 + .33 * key - .10 * v
    f *= 1 - .14 * smooth(np.maximum(np.abs(u - .5) * 2, 0), .7, 1)          # the far ends fall off
    d = {"top": yy - rails["top"], "bottom": h - 1 - rails["bottom"] - yy, "left": xx - rails["left"], "right": w - 1 - rails["right"] - xx}
    reach = {"top": 26, "left": 16, "right": 9, "bottom": 9}                 # the frame stands proud and shades the panel
    for s, q in d.items():
        if rails[s]:
            f *= 1 - .5 * np.exp(-np.maximum(q, 0) / reach[s]) * (q >= 0)
    return np.maximum(1 + (f - 1) * strength, .05)[..., None]
