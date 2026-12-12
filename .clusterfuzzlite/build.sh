#!/bin/bash -eu
# Copyright (c) 2026 Diego Asanza
# SPDX-License-Identifier: Apache-2.0
#
# Builds the fuzz target for ClusterFuzzLite (and OSS-Fuzz).
cd "$SRC/modbusfree"
mkdir -p obj
for f in src/mb.c src/mb_*.c fuzz/fuzz_modbusfree.c; do
    $CC $CFLAGS -std=c99 -Ifuzz -Iinclude -Isrc -c "$f" -o "obj/$(basename "${f%.c}").o"
done
$CXX $CXXFLAGS $LIB_FUZZING_ENGINE obj/*.o -o "$OUT/fuzz_modbusfree"
cp fuzz/modbus.dict "$OUT/fuzz_modbusfree.dict"
python3 fuzz/make_seeds.py seeds
python3 -c "import sys, zipfile, os; z = zipfile.ZipFile(sys.argv[1], 'w'); [z.write(os.path.join('seeds', f), f) for f in sorted(os.listdir('seeds'))]" \
    "$OUT/fuzz_modbusfree_seed_corpus.zip"
