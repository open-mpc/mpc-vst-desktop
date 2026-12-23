---
name: mpc-vst-desktop
description: Convert an MPC plugin (a vst.json wrapper port, or a project made with the MPC Plugin Builder SDK) into a VST3 for a computer DAW on Linux or Windows, and turn its tabbed MPC touch-screen skin into one desktop panel - tabs merged into one cohesive face, settings behind a gear, a preset bar and browser. Use when the user wants a desktop / DAW / VST3 / Reaper / Ableton / Windows version of an MPC or Force plugin, wants its tabs untabbed or its UI laid out for a big screen, or asks to edit desktop.json.
---

# MPC plugin -> desktop VST3 with one panel

Read `docs/DESKTOP_PANEL.md` first (the layout file, what goes where, limits); `docs/DESKTOP_VST3.md` for the wrapper and tests.
Work offline; no device is involved.

## 1. Convert
- `vst.json` port: its skin must exist (`<port>/build/skin/`). `mpc-vst-plugins/tools/build_port.sh` makes it (Docker), or `python3
  mpc-vst-plugins/tools/gen_vst.py <port>/vst.json` alone when the skin art needs no Docker.
- SDK project (`plugin.json` + `src/`): needs `git submodule update --init --recursive`, or `MPC_SDK`. With an engine
  library, run `tools/sdk_vst.py <project> --libs "..." [--libs-windows "..."]` once.
- Then `tools/desktop_vst.sh <vst.json | project> --test --windows`. A repo with both a `vst.json` and an SDK version: use the one the
  user releases.

Needed: gcc/g++, `libx11-dev`, `xvfb`, python3 with Pillow and numpy; for Windows `mingw-w64` and `wine`.

## 2. Look at the draft before showing it
`desktop_panel.py sheet` and `preview`, then open the pictures. Look for:
- controls of one kind at clearly different sizes; rows with holes; a title or frame line cut off
- light: the panel must read as one lit surface. A step in brightness, a square around a knob or a dark line where two tabs meet is a
  fault (docs, "One panel, one light"): fix the plan's `rect`/`rails`/`plain`, or `tools/desktop_light.py`, not the picture
- something repeated (a logo, a master volume on two tabs: `"drop"` one), or belonging to no section
- "# MORE" in `"settings"`: parameters no MPC tab shows. Decide with the user's docs: a real control gets a redrawn section, a leftover
  goes to `"hidden"`. Never hide one silently; name them in the report.

## 3. Lay it out as a synthesizer's panel
The draft has already been through `desktop_panel.py arrange`: no MPC pages, no Q-Link rows, controls in modules by function (docs, "A new
layout"). It sorts by names only, so now do what a panel designer does. Copy `build/desktop.json` next to `vst.json`; read the plugin's
manual or source for what each control really does; then edit the `"controls"` rows:
- Is every control in the module where a player looks for it? An envelope amount belongs to what it moves, a drive to its stage.
- Order within a module: the one turned most (cutoff, rate) first, its companions next to it, switches with the knob they switch.
- Twins (OSC 1-3, LFO 1/2) in the same order and columns. No lone control in a wide module: join two small modules.
- Titles and `"names"` in the plugin's own words; no name cut to something ambiguous, no two alike in one module.
- Every switch says what its positions are. Test one with `--set key=1`.
A plan made before this step existed: run `arrange` on it. Ask before replacing one the user edited by hand.

### As drawn instead
When the user wants the skin's own drawn arrangement (a replica), `tools/desktop_vst.sh ... --as-drawn` keeps pieces of the tabs. Then:
1. Rows by signal flow: sources, mixer, filter, amp; then modulation; then effects, performance, output.
2. Sections of like height in a row; stacks for low ones; twins (LFO 1 / LFO 2) side by side at one size.
3. `"redraw"` for leftovers that look lost as artwork. Do not redraw the parts that give the plugin its look.
4. More than about 80 controls: two pages by job, not MPC's tabs.
5. Row widths that add up to about the same, so knobs are one size; `"divider"` if the skin draws lines between sections.
Preview after each change (seconds). Check `--show settings`, `--show presets`, and one `--show menu:<key>` too.

A plugin whose skin is the SDK's plain generated grid has no look to keep: offer a real design first (mpc-vst-plugins'
`docs/SKIN_3D.md` and `mpc-vst-plugin` skill), since the panel can only be as good as the art.

## 4. Test and hand over
- `tools/desktop_vst.sh ... --test --windows` must end in "all passed" twice. Read FAIL lines; do not weaken the test.
- An engine that does not compile for Windows: guard the device-only parts (`MPC_DESKTOP`, `_WIN32`) in the port, not in the wrapper.
- `--install` writes to `~/.vst3`; on a computer the user works on, ask first. For Windows, tell them to copy the `.vst3` folder to
  `C:\Program Files\Common Files\VST3`.
- Say what was not tried: a real DAW, real Windows, macOS (not supported).
- Commit `desktop.json`, `params.lock` and, for SDK projects, `desktop/*.json`; never `build/`.
- Keep parameter order, uid, vendor and name: a saved DAW project finds the plugin and its values by them.

## Changing the tools
`python3 tools/test_desktop_panel.py`, previews of a knob synth, a slider synth and a generated grid side by side (a rule that helps one
often spoils another), then `test_vst3.sh` on a wrapper port, an SDK instrument and an SDK effect (the SDK's own
examples do). `wrapper/panel_ui.h` is shared by both systems and the preview: no system calls in it. Docs sync:
`docs/DESKTOP_PANEL.md`, `docs/DESKTOP_VST3.md`, this skill.
