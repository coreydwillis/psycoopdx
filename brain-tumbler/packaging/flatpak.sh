#!/bin/sh
# Builds out/Brain_Tumbler_<version>_Linux.flatpak
set -eu
cd "$(dirname "$0")/.."

id=io.github.coreydwillis.brain-tumbler
runtime=50
version=$(python3 -c "import brain_tumbler; print(brain_tumbler.VERSION)")

work=out/flatpak
app=$work/app
files=$app/files
rm -rf "$work"
mkdir -p "$files" "$app/var"

printf '[Application]\nname=%s\nruntime=org.gnome.Platform/x86_64/%s\nsdk=org.gnome.Sdk/x86_64/%s\n\n[Extension org.freedesktop.Platform.Compat.i386]\ndirectory=lib/i386-linux-gnu\nversion=25.08\n\n[Extension org.freedesktop.Platform.GL32]\ndirectory=lib/i386-linux-gnu/GL\nversion=1.4\nversions=25.08;25.08-extra;1.4\nsubdirectories=true\nno-autodownload=true\nadd-ld-path=lib\ndownload-if=active-gl-driver\nenable-if=active-gl-driver\nautoprune-unless=active-gl-driver\nmerge-dirs=vulkan/icd.d;glvnd/egl_vendor.d;egl/egl_external_platform.d;OpenCL/vendors;lib/dri;lib/d3d;lib/gbm;vulkan/explicit_layer.d;vulkan/implicit_layer.d;vdpau\n' \
    "$id" "$runtime" "$runtime" > "$app/metadata"

lib=$files/share/brain-tumbler
mkdir -p "$lib" "$files/bin" "$files/etc" "$files/lib/i386-linux-gnu/GL" \
    "$files/share/applications" "$files/share/metainfo" \
    "$files/share/icons/hicolor/scalable/apps" \
    "$files/share/icons/hicolor/256x256/apps" \
    "$files/share/licenses/$id"
printf '/app/lib/i386-linux-gnu\n' > "$files/etc/ld.so.conf"

[ -f "brain_tumbler/native/cut-levels" ] || sh scripts/build_cut_levels.sh
if [ ! -f "brain_tumbler/native/libpsygraphics.so" ]; then
    if [ -x "./scripts/build_linux_graphics.sh" ]; then
        ./scripts/build_linux_graphics.sh
    fi
fi
if [ ! -f "brain_tumbler/native/libpsygraphics.so" ] && [ "${PSY_ALLOW_NO_SO:-0}" != "1" ]; then
    echo "ERROR: brain_tumbler/native/libpsygraphics.so not found! Build the 32-bit graphics library first." >&2
    exit 1
fi
if [ -f "build-sdl12-compat/libSDL-1.2.so.0" ]; then
    mkdir -p "$lib/lib32"
    cp -L "build-sdl12-compat/libSDL-1.2.so.0" "$lib/lib32/libSDL-1.2.so.0"
fi

