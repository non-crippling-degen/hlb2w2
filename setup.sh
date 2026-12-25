#!/bin/sh
# Fetches the decompilation this port builds on, at the commit these edits were written against, and lays the port over
# it. Usage: ./setup.sh [directory]   (default: ./upstream)
#
# Nothing of yours is deleted. Before anything in the checkout is touched, the script checks that the directory is
# the decompilation's own repository and that no file it would replace or remove has been changed, added or left
# there by you; if one has, it lists them and stops. The new files are made in a staging directory first, so a patch
# that fails leaves the checkout as it was. What an earlier run installed is recorded in .hlb2w2-installed, which is
# how a later run tells its own files from yours.
set -eu
UPSTREAM=${HLB2W2_UPSTREAM:-https://github.com/fuddlesworth/pokebw2.git}
COMMIT=1a39d85b7ebb9689de3b6d976521927b30003249
# A commit only the decompilation has: its first. A repository without it is some other repository.
ROOT_COMMIT=${HLB2W2_ROOT_COMMIT:-}
HERE=$(cd "$(dirname "$0")" && pwd)
# No argument at all means ./upstream; an empty one is a mistake, not a request for the default
if [ $# -eq 0 ]; then
    DEST="$HERE/upstream"
else
    DEST=$1
fi
MANIFEST=.hlb2w2-installed

fail() {
    echo "setup.sh: $*" >&2
    exit 1
}

hash_of() {
    if command -v shasum >/dev/null 2>&1; then
        shasum -a 256 "$1" | cut -d' ' -f1
    else
        sha256sum "$1" | cut -d' ' -f1
    fi
}

# ---- the destination ---------------------------------------------------------------------------------------------
[ -n "$DEST" ] || fail "no destination given"
case "$DEST" in
-*) fail "the destination may not begin with a dash: $DEST" ;;
esac
[ -f "$HERE/patches/FILES" ] && [ -d "$HERE/pc" ] || fail "run it from the port's own directory (pc/ and patches/ are missing beside it)"
if [ -L "$DEST" ]; then
    fail "the destination is a symbolic link; give the directory itself: $DEST"
fi
if [ -e "$DEST" ] && [ ! -d "$DEST" ]; then
    fail "the destination exists and is not a directory: $DEST"
fi
if [ ! -e "$DEST" ]; then
    PARENT=$(dirname "$DEST")
    [ -d "$PARENT" ] || fail "the destination's parent directory does not exist: $PARENT"
    # A new directory inside some other checkout is refused, but for the port's own ./upstream, which it ignores
    if [ "$DEST" != "$HERE/upstream" ] && git -C "$PARENT" rev-parse --show-toplevel >/dev/null 2>&1; then
        fail "$DEST would be inside another repository ($(git -C "$PARENT" rev-parse --show-toplevel)); nothing was changed"
    fi
    FRESH=1
else
    FRESH=0
fi
if [ "$FRESH" = 0 ]; then
    DEST=$(cd "$DEST" && pwd -P)
    case "$DEST" in
    / | "$HOME" | "$HERE") fail "refusing to install into $DEST" ;;
    esac
    # An existing directory has to be a checkout of the decompilation, and the top of it
    if [ -z "$(ls -A "$DEST")" ]; then
        # An empty directory is filled by a clone, unless it lies inside some other checkout
        if git -C "$DEST" rev-parse --show-toplevel >/dev/null 2>&1; then
            fail "$DEST is inside another repository ($(git -C "$DEST" rev-parse --show-toplevel)); nothing was changed"
        fi
        FRESH=1
    else
        [ -e "$DEST/.git" ] || fail "$DEST is not empty and is not a git checkout; nothing was changed"
        TOP=$(git -C "$DEST" rev-parse --show-toplevel 2>/dev/null) || fail "$DEST is not a git checkout; nothing was changed"
        [ "$(cd "$TOP" && pwd -P)" = "$DEST" ] || fail "$DEST is inside another repository ($TOP); nothing was changed"
    fi
fi

if [ "$FRESH" = 1 ]; then
    git clone "$UPSTREAM" "$DEST" || fail "could not clone $UPSTREAM"
    DEST=$(cd "$DEST" && pwd -P)
fi

# ---- the repository's identity -------------------------------------------------------------------------------------
if ! git -C "$DEST" cat-file -e "$COMMIT^{commit}" 2>/dev/null; then
    git -C "$DEST" fetch origin || fail "could not fetch from the checkout's origin; nothing was changed"
fi
git -C "$DEST" cat-file -e "$COMMIT^{commit}" 2>/dev/null ||
    fail "$DEST does not hold commit $COMMIT: it is not the decompilation this port is written against; nothing was changed"
