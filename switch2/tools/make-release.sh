#!/bin/bash
# Switch 2 port: packs a release, dist/<name>-<version>.zip, laid out as the SD card's root.
#
#   switch/fnxf_xiii/fnxf_xiii.nro        the homebrew (kaiHEN's hbmenu lists it)
#   switch/fnxf_xiii/shaders/*.txt        upstream's recorded shader lists (hashes and pipeline states, no shader code)
#   switch/fnxf_xiii/lang/pl.zip          upstream's Polish language pack (made with the translators' permission)
#   switch/fnxf_xiii/assets/              empty, with a note: the user's own extracted discs go there
#   README.txt, LICENSE.txt, uam2-raw-handles.patch, drako3d-queue-memory.patch
#
# Never in the zip: default.xex, disc contents, ISOs, shaders built from the game, app/generated/ (the code
# translated from the xex is only inside the NRO, see switch2/README.md, "Legal"). The script checks the staged files
# against that list before zipping.
#
# Steps:
#   1. the tree is clean (app/, sdk/, switch2/, tex/, shaders/, lang/; ALLOW_DIRTY=1 to skip), nothing builds in BUILD
#   2. ninja -C BUILD (out/nx2), without the shell's CFLAGS (they break the build: kaihen-ports README)
#   3. the ELF's build paths (the home folder, from __FILE__ and the prebuilt drako3d / uam2rt libraries) are
#      overwritten in place with a neutral one of the same length: no offset moves, the code is the same
#   4. switch2/check-elf.sh (nand-guard + cntvct_el0) on that ELF, then nacptool + elf2nro with the release's name
#   5. no personal path left in the NRO (strings), only allowed files staged, zip
#
#   switch2/tools/make-release.sh [--no-nro]
#     --no-nro       a zip without the NRO (the "sources only" option: shader lists, language pack, notes)
#   Environment:
#     VERSION        release version (default 0.1.2)
#     APP_NAME       title in hbmenu and the zip's name (default "Gungnir")
#     APP_AUTHOR     author in hbmenu (default "RAMIEL, recomp-nx")
#     BUILD          build folder (default out/nx2, configured as switch2/README.md says)
#     SKIP_BUILD=1   pack the ELF already in BUILD
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
VERSION=${VERSION:-0.1.2}
APP_NAME=${APP_NAME:-Gungnir}
APP_AUTHOR=${APP_AUTHOR:-RAMIEL, recomp-nx}
BUILD=${BUILD:-$ROOT/out/nx2}
DEVKITPRO=/opt/devkitpro
WITH_NRO=1
[ "${1:-}" = "--no-nro" ] && WITH_NRO=0

ZIPNAME=$(printf '%s' "$APP_NAME" | tr ' ' '-')-$VERSION
[ "$WITH_NRO" = 1 ] || ZIPNAME=$ZIPNAME-no-nro
die() { echo "make-release: $*" >&2; exit 1; }

# 1. clean tree, no build running
cd "$ROOT"
if [ "${ALLOW_DIRTY:-0}" != 1 ] && [ -n "$(git status --porcelain --untracked-files=no -- app sdk switch2 tex shaders lang)" ]; then
    git status --short --untracked-files=no -- app sdk switch2 tex shaders lang >&2
    die "uncommitted changes: the NRO would not match a commit (ALLOW_DIRTY=1 to pack anyway)"
fi
COMMIT=$(git rev-parse --short=12 HEAD)
# The repository itself must not name the home folder either (file contents, or links into it): a warning only, as
# the zip does not hold those files, but the repository cannot be published like that.
LEAKS=$( { git grep -I -l -F "$HOME" -- . || true; git ls-files -s | awk '$1 == "120000" {print $4}' \
    | while read -r l; do case "$(readlink "$l")" in "$HOME"*) echo "$l (link)";; esac; done; } )
[ -z "$LEAKS" ] || echo "make-release: WARNING, tracked files name the home folder (fix before publishing):" $LEAKS >&2
if pgrep -f "ninja.*$BUILD" >/dev/null; then die "a build is running in $BUILD"; fi

