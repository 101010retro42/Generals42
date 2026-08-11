//  Soft-particle fragment shader — depth fade against the scene-depth snapshot.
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

// Soft-particle pixel shader (see EnsureSoftParticleShaders, dx8wrapper.cpp): fade alpha as the
// fragment closes within kSoftDist view-space units of the scene geometry behind it, sampling the
// CaptureSceneDepth snapshot at slot 7 (binding 8). Additive pipeline, so scaling the colour IS the
// soft fade. Mirrors the FF ubershader's softDepth path (ffshader_gen.cpp).
#version 450
layout(location=0) in vec4 vDiffuse;
layout(location=1) in vec2 vUV;
layout(location=2) in float vViewZ;
layout(location=0) out vec4 oColor;
layout(std140, set=0, binding=0) uniform Constants {
    mat4 uWorld; mat4 uView; mat4 uProj;
    vec4 uMatDiffuse; vec4 uTextureFactor; vec4 uFogColor; vec4 uFogParams;
    vec4 uMatAmbient; vec4 uMatEmissive; vec4 uGlobalAmbient;
    vec4 uLightDir[4]; vec4 uLightDiffuse[4]; mat4 uTexMatrix; vec4 uTreeSway[11];
};
layout(set=0, binding=1) uniform sampler2D uTex0;      // particle texture (slot 0)
layout(set=0, binding=8) uniform sampler2D uDepthTex;  // scene depth snapshot (slot 7)
const float kSoftDist = 4.0;   // fade distance, world units (was GENERALS42_SOFTPART_DIST)
void main() {
    float d = texelFetch(uDepthTex, ivec2(gl_FragCoord.xy), 0).r;
    float a = uProj[2][2], b = uProj[3][2];            // D3D _33 / _43 (row-major in the UBO)
    float zScene = b / (d - a);                        // linear view-space depth behind this pixel
    float fade = clamp((zScene - vViewZ) / kSoftDist, 0.0, 1.0);
    oColor = vDiffuse * texture(uTex0, vUV) * fade;    // additive: scaling colour = soft fade
}
