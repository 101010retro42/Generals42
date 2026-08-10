/*
**	Command & Conquer Generals Zero Hour(tm) — native Linux/Android port
**	RHI (Rendering Hardware Interface)
**
**	This program is free software: you can redistribute it and/or modify it under the
**	terms of the GNU General Public License as published by the Free Software Foundation,
**	either version 3 of the License, or (at your option) any later version.
*/

// =============================================================================
// rhi.h — Rendering Hardware Interface
//
// A small, explicit (Vulkan/Metal/WebGPU-shaped) abstraction that decouples the W3D
// engine from any single GPU API. The sole backend today is native Vulkan
// (rhi/vulkan/rhi_vulkan.cpp); D3D8→DXVK and GLES 3.0 backends existed during the port
// and were deleted once Vulkan reached parity.
//
// Design pillars (do not casually break these):
//   * Explicit, not a GL state machine: state that changes shaders/fixed pipeline bakes
//     into a Pipeline (PSO); per-draw values are uniforms/bindings. That shape relaxed
//     cheaply onto the GL-style backends the port also carried; the reverse (a loose
//     interface sitting on Vulkan) is the hard direction, so keep this one explicit.
//   * ZH is ~95% fixed-function: PipelineDesc carries the fixed-function shape, which
//     selects the prebuilt fixed-function shader variant (rhi/shaders/ff*, mapped by
//     rhi/common/ffshader_gen.h).
//   * Backend-agnostic enums; the engine's D3D8 enums are translated at the wrapper boundary.
// =============================================================================

#pragma once

#include <cstdint>
#include <cstddef>