STAGE=$(mktemp -d)
trap 'rm -rf "$STAGE"' EXIT
APPDIR=$STAGE/switch/fnxf_xiii
mkdir -p "$APPDIR/shaders" "$APPDIR/lang" "$APPDIR/assets"

if [ "$WITH_NRO" = 1 ]; then
    # 2. build
    if [ "${SKIP_BUILD:-0}" != 1 ]; then
        env -u CFLAGS -u CXXFLAGS -u LDFLAGS -u CPPFLAGS DEVKITPRO=$DEVKITPRO ninja -C "$BUILD"
    fi
    [ -f "$BUILD/fnxf_xiii.elf" ] || die "no $BUILD/fnxf_xiii.elf"

    # 3. build paths out, in place, same length
    ELF=$STAGE/fnxf_xiii.elf
    python3 - "$BUILD/fnxf_xiii.elf" "$ELF" "$HOME" <<'EOF'
import sys
src, dst, home = sys.argv[1], sys.argv[2], sys.argv[3].rstrip('/').encode()
neutral = b'/home/build'
rep = (neutral + b'_' * len(home))[:len(home)] if len(home) >= len(neutral) else b'/' * len(home)
data = open(src, 'rb').read()
n = data.count(home)
open(dst, 'wb').write(data.replace(home, rep))
print('make-release: %d build paths neutralised in the ELF' % n)
EOF

    # 4. the safety checks on the ELF that becomes the NRO, then the NRO
    "$ROOT/switch2/check-elf.sh" "$ELF"
    "$DEVKITPRO/tools/bin/nacptool" --create "$APP_NAME" "$APP_AUTHOR" "$VERSION" "$STAGE/app.nacp"
    "$DEVKITPRO/tools/bin/elf2nro" "$ELF" "$APPDIR/fnxf_xiii.nro" --nacp="$STAGE/app.nacp" \
        --icon="$BUILD/icon/icon.jpg" --romfsdir="$BUILD/romfs" >/dev/null
    rm -f "$ELF" "$STAGE/app.nacp"

    # 5a. no personal path in the NRO
    USER_NAME=$(id -un)
    if strings -n 4 "$APPDIR/fnxf_xiii.nro" | grep -v 'LucasArts' \
        | grep -E -i -e "$HOME" -e "/$USER_NAME/" -e "$USER_NAME@" -e '/mnt/[a-z]/' -e 'Users[/\\]' -e 'Desktop[/\\]' \
        | head -20 | grep .; then
        die "personal paths left in the NRO (above)"
    fi
fi

cp shaders/fnxf_xiii_uam_paths_release.txt shaders/fnxf_xiii_variants_release.txt shaders/pipeline_list_release.txt \
    "$APPDIR/shaders/"
cp lang/pl.zip "$APPDIR/lang/"
cat > "$APPDIR/assets/PUT-YOUR-GAME-HERE.txt" <<'EOF'
Copy here the contents of YOUR OWN Final Fantasy XIII Xbox 360 discs (Title ID 535107E4, disc 1 Media ID 602A3E5A):
disc 1 first, then discs 2 and 3, skipping the files that are already there. You get default.xex, nxeart and
white_data/ here. No game file comes with this port.
EOF
cp LICENSE "$STAGE/LICENSE.txt"
cp switch2/drako/uam2-raw-handles.patch switch2/drako/drako3d-queue-memory.patch "$STAGE/"
NRO_LINE="switch/fnxf_xiii/fnxf_xiii.nro  the homebrew"
[ "$WITH_NRO" = 1 ] || NRO_LINE="(no NRO in this zip: build it from the sources, see the project page)"
cat > "$STAGE/README.txt" <<EOF
$APP_NAME $VERSION - Final Fantasy XIII (Xbox 360) on the Nintendo Switch 2 (kaiHEN)
Built from commit $COMMIT of branch switch2 of github.com/RAM-1EL/gungnir (sources and build guide).

