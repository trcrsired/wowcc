#!/bin/sh
set -eu
cd "$(dirname "$0")"
CLANG=${CLANG:-clang++}
CFG=${HERBCFG:-$HOME/herbcfgs/wasm32-wasip1-noeh-nomtg.cfg}
WOWCC_BUILD=${WOWCC_BUILD:-$HOME/libraries/wowcc/wowcc/build}
WOWCC=${WOWCC:-$WOWCC_BUILD/wowcc}
"$CLANG" --config="$CFG" -I$HOME/libraries/fast_io/include -O2 -msimd128 -fherbceptions -lherbceptions -fno-rtti \
	-fno-unwind-tables -fno-asynchronous-unwind-tables -fno-ident \
	-nostartfiles -Wl,--no-entry \
	-Wl,--export=arith_loop -Wl,--export=fill_points -Wl,--export=inner_product \
	-Wl,--export=vec_reset -Wl,--export=vec_reserve -Wl,--export=vec_push -Wl,--export=vec_push_unchecked -Wl,--export=vec_sum -Wl,--export=vec_scope_build -Wl,--export=vec_scope_reserved -Wl,--export=deque_reset -Wl,--export=deque_push_values -Wl,--export=deque_sum_values -Wl,--export=deque_scope -Wl,--export=wasm_churn \
	-o WowccBench.wasm WowccBench.cpp
"$WOWCC" --wasm2lua --target=vanillalua-wow -fno-sanitize=memtag -fno-bounds-check -s \
	--wow-namespace=wasm2lua.WowccBench WowccBench.wasm -o WowccBenchModule.lua
