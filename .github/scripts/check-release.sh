#!/usr/bin/env bash
# Copyright (c) 2026 Diego Asanza
# SPDX-License-Identifier: Apache-2.0
#
# check-release.sh <tag>
#
# Checks that a release tag (v2.0.0, v2.1.0-rc1) matches the project version
# in CMakeLists.txt (which CMake checks against modbusfree.h), and that a
# final release has its dated entry at the top of Changelog.txt:
#
#   2026-12-31 modbusfree 2.0.0
#
# Prints "version=..." and "prerelease=..." for $GITHUB_OUTPUT.
set -euo pipefail

tag="${1:?usage: check-release.sh <tag>}"
if [[ ! "$tag" =~ ^v([0-9]+\.[0-9]+\.[0-9]+)(-[0-9A-Za-z.]+)?$ ]]; then
    echo "error: tag '$tag' is not v<major>.<minor>.<patch>[-<pre-release>]" >&2
    exit 1
fi
base="${BASH_REMATCH[1]}"
version="${tag#v}"

project=$(sed -n 's/^ *VERSION \([0-9][0-9.]*\)$/\1/p' CMakeLists.txt | head -n 1)
if [ "$base" != "$project" ]; then
    echo "error: tag $tag does not match the project version $project in CMakeLists.txt" >&2
    exit 1
fi

prerelease=false
if [ "$version" != "$base" ]; then
    prerelease=true
else
    first=$(head -n 1 Changelog.txt)
    if [[ ! "$first" =~ ^[0-9]{4}-[0-9]{2}-[0-9]{2}\ modbusfree\ ${base//./\\.}$ ]]; then
        echo "error: Changelog.txt must start with 'YYYY-MM-DD modbusfree $base', found '$first'" >&2
        exit 1
    fi
fi

echo "version=$version"
echo "prerelease=$prerelease"
