//  Fixed-function fragment shader — one source compiled per stage count (ff_sN.frag.spv).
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

// FIXED-FUNCTION fragment shader — the build-time replacement for the generated ubershader's
// fragment half (docs/spirv-precompile-plan.md §6). One source, compiled 9x by
// tools/compile_shaders.sh with -DMAX_STAGES=0..8 into spv/ff_sN.frag.spv; BuildPipeline picks the
// module by desc.activeStageCount and supplies everything else as specialization constants, so any
// PipelineDesc the game's art data produces is expressible — no shader survey, no fixture, no miss.
//
// Behaviour contract: EXACTLY ffshader_gen.cpp's fragment output (which remains, compiled nowhere,
// as the golden reference until step 6). The §10 traps reproduced here:
//  - the stage chain stops at the first FULLY disabled stage (colour AND alpha) — a stage may
//    disable colour yet keep a live alphaOp (GLA stealth decal), see the `live` chain;
//  - TexOp subset: AddSigned/Subtract/BlendCurrentAlpha/Dot3 fall through to arg1 (shipped
//    behaviour — the switch defaults reproduce it); alpha additionally treats AddSmooth as arg1;
//  - alpha-test Equal/NotEqual use a 0.001 epsilon;
//  - BlendTexAlpha's blend factor samples at the stage's TEXCOORD uv even when the stage's colour
//    uv comes from texgen;
//  - binding 8 is BOTH texture stage 7 and the soft-depth snapshot (SC_SOFT is only ever set with
//    activeStageCount <= 7, enforced by the generator gate reproduced in BuildPipeline).
//
// Spec-constant IDs — keep in sync with FillFFSpecInfo (rhi_vulkan.cpp), a mismatch is a silent
// wrong-render:
//   5 fogEnable   6 alphaFunc (CompareFunc; Always=7 == alpha test off)   7 alphaRef (float 0..1)
//   8 grayscale   10 waterDepth (already gated && hasNormal)   11 softDepth (gated && stages<=7)
//   per stage i: 16+i colorOp | 24+i colorArg1 | 32+i colorArg2 | 40+i alphaOp | 48+i alphaArg1
//                56+i alphaArg2 | 64+i texCoordIndex (pre-clamped 0..3) | 72+i texGenCameraSpace
//   Enum encodings are the raw Rhi:: enum values (rhi.h): TexOp Disable=0 SelectArg1=1 SelectArg2=2
//   Modulate=3 Modulate2x=4 Add=5 AddSigned=6 AddSmooth=7 Subtract=8 BlendTexAlpha=9
//   BlendCurrentAlpha=10 Dot3=11; TexArg Diffuse=0 Current=1 Texture=2 TFactor=3 Specular=4;
//   CompareFunc Never=0 Less=1 LEqual=2 Equal=3 GEqual=4 Greater=5 NotEqual=6 Always=7.
#version 450

#ifndef MAX_STAGES
#define MAX_STAGES 8
#endif

// Must match the generated vertex shader's Constants block byte-for-byte (same descriptor).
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

layout(set=0, binding=1) uniform sampler2D uTex0;
layout(set=0, binding=2) uniform sampler2D uTex1;
layout(set=0, binding=3) uniform sampler2D uTex2;
layout(set=0, binding=4) uniform sampler2D uTex3;
layout(set=0, binding=5) uniform sampler2D uTex4;
layout(set=0, binding=6) uniform sampler2D uTex5;
layout(set=0, binding=7) uniform sampler2D uTex6;
layout(set=0, binding=8) uniform sampler2D uTex7;   // stage 7 OR the soft-depth snapshot

// Full varying interface — the generated VS always writes all of these (zeros when unused).
layout(location=0)  in vec4  vDiffuse;
layout(location=1)  in vec4  vSpecular;
layout(location=2)  in vec4  vTexCoord0;
layout(location=3)  in vec4  vTexCoord1;
layout(location=4)  in vec4  vTexCoord2;
layout(location=5)  in vec4  vTexCoord3;
layout(location=6)  in float vFogFactor;
layout(location=7)  in vec2  vGenTexCoord;
layout(location=8)  in float vWaterDepth;
layout(location=9)  in float vWaterDeep;
layout(location=10) in float vWaterMinOp;
layout(location=11) in float vSoftViewZ;
layout(location=0) out vec4 FragColor;

