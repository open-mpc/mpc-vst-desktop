# Desktop panel: an MPC skin as one plugin window

An MPC skin is made for a 7 or 10 inch touch screen: 1280 x 628, a few controls per tab. On a computer the same plugin should show its
whole face at once, with presets and settings where a desktop user looks for them. This turns one into the other, for Linux and
Windows (2026-12-23, offline tests only).

```sh
tools/desktop_vst.sh <port>/vst.json --test --windows     # a generic-wrapper port (build its skin first: mpc-vst-plugins' tools/build_port.sh)
tools/desktop_vst.sh <SDK project> --test --windows       # a plugin made with the MPC Plugin Builder SDK
```

| On the MPC | On the desktop |
|---|---|
| tabs | modules of one panel, in the order the sound takes (or, `--as-drawn`, pieces of the tabs' artwork) |
| the frame every tab repeats (wood, rack ears), the plugin's name | once, around the whole panel; the name goes in the bar |
| a SETTINGS / SETUP / MIDI / MPE tab | the settings sheet behind the bar's right-hand button, with the window size (75-200 %) |
| a PRESETS / BROWSER tab, a drawn keyboard | the preset bar: previous, next, a searchable list, Save, delete |
| drawn pick-lists (an "open" flag and option buttons) | a real menu |
| a tab without artwork (the SDK's generated grids) | a frame titled with the tab's name |
| parameters on no tab | listed in the settings sheet, so nothing is lost |

User presets are ordinary `.vstpreset` files, in `~/.vst3/presets/<vendor>/<name>/` or `Documents\VST3 Presets\<vendor>\<name>\`, so
a DAW's own preset browser can see them too.

Mouse: drag a control up or down (Shift: fine), wheel, double-click for the default, right-click on a
selector for its options as a menu. Buttons, toggles and menus take a click.

## The plan: desktop.json

`tools/desktop_panel.py` proposes the layout and `build_vst3.sh` uses it as it is. To change it, copy `build/desktop.json` next to
`vst.json` and edit it. The keys are in the tool's header. The loop takes seconds, without building the plugin:

```sh
P=tools/desktop_panel.py; SKIN=<port>/build/skin/*; H=<port>/build/params.h
python3 $P propose $SKIN $H desktop.json          # a first draft
python3 $P sheet   $SKIN $H sheet.png desktop.json    # every MPC tab with its sections outlined
python3 $P preview $SKIN $H desktop.json panel.png    # the window; --show settings | presets | save | menu:<key>, --zoom 150, --set key=0.5
```

A build stops when a parameter is placed nowhere: put it in a section, `"settings"`, or `"hidden"` if it is left out on purpose.

## A new layout

A tab holds what fits 1280 x 628 and one row of Q-Links, so a filter may be spread over two tabs, and an unrelated knob fills a hole. On
a computer none of that applies. `arrange` (2026-12-23, offline) therefore drops the tabs' layout and lays every control out again:

```sh
python3 $P arrange $SKIN $H desktop.json          # rewrites the plan: "controls" sections instead of pieces of artwork
```

`build_vst3.sh` does it by itself for a plugin without a `desktop.json`. `tools/desktop_vst.sh ... --as-drawn` keeps the artwork's
own arrangement, for a skin whose drawn panel is the point (a replica).

1. **Loose parts.** Each knob, slider, switch and display is taken off its tab as a picture. Names, scales and values are printed new, in
   one hand; a switch whose captions are printed inside its touch area keeps them. Knobs get one size, and a second for those the skin
   draws larger.
2. **Modules by what a control does**, read from its key and name (`ROLES` in `tools/desktop_arrange.py`): oscillators, mixer, wavefolder,
   filter, envelopes and amp in the upper band; LFOs, controllers, voices, arpeggio, effects, stereo and output below. A name that says
   nothing goes with the controls it stood beside on the MPC.
3. **Order inside a module.** OSC 1-3 are rows with the same columns; a mixer has a column per source, level above switch; A D S R stay in
   order; knobs stand above switches; rings, operators and the like (A Steps, B Steps ...) become a table.
4. **The page.** The number of rows is chosen so that the window comes out about 1.85 : 1 with little empty space.

It is a draft from names, so look at it and correct it in the plan: move keys between rows and sections (`null` leaves a gap), change
a `"title"`, or a control's lettering with `"names": {"filter_emphasis": "EMPHASIS"}`. `"role"` only shortens names ("LFO1 Rate" is RATE
in the LFO 1 module). Known limits: a three-way switch may lose a caption that stood outside its touch area; a drawn connecting line
between controls is not carried over; purely decorative artwork is left behind.

Tried on two knob synths, a slider synth and three SDK examples: every control looks different in each of its positions, and the Linux and
Windows (Wine) tests pass (2026-12-23). Not in a DAW yet.

## One panel, one light

Every MPC tab is a finished picture with its own light: bright at its top left, dark in its far corner, a shadow along the frame. Side
by side they read as tiles. `tools/desktop_light.py` therefore takes the artwork apart and builds the face once (2026-12-23):

1. **Take the light off.** A smooth curve is fitted through what is bare panel on each tab and divided out. What is left is the print,
   the frames and the shadows under the controls, each with how far it covers the panel.
2. **One surface.** The material (brushing, leather, grain) is made anew from a bare patch (`"plain"`) over the whole window: no tile,
   no mirror, no seam.
3. **Print on it.** Lettering, lines, displays and shadows go on that surface. A control's picture that was cut out with a square of
   its tab around it loses the square.
4. **One light over all of it**, from above and left of the middle, falling off to the far corners, with shade along the frame.
   Lettering dims less than the panel, so it stays readable. `"light"` sets the strength (0 to about 1.5).

A metal strip that only some tabs have at the side is left out, and the bare band where every tab had its heading becomes panel.
Controls keep the light they were drawn with; that fits when it comes from the top left, as it mostly does. A skin lit from another side
needs its knobs drawn again.

What makes a merged panel read as one instrument (for `--as-drawn`; the first four hold for any layout):

- **One scale.** Knobs of the same kind should end up about the same size. Give rows sections of similar height, and put two low
  sections in a stack (`["filter", ["env", "lfo"]]`) rather than one in a tall row.
- **Signal flow.** Oscillators, mixer, filter, amplifier left to right on top; modulation below; output and performance last.
- **Twins beside each other.** LFO 1 and LFO 2, or rings A-D, in one row at one size.
- **Redraw what does not fit.** A small leftover page (randomise, noise, output) looks lost as artwork. `{"redraw": ["key", ...],
  "title": "OUTPUT", "cols": 3}` sets those controls afresh in a printed frame, with the skin's own knobs where it has them.
- **Equal rows.** Add up the widths of the pieces: rows of about the same total get the same scale. Move a small section to the end of
  the shorter row until they do.
- **Lines between tabs.** When the skin draws a line between the sections of a tab, `"divider": "b9b5ab"` draws one where two tabs meet.
- **Cut at drawn lines.** A `rect` should start and end on the artwork's own dividers; the sheet shows where they are.
- **Too much for one page?** Above about 80 controls, use two `"pages"` by job (SOUND, MODULATION), or `propose --tabs` to keep MPC's.

## SDK plugins

`tools/sdk_vst.py <project>` compiles the plugin for this computer, asks it for its parameters and programs, and writes
`<project>/desktop/` (`vst.json`, `params.json`, `presets.json`, `params.lock`, the skin). `adapters/sdk/sdk_engine.cpp` then drives
the unchanged plugin through its own VST2 entry, as MPC does.

- `vst.json` is written once; run again, only what the plugin reports is updated. A plugin with an engine library of its own:
  `--libs "engine/libx.a" --libs-windows "engine/libx_win.a -lws2_32"`, kept in `vst.json`. For Rust, the Windows library is
  `cargo build --release --target x86_64-pc-windows-gnu`.
- Presets are the plugin's programs, then its `presets/presets.json`. Empty slots at the end ("U07 --") are left out.
- State is the plugin's own chunk (base64). `Content/` and `plugin.json` are copied into the bundle, where `mpc::contentPath()` finds them.
- Audio is float, at the 44.1 kHz the plugin runs at on an MPC, converted to the host's rate.
- Not passed on: MIDI output, more than two outputs, an instrument's audio input, latency the plugin reports, note expression (MPE works as
  channel MIDI). The tool says so when one applies.
- A plugin that opens ALSA ports or other device-only things needs those parts behind `#ifndef MPC_DESKTOP`.

## Pieces

`tools/gen_vst.py`, `wrapper/engine.h` and the fonts come from the mpc-vst-plugins submodule; SDK plugins need its version with
`mpc_engine_float` in `engine.h`.

| File | What |
|---|---|
| `tools/desktop_vst.sh` | everything below in one command |
| `tools/desktop_panel.py` | propose, arrange, sheet, check, preview, build |
| `tools/desktop_arrange.py` | controls as loose parts; which module, which row, which order |
| `tools/desktop_light.py` | one surface and one light for the whole panel |
| `tools/desktop_skin.py` | reads `TUI.json` into a flat list |
| `tools/sdk_vst.py`, `adapters/sdk/` | SDK plugin -> port |
| `wrapper/panel_ui.h` | the window's drawing and mouse logic, no system calls |
| `wrapper/vst3_editor.c`, `wrapper/vst3_presets.h` | X11 and Win32 windows; preset files |
| `tools/panel_preview.c`, `tools/vst3_window_test.h` | the preview; the window test |
| `tools/test_desktop_panel.py` | tests of the layout tools on a made-up skin |
| `wrapper/vendor/stb_image.h`, `stb_truetype.h` | Sean Barrett's image and font readers, public domain or MIT |