# What a Recomp build needs, from the SDK. packaging/io.github.coreydwillis.brain-tumbler.json lists the same sources
if [ "${PSY_NO_RECOMP_TOOLS:-0}" != "1" ]; then
    if ! flatpak info "org.gnome.Sdk//$runtime" >/dev/null 2>&1; then
        echo "ERROR: install org.gnome.Sdk//$runtime first: flatpak install flathub org.gnome.Sdk//$runtime" >&2
        exit 1
    fi
    sources=$PWD/$work/sources
    mkdir -p "$sources/python"
    fetch() { # <name> <sha256> <url>
        curl -fsSL --retry 3 -o "$sources/$1" "$3"
        echo "$2  $sources/$1" | sha256sum -c -
    }
    fetch sdl.tar.gz e9fff7467fb60f037e6708da18b25560649e4c63edc2a69bb871b960d9cbfbba https://github.com/libsdl-org/SDL/releases/download/release-3.4.8/SDL3-3.4.8.tar.gz
    fetch innoextract.tar.xz 008efe5011476ccc4aae17c3e22038b5a1bc5c7aad2b9d4d869537bf3874d21f https://github.com/dscharrer/innoextract/releases/download/1.9/innoextract-1.9-linux.tar.xz
    fetch 7zip.tar.xz 4ca3b7c6f2f67866b92622818b58233dc70367be2f36b498eb0bdeaaa44b53f4 https://github.com/ip7z/7zip/releases/download/25.01/7z2501-linux-x64.tar.xz
    fetch pefile.whl 76f8b485dcd3b1bb8166f1128d395fa3d87af26360c2358fb75b80019b957c6f https://files.pythonhosted.org/packages/54/16/12b82f791c7f50ddec566873d5bdd245baa1491bac11d15ffb98aecc8f8b/pefile-2024.8.26-py3-none-any.whl
    fetch capstone.whl 273fd8d747d2e35c88f91450be51a603ecfaafb00d96d9f315dcb8689c86193e https://files.pythonhosted.org/packages/d1/39/17747862222bb062e86b501f1f148d5ff589b77908b080d30f7f085cbfb7/capstone-5.0.9-py3-none-manylinux_2_17_x86_64.manylinux2014_x86_64.whl
    mkdir "$sources/sdl" "$sources/innoextract" "$sources/7zip"
    tar -xzf "$sources/sdl.tar.gz" -C "$sources/sdl" --strip-components=1
    tar -xJf "$sources/innoextract.tar.xz" -C "$sources/innoextract" --strip-components=1
    tar -xJf "$sources/7zip.tar.xz" -C "$sources/7zip"
    unzip -q "$sources/pefile.whl" -d "$sources/python"
    unzip -q "$sources/capstone.whl" -d "$sources/python"
    flatpak build --filesystem="$PWD" "$app" sh "$PWD/packaging/recomp-tools.sh" /app/lib/recomp-tools \
        "$sources/sdl" "$sources/innoextract" "$sources/7zip" "$sources/python"
fi

cp -R brain_tumbler brain-tumbler "$lib/"
chmod +x "$lib/brain-tumbler"
ln -s ../share/brain-tumbler/brain-tumbler "$files/bin/brain-tumbler"
cp LICENSE "$files/share/licenses/$id/"
if [ -f "THIRD_PARTY_NOTICES.md" ]; then
    cp THIRD_PARTY_NOTICES.md "$files/share/licenses/$id/"
fi
cp "packaging/$id.desktop" "packaging/$id.Multiplayer.desktop" "$files/share/applications/"
sh ../packaging/stage-multiplayer.sh "$files"
cp "packaging/$id.metainfo.xml" "$files/share/metainfo/"
cp "packaging/$id.svg" "$files/share/icons/hicolor/scalable/apps/"
if [ -f "packaging/brain-tumbler-256.png" ]; then
    cp "packaging/brain-tumbler-256.png" "$files/share/icons/hicolor/256x256/apps/$id.png"
fi
if command -v desktop-file-validate >/dev/null 2>&1; then
    desktop-file-validate "$files/share/applications/$id.desktop"
fi
if command -v appstreamcli >/dev/null 2>&1; then
    appstreamcli validate --no-net --explain "$files/share/metainfo/$id.metainfo.xml"
fi

# Always build a complete, valid AppStream catalog into files/share/app-info/xmls/$id.xml.gz
# (note: appstreamcli compose --prefix=/app produces a 20-byte empty gzip when $files has no /app/ subdir).
rm -rf "$files/share/app-info"
mkdir -p "$files/share/app-info/xmls"
# App stores read these two sizes from a downloaded .flatpak file
for size in 64 128; do
    icons=$files/share/app-info/icons/flatpak/${size}x$size
    mkdir -p "$icons"
    cp "packaging/icons/$size.png" "$icons/$id.png"
done
python3 - "$files/share/metainfo/$id.metainfo.xml" "$files/share/app-info/xmls/$id.xml.gz" "$id" <<'PY'
import gzip, sys, xml.etree.ElementTree as ET
src, dst, app_id = sys.argv[1], sys.argv[2], sys.argv[3]
comp = ET.parse(src).getroot()
for size in ("128", "64"):
    icon = ET.SubElement(comp, "icon", {"type": "cached", "width": size, "height": size})
    icon.text = f"{app_id}.png"
