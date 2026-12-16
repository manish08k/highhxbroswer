#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
[[ $(uname -s) == Darwin && $(uname -m) == arm64 ]] || { echo 'Requires Apple Silicon macOS'; exit 1; }
for tool in brew cmake ninja; do command -v "$tool" >/dev/null || { echo "Missing $tool"; exit 1; }; done
QT=$(brew --prefix qt)
cmake -S . -B build-verify -G Ninja -DCMAKE_PREFIX_PATH="$QT;$(brew --prefix openssl@3)" -DCMAKE_OSX_ARCHITECTURES=arm64 -DBUILD_TESTS=ON
cmake --build build-verify --parallel 4
ctest --test-dir build-verify --output-on-failure --no-tests=error
BIN=build-verify/NovaBrowser
[[ -x "$BIN" ]] || BIN=build-verify/NovaBrowser.app/Contents/MacOS/NovaBrowser
file "$BIN"
lipo -verify_arch arm64 "$BIN"
echo 'Build and configured tests passed. Manually verify search and discovery in the browser.'
"$BIN"