namespace Rhi {

// ---- Opaque typed handles (id == 0 is the null/invalid handle) ---------------
struct BufferHandle   { uint32_t id = 0; explicit operator bool() const { return id != 0; } };
struct TextureHandle  { uint32_t id = 0; explicit operator bool() const { return id != 0; } };
// Reserved TextureHandle id: the scene-depth snapshot taken by CaptureSceneDepth(). Bind it with
// SetTexture to sample scene depth in a programmable effect (soft particles). Never a real texture id.
constexpr uint32_t kSceneDepthTextureId = 0xFFFFFFF0u;
// Reserved BufferHandle ids: the per-frame dynamic-geometry ARENA (Retro42). Instead of the small
// D3D8-style shared wrap ring + a per-draw snapshot copy, the engine reserves space in the backend's
// large per-frame-in-flight transient ring (AllocDynamicVB/IB) and writes geometry straight into it
// via Map(); binding one of these ids resolves to the current frame's ring so the draw reads the data
// with no copy. Never real buffer ids.
constexpr uint32_t kDynArenaVBId = 0xFFFFFFE0u;
constexpr uint32_t kDynArenaIBId = 0xFFFFFFE1u;
struct SamplerHandle  { uint32_t id = 0; explicit operator bool() const { return id != 0; } };
struct ShaderHandle   { uint32_t id = 0; explicit operator bool() const { return id != 0; } };
struct PipelineHandle { uint32_t id = 0; explicit operator bool() const { return id != 0; } };

// ---- Backend-agnostic enums (translated from D3D8 in the wrapper boundary) ----
enum class Backend     { Vulkan };   // Vulkan-only (D3D8/DXVK + GLES3 retired)
enum class Format      { Unknown, RGBA8, BGRA8, R5G6B5, A8, L8, DXT1, DXT3, DXT5, D24S8, D32F,
                         // Vertex-attribute component types (float positions/normals/texcoords).
                         // Carried in VertexLayout so the backend knows each attr's size; BGRA8 is
                         // reused for D3DCOLOR vertex colors (4xU8 normalized, .bgra in the shader).
                         Float1, Float2, Float3, Float4 };
enum class Topology    { TriangleList, TriangleStrip, LineList, PointList };
enum class IndexType   { U16, U32 };
enum class BufferUsage { Vertex, Index, Uniform, Storage };   // Storage = SSBO (GPU-skinning palettes; compute-skinning I/O)
enum class ShaderStage { Vertex, Pixel };
enum class BlendFactor { Zero, One, SrcAlpha, InvSrcAlpha, SrcColor, InvSrcColor,
                         DstColor, InvDstColor, DstAlpha, InvDstAlpha };
enum class BlendOp     { Add, Subtract, RevSubtract, Min, Max };
enum class CompareFunc { Never, Less, LEqual, Equal, GEqual, Greater, NotEqual, Always };
enum class CullMode    { None, Front, Back };
enum class FillMode    { Solid, Wireframe };
enum class Filter      { Nearest, Linear, Anisotropic };
enum class AddressMode { Wrap, Clamp, Mirror, Border };

// Fixed-function texture-stage op (subset DX8 uses; drives the generated shader)
enum class TexOp   { Disable, SelectArg1, SelectArg2, Modulate, Modulate2x, Add,
                     AddSigned, AddSmooth, Subtract, BlendTexAlpha, BlendCurrentAlpha, Dot3 };
enum class TexArg  { Diffuse, Current, Texture, TFactor, Specular };
enum class StencilOp     { Keep, Zero, Replace, IncrSat, DecrSat, Invert, Incr, Decr };  // shadows
enum class MaterialSource{ Material, VertexColor1, VertexColor2 };                        // D3DMCS_*

// ---- Resource descriptors ----------------------------------------------------
struct BufferDesc  { size_t size = 0; BufferUsage usage = BufferUsage::Vertex;
                     bool dynamic = false; const void* initialData = nullptr; };
struct TextureDesc { uint32_t width = 0, height = 0, mipLevels = 1;
                     Format format = Format::RGBA8; bool renderTarget = false;
                     const void* initialData = nullptr;
                     // The engine's exact source format (WW3DFormat) so the backend can pick the
                     // precise upload (sized format + swizzle + compression) that the coarse Format
                     // enum can't express. 0 => use `format`. Vulkan reads it in MapVkFormat.
                     uint32_t nativeFormat = 0; };
struct SamplerDesc { Filter minF = Filter::Linear, magF = Filter::Linear, mipF = Filter::Linear;
                     AddressMode addrU = AddressMode::Wrap, addrV = AddressMode::Wrap, addrW = AddressMode::Wrap;
                     uint32_t maxAnisotropy = 1;
                     // When false, sample only mip 0 (D3DTSS_MIPFILTER=NONE). The projected shadow decals set
                     // this so their soft blob isn't mip-blurred into long streaks when minified on slopes.
                     bool mipmap = true; };

// One vertex attribute (built from the FVF code)
struct VertexAttr   { uint32_t location = 0; Format format = Format::Unknown;
                      uint32_t offset = 0; uint32_t stream = 0; };
struct VertexLayout { VertexAttr attrs[16]; uint32_t count = 0; uint32_t stride[2] = {0, 0};
                      // Per-stream vertex-input rate: false = per-vertex, true = per-instance (for
                      // instanced billboards, e.g. particles). Vulkan maps true to
                      // VK_VERTEX_INPUT_RATE_INSTANCE.
                      bool instanced[2] = {false, false};
                      // The D3D8 FVF code the engine still speaks. Draws bind by attr location, but
                      // the backend reads the FVF to derive a layout when `attrs` is empty and to
                      // spot pre-transformed (RHW) vertices. Set by the wrapper when it knows the FVF.
                      uint32_t fvf = 0; };

// One fixed-function texture stage (PSO-relevant: the OPS; textures are bound separately)
struct TexStageOps { TexOp  colorOp = TexOp::Disable, alphaOp = TexOp::Disable;
                     TexArg colorArg1 = TexArg::Texture, colorArg2 = TexArg::Current;
                     TexArg alphaArg1 = TexArg::Texture, alphaArg2 = TexArg::Current;
                     uint32_t texCoordIndex = 0;
                     // Fixed-function texcoord generation: when true the stage ignores the vertex
                     // texcoords and computes uv = (texMatrix * view * world * pos).xy — D3D's
                     // D3DTSS_TCI_CAMERASPACEPOSITION + a texture-transform matrix. Used by the terrain
                     // cloud/lightmap pass (planar-projected noise). The matrix is DrawConstants.texMatrix.
                     bool     texGenCameraSpace = false; };

// ---- The pipeline: everything that bakes a shader / fixed pipeline state -----
struct PipelineDesc {
    VertexLayout vertexLayout;
    Topology     topology = Topology::TriangleList;

