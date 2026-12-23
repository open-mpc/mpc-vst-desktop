#!/usr/bin/env bash
# An MPC plugin -> a desktop VST3 in one go (docs/DESKTOP_PANEL.md):
#   tools/desktop_vst.sh <port>/vst.json | <SDK project folder> [--as-drawn] [--test] [--windows] [--install]
# A generic-wrapper port needs its skin built first (mpc-vst-plugins' tools/build_port.sh). A project made with the MPC Plugin Builder SDK (plugin.json
# and src/) is converted by tools/sdk_vst.py; pass that one's own options (--cflags, --libs) to it once, they are kept.
#   --test      tools/test_vst3.sh: sanitizer build, then the plugin and its window driven offline (with --windows also under Wine)
#   --windows   also the 64-bit Windows bundle (mingw-w64)
#   --as-drawn  without a desktop.json of its own: keep the tabs' artwork as it is drawn, piece by piece, instead of a new layout
#   --install   copy the Linux bundle to ~/.vst3
set -euo pipefail
HERE="$(cd "$(dirname "$0")/.." && pwd)"
[ $# -ge 1 ] || { sed -n '2,10s/^# \{0,1\}//p' "$0"; exit 2; }
SRC="$1"; shift
TEST=""; WIN=""; INSTALL=""
for a in "$@"; do case "$a" in --test) TEST=1 ;; --windows) WIN=1 ;; --install) INSTALL=--install ;; --as-drawn) export DESKTOP_LAYOUT=as-drawn ;; *) echo "unknown option $a" >&2; exit 2 ;; esac; done
if [ -d "$SRC" ] && [ -f "$SRC/plugin.json" ]; then
  python3 "$HERE/tools/sdk_vst.py" "$SRC"
  CFG="$SRC/desktop/vst.json"
elif [ -d "$SRC" ]; then CFG="$SRC/vst.json"
else CFG="$SRC"; fi
[ -f "$CFG" ] || { echo "$CFG: not found (a vst.json, or an SDK project with plugin.json)" >&2; exit 1; }
X=""
[ -n "${DISPLAY:-}" ] || ! command -v xvfb-run >/dev/null || X="xvfb-run -a"      # the window tests need a display
if [ -n "$TEST" ]; then $X "$HERE/tools/test_vst3.sh" "$CFG"; fi
"$HERE/tools/build_vst3.sh" "$CFG" $INSTALL
if [ -n "$WIN" ]; then
  if [ -n "$TEST" ]; then VST3_TARGET=windows $X "$HERE/tools/test_vst3.sh" "$CFG"; else VST3_TARGET=windows "$HERE/tools/build_vst3.sh" "$CFG"; fi
fi
