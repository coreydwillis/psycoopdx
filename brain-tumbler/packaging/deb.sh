#!/bin/sh
# Builds a native Debian/Ubuntu/Linux Mint .deb package:
#   out/Brain_Tumbler_<version>_Linux_amd64.deb
set -eu
cd "$(dirname "$0")/.."

pkg=brain-tumbler
id=io.github.coreydwillis.brain-tumbler
version=$(python3 -c "import brain_tumbler; print(brain_tumbler.VERSION)")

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

work=out/deb
root=$work/${pkg}_${version}_amd64
rm -rf "$work"
mkdir -p \
    "$root/DEBIAN" \
    "$root/usr/bin" \
    "$root/usr/share/brain-tumbler" \
    "$root/usr/share/applications" \
    "$root/usr/share/metainfo" \
    "$root/usr/share/icons/hicolor/scalable/apps" \
    "$root/usr/share/icons/hicolor/256x256/apps" \
    "$root/usr/share/doc/$pkg"

cp -R brain_tumbler brain-tumbler "$root/usr/share/brain-tumbler/"
find "$root/usr/share/brain-tumbler" -type d -name "__pycache__" -exec rm -rf {} +
find "$root/usr/share/brain-tumbler" -type f -name "*.py[co]" -delete
chmod 0755 "$root/usr/share/brain-tumbler/brain-tumbler"
ln -s ../share/brain-tumbler/brain-tumbler "$root/usr/bin/brain-tumbler"

if [ -f "build-sdl12-compat/libSDL-1.2.so.0" ]; then
    mkdir -p "$root/usr/share/brain-tumbler/lib32"
    cp -L "build-sdl12-compat/libSDL-1.2.so.0" "$root/usr/share/brain-tumbler/lib32/libSDL-1.2.so.0"
fi

cp "packaging/$id.desktop" "packaging/$id.Multiplayer.desktop" "$root/usr/share/applications/"
sh ../packaging/stage-multiplayer.sh "$root/usr"
cp "packaging/$id.metainfo.xml" "$root/usr/share/metainfo/"
cp "packaging/$id.svg" "$root/usr/share/icons/hicolor/scalable/apps/"
if [ -f "packaging/brain-tumbler-256.png" ]; then
    cp "packaging/brain-tumbler-256.png" "$root/usr/share/icons/hicolor/256x256/apps/$id.png"
fi
cp LICENSE "$root/usr/share/doc/$pkg/copyright"
if [ -f "THIRD_PARTY_NOTICES.md" ]; then
    cp THIRD_PARTY_NOTICES.md "$root/usr/share/doc/$pkg/"
fi

installed_size=$(du -sk "$root/usr" | awk '{print $1}')

cat > "$root/DEBIAN/control" <<EOF
Package: $pkg
Version: $(echo "$version" | tr - "~")
Section: games
Priority: optional
Architecture: amd64
Maintainer: Corey Willis <coreydwillis@users.noreply.github.com>
Homepage: https://github.com/coreydwillis/brain-tumbler
Installed-Size: $installed_size
Depends: python3 (>= 3.10), python3-gi, python3-gi-cairo, gir1.2-gtk-4.0, gir1.2-adw-1
Recommends: desktop-file-utils, innoextract, unar
Conflicts: psycoopdx, psychonauts-launcher
Replaces: psycoopdx, psychonauts-launcher
Suggests: gamescope, libc6-i386, git, cmake, clang
Description: Modern settings and compatibility launcher for Psychonauts (2005)
 Configure display resolution, fullscreen, VSync, graphics quality, camera and
 controller remapping, and modern compatibility fixes before launching
 Psychonauts (2005).
EOF

cat > "$root/DEBIAN/postinst" <<'EOF'
#!/bin/sh
set -e
if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database -q /usr/share/applications || true
fi
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
    gtk-update-icon-cache -q -t -f /usr/share/icons/hicolor || true
fi
EOF
chmod 0755 "$root/DEBIAN/postinst"

cat > "$root/DEBIAN/postrm" <<'EOF'
#!/bin/sh
set -e
if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database -q /usr/share/applications || true
fi
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
    gtk-update-icon-cache -q -t -f /usr/share/icons/hicolor || true
fi
EOF
chmod 0755 "$root/DEBIAN/postrm"

mkdir -p out
out_deb="out/Brain_Tumbler_${version}_Linux_amd64.deb"
dpkg-deb --build --root-owner-group "$root" "$out_deb"
rm -rf "$work"
dpkg-deb --info "$out_deb"
ls -lh "$out_deb"