if [ -n "$ROOT_COMMIT" ]; then
    git -C "$DEST" merge-base --is-ancestor "$ROOT_COMMIT" "$COMMIT" 2>/dev/null ||
        fail "$DEST is not the expected repository; nothing was changed"
fi
# The port's own pc/CMakeLists.txt must exist at that commit: the decompilation has a pc/ layer of its own there
git -C "$DEST" cat-file -e "$COMMIT:pc/CMakeLists.txt" 2>/dev/null ||
    fail "commit $COMMIT in $DEST has no pc/ layer: not the expected repository; nothing was changed"
for path in "$DEST/pc" "$DEST/src" "$DEST/include" "$DEST/lib"; do
    [ ! -L "$path" ] || fail "$path is a symbolic link; nothing was changed"
done

# ---- what is the user's ----------------------------------------------------------------------------------------------
# Every path this run would write or remove: the port's pc/ files, the game files it edits, and what an earlier run
# or that commit left under pc/ that the port no longer has.
WORK=$(mktemp -d "${TMPDIR:-/tmp}/hlb2w2-setup.XXXXXX") || fail "could not make a working directory"
STAGE="$WORK/stage"
cleanup() {
    # Only this run's own working directory, by the name mktemp gave it
    case "$WORK" in
    */hlb2w2-setup.*) rm -rf "$WORK" ;;
    esac
}
trap cleanup EXIT
trap 'cleanup; exit 130' INT TERM HUP

(cd "$HERE/pc" && find . -type f | sed 's|^\./|pc/|' | LC_ALL=C sort) >"$WORK/new-pc"
LC_ALL=C sort "$HERE/patches/FILES" >"$WORK/new-game"
git -C "$DEST" ls-tree -r --name-only "$COMMIT" -- pc | LC_ALL=C sort >"$WORK/upstream-pc"
if [ -f "$DEST/$MANIFEST" ]; then
    cut -d' ' -f2- "$DEST/$MANIFEST" | LC_ALL=C sort >"$WORK/old-installed"
else
    : >"$WORK/old-installed"
fi

# A file is ours to replace when it is as the last run left it, or (never installed before) tracked and unchanged.
: >"$WORK/yours"
check_path() {
    file=$1
    [ -e "$DEST/$file" ] || [ -L "$DEST/$file" ] || return 0
    if [ -L "$DEST/$file" ] || [ ! -f "$DEST/$file" ]; then
        echo "$file (not a regular file)" >>"$WORK/yours"
        return 0
    fi
    now=$(hash_of "$DEST/$file")
    then=$(grep -F " $file" "$DEST/$MANIFEST" 2>/dev/null | awk -v f="$file" '{ p = $0; sub(/^[^ ]* /, "", p); if (p == f) print $1 }' | head -1)
    if [ -n "$then" ]; then
        [ "$now" = "$then" ] || echo "$file (changed since the last setup)" >>"$WORK/yours"
        return 0
    fi
    # Never installed by setup: it is the checkout's own only if git tracks it and it is unchanged, staged or not
    if git -C "$DEST" ls-files --error-unmatch -- "$file" >/dev/null 2>&1; then
        git -C "$DEST" diff --quiet HEAD -- "$file" 2>/dev/null || echo "$file (changed from the checkout's own)" >>"$WORK/yours"
    else
        echo "$file (not the decompilation's, and not installed by setup)" >>"$WORK/yours"
    fi
}
cat "$WORK/new-pc" "$WORK/new-game" "$WORK/upstream-pc" "$WORK/old-installed" | LC_ALL=C sort -u >"$WORK/touched"
while IFS= read -r file; do
    [ -n "$file" ] && check_path "$file"
done <"$WORK/touched"
# Anything else under pc/ (untracked or ignored files of yours) would sit among the port's files: say so, and stop
if [ -d "$DEST/pc" ]; then
    (cd "$DEST" && find pc \( -type f -o -type l \) | LC_ALL=C sort) >"$WORK/present-pc"
    LC_ALL=C comm -23 "$WORK/present-pc" "$WORK/touched" | sed 's/$/ (yours: not the decompilation'"'"'s, not installed by setup)/' >>"$WORK/yours"
fi
# Staged changes to any of these paths are yours too
git -C "$DEST" diff --cached --name-only -- pc src include lib 2>/dev/null | while IFS= read -r file; do
    grep -qxF "$file" "$WORK/touched" && echo "$file (staged in git)" >>"$WORK/yours"
done || true
if [ -s "$WORK/yours" ]; then
    echo "setup.sh: these files in $DEST are yours and would be replaced or removed:" >&2
    LC_ALL=C sort -u "$WORK/yours" | sed 's/^/  /' >&2
    echo "setup.sh: move them away or commit them elsewhere, then run setup again. Nothing was changed." >&2
    exit 1
