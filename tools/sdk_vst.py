#!/usr/bin/env python3
"""A plugin made with the MPC Plugin Builder SDK -> a desktop port that tools/build_vst3.sh can build.

    tools/sdk_vst.py <SDK project> [--out <folder>] [--skin <folder>] [--sdk <SDK checkout>]
                     [--source src/x.cpp ...] [--cflags "-DX=1 -Isrc"] [--libs "engine/libx.a"] [--libs-windows "..."]

<SDK project> has plugin.json and src/*.cpp. The plugin is compiled for this computer and asked for its parameters and programs, so
nothing is parsed from its source. Written to <project>/desktop (or --out):
    vst.json       the port. Written once; run again, only name, version and what the plugin reports are updated: edit the rest freely
    params.json, presets.json, params.lock      from the plugin (commit params.lock: it guards the parameter order)
    build/skin/    the MPC skin (<project>/skins, or --skin, or the SDK's generated one)
Then: tools/build_vst3.sh <project>/desktop/vst.json [--install]. An own layout goes into <project>/desktop/desktop.json
(docs/DESKTOP_PANEL.md). --cflags/--libs are for a plugin with an engine library of its own; they are kept in vst.json.
The plugin's code runs on this computer (it has to, to be asked): only use it on source you trust."""
import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile

TOOLS = os.path.dirname(os.path.abspath(__file__))
HERE = os.path.dirname(TOOLS)
MV = os.environ.get("MPC_VST_PLUGINS") or os.path.join(HERE, "mpc-vst-plugins")      # the SDK is a submodule there


def param(p, automatable):
    """an SDK parameter as params.json has it (adapters/sdk/sdk_engine.cpp converts by the same rules)"""
    q = {"key": p["id"], "name": p["name"]}
    if p["kind"] in ("choice", "bool"):
        q["options"] = p["choices"] if p["kind"] == "choice" else ["Off", "On"]
        q["default"] = int(round(p["default"]))
        if len(q["options"]) == 2 and re.match(r"(off|-+|idle)$", q["options"][0], re.I) and re.match(r"(go|fire|trig(ger)?|press|now)\W*$", q["options"][1], re.I):
            q["momentary"] = True       # the SDK has no push button: an off / go choice is one
    elif p["kind"] == "float" and (p["log"] or p["skew"] != 1):   # 0..1, the plugin writes the text
        q.update(min=0, max=1, default=norm(p, p["default"]), dynamic_display=True)
    else:
        q.update(min=p["min"], max=p["max"], default=p["default"], dynamic_display=True)
        if p["kind"] == "int":
            q["display"] = "int"
    if not automatable:
        q["automatable"] = False
    return q


def norm(p, v):
    """mpc::Param::toNormalised for a float"""
    import math
    lo, hi = p["min"], p["max"]
    v = min(max(v, min(lo, hi)), max(lo, hi))
    if hi == lo:
        return 0
    if p["log"] and lo > 0 and hi > 0:
        return round(math.log(v / lo) / math.log(hi / lo), 9)
    return round(((v - lo) / (hi - lo)) ** p["skew"], 9)


def value(p, v):
    """a presets.json value (a number, a choice's label, true/false) in params.json's units"""
    if p["kind"] in ("choice", "bool"):
        if isinstance(v, str):
            names = p["choices"] if p["kind"] == "choice" else ["off", "on"]
            low = [str(n).lower() for n in names]
            if v.lower() not in low:
                raise SystemExit("presets.json: %s has no choice %r" % (p["id"], v))
            return low.index(v.lower())
        return int(v)
    return norm(p, float(v)) if p["log"] or p["skew"] != 1 else v


