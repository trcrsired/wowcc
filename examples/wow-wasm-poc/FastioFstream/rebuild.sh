#!/bin/sh
set -eu
cd "$(dirname "$0")"
CLANG=${CLANG:-clang++}
CFG=${HERBCFG:-$HOME/cfgs/wasm32-wasip1-noeh-nomtg.cfg}
WOWCC_BUILD=${WOWCC_BUILD:-$HOME/libraries/wowcc/wowcc/build}
WOWCC=${WOWCC:-$WOWCC_BUILD/wowcc}
EXAMPLE=${FAST_IO_EXAMPLE:-$HOME/libraries/fast_io/examples/0007.legacy/construct_fstream_from_syscall.cc}
"$CLANG" --config="$CFG" -I$HOME/libraries/fast_io/include -O2 -msimd128 \
	-fherbceptions -lherbceptions -fno-rtti -fno-unwind-tables -fno-asynchronous-unwind-tables -fno-ident \
	-Wl,--strip-all -Wl,--export=_start \
	-o FastioFstream.wasm "$EXAMPLE"
"$WOWCC" --wasm2lua --target=vanillalua-wow -fno-sanitize=memtag -s \
	--wow-namespace=wasm2lua.FastioFstream FastioFstream.wasm -o FastioFstreamModule.lua
