#!/usr/bin/env bash
# Copyright (c) 2026 Diego Asanza
# SPDX-License-Identifier: Apache-2.0
#
# make-dist.sh <version> <output dir>
#
# Release assets, made from the committed tree (HEAD):
#   modbusfree-<v>.tar.gz / .zip   the full source tree
#   modbusfree-<v>-embedded.zip    only what a firmware project needs: src/,
#                                  include/, license files, README, changelog
#   SHA256SUMS
set -euo pipefail

version="${1:?usage: make-dist.sh <version> <output dir>}"
out="${2:?usage: make-dist.sh <version> <output dir>}"
name="modbusfree-$version"

mkdir -p "$out"
git archive --format=tar.gz --prefix="$name/" -o "$out/$name.tar.gz" HEAD
git archive --format=zip --prefix="$name/" -o "$out/$name.zip" HEAD
git archive --format=zip --prefix="$name/" -o "$out/$name-embedded.zip" HEAD \
    src include LICENSE NOTICE LICENSES README.md Changelog.txt
(cd "$out" && sha256sum "$name.tar.gz" "$name.zip" "$name-embedded.zip" > SHA256SUMS)
ls -l "$out"
