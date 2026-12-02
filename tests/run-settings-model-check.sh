#!/bin/sh
# Host-side compile + behaviour check for the shared settings model.
# A normal C++ compiler is enough: the BB10 cross toolchain (qcc / /opt/bbndk)
# is NOT required, so this runs on any dev box.
#
#   usage: tests/run-settings-model-check.sh
#
# The quick card and the full settings page both build their rows from
# settingsitems.cpp, so that a value shown in one is the value shown in the
# other.  This lifts that file's model code verbatim
# (extract_settings_block.py), compiles it against minimal Qt stand-ins and
# checks the properties the two surfaces rely on.
set -e

here=$(cd "$(dirname "$0")" && pwd)
src="$here/../settingsitems.cpp"
hdr="$here/../settingsitems.h"
tmp=${TMPDIR:-/tmp}/bgsettings.$$
cxx=${CXX:-g++}

[ -f "$src" ] || { echo "missing: $src" >&2; exit 1; }
[ -f "$hdr" ] || { echo "missing: $hdr" >&2; exit 1; }
mkdir -p "$tmp"
trap 'rm -rf "$tmp"' EXIT INT TERM

python3 "$here/extract_settings_block.py" "$src" "$hdr" "$tmp"

echo "== compiling with $cxx =="
$cxx -std=c++11 -Wall -Wextra -Wno-unused-parameter \
     -I"$here" -I"$tmp" \
     -o "$tmp/hostcheck" "$here/settings_model_hostcheck.cpp"

echo "== replaying the model =="
"$tmp/hostcheck"
