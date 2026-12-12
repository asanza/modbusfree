#!/bin/bash -eu
# Copyright (c) 2026 Diego Asanza
# SPDX-License-Identifier: Apache-2.0
#
# Builds the fuzz targets for ClusterFuzzLite (and OSS-Fuzz): one per serial
# I/O mode (MB_SER_BUFFERED_IO), from the same harness and seed corpus.
cd "$SRC/modbusfree"
python3 fuzz/make_seeds.py seeds

build() {
    local name=$1
    shift
    mkdir -p "obj/$name"
    for f in src/mb.c src/mb_*.c fuzz/fuzz_modbusfree.c; do
        $CC $CFLAGS "$@" -std=c99 -Ifuzz -Iinclude -Isrc -c "$f" -o "obj/$name/$(basename "${f%.c}").o"
    done
    $CXX $CXXFLAGS $LIB_FUZZING_ENGINE "obj/$name"/*.o -o "$OUT/$name"
    cp fuzz/modbus.dict "$OUT/$name.dict"
    python3 -c "import sys, zipfile, os; z = zipfile.ZipFile(sys.argv[1], 'w'); [z.write(os.path.join('seeds', f), f) for f in sorted(os.listdir('seeds'))]" \
        "$OUT/${name}_seed_corpus.zip"
}

build fuzz_modbusfree
build fuzz_modbusfree_buffered -DMB_SER_BUFFERED_IO=1
