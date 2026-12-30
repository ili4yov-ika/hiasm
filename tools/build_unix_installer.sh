#!/usr/bin/env bash
# Package an existing Release build using the Qt SDK that built it.
set -euo pipefail

if [[ $# != 3 ]]; then
    echo "Usage: bash $0 BUILD_DIR QT_DIR OUTPUT_DIR" >&2
    exit 2
fi

build_dir=$(cd "$1" && pwd -P)
qt_dir=$(cd "$2" && pwd -P)
mkdir -p "$3"
output=$(cd "$3" && pwd -P)
if [[ ! -f "$qt_dir/lib/cmake/Qt6/Qt6Config.cmake" ]]; then
    echo "Qt SDK not found in $qt_dir" >&2
    exit 1
fi
version=$(sed -n 's/^CMAKE_PROJECT_VERSION:STATIC=\([0-9][0-9.]*\)$/\1/p' "$build_dir/CMakeCache.txt")
test -n "$version"

temp=$(mktemp -d)
trap 'rm -rf -- "$temp"' EXIT
payload="$temp/payload"
prefix="$payload/opt/hiasm"
sdk="$prefix/packs/cpp/compiler/qt6"
if ! cmake --install "$build_dir" --prefix "$prefix" >"$temp/install.log" 2>&1; then
    tail -n 50 "$temp/install.log" >&2
    exit 1
fi
mkdir -p "$sdk"
rsync -a --exclude='*.debug' --exclude='*.dSYM/' --exclude='/doc/' "$qt_dir/" "$sdk/"
printf '[Paths]\nPrefix=../packs/cpp/compiler/qt6\n' >"$prefix/bin/qt.conf"
if [[ -n "${HIASM_RUFFLE_DIR:-}" ]]; then
    test -f "$HIASM_RUFFLE_DIR/ruffle.js"
    mkdir -p "$prefix/packs/cpp/qt/ruffle"
    cp -R "$HIASM_RUFFLE_DIR/." "$prefix/packs/cpp/qt/ruffle/"
fi

case "$(uname -s)" in
    Linux)
        arch=$(dpkg --print-architecture)
        mkdir -p "$payload/DEBIAN" "$payload/usr/bin" "$payload/usr/share"
        ln -s ../../opt/hiasm/bin/hiasm "$payload/usr/bin/hiasm"
        mv "$prefix/share/applications" "$prefix/share/pixmaps" "$payload/usr/share/"
        size=$(du -sk "$payload" | cut -f 1)
        cat >"$payload/DEBIAN/control" <<EOF
Package: hiasm-studio
Version: $version
Architecture: $arch
Maintainer: HiAsm Studio <29336433+ili4yov-ika@users.noreply.github.com>
Section: devel
Priority: optional
Installed-Size: $size
Depends: libc6 (>= 2.39), libstdc++6, g++, cmake (>= 3.22), ninja-build, libasound2t64, libdbus-1-3, libfontconfig1, libegl1, libgl-dev, libgbm1, libglib2.0-0t64, libnss3, libssl3t64, libx11-xcb1, libxcb-cursor0, libxcb-icccm4, libxcb-keysyms1, libxcb-render-util0, libxcb-shape0, libxcb-xinerama0, libxcomposite1, libxdamage1, libxfixes3, libxi6, libxkbcommon0, libxkbcommon-x11-0, libxtst6
Homepage: https://github.com/ili4yov-ika/hiasm
Description: HiAsm Studio visual development environment
 Build and debug applications from HiAsm schemes. Includes the native
 packages, RTCG and Qt SDK.
EOF
        artifact="hiasm-studio_${version}_${arch}.deb"
        ;;
    Darwin)
        arch=$(uname -m)
        bundle="$payload/Applications/HiAsm Studio.app/Contents"
        mkdir -p "$bundle/MacOS" "$payload/usr/local/bin"
        ln -s /opt/hiasm/bin/hiasm "$payload/usr/local/bin/hiasm"
        cat >"$bundle/MacOS/launch" <<'EOF'
#!/bin/sh
exec /opt/hiasm/bin/hiasm "$@"
EOF
        chmod +x "$bundle/MacOS/launch"
        cat >"$bundle/Info.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>CFBundleIdentifier</key><string>org.hiasm.studio</string>
    <key>CFBundleName</key><string>HiAsm Studio</string>
    <key>CFBundlePackageType</key><string>APPL</string>
    <key>CFBundleExecutable</key><string>launch</string>
    <key>CFBundleShortVersionString</key><string>$version</string>
    <key>CFBundleVersion</key><string>$version</string>
</dict>
</plist>
EOF
        plutil -lint "$bundle/Info.plist"
        artifact="HiAsm_Studio_${version}_macOS_${arch}.pkg"
        ;;
    *) echo "Unsupported platform: $(uname -s)" >&2; exit 1 ;;
esac

# Test relocated libraries, plugins, catalogs and compilation against the bundled SDK.
(
    unset LD_LIBRARY_PATH DYLD_LIBRARY_PATH DYLD_FRAMEWORK_PATH QT_PLUGIN_PATH QT_QPA_PLATFORM_PLUGIN_PATH
    unset HIASM_PACKS_DIR HIASM_USER_PACKS_DIR HIASM_QT_DIR HIASM_WEB_QT_DIR
    export XDG_CONFIG_HOME="$temp/config" XDG_DATA_HOME="$temp/data"
    QT_QPA_PLATFORM=offscreen "$prefix/bin/hiasm" --check "$prefix/packs/cpp/new/QtForm.sha"
    "$prefix/bin/hiasm" --build "$prefix/packs/cpp/example/hello.sha" "$temp/hello"
    "$temp/hello" | grep -Fx 'Hello from C++17'
)

if [[ "$artifact" == *.deb ]]; then
    dpkg-deb --root-owner-group -Zzstd --build "$payload" "$temp/$artifact"
    dpkg-deb --info "$temp/$artifact"
else
    pkgbuild --root "$payload" --identifier org.hiasm.studio --version "$version" --install-location / "$temp/$artifact"
    pkgutil --payload-files "$temp/$artifact" >"$temp/pkg-files"
    grep -Ex '(\./)?opt/hiasm/bin/hiasm' "$temp/pkg-files"
fi
mv "$temp/$artifact" "$output/$artifact"
(
    cd "$output"
    if [[ "$artifact" == *.deb ]]; then
        sha256sum "$artifact"
    else
        shasum -a 256 "$artifact"
    fi >"$artifact.sha256"
)
printf 'Installer: %s\n' "$output/$artifact"
