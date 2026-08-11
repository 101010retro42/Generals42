/*
**  Fixed-function desc -> shader mapping implementation (see ffshader_gen.h).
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

#include "ffshader_gen.h"

#include <cstring>

// Fixed-function desc -> shader mapping (see ffshader_gen.h). The behaviour gates here mirror what
// the retired GLSL generator derived from the desc — chiefly:
//  - lighting requires the normal attribute (unlit passthrough otherwise);
//  - diffuse/ambient material source falls back to the material when the mesh has no diffuse;
//  - waterDepthMode requires the normal attribute (the depth rides normal.zyx);
//  - softDepthMode requires a free binding 8, i.e. activeStageCount <= 7 (the stage-7 alias);
//  - texCoordIndex clamps >3 to 0.
// Attribute presence is judged by LOCATION from the derived vertex layout (the FVF matters only
// for the RHW position test).

namespace RhiFF {

void SpecValues::addFloat(uint32_t id, float f)
{
    int32_t bits; memcpy(&bits, &f, 4); add(id, bits);
}

VertexFamily PickVertexFamily(const Rhi::PipelineDesc& d)
{
    if (d.particleInstanced)                    return VertexFamily::Particle;
    if (d.skinningEnabled || d.skinningInstanced) return VertexFamily::Skinned;
    return VertexFamily::Standard;
}

const char* FamilyName(VertexFamily f)
{
    switch (f) {
    case VertexFamily::Skinned:    return "ff_skinned";
    case VertexFamily::Particle:   return "ff_particle";
    default:                       return "ff";
    }
}

uint32_t FragStageCount(const Rhi::PipelineDesc& d)
{
    return d.activeStageCount > 8 ? 8 : d.activeStageCount;
}

static void Presence(const Rhi::PipelineDesc& d, bool& hasNormal, bool& hasDiffuse)
{
    bool locPresent[8] = {};
    for (uint32_t i = 0; i < d.vertexLayout.count && i < 16; ++i) {
        uint32_t l = d.vertexLayout.attrs[i].location; if (l < 8) locPresent[l] = true;
    }
    hasNormal  = locPresent[1];
    hasDiffuse = locPresent[2];
}

void BuildVertSpec(const Rhi::PipelineDesc& d, SpecValues& s)
{
    if (PickVertexFamily(d) == VertexFamily::Particle) return;   // fixed family, no spec constants
    bool hasNormal = false, hasDiffuse = false;
    Presence(d, hasNormal, hasDiffuse);
    const bool isRHW = (d.vertexLayout.fvf & 0x400E) == 0x4;
    bool anyTexGen = false;
    for (uint32_t i = 0; i < d.activeStageCount; ++i) if (d.stages[i].texGenCameraSpace) anyTexGen = true;
    s.add(1,  (d.lightingEnable && hasNormal) ? 1 : 0);
    s.add(2,  (int32_t)(d.lightCount > 4 ? 4 : d.lightCount));
    s.add(3,  (d.diffuseSource == Rhi::MaterialSource::VertexColor1 && hasDiffuse) ? 1 : 0);
    s.add(4,  (d.ambientSource == Rhi::MaterialSource::VertexColor1 && hasDiffuse) ? 1 : 0);
    s.add(5,  d.fogEnable ? 1 : 0);
    s.add(9,  d.treeSway ? 1 : 0);
    s.add(10, (d.waterDepthMode && hasNormal) ? 1 : 0);
    s.add(11, (d.softDepthMode && d.activeStageCount <= 7) ? 1 : 0);
    s.add(12, isRHW ? 1 : 0);
    s.add(13, anyTexGen ? 1 : 0);
    s.add(14, d.skinningInstanced ? 1 : 0);
}

void BuildFragSpec(const Rhi::PipelineDesc& d, SpecValues& s)
{
    bool hasNormal = false, hasDiffuse = false;
    Presence(d, hasNormal, hasDiffuse);
    s.add(5,  d.fogEnable ? 1 : 0);
    s.add(6,  d.alphaTestEnable ? (int32_t)d.alphaFunc : 7);   // 7 = Always = alpha test off
    s.addFloat(7, d.alphaRef / 255.0f);
    s.add(8,  d.grayscale ? 1 : 0);
    s.add(10, (d.waterDepthMode && hasNormal) ? 1 : 0);
    s.add(11, (d.softDepthMode && d.activeStageCount <= 7) ? 1 : 0);
    const uint32_t n = FragStageCount(d);
    for (uint32_t i = 0; i < n; ++i) {
        const auto& st = d.stages[i];
        s.add(16 + i, (int32_t)st.colorOp);
        s.add(24 + i, (int32_t)st.colorArg1);
        s.add(32 + i, (int32_t)st.colorArg2);
        s.add(40 + i, (int32_t)st.alphaOp);
        s.add(48 + i, (int32_t)st.alphaArg1);
        s.add(56 + i, (int32_t)st.alphaArg2);
        s.add(64 + i, (int32_t)(st.texCoordIndex > 3 ? 0 : st.texCoordIndex));
        s.add(72 + i, st.texGenCameraSpace ? 1 : 0);
    }
}

// ==========================================
// VARIANT KEY
// ==========================================
// Mirrors, field for field, what the mapping above reads. When a new desc field starts driving the
// shaders, add it here too — the census (GENERALS42_SHADERLOG) and the golden fixtures key on this.
// Fields at their default are left out; the reader treats "absent" as "default".
std::string DescribeVariant(const Rhi::PipelineDesc& desc) {
    auto hex = [](uint32_t v) {
        static const char* d = "0123456789abcdef";
        std::string s; do { s.insert(s.begin(), d[v & 0xF]); v >>= 4; } while (v);
        return "0x" + s;
    };
    auto num = [](uint32_t v) { return std::to_string(v); };

    // Attribute presence by LOCATION — what the mapping's presence gates read (the FVF bits only
    // matter for the RHW test, covered by fvf= below).
    uint32_t locMask = 0;
    for (uint32_t i = 0; i < desc.vertexLayout.count && i < 16; ++i) {
        uint32_t l = desc.vertexLayout.attrs[i].location; if (l < 8) locMask |= 1u << l;
    }

    std::string k = "fvf=" + hex(desc.vertexLayout.fvf) + " loc=" + hex(locMask);
    k += " st=" + num(desc.activeStageCount);
    for (uint32_t i = 0; i < desc.activeStageCount && i < 8; ++i) {
        const auto& s = desc.stages[i];
        k += " s" + num(i) + "=" + num((uint32_t)s.colorOp) + "," + num((uint32_t)s.colorArg1) + "," + num((uint32_t)s.colorArg2)
           + "," + num((uint32_t)s.alphaOp) + "," + num((uint32_t)s.alphaArg1) + "," + num((uint32_t)s.alphaArg2)
           + "," + num(s.texCoordIndex) + "," + num(s.texGenCameraSpace ? 1 : 0);
    }
    if (desc.lightingEnable) k += " lit=" + num(desc.lightCount > 4 ? 4 : desc.lightCount);
    if (desc.diffuseSource != Rhi::MaterialSource::Material) k += " dsrc=" + num((uint32_t)desc.diffuseSource);
    if (desc.ambientSource != Rhi::MaterialSource::Material) k += " asrc=" + num((uint32_t)desc.ambientSource);
    if (desc.fogEnable)   k += " fog=1";
    if (desc.alphaTestEnable) k += " at=" + num((uint32_t)desc.alphaFunc) + "," + num(desc.alphaRef);
    if (desc.grayscale)   k += " gray=1";
    if (desc.treeSway)    k += " tree=1";
    if (desc.particleInstanced) k += " part=1";
    if (desc.skinningEnabled)     k += " skin=1";
    if (desc.skinningInstanced)   k += " skininst=1";
    if (desc.waterDepthMode) k += " water=1";
    if (desc.softDepthMode)  k += " soft=1";
    return k;
}

} // namespace RhiFF
