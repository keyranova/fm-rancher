#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# The firmware in the browser (after Felucca's web/emu/build.sh, hugelton/Felucca): dinghy.c against a fake FM-1
# (web/emu/dinghy_web.c) compiled to WebAssembly with Emscripten, the worklet and the page, then a test in Node
# (web/emu/emu_test.mjs).
#   web/emu/build.sh            ->  build/emu/{index.html, worklet.js, dinghy.wasm}
#   python3 -m http.server -d build/emu 8000    then http://localhost:8000 (an AudioWorklet needs http, not file:)
# With no emcc here, it runs in Emscripten's own container (EMSDK_IMAGE; its cache in build/emcache, made once).
# EMU_OPT replaces -O2.
set -e
cd "$(dirname "$0")/../.."
EMSDK_IMAGE="${EMSDK_IMAGE:-emscripten/emsdk:3.1.74}"
if ! command -v emcc >/dev/null 2>&1 && [ -z "$DINGHY_IN_EMSDK" ]; then
    docker info >/dev/null 2>&1 || { echo "emu: no emcc and Docker is not running"; exit 1; }
    mkdir -p build/emcache
    exec docker run --rm --user "$(id -u):$(id -g)" -v "$PWD:/work" -w /work -e HOME=/tmp -e EM_CACHE=/work/build/emcache \
        -e DINGHY_IN_EMSDK=1 -e EMU_OPT "$EMSDK_IMAGE" sh web/emu/build.sh
fi
mkdir -p build/emu
# -sSTANDALONE_WASM with no imports: the worklet instantiates it with {} (no Emscripten JS)
# shellcheck disable=SC2086
emcc ${EMU_OPT:--O2} -std=gnu99 -Wall -Wno-unused-function -Wno-unused-variable \
    -Ifirmware/hal -Ifirmware/src -Ifirmware/gen \
    --no-entry -sSTANDALONE_WASM -sSTACK_SIZE=1048576 -sINITIAL_MEMORY=33554432 -sFILESYSTEM=0 \
    -o build/emu/dinghy.wasm web/emu/dinghy_web.c
cp web/emu/index.html web/emu/worklet.js build/emu/
echo "emu: build/emu ($(wc -c < build/emu/dinghy.wasm | tr -d ' ') B wasm)"
node web/emu/emu_test.mjs build/emu/dinghy.wasm
