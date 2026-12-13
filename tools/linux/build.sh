#!/bin/sh
# Builds the port on Linux into out/build/linux-release. Needs clang, lld, cmake, ninja, git and the development
# packages SDL builds against (X11, Wayland, PipeWire or PulseAudio, udev); the README lists them for Ubuntu.
set -e
cd "$(dirname "$0")/../.."
cmake --preset linux-release
cmake --build --preset linux-release
echo "Built out/build/linux-release/ININJA"
