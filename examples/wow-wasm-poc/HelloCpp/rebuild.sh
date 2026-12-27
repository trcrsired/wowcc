#!/bin/sh
set -eu
cd "$(dirname "$0")"
CLANG=${CLANG:-clang++}
CFG=${HERBCFG:-$HOME/herbcfgs/wasm32-wasip1-noeh-nomtg.cfg}
WOWCC=${WOWCC:-/home/cqwrteur/libraries/wowcc/wowcc/build/wowcc}
"$CLANG" --config="$CFG" -O2 -fherbceptions -lherbceptions -fno-rtti \
	-fno-unwind-tables -fno-asynchronous-unwind-tables -fno-ident \
	-nostartfiles -Wl,--no-entry \
	-Wl,--export=hello -Wl,--export=checksum \
	-Wl,--export=message_ptr -Wl,--export=message_len -Wl,--export=sum_i32 \
	-o HelloCpp.wasm HelloCpp.cpp
"$WOWCC" --wasm2lua --target=vanillalua-wow -fno-sanitize=memtag -s HelloCpp.wasm -o HelloCppModule.lua
{
	printf 'local addon_name, ns = ...\n\nlocal __hellocpp_module = (function()\n'
	cat HelloCppModule.lua
	printf '\nend)()\n\n'
	cat HelloCppWrapper.lua
} > HelloCpp.lua