layout(constant_id=5)  const int   SC_FOG   = 0;
layout(constant_id=6)  const int   SC_AFUNC = 7;      // Always = alpha test off
layout(constant_id=7)  const float SC_AREF  = 0.0;
layout(constant_id=8)  const int   SC_GRAY  = 0;
layout(constant_id=10) const int   SC_WATER = 0;
layout(constant_id=11) const int   SC_SOFT  = 0;
layout(constant_id=16) const int SC_COP0 = 0;  layout(constant_id=17) const int SC_COP1 = 0;
layout(constant_id=18) const int SC_COP2 = 0;  layout(constant_id=19) const int SC_COP3 = 0;
layout(constant_id=20) const int SC_COP4 = 0;  layout(constant_id=21) const int SC_COP5 = 0;
layout(constant_id=22) const int SC_COP6 = 0;  layout(constant_id=23) const int SC_COP7 = 0;
layout(constant_id=24) const int SC_CA1_0 = 0; layout(constant_id=25) const int SC_CA1_1 = 0;
layout(constant_id=26) const int SC_CA1_2 = 0; layout(constant_id=27) const int SC_CA1_3 = 0;
layout(constant_id=28) const int SC_CA1_4 = 0; layout(constant_id=29) const int SC_CA1_5 = 0;
layout(constant_id=30) const int SC_CA1_6 = 0; layout(constant_id=31) const int SC_CA1_7 = 0;
layout(constant_id=32) const int SC_CA2_0 = 0; layout(constant_id=33) const int SC_CA2_1 = 0;
layout(constant_id=34) const int SC_CA2_2 = 0; layout(constant_id=35) const int SC_CA2_3 = 0;
layout(constant_id=36) const int SC_CA2_4 = 0; layout(constant_id=37) const int SC_CA2_5 = 0;
layout(constant_id=38) const int SC_CA2_6 = 0; layout(constant_id=39) const int SC_CA2_7 = 0;
layout(constant_id=40) const int SC_AOP0 = 0;  layout(constant_id=41) const int SC_AOP1 = 0;
layout(constant_id=42) const int SC_AOP2 = 0;  layout(constant_id=43) const int SC_AOP3 = 0;
layout(constant_id=44) const int SC_AOP4 = 0;  layout(constant_id=45) const int SC_AOP5 = 0;
layout(constant_id=46) const int SC_AOP6 = 0;  layout(constant_id=47) const int SC_AOP7 = 0;
layout(constant_id=48) const int SC_AA1_0 = 0; layout(constant_id=49) const int SC_AA1_1 = 0;
layout(constant_id=50) const int SC_AA1_2 = 0; layout(constant_id=51) const int SC_AA1_3 = 0;
layout(constant_id=52) const int SC_AA1_4 = 0; layout(constant_id=53) const int SC_AA1_5 = 0;
layout(constant_id=54) const int SC_AA1_6 = 0; layout(constant_id=55) const int SC_AA1_7 = 0;
layout(constant_id=56) const int SC_AA2_0 = 0; layout(constant_id=57) const int SC_AA2_1 = 0;
layout(constant_id=58) const int SC_AA2_2 = 0; layout(constant_id=59) const int SC_AA2_3 = 0;
layout(constant_id=60) const int SC_AA2_4 = 0; layout(constant_id=61) const int SC_AA2_5 = 0;
layout(constant_id=62) const int SC_AA2_6 = 0; layout(constant_id=63) const int SC_AA2_7 = 0;
layout(constant_id=64) const int SC_TC0 = 0;   layout(constant_id=65) const int SC_TC1 = 0;
layout(constant_id=66) const int SC_TC2 = 0;   layout(constant_id=67) const int SC_TC3 = 0;
layout(constant_id=68) const int SC_TC4 = 0;   layout(constant_id=69) const int SC_TC5 = 0;
layout(constant_id=70) const int SC_TC6 = 0;   layout(constant_id=71) const int SC_TC7 = 0;
layout(constant_id=72) const int SC_TG0 = 0;   layout(constant_id=73) const int SC_TG1 = 0;
layout(constant_id=74) const int SC_TG2 = 0;   layout(constant_id=75) const int SC_TG3 = 0;
layout(constant_id=76) const int SC_TG4 = 0;   layout(constant_id=77) const int SC_TG5 = 0;
layout(constant_id=78) const int SC_TG6 = 0;   layout(constant_id=79) const int SC_TG7 = 0;

