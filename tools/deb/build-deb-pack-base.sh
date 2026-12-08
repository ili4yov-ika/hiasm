#!/bin/bash
set -euo pipefail

SCRIPT_DIR=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
ROOT=$(cd -- "$SCRIPT_DIR/../.." && pwd)
[ "$#" -le 1 ] || { echo "Usage: $0 [output.deb]" >&2; exit 2; }
OUTPUT=${1:-"$ROOT/hiasm-pack-base.deb"}
mkdir -p "$(dirname -- "$OUTPUT")"
PNAME=$(mktemp -d "$(dirname -- "$OUTPUT")/.hiasm-pack-base.XXXXXX")
CONTROL_DIR="$SCRIPT_DIR/hiasm-pack"
PACK_DIR="$ROOT/packs/_base"
VERSION_DIR="$ROOT/pack-ver"

cleanup() {
    rm -rf "$PNAME"
}
trap cleanup EXIT
trap 'exit 1' INT TERM

mkdir -p "$VERSION_DIR"
exec 9>"$VERSION_DIR/base.lock"
flock 9
if [[ -f "$VERSION_DIR/base" ]]; then
    VERSION=$(( $(<"$VERSION_DIR/base") + 1 ))
else
    VERSION=1
fi
DEST="$PNAME/root/usr/share/hiasm/packs/_base"
mkdir -p "$PNAME/root/DEBIAN" "$DEST"
cp "$CONTROL_DIR/control" "$CONTROL_DIR/copyright" "$PNAME/root/DEBIAN/"
tar -C "$PACK_DIR" --exclude='./elements.db' --exclude='*/build' --exclude='.goutputstream*' -cf - . |
    tar -xf - -C "$DEST"
python3 "$ROOT/tools/build_database.py" "$DEST/elements.db" "$PACK_DIR/elements.sql"

sed -i -e "s/%version%$/0.0.$VERSION/" -e 's/%pack%$/base/' -e 's/%arch%$/all/' \
    -e '/^Depends: *$/d' "$PNAME/root/DEBIAN/control"

(cd "$PNAME/root" && find usr -type f -print0 | LC_ALL=C sort -z | xargs -0 md5sum > DEBIAN/md5sums)
dpkg-deb --root-owner-group --build "$PNAME/root" "$PNAME/package.deb"
mv -T -- "$PNAME/package.deb" "$OUTPUT"
printf '%s\n' "$VERSION" > "$VERSION_DIR/base"
printf 'Package: %s\n' "$OUTPUT"
