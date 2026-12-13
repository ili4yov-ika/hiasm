#!/bin/sh
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT=$(CDPATH= cd -- "$SCRIPT_DIR/../.." && pwd)
[ "$#" -le 1 ] || { echo "Usage: $0 [output.deb]" >&2; exit 2; }
OUTPUT=${1:-"$ROOT/hiasm-common.deb"}
mkdir -p "$(dirname -- "$OUTPUT")"
PNAME=$(mktemp -d "$(dirname -- "$OUTPUT")/.hiasm-common.XXXXXX")
RES="$ROOT/resources"
DEST="$PNAME/root/usr/share"

cleanup() {
    rm -rf "$PNAME"
}
trap cleanup EXIT
trap 'exit 1' INT TERM

mkdir -p "$PNAME/root"
cp -R "$SCRIPT_DIR/hiasm-common-control/." "$PNAME/root/"

mkdir -p "$DEST/hiasm/int" "$DEST/applications" "$DEST/pixmaps"
python3 "$ROOT/tools/build_database.py" --cpp-registration "$DEST/hiasm/int/hiasm.db" "$RES/hiasm.db" "$RES/hiasm.sql"
cp "$RES/hiasm.sql" "$DEST/hiasm/int/"
cp "$RES/linux/applications/hiasm.desktop" "$DEST/applications/"
cp "$RES/icons/hiasm.png" "$DEST/pixmaps/"

VERSION1=$(awk '$1 == "#define" && $2 == "HIASM_VERSION_MAJOR" {print $3}' "$ROOT/src/share.h")
VERSION2=$(awk '$1 == "#define" && $2 == "HIASM_VERSION_MINOR" {print $3}' "$ROOT/src/share.h")
VERSION3=$(awk '$1 == "#define" && $2 == "HIASM_VERSION_BUILD" {print $3}' "$ROOT/src/share.h")
VERSION4=$(awk '$1 == "#define" && $2 == "HIASM_VERSION_TWEAK" {print $3}' "$ROOT/src/share.h")
VERSION="$VERSION1.$VERSION2.$VERSION3.$VERSION4"

sed -i "s/%version%$/$VERSION/" "$PNAME/root/DEBIAN/control"

(cd "$PNAME/root" && find usr -type f -print0 | LC_ALL=C sort -z | xargs -0 md5sum > DEBIAN/md5sums)
dpkg-deb --root-owner-group --build "$PNAME/root" "$PNAME/package.deb"
mv -T -- "$PNAME/package.deb" "$OUTPUT"
printf 'Package: %s\n' "$OUTPUT"
