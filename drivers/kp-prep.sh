#!/bin/bash
# kp-prep.sh - prepare the KernelPatch build sources under drivers/kp/.
#
# KernelPatch lives as a pristine git submodule at drivers/kp-src/
# (LyraVoid/KernelPatch). kbuild can only compile objects that sit in the
# same directory as the Kbuild file, so the sources must be physically under
# drivers/kp/ at build time. This script copies lkm/, kernel/ and version
# from the submodule into drivers/kp/ and applies the 4.14 builtin compat
# patch (kp-4.14-compat.patch), which lives in the kernel tree.
#
# The submodule itself is never modified -- updating KP is just:
#   git submodule update --remote drivers/kp-src   (or checkout a new tag)
#   ./drivers/kp-prep.sh
# and re-running the build. If the compat patch stops applying after a bump,
# that is the signal to re-verify the 4.14 compatibility edits.
#
# Idempotent: safe to run repeatedly (wipes and re-syncs drivers/kp sources).
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
KPDIR="$ROOT/drivers/kp"
SRC="$ROOT/drivers/kp-src"
PATCH="$ROOT/kp-4.14-compat.patch"

[ -d "$SRC/lkm" ] || { echo "kp-prep: missing submodule sources at $SRC (run: git submodule update --init drivers/kp-src)" >&2; exit 1; }
[ -f "$PATCH" ]   || { echo "kp-prep: missing compat patch $PATCH" >&2; exit 1; }

echo "kp-prep: syncing KernelPatch sources from drivers/kp-src into drivers/kp/"

# Remove previously-synced source trees + any stale patch result, but keep the
# bridge-layer files (Kbuild, Kconfig, kernelpatch_builtin.c, kp_compat.h).
rm -rf "$KPDIR/lkm" "$KPDIR/kernel" "$KPDIR/version"

# Copy the source trees the build consumes.
cp -r "$SRC/lkm"    "$KPDIR/lkm"
cp -r "$SRC/kernel" "$KPDIR/kernel"
cp    "$SRC/version" "$KPDIR/version"

# Apply the 4.14 builtin compat patch (init.c no-op exit + secpass NULL guard).
cd "$KPDIR"
if git apply -C1 "$PATCH" 2>/dev/null; then
  echo "kp-prep: applied kp-4.14-compat.patch"
else
  echo "kp-prep: ERROR - kp-4.14-compat.patch did not apply." >&2
  echo "kp-prep: The KernelPatch sources changed; re-verify the 4.14 compat edits" >&2
  echo "kp-prep: (see drivers/kp/kp_compat.h and kernelpatch_builtin.c for the rest" >&2
  echo "kp-prep: of the compatibility layer, which lives in the kernel tree)." >&2
  exit 1
fi

echo "kp-prep: done."
