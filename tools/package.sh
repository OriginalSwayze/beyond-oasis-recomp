#!/bin/bash
# Makes the ready-to-play download: package.sh <BeyondOasis.exe built with -DFROM_ROM=ON> <out.zip>
# The program is at the top of the zip, so game launchers find it and "Extract all" gives one
# tidy folder. It holds no game code; the player adds their own ROM.
set -e
exe=$1; out=$(realpath -m "$2"); root=$(cd "$(dirname "$0")/.." && pwd)
stage=$(mktemp -d)
mkdir "$stage/rom"
cp "$exe" "$stage/BeyondOasis.exe"
cat > "$stage/READ ME.txt" <<'TXT'
BEYOND OASIS

1. Put your Beyond Oasis or Story of Thor ROM in the "rom" folder (.md, .bin, .gen or .zip).
   You can skip this if the ROM is in your Downloads folder.
2. Open BeyondOasis.exe and press Play.

No ROM is included. You need your own copy of the cartridge.

Using Quiver, LaunchBox, Steam or another launcher? Point it at BeyondOasis.exe.
Add --no-launcher to its arguments to go straight into the game.

To update, unzip the new version over this folder. Settings, saves and save states stay: they
are in this folder too.

Windows may say it protected your PC, because the program is not code-signed. Choose
"More info", then "Run anyway".

https://github.com/OriginalSwayze/beyond-oasis-recomp
TXT
echo "Put your Beyond Oasis or Story of Thor ROM in this folder (.md, .bin, .gen or .zip)." > "$stage/rom/Put your ROM here.txt"
{
  echo "Beyond Oasis Recomp"; echo; cat "$root/LICENSE"
  for lib in "SDL2:sdl2/LICENSE.txt" "ymfm:ymfm/LICENSE" "z80:z80/LICENSE"; do
    printf '\n\n======== %s ========\n\n' "${lib%%:*}"; cat "$root/third_party/${lib#*:}"
  done
  printf '\n\n======== Musashi ========\n\n'; sed -n '/^LICENSE AND COPYRIGHT/,/^AVAILABILITY/p' "$root/third_party/musashi/readme.txt" | sed '$d'
} > "$stage/LICENSES.txt"
sed -i 's/\r$//; s/$/\r/' "$stage"/*.txt "$stage"/rom/*.txt
rm -f "$out"
python - "$stage" "$out" <<'PY'
import os, sys, zipfile
stage, out = sys.argv[1:]
with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for name in ('BeyondOasis.exe', 'READ ME.txt', 'rom/Put your ROM here.txt', 'LICENSES.txt'):
        z.write(os.path.join(stage, name), name)
PY
rm -rf "$stage"
