#!/bin/sh
# Builds out/Brain Tumbler.app (with AppIcon.icns) and
# out/Brain_Tumbler_<version>_macOS.dmg with a drag-to-Applications symlink.
set -eu
cd "$(dirname "$0")"

version=$(python3 -c "import json; print(json.load(open('../shared/product.json'))['version'])")
# macOS only takes numbers here: 2.1.0 for 2.1.0-alpha.0+128.7120afe
bundle_version=${version%%[-+]*}
# Both processor types, because the game runs on Intel Macs too
swift build -c release --arch arm64 --arch x86_64
bin=$(swift build -c release --arch arm64 --arch x86_64 --show-bin-path)

app="out/Brain Tumbler.app"
rm -rf out
mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources"

cp "$bin/BrainTumbler" "$app/Contents/MacOS/BrainTumbler"
lipo "$app/Contents/MacOS/BrainTumbler" -verify_arch arm64 x86_64
cp ../../brain_tumbler/core/hosting-options.json "$app/Contents/Resources/"
sed -e "s/@VERSION@/$version/g" -e "s/@BUNDLE_VERSION@/$bundle_version/g" Info.plist.in > "$app/Contents/Info.plist"

# Build universal (x86_64 + arm64) macOS runtime graphics enhancer dylib
if [ -f ../../native/macos/psygraphics.c ]; then
    clang -dynamiclib -arch x86_64 -arch arm64 -O2 -Wall -Wextra \
        ../../native/macos/psygraphics.c \
        -framework OpenGL -ldl -lm \
        -o "$app/Contents/Resources/libpsygraphics.dylib"
fi

# Multiplayer goes inside the app. Its build signs it.
../../../platforms/macos/build.sh
mkdir -p "$app/Contents/Helpers"
clang++ -std=c++17 -arch x86_64 -arch arm64 -mmacosx-version-min=14.0 -O2 -Wall -Wextra \
    ../../native/levels/cut-levels.cpp -o "$app/Contents/Helpers/cut-levels"
cp -R ../../../platforms/macos/out/BrainTumblerMultiplayer.app "$app/Contents/Helpers/BrainTumblerMultiplayer.app"

# Generate AppIcon.icns from 1024x1024 AppIcon.png
if [ -f AppIcon.png ]; then
    iconset=out/AppIcon.iconset
    mkdir -p "$iconset"
    sips -z 16 16     AppIcon.png --out "$iconset/icon_16x16.png"      > /dev/null
    sips -z 32 32     AppIcon.png --out "$iconset/icon_16x16@2x.png"   > /dev/null
    sips -z 32 32     AppIcon.png --out "$iconset/icon_32x32.png"      > /dev/null
    sips -z 64 64     AppIcon.png --out "$iconset/icon_32x32@2x.png"   > /dev/null
    sips -z 128 128   AppIcon.png --out "$iconset/icon_128x128.png"    > /dev/null
    sips -z 256 256   AppIcon.png --out "$iconset/icon_128x128@2x.png" > /dev/null
    sips -z 256 256   AppIcon.png --out "$iconset/icon_256x256.png"    > /dev/null
    sips -z 512 512   AppIcon.png --out "$iconset/icon_256x256@2x.png" > /dev/null
    sips -z 512 512   AppIcon.png --out "$iconset/icon_512x512.png"    > /dev/null
    cp AppIcon.png                      "$iconset/icon_512x512@2x.png"
    iconutil -c icns "$iconset" -o "$app/Contents/Resources/AppIcon.icns"
    rm -rf "$iconset"
fi

# Bundle self-contained arm64 innoextract + unar inside Brain Tumbler.app/Contents/Resources/tools
# so users can unpack GOG offline backup installers (including RAR-packed .bin parts) with zero Homebrew or Terminal commands.
# Pass all helpers to a single dylibbundler invocation so -od does not wipe previously bundled dylibs.
tools_dir="$app/Contents/Resources/tools"
set --
for helper in innoextract unar; do
    if command -v "$helper" >/dev/null 2>&1; then
        mkdir -p "$tools_dir/libs"
        cp "$(command -v "$helper")" "$tools_dir/$helper"
        chmod +x "$tools_dir/$helper"
        set -- "$@" -x "$tools_dir/$helper"
    fi
done
if [ "$#" -gt 0 ] && command -v dylibbundler >/dev/null 2>&1; then
    dylibbundler -od -b "$@" -d "$tools_dir/libs" -p "@executable_path/libs/"
fi

# Ad-hoc sign embedded tools & dylibs first, then the app bundle (inside-out)
if [ -d "$tools_dir/libs" ]; then
    find "$tools_dir/libs" -type f -name '*.dylib' -exec codesign --force --sign - {} \;
fi
for helper in innoextract unar; do
    if [ -f "$tools_dir/$helper" ]; then
        codesign --force --sign - "$tools_dir/$helper"
    fi
done

# Verify bundled tools and dylibs are completely self-contained (no Homebrew/local refs, no missing libs)
verify_macho_deps() {
    target="$1"
    if otool -L "$target" | tail -n +2 | grep -E "^[[:space:]]*(/opt/homebrew|/usr/local)/"; then
        echo "ERROR: $target still references non-system dylibs" >&2
        exit 1
    fi
    otool -L "$target" | awk '/@executable_path\/libs\// { print $1 }' | while read -r ref; do
        libname="${ref#@executable_path/libs/}"
        if [ ! -f "$tools_dir/libs/$libname" ]; then
            echo "ERROR: $target references missing bundled dylib: $libname" >&2
            exit 1
        fi
    done
}
for helper in innoextract unar; do
    if [ -f "$tools_dir/$helper" ]; then
        verify_macho_deps "$tools_dir/$helper"
    fi
done
if [ -d "$tools_dir/libs" ]; then
    for lib in "$tools_dir/libs"/*.dylib; do
        [ -f "$lib" ] || continue
        verify_macho_deps "$lib"
    done
fi
if [ -f "$tools_dir/innoextract" ]; then
    "$tools_dir/innoextract" --version >/dev/null
fi
if [ -f "$tools_dir/unar" ]; then
    "$tools_dir/unar" -v >/dev/null
fi
if [ -f "$app/Contents/Resources/libpsygraphics.dylib" ]; then
    codesign --force --sign - "$app/Contents/Resources/libpsygraphics.dylib"
fi
codesign --force --sign - "$app/Contents/Helpers/cut-levels"
codesign --force --sign - "$app"
codesign --verify --deep --strict "$app"

# Stage DMG with Brain Tumbler.app and a drag-to-Applications symlink
stage=out/dmg
mkdir -p "$stage"
cp -R "$app" "$stage/"
ln -s /Applications "$stage/Applications"

dmg="out/Brain_Tumbler_${version}_macOS.dmg"
hdiutil create -volname "Brain Tumbler" -srcfolder "$stage" -ov -format UDZO "$dmg"
rm -rf "$stage"
ls -lh out/*.dmg
