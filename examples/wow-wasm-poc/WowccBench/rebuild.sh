#!/bin/sh
set -eu
cd "$(dirname "$0")"
CLANG=${CLANG:-clang++}
CFG=${HERBCFG:-$HOME/cfgs/wasm32-wasip1-noeh-nomtg.cfg}
WOWCC_BUILD=${WOWCC_BUILD:-$HOME/libraries/wowcc/wowcc/build}
WOWCC=${WOWCC:-$WOWCC_BUILD/wowcc}
"$CLANG" --config="$CFG" -I$HOME/libraries/fast_io/include -O3 -flto=thin -msimd128 -mwide-arithmetic -mbulk-memory -D__WASM_WOWLUA__ \
	-fherbceptions -lherbceptions -fno-rtti -fno-unwind-tables -fno-asynchronous-unwind-tables -fno-ident \
	-nostartfiles -Wl,--no-entry -Wl,--strip-all \
	-Wl,--export=arith_loop -Wl,--export=fill_points -Wl,--export=inner_product \
	-Wl,--export=vec_reset -Wl,--export=vec_reserve -Wl,--export=vec_push -Wl,--export=vec_push_unchecked -Wl,--export=vec_sum -Wl,--export=vec_scope_build -Wl,--export=vec_scope_reserved -Wl,--export=deque_reset -Wl,--export=deque_push_values -Wl,--export=deque_sum_values -Wl,--export=deque_scope -Wl,--export=deque_segment_sum_values -Wl,--export=list_reset -Wl,--export=list_push_values -Wl,--export=list_sum_values -Wl,--export=swiss_fill_keys -Wl,--export=swiss_reset -Wl,--export=swiss_insert -Wl,--export=swiss_contains -Wl,--export=swiss_iter_sum -Wl,--export=swiss_reverse_sum -Wl,--export=btree_fill_keys -Wl,--export=btree_reset -Wl,--export=btree_insert -Wl,--export=btree_contains -Wl,--export=btree_iter_sum -Wl,--export=btree_reverse_sum -Wl,--export=wasm_churn \
	-o WowccBench.wasm WowccBench.cpp
"$WOWCC" --wasm2lua --target=vanillalua-wow -fno-sanitize=memtag -fno-bounds-check -s \
	--wow-namespace=wasm2lua.WowccBench WowccBench.wasm -o WowccBenchModule.lua
