//  Soft-particle vertex shader — instanced billboard expansion with view-space depth.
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

// Soft-particle vertex shader (see EnsureSoftParticleShaders, dx8wrapper.cpp): instanced billboard
// expansion identical to the FF particle path, plus view-space depth carried for the FS fade.
#version 450
invariant gl_Position;   // keep every Vulkan VS on the invariance contract (see ffshader_gen)
layout(location=0) in vec3 aInstCenter;
layout(location=1) in vec2 aInstSizeAngle;
layout(location=2) in vec4 aInstColor;
layout(location=3) in vec3 aInstUV;
layout(std140, set=0, binding=0) uniform Constants {
    mat4 uWorld; mat4 uView; mat4 uProj;
    vec4 uMatDiffuse; vec4 uTextureFactor; vec4 uFogColor; vec4 uFogParams;
    vec4 uMatAmbient; vec4 uMatEmissive; vec4 uGlobalAmbient;
    vec4 uLightDir[4]; vec4 uLightDiffuse[4]; mat4 uTexMatrix; vec4 uTreeSway[11];
};
layout(location=0) out vec4 vDiffuse;
layout(location=1) out vec2 vUV;
layout(location=2) out float vViewZ;
void main() {
    vec2 corner[4] = vec2[4](vec2(-0.5,0.5), vec2(-0.5,-0.5), vec2(0.5,-0.5), vec2(0.5,0.5));
    vec2 quv[4]    = vec2[4](vec2(0.0,0.0), vec2(0.0,1.0),  vec2(1.0,1.0),  vec2(1.0,0.0));
    int  ci = gl_VertexIndex;
    float ca = cos(aInstSizeAngle.y), sa = sin(aInstSizeAngle.y);
    vec2 b = corner[ci];
    vec2 rot = vec2(b.x*ca - b.y*sa, b.x*sa + b.y*ca) * aInstSizeAngle.x;
    vec4 pos = uView * uWorld * vec4(aInstCenter + vec3(rot, 0.0), 1.0);
    vViewZ = pos.z;
    gl_Position = uProj * pos;
    gl_Position.y = -gl_Position.y;
    vDiffuse = aInstColor.bgra;
    vUV = aInstUV.xy + quv[ci] * aInstUV.z;
}