    // Programmable path (water/filters/trees). If both null => fixed-function, and the
    // generator builds a shader from the fixed-function fields below.
    ShaderHandle vs, ps;

    // Blend
    bool        blendEnable = false;
    BlendFactor srcBlend = BlendFactor::One, dstBlend = BlendFactor::Zero;
    BlendOp     blendOp   = BlendOp::Add;
    uint32_t    colorWriteMask = 0xF;       // RGBA bits

    // Depth
    bool        depthTest = true, depthWrite = true;
    CompareFunc depthFunc = CompareFunc::LEqual;
    float       depthBias = 0.0f;           // D3DRS_ZBIAS (terrain/decal layering)

    // Stencil (shadows). stencilRef may be promoted to dynamic later.
    bool        stencilEnable = false;
    CompareFunc stencilFunc = CompareFunc::Always;
    StencilOp   stencilFail = StencilOp::Keep, stencilDepthFail = StencilOp::Keep, stencilPass = StencilOp::Keep;
    uint32_t    stencilRef = 0, stencilReadMask = 0xFF, stencilWriteMask = 0xFF;

    // Raster
    CullMode cull = CullMode::Back;
    FillMode fill = FillMode::Solid;

    // Alpha test (no fixed-function equivalent in Vulkan — emulated via discard in the shader)
    bool        alphaTestEnable = false;
    CompareFunc alphaFunc = CompareFunc::Always;
    uint32_t    alphaRef = 0;               // 0..255 reference value

    // Point sprites (particles / snow)
    bool        pointSpriteEnable = false;
    bool        pointScaleEnable  = false;

    // User clip plane (water reflection clipping) — plane values go in DrawConstants
    bool        clipPlaneEnable = false;

    // Fixed-function shape (ignored when vs/ps set): drives the generated shader
    TexStageOps stages[8];
    uint32_t    activeStageCount = 0;
    bool        lightingEnable = false;
    bool        specularEnable = false;
    bool        normalizeNormals = false;
    uint32_t    lightCount = 0;             // 0..4
    bool        fogEnable = false;
    // Convert the final fragment colour to luminance (greyscale). Retail did this with a
    // DOT3/MULTIPLYADD texture-combiner trick set raw on the device (Render2DClass::Render); the
    // fixed-function shader can't replicate that combiner, so this flag drives an explicit conversion.
    // Used for disabled UI cameos (build icons, general powers) which must render greyed-out.
    bool        grayscale = false;
    MaterialSource diffuseSource = MaterialSource::Material,
                   ambientSource = MaterialSource::Material,
                   emissiveSource = MaterialSource::Material;

    // Tree/foliage wind sway (replaces the D3D Trees.vso vertex shader, which can't load on the RHI).
    // When set, the vertex stage displaces each vertex horizontally by DrawConstants.treeSway[swayType]
    // scaled by its height above the tree base: swayType is in aNormal.x, baseZ in aNormal.z.
    bool        treeSway = false;

    // Instanced particle billboards. When set, the fixed-function vertex stage IGNORES the normal
    // FVF attributes and instead reads per-instance data (center in view space, size+angle, color) from
    // an instance-rate stream, expanding a unit quad from gl_VertexIndex — GPU billboard expansion
    // instead of the CPU 4-vert expansion. Fragment stage is unchanged (tex x diffuse).
    bool        particleInstanced = false;

    // Per-pixel water soft edge. The flat water draw passes a normalized depth
    // (waterZ - terrainHeight)/transparentDepth per-vertex in the unused normal.z; when this is set the
    // fragment shader multiplies the water alpha by clamp(depth,0,1). Doing the clamp per-pixel (instead
    // of folding it into the vertex alpha) stops the shore transition from faceting across the coarse
    // water mesh triangles — matching the per-pixel water shader of the DXVK reference build the port
    // was measured against back when D3D8/DXVK still ran.
    bool        waterDepthMode = false;
    bool        softDepthMode = false;   // fade alpha near depth contact (soft alpha particles)

