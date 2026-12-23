#!/usr/bin/env python3
"""Offline tests of tools/desktop_panel.py and desktop_skin.py on a small made-up skin (needs Pillow and numpy):
    python3 tools/test_desktop_panel.py"""
import json
import os
import sys
import tempfile

from PIL import Image, ImageDraw

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import desktop_panel as dp  # noqa: E402

KEYS = ["cutoff", "reso", "attack", "decay", "wave", "wave_open", "oversample", "preset_save", "lonely", "reserved_9"]
OPTS = {4: ["Saw", "Square", "Sine"], 5: ["off", "on"], 6: ["1x", "2x"]}


def params_h(path):
    rows, opts = [], []
    for i, k in enumerate(KEYS):
        o = OPTS.get(i)
        if o:
            opts.append("static const char *const OPTS_%d[] = {%s};" % (i, ", ".join('"%s"' % x for x in o)))
        rows.append('    {"%s", "%s", "", 0.0f, 1.0f, 0.0f, %s, 0, 0, 0, -1, 0.0f, -1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1},' % (
            k, k.title(), "%d, OPTS_%d" % (len(o), i) if o else "0, 0"))
    open(path, "w").write("\n".join(opts + ["static const param_t PARAMS[] = {"] + rows + ["};"]) + "\n")


def part(kind, bounds, data, param=None, when=None):
    b = {"bounds": "%d %d %d %d" % bounds, "whenVisible": "Always"}
    if when:
        b["additionalInvalidatingHandles"] = ["IndexedEnabling/%d/%d/Parameter %d" % when]
    return {"componentData": {"name": kind, "type": kind, "data": data}, "bounds": b,
            "handle remapping": {"map": [{"key": "Data", "value": "Parameter %d" % param}] if param is not None else []}}


def button(bounds, param, bid=1, n=1, when=None):       # written straight on the page, as SDK skins do
    return part("Button", bounds, {"onImage": "on.png", "offImage": "off.png", "buttonId": bid, "numButtonsInGroup": n}, param, when)


def skin(folder):
    """MAIN: two framed sections and a drawn pick-list; ENV: a flat page; SETUP and PRESETS: what a desktop has other places for."""
    def page(name, draw):
        im = Image.new("RGB", (1280, 628), (60, 62, 66))
        d = ImageDraw.Draw(im)
        for x in (0, 1252):       # wooden sides on every tab
            for y in range(628):
                d.line([x, y, x + 27, y], fill=(120 + y % 30, 60, 20))
        d.rectangle([60, 14, 260, 40], fill=(240, 240, 240))       # the plugin's name on every tab
        draw(d)
        im.save(os.path.join(folder, name))
        return part("Image", (0, 0, 1280, 628), {"image": name})

    def frames(d):
        d.rectangle([40, 80, 600, 600], outline=(230, 230, 230), width=2)
        d.rectangle([620, 80, 1240, 600], outline=(230, 230, 230), width=2)
    for f, c in (("on.png", "red"), ("off.png", "black")):
        Image.new("RGB", (40, 40), c).save(os.path.join(folder, f))
    Image.new("RGB", (60, 60 * 4), "white").save(os.path.join(folder, "knob.png"))
    Image.new("RGB", (30, 120), "yellow").save(os.path.join(folder, "lever.png"))
    knob = {"actions": [{"onAction": "Mouse Down", "handler": "Q-Link"}],
            "componentsData": [part("Knob", (0, 0, 60, 60), {"filmStrip": "knob.png", "numFrames": 4})]}
    options = {"actions": [], "componentsData": [part("Button", (0, 40 * i, 100, 40), {"onImage": "on.png", "offImage": "off.png", "buttonId": i, "numButtonsInGroup": 3})
                                                 for i in range(3)]}
    tabs = {
        "MAIN": [page("main.png", frames), part("knob", (100, 200, 60, 60), {}, 0), part("knob", (300, 200, 60, 60), {}, 1),
                 part("Image", (900, 200, 30, 60), {"image": "lever.png", "imageType": "FilmStrip", "numFrames": 2, "handleName": "Data"}, 0),
                 button((700, 200, 100, 40), 5), part("Label", (700, 200, 100, 40), {"type": "Value"}, 4),
                 part("options", (700, 240, 100, 120), {}, 4, (1, 2, 5)),
                 part("Label", (900, 300, 100, 30), {"type": "Text", "text": "WAVE"}, 0)],
        "ENV": [page("env.png", lambda d: None), part("knob", (100, 200, 60, 60), {}, 2), part("knob", (300, 200, 60, 60), {}, 3)],
        "SETUP": [page("setup.png", lambda d: None), button((100, 100, 80, 40), 6)],
        "PRESETS": [page("presets.png", lambda d: None), button((100, 100, 80, 40), 7)]}
    json.dump({"pageData": {"componentDefinitions": {"localComponentDefinitions": [{"key": "knob", "value": knob}, {"key": "options", "value": options}]},
                            "tabs": [{"tabName": n, "componentDefinition": {"componentsData": c}} for n, c in tabs.items()]}},
              open(os.path.join(folder, "TUI.json"), "w"))