vec2 tcSel(int t) {
    switch (t) {
    case 1: return vTexCoord1.xy;
    case 2: return vTexCoord2.xy;
    case 3: return vTexCoord3.xy;
    default: return vTexCoord0.xy;
    }
}
vec3 argRGB(int s, vec4 cur, vec4 tex) {
    switch (s) {
    case 0: return vDiffuse.rgb;
    case 1: return cur.rgb;
    case 2: return tex.rgb;
    case 3: return uTextureFactor.rgb;
    case 4: return vSpecular.rgb;
    default: return vec3(1.0);
    }
}
float argA(int s, vec4 cur, vec4 tex) {
    switch (s) {
    case 0: return vDiffuse.a;
    case 1: return cur.a;
    case 2: return tex.a;
    case 3: return uTextureFactor.a;
    case 4: return vSpecular.a;
    default: return 1.0;
    }
}
// TexOp switches. Cases NOT listed fall through to arg1 — that reproduces the generator's shipped
// fallback for AddSigned/Subtract/BlendCurrentAlpha/Dot3 (and, alpha-side, AddSmooth). Do not
// "complete" the enum here without a pixel plan.
vec3 opRGB(int op, vec3 a1, vec3 a2, float texA) {
    switch (op) {
    case 2: return a2;
    case 3: return a1 * a2;
    case 4: return clamp(a1 * a2 * 2.0, 0.0, 1.0);
    case 5: return clamp(a1 + a2, 0.0, 1.0);
    case 7: return clamp(a1 + a2 - a1 * a2, 0.0, 1.0);
    case 9: return mix(a2, a1, texA);
    default: return a1;
    }
}
float opA(int op, float a1, float a2, float texA) {
    switch (op) {
    case 2: return a2;
    case 3: return a1 * a2;
    case 4: return clamp(a1 * a2 * 2.0, 0.0, 1.0);
    case 5: return clamp(a1 + a2, 0.0, 1.0);
    case 9: return mix(a2, a1, texA);
    default: return a1;
    }
}

// One texture-combiner stage. `live` implements the generator's break-at-first-fully-disabled-stage
// chain; `tgSeen` implements its firstTexGen rule (the first texgen stage samples vGenTexCoord, any
// later one samples at + uTexGenDelta.xy — the terrain cloud+lightmap pair sharing one draw).
// All arguments are spec constants, so each pipeline folds to straight-line code.
#define STAGE(TEX, COP, CA1, CA2, AOP, AA1, AA2, TC, TG)                                   \
    live = live && !(COP == 0 && AOP == 0);                                                \
    if (live) {                                                                            \
        vec2 uvc = (TG != 0) ? (tgSeen ? vGenTexCoord + uTexGenDelta.xy : vGenTexCoord)    \
                             : tcSel(TC);                                                  \
        tgSeen = tgSeen || (TG != 0);                                                      \
        vec4 texc = texture(TEX, uvc);                                                     \
        float texa = texture(TEX, tcSel(TC)).a;                                            \
        if (COP != 0) current.rgb = opRGB(COP, argRGB(CA1, current, texc),                 \
                                               argRGB(CA2, current, texc), texa);          \
        if (AOP != 0) current.a   = opA(AOP, argA(AA1, current, texc),                     \
                                             argA(AA2, current, texc), texa);              \
    }

