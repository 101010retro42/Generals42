/*
**  ffshader_dump — golden-test driver for the fixed-function desc -> shader mapping.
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

// Standalone single-TU tool (NOT part of the game build): it #includes ffshader_gen.cpp directly
// and prints, for a fixed matrix of representative PipelineDescs, everything the runtime derives
// from a desc: the variant key, the vertex family + fragment module choice, and the
// specialization-constant values. scripts/tests/ffshader_golden.sh diffs this against the checked-in
// reference rhi/common/golden/ffshader_golden.txt — "pin the mapping, not the bytes":
// the guard is desc->behaviour, decoupled from any compiler.
//
// If a mapping edit changes this output INTENTIONALLY, regenerate with
//   scripts/tests/ffshader_golden.sh --regen
// and review the golden diff in the commit.

#include "ffshader_gen.cpp"

#include <cstdio>
#include <vector>

using namespace Rhi;

namespace {

// Minimal FVF bits mirrored from D3D8 (the mapping keys attribute presence off these).
constexpr uint32_t FVF_XYZ    = 0x0002;
constexpr uint32_t FVF_XYZRHW = 0x0004;
constexpr uint32_t FVF_NORMAL = 0x0010;
constexpr uint32_t FVF_DIFFUSE= 0x0040;
constexpr uint32_t FVF_TEX1   = 0x0100;
constexpr uint32_t FVF_TEX2   = 0x0200;

// Attribute locations mirrored from the Vulkan backend: 0=pos, 1=normal, 2=diffuse, 3+=texcoords.
void addAttr(PipelineDesc& d, uint32_t loc)
{
    d.vertexLayout.attrs[d.vertexLayout.count++] = VertexAttr{ loc, Format::RGBA8, 0, 0 };
}

PipelineDesc base3D(uint32_t fvf)
{
    PipelineDesc d{};
    d.vertexLayout.fvf = fvf;
    addAttr(d, 0);                                // position
    if (fvf & FVF_NORMAL)  addAttr(d, 1);
    if (fvf & FVF_DIFFUSE) addAttr(d, 2);
    if (fvf & FVF_TEX1)    addAttr(d, 3);
    if (fvf & FVF_TEX2)    addAttr(d, 4);
    return d;
}

void stageModulate(PipelineDesc& d, uint32_t i)
{
    d.stages[i].colorOp = TexOp::Modulate; d.stages[i].colorArg1 = TexArg::Texture; d.stages[i].colorArg2 = TexArg::Diffuse;
    d.stages[i].alphaOp = TexOp::Modulate; d.stages[i].alphaArg1 = TexArg::Texture; d.stages[i].alphaArg2 = TexArg::Diffuse;
    d.stages[i].texCoordIndex = i;
    if (d.activeStageCount <= i) d.activeStageCount = i + 1;
}

struct Case { const char* name; PipelineDesc desc; };

std::vector<Case> BuildCases()
{
    std::vector<Case> cases;

    { // Opaque textured world geometry (buildings/units): 1 modulate stage, vertex diffuse.
        PipelineDesc d = base3D(FVF_XYZ | FVF_NORMAL | FVF_DIFFUSE | FVF_TEX1);
        stageModulate(d, 0);
        d.diffuseSource = MaterialSource::VertexColor1;
        cases.push_back({ "opaque_textured", d });
    }
    { // UI quad: RHW position + diffuse, alpha blended.
        PipelineDesc d = base3D(FVF_XYZRHW | FVF_DIFFUSE | FVF_TEX1);
        stageModulate(d, 0);
        d.blendEnable = true; d.srcBlend = BlendFactor::SrcAlpha; d.dstBlend = BlendFactor::InvSrcAlpha;
        d.depthTest = false; d.depthWrite = false;
        cases.push_back({ "ui_rhw_blended", d });
    }
    { // Terrain 2-stage: base texture + camera-space texgen cloud/lightmap.
        PipelineDesc d = base3D(FVF_XYZ | FVF_DIFFUSE | FVF_TEX2);
        stageModulate(d, 0);
        d.stages[1].colorOp = TexOp::Modulate; d.stages[1].colorArg1 = TexArg::Texture; d.stages[1].colorArg2 = TexArg::Current;
        d.stages[1].alphaOp = TexOp::SelectArg2; d.stages[1].alphaArg2 = TexArg::Current;
        d.stages[1].texGenCameraSpace = true;
        d.activeStageCount = 2;
        cases.push_back({ "terrain_texgen_2stage", d });
    }
    { // Lit + specular + fog (in-world mesh with lighting).
        PipelineDesc d = base3D(FVF_XYZ | FVF_NORMAL | FVF_TEX1);
        stageModulate(d, 0);
        d.lightingEnable = true; d.specularEnable = true; d.lightCount = 2; d.fogEnable = true;
        cases.push_back({ "lit_specular_fog", d });
    }
    { // Alpha-tested foliage with tree sway.
        PipelineDesc d = base3D(FVF_XYZ | FVF_NORMAL | FVF_DIFFUSE | FVF_TEX1);
        stageModulate(d, 0);
        d.alphaTestEnable = true; d.alphaFunc = CompareFunc::GEqual; d.alphaRef = 96;
        d.treeSway = true;
        cases.push_back({ "alphatest_treesway", d });
    }
    { // Additive blend, TFactor color (effects).
        PipelineDesc d = base3D(FVF_XYZ | FVF_TEX1);
        d.stages[0].colorOp = TexOp::Modulate; d.stages[0].colorArg1 = TexArg::Texture; d.stages[0].colorArg2 = TexArg::TFactor;
        d.stages[0].alphaOp = TexOp::SelectArg1; d.stages[0].alphaArg1 = TexArg::Texture;
        d.activeStageCount = 1;
        d.blendEnable = true; d.srcBlend = BlendFactor::One; d.dstBlend = BlendFactor::One;
        d.depthWrite = false;
        cases.push_back({ "additive_tfactor", d });
    }
    { // Stencil shadow volume: no color write, stencil ops.
        PipelineDesc d = base3D(FVF_XYZ);
        d.colorWriteMask = 0; d.stencilEnable = true;
        d.stencilFunc = CompareFunc::Always; d.stencilPass = StencilOp::Incr;
        d.depthWrite = false;
        cases.push_back({ "stencil_shadow", d });
    }
    { // Grayscale UI (disabled cameos).
        PipelineDesc d = base3D(FVF_XYZRHW | FVF_DIFFUSE | FVF_TEX1);
        stageModulate(d, 0);
        d.grayscale = true;
        d.blendEnable = true; d.srcBlend = BlendFactor::SrcAlpha; d.dstBlend = BlendFactor::InvSrcAlpha;
        cases.push_back({ "grayscale_ui", d });
    }
    { // Flat water with the per-pixel depth mode (soft edge + deep tint).
        PipelineDesc d = base3D(FVF_XYZ | FVF_NORMAL | FVF_DIFFUSE | FVF_TEX2);
        stageModulate(d, 0);
        d.stages[1].colorOp = TexOp::AddSigned; d.stages[1].colorArg1 = TexArg::Texture; d.stages[1].colorArg2 = TexArg::Current;
        d.stages[1].alphaOp = TexOp::SelectArg2; d.stages[1].alphaArg2 = TexArg::Current;
        d.activeStageCount = 2;
        d.blendEnable = true; d.srcBlend = BlendFactor::SrcAlpha; d.dstBlend = BlendFactor::InvSrcAlpha;
        d.depthWrite = false;
        d.waterDepthMode = true;
        d.diffuseSource = MaterialSource::VertexColor1;
        cases.push_back({ "water_perpixel_depth", d });
    }
    { // GPU-instanced additive particle billboards.
        PipelineDesc d{};
        d.vertexLayout.fvf = 0;                    // instance attrs, not FVF
        addAttr(d, 0); addAttr(d, 1); addAttr(d, 2);
        d.vertexLayout.instanced[0] = true;
        d.particleInstanced = true;
        d.stages[0].colorOp = TexOp::Modulate; d.stages[0].colorArg1 = TexArg::Texture; d.stages[0].colorArg2 = TexArg::Diffuse;
        d.stages[0].alphaOp = TexOp::Modulate; d.stages[0].alphaArg1 = TexArg::Texture; d.stages[0].alphaArg2 = TexArg::Diffuse;
        d.activeStageCount = 1;
        d.blendEnable = true; d.srcBlend = BlendFactor::One; d.dstBlend = BlendFactor::One;
        d.depthWrite = false;
        cases.push_back({ "particle_instanced", d });
    }
    return cases;
}

} // namespace

int main()
{
    for (const Case& c : BuildCases()) {
        using namespace RhiFF;
        std::printf("======== %s ========\n", c.name);
        std::printf("key: %s\n", DescribeVariant(c.desc).c_str());
        std::printf("vs: %s.vert   fs: ff_s%u.frag\n", FamilyName(PickVertexFamily(c.desc)), FragStageCount(c.desc));
        SpecValues vs{}, fs{};
        BuildVertSpec(c.desc, vs);
        BuildFragSpec(c.desc, fs);
        auto dump = [](const char* label, const SpecValues& sv) {
            std::printf("%s:", label);
            for (uint32_t i = 0; i < sv.count; ++i) {
                if (sv.v[i].id == 7) {   // alphaRef rides as float bits
                    float f; std::memcpy(&f, &sv.v[i].value, 4);
                    std::printf(" 7=%.6f", f);
                } else {
                    std::printf(" %u=%d", sv.v[i].id, sv.v[i].value);
                }
            }
            std::printf("\n");
        };
        dump("vspec", vs);
        dump("fspec", fs);
    }
    return 0;
}
