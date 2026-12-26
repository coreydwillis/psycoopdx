#!/bin/sh
# Usage: scripts/build_cut_levels.sh [output file]
# Builds the converter for leftover levels. It has no dependencies, so it runs on any distribution.
set -eu
cd "$(dirname "$0")/.."
out="${1:-brain_tumbler/native/cut-levels}"
mkdir -p "$(dirname "$out")"
g++ -std=c++17 -O2 -Wall -Wextra -static -o "$out" native/levels/cut-levels.cpp
