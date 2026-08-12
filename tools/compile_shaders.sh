#!/bin/bash
# Recompile the rhi/shaders GLSL sources into the checked-in SPIR-V artifacts.
# Part of Generals42, a GPL source port of Command & Conquer: Generals — Zero Hour.
# Copyright 2026 Retro42
#
# This program is free software: you can redistribute it and/or modify it under the terms of
# the GNU General Public License as published by the Free Software Foundation, either
# version 3 of the License, or (at your option) any later version. It is distributed WITHOUT
# ANY WARRANTY; see <http://www.gnu.org/licenses/> for the full license text.
# compile_shaders.sh — GLSL -> SPIR-V for the checked-in shader artifacts.
#
# Developer-only tool: the ordinary build never runs this.
# It compiles every rhi/shaders/*.{vert,frag,comp} to rhi/shaders/spv/<name>.spv, which are
# COMMITTED — the game build embeds them (cmake/embed_spv.cmake) and needs no shader toolchain.
# Run this after editing any GLSL, eyeball the git diff of the .spv, commit both.
#
# Compiler preference:
#   1. glslangValidator (Khronos reference; `sudo dnf install glslang spirv-tools`)
#   2. tools/glsl2spv, built on demand against the system libshaderc (same glslang underneath,
#      same vulkan1.1 target). Used automatically when glslangValidator is absent.
# Validation: spirv-val runs on every output when installed.
set -eu
HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="$(dirname "$HERE")"
SHADER_DIR="$REPO/Core/Libraries/Source/WWVegas/WW3D2/rhi/shaders"
SPV_DIR="$SHADER_DIR/spv"
mkdir -p "$SPV_DIR"

COMPILER=""
if command -v glslangValidator >/dev/null 2>&1; then
    COMPILER=glslang
else
    # Fallback: build the shaderc-based helper once.
    SHADERC_LIB="$(ls /usr/lib64/libshaderc_shared.so /usr/lib64/libshaderc_shared.so.1 2>/dev/null | head -1)"
    if [ -z "$SHADERC_LIB" ]; then
        echo "compile_shaders.sh: neither glslangValidator nor libshaderc found." >&2
        echo "  Install one:  sudo dnf install glslang spirv-tools" >&2
        exit 1
    fi
    if [ ! -x "$HERE/glsl2spv" ] || [ "$HERE/glsl2spv.c" -nt "$HERE/glsl2spv" ]; then
        cc -O1 -o "$HERE/glsl2spv" "$HERE/glsl2spv.c" -I"$HERE/include" "$SHADERC_LIB"
    fi
    COMPILER=glsl2spv
    echo "note: glslangValidator not installed — using tools/glsl2spv (libshaderc = same glslang)." >&2
fi

compile_one() {  # compile_one <src> <out.spv> [-Dmacro=value ...]
    local src="$1" out="$2"; shift 2
    if [ "$COMPILER" = glslang ]; then
        glslangValidator -V --target-env vulkan1.1 "$@" -o "$out" "$src" >/dev/null
    else
        "$HERE/glsl2spv" "$src" "$out" "$@"
    fi
    if command -v spirv-val >/dev/null 2>&1; then
        spirv-val --target-env vulkan1.1 "$out"
    fi
    echo "  $(basename "$src")${*:+ $*} -> spv/$(basename "$out") ($(stat -c%s "$out") bytes)"
}

n=0
for src in "$SHADER_DIR"/*.vert "$SHADER_DIR"/*.frag "$SHADER_DIR"/*.comp; do
    [ -e "$src" ] || continue
    base="$(basename "$src")"
    if [ "$base" = ff.frag ]; then
        # Fixed-function fragment family: one module per stage count. Measured before the port
        # (tools/spv_crosscheck.cpp check 3): a single 8-stage module costs cold pipeline time
        # proportional to ALL its dead code; per-count modules beat the old runtime-shaderc path.
        for v in 0 1 2 3 4 5 6 7 8; do
            compile_one "$src" "$SPV_DIR/ff_s$v.frag.spv" "-DMAX_STAGES=$v"
            n=$((n + 1))
        done
        continue
    fi
    if [ "$base" = terrain.frag ]; then
        # Unified terrain PS: 8 pre-specialized variants (bit0=cloud, bit1=lightmap, bit2=blend-tile).
        for v in 0 1 2 3 4 5 6 7; do
            compile_one "$src" "$SPV_DIR/terrain_v$v.frag.spv" "-DTERRAIN_VARIANT=$v"
            n=$((n + 1))
        done
        continue
    fi
    compile_one "$src" "$SPV_DIR/$base.spv"
    n=$((n + 1))
done
echo "compile_shaders.sh: $n shader(s) compiled into $SPV_DIR"
if ! command -v spirv-val >/dev/null 2>&1; then
    echo "note: spirv-val not installed — outputs unvalidated (sudo dnf install spirv-tools)." >&2
fi
