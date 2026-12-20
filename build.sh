#!/bin/sh

set -e

# Resolve paths relative to the checkout, including when invoked elsewhere.
cd "$(dirname "$0")"

# Optional machine-specific shell settings (not tracked by Git).
if [ -f .env.local ]; then
    . ./.env.local
fi

# Local settings override the environment; otherwise use these defaults.
export TOOLCHAIN="${TOOLCHAIN:-ARCHIESDK}"
export TARGETCOPY="${TARGETCOPY:-}"

# Every build starts clean; --adfs packages the selected game build.
ADFS=no
A5000=no
OUTRO_TEST=no
for option do
    case "$option" in
        --adfs) ADFS=yes ;;
        --a5000|A5000) A5000=yes ;;
        --outro-test) OUTRO_TEST=yes ;;
        *) echo "Usage: $0 [--adfs] [--a5000|A5000] [--outro-test]" >&2; exit 1 ;;
    esac
done

export BUILD_DEFINES=""
if [ "$A5000" = yes ]; then
    BUILD_DEFINES="-DA5000"
fi

# Start directly at the outro when testing it.
if [ "$OUTRO_TEST" = yes ]; then
    BUILD_DEFINES="$BUILD_DEFINES -DOUTRO_TEST"
fi

if [ "$ADFS" = yes ]; then
    if [ -x .venv/bin/disc ]; then PATH="$PWD/.venv/bin:$PATH"; fi
    if ! command -v disc >/dev/null 2>&1; then
        echo "ADF packaging requires oaknut-disc. Install it with python3 -m pip install -r Scripts/requirements-build.txt." >&2
        exit 1
    fi
fi

if [ -z "$TARGETCOPY" ] && [ "$ADFS" != yes ]; then
    echo "Error: TARGETCOPY is empty. Set it to your emulator's hostfs directory in .env.local or the environment before building." >&2
    exit 1
fi

# Shared source list used by both makefiles. Keep this as the single source
# of truth when invoking builds through this script.
export SRCFILES="main.c game_flow.c jankfactor.c intro.c outro.c mission.c gameover.c warp.c game3d.c intercom.c math3d.c font.c palette.c entity.c ai.c missile.c asm/poly.s asm/utils.s asm/blit.s asm/fast_poly.s asm/fillcircle.s asm/line.s meshes_data.c render.c lines.c utils.c"

# Validate OBJ parts and regenerate their draw orders before compiling assets.
node Scripts/convert-to-fixed-point.js
node Scripts/bmp8_to_bin.js Scripts/prototypes/jankfactor.bmp src/bin/jankfactor.bin

cd src

if [ "$TOOLCHAIN" = "GCCSDK" ]; then
    echo "Using GCCSDK toolchain"
    make clean
    make -j4 all
    
    # Uncomment RM lines in !Run,feb for GCCSDK builds (in case they were commented by ARCHIESDK)
    sed -i.bak 's/^| RMLoad /RMLoad /' ../!SpaceChase/!Run,feb
    sed -i.bak 's/^| RMEnsure /RMEnsure /' ../!SpaceChase/!Run,feb
    rm -f ../!SpaceChase/!Run,feb.bak
elif [ "$TOOLCHAIN" = "ARCHIESDK" ]; then
    echo "Using ARCHIESDK toolchain"
    make -f Makefile clean
    make -f Makefile -j4 all
    
    # Comment out RM lines in !Run,feb for ARCHIESDK builds
    sed -i.bak 's/^RMLoad /| RMLoad /' ../!SpaceChase/!Run,feb
    sed -i.bak 's/^RMEnsure /| RMEnsure /' ../!SpaceChase/!Run,feb
    rm -f ../!SpaceChase/!Run,feb.bak
else
    echo "Unknown TOOLCHAIN: $TOOLCHAIN"
    exit 1
fi

# Install the supplied desktop icon before hostfs copying or disc staging.
cp '../Scripts/!Sprites,ff9' '../!SpaceChase/!Sprites,ff9'

# Stage only game runtime files. Meshes and screen graphics are compiled in.
if [ "$ADFS" = yes ]; then
    mkdir -p ../Images
    stage=$(mktemp -d ../Images/.build.XXXXXX)
    trap 'rm -rf "$stage"' 0
    trap 'exit 1' HUP INT TERM
    mkdir -p "$stage/files/!SpcChase/assets"
    for file in '!Boot,feb' '!Sprites,ff9' '!Run,feb' '!RunImage,ff8' 'QTMModule,ffa'; do
        cp "../!SpaceChase/$file" "$stage/files/!SpcChase/"
    done
    # ADFS E allows ten-character names; match the icon to the shorter bundle.
    node - "$stage/files/!SpcChase/!Sprites,ff9" <<'JS'
const fs = require('fs');
const assert = require('assert');
const file = process.argv[2];
const sprite = fs.readFileSync(file);
assert.strictEqual(sprite.readUInt32LE(0), 1);
const name = sprite.readUInt32LE(4);
assert.strictEqual(sprite.toString('ascii', name, name + 12).replace(/\0.*$/, ''), '!spacechase');
sprite.fill(0, name, name + 12);
sprite.write('!spcchase', name, 'ascii');
fs.writeFileSync(file, sprite);
JS
    cp ../!SpaceChase/assets/lookup "$stage/files/!SpcChase/assets/"
    cp ../intro.mod "$stage/files/!SpcChase/intro,cb6"
    cp ../ingame.mod "$stage/files/!SpcChase/ingame,cb6"
    if [ "$TOOLCHAIN" = GCCSDK ]; then
        for file in 'CallASWI,ffa' 'CLib,ffa' 'SharedULib,ffa'; do
            cp "../!SpaceChase/$file" "$stage/files/!SpcChase/"
        done
    fi
    disc create "$stage/SpaceChase.adf" --geometry e --title SpaceChase
    disc import "$stage/SpaceChase.adf" "$stage/files" --meta-format filename-riscos
    # Filename metadata supplies file types but no access bits.
    disc chmod -r "$stage/SpaceChase.adf:$.!SpcChase" WR/R
    disc validate "$stage/SpaceChase.adf"
    mv "$stage/SpaceChase.adf" ../Images/SpaceChase.adf
    rm -rf "$stage"
    echo "Created Images/SpaceChase.adf (800 KB ADFS E)"
fi

# Copy the !SpaceChase folder to hostfs, creating it if necessary
if [ -n "$TARGETCOPY" ]; then
    mkdir -p "${TARGETCOPY}/!SpaceChase"
    cp -rf ../!SpaceChase/* "${TARGETCOPY}/!SpaceChase/"
    cp ../intro.mod "${TARGETCOPY}/!SpaceChase/intro,cb6"
    cp ../ingame.mod "${TARGETCOPY}/!SpaceChase/ingame,cb6"
fi
