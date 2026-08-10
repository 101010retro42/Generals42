// FIXED-FUNCTION vertex shader, VERTEX-PULL family (GPU compute skinning phase 3, GPUSKIN=3):
// NO vertex-input attributes — the deform already ran in skin.comp, and this stage reads the
// deformed vertex straight from the output SSBO (binding 12, 12 floats/vertex), then runs the
// normal FF body (same transform chain as the other families). The
// synthesized vertex carries pos/normal/uv0/uv1/diffuse; specular and uv2/uv3 default like the
// standard family's dummies. Diffuse is a packed D3DCOLOR: unpackUnorm4x8 gives (B,G,R,A), and the
// shared downstream `.bgra` swizzle turns that into RGBA — no divergence from the other families.
#version 450
invariant gl_Position;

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
layout(std430, set=0, binding=12) readonly buffer SkinOut { float outv[]; };
layout(push_constant) uniform PC { vec4 uViewport; int uBoneBaseRow; uint uOutBase; uint uVertCount; } pc;

layout(constant_id=1)  const int SC_LIT      = 0;
layout(constant_id=2)  const int SC_NLIGHTS  = 0;
layout(constant_id=3)  const int SC_DIFF_VC  = 0;
layout(constant_id=4)  const int SC_AMB_VC   = 0;
layout(constant_id=5)  const int SC_FOG      = 0;
layout(constant_id=10) const int SC_WATER    = 0;
layout(constant_id=11) const int SC_SOFT     = 0;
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
    // Slots: [0..2] pos | [3..5] normal | [6] boneIdx (unused here) | [7..8] uv0 | [9..10] uv1 |
    // [11] packed D3DCOLOR diffuse bits.
    uint _svi = pc.uOutBase + uint(gl_InstanceIndex) * pc.uVertCount + uint(gl_VertexIndex);
    uint _sb = _svi * 12u;
    vec4 aPos = vec4(outv[_sb], outv[_sb+1u], outv[_sb+2u], 1.0);
    vec3 aNormal = vec3(outv[_sb+3u], outv[_sb+4u], outv[_sb+5u]);
    vec4 aDiffuse = unpackUnorm4x8(floatBitsToUint(outv[_sb+11u]));
    vec4 aSpecular = vec4(0.0);
    vec4 aTexCoord0 = vec4(outv[_sb+7u], outv[_sb+8u], 0.0, 0.0);
    vec4 aTexCoord1 = vec4(outv[_sb+9u], outv[_sb+10u], 0.0, 0.0);
    vec4 aTexCoord2 = vec4(0.0);
    vec4 aTexCoord3 = vec4(0.0);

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
