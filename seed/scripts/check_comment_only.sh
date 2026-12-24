#!/bin/bash
# Usage: scripts/check_comment_only.sh [BASE]   (default origin/main)
# Needs make install and make download-models.
# The .bin files carry no debug information, so moved line numbers don't count.
set -euo pipefail
cd "$(dirname "$0")/.."
root="$PWD"
base="${1:-origin/main}"
worktree="$root/build/comment-only-base"
base_dir="$worktree/seed"

git rev-parse --verify --quiet "$base^{commit}" >/dev/null || { echo "Unknown base: $base" >&2; exit 1; }
rm -rf "$worktree"
git worktree prune
git worktree add --detach --quiet "$worktree" "$base"
trap 'git -C "$root" worktree remove --force "$worktree" 2>/dev/null || rm -rf "$worktree"' EXIT
ln -s "$root/libs" "$base_dir/libs"
mkdir -p "$base_dir/models"
ln -s "$root/models/local" "$base_dir/models/local"

quiet() {
    local log="$root/build/comment-only.log"
    "$@" >"$log" 2>&1 || { cat "$log" >&2; echo "Build failed: $*" >&2; exit 1; }
}
quiet make -C "$root" build hwtest-build
quiet make -C "$base_dir" -f make/firmware.mk all
if [[ -f "$base_dir/make/hwtest.mk" ]]; then
    quiet make -C "$base_dir" -f make/hwtest.mk all
fi

status=0
for image in build/passthrough.bin build/hwtest-fw/hwtest.bin; do
    if [[ ! -f "$base_dir/$image" ]]; then
        echo "$image: not built at $base; skipped."
    elif cmp -s "$root/$image" "$base_dir/$image"; then
        echo "$image: identical to $base."
    else
        echo "$image: differs from $base, so this change is not comment-only." >&2
        status=1
    fi
done
exit $status
