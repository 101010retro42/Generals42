#!/bin/bash
# Golden test for the fixed-function shader mapping.
# Part of Generals42, a GPL source port of Command & Conquer: Generals — Zero Hour.
# Copyright 2026 Retro42
#
# This program is free software: you can redistribute it and/or modify it under the terms of
# the GNU General Public License as published by the Free Software Foundation, either
# version 3 of the License, or (at your option) any later version. It is distributed WITHOUT
# ANY WARRANTY; see <http://www.gnu.org/licenses/> for the full license text.
# Golden test for the fixed-function shader mapping (rhi/common/ffshader_gen.cpp).
#
# Compiles the standalone dump tool, runs it with a scrubbed environment (the generator reads
# GENERALS42_* tuning envs once at first use), and diffs the desc -> shader/spec-constant mapping
# for a fixed matrix of PipelineDescs against the checked-in reference. The engine ships only
# precompiled SPIR-V, so this mapping IS the shader selection — an unintentional diff here is
# exactly the regression this guards.
#
#   scripts/tests/ffshader_golden.sh           # test: exit 0 = mapping unchanged
#   scripts/tests/ffshader_golden.sh --regen   # intentional change: rewrite the golden reference
set -eu
HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$HERE/../.." && pwd)"
COMMON="$REPO/Core/Libraries/Source/WWVegas/WW3D2/rhi/common"
GOLDEN="$COMMON/golden/ffshader_golden.txt"
OUTDIR="${TMPDIR:-/tmp}/ffshader_golden.$$"
BIN="$OUTDIR/ffshader_dump"
mkdir -p "$OUTDIR" "$COMMON/golden"
trap 'rm -rf "$OUTDIR"' EXIT

g++ -std=c++17 -O0 -o "$BIN" "$COMMON/ffshader_dump.cpp"

OUT="$("$BIN")"

if [ "${1:-}" = "--regen" ]; then
  printf '%s\n' "$OUT" > "$GOLDEN"
  echo "regenerated $GOLDEN ($(printf '%s\n' "$OUT" | wc -l) lines) — review the diff before committing"
  exit 0
fi

if [ ! -f "$GOLDEN" ]; then
  echo "FAIL: golden reference missing ($GOLDEN) — run with --regen once"; exit 1
fi
if printf '%s\n' "$OUT" | diff -u "$GOLDEN" - > "$OUTDIR/ffshader_golden.diff"; then
  echo "OK: shader mapping matches the golden reference"
else
  cat "$OUTDIR/ffshader_golden.diff"
  echo "FAIL: shader mapping CHANGED — diff above"
  echo "      (intentional? review, then: scripts/tests/ffshader_golden.sh --regen)"
  exit 1
fi
