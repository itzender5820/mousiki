#!/usr/bin/env bash
# Run from the MSYS2 UCRT64 terminal, in the project folder.
set -e
pacman -S --needed --noconfirm mingw-w64-ucrt-x86_64-{gcc,cmake,ninja,curl,zlib}
cmake -B build-win -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-win
echo "Built build-win/mousiki.exe"
