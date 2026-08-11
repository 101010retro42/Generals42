//  Fixed-function vertex shader, GPU-skinned family.
//  Part of Generals42, a GPL source port of Command & Conquer: Generals — Zero Hour.
//  Copyright 2026 Retro42
//
//  This program is free software: you can redistribute it and/or modify
//  it under the terms of the GNU General Public License as published by
//  the Free Software Foundation, either version 3 of the License, or
//  (at your option) any later version.
//
//  This program is distributed in the hope that it will be useful,
//  but WITHOUT ANY WARRANTY; without even the implied warranty of
//  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
//  GNU General Public License for more details.
//
//  You should have received a copy of the GNU General Public License
//  along with this program.  If not, see <http://www.gnu.org/licenses/>.

// FIXED-FUNCTION vertex shader, GPU-SKINNED family (docs/spirv-precompile-plan.md §6.1): rest-pose
// position/normal arrive under alias names + the per-vertex bone index (stream 1, location 8,
// float — exact for <=64 bones); the deformed aPos/aNormal are computed first and the rest of the
// body is IDENTICAL to ff.vert (same spec constants, same defaults via the dummy binding).
// SC_SKIN_INSTANCED selects mode 2 (per-instance palettes in the binding-11 SSBO, row =
// uBoneBaseRow + gl_InstanceIndex) over mode 1 (per-object palette UBO at binding 10).
// Skinned draws are never RHW and never tree-sway, but the shared spec constants keep this file's
// tail textually identical to ff.vert — divergence between the two is a bug.
#version 450
invariant gl_Position;

layout(location=0) in vec4 aPosBone;
layout(location=1) in vec3 aNormalBone;
layout(location=2) in vec4 aDiffuse;
layout(location=3) in vec4 aSpecular;
layout(location=4) in vec4 aTexCoord0;
layout(location=5) in vec4 aTexCoord1;
layout(location=6) in vec4 aTexCoord2;
layout(location=7) in vec4 aTexCoord3;
layout(location=8) in float aBoneIndex;

layout(std140, set=0, binding=0) uniform Constants {
    mat4 uWorld; mat4 uView; mat4 uProj;
    vec4 uMatDiffuse;
    vec4 uTextureFactor;
    vec4 uFogColor;
    vec4 uFogParams;
    vec4 uMatAmbient;
    vec4 uMatEmissive;
    vec4 uGlobalAmbient;
    vec4 uLightDir[4];
    vec4 uLightDiffuse[4];
    mat4 uTexMatrix;
    vec4 uTreeSway[11];
    vec4 uTexGenDelta;
};
// Mode 1: per-object bone palette (dynamic UBO). 64 * mat4 = 4KB, within the 16KB guaranteed range.
layout(std140, set=0, binding=10) uniform BonePalette { mat4 uBones[64]; };
// Mode 2 (instanced): palettes in an SSBO, one contiguous mat4[64] block per instance.
layout(std430, set=0, binding=11) readonly buffer BonePalettesInst { mat4 uBonesInst[]; };
layout(push_constant) uniform PC { vec4 uViewport; int uBoneBaseRow; uint uOutBase; uint uVertCount; } pc;

layout(constant_id=1)  const int SC_LIT      = 0;
layout(constant_id=2)  const int SC_NLIGHTS  = 0;
layout(constant_id=3)  const int SC_DIFF_VC  = 0;
layout(constant_id=4)  const int SC_AMB_VC   = 0;
layout(constant_id=5)  const int SC_FOG      = 0;
layout(constant_id=10) const int SC_WATER    = 0;
layout(constant_id=11) const int SC_SOFT     = 0;
layout(constant_id=13) const int SC_TEXGEN   = 0;
layout(constant_id=14) const int SC_SKIN_INSTANCED = 0;

layout(location=0)  out vec4  vDiffuse;
layout(location=1)  out vec4  vSpecular;
layout(location=2)  out vec4  vTexCoord0;
layout(location=3)  out vec4  vTexCoord1;
layout(location=4)  out vec4  vTexCoord2;
layout(location=5)  out vec4  vTexCoord3;
layout(location=6)  out float vFogFactor;
layout(location=7)  out vec2  vGenTexCoord;
layout(location=8)  out float vWaterDepth;
layout(location=9)  out float vWaterDeep;
layout(location=10) out float vWaterMinOp;
layout(location=11) out float vSoftViewZ;

void main() {
    // Single-bone RIGID skin: position by the bone matrix, normal by its rotation part (mat3
    // drops translation) — matches the CPU MeshGeometryClass::get_deformed_vertices.
    mat4 uBone;
    if (SC_SKIN_INSTANCED != 0) {
        int _brow = pc.uBoneBaseRow + gl_InstanceIndex;
        uBone = uBonesInst[_brow * 64 + int(aBoneIndex + 0.5)];
    } else {
        uBone = uBones[int(aBoneIndex + 0.5)];
    }
    vec4 aPos = uBone * aPosBone;
    vec3 aNormal = mat3(uBone) * aNormalBone;

    gl_Position = uProj * uView * uWorld * aPos;
    gl_Position.y = -gl_Position.y;
    vSoftViewZ = (SC_SOFT != 0) ? (uView * uWorld * aPos).z : 0.0;

    if (SC_LIT != 0) {
        vec3 N = normalize(mat3(uWorld) * aNormal);
        vec4 matDiff = (SC_DIFF_VC != 0) ? aDiffuse.bgra : uMatDiffuse;
        vec3 matAmb  = (SC_AMB_VC  != 0) ? aDiffuse.bgra.rgb : uMatAmbient.rgb;
        vec3 litColor = uMatEmissive.rgb + matAmb * uGlobalAmbient.rgb;
        for (int i = 0; i < SC_NLIGHTS; ++i)
            litColor += matDiff.rgb * uLightDiffuse[i].rgb * max(0.0, dot(N, uLightDir[i].xyz));
        vDiffuse = vec4(min(litColor, vec3(1.0)), matDiff.a);
    } else {
        vDiffuse = aDiffuse.bgra;
    }

    vSpecular = aSpecular.bgra;
    vTexCoord0 = aTexCoord0;
    vTexCoord1 = aTexCoord1;
    vTexCoord2 = aTexCoord2;
    vTexCoord3 = aTexCoord3;

    if (SC_WATER != 0) {
        vWaterDepth = aNormal.z; vWaterDeep = aNormal.y; vWaterMinOp = aNormal.x;
    } else {
        vWaterDepth = 0.0; vWaterDeep = 0.0; vWaterMinOp = 0.0;
    }

    vGenTexCoord = (SC_TEXGEN != 0) ? (uTexMatrix * (uView * uWorld * aPos)).xy : vec2(0.0);

    if (SC_FOG != 0) {
        float fogDist = length((uView * uWorld * aPos).xyz);
        vFogFactor = clamp((uFogParams.y - fogDist) / (uFogParams.y - uFogParams.x), 0.0, 1.0);
    } else {
        vFogFactor = 1.0;
    }
}
