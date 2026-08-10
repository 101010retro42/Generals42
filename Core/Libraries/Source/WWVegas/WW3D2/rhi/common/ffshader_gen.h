#pragma once

#include <string>
#include "../rhi.h"

// Fixed-function desc -> SHADER MAPPING, shared by the Vulkan backend and the golden test.
//
// Since the SPIR-V precompile port (docs/spirv-precompile-plan.md) the fixed-function shaders are
// build-time modules (rhi/shaders/ff*.vert, ff.frag compiled per stage count) and the ONLY thing
// decided at runtime is this mapping: which vertex family, which fragment module, and the
// specialization-constant values derived from the PipelineDesc. This file is that mapping's single
// source of truth — rhi_vulkan.cpp feeds it to vkCreateGraphicsPipelines, and
// harness/ffshader_golden.sh pins its output for a fixed matrix of representative descs ("pin the
// mapping, not the bytes"). Run the golden test after ANY edit here or to the ff* GLSL contracts.
//
// The GLSL text generator this file used to hold (it emitted GLES and Vulkan dialects) was retired
// by that port; the shaders it emitted live on as the rhi/shaders/ sources, and git history has it.

namespace RhiFF {

// Which embedded vertex module serves this desc (rhi/shaders/<name>.vert).
enum class VertexFamily { Standard, Skinned, VertexPull, Particle };
VertexFamily PickVertexFamily(const Rhi::PipelineDesc& desc);
const char* FamilyName(VertexFamily f);   // "ff", "ff_skinned", "ff_vertexpull", "ff_particle"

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
// shader-variant census (GENERALSX_SHADERLOG=1) and as the golden fixture key.
std::string DescribeVariant(const Rhi::PipelineDesc& desc);

} // namespace RhiFF