    // GPU vertex skinning (Retro42). When set, the vertex stage reads a per-vertex bone index
    // (R16_UINT at location 8) and a per-object bone-matrix palette (dynamic UBO binding 10), and deforms
    // position+normal by palette[boneIdx] BEFORE the normal transform/lighting/texgen/fog — replacing the
    // CPU deform (single-bone RIGID skinning: one matrix, no weights). The rest-pose VB (position/normal/
    // boneIdx/uv/diffuse) is static and uploaded once per model. Fixed-function otherwise unchanged.
    bool        skinningEnabled = false;
    // GPU skinning Phase 2 — INSTANCED. All same-model visible skins draw in ONE instanced call; each
    // instance's bone palette lives in a per-frame texel buffer (binding 11), row = baseRow + gl_InstanceIndex
    // (baseRow is a vertex push constant). The VS texelFetches the palette instead of the UBO (binding 10).
    // Implies skinningEnabled semantics (rest stream 0 + bone-index stream 1). Collapses per-model draws.
    bool        skinningInstanced = false;
    // GPU COMPUTE skinning Phase 3 — VERTEX PULL (GENERALSX_GPUSKIN=3). The deform ran in a compute pre-pass
    // (ComputeSkinDispatch) that wrote every instance's deformed vertices into a per-frame output SSBO (binding
    // 12), 12 floats/vertex. This variant has NO vertex-input attributes: the VS reads its vertex straight from
    // outBuf[uOutBase + gl_InstanceIndex*uVertCount + gl_VertexIndex] (world = identity, verts already in world
    // space), then runs the normal fixed-function lighting/texgen/fog. One instanced draw per model, like
    // skinningInstanced, but the palette fetch/deform is gone from the VS.
    bool        skinningVertexPull = false;
};

// ---- Dynamic per-draw values (uniforms) supplied as a typed block ------------
struct DrawConstants {                       // -> the per-draw uniform buffer
    float world[16], view[16], proj[16];
    float materialDiffuse[4], materialAmbient[4], materialEmissive[4], materialSpecular[4];
    float materialPower = 0.0f;
    float textureFactor[4] = {1, 1, 1, 1};   // D3DRS_TEXTUREFACTOR (TexArg::TFactor)
    float clipPlane[4] = {0, 0, 0, 0};       // when PipelineDesc.clipPlaneEnable
    float fogColor[4] = {0, 0, 0, 0}; float fogStart = 0.0f, fogEnd = 1.0f;
    float pointSize = 1.0f, pointScaleA = 1.0f, pointScaleB = 0.0f, pointScaleC = 0.0f;
    // Fixed-function directional lighting (used when PipelineDesc.lightingEnable + a vertex normal).
    float globalAmbient[4] = {0, 0, 0, 1};   // D3DRS_AMBIENT
    float lightDir[4][4]   = {};             // per light: xyz = unit direction TOWARD the light
    float lightDiffuse[4][4] = {};           // per light: rgb diffuse color
    // Texture-transform matrix for stages with texGenCameraSpace (terrain cloud/lightmap). Identity
    // by default; D3D row-major like world/view/proj.
    float texMatrix[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    // Tree sway wave vectors, indexed by swayType (aNormal.x): [0] = no sway, [1..MAX_SWAY_TYPES] =
    // the per-type wind offset for this frame. Used only when PipelineDesc.treeSway is set.
    float treeSway[11][4] = {};
    // xy = uv offset applied to texgen stages AFTER the first one (which owns texMatrix). Carries the
    // cloud->lightmap scroll difference so one draw can sample both planar noise projections.
    float texGenDelta[4] = {0, 0, 0, 0};
};

struct ClearParams { bool color = true, depthStencil = true;
                     float rgba[4] = {0, 0, 0, 0}; float depth = 1.0f; uint32_t stencil = 0; };

struct DeviceConfig { void* nativeWindow = nullptr; uint32_t width = 0, height = 0; bool vsync = true;
                      // Unused hook left from the deleted GLES backend, whose EndFrame had to call
                      // back into the windowing layer (SDL_GL_SwapWindow) to swap buffers. Vulkan
                      // presents its own swapchain, so nothing sets this today.
                      void (*present)(void* user) = nullptr; void* presentUser = nullptr;
                      // The windowing layer (SDL) supplies the required instance extensions + a
                      // surface-creation callback, since the RHI Vulkan TU can't call SDL. Kept opaque (void*/uint64_t) so this header needs no
                      // Vulkan include: `instance` is a VkInstance passed as void*; the callback returns
                      // the VkSurfaceKHR handle as uint64_t (0 = failure), transported by value.
                      const char* const* vkInstanceExtensions = nullptr;
                      uint32_t           vkInstanceExtensionCount = 0;
                      uint64_t (*vkCreateSurface)(void* instance, void* user) = nullptr;
                      void*      vkCreateSurfaceUser = nullptr; };

// ---- The device: one abstract interface, implemented by the Vulkan backend ----
class IDevice {
public:
    virtual ~IDevice() = default;

