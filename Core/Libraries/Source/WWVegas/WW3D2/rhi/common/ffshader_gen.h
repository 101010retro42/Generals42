/*
**  Fixed-function desc -> shader mapping, shared by the Vulkan backend and the golden test.
**  Part of Generals42, a GPL source port of Command & Conquer: Generals — Zero Hour.
**  Copyright 2026 Retro42
**
**  This program is free software: you can redistribute it and/or modify
**  it under the terms of the GNU General Public License as published by
**  the Free Software Foundation, either version 3 of the License, or
**  (at your option) any later version.
**
**  This program is distributed in the hope that it will be useful,
**  but WITHOUT ANY WARRANTY; without even the implied warranty of
**  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**  GNU General Public License for more details.
**
**  You should have received a copy of the GNU General Public License
**  along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#pragma once

#include <string>
#include "../rhi.h"

// Fixed-function desc -> SHADER MAPPING, shared by the Vulkan backend and the golden test.
//
// Since the SPIR-V precompile port the fixed-function shaders are
// build-time modules (rhi/shaders/ff*.vert, ff.frag compiled per stage count) and the ONLY thing
// decided at runtime is this mapping: which vertex family, which fragment module, and the
// specialization-constant values derived from the PipelineDesc. This file is that mapping's single
// source of truth — rhi_vulkan.cpp feeds it to vkCreateGraphicsPipelines, and
// scripts/tests/ffshader_golden.sh pins its output for a fixed matrix of representative descs ("pin the
// mapping, not the bytes"). Run the golden test after ANY edit here or to the ff* GLSL contracts.
//
// The GLSL text generator this file used to hold (it emitted GLES and Vulkan dialects) was retired
// by that port; the shaders it emitted live on as the rhi/shaders/ sources, and git history has it.

namespace RhiFF {

// Which embedded vertex module serves this desc (rhi/shaders/<name>.vert).
enum class VertexFamily { Standard, Skinned, Particle };
VertexFamily PickVertexFamily(const Rhi::PipelineDesc& desc);
const char* FamilyName(VertexFamily f);   // "ff", "ff_skinned", "ff_particle"

// Which ff_s<N>.frag module serves this desc (N = clamped activeStageCount).
uint32_t FragStageCount(const Rhi::PipelineDesc& desc);

// Specialization-constant values. `value` holds raw 32-bit data; alphaRef (id 7) is an IEEE float,
// everything else an int32 of the raw Rhi:: enum value (encodings documented in rhi/shaders/ff.frag
// and ff.vert — a mismatch between those files and these builders is a silent wrong-render).
struct SpecValues {
    struct Entry { uint32_t id; int32_t value; };
    Entry v[72];   // frag: 6 scalars + 8 stages x 8 fields = 70 max
    uint32_t count = 0;
    void add(uint32_t id, int32_t value) { v[count++] = { id, value }; }
    void addFloat(uint32_t id, float f);
};
void BuildVertSpec(const Rhi::PipelineDesc& desc, SpecValues& out);   // ff*.vert (Particle: empty)
void BuildFragSpec(const Rhi::PipelineDesc& desc, SpecValues& out);   // ff_s<N>.frag

// One-line canonical key listing EXACTLY the PipelineDesc fields the mapping reads. Two descs with
// the same key select the same modules and spec values; everything else in the desc (blend, depth,
// stencil, cull, fill, bias, masks) is pipeline state that never reaches the shaders. Used by the
// shader-variant census (GENERALS42_SHADERLOG=1) and as the golden fixture key.
std::string DescribeVariant(const Rhi::PipelineDesc& desc);

} // namespace RhiFF