void main() {
    vec4 current = vDiffuse;
    bool live = true;
    bool tgSeen = false;
#if MAX_STAGES > 0
    STAGE(uTex0, SC_COP0, SC_CA1_0, SC_CA2_0, SC_AOP0, SC_AA1_0, SC_AA2_0, SC_TC0, SC_TG0)
#endif
#if MAX_STAGES > 1
    STAGE(uTex1, SC_COP1, SC_CA1_1, SC_CA2_1, SC_AOP1, SC_AA1_1, SC_AA2_1, SC_TC1, SC_TG1)
#endif
#if MAX_STAGES > 2
    STAGE(uTex2, SC_COP2, SC_CA1_2, SC_CA2_2, SC_AOP2, SC_AA1_2, SC_AA2_2, SC_TC2, SC_TG2)
#endif
#if MAX_STAGES > 3
    STAGE(uTex3, SC_COP3, SC_CA1_3, SC_CA2_3, SC_AOP3, SC_AA1_3, SC_AA2_3, SC_TC3, SC_TG3)
#endif
#if MAX_STAGES > 4
    STAGE(uTex4, SC_COP4, SC_CA1_4, SC_CA2_4, SC_AOP4, SC_AA1_4, SC_AA2_4, SC_TC4, SC_TG4)
#endif
#if MAX_STAGES > 5
    STAGE(uTex5, SC_COP5, SC_CA1_5, SC_CA2_5, SC_AOP5, SC_AA1_5, SC_AA2_5, SC_TC5, SC_TG5)
#endif
#if MAX_STAGES > 6
    STAGE(uTex6, SC_COP6, SC_CA1_6, SC_CA2_6, SC_AOP6, SC_AA1_6, SC_AA2_6, SC_TC6, SC_TG6)
#endif
#if MAX_STAGES > 7
    STAGE(uTex7, SC_COP7, SC_CA1_7, SC_CA2_7, SC_AOP7, SC_AA1_7, SC_AA2_7, SC_TC7, SC_TG7)
#endif

    // Per-pixel water soft edge (dest-alpha LUT parity): the ramp REPLACES alpha with
    // min(depth/rampDepth, minWaterOpacity); vWaterMinOp == 0 means the ramp is inactive for this
    // draw and the legacy multiply applies (vWaterDepth is 1 there, so alpha is unchanged).
    if (SC_WATER != 0) {
        if (vWaterMinOp > 0.0) current.a = min(clamp(vWaterDepth, 0.0, 1.0), vWaterMinOp);
        else current.a *= clamp(vWaterDepth, 0.0, 1.0);
    }

    // Alpha test (Equal/NotEqual keep the 0.001 epsilon; Always = off).
    switch (SC_AFUNC) {
    case 0: discard;
    case 1: if (current.a >= SC_AREF) discard; break;
    case 2: if (current.a > SC_AREF) discard; break;
    case 3: if (abs(current.a - SC_AREF) > 0.001) discard; break;
    case 4: if (current.a < SC_AREF) discard; break;
    case 5: if (current.a <= SC_AREF) discard; break;
    case 6: if (abs(current.a - SC_AREF) <= 0.001) discard; break;
    }

    if (SC_FOG != 0) current.rgb = mix(uFogColor.rgb, current.rgb, vFogFactor);

    // Soft alpha fade: linearize the scene-depth snapshot (bound at slot 7 / binding 8) with the
    // D3D projection terms and shrink alpha within 4.0 world units of the geometry behind.
    if (SC_SOFT != 0) {
        float dS = texelFetch(uTex7, ivec2(gl_FragCoord.xy), 0).r;
        float zA = uProj[2][2], zB = uProj[3][2];
        float zScene = zB / (dS - zA);
        current.a *= clamp((zScene - vSoftViewZ) / 4.0, 0.0, 1.0);
    }

    // Greyscale (disabled UI cameos): weights match the D3D8 DOT3 TFACTOR path.
    if (SC_GRAY != 0) current.rgb = vec3(dot(current.rgb, vec3(0.299, 0.587, 0.114)));

    FragColor = current;
}