def main():
    with tempfile.TemporaryDirectory() as tmp:
        s, h, plan_path, out = (os.path.join(tmp, x) for x in ("skin", "params.h", "desktop.json", "out"))
        os.mkdir(s)
        skin(s)
        params_h(h)
        dp.propose(s, h, plan_path)
        plan = json.load(open(plan_path))
        secs = plan["sections"]
        assert set(dp.flat_names(plan["pages"][0]["rows"])) == set(secs), "every section is on the page"
        assert [n["tab"] for n in secs.values()] == [0, 0, 1], secs
        assert plan["rails"]["left"] in range(27, 30) and plan["rails"]["top"] == 0, plan["rails"]
        assert all(q["rect"][1] >= 41 for q in secs.values()), "the name every tab repeats is left out: %s" % secs
        assert "oversample" in plan["settings"] and plan["settings"][-2:] == ["# MORE", "lonely"], plan["settings"]
        assert {"preset_save", "wave_open", "reserved_9"} <= set(plan["hidden"]), plan["hidden"]

        dp.build(s, h, plan_path, out)
        items = [dict(f.partition("=")[::2] for f in ("kind_=" + l).split("\t")) for l in open(os.path.join(out, "desktop.skin")).read().splitlines()]
        hits = {(i["param"], i["mode"]) for i in items if i["kind_"] == "hit"}
        assert hits == {("0", "drag"), ("1", "drag"), ("2", "drag"), ("3", "drag"), ("4", "menu")}, "the drawn list is a menu now: %s" % hits
        assert any(i["kind_"] == "label" and i["text"] == "WAVE" and i["param"] == "-1" for i in items), "printed text stays text"
        assert any(i["kind_"] == "film" and i["param"] == "0" and i["frames"] == "2" for i in items), "a filmstrip image follows its parameter"
        size = next(i for i in items if i["kind_"] == "size")
        for i in items:
            if i["kind_"] in ("hit", "film", "label"):
                assert int(i["x"]) >= 0 and int(i["x"]) + int(i["w"]) <= int(size["w"]) and int(i["y"]) + int(i["h"]) <= int(size["h"]), i

        # one panel, one light: tabs drawn with opposite falloff leave no step where their sections meet, and print survives
        import numpy as np
        import desktop_light
        rng = np.random.default_rng(1)
        none = dict.fromkeys(("top", "bottom", "left", "right"), 0)
        ramp = np.linspace(.6, 1.4, 640)[None, :, None]
        tabs = []
        for r in (ramp, ramp[:, ::-1]):
            a = 60 * r * (1 + .02 * rng.standard_normal((320, 640, 1))) * np.ones(3)
            a[100:110, 200:300] = 230
            tabs.append(desktop_light.lift(Image.fromarray(a.clip(0, 255).astype("uint8")), none, (60, 60, 60)))
        for paint, cover in tabs:
            assert cover[200:300].mean() < .05, "bare panel is not carried over"
            assert cover[102:108, 205:295].min() > .9 and paint[102:108, 205:295].mean() > 2, "print is"
        square = Image.new("RGBA", (40, 80), (60, 60, 60, 255))
        for y in (20, 60):
            ImageDraw.Draw(square).ellipse([10, y - 10, 30, y + 10], fill="white")
        cut = desktop_light.cut_out(square, 2, Image.new("RGB", (40, 40), (60, 60, 60)), (60, 60, 60))
        assert cut.getpixel((2, 2))[3] == 0 and cut.getpixel((20, 60))[3] == 255, "a knob's square of old panel goes, the knob stays"

        # a control placed nowhere stops the build, and so does a misspelt key
        for change in (lambda p: p["settings"].remove("lonely"), lambda p: p["settings"].append("lonley"), lambda p: p.update(colours={})):
            bad = json.load(open(plan_path))
            change(bad)
            json.dump(bad, open(os.path.join(tmp, "bad.json"), "w"))
            try:
                dp.build(s, h, os.path.join(tmp, "bad.json"), os.path.join(tmp, "bad"))
            except SystemExit:
                continue
            raise AssertionError("a wrong plan was built")

        # what is printed on a pure black panel is not lost with it
        black = json.load(open(plan_path))
        black["colors"]["panel"] = "000000"
        json.dump(black, open(os.path.join(tmp, "black.json"), "w"))
        dp.build(s, h, os.path.join(tmp, "black.json"), os.path.join(tmp, "black"))
        assert np.asarray(Image.open(os.path.join(tmp, "black", "panel1.png")).convert("L")).max() > 150

        # the new layout: controls sorted by what they do, each on the panel once, the MPC's sections gone
        fresh = os.path.join(tmp, "fresh.json")
        json.dump(plan, open(fresh, "w"))
        dp.arrange(s, h, fresh)
        new = json.load(open(fresh))
        placed = [k for q in new["sections"].values() for r in q["controls"] for k in r if k]
        assert sorted(placed) == sorted(["cutoff", "reso", "attack", "decay", "wave"]), placed
        assert ["attack", "decay"] in [[k for r in q["controls"] for k in r] for q in new["sections"].values()], new["sections"]
        assert any({"cutoff", "reso"} <= {k for r in q["controls"] for k in r} and q["title"] == "FILTER" for q in new["sections"].values()), new["sections"]
        assert new["settings"] == plan["settings"] and new["hidden"] == plan["hidden"]
        dp.build(s, h, fresh, os.path.join(tmp, "fresh"))
        films = [dict(f.partition("=")[::2] for f in l.split("\t")[1:]) for l in open(os.path.join(tmp, "fresh", "desktop.skin")) if l.startswith("film\t")]
        assert sorted(int(f["param"]) for f in films) == [0, 1, 2, 3] and len({f["w"].strip() for f in films}) == 1, "every knob once, all at one size: %s" % films
        for n, f in enumerate(films):
            for g in films[:n]:
                assert any(abs(int(f[a]) - int(g[a])) >= int(f[b]) for a, b in ("xw", "yh")), "no two overlap"
        dp.arrange(s, h, fresh)
        assert json.load(open(fresh)) == new, "arranging twice changes nothing"

        # which module, from the names plugins use
        import desktop_arrange as da
        for key, want in (("osc1_range", "osc"), ("osc1_volume", "mixer"), ("filter_attack", "fenv"), ("loudness_decay", "aenv"), ("lfo2_rate", "lfo2"),
                          ("emphasis", "filter"), ("glide", "ctl"), ("volume", "out"), ("rnd_go", "random"), ("arp_mode", "arp"), ("xyzzy", None)):
            got = da.role(key)
            assert (got and got[0]) == want, (key, got)
        grid = [k + n for k in ("osc1_", "osc2_") for n in ("range", "wave")] + ["osc_mod"]
        assert da.family(grid) == ([["osc1_range", "osc1_wave"], ["osc2_range", "osc2_wave"]], ["osc_mod"], [1, 2]), da.family(grid)

        def named(names):
            return {n: type("T", (), {"p": {"name": n}, "kind": "knob"}) for n in names}
        two = named([a + b for a in ("A ", "B ") for b in ("Steps", "Pitch", "Pan")])
        assert da.rings(list(two), two) == ([["A Steps", "A Pitch", "A Pan"], ["B Steps", "B Pitch", "B Pan"]], ["A", "B"])
        two = named([a + b for a in ("L1 ", "L2 ") for b in ("Rate", "Shape", "Pitch")])
        assert da.rings(list(two), two) is None, "LFOs are modules of their own"

        # redrawn sections, and a page per tab
        plan["sections"]["env"] = {"redraw": ["attack", "decay"], "title": "ENVELOPE", "cols": 2}
        json.dump(plan, open(plan_path, "w"))
        dp.build(s, h, plan_path, out)
        assert open(os.path.join(out, "desktop.skin")).read().count("\nfilm\t") == 5, "redrawn knobs keep the skin's own picture"
        dp.propose(s, h, plan_path, tabs=True)
        assert [p["name"] for p in json.load(open(plan_path))["pages"]] == ["MAIN", "ENV"]
    print("ok")


if __name__ == "__main__":
    main()