    // lifecycle / caps
    virtual bool    Init(const DeviceConfig&) = 0;
    virtual void    Shutdown() = 0;
    virtual Backend GetBackend() const = 0;
    virtual void    OnResize(uint32_t w, uint32_t h) = 0;   // swapchain recreate / Android context-loss hook

    // resources
    virtual BufferHandle   CreateBuffer(const BufferDesc&) = 0;
    virtual void           UpdateBuffer(BufferHandle, const void* data, size_t size, size_t dstOffset) = 0;
    // Direct CPU write access to buffer storage — the engine's Lock/Unlock model, so the
    // VertexBuffer/IndexBuffer lock classes can write straight into RHI-owned storage with no
    // extra copy (vs UpdateBuffer's copy-in). Map returns a writable pointer for
    // [offset, offset+size) (nullptr on failure); `discard` orphans the old contents for
    // per-frame dynamic ring buffers (the engine's D3DLOCK_DISCARD semantics). Unmap
    // commits. One outstanding map per buffer.
    virtual void*          Map(BufferHandle, size_t offset, size_t size, bool discard) = 0;
    virtual void           Unmap(BufferHandle) = 0;
    virtual void           Destroy(BufferHandle) = 0;
    // Marks the engine's SHARED transient ring buffers (_DynamicDX8VertexBuffer/_DynamicDX8IndexBuffer):
    // their allocation offset wraps to 0 mid-frame, so a deferred backend like Vulkan must snapshot
    // each draw's range at record time. Private buffers — even dynamic ones like the terrain heightmap
    // VB — must NOT be flagged: they are rewritten in place, not wrap-allocated, and per-draw
    // snapshotting them amplifies demand catastrophically (~32MB/frame on island maps). The interface
    // default is a no-op: only a deferred backend needs the hint.
    virtual void           SetBufferRingHint(BufferHandle, bool /*isSharedRing*/) {}
    // Per-frame dynamic-geometry ARENA (Retro42). Reserve `vertCount` verts (stride bytes each) /
    // `idxCount` U16 indices in the backend's large per-frame transient ring and return the offset
    // (in verts / indices) to use as baseVertex / firstIndex, after Map()-ing kDynArenaVBId/IBId at
    // offset*stride / offset*2 and writing the geometry there. Returns 0xFFFFFFFF when the arena is
    // unsupported (default) or full this frame — the caller then falls back to the shared wrap ring
    // (which the backend protects with the legacy per-draw snapshot). Only valid inside a frame.
    virtual uint32_t       AllocDynamicVB(uint32_t /*vertCount*/, uint32_t /*stride*/) { return 0xFFFFFFFFu; }
    virtual uint32_t       AllocDynamicIB(uint32_t /*idxCount*/) { return 0xFFFFFFFFu; }
    virtual TextureHandle  CreateTexture(const TextureDesc&) = 0;
    virtual void           UpdateTexture(TextureHandle, uint32_t mip, const void* data, size_t size) = 0;
    virtual void           Destroy(TextureHandle) = 0;
    virtual SamplerHandle  CreateSampler(const SamplerDesc&) = 0;
    virtual void           Destroy(SamplerHandle) = 0;
    virtual ShaderHandle   CreateShader(ShaderStage, const void* code, size_t size) = 0; // SPIR-V
    virtual void           Destroy(ShaderHandle) = 0;
    virtual PipelineHandle CreatePipeline(const PipelineDesc&) = 0;   // bakes the Vulkan PSO (cached by desc)
    virtual void           Destroy(PipelineHandle) = 0;

