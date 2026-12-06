#!/usr/bin/env bash
# Copyright (c) 2026 Diego Asanza
# SPDX-License-Identifier: Apache-2.0
#
# Prints the top entry of Changelog.txt as Markdown release notes. An entry
# runs from its first line to the next line that starts in column one.
set -euo pipefail

echo '```text'
awk 'NR == 1 { print; next } /^[^ \t]/ { exit } { print }' Changelog.txt | sed -e :a -e '/^\n*$/{$d;N;ba' -e '}'
echo '```'
echo
echo 'Use `modbusfree-*-embedded.zip` to add the library to a firmware project'
echo 'without CMake: see "Without CMake" in README.md.'
