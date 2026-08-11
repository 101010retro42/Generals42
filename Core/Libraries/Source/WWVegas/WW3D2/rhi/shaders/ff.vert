//  Fixed-function vertex shader, standard family.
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

// FIXED-FUNCTION vertex shader, STANDARD family (docs/spirv-precompile-plan.md §6.1) — the
// build-time replacement for the generated ubershader's vertex half. All eight attributes are
// declared unconditionally; locations the mesh does not supply are fed by the zero-stride dummy
// binding (binding 2, bound once per frame) whose buffer holds the D3D fixed-function defaults:
// absent diffuse = opaque white, absent normal = (0,0,1), absent position = (0,0,0,1), the rest
// zeros. Validated on RADV + llvmpipe (§11.1 check 1). Everything behavioural is a spec constant.
//
// Depth invariance contract (§10): `invariant gl_Position` + the exact transform expression
// `uProj * uView * uWorld * aPos` (same association order as terrain.vert/sea.vert) — the
// shoreline dest-alpha ramp ties LEQUAL and the shroud pass ties EQUAL against these positions.
//
// Spec-constant IDs — keep in sync with FillFFVertSpec (rhi_vulkan.cpp):
//   1 SC_LIT (lightingEnable && hasNormal)   2 SC_NLIGHTS (0..4)
//   3 SC_DIFF_VC (diffuseSource==VertexColor1 && hasDiffuse)   4 SC_AMB_VC (same for ambient)
//   5 SC_FOG   9 SC_TREESWAY   10 SC_WATER (waterDepthMode && hasNormal)
//   11 SC_SOFT (softDepthMode && stages<=7)   12 SC_RHW   13 SC_TEXGEN
#version 450
invariant gl_Position;

layout(location=0) in vec4 aPos;
layout(location=1) in vec3 aNormal;
layout(location=2) in vec4 aDiffuse;
layout(location=3) in vec4 aSpecular;
layout(location=4) in vec4 aTexCoord0;
layout(location=5) in vec4 aTexCoord1;
layout(location=6) in vec4 aTexCoord2;
layout(location=7) in vec4 aTexCoord3;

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
// Full 32-byte push-constant block (matches the shared pipeline layout; only uViewport is read here).
layout(push_constant) uniform PC { vec4 uViewport; int uBoneBaseRow; uint uOutBase; uint uVertCount; } pc;

layout(constant_id=1)  const int SC_LIT      = 0;
layout(constant_id=2)  const int SC_NLIGHTS  = 0;
layout(constant_id=3)  const int SC_DIFF_VC  = 0;
layout(constant_id=4)  const int SC_AMB_VC   = 0;
layout(constant_id=5)  const int SC_FOG      = 0;
layout(constant_id=9)  const int SC_TREESWAY = 0;
layout(constant_id=10) const int SC_WATER    = 0;
layout(constant_id=11) const int SC_SOFT     = 0;
layout(constant_id=12) const int SC_RHW      = 0;
layout(constant_id=13) const int SC_TEXGEN   = 0;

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
    if (SC_RHW != 0) {
        // Screen pixels -> NDC. Vulkan: NDC Y-down matches screen y directly, Z already [0,1].
        vec2 ndc = vec2(aPos.x / pc.uViewport.x, aPos.y / pc.uViewport.y) * 2.0 - 1.0;
        gl_Position = vec4(ndc, aPos.z, 1.0);
        vSoftViewZ = 0.0;
    } else if (SC_TREESWAY != 0) {
        // Trees.vso port: aNormal.x = swayType (index into uTreeSway), aNormal.z = baseZ of the
        // tree. Displace horizontally by the wave vector scaled by height above the base.
        int swayIdx = clamp(int(aNormal.x), 0, 10);
        vec4 swayPos = vec4(aPos.xyz + uTreeSway[swayIdx].xyz * (aPos.z - aNormal.z), 1.0);
        gl_Position = uProj * uView * uWorld * swayPos;
        gl_Position.y = -gl_Position.y;
        vSoftViewZ = (SC_SOFT != 0) ? (uView * uWorld * swayPos).z : 0.0;
    } else {
        gl_Position = uProj * uView * uWorld * aPos;
        gl_Position.y = -gl_Position.y;
        vSoftViewZ = (SC_SOFT != 0) ? (uView * uWorld * aPos).z : 0.0;
    }

    if (SC_LIT != 0) {
        // D3D fixed-function directional lighting, per vertex, in world space, SATURATED to [0,1]
        // before interpolation (measured parity fix — multi-light scenes over-brighten without it).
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
        // Water depth rides the (unused, water is unlit) normal: z = normalized ramp depth,
        // y = raw world-unit depth, x = minWaterOpacity cap.
        vWaterDepth = aNormal.z; vWaterDeep = aNormal.y; vWaterMinOp = aNormal.x;
    } else {
        vWaterDepth = 0.0; vWaterDeep = 0.0; vWaterMinOp = 0.0;
    }

    // D3DTSS_TCI_CAMERASPACEPOSITION + texture matrix: uv = (texMatrix * cameraSpacePos).xy.
    vGenTexCoord = (SC_TEXGEN != 0) ? (uTexMatrix * (uView * uWorld * aPos)).xy : vec2(0.0);

    if (SC_FOG != 0) {
        float fogDist = (SC_RHW != 0) ? aPos.z : length((uView * uWorld * aPos).xyz);
        vFogFactor = clamp((uFogParams.y - fogDist) / (uFogParams.y - uFogParams.x), 0.0, 1.0);
    } else {
        vFogFactor = 1.0;
    }
}