    // frame
    virtual void BeginFrame() = 0;
    virtual void EndFrame() = 0;                                      // present
    virtual void SetRenderTarget(TextureHandle color, TextureHandle depth) = 0;  // null,null => backbuffer

    // Snapshot the scene depth buffer into an internal sampleable texture (for depth-aware effects,
    // e.g. soft particles). Returns true if the snapshot is available this frame; bind it with
    // SetTexture(slot, TextureHandle{kSceneDepthTextureId}). The interface default reports it missing.
    virtual bool CaptureSceneDepth() { return false; }
    virtual void Clear(const ClearParams&) = 0;
    virtual void SetViewport(int x, int y, int w, int h, float minZ = 0.0f, float maxZ = 1.0f) = 0;

    // draw state (stateful surface over the explicit core; mirrors how the engine calls)
    virtual void SetPipeline(PipelineHandle) = 0;
    virtual void SetVertexBuffer(uint32_t stream, BufferHandle, uint32_t offset) = 0;
    virtual void SetIndexBuffer(BufferHandle, IndexType) = 0;
    virtual void SetTexture(uint32_t slot, TextureHandle, SamplerHandle) = 0;
    virtual void SetConstants(const DrawConstants&) = 0;             // per-draw uniforms
    virtual void SetUserConstants(ShaderStage, const void* data, size_t size) = 0; // programmable effects
    // GPU skinning (Retro42): upload this object's bone-matrix palette for the next skinned draw(s).
    // `data` is an array of 4x4 matrices (row-major, same convention as DrawConstants.world), bound as a
    // dynamic UBO at binding 10 and indexed by the per-vertex bone index. Default no-op (skinning unused).
    virtual void SetBonePalette(const void* /*data*/, size_t /*bytes*/) {}
    // GPU skinning Phase 2 (instanced): append `instanceCount` bone palettes (each 64 mat4, row-major)
    // contiguously into the per-frame bone texel buffer and return the base row; the instanced VS reads
    // row = baseRow + gl_InstanceIndex. Returns 0xFFFFFFFF if it doesn't fit this frame. The base row is
    // latched internally and pushed as a vertex constant by DrawIndexedInstanced.
    virtual uint32_t SetBonePalettesInstanced(const void* /*mats*/, uint32_t /*instanceCount*/) { return 0xFFFFFFFFu; }
    // Zero-copy variant: reserve `instanceCount` contiguous palette slots (64 mat4 each) in the per-frame bone
    // SSBO and return a WRITE pointer to slot 0 so the engine builds palettes straight into GPU-visible memory
    // (no intermediate scratch, no zero-fill of unused bone rows, no upload copy). `baseRow` is set to the base
    // row (also latched for the next DrawIndexedInstanced) or 0xFFFFFFFF; returns nullptr if it won't fit this
    // frame. Each slot is 64*16 floats; write only the used rows — the shader never indexes past a bone's pivot
    // count. The interface default reserves nothing.
    virtual float* ReserveBonePalettesInstanced(uint32_t /*instanceCount*/, uint32_t& baseRow) { baseRow = 0xFFFFFFFFu; return nullptr; }
    // Indexed instanced draw (skinned models): `indexCount` indices, `instanceCount` instances.
    virtual void DrawIndexedInstanced(uint32_t /*indexCount*/, uint32_t /*instanceCount*/, uint32_t /*startIndex*/, int32_t /*baseVertex*/) {}
    // GPU COMPUTE skinning (Retro42, GENERALSX_GPUSKIN=3). Reserve vertCount*instanceCount deformed
    // vertices in the backend's per-frame output SSBO and QUEUE a compute dispatch that deforms the model's
    // rest SSBO (restSSBO, the 12-float/vertex layout from Get_Skinned_Rest_SSBO) by the instanced bone
    // palettes — already uploaded via SetBonePalettesInstanced, indexed from baseRow — into that region. The
    // queued dispatches are recorded into a separate compute command buffer submitted BEFORE the frame's
    // graphics work with a compute->vertex-shader barrier, so the vertex-pull draw reads finished data.
    // Returns the base vertex offset into the output SSBO (latched for the next vertex-pull
    // DrawIndexedInstanced) or 0xFFFFFFFF if it doesn't fit this frame (the caller then skips the draw).
    // The interface default dispatches nothing.
    virtual uint32_t ComputeSkinDispatch(BufferHandle /*restSSBO*/, uint32_t /*vertCount*/, uint32_t /*instanceCount*/, uint32_t /*baseRow*/) { return 0xFFFFFFFFu; }

