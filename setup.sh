#!/bin/sh
# Fetches the decompilation this port builds on, at the commit these edits were written against, and lays the port over
# it. Usage: ./setup.sh [directory]   (default: ./upstream)
set -e
UPSTREAM=https://github.com/fuddlesworth/pokebw2.git
COMMIT=1a39d85b7ebb9689de3b6d976521927b30003249
HERE=$(cd "$(dirname "$0")" && pwd)
DEST=${1:-"$HERE/upstream"}

if [ ! -d "$DEST/.git" ]; then
    git clone "$UPSTREAM" "$DEST"
fi
git -C "$DEST" fetch origin
git -C "$DEST" checkout --detach "$COMMIT"

# The host layer replaces the one of that commit; the game sources get line edits, applied to clean copies.
# (whole: files that commit had and the port no longer does are not left behind)
rm -rf "$DEST/pc"
mkdir "$DEST/pc"
cp -R "$HERE/pc/." "$DEST/pc/"
while read -r file; do
    git -C "$DEST" checkout -- "$file"
    ed -s "$DEST/$file" < "$HERE/patches/$file.ed"
done < "$HERE/patches/FILES"

echo "Port laid over $DEST. Build the decompilation there first (its README says how), then:"
echo "  cmake -S $DEST/pc -B $DEST/build/pc -G Ninja -DCMAKE_BUILD_TYPE=Release \\"
echo "    -DCMAKE_C_FLAGS='-Wno-error=sometimes-uninitialized -Wno-error=tautological-constant-out-of-range-compare' \\"
echo "    && cmake --build $DEST/build/pc"