A Switch 2 port of fnxf_xiii by recomp-nx (github.com/recomp-nx/fnxf_xiii), the static recompilation of the
Xbox 360 game for the Switch, running under kaiHEN and rendering with drako3d and uam2. The recompilation, the
renderer, the settings menu and the language packs are fnxf_xiii's work; Gungnir adds the Switch 2 layer. The code
of the port is written with Claude (Anthropic's AI). The name: Gungnir is Odin's spear, Lightning's Eidolon.

NO GAME FILE IS INCLUDED. You need your own Final Fantasy XIII Xbox 360 discs.

EXPERIMENTAL SOFTWARE, USE IT AT YOUR OWN RISK. Homebrew on the Switch 2 through kaiHEN is unofficial and carries
risks, up to bricking the console. This port writes only to the SD card (sdmc:/switch/fnxf_xiii/), never to the
console's storage, and is checked for it at each build, but it comes with no warranty of any kind.

In this zip, laid out as the SD card's root:
  $NRO_LINE
  switch/fnxf_xiii/shaders/          the shader lists the first start compiles (from fnxf_xiii)
  switch/fnxf_xiii/lang/pl.zip       Polish language pack (fnxf_xiii, from the CosmoFF fan translation)
  switch/fnxf_xiii/assets/           empty: your extracted discs go here

Install:
  1. Copy the switch folder of this zip to the root of the SD card.
  2. Copy the contents of your disc 1 to sdmc:/switch/fnxf_xiii/assets/, then discs 2 and 3, skipping the
     files already there (default.xex, nxeart, white_data/ in assets/).
  3. Start it from hbmenu. The first start compiles the game's shaders: about 8 minutes, once.

Boot menu: it opens by itself at the first start; then hold A, L or R while the game starts. Recommended
settings: handheld frame interval 1 (60 fps), 1280x720, upscaler FSR 1; or 1600x900 with FSR 1, sharper but a
little short of 60 fps in busy scenes; docked 1920x1080. 1920x1080 in handheld mode runs at 45-50 fps.
L3 + R3 shows a performance counter. Saves: sdmc:/switch/fnxf_xiii/User/.

Known limits: shader compiling at the first start (about 8 minutes, once); short hitches when the game meets a
new shader variant in play; 1920x1080 in handheld mode runs at 45-50 fps; the whole game has not been played through.

Updating from 0.1.0 or 0.1.1: replace switch/fnxf_xiii/fnxf_xiii.nro, nothing else. Saves, settings and compiled shaders stay.

Reporting a bug: say what you were doing, where, in which mode and with which settings. After a crash, copy the
folder sdmc:/switch/fnxf_xiii/log (rex_crash.log in it, if there is one) BEFORE starting the game
again: a new start can replace them. No fnxf_xiii.toml comes with this zip on purpose (it turns on performance
measurements that cost speed): do not add one unless you are asked to.
If shader compiling failed or is stuck after an update, delete sdmc:/switch/fnxf_xiii/shaders/ and copy the
three .txt files of this zip there again.

Final Fantasy XIII is (c) SQUARE ENIX. This is a fan project, not affiliated with or endorsed by SQUARE ENIX,
Microsoft or Nintendo. Gungnir by RAMIEL, on fnxf_xiii by recomp-nx.
License: GPL-3.0 (LICENSE.txt). uam2-raw-handles.patch and drako3d-queue-memory.patch: the changes to uam2
and drako3d (ouncebrew) this build uses.
EOF

# 5b. only what may be shipped
BAD=$(cd "$STAGE" && find . -type f | grep -v -E '^\./(README\.txt|LICENSE\.txt|uam2-raw-handles\.patch|drako3d-queue-memory\.patch|switch/fnxf_xiii/(fnxf_xiii\.nro|shaders/(fnxf_xiii_uam_paths|fnxf_xiii_variants|pipeline_list)_release\.txt|lang/pl\.zip|assets/PUT-YOUR-GAME-HERE\.txt))$' || true)
[ -z "$BAD" ] || die "files not on the allowed list: $BAD"
if (cd "$STAGE" && find . -iname '*.xex' -o -iname '*.iso' -o -iname '*.wmp' -o -iname '*.x360.bin' -o -iname '*.toml' -o -path '*generated*' | grep -q .); then
    die "game data in the stage"
fi

mkdir -p "$ROOT/dist"
OUT=$ROOT/dist/$ZIPNAME.zip
rm -f "$OUT"
(cd "$STAGE" && TZ=UTC zip -qrX "$OUT" .)
unzip -l "$OUT"
sha256sum "$OUT"
