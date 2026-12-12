#!/usr/bin/env python3
# Copyright (c) 2026 Diego Asanza
# SPDX-License-Identifier: Apache-2.0
"""Checks SECURITY-REQUIREMENTS.md against the code.

Every "### SR-xx" section must list at least one way it is checked. A line
"- `tests/<file>.c` → name, name" must name test functions that exist in that
file; a line naming another file (the fuzz target) needs the file to exist;
"- Code review ..." is accepted as it is. Prints the trace and exits with 1 if
anything is missing.
"""
import os
import re
import sys

root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
doc = open(os.path.join(root, "SECURITY-REQUIREMENTS.md"), encoding="utf-8").read()

sections = re.split(r"^### ", doc, flags=re.M)[1:]
errors = []
for sec in sections:
    title = sec.splitlines()[0].strip()
    m = re.match(r"(SR-\d+)", title)
    if not m:
        continue
    sr = m.group(1)
    checks = 0
    for line in sec.splitlines():
        line = line.strip()
        if not line.startswith("- "):
            continue
        item = line[2:]
        if item.startswith("Code review"):
            checks += 1
            print(f"{sr}  review")
            continue
        f = re.match(r"`([^`]+)`(.*)", item)
        if not f:
            continue
        path, rest = f.group(1), f.group(2)
        full = os.path.join(root, path)
        if not os.path.isfile(full):
            errors.append(f"{sr}: {path} does not exist")
            continue
        names = []
        if "→" in rest:
            names = [n.strip() for n in rest.split("→", 1)[1].split(",") if n.strip()]
        src = open(full, encoding="utf-8").read()
        for n in names:
            if not re.search(r"\bvoid\s+" + re.escape(n) + r"\s*\(", src):
                errors.append(f"{sr}: {path} has no test {n}")
            else:
                checks += 1
                print(f"{sr}  {path}  {n}")
        if not names:
            checks += 1
            print(f"{sr}  {path}")
    if checks == 0:
        errors.append(f"{sr}: no test or review listed")

if errors:
    print("\n".join(["", "Trace errors:"] + errors), file=sys.stderr)
    sys.exit(1)
print("trace ok")