    // draw (the flush point — equivalent to Apply_Render_State_Changes + DrawIndexedPrimitive)
    // minVertexIndex/vertexCount are the engine's D3D8-era vertex-range hint. Vulkan does not trust
    // them (the water grid under-reports the range); it scans the indices when it needs the span.
    virtual void DrawIndexed(uint32_t indexCount, uint32_t startIndex, int32_t baseVertex,
                             uint32_t minVertexIndex = 0, uint32_t vertexCount = 0) = 0;
    virtual void Draw(uint32_t vertexCount, uint32_t startVertex) = 0;
    // Instanced non-indexed draw: `vertexCount` verts (typically generated in the shader from
    // gl_VertexIndex — e.g. a 6-vertex quad) drawn `instanceCount` times, with per-instance data
    // supplied as an instance-rate vertex stream (VertexLayout.instanced[stream]=true). Used for
    // particle billboards (GPU quad-expansion instead of CPU 4-vert expansion). The interface
    // default draws nothing.
    virtual void DrawInstanced(uint32_t vertexCount, uint32_t instanceCount, uint32_t startVertex = 0) {}

    // Instanced particle draw with a transient per-instance buffer managed by the backend. Copies
    // `instanceCount` records of `instanceStride` bytes into a per-frame ring, binds it as an
    // instance-rate stream, and draws a 6-vertex quad `instanceCount` times. The caller sets the
    // pipeline (particleInstanced) + constants + textures first. The interface default draws nothing.
    virtual void DrawParticlesInstanced(const void* instanceData, uint32_t instanceStride, uint32_t instanceCount) {}

    // Immediate-mode draw from a user pointer (no bound vertex/index buffer). Equivalent to
    // D3D8 DrawPrimitiveUP — for small one-off draws (UI overlays, debug, screen-space quads)
    // where building a vertex buffer isn't worth it. `layout` supplies the stride (and the FVF
    // the layout is derived from); the data is streamed through a transient buffer. The caller
    // sets render state beforehand (this does NOT apply a PipelineDesc), mirroring how the
    // engine's DrawPrimitiveUP callers already set state by hand.
    virtual void DrawUserPrimitives(const VertexLayout& layout, Topology topology,
                                    const void* vertexData, uint32_t vertexCount) = 0;

    // Non-indexed draw from a bound-on-the-spot vertex buffer with explicit topology, without
    // requiring a bound PipelineDesc. For self-managed effect renderers (e.g. snow point
    // sprites) that stream into their own dynamic buffer and set render state by hand. The
    // caller has set all state beforehand; this only binds the stream + vertex format and draws.
    virtual void DrawBufferPrimitives(BufferHandle vb, const VertexLayout& layout,
                                      Topology topology, uint32_t startVertex,
                                      uint32_t vertexCount) = 0;

    // Indexed sibling of DrawBufferPrimitives: non-pipeline indexed draw from caller-owned
    // vertex+index buffers. For self-managed effect renderers (shadows) that stream their own
    // buffers and set state by hand. Params map 1:1 to D3D8 SetIndices(baseVertexIndex) +
    // DrawIndexedPrimitive(minIndex, numVertices, startIndex, primCount).
    virtual void DrawIndexedBufferPrimitives(BufferHandle vb, BufferHandle ib,
                                             const VertexLayout& layout, Topology topology,
                                             uint32_t baseVertexIndex, uint32_t minIndex,
                                             uint32_t numVertices, uint32_t startIndex,
                                             uint32_t primCount) = 0;
};

// ---- Device creation (`backend` is vestigial: Vulkan is the only implementation) ----
IDevice* CreateDevice(Backend backend);
void     DestroyDevice(IDevice*);

} // namespace Rhi
