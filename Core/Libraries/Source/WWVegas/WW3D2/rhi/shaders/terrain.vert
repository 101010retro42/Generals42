//  Unified terrain vertex shader (retail terrain.pso semantics).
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

// UNIFIED TERRAIN vertex shader (retail terrain.pso semantics — see EnsureTerrainShaders,
// dx8wrapper.cpp). Conventions mirror the FF generator's Vulkan dialect: attribute locations
// (loc2 = D3DCOLOR diffuse .bgra, texcoords from loc4), Constants UBO at set0/binding0,
// UserConstants at binding 9, Y flip. Cloud/lightmap UVs = planar world-space mapping (the retail
// camera-space texgen reduces to it).
#version 450
// MUST tie the depth test with the FF ubershader (shoreline ramp LEQUAL / shroud EQUAL) — see ffshader_gen
invariant gl_Position;
layout(location=0) in vec4 aPos;
layout(location=2) in vec4 aDiffuse;
layout(location=4) in vec4 aTexCoord0;
layout(location=5) in vec4 aTexCoord1;
layout(std140, set=0, binding=0) uniform Constants {
    mat4 uWorld; mat4 uView; mat4 uProj;
    vec4 uMatDiffuse; vec4 uTextureFactor; vec4 uFogColor; vec4 uFogParams;
    vec4 uMatAmbient; vec4 uMatEmissive; vec4 uGlobalAmbient;
    vec4 uLightDir[4]; vec4 uLightDiffuse[4]; mat4 uTexMatrix; vec4 uTreeSway[11];
};
layout(std140, set=0, binding=9) uniform UserConstants { vec4 uCloudP; vec4 uLightP; };
layout(location=0) out vec4 vDiffuse;
layout(location=1) out vec2 vUV0;
layout(location=2) out vec2 vUV1;
layout(location=3) out vec2 vUVCloud;
layout(location=4) out vec2 vUVLight;
layout(location=5) out vec2 vWorld;
void main() {
    // EXACTLY the FF ubershader's transform expression (same association order => same float
    // rounding): the shoreline dest-alpha ramp depth-tests EQUAL against the terrain, so the
    // unified terrain's depth must be BIT-IDENTICAL to FF-drawn geometry. (uProj*(uView*(uWorld*
    // aPos)) differed by ULPs -> tile z-tests failed in patches -> ramp holes -> tide-flickering
    // opaque water blobs.)
    gl_Position = uProj * uView * uWorld * aPos;
    gl_Position.y = -gl_Position.y;
    vDiffuse = aDiffuse.bgra;
    vUV0 = aTexCoord0.xy;
    vUV1 = aTexCoord1.xy;
    vWorld = (uWorld * aPos).xy;
    vUVCloud = vWorld * uCloudP.xy + uCloudP.zw;
    vUVLight = vWorld * uLightP.xy + uLightP.zw;
}
