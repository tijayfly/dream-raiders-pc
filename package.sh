#!/bin/sh
# Builds the port and packs the release zip into release/.
set -e
cd "$(dirname "$0")"
./build.sh
V=$(sed -n 's/.*PORT_VERSION_STR "\(.*\)"/\1/p' src/version.h)
N=DreamRaiders-PC-Port-v$V-Windows
rm -rf "release/$N" "release/$N.zip"
mkdir -p "release/$N"
cp build/DreamRaidersPC.exe build/d3d9.dll recomplauncher.json LICENSE "release/$N/"
cp README.md "release/$N/README.md"
cp third_party/imgui/LICENSE.txt "release/$N/THIRD-PARTY-LICENSE-imgui.txt"
(cd release && zip -q -9 -r "$N.zip" "$N")
rm -rf "release/$N"
echo "packed release/$N.zip"