stock = ET.SubElement(comp, "icon", {"type": "stock"})
stock.text = app_id
root = ET.Element("components", {"version": "0.14", "origin": "flatpak"})
root.append(comp)
xml_bytes = b'<?xml version="1.0" encoding="UTF-8"?>\n' + ET.tostring(root, encoding="utf-8") + b"\n"
with gzip.open(dst, "wb") as fh:
    fh.write(xml_bytes)
# Sanity-check the generated catalog so an empty or malformed XML can never ship
check = gzip.open(dst, "rb").read().decode("utf-8")
assert f"<id>{app_id}</id>" in check and "<project_license>" in check and "<content_rating" in check, (
    "Generated AppStream catalog XML is incomplete"
)
PY

# Fully sandboxed least-privilege permissions (no host-spawn portal escape, no forced X11 socket):
#   - 32-bit Psychonauts runs directly inside the sandbox via Compat.i386 + GL32 + bundled sdl12-compat (native Wayland)
#   - --device=dri provides GPU OpenGL acceleration without exposing raw host devices
#   - --share=network is used strictly for GitHub Releases update checks, and for multiplayer
#   - Filesystem access is scoped strictly to Psychonauts config, game folders, and update staging,
#     Downloads to find a GOG installer (read only),
#     plus the multiplayer files and Discord's socket, for invites
flatpak build-finish "$app" --command=brain-tumbler \
    --socket=wayland --socket=fallback-x11 --socket=pulseaudio \
    --share=ipc --share=network \
    --device=dri --allow=multiarch \
    --env=LD_LIBRARY_PATH=/app/lib:/app/lib/i386-linux-gnu \
    --filesystem=xdg-download:ro --filesystem=~/Games:create --filesystem="~/GOG Games:rw" --filesystem=/run/media:rw \
    --filesystem=~/.local/share/Psychonauts:create \
    --filesystem=~/.local/share/brain-tumbler:create \
    --filesystem=~/.local/share/brain-tumbler-multiplayer:create \
    --filesystem=xdg-run/discord-ipc-0 \
    --filesystem=xdg-run/discord-ipc-1 \
    --filesystem=xdg-run/discord-ipc-2 \
    --filesystem=xdg-run/discord-ipc-3 \
    --filesystem=xdg-run/discord-ipc-4 \
    --filesystem=xdg-run/discord-ipc-5 \
    --filesystem=xdg-run/discord-ipc-6 \
    --filesystem=xdg-run/discord-ipc-7 \
    --filesystem=xdg-run/discord-ipc-8 \
    --filesystem=xdg-run/discord-ipc-9 \
    --filesystem=xdg-run/app/com.discordapp.Discord:create \
    --filesystem=~/.local/share/Steam/steamapps/common/Psychonauts:rw \
    --filesystem=~/.local/share/Steam/steamapps/libraryfolders.vdf:ro \
    --filesystem=~/.var/app/com.valvesoftware.Steam/.local/share/Steam/steamapps/common/Psychonauts:rw \
    --filesystem=~/.var/app/com.valvesoftware.Steam/.local/share/Steam/steamapps/libraryfolders.vdf:ro

# With the signing key, a copy installed from the file gets its updates from the website, like one installed there
if [ -n "${FLATPAK_GPG_KEY:-}" ]; then
    GNUPGHOME=$(mktemp -d)
    export GNUPGHOME
    trap 'rm -rf "$GNUPGHOME"' EXIT
    printf '%s\n' "$FLATPAK_GPG_KEY" | gpg --batch --quiet --import
    key=$(gpg --batch --list-secret-keys --with-colons | awk -F: '/^fpr/ { print $10; exit }')
    gpg --batch --export "$key" > "$work/key.gpg"
    flatpak build-export --gpg-sign="$key" "$work/repo" "$app" stable
    set -- --gpg-sign="$key" --gpg-keys="$work/key.gpg" --repo-url=https://coreydwillis.github.io/brain-tumbler/flatpak/repo/
else
    flatpak build-export "$work/repo" "$app" stable
    set --
fi
flatpak build-bundle "$work/repo" "out/Brain_Tumbler_${version}_Linux.flatpak" "$id" stable \
    --runtime-repo=https://dl.flathub.org/repo/flathub.flatpakrepo "$@"
rm -rf "$work"
ls -lh out/*.flatpak
