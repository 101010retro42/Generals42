//  Fixed-function vertex shader, instanced-particle family.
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

// FIXED-FUNCTION vertex shader, INSTANCED-PARTICLE family: expands a unit quad from the vertex
// index (the quad index buffer supplies 0,1,2,2,3,0), per-instance center (view space), size/angle,
// BGRA colour and animation-frame UV sub-rect. No spec constants — this family is fixed; the
// fragment side still specializes (fog is off for particles, alpha test may not be).
#version 450
invariant gl_Position;

layout(location=0) in vec3 aInstCenter;
layout(location=1) in vec2 aInstSizeAngle;
layout(location=2) in vec4 aInstColor;
layout(location=3) in vec3 aInstUV;      // xy = frame UV offset, z = frame UV scale (1/rows)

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
    vec2 corner[4] = vec2[4](vec2(-0.5,0.5), vec2(-0.5,-0.5), vec2(0.5,-0.5), vec2(0.5,0.5));
    vec2 quv[4]    = vec2[4](vec2(0.0,0.0), vec2(0.0,1.0),  vec2(1.0,1.0),  vec2(1.0,0.0));
    int  ci = gl_VertexIndex;
    float ca = cos(aInstSizeAngle.y), sa = sin(aInstSizeAngle.y);
    vec2 b = corner[ci];
    vec2 rot = vec2(b.x*ca - b.y*sa, b.x*sa + b.y*ca) * aInstSizeAngle.x;
    // world=view=identity are set for particles, so this is effectively uProj * viewPos.
    gl_Position = uProj * uView * uWorld * vec4(aInstCenter + vec3(rot, 0.0), 1.0);
    gl_Position.y = -gl_Position.y;
    vDiffuse = aInstColor.bgra;
    vSpecular = vec4(0.0);
    vTexCoord0 = vec4(aInstUV.xy + quv[ci] * aInstUV.z, 0.0, 0.0);   // per-instance animation frame sub-rect
    vTexCoord1 = vec4(0.0); vTexCoord2 = vec4(0.0); vTexCoord3 = vec4(0.0);
    vFogFactor = 1.0;
    vGenTexCoord = vec2(0.0);
    vWaterDepth = 0.0; vWaterDeep = 0.0; vWaterMinOp = 0.0;
    vSoftViewZ = 0.0;
}
