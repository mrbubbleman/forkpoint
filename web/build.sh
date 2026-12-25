#!/bin/sh
# Needs: pip install ziglang   (Zig bundles a clang that targets WebAssembly)
set -e
cd "$(dirname "$0")"
python3 -m ziglang c++ -target wasm32-wasi -mexec-model=reactor -std=c++20 -O3 -ffp-contract=off \
  -fno-exceptions -fno-rtti -I../include wasm.cpp -o forkpoint.wasm -s
python3 - <<'P'
import base64
b = base64.b64encode(open('forkpoint.wasm', 'rb').read()).decode()
open('demo.html', 'w').write(open('template.html').read().replace('@@WASM@@', b))
P
ls -l forkpoint.wasm demo.html
