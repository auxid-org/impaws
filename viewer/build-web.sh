#!/usr/bin/env bash
# Builds the web app for WebGPU and for WebGL 2, and puts both into out/web. That folder is the whole viewer: any web
# server can serve it, and desktop/ puts it in a window. Needs Emscripten, CMake and Ninja.
set -euo pipefail
cd "$(dirname "$0")"

rm -rf out/web
mkdir -p out/web
for api in WEBGPU WEBGL2; do
  build="out/build/$api"
  emcmake cmake -S . -B "$build" -G "Ninja Multi-Config" -DAUXID_WASM_THREADS=OFF -DIAGHI_BACKEND="$api" "$@"
  cmake --build "$build" --config Release
  from="$build/bin/Release"
  cp "$from"/{index.html,viewer.js,iavis-canvas.js,logo.png,character.glb} "$from"/impaws-viewer-*.{mjs,wasm} out/web/
done
ls -la out/web
