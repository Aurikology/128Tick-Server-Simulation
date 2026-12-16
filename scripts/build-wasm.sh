#!/usr/bin/env bash
# Builds the browser demo's WebAssembly: build-wasm.sh [OUT_DIR]   (needs em++ on PATH, or EMXX set to it)
set -euo pipefail
cd "$(dirname "$0")/.."
out=${1:-_site}
mkdir -p "$out"
"${EMXX:-em++}" -O3 -std=c++20 -msimd128 -Wall -Wextra -Wpedantic -Werror -Iinclude \
  src/wasm_api.cpp -o "$out/tick.wasm" --no-entry -sSTANDALONE_WASM \
  -sINITIAL_MEMORY=64MB -sALLOW_MEMORY_GROWTH=1
wc -c "$out/tick.wasm"
