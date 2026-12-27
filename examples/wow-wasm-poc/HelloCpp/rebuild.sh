#!/bin/sh
set -eu
cd "$(dirname "$0")"
CLANG=${CLANG:-clang++}
CFG=${HERBCFG:-$HOME/herbcfgs/wasm32-wasip1-noeh-nomtg.cfg}
WOWCC_BUILD=${WOWCC_BUILD:-$HOME/libraries/wowcc/wowcc/build}
WOWCC=${WOWCC:-$WOWCC_BUILD/wowcc}
"$CLANG" --config="$CFG" -O2 -msimd128 -fherbceptions -lherbceptions -fno-rtti \
	-fno-unwind-tables -fno-asynchronous-unwind-tables -fno-ident \
	-nostartfiles -Wl,--no-entry \
	-Wl,--export=hello -Wl,--export=checksum \
	-Wl,--export=message_ptr -Wl,--export=message_len -Wl,--export=sum_i32 \
	-o HelloCpp.wasm HelloCpp.cpp
"$WOWCC" --wasm2lua --target=vanillalua-wow -fno-sanitize=memtag -s \
	--wow-namespace=wasm2lua.HelloCpp HelloCpp.wasm -o HelloCppModule.lua
