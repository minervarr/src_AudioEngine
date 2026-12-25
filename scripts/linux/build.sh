#!/usr/bin/env bash
# Desktop Linux build -> <repo>/build/linux
# Prereqs: cmake >= 3.22, ninja, a C++17 compiler, alsa-lib headers,
# and (optional, for the JACK backend) jack2 headers — NOT pipewire-jack.
set -euo pipefail
cd "$(dirname "$0")/../.."
# The whole desktop build is defined by the root CMakeLists.txt; this script is
# just a thin launcher (per-OS scripts live under scripts/, all source lives in
# core/ backends/). Tests and smoke tools: sibling repo test-audio-engine.
cmake -S . -B build/linux -G Ninja "$@"
cmake --build build/linux
echo
echo "Engine libraries (ae_*.a) in build/linux/. Tests and smoke tools: see test-audio-engine."