fi

# ---- the new files, made beside the checkout ------------------------------------------------------------------------
mkdir -p "$STAGE/pc"
cp -R "$HERE/pc/." "$STAGE/pc/"
while IFS= read -r file; do
    [ -n "$file" ] || continue
    mkdir -p "$STAGE/$(dirname "$file")"
    git -C "$DEST" show "$COMMIT:$file" >"$STAGE/$file" || fail "$file is not in commit $COMMIT; nothing was changed"
    ed -s "$STAGE/$file" <"$HERE/patches/$file.ed" >/dev/null 2>"$WORK/ed.err" ||
        fail "the edit for $file did not apply ($(head -1 "$WORK/ed.err")); nothing was changed"
done <"$HERE/patches/FILES"

# ---- put in place, with a way back ------------------------------------------------------------------------------------
# What is there now is kept aside until every file is in; if anything fails on the way, it is put back.
BACKUP="$WORK/backup"
mkdir -p "$BACKUP"
: >"$WORK/done"
restore() {
    echo "setup.sh: failed while installing; putting the checkout back as it was" >&2
    while IFS= read -r file; do
        if [ -f "$BACKUP/$file" ]; then
            mkdir -p "$DEST/$(dirname "$file")" && cp -p "$BACKUP/$file" "$DEST/$file"
        else
            rm -f "$DEST/$file"
        fi
    done <"$WORK/done"
    [ ! -f "$BACKUP/$MANIFEST" ] || cp -p "$BACKUP/$MANIFEST" "$DEST/$MANIFEST"
}
trap 'restore; cleanup; exit 1' INT TERM HUP
install_one() {
    file=$1
    if [ -f "$DEST/$file" ]; then
        mkdir -p "$BACKUP/$(dirname "$file")" && cp -p "$DEST/$file" "$BACKUP/$file" || return 1
    fi
    echo "$file" >>"$WORK/done"
    mkdir -p "$DEST/$(dirname "$file")" && cp "$STAGE/$file" "$DEST/$file"
}
remove_one() {
    file=$1
    [ -f "$DEST/$file" ] || return 0
    mkdir -p "$BACKUP/$(dirname "$file")" && cp -p "$DEST/$file" "$BACKUP/$file" || return 1
    echo "$file" >>"$WORK/done"
    rm -f "$DEST/$file"
}
[ ! -f "$DEST/$MANIFEST" ] || cp -p "$DEST/$MANIFEST" "$BACKUP/$MANIFEST"

# The checkout's own files at that commit, where nothing of yours is in the way (checked above)
if [ "$(git -C "$DEST" rev-parse HEAD)" != "$COMMIT" ]; then
    git -C "$DEST" checkout --detach "$COMMIT" || { restore; fail "could not check out $COMMIT"; }
fi
cat "$WORK/new-pc" "$WORK/new-game" | LC_ALL=C sort -u >"$WORK/new-all"
while IFS= read -r file; do
    [ -n "$file" ] || continue
    install_one "$file" || { restore; fail "could not write $file"; }
done <"$WORK/new-all"
# Stale files: what that commit or an earlier run put under pc/ that the port no longer has. Yours are never here.
cat "$WORK/upstream-pc" "$WORK/old-installed" | LC_ALL=C sort -u | LC_ALL=C comm -23 - "$WORK/new-all" >"$WORK/stale"
while IFS= read -r file; do
    case "$file" in
    pc/*) remove_one "$file" || { restore; fail "could not remove $file"; } ;;
    esac
done <"$WORK/stale"
# Directories the stale files leave empty go too (rmdir takes only empty ones)
sed 's|/[^/]*$||' "$WORK/stale" | LC_ALL=C sort -ru | while IFS= read -r dir; do
    case "$dir" in
    pc/*) rmdir "$DEST/$dir" 2>/dev/null || true ;;
    esac
done
# The record of this run, for the next
: >"$WORK/manifest"
while IFS= read -r file; do
    [ -n "$file" ] || continue
    printf '%s %s\n' "$(hash_of "$DEST/$file")" "$file" >>"$WORK/manifest"
done <"$WORK/new-all"
cp "$WORK/manifest" "$DEST/$MANIFEST" || { restore; fail "could not write $MANIFEST"; }
trap cleanup EXIT
trap 'cleanup; exit 130' INT TERM HUP

echo "Port laid over $DEST. Build the decompilation there first (its README says how), then:"
echo "  cmake -S \"$DEST/pc\" -B \"$DEST/build/pc\" -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build \"$DEST/build/pc\""
