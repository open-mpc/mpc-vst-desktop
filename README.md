# mpc-vst-desktop

MPC OS plugins on a desktop DAW. Three ways, one repo:

| | How | Status |
|---|---|---|
| **Rebuild as VST3** | Build a VST3 from source, from a port in the style of [mpc-vst-plugins](https://github.com/open-mpc/mpc-vst-plugins) or a plugin made with the MPC Plugin Builder SDK. Its MPC tabs become one desktop window with presets and settings ([how](#rebuild-a-plugin-as-a-vst3)) | Linux: loads in Reaper with the earlier window (2026-10-30). The new window on Linux and Windows: offline and Wine only (2026-12-23). See [docs/DESKTOP_PANEL.md](docs/DESKTOP_PANEL.md), [docs/DESKTOP_VST3.md](docs/DESKTOP_VST3.md) |
| **Host released plugins** | Run the released armv7/aarch64 `.so` unchanged, under an ARM JIT (dynarmic) inside a VST3 | Emulator: armv7 and aarch64 guests, Linux and Windows, `--check` verdicts ([docs/MPC_HOST.md](docs/MPC_HOST.md)) |
| **OpenMPC Host (the hosted VST3)** | One VST3 that hosts one MPC plugin at a time and switches between them: the plugin's own skin at native size, Q-Link section (4 or 8 knobs, banks, skin pages), the stock Plugin Manager running on a simulated MPC | Windows x64: tested natively with scripted clicks (2026-11-08), not yet in a DAW (Ableton Live next). **[Download the Windows preview](https://github.com/open-mpc/mpc-vst-desktop/releases/tag/vst3-v0.1.0-preview)**. Design [docs/MPC_VST3_HOST.md](docs/MPC_VST3_HOST.md), handoff [docs/HANDOFF_VST3_HOST.md](docs/HANDOFF_VST3_HOST.md) |

Goal: Windows and macOS first-class for both.

## Setup

```sh
git clone --recurse-submodules https://github.com/open-mpc/mpc-vst-desktop
```

In a clone you already have: `git submodule update --init --recursive`. `mpc-vst-plugins/` is a pinned submodule: the engine contract,
`gen_vst.py`, the skin builder and the probe ports, with the MPC Plugin Builder SDK inside it. To use another checkout, set `MPC_VST_PLUGINS=<path>`.

## Rebuild a plugin as a VST3

Turns an MPC plugin you have the source of into a VST3 for Linux or Windows, and its tabbed touch-screen skin into one window.

![Model-72 as a desktop VST3: its MPC tabs laid out as one synth panel](docs/images/desktop-panel/model-72.jpg)

![Maze Voice, laid out the same way](docs/images/desktop-panel/maze-voice.jpg)

(The plugin window's own drawing, rendered offline; the layouts are the automatic ones.)

- **One panel, no tabs.** Every control is laid out afresh in modules, in the order the sound takes: oscillators, mixer, filter, envelopes; then
  modulation, voices, effects, output. One size, one light over the whole panel, the skin's own knobs and switches.
- **Presets.** Previous / next, a searchable list, Save. Your own are ordinary `.vstpreset` files.
- **Settings behind one button**, with the window size (75 to 200 %).
- **Mouse.** Drag (Shift: fine), wheel, double-click for the default, right-click a selector for its options.
- **Both kinds of plugin:** `vst.json` ports from mpc-vst-plugins, and projects made with the MPC Plugin Builder SDK (`plugin.json` + `src/`).

### What you need

Linux with Python 3 and these packages (Debian / Ubuntu names):

```sh
sudo apt-get install build-essential pkg-config libx11-dev xvfb python3-pil python3-numpy
sudo apt-get install mingw-w64 wine64          # only for --windows
```

A `vst.json` port needs its skin built first, with mpc-vst-plugins' `tools/build_port.sh` (Docker); without one it has no window. An SDK
project brings its own. Converting an SDK project runs its code on your computer, so only do it with source you trust.

### Convert

```sh
tools/desktop_vst.sh <port>/vst.json --test                 # a vst.json port
tools/desktop_vst.sh <SDK project folder> --test            # a plugin made with the SDK
```

| Option | |
|---|---|
| `--test` | drive the plugin and its window offline (with `--windows`, also under Wine); look for "all passed" |
| `--windows` | also build the 64-bit Windows plugin |
| `--install` | copy the Linux plugin to `~/.vst3` |
| `--as-drawn` | keep the skin's own arrangement instead of the new layout, for a replica say |

The result is `build/vst3/<name>.vst3`, next to `vst.json` (an SDK project's is in its `desktop/` folder). On Windows, copy that folder to
`C:\Program Files\Common Files\VST3`. Then rescan plugins in the DAW.

### Change the layout

The automatic layout goes by the controls' names, so check it. Copy `build/desktop.json` next to `vst.json` and edit it: move controls between
rows and modules, rename them, change colours. See the result in seconds, without building the plugin:

```sh
python3 tools/desktop_panel.py preview <port>/build/skin/* <port>/build/params.h <port>/desktop.json panel.png
```

[docs/DESKTOP_PANEL.md](docs/DESKTOP_PANEL.md) has the details. In Claude Code the skill `mpc-vst-desktop` does all of this, the design review too: ask it to
convert a plugin for the desktop.

### Limits

- The new window is tested offline and under Wine only (2026-12-23): not yet in a DAW or on a real Windows machine.
- No macOS. MIDI output and the latency a plugin reports are not passed on.
- An engine library of the plugin's own must be available for the target system (`tools/sdk_vst.py --libs`, `--libs-windows`).

## Host prototype

```sh
poc/mpc_host/build.sh                              # fetches dynarmic (pinned), builds poc/mpc_host/build/mpc_host
poc/mpc_host/build/mpc_host <armv7 .so> [native .so] [seconds] [wav prefix]
poc/mpc_host/smoke.sh                              # builds a probe for armv7 and runs it emulated
```

## OpenMPC Host (VST3)

```sh
poc/mpc_host/build.sh && poc/mpc_host/build_windows.sh   # emulator, native and mingw (needs the packages listed in docs/HANDOFF_VST3_HOST.md)
vst3host/build_windows.sh                                # vst3host/build-win/OpenMPC Host.vst3
vst3host/package_windows.sh                              # dist/OpenMPC-Host-vst3-<version>-windows-x64.zip (install.bat inside)
vst3host/build_linux.sh                                  # Linux module (no editor yet), tested with tools/vst3_host_test.c
```

This repo never ships plugins, firmware, Akai's skins or the Steinberg SDK. The ABIs are hand-written.

## History

Moved from mpc-vst-plugins on 2026-11-06, with history. The desktop VST3 wrapper is by Jacob Sabella.

## Licence

MIT (see LICENSE). dynarmic, fetched at build time, is 0BSD.
