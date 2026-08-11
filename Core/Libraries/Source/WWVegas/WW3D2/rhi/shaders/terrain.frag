//  Unified terrain fragment shader (retail ps.1.1 semantics), compiled per variant.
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

// UNIFIED TERRAIN pixel shader (retail ps.1.1 semantics, disassembled from shaders.big:
//   tex t0(uv0); tex t1(uv1); lrp r0, v0.a, t1, t0; mul r0, r0, v0;
//   [mul r0, r0, t2(cloud); mul r0, r0, t3(lightmap)]
// See EnsureTerrainShaders, dx8wrapper.cpp). Compiled 8x by tools/compile_shaders.sh with
// -DTERRAIN_VARIANT=0..7 into spv/terrain_vN.frag.spv:
//   bit0 = cloud stage, bit1 = lightmap stage, bit2 = single-tex alpha-blend (3-way tiles).
#version 450
#ifndef TERRAIN_VARIANT
#define TERRAIN_VARIANT 0
#endif
layout(location=0) in vec4 vDiffuse;
layout(location=1) in vec2 vUV0;
layout(location=2) in vec2 vUV1;
layout(location=3) in vec2 vUVCloud;
layout(location=4) in vec2 vUVLight;
layout(location=5) in vec2 vWorld;
layout(location=0) out vec4 oColor;
layout(set=0, binding=1) uniform sampler2D uTex0;       // terrain atlas
layout(set=0, binding=2) uniform sampler2D uTexCloud;
layout(set=0, binding=3) uniform sampler2D uTexLight;
void main() {
#if (TERRAIN_VARIANT & 4)
    // 3-way extra-blend tiles: one atlas sample alpha-blended over the already-drawn terrain
    // (pipeline is SRCALPHA from _PresetAlphaShader); alpha = tex.a x vertex ramp.
    vec4 r0 = texture(uTex0, vUV0) * vDiffuse;
#else
    vec4 t0 = texture(uTex0, vUV0);
    vec4 t1 = texture(uTex0, vUV1);
    vec4 r0 = mix(t0, t1, vDiffuse.a);                  // lrp r0, v0.a, t1, t0
    r0 *= vDiffuse;                                     // mul r0, r0, v0
#endif
#if (TERRAIN_VARIANT & 1)
    r0.rgb *= texture(uTexCloud, vUVCloud).rgb;         // mul r0, r0, t2
#endif
#if (TERRAIN_VARIANT & 2)
    r0.rgb *= texture(uTexLight, vUVLight).rgb;         // mul r0, r0, t3
#endif
#if (TERRAIN_VARIANT & 4)
    oColor = r0;
#else
    oColor = vec4(r0.rgb, 1.0);
#endif
}
