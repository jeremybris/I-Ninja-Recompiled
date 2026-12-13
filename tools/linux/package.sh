#!/bin/sh
# Packs a Linux release from a build folder (out/build/linux-release unless given) into dist/. It holds the program
# and what it needs to build the game's code on the player's PC, and none of the game.
set -e
root="$(cd "$(dirname "$0")/../.." && pwd)"
build="${1:-$root/out/build/linux-release}"
version="$(sed -n "s/^VERSION = '\(.*\)'.*/\1/p" "$root/tools/installer/make_installer.py")"
name="I-Ninja-Recompiled-v$version-Linux-x64"
stage="$(mktemp -d)"
trap 'rm -rf "$stage"' EXIT
mkdir -p "$stage/$name/assets" "$stage/$name/compiler"
cp "$build/ININJA" "$build/libdxcompiler.so" "$build/libdxil.so" "$stage/$name/"
cp -r "$build/compiler/xbe_recomp" "$build/compiler/config" "$build/compiler/include" "$build/compiler/xdk" \
    "$stage/$name/compiler/"
cp "$root/tools/linux/Read Me.txt" "$root/LICENSE" "$stage/$name/" 2>/dev/null || cp "$root/tools/linux/Read Me.txt" "$stage/$name/"
[ -f "$root/sdk/tools/LLVM-LICENSE.txt" ] && cp "$root/sdk/tools/LLVM-LICENSE.txt" "$stage/$name/compiler/"
echo "Put your disc image (.iso) here, or default.xbe with the game's folders beside it." > "$stage/$name/assets/Put the game here.txt"
chmod +x "$stage/$name/ININJA" "$stage/$name/compiler/xbe_recomp"
mkdir -p "$root/dist"
tar -C "$stage" -czf "$root/dist/$name.tar.gz" "$name"
echo "Wrote dist/$name.tar.gz"