def presets(plugin, num_programs, project):
    """the plugin's own programs, then its MPC preset files' source (presets/presets.json)"""
    out = [{"name": q["name"], "program": i} for i, q in enumerate(plugin["programs"])]
    while out and re.search(r"(^|\s)-*\s*$|\b(empty|unused)\W*$", out[-1]["name"], re.I):   # "", "U07 --": empty slots for user presets; the desktop bar has its own
        out.pop()
    for q in out:
        q["name"] = q["name"].strip() or "-"
    src = os.path.join(project, "presets", "presets.json")
    if not os.path.exists(src):
        return out
    by_id = {p["id"]: p for p in plugin["params"]}
    done = {"program:" + q["name"]: dict(zip(by_id, q["values"])) for q in plugin["programs"] if q["values"]}
    names = {q["name"].lower() for q in out}
    for q in json.load(open(src, encoding="utf-8")).get("presets", []):
        vals = dict(done.get(q.get("base"), {}) if q.get("base") else {p["id"]: p["default"] for p in plugin["params"]})
        if q.get("base") and q["base"] not in done:
            print("warning: preset %r is based on %r, which is not there: left out" % (q["name"], q["base"]), file=sys.stderr)
            continue
        for k, v in q.get("values", {}).items():
            if k not in by_id:
                raise SystemExit("presets.json: %r: no parameter %r" % (q["name"], k))
            vals[k] = v
        done[q["name"]] = vals
        if q["name"].lower() not in names:
            names.add(q["name"].lower())
            out.append({"name": q["name"], "values": {k: value(by_id[k], v) for k, v in vals.items()}})
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("project")
    ap.add_argument("--out")
    ap.add_argument("--skin")
    ap.add_argument("--sdk", default=os.environ.get("MPC_SDK") or os.path.join(MV, "vendor", "mpc-plugin-builder-sdk"))
    ap.add_argument("--source", action="append")
    for o in ("--cflags", "--libs", "--libs-windows"):
        ap.add_argument(o)
    a = ap.parse_args()
    project = os.path.abspath(a.project)
    out = os.path.abspath(a.out or os.path.join(project, "desktop"))
    fw = os.path.join(a.sdk, "framework")
    if not os.path.exists(os.path.join(fw, "mpc_plugin.h")):
        sys.exit("the SDK is needed: git submodule update --init --recursive, or --sdk <checkout>")
    if not os.path.exists(os.path.join(project, "plugin.json")):
        sys.exit("%s: no plugin.json (not an SDK project)" % project)
    vst = os.path.join(out, "vst.json")
    cfg = json.load(open(vst)) if os.path.exists(vst) else {}
    b = cfg.setdefault("build", {"root": os.path.relpath(project, out), "cflags": ["-Isrc"], "libs": ["-lm"]})
    if a.source:
        b["sources"] = a.source
    elif not b.get("sources"):
        b["sources"] = sorted("src/" + f for f in os.listdir(os.path.join(project, "src")) if f.lower().endswith(".cpp"))
    for o, k in ((a.cflags, "cflags"), (a.libs, "libs"), (a.libs_windows, "libs_windows")):
        if o is not None:
            b[k] = o.split()
    if any(" " in s for s in b["sources"]) or " " in os.path.abspath(a.sdk):
        sys.exit("build_vst3.sh cannot build source or SDK paths with spaces in them")

    with tempfile.TemporaryDirectory() as tmp:   # ask the plugin
        exe = os.path.join(tmp, "dump")
        subprocess.check_call([os.environ.get("CXX", "g++"), "-O1", "-w", "-std=c++17", "-I" + fw] + b.get("cflags", []) + ["-o", exe] + b["sources"] +
                              [os.path.join(HERE, "adapters", "sdk", "sdk_dump.cpp")] + b.get("libs", []) + ["-lpthread", "-ldl"], cwd=project)
        shutil.copy(os.path.join(project, "plugin.json"), tmp)
        r = subprocess.run([exe], cwd=tmp, env=dict(os.environ, MPC_PLUGIN_FOLDER=tmp), stdout=subprocess.PIPE, timeout=60)
        if r.returncode:
            sys.exit("the plugin did not answer (exit code %d)" % r.returncode)
        d = json.loads(r.stdout.decode("utf-8", "replace"))
        plugin = d["plugin"]
        ids = [p["id"] for p in plugin["params"]]
        if len(set(ids)) != len(ids):
            sys.exit("two parameters share an id: %s" % ", ".join(sorted({i for i in ids if ids.count(i) > 1})))
        name, vendor = plugin["name"], plugin["vendor"]

        os.makedirs(out, exist_ok=True)
        dst = os.path.join(out, "build", "skin", "%s - VST - %s" % (vendor, name))
        src = a.skin or os.path.join(project, "skins")
        shutil.rmtree(os.path.join(out, "build", "skin"), ignore_errors=True)
        if os.path.exists(os.path.join(src, "TUI.json")):
            shutil.copytree(src, dst)
        else:   # as the SDK's build.py does
            pj = os.path.join(tmp, "params.json")
            json.dump(plugin, open(pj, "w"))
            args = [sys.executable, os.path.join(a.sdk, "tools", "gen_ui.py"), "--params", pj, "--out", dst, "--kit-cache", tmp]
            if os.path.exists(os.path.join(project, "ui.json")):
                args += ["--ui", os.path.join(project, "ui.json")]
            if os.path.isdir(os.path.join(project, "assets")):
                args += ["--assets-dir", os.path.join(project, "assets")]
            subprocess.check_call(args, stdout=subprocess.DEVNULL)
            print("skin: the SDK's generated one (no %s)" % os.path.join(src, "TUI.json"))

    dump = lambda f, x: open(os.path.join(out, f), "w").write(json.dumps(x, indent=1, ensure_ascii=False) + "\n")
    dump("params.json", {"name": name, "params": [param(p, d["automatable"][i]) for i, p in enumerate(plugin["params"])]})
    pre = presets(plugin, d["numPrograms"], project)
    cfg.update(name=name, vendor=vendor, uid=int(plugin["uniqueId"]).to_bytes(4, "big").decode("latin-1"), version=int(plugin["version"]),
               adapter="sdk", params="params.json", cc=False, nrpn=False)
    cfg.setdefault("so", "".join(c if c.isalnum() else "_" for c in name.lower()) + ".so")
    cfg.pop("effect", None)
    if not plugin["isInstrument"]:
        cfg["effect"] = True
    cfg.pop("presets", None)
    if pre:
        cfg["presets"] = "presets.json"
        dump("presets.json", {"presets": pre})
    cfg.setdefault("defines", {}).update(ENGINE_FLOAT=1, ENGINE_TEXT=1, HAS_SONG_POS=1, OPTION_ANSWER_INDEX=1)
    cfg["defines"].setdefault("STATE_MAX", 1048576)
    if plugin["isInstrument"]:
        cfg["defines"]["SAMPLE_ACCURATE"] = 1
    dump("vst.json", cfg)
    ignore = os.path.join(out, ".gitignore")
    if not os.path.exists(ignore):
        open(ignore, "w").write("build/\n")
    print("%s: %s, %d parameters, %d presets" % (name, "instrument" if plugin["isInstrument"] else "effect", len(ids), len(pre)))
    for cond, text in ((d["latency"], "it reports %d samples of latency, which the VST3 does not pass on" % d["latency"]),
                       (d["sendsMidi"], "it sends MIDI; the VST3 has no MIDI output"),
                       (plugin["numOutputs"] > 2, "only its first two outputs are used"),
                       (plugin["isInstrument"] and plugin["numInputs"], "its audio input stays silent"),
                       (plugin["mpe"], "MPE: the VST3 passes on channel MIDI (bend, CC 74, pressure), not VST3 note expression")):
        if cond:
            print("note: " + text)
    print("next: %s %s" % (os.path.join(TOOLS, "build_vst3.sh"), vst))


if __name__ == "__main__":
    main()
