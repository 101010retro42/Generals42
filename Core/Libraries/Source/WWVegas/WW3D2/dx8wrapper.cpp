/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2025 Electronic Arts Inc.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

/***********************************************************************************************
 ***              C O N F I D E N T I A L  ---  W E S T W O O D  S T U D I O S               ***
 ***********************************************************************************************
 *                                                                                             *
 *                 Project Name : WW3D                                                         *
 *                                                                                             *
 *                     $Archive:: /Commando/Code/ww3d2/dx8wrapper.cpp                         $*
 *                                                                                             *
 *              Original Author:: Jani Penttinen                                               *
 *                                                                                             *
 *                      $Author:: Kenny Mitchell                                               *
 *                                                                                             *
 *                     $Modtime:: 08/05/02 1:27p                                              $*
 *                                                                                             *
 *                    $Revision:: 170                                                         $*
 *                                                                                             *
 * 06/26/02 KM Matrix name change to avoid MAX conflicts                                       *
 * 06/27/02 KM Render to shadow buffer texture support														*
 * 06/27/02 KM Shader system updates																				*
 * 08/05/02 KM Texture class redesign
 *---------------------------------------------------------------------------------------------*
 * Functions:                                                                                  *
 *   DX8Wrapper::_Update_Texture -- Copies a texture from system memory to video memory        *
 * - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - */

//#define CREATE_DX8_MULTI_THREADED
//#define CREATE_DX8_FPU_PRESERVE
#define WW3D_DEVTYPE D3DDEVTYPE_HAL

#if !defined(WINVER) || WINVER < 0x0500
#undef WINVER
#define WINVER 0x0500 // Required to access GetMonitorInfo in VC6.
#endif

#include "dx8wrapper.h"
#include "rhi/rhi.h"            // Retro42 — RHI integration; always on (the old GENERALSX_RHI gate is gone)
#include "rhi_spv_embedded.h"   // build-time SPIR-V for the hand-written shaders (rhi/shaders/, embedded by cmake/embed_spv.cmake)
#include <cstdlib>              // getenv, atoi
#include <cstdio>               // fopen/fwrite (capture harness)
#include <unistd.h>             // _exit (capture harness)
#include <vector>
// GeneralsX @build BenderAI 10/02/2026 - Need LoadLibrary/GetProcAddress/FreeLibrary for dynamic loading
#include "module_compat.h"
// GeneralsX @build felipebraz 16/02/2026 - Need dlerror() for dlopen() error reporting on Linux
#ifndef _WIN32
#include <dlfcn.h>
#endif
// GeneralsX @build BenderAI 10/02/2026 - Embedded browser Windows-only (requires COM LPDISPATCH)
#ifdef _WIN32
#include "dx8webbrowser.h"
#endif
#include <set>
#include <map>
#include "dx8fvf.h"
#include "dx8vertexbuffer.h"
#include "dx8indexbuffer.h"
#include "dx8renderer.h"
#include "ww3d.h"
#include "camera.h"
#include "WWLib/wwstring.h"
#include "WWMath/matrix4.h"
#include "vertmaterial.h"
#include "rddesc.h"
#include "lightenvironment.h"
#include "statistics.h"
#include "WWLib/registry.h"
#include "boxrobj.h"
#include "pointgr.h"
#include "render2d.h"
#include "sortingrenderer.h"
#include "shattersystem.h"
#include "light.h"
#include "assetmgr.h"
#include "textureloader.h"
#include "missingtexture.h"
#include "WWLib/thread.h"
#include <d3dx8core.h>
#include "WWMath/pot.h"
#include "WWDebug/wwprofile.h"
#include "WWLib/ffactory.h"
#include "dx8caps.h"
#include "formconv.h"
#include "dx8texman.h"
#include "WWLib/bound.h"
#include "WWLib/DbgHelpGuard.h"

#include "shdlib.h"

const int DEFAULT_RESOLUTION_WIDTH = 640;
const int DEFAULT_RESOLUTION_HEIGHT = 480;
const int DEFAULT_BIT_DEPTH = 32;
const int DEFAULT_TEXTURE_BIT_DEPTH = 16;
const D3DMULTISAMPLE_TYPE DEFAULT_MSAA = D3DMULTISAMPLE_NONE;

static D3DPRESENT_PARAMETERS _PresentParameters;

// --- Pillarbox: render game to offscreen RT, blit centered onto backbuffer ---
// GeneralsX @feature xxorza 15/04/2026 Unified pillarbox for fullscreen and windowed
DX8Wrapper::DisplaySizeFunc DX8Wrapper::s_getNativeDisplaySize = nullptr;
DX8Wrapper::DisplaySizeFunc DX8Wrapper::s_getWindowSize = nullptr;
bool DX8Wrapper::s_pillarboxEnabled = false;
bool DX8Wrapper::s_pillarboxActive = false;
int DX8Wrapper::s_bbW = 0;
int DX8Wrapper::s_bbH = 0;
int DX8Wrapper::s_dstX = 0;
int DX8Wrapper::s_dstY = 0;
int DX8Wrapper::s_dstW = 0;
int DX8Wrapper::s_dstH = 0;
float DX8Wrapper::s_pixelDensity = 1.0f;
IDirect3DTexture8* DX8Wrapper::s_offscreenTex = nullptr;
IDirect3DSurface8* DX8Wrapper::s_offscreenSurf = nullptr;
IDirect3DSurface8* DX8Wrapper::s_depthSurf = nullptr;
IDirect3DSurface8* DX8Wrapper::s_savedBackbuffer = nullptr;
IDirect3DSurface8* DX8Wrapper::s_savedDepth = nullptr;

void DX8Wrapper::Set_Display_Size_Provider(DisplaySizeFunc nativeSize, DisplaySizeFunc windowSize)
{
	s_getNativeDisplaySize = nativeSize;
	s_getWindowSize = windowSize;
}

bool DX8Wrapper::GetNativeDisplaySize(int& outW, int& outH, float& outDensity)
{
	return s_getNativeDisplaySize && s_getNativeDisplaySize(outW, outH, outDensity);
}

bool DX8Wrapper::GetWindowSize(int& outW, int& outH, float& outDensity)
{
	return s_getWindowSize && s_getWindowSize(outW, outH, outDensity);
}

void DX8Wrapper::Pillarbox_Cleanup()
{
	if (s_savedBackbuffer) { s_savedBackbuffer->Release(); s_savedBackbuffer = nullptr; }
	if (s_savedDepth) { s_savedDepth->Release(); s_savedDepth = nullptr; }
	if (s_depthSurf) { s_depthSurf->Release(); s_depthSurf = nullptr; }
	if (s_offscreenSurf) { s_offscreenSurf->Release(); s_offscreenSurf = nullptr; }
	if (s_offscreenTex) { s_offscreenTex->Release(); s_offscreenTex = nullptr; }
	s_pillarboxEnabled = false;
	s_pillarboxActive = false;
}

bool DX8Wrapper::Pillarbox_Setup(int gameW, int gameH)
{
	// Vulkan-only: pillarboxing was a D3D8 render-target-blit trick; the Vulkan swapchain presents
	// the backbuffer directly, so there is nothing to set up.
	(void)gameW; (void)gameH;
	return false;
}

void DX8Wrapper::Pillarbox_Begin()
{
	if (!s_pillarboxEnabled || !s_offscreenSurf || !s_depthSurf) return;
	// GeneralsX @bugfix GitHub Copilot 10/05/2026 Route pillarbox target switches through the DX8Wrapper cache so render-target size queries stay correct during the frame.
	Set_Render_Target(s_offscreenSurf, s_depthSurf);
	// GeneralsX @bugfix GitHub Copilot 10/05/2026 Pillarbox uses an offscreen target for presentation only and must not advertise the whole frame as an effect RTT pass.
	IsRenderToTexture = false;
	// GeneralsX @bugfix GitHub Copilot 27/04/2026 Ensure scene render uses game-resolution viewport on the offscreen RT.
	// Without this, a stale fullscreen-sized viewport can survive the target switch and crop/zoom into the top-left area.
	D3DVIEWPORT8 sceneViewport = {
		0,
		0,
		(DWORD)ResolutionWidth,
		(DWORD)ResolutionHeight,
		0.0f,
		1.0f
	};
	D3DDevice->SetViewport(&sceneViewport);
	// Clear the offscreen RT and its depth buffer. The Begin_Render clear targeted
	// the backbuffer before we switched, so without this the offscreen would carry
	// stale depth from the previous frame.
	D3DDevice->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL,
		0x00000000, 1.0f, 0);
	D3DDevice->SetRenderState(D3DRS_ZENABLE, TRUE);
	D3DDevice->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
	D3DDevice->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
	s_pillarboxActive = true;
}

void DX8Wrapper::Pillarbox_End()
{
	if (!s_pillarboxActive || !s_offscreenTex) return;
	s_pillarboxActive = false;

	// Restore backbuffer (still inside active scene)
	Set_Render_Target((IDirect3DSurface8 *)nullptr);
	IsRenderToTexture = false;

	// Blit offscreen texture centered onto backbuffer (fit rect cached in Pillarbox_Setup)
	D3DVIEWPORT8 vp = {0, 0, (DWORD)s_bbW, (DWORD)s_bbH, 0.0f, 1.0f};
	D3DDevice->SetViewport(&vp);
	D3DDevice->Clear(0, nullptr, D3DCLEAR_TARGET, 0x00000000, 1.0f, 0);

	// Use DX8Wrapper's cached state setters so the cache stays in sync — no invalidation needed.
	D3DDevice->SetTexture(0, s_offscreenTex);
	Set_DX8_Render_State(D3DRS_ZENABLE, FALSE);
	Set_DX8_Render_State(D3DRS_ZWRITEENABLE, FALSE);
	Set_DX8_Render_State(D3DRS_LIGHTING, FALSE);
	Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE, FALSE);
	Set_DX8_Render_State(D3DRS_ALPHATESTENABLE, FALSE);
	Set_DX8_Render_State(D3DRS_CULLMODE, D3DCULL_NONE);
	Set_DX8_Render_State(D3DRS_FOGENABLE, FALSE);
	Set_DX8_Render_State(D3DRS_STENCILENABLE, FALSE);
	Set_DX8_Render_State(D3DRS_COLORWRITEENABLE, 0xF);
	Set_DX8_Render_State(D3DRS_CLIPPING, FALSE);
	Set_DX8_Texture_Stage_State(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
	Set_DX8_Texture_Stage_State(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
	Set_DX8_Texture_Stage_State(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
	Set_DX8_Texture_Stage_State(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
	DWORD filterMode = (s_dstW == ResolutionWidth && s_dstH == ResolutionHeight)
		? D3DTEXF_POINT : D3DTEXF_LINEAR;
	Set_DX8_Texture_Stage_State(0, D3DTSS_MINFILTER, filterMode);
	Set_DX8_Texture_Stage_State(0, D3DTSS_MAGFILTER, filterMode);

	// D3D8 half-pixel offset: XYZRHW vertices need -0.5 for exact texel-to-pixel alignment
	float x0 = (float)s_dstX - 0.5f, y0 = (float)s_dstY - 0.5f;
	float x1 = (float)(s_dstX + s_dstW) - 0.5f, y1 = (float)(s_dstY + s_dstH) - 0.5f;
	struct BV { float x, y, z, rhw; float u, v; };
	BV quad[4] = {
		{x0, y0, 0, 1, 0, 0}, {x1, y0, 0, 1, 1, 0},
		{x0, y1, 0, 1, 0, 1}, {x1, y1, 0, 1, 1, 1},
	};
	D3DDevice->SetVertexShader(D3DFVF_XYZRHW | D3DFVF_TEX1);
	D3DDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(BV));
	D3DDevice->SetTexture(0, nullptr);
}

bool DX8Wrapper::Pillarbox_Get_Rect(int& x, int& y, int& w, int& h)
{
	if (!s_pillarboxEnabled) return false;
	x = (int)(s_dstX / s_pixelDensity);
	y = (int)(s_dstY / s_pixelDensity);
	w = (int)(s_dstW / s_pixelDensity);
	h = (int)(s_dstH / s_pixelDensity);
	return true;
}

// GeneralsX @bugfix GitHub Copilot 27/04/2026 Keep SDL-managed fullscreen swapchains aligned to the current window size until the native fullscreen transition finishes.
static void Resolve_Present_BackBuffer_Size(int gameW, int gameH, bool isWindowed, UINT& outW, UINT& outH)
{
	outW = (UINT)gameW;
	outH = (UINT)gameH;

#ifndef _WIN32
	if (!isWindowed) {
		int windowW = gameW;
		int windowH = gameH;
		float density = 1.0f;
		if (DX8Wrapper::GetWindowSize(windowW, windowH, density)) {
			outW = (UINT)windowW;
			outH = (UINT)windowH;
			return;
		}
	}
#endif

	if (!isWindowed) {
		int nativeW = 0;
		int nativeH = 0;
		float density = 1.0f;
		if (DX8Wrapper::GetNativeDisplaySize(nativeW, nativeH, density)) {
			outW = (UINT)nativeW;
			outH = (UINT)nativeH;
		}
	}
}

DX8FrameStatistics DX8Wrapper::FrameStatistics;
static DX8FrameStatistics LastFrameStatistics;

bool DX8Wrapper_IsWindowed = true;

// FPU_PRESERVE
int DX8Wrapper_PreserveFPU = 0;

/***********************************************************************************
**
** DX8Wrapper Static Variables
**
***********************************************************************************/

static HWND						_Hwnd															= nullptr;
bool								DX8Wrapper::IsInitted									= false;
bool								DX8Wrapper::_EnableTriangleDraw						= true;

int								DX8Wrapper::CurRenderDevice							= -1;
int								DX8Wrapper::ResolutionWidth							= DEFAULT_RESOLUTION_WIDTH;
int								DX8Wrapper::ResolutionHeight							= DEFAULT_RESOLUTION_HEIGHT;
int								DX8Wrapper::BitDepth										= DEFAULT_BIT_DEPTH;
int								DX8Wrapper::TextureBitDepth							= DEFAULT_TEXTURE_BIT_DEPTH;
bool								DX8Wrapper::IsWindowed									= false;
D3DFORMAT					DX8Wrapper::DisplayFormat	= D3DFMT_UNKNOWN;
D3DMULTISAMPLE_TYPE DX8Wrapper::MultiSampleAntiAliasing	= DEFAULT_MSAA;

// shader system additions KJM v
DWORD								DX8Wrapper::Vertex_Shader								= 0;
DWORD								DX8Wrapper::Pixel_Shader								= 0;

Vector4							DX8Wrapper::Vertex_Shader_Constants[MAX_VERTEX_SHADER_CONSTANTS];
Vector4							DX8Wrapper::Pixel_Shader_Constants[MAX_PIXEL_SHADER_CONSTANTS];

LightEnvironmentClass*		DX8Wrapper::Light_Environment							= nullptr;

DWORD								DX8Wrapper::Vertex_Processing_Behavior				= 0;
ZTextureClass*					DX8Wrapper::Shadow_Map[MAX_SHADOW_MAPS];

Vector3							DX8Wrapper::Ambient_Color;
// shader system additions KJM ^

bool								DX8Wrapper::world_identity;
unsigned							DX8Wrapper::RenderStates[256];
unsigned							DX8Wrapper::TextureStageStates[MAX_TEXTURE_STAGES][32];
IDirect3DBaseTexture8 *		DX8Wrapper::Textures[MAX_TEXTURE_STAGES];
RenderStateStruct				DX8Wrapper::render_state;
unsigned							DX8Wrapper::render_state_changed;

bool								DX8Wrapper::FogEnable									= false;
D3DCOLOR							DX8Wrapper::FogColor										= 0;

IDirect3D8 *					DX8Wrapper::D3DInterface								= nullptr;
IDirect3DDevice8 *			DX8Wrapper::D3DDevice									= nullptr;

// Retro42: the RHI device — the engine's single rendering device (Vulkan backend). Created
// at device init and routed to by every draw/state call below.
static Rhi::IDevice* s_rhiDevice = nullptr;

// Retro42: Vulkan-only. The engine runs the native Vulkan RHI backend exclusively; the old
// D3D8/DXVK reference and GLES backends were retired (see docs/vulkan-only-migration.md). Vulkan is
// the sole backend, so these are compile-time constants. Call sites are being collapsed subsystem by
// subsystem; until then these keep the (now single-branch) forks reading correctly.

#ifdef SAGE_HAS_VULKAN
// Vulkan surface/extensions plumbed from the SDL layer (SDL3Main.cpp) — the RHI Vulkan backend TU
// can't call SDL, so DX8Wrapper passes these through DeviceConfig at device-create.
extern "C" const char* const* GeneralsX_Vulkan_GetInstanceExtensions(uint32_t* count);
extern "C" uint64_t           GeneralsX_Vulkan_CreateSurface(void* instance, void* window);
#endif

// Actual window drawable size in pixels, published by the SDL layer (SDL3Main.cpp). Create_Device sizes
// the RHI device to this so viewport scaling + screenshot capture match the real window framebuffer.
extern "C" int TheDrawableW, TheDrawableH;

// Retro42: accessor so the VB/IB/texture wrapper classes (other TUs) can own
// RHI resources. The Vulkan backend has no IDirect3DDevice8 and owns its vertex/index/texture
// resources through the RHI, so a non-null device here means those resources live on the RHI.
Rhi::IDevice* DX8Wrapper::Peek_RHI_Device() { return s_rhiDevice; }

// Retro42: translate the engine's render state into RHI structs.
// Compute-only for now — stored here and not yet used to draw (3.5.3-B wires the draw).
static Rhi::PipelineDesc  s_rhiPipe;
static Rhi::DrawConstants s_rhiConsts;

// Retro42: greyscale hint for disabled-UI cameos. Render2DClass::Render sets the D3D8 greyscale
// via a raw DOT3 texture-combiner the ubershader can't replicate; instead it toggles this flag
// around the draw and BuildRhiState bakes it into the pipeline (-> luminance in the generated shader).
static bool s_grayscale = false;
void DX8Wrapper::Set_Grayscale(bool on) { s_grayscale = on; }

// Retro42 Vulkan: per-pixel water soft edge. The flat water draw toggles this around its Draw so
// BuildRhiState sets PipelineDesc.waterDepthMode -> the ubershader applies the depth ramp per-pixel
// (the draw passes normalized depth in the vertex normal.z), in place of the old per-vertex ramp.
static bool s_rhiWaterDepth = false;
void DX8Wrapper::Set_RHI_Water_Depth(bool on) { s_rhiWaterDepth = on; }

// Retro42 Vulkan: soft ALPHA particles — fade sorted translucents (explosion smoke/fire/dust)
// near depth contact instead of hard-clipping through terrain/buildings. Armed around the sorting
// renderer's flush; the setter verifies the scene-depth snapshot is available THIS frame before
// arming (CaptureSceneDepth is per-frame cached), and invalidates the ShaderClass CRC so pipeline
// derivation re-runs on both edges (the fireworks lesson). Opt-in via GENERALSX_SOFTALPHA=1
// (parked 2026-07-07: play-testing judged the visible difference too small for a default).
static bool s_rhiSoftAlpha = false;
void DX8Wrapper::Set_RHI_Soft_Alpha(bool on)
{
	static const bool s_on = getenv("GENERALSX_SOFTALPHA") != nullptr;
	if (!s_on || !s_rhiDevice) { s_rhiSoftAlpha = false; return; }
	if (on && !s_rhiDevice->CaptureSceneDepth()) { s_rhiSoftAlpha = false; return; }
	if (s_rhiSoftAlpha != on) { s_rhiSoftAlpha = on; ShaderClass::Invalidate(); }
}

// Retro42 Vulkan: the retail DEST-ALPHA soft water edge, ported for real. Proven live on DXVK
// by kill-switch probes (2026-07-03): disabling either the shoreline-tile pass or the raw
// SRCBLEND=DESTALPHA pokes turned DXVK's translucent shallow water opaque — so retail water =
// frame clear seeds dest alpha (minWaterOpacity via Begin_Render), shoreline tiles write the
// per-pixel depth ramp into ALPHA (colour writes masked), the flat water blends
// SRCBLEND=DESTALPHA / DESTBLEND=INVDESTALPHA. (The raw pokes survived ShaderClass::Apply on
// D3D because Apply diffs against the previously-applied shader and skips unchanged blend
// state.) On the RHI, blend and colour masks derive from ShaderClass, so the two raw-state
// routes below carry them: Set_RHI_Dest_Alpha_Blend scopes the water draw's blend, and
// BuildRhiState honours the raw COLORWRITEENABLE cache while the mode is on.
// GENERALSX_WATER_SOFTEDGE=1 opts into the enhanced water-mesh per-pixel ramp instead.
static int s_rhiDestAlphaBlend = 0; // 0=off, 1=DestAlpha/InvDestAlpha, 2=DestAlpha/One (additive)
void DX8Wrapper::Set_RHI_Dest_Alpha_Blend(int mode) { s_rhiDestAlphaBlend = mode; }
static bool s_rhiShorelineAlpha = false;   // TRUE only inside the shoreline ramp pass
void DX8Wrapper::Set_RHI_Alpha_Only_Write(bool on) { s_rhiShorelineAlpha = on; }
bool DX8Wrapper::Is_Vulkan_Retail_Water()
{
	static const bool s_retail = getenv("GENERALSX_WATER_SOFTEDGE") == nullptr;
	return s_retail;   // Vulkan-only
}

// (The opt-in GENERALSX_SPARKLE water experiment was removed 2026-08 with the SPIR-V precompile
// port: the procedural-glint approximation of the never-shipped retail sparkle art stayed off by
// user verdict, and graphics knobs are not kept. History: git log for Set_RHI_Water_Sparkle.)

// GPU vertex skinning (Retro42). The skin renderer sets the bone-index stream + palette per object;
// the next draw(s) go onto the skinning ubershader variant (pd.skinningEnabled) reading rest-pose stream 0.
static bool     s_rhiGpuSkin = false;
static unsigned s_rhiBoneVB  = 0;
static bool     s_rhiGpuSkinInstanced = false;   // Phase 2: this draw is an instanced skinned batch
static bool     s_rhiGpuSkinVertexPull = false;  // Phase 3: this draw reads a compute-deformed output SSBO (no vertex input, no palette in the VS)
static unsigned s_rhiInstanceCount = 1;
void DX8Wrapper::Set_RHI_GPU_Skin(unsigned boneVBHandle) { s_rhiGpuSkin = (boneVBHandle != 0); s_rhiBoneVB = boneVBHandle; }
void DX8Wrapper::Clear_RHI_GPU_Skin() { s_rhiGpuSkin = false; s_rhiBoneVB = 0; s_rhiGpuSkinInstanced = false; s_rhiGpuSkinVertexPull = false; s_rhiInstanceCount = 1; }
void DX8Wrapper::Set_RHI_Bone_Palette(const float* mats, int matrixCount)
{
	if (s_rhiDevice && mats && matrixCount > 0) s_rhiDevice->SetBonePalette(mats, (size_t)matrixCount * 64u);
}
// Phase 2 (instanced): upload all instances' palettes (each 64 mat4, padded) + draw them in one call.
void DX8Wrapper::Set_RHI_GPU_Skin_Instanced(unsigned boneVBHandle, unsigned instanceCount)
{
	s_rhiGpuSkin = (boneVBHandle != 0); s_rhiBoneVB = boneVBHandle;
	s_rhiGpuSkinInstanced = (boneVBHandle != 0) && instanceCount > 0;
	s_rhiInstanceCount = instanceCount ? instanceCount : 1;
}
unsigned DX8Wrapper::Set_RHI_Bone_Palettes_Instanced(const float* mats, int instanceCount)
{
	if (s_rhiDevice && mats && instanceCount > 0) return s_rhiDevice->SetBonePalettesInstanced(mats, (unsigned)instanceCount);
	return 0xFFFFFFFFu;
}
float* DX8Wrapper::Reserve_RHI_Bone_Palettes_Instanced(int instanceCount, unsigned& baseRow)
{
	baseRow = 0xFFFFFFFFu;
	if (s_rhiDevice && instanceCount > 0) return s_rhiDevice->ReserveBonePalettesInstanced((unsigned)instanceCount, baseRow);
	return nullptr;
}
// Phase 3 (compute skinning): queue the deform of `restSSBO` (vertCount verts) by the just-uploaded
// instanced palettes at `baseRow`, over `instanceCount` instances, into the per-frame output SSBO; the
// following instanced draw goes onto the vertex-pull variant reading that output. Returns false (and stays
// on the non-skin state) when the palette upload or the deform reservation didn't fit this frame.
bool DX8Wrapper::Set_RHI_GPU_Skin_VertexPull(unsigned restSSBO, unsigned vertCount, unsigned instanceCount, unsigned baseRow)
{
	s_rhiGpuSkinVertexPull = false;
	if (!s_rhiDevice || !restSSBO || vertCount == 0 || instanceCount == 0 || baseRow == 0xFFFFFFFFu) return false;
	Rhi::BufferHandle rb; rb.id = restSSBO;
	if (s_rhiDevice->ComputeSkinDispatch(rb, vertCount, instanceCount, baseRow) == 0xFFFFFFFFu) return false;
	s_rhiGpuSkinVertexPull = true;
	s_rhiInstanceCount = instanceCount;
	return true;
}
// Retro42 Vulkan: UNIFIED TERRAIN SHADER — the retail terrain.pso semantics as a single
// programmable draw, replacing the 4-pass fixed-function decomposition (base/blend/cloud/lightmap).
// Retail ps.1.1 (disassembled from shaders.big): tex t0(uv0); tex t1(uv1);
//   lrp r0, v0.a, t1, t0;  mul r0, r0, v0;  [mul r0, r0, t2(cloud); mul r0, r0, t3(lightmap)]
// The multipass FF fallback the old port emulated is retail dead code, and its pass split broke the
// flipped/diagonal blend cells (the hard blend-square artifact — see memory vulkan-terrain-blend-
// artifact). One draw instead of four also cuts terrain draw count 4x.
// GENERALSX_NOTERRAINPS=1 reverts to the old multipass emulation.
bool DX8Wrapper::Is_Vulkan_Terrain_Unified()
{
	static const bool s_on = getenv("GENERALSX_NOTERRAINPS") == nullptr;
	return s_on;   // Vulkan-only
}
static bool  s_rhiTerrainUnified = false;
static float s_rhiTerrainMats[8];               // cloud (scale.xy, offset.xy) + lightmap (scale.xy, offset.xy)
static unsigned s_rhiTerrainCloudTex = 0, s_rhiTerrainLightTex = 0;   // RHI texture handles
static Rhi::ShaderHandle s_terrainVS{}, s_terrainPS[8] = {};          // ps variant: bit0=cloud, bit1=lightmap, bit2=single-tex alpha-blend (3-way tiles)
static int s_rhiTerrainVariant = 0;
static bool EnsureTerrainShaders(int variant)
{
	static bool failed = false;
	if (failed || !DX8Wrapper::Peek_RHI_Device()) return false;
	Rhi::IDevice* dev = DX8Wrapper::Peek_RHI_Device();
	if (!s_terrainVS.id) {
		// rhi/shaders/terrain.vert (embedded SPIR-V). Depth invariance + the exact FF transform
		// association order are load-bearing — see that file's comments.
		s_terrainVS = dev->CreateShader(Rhi::ShaderStage::Vertex, RhiSpv::terrain_vert, RhiSpv::terrain_vert_words * 4);
		if (!s_terrainVS.id) { failed = true; return false; }
	}
	if (!s_terrainPS[variant].id) {
		// rhi/shaders/terrain.frag, pre-specialized per variant bit set (-DTERRAIN_VARIANT=0..7).
		static const struct { const uint32_t* w; size_t n; } kPS[8] = {
			{ RhiSpv::terrain_v0_frag, RhiSpv::terrain_v0_frag_words },
			{ RhiSpv::terrain_v1_frag, RhiSpv::terrain_v1_frag_words },
			{ RhiSpv::terrain_v2_frag, RhiSpv::terrain_v2_frag_words },
			{ RhiSpv::terrain_v3_frag, RhiSpv::terrain_v3_frag_words },
			{ RhiSpv::terrain_v4_frag, RhiSpv::terrain_v4_frag_words },
			{ RhiSpv::terrain_v5_frag, RhiSpv::terrain_v5_frag_words },
			{ RhiSpv::terrain_v6_frag, RhiSpv::terrain_v6_frag_words },
			{ RhiSpv::terrain_v7_frag, RhiSpv::terrain_v7_frag_words },
		};
		s_terrainPS[variant] = dev->CreateShader(Rhi::ShaderStage::Pixel, kPS[variant & 7].w, kPS[variant & 7].n * 4);
		if (!s_terrainPS[variant].id) { failed = true; return false; }
	}
	return true;
}
void DX8Wrapper::Set_RHI_Terrain_Unified(const float* cloudScaleOffset, const float* lightScaleOffset,
                                         TextureClass* cloudTex, TextureClass* lightTex, bool blendTile)
{
	s_rhiTerrainUnified = (cloudScaleOffset != nullptr) && Is_Vulkan_Terrain_Unified();
	if (!s_rhiTerrainUnified) return;
	memcpy(s_rhiTerrainMats,     cloudScaleOffset, 16);
	memcpy(s_rhiTerrainMats + 4, lightScaleOffset, 16);
	s_rhiTerrainCloudTex = cloudTex ? cloudTex->Get_RHI_Handle() : 0;
	s_rhiTerrainLightTex = lightTex ? lightTex->Get_RHI_Handle() : 0;
	s_rhiTerrainVariant  = (cloudTex ? 1 : 0) | (lightTex ? 2 : 0) | (blendTile ? 4 : 0);
}

// Re-arm the unified path for the 3-way extra-blend tiles (CURRENTLY UNUSED: the 3-way tiles go
// through the fixed road-shader route instead — the unified blend variant needs its output alpha
// reconciled with the dest-alpha water before it can be re-enabled; see the fireworks postmortem
// in memory vulkan-terrain-blend-artifact). Kept for the lightmap-darkening revisit.
void DX8Wrapper::Rearm_RHI_Terrain_Unified_Blend(TextureClass* cloudTex, TextureClass* lightTex)
{
	if (!Is_Vulkan_Terrain_Unified()) return;
	s_rhiTerrainUnified  = true;
	s_rhiTerrainCloudTex = cloudTex ? cloudTex->Get_RHI_Handle() : 0;
	s_rhiTerrainLightTex = lightTex ? lightTex->Get_RHI_Handle() : 0;
	s_rhiTerrainVariant  = (cloudTex ? 1 : 0) | (lightTex ? 2 : 0) | 4;
}
void DX8Wrapper::Disarm_RHI_Terrain_Unified() { s_rhiTerrainUnified = false; }

// Retro42: tree wind-sway wave vectors for the ubershader (PipelineDesc.treeSway). Slot 0 = no
// sway; slots 1..MAX_SWAY_TYPES carry swayFactor[0..]. Set per tree-draw by W3DTreeBuffer::drawTrees.
static bool  s_treeSway = false;
static float s_glesTreeSwayData[11][4] = {};
void DX8Wrapper::Set_Tree_Sway(const float* waveXYZ, int count) {
	memset(s_glesTreeSwayData, 0, sizeof(s_glesTreeSwayData));
	if (count > 10) count = 10;
	for (int i = 0; i < count; ++i) {
		s_glesTreeSwayData[i+1][0] = waveXYZ[i*3+0];
		s_glesTreeSwayData[i+1][1] = waveXYZ[i*3+1];
		s_glesTreeSwayData[i+1][2] = waveXYZ[i*3+2];
	}
	s_treeSway = true;
}
void DX8Wrapper::Clear_Tree_Sway() { s_treeSway = false; }

// Retro42: road cloud-shadow stage. Roads bind the cloud texture to stage 1 and want it modulated
// over the road (camera-space planar projection), but the road's ShaderClass (_PresetAlphaShader) defines no
// detail stage, so ShaderClass::Apply at draw time resets stage 1 to DISABLE — dropping the raw stage state
// the road set() poked. This flag lets BuildRhiState inject the stage-1 cloud directly into the pipeline
// (immune to the Apply clobber), exactly like the tree-sway flag above. Set per road draw, cleared in
// RoadShader2Stage::reset(). The cloud texture binding and the D3DTS_TEXTURE1 matrix survive Apply on their
// own (Apply touches neither), so only the stage op + texgen need forcing here.
// The static lightmap (noise2) rides along as a forced stage 2 when s_roadLight is set: same planar
// projection as the cloud minus the cloud's scroll translation, passed as a uv delta the ubershader
// adds for texgen stages after the first (DrawConstants.texGenDelta). This is what keeps road / 3-way
// blend-tile pixels matching the unified-terrain pass, which applies cloud AND lightmap — without it
// the blend tiles popped as hard bright squares inside every dark lightmap patch.
static bool s_roadCloud = false;
static bool s_roadLight = false;
static float s_roadLightDelta[2] = {0.0f, 0.0f};
void DX8Wrapper::Set_Road_Noise(bool cloud, bool light, float lightDeltaU, float lightDeltaV)
{
	s_roadCloud = cloud;
	s_roadLight = light;
	s_roadLightDelta[0] = lightDeltaU;
	s_roadLightDelta[1] = lightDeltaV;
}

// Water per-pixel shroud stage (see dx8wrapper.h + drawTrapezoidWater). Forced in BuildRhiState
// like the road noise stages — the water's ShaderClass::Apply resets stage 1 at draw time, so raw
// stage-state pokes alone would be clobbered.
static bool s_waterShroud = false;
void DX8Wrapper::Set_Water_Shroud(bool on) { s_waterShroud = on; }

// Mid-frame render-target switch (render-to-texture, e.g. scene-depth capture).
void DX8Wrapper::Set_RHI_Render_Target(TextureClass* rt)
{
	if (!s_rhiDevice) return;
	Rhi::TextureHandle th; th.id = rt ? rt->Get_RHI_Handle() : 0;
	s_rhiDevice->SetRenderTarget(th, Rhi::TextureHandle{});
}

static Rhi::BlendFactor RhiSrcBlend(int s)
{
	switch (s) {
	case ShaderClass::SRCBLEND_ZERO:                return Rhi::BlendFactor::Zero;
	case ShaderClass::SRCBLEND_ONE:                 return Rhi::BlendFactor::One;
	case ShaderClass::SRCBLEND_SRC_ALPHA:           return Rhi::BlendFactor::SrcAlpha;
	case ShaderClass::SRCBLEND_ONE_MINUS_SRC_ALPHA: return Rhi::BlendFactor::InvSrcAlpha;
	} return Rhi::BlendFactor::One;
}
static Rhi::BlendFactor RhiDstBlend(int d)
{
	switch (d) {
	case ShaderClass::DSTBLEND_ZERO:                 return Rhi::BlendFactor::Zero;
	case ShaderClass::DSTBLEND_ONE:                  return Rhi::BlendFactor::One;
	case ShaderClass::DSTBLEND_SRC_COLOR:            return Rhi::BlendFactor::SrcColor;
	case ShaderClass::DSTBLEND_ONE_MINUS_SRC_COLOR:  return Rhi::BlendFactor::InvSrcColor;
	case ShaderClass::DSTBLEND_SRC_ALPHA:            return Rhi::BlendFactor::SrcAlpha;
	case ShaderClass::DSTBLEND_ONE_MINUS_SRC_ALPHA:  return Rhi::BlendFactor::InvSrcAlpha;
	} return Rhi::BlendFactor::Zero;
}
static Rhi::CompareFunc RhiDepthFunc(int c)
{
	switch (c) {
	case ShaderClass::PASS_NEVER:    return Rhi::CompareFunc::Never;
	case ShaderClass::PASS_LESS:     return Rhi::CompareFunc::Less;
	case ShaderClass::PASS_EQUAL:    return Rhi::CompareFunc::Equal;
	case ShaderClass::PASS_LEQUAL:   return Rhi::CompareFunc::LEqual;
	case ShaderClass::PASS_GREATER:  return Rhi::CompareFunc::Greater;
	case ShaderClass::PASS_NOTEQUAL: return Rhi::CompareFunc::NotEqual;
	case ShaderClass::PASS_GEQUAL:   return Rhi::CompareFunc::GEqual;
	case ShaderClass::PASS_ALWAYS:   return Rhi::CompareFunc::Always;
	} return Rhi::CompareFunc::LEqual;
}

// Retro42: map raw D3D render-state values (as cached by Set_DX8_Render_State) to RHI enums.
// Used by the stencil-shadow bridge below — the volumetric shadow system drives the pipeline through
// these raw states rather than ShaderClass.
static Rhi::CompareFunc RhiCmpFromD3D(unsigned c)
{
	switch (c) {
	case D3DCMP_NEVER:        return Rhi::CompareFunc::Never;
	case D3DCMP_LESS:         return Rhi::CompareFunc::Less;
	case D3DCMP_EQUAL:        return Rhi::CompareFunc::Equal;
	case D3DCMP_LESSEQUAL:    return Rhi::CompareFunc::LEqual;
	case D3DCMP_GREATER:      return Rhi::CompareFunc::Greater;
	case D3DCMP_NOTEQUAL:     return Rhi::CompareFunc::NotEqual;
	case D3DCMP_GREATEREQUAL: return Rhi::CompareFunc::GEqual;
	case D3DCMP_ALWAYS:       return Rhi::CompareFunc::Always;
	} return Rhi::CompareFunc::Always;
}
static Rhi::StencilOp RhiStencilOpFromD3D(unsigned o)
{
	switch (o) {
	case D3DSTENCILOP_KEEP:    return Rhi::StencilOp::Keep;
	case D3DSTENCILOP_ZERO:    return Rhi::StencilOp::Zero;
	case D3DSTENCILOP_REPLACE: return Rhi::StencilOp::Replace;
	case D3DSTENCILOP_INCRSAT: return Rhi::StencilOp::IncrSat;
	case D3DSTENCILOP_DECRSAT: return Rhi::StencilOp::DecrSat;
	case D3DSTENCILOP_INVERT:  return Rhi::StencilOp::Invert;
	case D3DSTENCILOP_INCR:    return Rhi::StencilOp::Incr;
	case D3DSTENCILOP_DECR:    return Rhi::StencilOp::Decr;
	} return Rhi::StencilOp::Keep;
}
static Rhi::BlendFactor RhiBlendFromD3D(unsigned b)
{
	switch (b) {
	case D3DBLEND_ZERO:         return Rhi::BlendFactor::Zero;
	case D3DBLEND_ONE:          return Rhi::BlendFactor::One;
	case D3DBLEND_SRCALPHA:     return Rhi::BlendFactor::SrcAlpha;
	case D3DBLEND_INVSRCALPHA:  return Rhi::BlendFactor::InvSrcAlpha;
	case D3DBLEND_SRCCOLOR:     return Rhi::BlendFactor::SrcColor;
	case D3DBLEND_INVSRCCOLOR:  return Rhi::BlendFactor::InvSrcColor;
	case D3DBLEND_DESTCOLOR:    return Rhi::BlendFactor::DstColor;
	case D3DBLEND_INVDESTCOLOR: return Rhi::BlendFactor::InvDstColor;
	case D3DBLEND_DESTALPHA:    return Rhi::BlendFactor::DstAlpha;
	case D3DBLEND_INVDESTALPHA: return Rhi::BlendFactor::InvDstAlpha;
	} return Rhi::BlendFactor::One;
}

static void BuildRhiState(const RenderStateStruct& rs, Rhi::PipelineDesc& pd, Rhi::DrawConstants& dc)
{
	const ShaderClass& sh = rs.shader;
	pd = Rhi::PipelineDesc{};
	dc = Rhi::DrawConstants{};

	// blend & color write mask logic (W3D overrides blend modes to disable color write)
	const int src = sh.Get_Src_Blend_Func();
	const int dst = sh.Get_Dst_Blend_Func();
	if (sh.Get_Color_Mask() != ShaderClass::COLOR_WRITE_ENABLE) {
		pd.srcBlend = Rhi::BlendFactor::Zero;
		pd.dstBlend = Rhi::BlendFactor::One;
		pd.blendEnable = true;
	} else {
		pd.srcBlend = RhiSrcBlend(src);
		pd.dstBlend = RhiDstBlend(dst);
		pd.blendEnable = !(src == ShaderClass::SRCBLEND_ONE && dst == ShaderClass::DSTBLEND_ZERO);
	}
	// depth
	pd.depthFunc  = RhiDepthFunc(sh.Get_Depth_Compare());
	pd.depthWrite = (sh.Get_Depth_Mask() == ShaderClass::DEPTH_WRITE_ENABLE);
	pd.depthTest  = (sh.Get_Depth_Compare() != ShaderClass::PASS_ALWAYS) || pd.depthWrite;
	// color write (engine ignores ShaderClass color mask and always uses 0xF)
	pd.colorWriteMask = 0xF;
	// alpha test — mirror ShaderClass::Apply() exactly: ref 0x60 with GREATEREQUAL, but if the
	// (final) source blend factor is INVSRCALPHA the engine flips to (0xff-0x60, LESSEQUAL).
	// 0x60 is the engine's chosen reference that looks best with mip-mapped alpha textures.
	pd.alphaTestEnable = (sh.Get_Alpha_Test() == ShaderClass::ALPHATEST_ENABLE);
	if (pd.srcBlend == Rhi::BlendFactor::InvSrcAlpha) {
		pd.alphaRef = 0xff - 0x60; pd.alphaFunc = Rhi::CompareFunc::LEqual;
	} else {
		pd.alphaRef = 0x60;        pd.alphaFunc = Rhi::CompareFunc::GEqual;
	}
	// cull (winding validated in iterate)
	pd.cull = (sh.Get_Cull_Mode() == ShaderClass::CULL_MODE_ENABLE) ? Rhi::CullMode::Back : Rhi::CullMode::None;

	// Retro42: stencil shadow VOLUMES drive the pipeline through raw Set_DX8_Render_State pokes
	// (stencil + colour-write + cull + depth + blend) issued AFTER Set_Shader, which the ShaderClass-
	// derived pipeline above never sees. Only the volumetric shadow passes enable stencil, so when the
	// cached STENCILENABLE is set, pull those states from the render-state cache so the RHI backend
	// honours them. Gated on STENCILENABLE => all normal rendering (stencil off) is byte-for-byte
	// unchanged. (No-op on D3D8, which applies raw render states to the device directly.)
	if (DX8Wrapper::Get_DX8_Render_State(D3DRS_STENCILENABLE)) {
		pd.stencilEnable    = true;
		pd.stencilFunc      = RhiCmpFromD3D(DX8Wrapper::Get_DX8_Render_State(D3DRS_STENCILFUNC));
		pd.stencilRef       = DX8Wrapper::Get_DX8_Render_State(D3DRS_STENCILREF);
		pd.stencilReadMask  = DX8Wrapper::Get_DX8_Render_State(D3DRS_STENCILMASK);
		pd.stencilWriteMask = DX8Wrapper::Get_DX8_Render_State(D3DRS_STENCILWRITEMASK);
		pd.stencilFail      = RhiStencilOpFromD3D(DX8Wrapper::Get_DX8_Render_State(D3DRS_STENCILFAIL));
		pd.stencilDepthFail = RhiStencilOpFromD3D(DX8Wrapper::Get_DX8_Render_State(D3DRS_STENCILZFAIL));
		pd.stencilPass      = RhiStencilOpFromD3D(DX8Wrapper::Get_DX8_Render_State(D3DRS_STENCILPASS));

		// colour-write: the volume-fill passes mask colour off (COLORWRITEENABLE=0) so only stencil
		// is written. 0x12345678 = "never written" sentinel -> leave at full.
		const unsigned cw = DX8Wrapper::Get_DX8_Render_State(D3DRS_COLORWRITEENABLE);
		if (cw != 0x12345678u) {
			unsigned m = 0;
			if (cw & D3DCOLORWRITEENABLE_RED)   m |= 1;
			if (cw & D3DCOLORWRITEENABLE_GREEN) m |= 2;
			if (cw & D3DCOLORWRITEENABLE_BLUE)  m |= 4;
			if (cw & D3DCOLORWRITEENABLE_ALPHA) m |= 8;
			pd.colorWriteMask = m;
		}

		// cull flips CW<->CCW between the front-face (incr) and back-face (decr) volume passes.
		switch (DX8Wrapper::Get_DX8_Render_State(D3DRS_CULLMODE)) {
		case D3DCULL_NONE: pd.cull = Rhi::CullMode::None;  break;
		case D3DCULL_CW:   pd.cull = Rhi::CullMode::Back;  break;
		case D3DCULL_CCW:  pd.cull = Rhi::CullMode::Front; break;
		}

		// depth: volumes test (LEQUAL) without writing; the darkening quad uses ZFUNC=ALWAYS.
		pd.depthFunc  = RhiCmpFromD3D(DX8Wrapper::Get_DX8_Render_State(D3DRS_ZFUNC));
		pd.depthWrite = DX8Wrapper::Get_DX8_Render_State(D3DRS_ZWRITEENABLE) != 0;
		pd.depthTest  = true;

		// blend: the darkening pass multiplies dst by src colour (DESTCOLOR/ZERO); the no-colour-write-
		// caps volume-fill fallback also uses blend to mask colour.
		const unsigned abe = DX8Wrapper::Get_DX8_Render_State(D3DRS_ALPHABLENDENABLE);
		if (abe != 0x12345678u) {
			pd.blendEnable = abe != 0;
			if (pd.blendEnable) {
				pd.srcBlend = RhiBlendFromD3D(DX8Wrapper::Get_DX8_Render_State(D3DRS_SRCBLEND));
				pd.dstBlend = RhiBlendFromD3D(DX8Wrapper::Get_DX8_Render_State(D3DRS_DESTBLEND));
			}
		}
	}

	// Retro42 Vulkan: honor D3DRS_ZBIAS as a pipeline depth bias (negative constant factor = toward
	// the viewer, in minimum-resolvable-depth units — the D3D8 semantic). Wired for the shoreline
	// dest-alpha ramp: it re-draws terrain-coplanar tiles with PASS_LEQUAL and must win the depth tie
	// (ULP-level losses left unwritten seed alpha = dark "radiating" spots in shell-map shallows).
	{
		const unsigned zb = DX8Wrapper::Get_DX8_Render_State(D3DRS_ZBIAS);
		if (zb != 0 && zb != 0x12345678u) pd.depthBias = -(float)(int)zb;
	}

	// Retro42: greyscale disabled-UI cameos (set by Render2DClass::Render around the draw).
	if (s_grayscale) pd.grayscale = true;

	// Retro42 Vulkan: per-pixel water soft edge (see Set_RHI_Water_Depth). It replaced the older
	// per-vertex depth ramp, which drawTrapezoidWater folded into the vertex alpha.
	if (s_rhiWaterDepth) pd.waterDepthMode = true;

	// Retro42 Vulkan: soft alpha particles (see Set_RHI_Soft_Alpha above).
	if (s_rhiSoftAlpha) pd.softDepthMode = true;

	// Retro42 Vulkan: retail dest-alpha soft water edge (see Set_RHI_Dest_Alpha_Blend above).
	// DETERMINISTIC alpha-channel ownership: the frame clear seeds dest alpha (minWaterOpacity)
	// and ONLY the shoreline ramp pass may write it — every other pipeline gets an RGB-only mask.
	// (The previous approach honoured the raw COLORWRITEENABLE cache, but pipeline derivation is
	// skipped on ShaderClass CRC matches, so pipelines derived while the cache held 0xF leaked
	// alpha writes over the ramp — tide-flickering opaque water blobs on the shellmap shore.)
	if (DX8Wrapper::Is_Vulkan_Retail_Water()) {
		pd.colorWriteMask = s_rhiShorelineAlpha ? 0x8u : 0x7u;
		if (s_rhiDestAlphaBlend) {
			pd.blendEnable = true;
			pd.srcBlend = Rhi::BlendFactor::DstAlpha;
			pd.dstBlend = (s_rhiDestAlphaBlend == 2) ? Rhi::BlendFactor::One : Rhi::BlendFactor::InvDstAlpha;
			// DIAG (GENERALSX_DBG_WATERALPHA=1): drop the dest term so the screen shows
			// waterColor * destAlpha — visualizes the shoreline ramp's alpha channel through the
			// water draw itself (brightness steps = dest-alpha steps).
			static const bool s_dbgWaterAlpha = getenv("GENERALSX_DBG_WATERALPHA") != nullptr;
			if (s_dbgWaterAlpha) pd.dstBlend = Rhi::BlendFactor::Zero;
		}
	}


	// fog — mirror ShaderClass::Apply() exactly: fog is gated on the GLOBAL fog enable
	// (DX8Wrapper::Get_Fog_Enable()) AND the shader's per-shader fog func. (Previously this
	// ignored the global gate and enabled fog whenever the func wasn't DISABLE, applying
	// garbage start/end and fogging the whole scene toward black — the L4 dimming.) Start/end
	// are global engine state (set once via Set_Fog, stored in the cached render states);
	// color depends on the fog func (FOG_SCALE_FRAGMENT=black, FOG_WHITE=white).
	if (DX8Wrapper::Get_Fog_Enable()) {
		D3DCOLOR fogColor = DX8Wrapper::Get_Fog_Color();
		switch (sh.Get_Fog_Func()) {
		case ShaderClass::FOG_ENABLE:         pd.fogEnable = true; break;
		case ShaderClass::FOG_SCALE_FRAGMENT: pd.fogEnable = true; fogColor = 0; break;
		case ShaderClass::FOG_WHITE:          pd.fogEnable = true; fogColor = 0xffffffu; break;
		default:                              pd.fogEnable = false; break; // FOG_DISABLE
		}
		if (pd.fogEnable) {
			dc.fogColor[0] = ((fogColor >> 16) & 0xff) / 255.0f; // D3DCOLOR is ARGB
			dc.fogColor[1] = ((fogColor >> 8)  & 0xff) / 255.0f;
			dc.fogColor[2] = ( fogColor        & 0xff) / 255.0f;
			dc.fogColor[3] = ((fogColor >> 24) & 0xff) / 255.0f;
			const unsigned s = DX8Wrapper::Get_DX8_Render_State(D3DRS_FOGSTART);
			const unsigned e = DX8Wrapper::Get_DX8_Render_State(D3DRS_FOGEND);
			dc.fogStart = *reinterpret_cast<const float*>(&s);
			dc.fogEnd   = *reinterpret_cast<const float*>(&e);
		}
	}
	// Texture stages — derive the two fixed-function stages exactly like ShaderClass::Apply()
	// (ZH uses at most 2). Stage 0 = primary gradient x texturing; stage 1 = the post-detail
	// color/alpha funcs. Only the color/alpha OPS+ARGS are derived; texcoord index / UV mappers
	// stay engine-owned (VertexMaterialClass) and are NOT routed.
	// NOTE: the derived stages feed the ubershader; subsystems that poke texture-stage state
	// directly after Apply (Render2DClass grayscale, W3DShaderManager) would be clobbered if
	// these were applied blindly, so those leak sites still have to migrate.
	{
		typedef Rhi::TexArg A; typedef Rhi::TexOp O;
		const unsigned texOpCaps = DX8Wrapper::Get_Current_Caps()->Get_DX8_Caps().TextureOpCaps;
		const bool textured = (sh.Get_Texturing() == ShaderClass::TEXTURING_ENABLE);

		// ---- Stage 0: primary gradient ----
		O pricOp = O::SelectArg1, priaOp = O::SelectArg1;
		A pricA1 = A::Diffuse, pricA2 = A::Diffuse, priaA1 = A::Diffuse, priaA2 = A::Diffuse;
		if (textured) {
			switch (sh.Get_Primary_Gradient()) {
			case ShaderClass::GRADIENT_DISABLE: // decal: pass the texture through
				pricOp = O::SelectArg1; pricA1 = A::Texture; pricA2 = A::Current;
				priaOp = O::SelectArg1; priaA1 = A::Texture; priaA2 = A::Current; break;
			case ShaderClass::GRADIENT_ADD:
				pricOp = (texOpCaps & D3DTEXOPCAPS_ADD) ? O::Add : O::Modulate;
				pricA1 = A::Texture; pricA2 = A::Diffuse;
				priaOp = O::Modulate; priaA1 = A::Texture; priaA2 = A::Diffuse; break;
			case ShaderClass::GRADIENT_MODULATE2X:
				pricOp = (texOpCaps & D3DTEXOPCAPS_MODULATE2X) ? O::Modulate2x : O::Modulate;
				pricA1 = A::Texture; pricA2 = A::Diffuse;
				priaOp = O::Modulate; priaA1 = A::Texture; priaA2 = A::Diffuse; break;
			// GRADIENT_BUMPENVMAP / BUMPENVMAPLUMINANCE need a bump matrix that TexStageOps cannot
			// carry yet -> fall back to MODULATE (the engine's own no-caps fallback). ZH shell map
			// does not use bump mapping; full support is deferred.
			case ShaderClass::GRADIENT_MODULATE:
			default:
				pricOp = O::Modulate; pricA1 = A::Texture; pricA2 = A::Diffuse;
				priaOp = O::Modulate; priaA1 = A::Texture; priaA2 = A::Diffuse; break;
			}
		} else {
			switch (sh.Get_Primary_Gradient()) {
			case ShaderClass::GRADIENT_DISABLE:
				pricOp = O::Disable; pricA1 = A::Texture; pricA2 = A::Current;
				priaOp = O::Disable; priaA1 = A::Texture; priaA2 = A::Current; break;
			default: // MODULATE / ADD with no texture -> just select the diffuse gradient
				pricOp = O::SelectArg2; pricA1 = A::Texture; pricA2 = A::Diffuse;
				priaOp = O::SelectArg2; priaA1 = A::Texture; priaA2 = A::Diffuse; break;
			}
		}
		if (WW3D::Is_Coloring_Enabled()) { pricA2 = priaA2 = A::TFactor; pricOp = priaOp = O::SelectArg2; }
		pd.stages[0].colorOp = pricOp; pd.stages[0].colorArg1 = pricA1; pd.stages[0].colorArg2 = pricA2;
		pd.stages[0].alphaOp = priaOp; pd.stages[0].alphaArg1 = priaA1; pd.stages[0].alphaArg2 = priaA2;

		// ---- Stage 1: post-detail color + alpha ----
		O seccOp = O::Disable, secaOp = O::Disable;
		A seccA1 = A::Texture, seccA2 = A::Current, secaA1 = A::Texture, secaA2 = A::Current;
		if (textured) {
			switch (sh.Get_Post_Detail_Color_Func()) {
			case ShaderClass::DETAILCOLOR_DETAIL:      seccOp = O::SelectArg1; break;
			case ShaderClass::DETAILCOLOR_SCALE:       seccOp = O::Modulate;   break;
			case ShaderClass::DETAILCOLOR_INVSCALE:    seccOp = O::AddSmooth;  break;
			case ShaderClass::DETAILCOLOR_ADD:         seccOp = O::Add;        break;
			case ShaderClass::DETAILCOLOR_SUB:         seccOp = O::Subtract; seccA1 = A::Texture; seccA2 = A::Current; break;
			case ShaderClass::DETAILCOLOR_SUBR:        seccOp = O::Subtract; seccA1 = A::Current; seccA2 = A::Texture; break;
			case ShaderClass::DETAILCOLOR_BLEND:       seccOp = O::BlendTexAlpha;     break;
			case ShaderClass::DETAILCOLOR_DETAILBLEND: seccOp = O::BlendCurrentAlpha; break;
			default: break; // DETAILCOLOR_DISABLE
			}
			switch (sh.Get_Post_Detail_Alpha_Func()) {
			case ShaderClass::DETAILALPHA_DETAIL:   secaOp = O::SelectArg1; break;
			case ShaderClass::DETAILALPHA_SCALE:    secaOp = O::Modulate;   break;
			case ShaderClass::DETAILALPHA_INVSCALE: secaOp = O::AddSmooth;  break;
			default: break; // DETAILALPHA_DISABLE
			}
		}
		pd.stages[1].colorOp = seccOp; pd.stages[1].colorArg1 = seccA1; pd.stages[1].colorArg2 = seccA2;
		pd.stages[1].alphaOp = secaOp; pd.stages[1].alphaArg1 = secaA1; pd.stages[1].alphaArg2 = secaA2;
		pd.activeStageCount = (seccOp != O::Disable || secaOp != O::Disable) ? 2 : 1;

		// Retro42: honor a stage-1 texture injected directly through texture-stage state
		// (W3DShaderManager::setShroudTex) rather than via the ShaderClass detail funcs. The shroud for
		// trees/props is bound to stage 1 with raw D3DTSS_COLOROP=MODULATE (COLORARG1=TEXTURE,ARG2=CURRENT),
		// which the shader-derived stage above leaves Disabled -> the stage (and shroud texture) was dropped
		// from the pipeline, so trees rendered un-fogged on top of the shroud. When a real texture is bound
		// to stage 1 and the shader did not itself define a detail stage, derive stage 1 from the raw stage
		// states.
		if (seccOp == O::Disable && secaOp == O::Disable && rs.Textures[1]) {
			const unsigned rawCOp = DX8Wrapper::Get_DX8_Texture_Stage_State(1, D3DTSS_COLOROP);
			if (rawCOp != 0 && rawCOp != D3DTOP_DISABLE) {
				auto mapOp = [](unsigned d) -> O {
					switch (d) {
						case D3DTOP_SELECTARG1:        return O::SelectArg1;
						case D3DTOP_SELECTARG2:        return O::SelectArg2;
						case D3DTOP_MODULATE:          return O::Modulate;
						case D3DTOP_MODULATE2X:        return O::Modulate2x;
						case D3DTOP_ADD:               return O::Add;
						case D3DTOP_ADDSIGNED:         return O::AddSigned;
						case D3DTOP_ADDSMOOTH:         return O::AddSmooth;
						case D3DTOP_SUBTRACT:          return O::Subtract;
						case D3DTOP_BLENDTEXTUREALPHA: return O::BlendTexAlpha;
						case D3DTOP_BLENDCURRENTALPHA: return O::BlendCurrentAlpha;
						case D3DTOP_DOTPRODUCT3:       return O::Dot3;
						default:                       return O::Modulate;
					}
				};
				auto mapArg = [](unsigned d) -> A {
					switch (d & D3DTA_SELECTMASK) {
						case D3DTA_DIFFUSE:  return A::Diffuse;
						case D3DTA_TEXTURE:  return A::Texture;
						case D3DTA_TFACTOR:  return A::TFactor;
						case D3DTA_SPECULAR: return A::Specular;
						case D3DTA_CURRENT:
						default:             return A::Current;
					}
				};
				const unsigned rawAOp = DX8Wrapper::Get_DX8_Texture_Stage_State(1, D3DTSS_ALPHAOP);
				pd.stages[1].colorOp   = mapOp(rawCOp);
				pd.stages[1].colorArg1 = mapArg(DX8Wrapper::Get_DX8_Texture_Stage_State(1, D3DTSS_COLORARG1));
				pd.stages[1].colorArg2 = mapArg(DX8Wrapper::Get_DX8_Texture_Stage_State(1, D3DTSS_COLORARG2));
				pd.stages[1].alphaOp   = (rawAOp == 0 || rawAOp == D3DTOP_DISABLE) ? O::Disable : mapOp(rawAOp);
				pd.stages[1].alphaArg1 = mapArg(DX8Wrapper::Get_DX8_Texture_Stage_State(1, D3DTSS_ALPHAARG1));
				pd.stages[1].alphaArg2 = mapArg(DX8Wrapper::Get_DX8_Texture_Stage_State(1, D3DTSS_ALPHAARG2));
				pd.activeStageCount = 2;
			}
		}
	}

	// Per-stage texcoord SET selection (D3DTSS_TEXCOORDINDEX). The fixed-function pipeline can route
	// any of the FVF's texcoord sets to a stage; the terrain blend pass uses set 1 (the second tile UV)
	// while the base pass uses set 0. The ubershader honours stages[i].texCoordIndex, so mirror the D3D
	// stage state here. (Only the low bits select the set; the high TCI flags e.g. CAMERASPACE aren't
	// supported and clamp to 0..3 in the shader.)
	for (unsigned i = 0; i < 2; ++i) {
		const unsigned tci = DX8Wrapper::Get_DX8_Texture_Stage_State(i, D3DTSS_TEXCOORDINDEX);
		const unsigned ttf = DX8Wrapper::Get_DX8_Texture_Stage_State(i, D3DTSS_TEXTURETRANSFORMFLAGS);
		pd.stages[i].texCoordIndex = tci & 0x7;
		// D3DTSS_TCI_CAMERASPACEPOSITION (0x20000) -> the stage generates uv from the camera-space
		// vertex position through the texture matrix (terrain cloud/lightmap planar projection).
		pd.stages[i].texGenCameraSpace = (ttf != D3DTTFF_DISABLE) && ((tci & 0xFFFF0000u) == D3DTSS_TCI_CAMERASPACEPOSITION);
	}

	// Retro42: inject the road cloud-shadow as stage 1 (set by RoadShader2Stage::set, see
	// s_roadCloud above). Forced here rather than via raw stage state because the road's ShaderClass::
	// Apply at draw time resets stage 1 to DISABLE. The cloud texture is bound to stage 1 and its projection
	// matrix is at D3DTS_TEXTURE1 (read by the texMatStage logic below); we only force the stage-1 op (cloud
	// MODULATE current, keep the road alpha mask) and the camera-space texgen.
	if (s_roadCloud && rs.Textures[1]) {
		typedef Rhi::TexArg A; typedef Rhi::TexOp O;
		pd.stages[0].texGenCameraSpace = false;	// road samples its own UV set 0
		pd.stages[1].colorOp = O::Modulate; pd.stages[1].colorArg1 = A::Texture; pd.stages[1].colorArg2 = A::Current;
		pd.stages[1].alphaOp = O::SelectArg2; pd.stages[1].alphaArg1 = A::Texture; pd.stages[1].alphaArg2 = A::Current;
		pd.stages[1].texGenCameraSpace = true;
		pd.activeStageCount = 2;
		// Static lightmap (noise2) as stage 2: modulate like the cloud, sampling at the cloud's texgen
		// uv + texGenDelta (set below with the other constants). Keeps the road/blend-tile pixels
		// matching the base terrain, which applies BOTH noise maps (retail's road pixel shader did
		// road * cloud * noise in one pass exactly like this).
		if (s_roadLight && rs.Textures[2]) {
			pd.stages[2].colorOp = O::Modulate; pd.stages[2].colorArg1 = A::Texture; pd.stages[2].colorArg2 = A::Current;
			pd.stages[2].alphaOp = O::SelectArg2; pd.stages[2].alphaArg1 = A::Texture; pd.stages[2].alphaArg2 = A::Current;
			pd.stages[2].texGenCameraSpace = true;
			pd.activeStageCount = 3;
		}
		// (water shroud injection below is mutually exclusive with the road stages — different draws.)
		// DIAG (GENERALSX_DBG_ROADNOISEVIS): render the road/3-way tiles' NOISE SAMPLE as raw colour so
		// alignment with the terrain's noise (GENERALSX_TERRAINPS_DBG=6/7) can be judged by pattern
		// continuity across tile boundaries. 1 = the stage-1 cloud sample; 2 = the stage-2 lightmap sample.
		static const int s_dbgRoadNoiseVis = [] { const char* v = getenv("GENERALSX_DBG_ROADNOISEVIS"); return v ? atoi(v) : 0; }();
		if (s_dbgRoadNoiseVis == 1) {
			pd.stages[1].colorOp = O::SelectArg1;                      // cloud sample only
			pd.stages[2].colorOp = O::Disable; pd.stages[2].alphaOp = O::Disable;
			pd.activeStageCount = 2;
		} else if (s_dbgRoadNoiseVis == 2 && pd.activeStageCount == 3) {
			pd.stages[1].colorOp = O::SelectArg2;                      // passthrough current
			pd.stages[2].colorOp = O::SelectArg1;                      // lightmap sample only
		}
	}

	// Retro42 Vulkan: water per-pixel shroud (see Set_Water_Shroud / drawTrapezoidWater) — force
	// stage 1 = shroud-window texture modulate with camera-space texgen (matrix at D3DTS_TEXTURE1,
	// set by W3DShaderManager::setShroudTex(1)). Alpha keeps the water's own opacity (SelectArg2) so
	// only the colour darkens; retail's water shader multiplied the shroud texture as t3 the same way.
	if (s_waterShroud && rs.Textures[1]) {
		typedef Rhi::TexArg A; typedef Rhi::TexOp O;
		pd.stages[0].texGenCameraSpace = false;	// water samples its own scrolling UV set 0
		pd.stages[1].colorOp = O::Modulate; pd.stages[1].colorArg1 = A::Texture; pd.stages[1].colorArg2 = A::Current;
		pd.stages[1].alphaOp = O::SelectArg2; pd.stages[1].alphaArg1 = A::Texture; pd.stages[1].alphaArg2 = A::Current;
		pd.stages[1].texGenCameraSpace = true;
		pd.activeStageCount = 2;
	}

	// material + lighting — derive from VertexMaterialClass (rs.material), mirroring
	// VertexMaterialClass::Apply(): build the D3DMATERIAL8 colours, the lighting enable (forced
	// off while WW3D "coloring" debug-tint mode is active, exactly like the engine) and the
	// ambient/diffuse/emissive colour sources (ColorSourceType maps 1:1 to D3DMCS_* and to our
	// Rhi::MaterialSource enum). Specular enable comes from the SHADER's secondary gradient, not
	// the material (mirrors ShaderClass: D3DRS_SPECULARENABLE = Get_Secondary_Gradient()!=DISABLE).
	if (rs.material) {
		VertexMaterialClass* m = rs.material;
		Vector3 amb, dif, spec, emis;
		m->Get_Ambient(&amb); m->Get_Diffuse(&dif); m->Get_Specular(&spec); m->Get_Emissive(&emis);
		const float opacity = m->Get_Opacity();
		dc.materialAmbient[0]=amb.X;  dc.materialAmbient[1]=amb.Y;  dc.materialAmbient[2]=amb.Z;  dc.materialAmbient[3]=1.0f;
		dc.materialDiffuse[0]=dif.X;  dc.materialDiffuse[1]=dif.Y;  dc.materialDiffuse[2]=dif.Z;  dc.materialDiffuse[3]=opacity;
		dc.materialSpecular[0]=spec.X; dc.materialSpecular[1]=spec.Y; dc.materialSpecular[2]=spec.Z; dc.materialSpecular[3]=1.0f;
		dc.materialEmissive[0]=emis.X; dc.materialEmissive[1]=emis.Y; dc.materialEmissive[2]=emis.Z; dc.materialEmissive[3]=1.0f;
		dc.materialPower = m->Get_Shininess();
		pd.lightingEnable = WW3D::Is_Coloring_Enabled() ? false : m->Get_Lighting();
		pd.diffuseSource  = (Rhi::MaterialSource)m->Get_Diffuse_Color_Source();
		pd.ambientSource  = (Rhi::MaterialSource)m->Get_Ambient_Color_Source();
		pd.emissiveSource = (Rhi::MaterialSource)m->Get_Emissive_Color_Source();
	}
	pd.specularEnable = (sh.Get_Secondary_Gradient() != ShaderClass::SECONDARY_GRADIENT_DISABLE);

	// Fixed-function lighting — gather the enabled DIRECTIONAL lights + global ambient so the
	// ubershader can do per-vertex N·L (mirrors what a D3D device did internally). Only relevant
	// when lighting is enabled and the vertex has a normal; the shader guards on both.
	if (pd.lightingEnable) {
		const unsigned amb = DX8Wrapper::Get_DX8_Render_State(D3DRS_AMBIENT);
		dc.globalAmbient[0] = ((amb >> 16) & 0xff) / 255.0f;   // D3DCOLOR ARGB
		dc.globalAmbient[1] = ((amb >> 8)  & 0xff) / 255.0f;
		dc.globalAmbient[2] = ( amb        & 0xff) / 255.0f;
		dc.globalAmbient[3] = 1.0f;
		unsigned lc = 0;
		for (unsigned i = 0; i < 4 && lc < 4; ++i) {
			if (!rs.LightEnable[i] || rs.Lights[i].Type != D3DLIGHT_DIRECTIONAL) continue;
			const D3DLIGHT8& L = rs.Lights[i];
			// D3DLIGHT8.Direction is the direction the light travels; N·L wants the direction TOWARD it.
			float dx = -L.Direction.x, dy = -L.Direction.y, dz = -L.Direction.z;
			float len = sqrtf(dx*dx + dy*dy + dz*dz); if (len < 1e-6f) len = 1.0f;
			dc.lightDir[lc][0] = dx/len; dc.lightDir[lc][1] = dy/len; dc.lightDir[lc][2] = dz/len; dc.lightDir[lc][3] = 0.0f;
			dc.lightDiffuse[lc][0] = L.Diffuse.r; dc.lightDiffuse[lc][1] = L.Diffuse.g;
			dc.lightDiffuse[lc][2] = L.Diffuse.b; dc.lightDiffuse[lc][3] = L.Diffuse.a;
			++lc;
		}
		pd.lightCount = lc;
	}

	// vertex format from the bound VB
	if (rs.vertex_buffers[0]) {
		pd.vertexLayout.fvf       = rs.vertex_buffers[0]->FVF_Info().Get_FVF();
		pd.vertexLayout.stride[0] = rs.vertex_buffers[0]->FVF_Info().Get_FVF_Size();
	}
	pd.skinningEnabled = s_rhiGpuSkin && !s_rhiGpuSkinInstanced;   // Phase 1 (per-object UBO palette)
	pd.skinningInstanced = s_rhiGpuSkinInstanced;                  // Phase 2 (texel-buffer palette, gl_InstanceIndex)
	pd.skinningVertexPull = s_rhiGpuSkinVertexPull;               // Phase 3 (compute-deformed output SSBO, no vertex input)
	pd.topology = Rhi::Topology::TriangleList;

	// constants — transforms (transpose convention validated in iterate; material extracted later)
	// Read transforms directly from D3D to capture any immediate-mode hacks (e.g. ZBias
	// modifying the projection matrix directly on the device).
	{
		// Retro42: no D3D device to query — use the engine's cached transforms. These are
		// the SAME (transposed/D3D-layout) matrices the device would hold: render_state.world/view
		// (set transposed by Set_Transform) and the ProjectionMatrix member. The shader's
		// uProj*uView*uWorld*aPos (GL column-major reads them transposed) reproduces D3D's pos*W*V*P.
		memcpy(dc.world, &rs.world,                      sizeof(dc.world));
		memcpy(dc.view,  &rs.view,                       sizeof(dc.view));
		memcpy(dc.proj,  &DX8Wrapper::Peek_Projection_Matrix(), sizeof(dc.proj));
		// Texture-transform matrix for camera-space texgen (terrain cloud/lightmap, shroud). setShroudTex
		// (and the cloud setup) put the matrix at D3DTS_TEXTURE0+stage, so read it from whichever stage
		// actually uses texgen — terrain's shroud is on stage 0 (D3DTS_TEXTURE0) but the tree shroud is on
		// stage 1 (setShroudTex(1) -> D3DTS_TEXTURE1). The shader has one shared texgen matrix/vGenTexCoord,
		// matching at most one texgen stage per draw. Stored RAW like world/view (the GL column-major read
		// yields the transpose the column-vector shader needs). Harmless when no stage uses texgen.
		unsigned texMatStage = 0;
		for (unsigned i = 0; i < 2; ++i) { if (pd.stages[i].texGenCameraSpace) { texMatStage = i; break; } }
		memcpy(dc.texMatrix, &DX8Wrapper::Get_DX8_Transform_Cached((D3DTRANSFORMSTATETYPE)(D3DTS_TEXTURE0 + texMatStage)), sizeof(dc.texMatrix));
		// Road/3-way-blend lightmap stage: uv offset from the cloud projection to the (unscrolled)
		// lightmap projection, consumed by texgen stages after the matrix owner (see rhi.h). Written
		// unconditionally — dc is the persistent s_rhiConsts, so a stale delta would otherwise leak
		// into later multi-texgen draws.
		dc.texGenDelta[0] = s_roadLight ? s_roadLightDelta[0] : 0.0f;
		dc.texGenDelta[1] = s_roadLight ? s_roadLightDelta[1] : 0.0f;
		if (getenv("GENERALSX_DBG_NOISEMAT") && (pd.stages[0].texGenCameraSpace || pd.stages[1].texGenCameraSpace)) {
			static int s_nmn = 0;
			if (s_nmn++ < 2) fprintf(stderr, "[NOISEMAT ff] %.5f %.5f %.5f %.5f | %.5f %.5f %.5f %.5f | %.5f %.5f %.5f %.5f | %.5f %.5f %.5f %.5f\n",
				dc.texMatrix[0],dc.texMatrix[1],dc.texMatrix[2],dc.texMatrix[3],dc.texMatrix[4],dc.texMatrix[5],dc.texMatrix[6],dc.texMatrix[7],
				dc.texMatrix[8],dc.texMatrix[9],dc.texMatrix[10],dc.texMatrix[11],dc.texMatrix[12],dc.texMatrix[13],dc.texMatrix[14],dc.texMatrix[15]);
			// road/3-way noise draws: dump the texgen matrix + delta a few times (these are the draws
			// under investigation for the cloud "teeth"; the 2-print cap above is spent on the first
			// texgen draws of the process, usually the shroud).
			static int s_nmr = 0;
			if (s_roadCloud && s_nmr++ < 4) fprintf(stderr, "[NOISEMAT road] light=%d delta=(%.5f %.5f) M= %.6f %.6f %.6f %.6f | %.6f %.6f %.6f %.6f | %.6f %.6f %.6f %.6f | %.6f %.6f %.6f %.6f\n",
				(int)s_roadLight, dc.texGenDelta[0], dc.texGenDelta[1],
				dc.texMatrix[0],dc.texMatrix[1],dc.texMatrix[2],dc.texMatrix[3],dc.texMatrix[4],dc.texMatrix[5],dc.texMatrix[6],dc.texMatrix[7],
				dc.texMatrix[8],dc.texMatrix[9],dc.texMatrix[10],dc.texMatrix[11],dc.texMatrix[12],dc.texMatrix[13],dc.texMatrix[14],dc.texMatrix[15]);
		}
		// Tree wind sway (replaces Trees.vso). W3DTreeBuffer::drawTrees sets the wave vectors for the
		// duration of the tree draw; the ubershader displaces each vertex by treeSway[swayType].
		if (s_treeSway) {
			pd.treeSway = true;
			memcpy(dc.treeSway, s_glesTreeSwayData, sizeof(dc.treeSway));
		}
	}
}

// Retro42: return a cached RHI sampler that carries the wrap mode the engine cached for this
// texture stage (D3DTSS_ADDRESSU/V), for the backend to apply when it binds the texture. Samplers
// are created once per address combo and never freed (a handful of combos for the app lifetime).
static Rhi::SamplerHandle RhiWrapSamplerForStage(unsigned stage)
{
	auto mapAddr = [](unsigned d3d) -> Rhi::AddressMode {
		switch (d3d) {
			case D3DTADDRESS_CLAMP:
			case D3DTADDRESS_BORDER:     return Rhi::AddressMode::Clamp;
			case D3DTADDRESS_MIRROR:
			case D3DTADDRESS_MIRRORONCE: return Rhi::AddressMode::Mirror;
			case D3DTADDRESS_WRAP:
			default:                     return Rhi::AddressMode::Wrap;  // includes the unset 0x12345678 sentinel
		}
	};
	Rhi::AddressMode u = mapAddr(DX8Wrapper::Get_DX8_Texture_Stage_State(stage, D3DTSS_ADDRESSU));
	Rhi::AddressMode v = mapAddr(DX8Wrapper::Get_DX8_Texture_Stage_State(stage, D3DTSS_ADDRESSV));
	// Honor D3DTSS_MIPFILTER=NONE (no mip sampling). Only an explicit NONE disables mips; the unset sentinel
	// and POINT/LINEAR keep mips on. The projected shadow decals (shadow.tga) set NONE — without this the
	// Vulkan sampler mip-blurs the soft shadow blob into long black streaks when minified on slopes.
	unsigned mipf = DX8Wrapper::Get_DX8_Texture_Stage_State(stage, D3DTSS_MIPFILTER);
	bool mipmap = (mipf != D3DTEXF_NONE);

	unsigned key = ((unsigned)u << 4) | (unsigned)v | (mipmap ? 0x100u : 0u);
	static std::map<unsigned, Rhi::SamplerHandle> s_cache;
	auto it = s_cache.find(key);
	if (it != s_cache.end()) return it->second;
	Rhi::SamplerDesc sd; sd.addrU = u; sd.addrV = v; sd.addrW = u; sd.mipmap = mipmap;
	Rhi::SamplerHandle sh = s_rhiDevice->CreateSampler(sd);
	s_cache[key] = sh;
	return sh;
}

// Retro42: issue one DX8 draw through the RHI instead of calling
// DrawIndexedPrimitive directly. Uses the s_rhiPipe/s_rhiConsts computed in
// Apply_Render_State_Changes and "adopts" the engine's current D3D buffers/textures
// (Option 2). Per-draw pipeline create + adopt + cleanup — churny but transitional.
static void DrawViaRhi(const RenderStateStruct& rs, unsigned primitive_type,
                       unsigned short start_index, unsigned short polygon_count,
                       unsigned short min_vertex_index, unsigned short vertex_count)
{
	// Vulkan-only: the buffers are RHI-owned (no D3D8 object); use the stored handle directly.
	DX8VertexBufferClass* vbClass = static_cast<DX8VertexBufferClass*>(rs.vertex_buffers[0]);
	DX8IndexBufferClass*  ibClass = static_cast<DX8IndexBufferClass*>(rs.index_buffer);
	if (!vbClass || !ibClass) return;

	Rhi::Topology topo = (primitive_type == D3DPT_TRIANGLESTRIP) ? Rhi::Topology::TriangleStrip
	                   : (primitive_type == D3DPT_LINELIST)      ? Rhi::Topology::LineList
	                                                             : Rhi::Topology::TriangleList;
	s_rhiPipe.topology = topo;
	// GENERALSX_SHADOWLOG=1: dump the resolved state of every unique stencil-enabled draw (the shadow-volume
	// fill pass should have colorWriteMask=0 or a ZERO/ONE blend so it's invisible; a visible black volume =
	// that state not reaching the pipeline). Deduped by state key.
	{
		static const bool s_shadowLog = getenv("GENERALSX_SHADOWLOG") != nullptr;
		if (s_shadowLog && (s_rhiPipe.stencilEnable || DX8Wrapper::Get_DX8_Render_State(D3DRS_STENCILENABLE))) {
			static std::set<uint64_t> seen;
			uint64_t k = ((uint64_t)s_rhiPipe.colorWriteMask) ^ ((uint64_t)s_rhiPipe.blendEnable<<8)
			           ^ ((uint64_t)(int)s_rhiPipe.srcBlend<<16) ^ ((uint64_t)(int)s_rhiPipe.dstBlend<<24)
			           ^ ((uint64_t)(int)s_rhiPipe.stencilFunc<<32) ^ ((uint64_t)(int)s_rhiPipe.stencilPass<<40);
			if (seen.insert(k).second) {
				StringClass nm = rs.Textures[0] ? rs.Textures[0]->Get_Texture_Name() : StringClass("(none)");
				fprintf(stderr, "[SHADOWLOG] stencilEn=%d cwMask=0x%X blendEn=%d src=%d dst=%d stFunc=%d stPass=%d stRef=0x%X verts=%u tex='%s'\n",
					s_rhiPipe.stencilEnable, s_rhiPipe.colorWriteMask, s_rhiPipe.blendEnable,
					(int)s_rhiPipe.srcBlend, (int)s_rhiPipe.dstBlend, (int)s_rhiPipe.stencilFunc,
					(int)s_rhiPipe.stencilPass, s_rhiPipe.stencilRef, (unsigned)vertex_count,
					nm.Peek_Buffer());
			}
		}
	}
	unsigned index_count = (topo == Rhi::Topology::TriangleStrip) ? (unsigned)(polygon_count + 2)
	                     : (topo == Rhi::Topology::LineList)       ? (unsigned)(polygon_count * 2)
	                                                              : (unsigned)(polygon_count * 3);

	// Unified terrain (see Set_RHI_Terrain_Unified): swap the terrain-tile draws onto the retail
	// terrain.pso equivalent. Injected here (not in BuildRhiState) because the enable happens in
	// the shader manager's set(), after BuildRhiState already derived s_rhiPipe.
	const bool terrainDraw = s_rhiTerrainUnified && EnsureTerrainShaders(s_rhiTerrainVariant);
	const Rhi::ShaderHandle savedVS = s_rhiPipe.vs, savedPS = s_rhiPipe.ps;
	if (terrainDraw) { s_rhiPipe.vs = s_terrainVS; s_rhiPipe.ps = s_terrainPS[s_rhiTerrainVariant]; }
	Rhi::PipelineHandle ph  = s_rhiDevice->CreatePipeline(s_rhiPipe);
	if (terrainDraw) { s_rhiPipe.vs = savedVS; s_rhiPipe.ps = savedPS; }
	// Soft alpha particles: the ubershader variant samples the scene-depth snapshot at slot 7.
	if (s_rhiSoftAlpha)
		s_rhiDevice->SetTexture(7, Rhi::TextureHandle{ Rhi::kSceneDepthTextureId }, Rhi::SamplerHandle{});
	Rhi::BufferHandle vbh, ibh;
	vbh.id = vbClass->Get_RHI_Handle();
	ibh.id = ibClass->Get_RHI_Handle();

	s_rhiDevice->SetPipeline(ph);
	s_rhiDevice->SetVertexBuffer(0, vbh, 0);
	// GPU skinning: bind the per-vertex bone-index stream at binding 1 (the VS reads location 8 from it).
	if (s_rhiGpuSkin && s_rhiBoneVB) { Rhi::BufferHandle bh; bh.id = s_rhiBoneVB; s_rhiDevice->SetVertexBuffer(1, bh, 0); }
	s_rhiDevice->SetIndexBuffer(ibh, Rhi::IndexType::U16);

	// Textures: RHI-owned — bind the stored handle directly every draw (the engine's D3D sampler/filter
	// state is baked into the pipeline; the backend sets sane default params).
	{
		// DIAG (GENERALSX_DRAWLOG=1): one line per unique stage-0 texture name + FVF, deduped, so we can
		// see WHICH textures the 2D UI path is drawing without per-frame spam.
		static const bool s_drawLog = getenv("GENERALSX_DRAWLOG") != nullptr;
		if (s_drawLog) {
			static std::set<unsigned> seen;
			unsigned h0 = rs.Textures[0] ? rs.Textures[0]->Get_RHI_Handle() : 0;
			if (seen.insert(h0).second) {
				StringClass nm = rs.Textures[0] ? rs.Textures[0]->Get_Texture_Name() : StringClass("(none)");
				fprintf(stderr, "[DRAWLOG] tex#%u fvf=0x%X verts=%u '%s'\n",
					h0, (unsigned)s_rhiPipe.vertexLayout.fvf, (unsigned)vertex_count, nm.Peek_Buffer());
			}
		}
		for (unsigned i = 0; i < s_rhiPipe.activeStageCount && i < 8; ++i) {
			Rhi::TextureHandle th; th.id = rs.Textures[i] ? rs.Textures[i]->Get_RHI_Handle() : 0;
			// Honor the engine's per-stage D3D address mode (WRAP by default; CLAMP for atlases like the
			// terrain texture/shroud) + mip filter (NONE for shadow decals). The backend applies this to
			// the texture object so tiling/scrolling surfaces (water) wrap instead of clamping to the edge.
			s_rhiDevice->SetTexture(i, th, RhiWrapSamplerForStage(i));
		}
		// Unbind units above the active stage count so a previous draw's textures/samplers don't leak
		// into this pipeline (stale/deleted bindings -> undefined sampling on strict drivers).
		for (unsigned i = s_rhiPipe.activeStageCount; i < 8; ++i)
			s_rhiDevice->SetTexture(i, Rhi::TextureHandle{}, Rhi::SamplerHandle{});
	}
	s_rhiDevice->SetConstants(s_rhiConsts);
	// Unified terrain: bind cloud/lightmap at slots 1/2 (the FF-derived activeStageCount is 1, so
	// the loops above bound only the atlas and reset slots 1+ to the dummy) and hand the two noise
	// texgen matrices to the vertex stage. Wrap+mips sampler — the retail noise stages use WRAP.
	if (terrainDraw) {
		Rhi::TextureHandle cth; cth.id = s_rhiTerrainCloudTex;
		Rhi::TextureHandle lth; lth.id = s_rhiTerrainLightTex;
		if (cth.id) s_rhiDevice->SetTexture(1, cth, RhiWrapSamplerForStage(2));
		if (lth.id) s_rhiDevice->SetTexture(2, lth, RhiWrapSamplerForStage(2));
		s_rhiDevice->SetUserConstants(Rhi::ShaderStage::Vertex, s_rhiTerrainMats, sizeof(s_rhiTerrainMats));
	}

	if (s_rhiGpuSkinInstanced || s_rhiGpuSkinVertexPull)   // Phase 2/3: one instanced draw for all instances of this model
		s_rhiDevice->DrawIndexedInstanced(index_count, s_rhiInstanceCount,
		                                  (unsigned)(start_index + rs.iba_offset), (int)(rs.index_base_offset + rs.vba_offset));
	else
		s_rhiDevice->DrawIndexed(index_count, (unsigned)(start_index + rs.iba_offset), (int)(rs.index_base_offset + rs.vba_offset),
		                         (unsigned)min_vertex_index, (unsigned)vertex_count);

	// VB/IB/textures are RHI-owned by the engine buffer/texture classes (freed in their dtors);
	// nothing transient to destroy here. Only the per-draw pipeline handle is ours.
	s_rhiDevice->Destroy(ph);

}

// Retro42 Vulkan: SOFT particles — the instanced additive billboards fade where they approach the
// geometry behind them (sampling the CaptureSceneDepth snapshot) instead of hard-clipping through
// terrain/buildings. Hand-written programmable pair: the vertex stage is the fixed-function
// generator's particle expansion (see the golden dump) plus a view-space-depth varying; the fragment
// stage linearizes the scene depth via the projection terms (D3D _33/_43) and scales the additive
// colour by the depth gap. GENERALSX_NOSOFTPART reverts; GENERALSX_SOFTPART_DIST = fade distance in
// world units (default 4).
static Rhi::ShaderHandle s_softPartVS{}, s_softPartPS{};
static bool EnsureSoftParticleShaders()
{
	if (s_softPartVS.id && s_softPartPS.id) return true;
	static bool failed = false;
	if (failed || !DX8Wrapper::Peek_RHI_Device()) return false;
	// rhi/shaders/softpart.{vert,frag} (embedded SPIR-V). The fade distance is the fixed
	// kSoftDist = 4.0 in the FS (the GENERALSX_SOFTPART_DIST/_DBG knobs were removed).
	Rhi::IDevice* dev = DX8Wrapper::Peek_RHI_Device();
	s_softPartVS = dev->CreateShader(Rhi::ShaderStage::Vertex, RhiSpv::softpart_vert, RhiSpv::softpart_vert_words * 4);
	s_softPartPS = dev->CreateShader(Rhi::ShaderStage::Pixel, RhiSpv::softpart_frag, RhiSpv::softpart_frag_words * 4);
	if (!s_softPartVS.id || !s_softPartPS.id) { failed = true; return false; }
	return true;
}

// Retro42 Vulkan: instanced particle billboards. The caller (PointGroupClass::Render) has set the
// particle ShaderClass/Texture/Material + identity world/view transforms; we build the pipeline from
// that (via Apply_Render_State_Changes -> s_rhiPipe/s_rhiConsts) but override it into particle-instancing
// mode with a per-instance vertex layout, then hand the contiguous instance array to the backend which
// streams it through its per-frame ring and GPU-expands one quad per instance. Vulkan-only.
void DX8Wrapper::Draw_Particles_Instanced(const void* instanceData, unsigned instanceStride, unsigned instanceCount)
{
	if (!s_rhiDevice || !instanceData || instanceCount == 0) return;
	Apply_Render_State_Changes();   // resolve the particle shader/texture/transforms into s_rhiPipe/s_rhiConsts

	// Soft particles: snapshot the scene depth (once per frame) and swap onto the depth-fading
	// programmable pair. Falls back to the generator's hard-edged particle shader if unavailable.
	static const bool s_noSoft = getenv("GENERALSX_NOSOFTPART") != nullptr;
	const bool soft = !s_noSoft && s_rhiDevice->CaptureSceneDepth() && EnsureSoftParticleShaders();

	Rhi::PipelineDesc pd = s_rhiPipe;
	pd.topology = Rhi::Topology::TriangleList;
	pd.particleInstanced = true;
	pd.cull = Rhi::CullMode::None;                 // particles are double-sided
	if (soft) { pd.vs = s_softPartVS; pd.ps = s_softPartPS; }
	Rhi::VertexLayout vl{};
	vl.attrs[0] = { 0, Rhi::Format::Float3, 0,  0 };   // center (view space)
	vl.attrs[1] = { 1, Rhi::Format::Float2, 12, 0 };   // size, angle
	vl.attrs[2] = { 2, Rhi::Format::BGRA8,  20, 0 };   // D3DCOLOR
	vl.attrs[3] = { 3, Rhi::Format::Float3, 24, 0 };   // frame UV offset.xy + scale.z
	vl.count = 4; vl.stride[0] = instanceStride; vl.instanced[0] = true;
	pd.vertexLayout = vl;

	Rhi::PipelineHandle ph = s_rhiDevice->CreatePipeline(pd);
	s_rhiDevice->SetPipeline(ph);
	for (unsigned i = 0; i < pd.activeStageCount && i < 8; ++i) {
		Rhi::TextureHandle th; th.id = render_state.Textures[i] ? render_state.Textures[i]->Get_RHI_Handle() : 0;
		s_rhiDevice->SetTexture(i, th, RhiWrapSamplerForStage(i));
	}
	for (unsigned i = pd.activeStageCount; i < 8; ++i) s_rhiDevice->SetTexture(i, Rhi::TextureHandle{}, Rhi::SamplerHandle{});
	if (soft) s_rhiDevice->SetTexture(7, Rhi::TextureHandle{ Rhi::kSceneDepthTextureId }, Rhi::SamplerHandle{});
	s_rhiDevice->SetConstants(s_rhiConsts);
	s_rhiDevice->DrawParticlesInstanced(instanceData, instanceStride, instanceCount);
	s_rhiDevice->Destroy(ph);
}

// Retro42 Vulkan: additive-particle instance BATCHING. Each PointGroupClass::Render accumulates its
// billboards here (grouped by texture) instead of issuing its own draw; DoParticles flushes them all at
// the end of particle rendering as a few instanced draws (one per texture) instead of ~500 tiny ones —
// the actual draw-call win, and it collapses the many-consecutive-draws case.
struct PartBatch { TextureClass* tex; unsigned stride; unsigned count; std::vector<char> bytes; };
static std::vector<PartBatch> s_partBatches;

void DX8Wrapper::Accumulate_Particles_Instanced(const void* data, unsigned stride, unsigned count, TextureClass* tex)
{
	if (!data || count == 0 || stride == 0) return;
	PartBatch* b = nullptr;
	for (auto& pb : s_partBatches) if (pb.tex == tex && pb.stride == stride) { b = &pb; break; }
	if (!b) { s_partBatches.push_back(PartBatch{ tex, stride, 0, {} }); b = &s_partBatches.back(); }
	const char* d = (const char*)data;
	b->bytes.insert(b->bytes.end(), d, d + (size_t)stride * count);
	b->count += count;
}

void DX8Wrapper::Flush_Particle_Batches()
{
	if (s_partBatches.empty()) return;
	Matrix4x4 pident(true);
	Set_Transform(D3DTS_WORLD, pident);   // billboards are already in view space
	Set_Transform(D3DTS_VIEW, pident);
	ShaderClass sh = ShaderClass::_PresetAdditiveShader;   // all batched here are additive (SRC=ONE,DST=ONE)
	sh.Set_Primary_Gradient(ShaderClass::GRADIENT_MODULATE);
	sh.Set_Texturing(ShaderClass::TEXTURING_ENABLE);
	sh.Set_Cull_Mode(ShaderClass::CULL_MODE_DISABLE);
	for (auto& b : s_partBatches) {
		Set_Shader(sh);
		Set_Texture(0, b.tex);
		Draw_Particles_Instanced(b.bytes.data(), b.stride, b.count);
	}
	s_partBatches.clear();
}
// Retro42: live device-status query wrapping
// TestCooperativeLevel, so effect/engine code stops touching the raw device for device-loss.
DX8Wrapper::DeviceStatus DX8Wrapper::Get_Device_Status()
{
	// Vulkan-only: no D3D8 device-loss concept — the swapchain is always usable. (Without this,
	// WW3D::Begin_Render would see DEVICE_LOST and skip ALL rendering.)
	return DEVICE_READY;
}

IDirect3DSurface8 *			DX8Wrapper::CurrentRenderTarget						= nullptr;
IDirect3DSurface8 *			DX8Wrapper::CurrentDepthBuffer						= nullptr;
IDirect3DSurface8 *			DX8Wrapper::DefaultRenderTarget						= nullptr;
IDirect3DSurface8 *			DX8Wrapper::DefaultDepthBuffer						= nullptr;
bool								DX8Wrapper::IsRenderToTexture							= false;

unsigned							DX8Wrapper::_MainThreadID								= 0;
bool								DX8Wrapper::CurrentDX8LightEnables[4];
bool								DX8Wrapper::IsDeviceLost;
int								DX8Wrapper::ZBias;
float								DX8Wrapper::ZNear;
float								DX8Wrapper::ZFar;
// GeneralsX @refactor BenderAI 10/02/2026 - Use Matrix4x4 not D3DMATRIX (fighter19 pattern)
Matrix4x4						DX8Wrapper::ProjectionMatrix;
Matrix4x4						DX8Wrapper::DX8Transforms[D3DTS_WORLD+1];

DX8Caps*							DX8Wrapper::CurrentCaps = nullptr;

// Hack test... this disables rendering of batches of too few polygons.
unsigned							DX8Wrapper::DrawPolygonLowBoundLimit=0;

D3DADAPTER_IDENTIFIER8		DX8Wrapper::CurrentAdapterIdentifier;

unsigned long DX8Wrapper::FrameCount = 0;

bool								_DX8SingleThreaded										= false;

static DynamicVectorClass<StringClass>					_RenderDeviceNameTable;
static DynamicVectorClass<StringClass>					_RenderDeviceShortNameTable;
static DynamicVectorClass<RenderDeviceDescClass>	_RenderDeviceDescriptionTable;


typedef IDirect3D8* (WINAPI *Direct3DCreate8Type) (UINT SDKVersion);
Direct3DCreate8Type	Direct3DCreate8Ptr = nullptr;
HINSTANCE D3D8Lib = nullptr;

DX8_CleanupHook	 *DX8Wrapper::m_pCleanupHook=nullptr;
#ifdef EXTENDED_STATS
DX8_Stats	 DX8Wrapper::stats;
#endif
// Called once per frame from W3DDisplay::draw(). Checks if the window size
// changed since last frame and reconfigures pillarbox accordingly.
void DX8Wrapper::Pillarbox_Process_Resize()
{
	if (!D3DDevice) return;

	int physW = 0, physH = 0;
	float density = 1.0f;
	if (!GetWindowSize(physW, physH, density)) {
		if (!IsWindowed) {
			// GeneralsX @bugfix GitHub Copilot 27/04/2026 SDL fullscreen transitions can change window pixel size
			// after device creation. Fall back to native display size so we can re-sync the backbuffer.
			if (!GetNativeDisplaySize(physW, physH, density)) {
				return;
			}
		}
		else {
			return;
		}
	}

	// Nothing to do if backbuffer already matches window
	if ((int)_PresentParameters.BackBufferWidth == physW &&
		(int)_PresentParameters.BackBufferHeight == physH) return;

	Pillarbox_Cleanup();
	_PresentParameters.BackBufferWidth = physW;
	_PresentParameters.BackBufferHeight = physH;

	if (!Reset_Device()) {
		_PresentParameters.BackBufferWidth = ResolutionWidth;
		_PresentParameters.BackBufferHeight = ResolutionHeight;
		Reset_Device();
		return;
	}

	Pillarbox_Setup(ResolutionWidth, ResolutionHeight);
}

/***********************************************************************************
**
** DX8Wrapper Implementation
**
***********************************************************************************/

void Log_DX8_ErrorCode(unsigned res)
{
	char tmp[256]="";

	HRESULT new_res=D3DXGetErrorStringA(
		res,
		tmp,
		sizeof(tmp));

	if (new_res==D3D_OK) {
		WWDEBUG_SAY((tmp));
	}

	WWASSERT(0);
}

void Non_Fatal_Log_DX8_ErrorCode(unsigned res,const char * file,int line)
{
	char tmp[256]="";

	HRESULT new_res=D3DXGetErrorStringA(
		res,
		tmp,
		sizeof(tmp));

	if (new_res==D3D_OK) {
		WWDEBUG_SAY(("DX8 Error: %s, File: %s, Line: %d",tmp,file,line));
	}
}

// TheSuperHackers @info helmutbuhler 14/04/2025
// Helper function that moves x and y such that the inner rect fits into the outer rect.
// If the inner rect already is in the outer rect, then this does nothing.
// If the inner rect is larger than the outer rect, then the inner rect will be aligned to the top left of the outer rect.
void MoveRectIntoOtherRect(const RECT& inner, const RECT& outer, int* x, int* y)
{
	int dx = 0;
	if (inner.right > outer.right)
		dx = outer.right-inner.right;
	if (inner.left < outer.left)
		dx = outer.left-inner.left;

	int dy = 0;
	if (inner.bottom > outer.bottom)
		dy = outer.bottom-inner.bottom;
	if (inner.top < outer.top)
		dy = outer.top-inner.top;

	*x += dx;
	*y += dy;
}


bool DX8Wrapper::Init(void * hwnd, bool lite)
{
	WWASSERT(!IsInitted);

	// zero memory
	memset(Textures,0,sizeof(IDirect3DBaseTexture8*)*MAX_TEXTURE_STAGES);
	memset(RenderStates,0,sizeof(unsigned)*256);
	memset(TextureStageStates,0,sizeof(unsigned)*32*MAX_TEXTURE_STAGES);
	memset(Vertex_Shader_Constants,0,sizeof(Vector4)*MAX_VERTEX_SHADER_CONSTANTS);
	memset(Pixel_Shader_Constants,0,sizeof(Vector4)*MAX_PIXEL_SHADER_CONSTANTS);
	memset(&render_state,0,sizeof(RenderStateStruct));
	memset(Shadow_Map,0,sizeof(ZTextureClass*)*MAX_SHADOW_MAPS);

	/*
	** Initialize all variables!
	*/
	_Hwnd = (HWND)hwnd;
	_MainThreadID=ThreadClass::_Get_Current_Thread_ID();
	WWDEBUG_SAY(("DX8Wrapper main thread: 0x%x",_MainThreadID));
	CurRenderDevice = -1;
	ResolutionWidth = DEFAULT_RESOLUTION_WIDTH;
	ResolutionHeight = DEFAULT_RESOLUTION_HEIGHT;
	// Initialize Render2DClass Screen Resolution
	Render2DClass::Set_Screen_Resolution( RectClass( 0, 0, ResolutionWidth, ResolutionHeight ) );
	BitDepth = DEFAULT_BIT_DEPTH;
	IsWindowed = false;
	DX8Wrapper_IsWindowed = false;

	for (int light=0;light<4;++light) CurrentDX8LightEnables[light]=false;

	//old_vertex_shader; TODO
	//old_sr_shader;
	//current_shader;

	//world_identity;
	//CurrentFogColor;

	D3DInterface = nullptr;
	D3DDevice = nullptr;

	WWDEBUG_SAY(("Reset DX8Wrapper statistics"));
	Reset_Statistics();

	Invalidate_Cached_Render_States();

	if (!lite) {
		// Vulkan-only: no D3D8 interface to load/enumerate. Register one synthetic render device so
		// Set_Render_Device()/Create_Device() proceed; the native Vulkan RHI device is created later
		// in Create_Device().
		RenderDeviceDescClass desc;
		desc.set_device_name("Vulkan (native)");
		desc.set_driver_name("Vulkan");
		desc.set_driver_version("1.1");
		desc.add_resolution(DEFAULT_RESOLUTION_WIDTH, DEFAULT_RESOLUTION_HEIGHT, DEFAULT_BIT_DEPTH);
		_RenderDeviceNameTable.Add(StringClass("Vulkan (native)", true));
		_RenderDeviceShortNameTable.Add(StringClass("Vulkan", true));
		_RenderDeviceDescriptionTable.Add(desc);
		IsInitted = true;
		fprintf(stderr, "[RHI] DX8Wrapper::Init — Vulkan mode (no D3D8 device); synthetic render device registered\n");
	}

	return true;
}

void DX8Wrapper::Shutdown()
{
	if (D3DDevice) {

		Set_Render_Target ((IDirect3DSurface8 *)nullptr);
		Release_Device();
	}

	if (D3DInterface) {
		D3DInterface->Release();
		D3DInterface=nullptr;

	}

	if (CurrentCaps)
	{
		int max=CurrentCaps->Get_Max_Textures_Per_Pass();
		for (int i = 0; i < max; i++)
		{
			if (Textures[i])
			{
				Textures[i]->Release();
				Textures[i] = nullptr;
			}
		}
	}

	if (D3D8Lib) {
		FreeLibrary(D3D8Lib);
		D3D8Lib = nullptr;
	}

	_RenderDeviceNameTable.Clear();		 // note - Delete_All() resizes the vector, causing a reallocation.  Clear is better. jba.
	_RenderDeviceShortNameTable.Clear();
	_RenderDeviceDescriptionTable.Clear();

	DX8Caps::Shutdown();
	IsInitted = false;		// 010803 srj
}

void DX8Wrapper::Do_Onetime_Device_Dependent_Inits()
{
	/*
	** Set Global render states (some of which depend on caps)
	*/
	Compute_Caps(D3DFormat_To_WW3DFormat(DisplayFormat));

   /*
	** Initialize any other subsystems inside of WW3D
	*/
	MissingTexture::_Init();
	TextureFilterClass::_Init_Filters(
		(TextureFilterClass::TextureFilterMode)WW3D::Get_Texture_Filter(),
		(TextureFilterClass::AnisotropicFilterMode)WW3D::Get_Anisotropy_Level()
	);
	TheDX8MeshRenderer.Init();
	SHD_INIT;
	BoxRenderObjClass::Init();
	VertexMaterialClass::Init();
	PointGroupClass::_Init(); // This needs the VertexMaterialClass to be initted
	ShatterSystem::Init();
	TextureLoader::Init();

	Set_Default_Global_Render_States();
}

inline DWORD F2DW(float f) { return *((unsigned*)&f); }
void DX8Wrapper::Set_Default_Global_Render_States()
{
	DX8_THREAD_ASSERT();
	const D3DCAPS8 &caps = Get_Current_Caps()->Get_DX8_Caps();

	Set_DX8_Render_State(D3DRS_RANGEFOGENABLE, (caps.RasterCaps & D3DPRASTERCAPS_FOGRANGE) ? TRUE : FALSE);
	Set_DX8_Render_State(D3DRS_FOGTABLEMODE, D3DFOG_NONE);
	Set_DX8_Render_State(D3DRS_FOGVERTEXMODE, D3DFOG_LINEAR);
	Set_DX8_Render_State(D3DRS_SPECULARMATERIALSOURCE, D3DMCS_MATERIAL);
	Set_DX8_Render_State(D3DRS_COLORVERTEX, TRUE);
	Set_DX8_Render_State(D3DRS_ZBIAS,0);
	Set_DX8_Texture_Stage_State(1, D3DTSS_BUMPENVLSCALE, F2DW(1.0f));
	Set_DX8_Texture_Stage_State(1, D3DTSS_BUMPENVLOFFSET, F2DW(0.0f));
	Set_DX8_Texture_Stage_State(0, D3DTSS_BUMPENVMAT00,F2DW(1.0f));
	Set_DX8_Texture_Stage_State(0, D3DTSS_BUMPENVMAT01,F2DW(0.0f));
	Set_DX8_Texture_Stage_State(0, D3DTSS_BUMPENVMAT10,F2DW(0.0f));
	Set_DX8_Texture_Stage_State(0, D3DTSS_BUMPENVMAT11,F2DW(1.0f));

//	Set_DX8_Render_State(D3DRS_CULLMODE, D3DCULL_CW);
	// Set dither mode here?
}

void DX8Wrapper::Invalidate_Cached_Render_States()
{
	render_state_changed=0;

	int a;
	for (a=0;a<sizeof(RenderStates)/sizeof(unsigned);++a) {
		RenderStates[a]=0x12345678;
	}
	for (a=0;a<MAX_TEXTURE_STAGES;++a)
	{
		for (int b=0; b<32;b++)
		{
			TextureStageStates[a][b]=0x12345678;
		}
		//Need to explicitly set texture to null, otherwise app will not be able to
		//set it to null because of redundant state checker. MW
		if (_Get_D3D_Device8())
			_Get_D3D_Device8()->SetTexture(a,nullptr);
		if (Textures[a] != nullptr) {
			Textures[a]->Release();
		}
		Textures[a]=nullptr;
	}

	ShaderClass::Invalidate();

	//Need to explicitly set render_state texture pointers to null. MW
	Release_Render_State();

	// (gth) clear the matrix shadows too
	memset(&DX8Transforms, 0, sizeof(DX8Transforms));
}

void DX8Wrapper::Set_Transform_Dirty()
{
	memset(&DX8Transforms, 0, sizeof(DX8Transforms));
	render_state_changed |= (unsigned)(WORLD_CHANGED | VIEW_CHANGED);
}

void DX8Wrapper::Do_Onetime_Device_Dependent_Shutdowns()
{
	/*
	** Shutdown ww3d systems
	*/
	int i;
	for (i=0;i<MAX_VERTEX_STREAMS;++i) {
		if (render_state.vertex_buffers[i]) render_state.vertex_buffers[i]->Release_Engine_Ref();
		REF_PTR_RELEASE(render_state.vertex_buffers[i]);
	}
	if (render_state.index_buffer) render_state.index_buffer->Release_Engine_Ref();
	REF_PTR_RELEASE(render_state.index_buffer);
	REF_PTR_RELEASE(render_state.material);
	for (i=0;i<CurrentCaps->Get_Max_Textures_Per_Pass();++i) REF_PTR_RELEASE(render_state.Textures[i]);


	TextureLoader::Deinit();
	SortingRendererClass::Deinit();
	DynamicVBAccessClass::_Deinit();
	DynamicIBAccessClass::_Deinit();
	ShatterSystem::Shutdown();
	PointGroupClass::_Shutdown();
	VertexMaterialClass::Shutdown();
	BoxRenderObjClass::Shutdown();
	SHD_SHUTDOWN;
	TheDX8MeshRenderer.Shutdown();
	MissingTexture::_Deinit();

	delete CurrentCaps;
	CurrentCaps=nullptr;

}


bool DX8Wrapper::Create_Device()
{
	WWASSERT(D3DDevice==nullptr);	// for now, once you've created a device, you're stuck with it!

	// Vulkan-only: no IDirect3DDevice8. Bring up the native Vulkan RHI device (it presents through its
	// own swapchain) and skip ALL D3D8 caps/adapter/device creation. From here the engine tolerates
	// _Get_D3D_Device8()==nullptr.
	_DX8SingleThreaded = true;
	s_rhiDevice = Rhi::CreateDevice(Rhi::Backend::Vulkan);
	if (!s_rhiDevice) { fprintf(stderr, "[RHI] Vulkan device creation FAILED\n"); return false; }
	Rhi::DeviceConfig cfg;
	cfg.nativeWindow = _Hwnd;                               // SDL_Window* (ApplicationHWnd)
	// Size the device to the ACTUAL drawable (window pixels), not the engine's present params —
	// the default framebuffer is the window, and viewport scaling + capture key off this.
	cfg.width        = TheDrawableW > 0 ? (uint32_t)TheDrawableW : _PresentParameters.BackBufferWidth;
	cfg.height       = TheDrawableH > 0 ? (uint32_t)TheDrawableH : _PresentParameters.BackBufferHeight;
	cfg.vsync        = true;
	// Vulkan presents itself via its own swapchain; it needs the SDL surface extensions + a
	// surface-creation callback (the backend TU can't call SDL).
#ifdef SAGE_HAS_VULKAN
	{
		uint32_t extCount = 0;
		cfg.vkInstanceExtensions     = GeneralsX_Vulkan_GetInstanceExtensions(&extCount);
		cfg.vkInstanceExtensionCount = extCount;
		cfg.vkCreateSurface          = &GeneralsX_Vulkan_CreateSurface;
		cfg.vkCreateSurfaceUser      = _Hwnd;              // the SDL_Window* to build a surface for
	}
#endif
	if (!s_rhiDevice->Init(cfg)) { fprintf(stderr, "[RHI] Vulkan device init FAILED\n"); return false; }
	fprintf(stderr, "[RHI] Vulkan backend device created (%ux%u)\n", cfg.width, cfg.height);
	Do_Onetime_Device_Dependent_Inits();
	return true;
}

// Retro42: window-resize entry point for the RHI backend. The SDL layer (SDL3GameEngine)
// calls this on SDL_EVENT_WINDOW_RESIZED with the new drawable pixel size. We update the RHI device's
// framebuffer size; the engine keeps rendering at its logical resolution and SetViewport rescales it
// to the new framebuffer (see m_logicalW/H tracking).
extern "C" void GeneralsX_RHI_OnResize(int w, int h)
{
	// TODO(vulkan): the RHI backend updated the RHI framebuffer size here; on Vulkan the swapchain is
	// recreated on VK_ERROR_OUT_OF_DATE instead, so this is a no-op. Wire s_rhiDevice->OnResize if
	// explicit resize handling is ever needed.
	(void)w; (void)h;
}

bool DX8Wrapper::Reset_Device(bool reload_assets)
{
	WWDEBUG_SAY(("Resetting device."));
	DX8_THREAD_ASSERT();
	if ((IsInitted) && (D3DDevice != nullptr)) {
		// Release all non-MANAGED stuff
		WW3D::_Invalidate_Textures();

		for (unsigned i=0;i<MAX_VERTEX_STREAMS;++i)
		{
			Set_Vertex_Buffer (nullptr,i);
		}
		Set_Index_Buffer (nullptr, 0);
		if (m_pCleanupHook) {
			m_pCleanupHook->ReleaseResources();
		}
		DynamicVBAccessClass::_Deinit();
		DynamicIBAccessClass::_Deinit();
		DX8TextureManagerClass::Release_Textures();
		SHD_SHUTDOWN_SHADERS;

		// Reset frame count to reflect the flipping chain being reset by Reset()
		FrameCount = 0;

		memset(Vertex_Shader_Constants,0,sizeof(Vector4)*MAX_VERTEX_SHADER_CONSTANTS);
		memset(Pixel_Shader_Constants,0,sizeof(Vector4)*MAX_PIXEL_SHADER_CONSTANTS);

		HRESULT hr=_Get_D3D_Device8()->TestCooperativeLevel();
		if (hr != D3DERR_DEVICELOST )
		{	DX8CALL_HRES(Reset(&_PresentParameters),hr)
			if (hr != D3D_OK)
				return false;	//reset failed.
		}
		else
			return false;	//device is lost and can't be reset.

		if (reload_assets)
		{
			DX8TextureManagerClass::Recreate_Textures();
			if (m_pCleanupHook) {
				m_pCleanupHook->ReAcquireResources();
			}
		}
		Invalidate_Cached_Render_States();
		Set_Default_Global_Render_States();
		SHD_INIT_SHADERS;
		WWDEBUG_SAY(("Device reset completed"));
		return true;
	}
	WWDEBUG_SAY(("Device reset failed"));
	return false;
}

void DX8Wrapper::Release_Device()
{
	Pillarbox_Cleanup();

	if (D3DDevice) {

		for (int a=0;a<MAX_TEXTURE_STAGES;++a)
		{	//release references to any textures that were used in last rendering call
			DX8CALL(SetTexture(a,nullptr));
		}

		DX8CALL(SetStreamSource(0, nullptr, 0));	//release reference count on last rendered vertex buffer
		DX8CALL(SetIndices(nullptr,0));	//release reference count on last rendered index buffer


		/*
		** Release the current vertex and index buffers
		*/
		for (unsigned i=0;i<MAX_VERTEX_STREAMS;++i)
		{
			if (render_state.vertex_buffers[i]) render_state.vertex_buffers[i]->Release_Engine_Ref();
			REF_PTR_RELEASE(render_state.vertex_buffers[i]);
		}
		if (render_state.index_buffer) render_state.index_buffer->Release_Engine_Ref();
		REF_PTR_RELEASE(render_state.index_buffer);

		/*
		** Shutdown all subsystems
		*/
		Do_Onetime_Device_Dependent_Shutdowns();

		// Retro42: tear down the RHI device before the borrowed D3D8
		// device goes away.
		if (s_rhiDevice) {
			Rhi::DestroyDevice(s_rhiDevice);
			s_rhiDevice = nullptr;
		}

		/*
		** Release the device
		*/

		D3DDevice->Release();
		D3DDevice=nullptr;
	}
}

void DX8Wrapper::Enumerate_Devices()
{
	DX8_Assert();

	int adapter_count = D3DInterface->GetAdapterCount();
	for (int adapter_index=0; adapter_index<adapter_count; adapter_index++) {

		D3DADAPTER_IDENTIFIER8 id;
		::ZeroMemory(&id, sizeof(D3DADAPTER_IDENTIFIER8));
		HRESULT res = D3DInterface->GetAdapterIdentifier(adapter_index,D3DENUM_NO_WHQL_LEVEL,&id);

		if (res == D3D_OK) {

			/*
			** Set up the render device description
			** TODO: Fill in more fields of the render device description?  (need some lookup tables)
			*/
			RenderDeviceDescClass desc;
			desc.set_device_name(id.Description);
			desc.set_driver_name(id.Driver);

			char buf[64];
			sprintf(buf,"%d.%d.%d.%d", //"%04x.%04x.%04x.%04x",
				HIWORD(id.DriverVersion.HighPart),
				LOWORD(id.DriverVersion.HighPart),
				HIWORD(id.DriverVersion.LowPart),
				LOWORD(id.DriverVersion.LowPart));

			desc.set_driver_version(buf);

			D3DInterface->GetDeviceCaps(adapter_index,WW3D_DEVTYPE,&desc.Caps);
			D3DInterface->GetAdapterIdentifier(adapter_index,D3DENUM_NO_WHQL_LEVEL,&desc.AdapterIdentifier);

			DX8Caps dx8caps(D3DInterface,desc.Caps,WW3D_FORMAT_UNKNOWN,desc.AdapterIdentifier);

			/*
			** Enumerate the resolutions
			*/
			desc.reset_resolution_list();
			int mode_count = D3DInterface->GetAdapterModeCount(adapter_index);
			for (int mode_index=0; mode_index<mode_count; mode_index++) {
				D3DDISPLAYMODE d3dmode;
				::ZeroMemory(&d3dmode, sizeof(D3DDISPLAYMODE));
				HRESULT res = D3DInterface->EnumAdapterModes(adapter_index,mode_index,&d3dmode);

				if (res == D3D_OK) {
					int bits = 0;
					switch (d3dmode.Format)
					{
						case D3DFMT_R8G8B8:
						case D3DFMT_A8R8G8B8:
						case D3DFMT_X8R8G8B8:		bits = 32; break;

						case D3DFMT_R5G6B5:
						case D3DFMT_X1R5G5B5:		bits = 16; break;
					}

					// Some cards fail in certain modes, DX8Caps keeps list of those.
					if (!dx8caps.Is_Valid_Display_Format(d3dmode.Width,d3dmode.Height,D3DFormat_To_WW3DFormat(d3dmode.Format))) {
						bits=0;
					}

					/*
					** If we recognize the format, add it to the list
					** TODO: should we handle more formats?  will any cards report more than 24 or 16 bit?
					*/
					if (bits != 0) {
						desc.add_resolution(d3dmode.Width,d3dmode.Height,bits);
					}
				}
			}

			// IML: If the device has one or more valid resolutions add it to the device list.
			// NOTE: Testing has shown that there are drivers with zero resolutions.
			if (desc.Enumerate_Resolutions().Count() > 0) {

				/*
				** Set up the device name
				*/
				StringClass device_name(id.Description,true);
				_RenderDeviceNameTable.Add(device_name);
				_RenderDeviceShortNameTable.Add(device_name);	// for now, just add the same name to the "pretty name table"

				/*
				** Add the render device to our table
				*/
				_RenderDeviceDescriptionTable.Add(desc);
			}
		}
	}
}

bool DX8Wrapper::Set_Any_Render_Device()
{
	// Try fullscreen first
	int dev_number = 0;
	for (; dev_number < _RenderDeviceNameTable.Count(); dev_number++) {
		if (Set_Render_Device(dev_number,-1,-1,-1,0,false)) {
			return true;
		}
	}

	// Then windowed
	for (dev_number = 0; dev_number < _RenderDeviceNameTable.Count(); dev_number++) {
		if (Set_Render_Device(dev_number,-1,-1,-1,1,false)) {
			return true;
		}
	}

	return false;
}

bool DX8Wrapper::Set_Render_Device
(
	const char * dev_name,
	int width,
	int height,
	int bits,
	int windowed,
	bool resize_window
)
{
	for ( int dev_number = 0; dev_number < _RenderDeviceNameTable.Count(); dev_number++) {
		if ( strcmp( dev_name, _RenderDeviceNameTable[dev_number]) == 0) {
			return Set_Render_Device( dev_number, width, height, bits, windowed, resize_window );
		}

		if ( strcmp( dev_name, _RenderDeviceShortNameTable[dev_number]) == 0) {
			return Set_Render_Device( dev_number, width, height, bits, windowed, resize_window );
		}
	}
	return false;
}

void DX8Wrapper::Get_Format_Name(unsigned int format, StringClass *tex_format)
{
		*tex_format="Unknown";
		switch (format) {
		case D3DFMT_A8R8G8B8: *tex_format="D3DFMT_A8R8G8B8"; break;
		case D3DFMT_R8G8B8: *tex_format="D3DFMT_R8G8B8"; break;
		case D3DFMT_A4R4G4B4: *tex_format="D3DFMT_A4R4G4B4"; break;
		case D3DFMT_A1R5G5B5: *tex_format="D3DFMT_A1R5G5B5"; break;
		case D3DFMT_R5G6B5: *tex_format="D3DFMT_R5G6B5"; break;
		case D3DFMT_L8: *tex_format="D3DFMT_L8"; break;
		case D3DFMT_A8: *tex_format="D3DFMT_A8"; break;
		case D3DFMT_P8: *tex_format="D3DFMT_P8"; break;
		case D3DFMT_X8R8G8B8: *tex_format="D3DFMT_X8R8G8B8"; break;
		case D3DFMT_X1R5G5B5: *tex_format="D3DFMT_X1R5G5B5"; break;
		case D3DFMT_R3G3B2: *tex_format="D3DFMT_R3G3B2"; break;
		case D3DFMT_A8R3G3B2: *tex_format="D3DFMT_A8R3G3B2"; break;
		case D3DFMT_X4R4G4B4: *tex_format="D3DFMT_X4R4G4B4"; break;
		case D3DFMT_A8P8: *tex_format="D3DFMT_A8P8"; break;
		case D3DFMT_A8L8: *tex_format="D3DFMT_A8L8"; break;
		case D3DFMT_A4L4: *tex_format="D3DFMT_A4L4"; break;
		case D3DFMT_V8U8: *tex_format="D3DFMT_V8U8"; break;
		case D3DFMT_L6V5U5: *tex_format="D3DFMT_L6V5U5"; break;
		case D3DFMT_X8L8V8U8: *tex_format="D3DFMT_X8L8V8U8"; break;
		case D3DFMT_Q8W8V8U8: *tex_format="D3DFMT_Q8W8V8U8"; break;
		case D3DFMT_V16U16: *tex_format="D3DFMT_V16U16"; break;
		case D3DFMT_W11V11U10: *tex_format="D3DFMT_W11V11U10"; break;
		case D3DFMT_UYVY: *tex_format="D3DFMT_UYVY"; break;
		case D3DFMT_YUY2: *tex_format="D3DFMT_YUY2"; break;
		case D3DFMT_DXT1: *tex_format="D3DFMT_DXT1"; break;
		case D3DFMT_DXT2: *tex_format="D3DFMT_DXT2"; break;
		case D3DFMT_DXT3: *tex_format="D3DFMT_DXT3"; break;
		case D3DFMT_DXT4: *tex_format="D3DFMT_DXT4"; break;
		case D3DFMT_DXT5: *tex_format="D3DFMT_DXT5"; break;
		case D3DFMT_D16_LOCKABLE: *tex_format="D3DFMT_D16_LOCKABLE"; break;
		case D3DFMT_D32: *tex_format="D3DFMT_D32"; break;
		case D3DFMT_D15S1: *tex_format="D3DFMT_D15S1"; break;
		case D3DFMT_D24S8: *tex_format="D3DFMT_D24S8"; break;
		case D3DFMT_D16: *tex_format="D3DFMT_D16"; break;
		case D3DFMT_D24X8: *tex_format="D3DFMT_D24X8"; break;
		case D3DFMT_D24X4S4: *tex_format="D3DFMT_D24X4S4"; break;
		default:	break;
		}
}

void DX8Wrapper::Resize_And_Position_Window()
{
	// Get the current dimensions of the 'render area' of the window
	RECT rect = { 0 };
	::GetClientRect (_Hwnd, &rect);

	// Is the window the correct size for this resolution?
	if ((rect.right-rect.left) != ResolutionWidth ||
			(rect.bottom-rect.top) != ResolutionHeight) {

		// Calculate what the main window's bounding rectangle should be to
		// accommodate this resolution
		rect.left = 0;
		rect.top = 0;
		rect.right = ResolutionWidth;
		rect.bottom = ResolutionHeight;
		DWORD dwstyle = ::GetWindowLong (_Hwnd, GWL_STYLE);
		AdjustWindowRect (&rect, dwstyle, FALSE);
		int width = rect.right-rect.left;
		int height = rect.bottom-rect.top;

		// Resize the window to fit this resolution
		if (!IsWindowed)
		{
			#ifdef _WIN32
			::SetWindowPos(_Hwnd, HWND_TOPMOST, 0, 0, width, height, 0);

			DEBUG_LOG(("Window resized to w:%d h:%d", width, height));
			#else
			// GeneralsX @bugfix GitHub Copilot 27/04/2026 On SDL platforms, fullscreen size is controlled by SDL display mode.
			// Forcing window size here can lock fullscreen transitions to the game resolution (for example 1024x768).
			DEBUG_LOG(("Skipping explicit fullscreen resize on SDL platform"));
			#endif
		}
		else
		{
#ifdef _WIN32
			// TheSuperHackers @feature helmutbuhler 14/04/2025
			// Center the window in the workarea of the monitor it is on.
			MONITORINFO mi = {sizeof(MONITORINFO)};
			GetMonitorInfo(MonitorFromWindow(_Hwnd, MONITOR_DEFAULTTOPRIMARY), &mi);
			int left = (mi.rcWork.left + mi.rcWork.right - width) / 2;
			int top  = (mi.rcWork.top + mi.rcWork.bottom - height) / 2;

			// TheSuperHackers @feature helmutbuhler 14/04/2025
			// Move the window to try fit it into the monitor area, if one of its dimensions is larger than the work area.
			// Otherwise align the window to the top left edges, if it is even larger than the monitor area.
			RECT rectClient;
			rectClient.left = left - rect.left;
			rectClient.top = top - rect.top;
			rectClient.right = rectClient.left + ResolutionWidth;
			rectClient.bottom = rectClient.top + ResolutionHeight;
			MoveRectIntoOtherRect(rectClient, mi.rcMonitor, &left, &top);

			::SetWindowPos (_Hwnd, nullptr, left, top, width, height, SWP_NOZORDER);

			DEBUG_LOG(("Window positioned to x:%d y:%d, resized to w:%d h:%d", left, top, width, height));
#else
			// GeneralsX @build BenderAI 10/02/2026 - SDL3 window management on Linux (no Monitor API needed)
			::SetWindowPos (_Hwnd, nullptr, 0, 0, width, height, SWP_NOZORDER);

			DEBUG_LOG(("Window resized (Linux/SDL) to w:%d h:%d", width, height));
#endif
		}
	}
}

bool DX8Wrapper::Set_Render_Device(int dev, int width, int height, int bits, int windowed,
								   bool resize_window,bool reset_device, bool restore_assets)
{
	WWASSERT(IsInitted);
	WWASSERT(dev >= -1);
	WWASSERT(dev < _RenderDeviceNameTable.Count());

	/*
	** If user has never selected a render device, start out with device 0
	*/
	if ((CurRenderDevice == -1) && (dev == -1)) {
		CurRenderDevice = 0;
	} else if (dev != -1) {
		CurRenderDevice = dev;
	}

	/*
	** If user doesn't want to change res, set the res variables to match the
	** current resolution
	*/
	if (width != -1)		ResolutionWidth = width;
	if (height != -1)		ResolutionHeight = height;

	if (bits != -1)		BitDepth = bits;
	if (windowed != -1)	IsWindowed = (windowed != 0);
	DX8Wrapper_IsWindowed = IsWindowed;

	WWDEBUG_SAY(("Attempting Set_Render_Device: name: %s (%s:%s), width: %d, height: %d, windowed: %d",
		_RenderDeviceNameTable[CurRenderDevice].str(),_RenderDeviceDescriptionTable[CurRenderDevice].Get_Driver_Name(),
		_RenderDeviceDescriptionTable[CurRenderDevice].Get_Driver_Version(),ResolutionWidth,ResolutionHeight,(IsWindowed ? 1 : 0)));

	// PWG 4/13/2000 - changed so that if you say to resize the window it resizes
	// regardless of whether its windowed or not as OpenGL resizes its self around
	// the caption and edges of the window type you provide, so its important to
	// push the client area to be the size you really want.
	// if ( resize_window && windowed ) {
	if (resize_window) {
		Resize_And_Position_Window();
	}
	//must be either resetting existing device or creating a new one.
	WWASSERT(reset_device || D3DDevice == nullptr);

	/*
	** Initialize values for D3DPRESENT_PARAMETERS members.
	*/
	::ZeroMemory(&_PresentParameters, sizeof(D3DPRESENT_PARAMETERS));

	Resolve_Present_BackBuffer_Size(
		ResolutionWidth,
		ResolutionHeight,
		IsWindowed,
		_PresentParameters.BackBufferWidth,
		_PresentParameters.BackBufferHeight);
	_PresentParameters.BackBufferCount = IsWindowed ? 1 : 2;

	//I changed this to discard all the time (even when full-screen) since that the most efficient. 07-16-03 MW:
	_PresentParameters.SwapEffect = D3DSWAPEFFECT_DISCARD;//IsWindowed ? D3DSWAPEFFECT_DISCARD : D3DSWAPEFFECT_FLIP;		// Shouldn't this be D3DSWAPEFFECT_FLIP?
	_PresentParameters.hDeviceWindow = _Hwnd;
	#ifndef _WIN32
	// GeneralsX @bugfix xorza 14/04/2026 Force DXVK to use windowed presentation mode on Linux.
	// DXVK's SDL3 WSI calls SDL_SetWindowPosition during fullscreen entry which Wayland rejects.
	// SDL3 native fullscreen is applied separately after device creation (see W3DDisplay::init).
	_PresentParameters.Windowed = TRUE;
	#else
	_PresentParameters.Windowed = IsWindowed;
	#endif

	_PresentParameters.EnableAutoDepthStencil = TRUE;				// Driver will attempt to match Z-buffer depth
	_PresentParameters.Flags=0;											// We're not going to lock the backbuffer

	_PresentParameters.FullScreen_PresentationInterval = D3DPRESENT_INTERVAL_DEFAULT;
	_PresentParameters.FullScreen_RefreshRateInHz = D3DPRESENT_RATE_DEFAULT;

	// Retro42: there is no D3DInterface to negotiate display/
	// Z formats against. Pick sane formats and create the RHI device directly, skipping all the
	// D3D8 format/Z-mode probing below.
	{
		DisplayFormat = _PresentParameters.BackBufferFormat = D3DFMT_A8R8G8B8;
		_PresentParameters.AutoDepthStencilFormat = D3DFMT_D24S8;
		bool ret = Create_Device();
		if (ret) {
			Render2DClass::Set_Screen_Resolution(RectClass(0, 0, ResolutionWidth, ResolutionHeight));
			Pillarbox_Setup(ResolutionWidth, ResolutionHeight);
		}
		return ret;
	}
}

bool DX8Wrapper::Set_Next_Render_Device()
{
	int new_dev = (CurRenderDevice + 1) % _RenderDeviceNameTable.Count();
	return Set_Render_Device(new_dev);
}

bool DX8Wrapper::Toggle_Windowed()
{
#ifdef WW3D_DX8
	// State OK?
	assert (IsInitted);
	if (IsInitted) {

		// Get information about the current render device's resolutions
		const RenderDeviceDescClass &render_device = Get_Render_Device_Desc ();
		const DynamicVectorClass<ResolutionDescClass> &resolutions = render_device.Enumerate_Resolutions ();

		// Loop through all the resolutions supported by the current device.
		// If we aren't currently running under one of these resolutions,
		// then we should probably		 to the closest resolution before
		// toggling the windowed state.
		int curr_res = -1;
		for (int res = 0;
		     (res < resolutions.Count ()) && (curr_res == -1);
			  res ++) {

			// Is this the resolution we are looking for?
			if ((resolutions[res].Width == ResolutionWidth) &&
				 (resolutions[res].Height == ResolutionHeight) &&
				 (resolutions[res].BitDepth == BitDepth)) {
				curr_res = res;
			}
		}

		if (curr_res == -1) {

			// We don't match any of the standard resolutions,
			// so set the first resolution and toggle the windowed state.
			return Set_Device_Resolution (resolutions[0].Width,
								 resolutions[0].Height,
								 resolutions[0].BitDepth,
								 !IsWindowed, true);
		} else {

			// Toggle the windowed state
			return Set_Device_Resolution (-1, -1, -1, !IsWindowed, true);
		}
	}
#endif //WW3D_DX8

	return false;
}

void DX8Wrapper::Set_Swap_Interval(int swap)
{
	switch (swap) {
		case 0: _PresentParameters.FullScreen_PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE; break;
		case 1: _PresentParameters.FullScreen_PresentationInterval = D3DPRESENT_INTERVAL_ONE ; break;
		case 2: _PresentParameters.FullScreen_PresentationInterval = D3DPRESENT_INTERVAL_TWO; break;
		case 3: _PresentParameters.FullScreen_PresentationInterval = D3DPRESENT_INTERVAL_THREE; break;
		default: _PresentParameters.FullScreen_PresentationInterval = D3DPRESENT_INTERVAL_ONE ; break;
	}

	WWDEBUG_SAY(("DX8Wrapper::Set_Swap_Interval is resetting the device."));
	Reset_Device();
}

int DX8Wrapper::Get_Swap_Interval()
{
	return _PresentParameters.FullScreen_PresentationInterval;
}

bool DX8Wrapper::Has_Stencil()
{
	// Vulkan-only: the swapchain always has an 8-bit stencil buffer, so stencil shadow volumes are
	// always available.
	return true;
}

int DX8Wrapper::Get_Render_Device_Count()
{
	return _RenderDeviceNameTable.Count();

}
int DX8Wrapper::Get_Render_Device()
{
	assert(IsInitted);
	return CurRenderDevice;
}

const RenderDeviceDescClass & DX8Wrapper::Get_Render_Device_Desc(int deviceidx)
{
	WWASSERT(IsInitted);

	if ((deviceidx == -1) && (CurRenderDevice == -1)) {
		CurRenderDevice = 0;
	}

	// if the device index is -1 then we want the current device
	if (deviceidx == -1) {
		WWASSERT(CurRenderDevice >= 0);
		WWASSERT(CurRenderDevice < _RenderDeviceNameTable.Count());
		return _RenderDeviceDescriptionTable[CurRenderDevice];
	}

	// We can only ask for multiple device information if the devices
	// have been detected.
	WWASSERT(deviceidx >= 0);
	WWASSERT(deviceidx < _RenderDeviceNameTable.Count());
	return _RenderDeviceDescriptionTable[deviceidx];
}

const char * DX8Wrapper::Get_Render_Device_Name(int device_index)
{
	device_index = device_index % _RenderDeviceShortNameTable.Count();
	return _RenderDeviceShortNameTable[device_index];
}

bool DX8Wrapper::Set_Device_Resolution(int width,int height,int bits,int windowed, bool resize_window)
{
	if (D3DDevice != nullptr) {

		if (width != -1) ResolutionWidth = width;
		if (height != -1) ResolutionHeight = height;

		if (resize_window)
		{
			Resize_And_Position_Window();
		}

		Resolve_Present_BackBuffer_Size(
			ResolutionWidth,
			ResolutionHeight,
			IsWindowed,
			_PresentParameters.BackBufferWidth,
			_PresentParameters.BackBufferHeight);

		// Release pillarbox RT before device reset
		Pillarbox_Cleanup();
#pragma message("TODO: support changing windowed status and changing the bit depth")
		WWDEBUG_SAY(("DX8Wrapper::Set_Device_Resolution is resetting the device."));
		bool ok = Reset_Device();
		if (ok) Pillarbox_Setup(ResolutionWidth, ResolutionHeight);
		return ok;
	} else {
		return false;
	}
}

void DX8Wrapper::Get_Device_Resolution(int & set_w,int & set_h,int & set_bits,bool & set_windowed)
{
	WWASSERT(IsInitted);

	set_w = ResolutionWidth;
	set_h = ResolutionHeight;
	set_bits = BitDepth;
	set_windowed = IsWindowed;
}

void DX8Wrapper::Get_Render_Target_Resolution(int & set_w,int & set_h,int & set_bits,bool & set_windowed)
{
	WWASSERT(IsInitted);

	if (CurrentRenderTarget != nullptr) {
		D3DSURFACE_DESC info;
		CurrentRenderTarget->GetDesc (&info);

		set_w				= info.Width;
		set_h				= info.Height;
		set_bits			= BitDepth;		// should we get the actual bit depth of the target?
		set_windowed	= IsWindowed;	// this doesn't really make sense for render targets (shouldn't matter)...

	} else {
		Get_Device_Resolution (set_w, set_h, set_bits, set_windowed);
	}
}

bool DX8Wrapper::Registry_Save_Render_Device( const char * sub_key )
{
	int	width, height, depth;
	bool	windowed;
	Get_Device_Resolution(width, height, depth, windowed);
	return Registry_Save_Render_Device(sub_key, CurRenderDevice, ResolutionWidth, ResolutionHeight, BitDepth, IsWindowed, TextureBitDepth);
}

bool DX8Wrapper::Registry_Save_Render_Device( const char *sub_key, int device, int width, int height, int depth, bool windowed, int texture_depth)
{
	RegistryClass * registry = W3DNEW RegistryClass( sub_key );
	WWASSERT( registry );

	if ( !registry->Is_Valid() ) {
		delete registry;
		WWDEBUG_SAY(( "Error getting Registry" ));
		return false;
	}

	registry->Set_String( VALUE_NAME_RENDER_DEVICE_NAME,
		_RenderDeviceShortNameTable[device] );
	registry->Set_Int( VALUE_NAME_RENDER_DEVICE_WIDTH,	width );
	registry->Set_Int( VALUE_NAME_RENDER_DEVICE_HEIGHT, height );
	registry->Set_Int( VALUE_NAME_RENDER_DEVICE_DEPTH, depth );
	registry->Set_Int( VALUE_NAME_RENDER_DEVICE_WINDOWED, windowed );
	registry->Set_Int( VALUE_NAME_RENDER_DEVICE_TEXTURE_DEPTH, texture_depth );

	delete registry;
	return true;
}

bool DX8Wrapper::Registry_Load_Render_Device( const char * sub_key, bool resize_window )
{
	char	name[ 200 ];
	int	width,height,depth,windowed;

	if (	Registry_Load_Render_Device(	sub_key,
													name,
													sizeof(name),
													width,
													height,
													depth,
													windowed,
													TextureBitDepth) &&
			(*name != 0))
	{
		WWDEBUG_SAY(( "Device %s (%d X %d) %d bit windowed:%d", name,width,height,depth,windowed));

		if (TextureBitDepth==16 || TextureBitDepth==32) {
//			WWDEBUG_SAY(( "Texture depth %d", TextureBitDepth));
		} else {
			WWDEBUG_SAY(( "Invalid texture depth %d, switching to 16 bits", TextureBitDepth));
			TextureBitDepth=16;
		}

		if ( Set_Render_Device( name, width,height,depth,windowed, resize_window ) != true) {
			if (depth==16) depth=32;
			else depth=16;
			if ( Set_Render_Device( name, width,height,depth,windowed, resize_window ) == true) {
				return true;
			}
			if (depth==16) depth=32;
			else depth=16;
			// we'll test resolutions down, so if start is 640, increase to begin with...
			if (width==640) {
				width=1024;
				height=768;
			}
			for(;;) {
				if (width>2048) {
					width=2048;
					height=1536;
				}
				else if (width>1920) {
					width=1920;
					height=1440;
				}
				else if (width>1600) {
					width=1600;
					height=1200;
				}
				else if (width>1280) {
					width=1280;
					height=1024;
				}
				else if (width>1024) {
					width=1024;
					height=768;
				}
				else if (width>800) {
					width=800;
					height=600;
				}
				else if (width!=640) {
					width=640;
					height=480;
				}
				else {
					return Set_Any_Render_Device();
				}
				for (int i=0;i<2;++i) {
					if ( Set_Render_Device( name, width,height,depth,windowed, resize_window ) == true) {
						return true;
					}
					if (depth==16) depth=32;
					else depth=16;
				}
			}
		}

		return true;
	}

	WWDEBUG_SAY(( "Error getting Registry" ));

	return Set_Any_Render_Device();
}

bool DX8Wrapper::Registry_Load_Render_Device( const char * sub_key, char *device, int device_len, int &width, int &height, int &depth, int &windowed, int &texture_depth)
{
	RegistryClass registry( sub_key );

	if ( registry.Is_Valid() ) {
		registry.Get_String( VALUE_NAME_RENDER_DEVICE_NAME,
			device, device_len);

		width =		registry.Get_Int( VALUE_NAME_RENDER_DEVICE_WIDTH, -1 );
		height =		registry.Get_Int( VALUE_NAME_RENDER_DEVICE_HEIGHT, -1 );
		depth =		registry.Get_Int( VALUE_NAME_RENDER_DEVICE_DEPTH, -1 );
		windowed =	registry.Get_Int( VALUE_NAME_RENDER_DEVICE_WINDOWED, -1 );
		texture_depth = registry.Get_Int( VALUE_NAME_RENDER_DEVICE_TEXTURE_DEPTH, -1 );
		return true;
	}
	*device=0;
	width=-1;
	height=-1;
	depth=-1;
	windowed=-1;
	texture_depth=-1;
	return false;
}


bool DX8Wrapper::Find_Color_And_Z_Mode(int resx,int resy,int bitdepth,D3DFORMAT * set_colorbuffer,D3DFORMAT * set_backbuffer,D3DFORMAT * set_zmode)
{
	static D3DFORMAT _formats16[] =
	{
		D3DFMT_R5G6B5,
		D3DFMT_X1R5G5B5,
		D3DFMT_A1R5G5B5
	};

	static D3DFORMAT _formats32[] =
	{
		D3DFMT_A8R8G8B8,
		D3DFMT_X8R8G8B8,
		D3DFMT_R8G8B8,
	};

	/*
	** Select the table that we're going to use to search for a valid backbuffer format
	*/
	D3DFORMAT * format_table = nullptr;
	int format_count = 0;

	if (BitDepth == 16) {
		format_table = _formats16;
		format_count = sizeof(_formats16) / sizeof(D3DFORMAT);
	} else {
		format_table = _formats32;
		format_count = sizeof(_formats32) / sizeof(D3DFORMAT);
	}

	/*
	** now search for a valid format
	*/
	bool found = false;
	unsigned int mode = 0;

	int format_index=0;
	for (; format_index < format_count; format_index++) {
		found |= Find_Color_Mode(format_table[format_index],resx,resy,&mode);
		if (found) break;
	}

	if (!found) {
		return false;
	} else {
		*set_backbuffer=*set_colorbuffer = format_table[format_index];
	}

	if (bitdepth==32 && *set_colorbuffer == D3DFMT_X8R8G8B8 && D3DInterface->CheckDeviceType(0,D3DDEVTYPE_HAL,*set_colorbuffer,D3DFMT_A8R8G8B8, TRUE) == D3D_OK)
	{	//promote 32-bit modes to include destination alpha when supported
		*set_backbuffer = D3DFMT_A8R8G8B8;
	}

	/*
	** We found a backbuffer format, now find a zbuffer format
	*/
	return Find_Z_Mode(*set_colorbuffer,*set_backbuffer, set_zmode);
};


// find the resolution mode with at least resx,resy with the highest supported
// refresh rate
bool DX8Wrapper::Find_Color_Mode(D3DFORMAT colorbuffer, int resx, int resy, UINT *mode)
{
	UINT i,j,modemax;
	UINT rx,ry;
	D3DDISPLAYMODE dmode;
	::ZeroMemory(&dmode, sizeof(D3DDISPLAYMODE));

	rx=(unsigned int) resx;
	ry=(unsigned int) resy;

	bool found=false;

	modemax=D3DInterface->GetAdapterModeCount(D3DADAPTER_DEFAULT);

	i=0;

	while (i<modemax && !found)
	{
		D3DInterface->EnumAdapterModes(D3DADAPTER_DEFAULT, i, &dmode);
		if (dmode.Width==rx && dmode.Height==ry && dmode.Format==colorbuffer) {
			WWDEBUG_SAY(("Found valid color mode.  Width = %d Height = %d Format = %d",dmode.Width,dmode.Height,dmode.Format));
			found=true;
		}
		i++;
	}

	i--; // this is the first valid mode

	// no match
	if (!found) {
		WWDEBUG_SAY(("Failed to find a valid color mode"));
		return false;
	}

	// go to the highest refresh rate in this mode
	bool stillok=true;

	j=i;
	while (j<modemax && stillok)
	{
		D3DInterface->EnumAdapterModes(D3DADAPTER_DEFAULT, j, &dmode);
		if (dmode.Width==rx && dmode.Height==ry && dmode.Format==colorbuffer)
			stillok=true; else stillok=false;
		j++;
	}

	if (stillok==false) *mode=j-2;
	else *mode=i;

	return true;
}

// Helper function to find a Z buffer mode for the colorbuffer
// Will look for greatest Z precision
bool DX8Wrapper::Find_Z_Mode(D3DFORMAT colorbuffer,D3DFORMAT backbuffer, D3DFORMAT *zmode)
{
	//MW: Swapped the next 2 tests so that Stencil modes get tested first.
	if (Test_Z_Mode(colorbuffer,backbuffer,D3DFMT_D24S8))
	{
		*zmode=D3DFMT_D24S8;
		WWDEBUG_SAY(("Found zbuffer mode D3DFMT_D24S8"));
		return true;
	}

	if (Test_Z_Mode(colorbuffer,backbuffer,D3DFMT_D32))
	{
		*zmode=D3DFMT_D32;
		WWDEBUG_SAY(("Found zbuffer mode D3DFMT_D32"));
		return true;
	}

	if (Test_Z_Mode(colorbuffer,backbuffer,D3DFMT_D24X8))
	{
		*zmode=D3DFMT_D24X8;
		WWDEBUG_SAY(("Found zbuffer mode D3DFMT_D24X8"));
		return true;
	}

	if (Test_Z_Mode(colorbuffer,backbuffer,D3DFMT_D24X4S4))
	{
		*zmode=D3DFMT_D24X4S4;
		WWDEBUG_SAY(("Found zbuffer mode D3DFMT_D24X4S4"));
		return true;
	}

	if (Test_Z_Mode(colorbuffer,backbuffer,D3DFMT_D16))
	{
		*zmode=D3DFMT_D16;
		WWDEBUG_SAY(("Found zbuffer mode D3DFMT_D16"));
		return true;
	}

	if (Test_Z_Mode(colorbuffer,backbuffer,D3DFMT_D15S1))
	{
		*zmode=D3DFMT_D15S1;
		WWDEBUG_SAY(("Found zbuffer mode D3DFMT_D15S1"));
		return true;
	}

	// can't find a match
	WWDEBUG_SAY(("Failed to find a valid zbuffer mode"));
	return false;
}

bool DX8Wrapper::Test_Z_Mode(D3DFORMAT colorbuffer,D3DFORMAT backbuffer, D3DFORMAT zmode)
{
	// See if we have this mode first
	if (FAILED(D3DInterface->CheckDeviceFormat(D3DADAPTER_DEFAULT,WW3D_DEVTYPE,
		colorbuffer,D3DUSAGE_DEPTHSTENCIL,D3DRTYPE_SURFACE,zmode)))
	{
		WWDEBUG_SAY(("CheckDeviceFormat failed.  Colorbuffer format = %d  Zbufferformat = %d",colorbuffer,zmode));
		return false;
	}

	// Then see if it matches the color buffer
	if(FAILED(D3DInterface->CheckDepthStencilMatch(D3DADAPTER_DEFAULT, WW3D_DEVTYPE,
		colorbuffer,backbuffer,zmode)))
	{
		WWDEBUG_SAY(("CheckDepthStencilMatch failed.  Colorbuffer format = %d  Backbuffer format = %d Zbufferformat = %d",colorbuffer,backbuffer,zmode));
		return false;
	}
	return true;
}


void DX8Wrapper::Reset_Statistics()
{
	FrameStatistics = DX8FrameStatistics();
	LastFrameStatistics = DX8FrameStatistics();
}

void DX8Wrapper::Begin_Statistics()
{
	FrameStatistics = DX8FrameStatistics();
}

void DX8Wrapper::End_Statistics()
{
	LastFrameStatistics = FrameStatistics;
}

const DX8FrameStatistics& DX8Wrapper::Get_Last_Frame_Statistics()
{
	return LastFrameStatistics;
}

unsigned long DX8Wrapper::Get_FrameCount() {return FrameCount;}

void DX8_Assert()
{
	WWASSERT(DX8Wrapper::_Get_D3D8());
	DX8_THREAD_ASSERT();
}

void DX8Wrapper::Begin_Scene()
{
	DX8_THREAD_ASSERT();

	// Vulkan-only: no D3D8 BeginScene; the RHI begins the frame.
	if (s_rhiDevice) s_rhiDevice->BeginFrame();

	// GeneralsX @build BenderAI 10/02/2026 - Embedded browser Windows-only
#ifdef _WIN32
	DX8WebBrowser::Update();
#endif
}

void DX8Wrapper::End_Scene(bool flip_frames)
{
	DX8_THREAD_ASSERT();

	// Vulkan-only: no D3D8 EndScene/Present. The RHI ends the frame (EndFrame presents via the
	// swapchain when flipping). Frame capture is handled inside the Vulkan backend's BeginFrame/
	// EndFrame, not here.
	if (s_rhiDevice && flip_frames) { s_rhiDevice->EndFrame(); FrameCount++; }
}


void DX8Wrapper::Flip_To_Primary()
{
	// If we are fullscreen and the current frame is odd then we need
	// to force a page flip to ensure that the first buffer in the flipping
	// chain is the one visible.
	if (!IsWindowed) {
		DX8_Assert();

		int numBuffers = (_PresentParameters.BackBufferCount + 1);
		int visibleBuffer = (FrameCount % numBuffers);
		int flipCount = ((numBuffers - visibleBuffer) % numBuffers);
		int resetAttempts = 0;

		while ((flipCount > 0) && (resetAttempts < 3)) {
			HRESULT hr = _Get_D3D_Device8()->TestCooperativeLevel();

			if (FAILED(hr)) {
				WWDEBUG_SAY(("TestCooperativeLevel Failed!"));

				if (D3DERR_DEVICELOST == hr) {
					IsDeviceLost=true;
					WWDEBUG_SAY(("DEVICELOST: Cannot flip to primary."));
					return;
				}
				IsDeviceLost=false;

				if (D3DERR_DEVICENOTRESET == hr) {
					WWDEBUG_SAY(("DEVICENOTRESET"));
					Reset_Device();
					resetAttempts++;
				}
			} else {
				WWDEBUG_SAY(("Flipping: %ld", FrameCount));
				hr = _Get_D3D_Device8()->Present(nullptr, nullptr, nullptr, nullptr);

				if (SUCCEEDED(hr)) {
					IsDeviceLost=false;
					FrameCount++;
					WWDEBUG_SAY(("Flip to primary succeeded %ld", FrameCount));
				}
				else {
					IsDeviceLost=true;
				}
			}

			--flipCount;
		}
	}
}


//**********************************************************************************************
//! Clear current render device
/*! KM
/* 5/17/02 KM Fixed support for render to texture with depth/stencil buffers
*/
void DX8Wrapper::Clear(bool clear_color, bool clear_z_stencil, const Vector3 &color, float dest_alpha, float z, unsigned int stencil)
{
	DX8_THREAD_ASSERT();

	// Retro42: route Clear through the RHI when enabled. The RHI
	// D3D8 backend replicates the "stencil only if present" logic below, so this is
	// behavior-identical; it's our first real RHI execution path.
	if (s_rhiDevice) {
		Rhi::ClearParams cp;
		cp.color = clear_color;
		cp.depthStencil = clear_z_stencil;
		cp.rgba[0] = color.X; cp.rgba[1] = color.Y; cp.rgba[2] = color.Z; cp.rgba[3] = dest_alpha;
		cp.depth = z; cp.stencil = stencil;
		s_rhiDevice->Clear(cp);
		return;
	}

	// If we try to clear a stencil buffer which is not there, the entire call will fail
	// KJM fixed this to get format from back buffer (incase render to texture is used)
	/*bool has_stencil = (	_PresentParameters.AutoDepthStencilFormat == D3DFMT_D15S1 ||
								_PresentParameters.AutoDepthStencilFormat == D3DFMT_D24S8 ||
								_PresentParameters.AutoDepthStencilFormat == D3DFMT_D24X4S4);*/
	bool has_stencil=false;
	IDirect3DSurface8* depthbuffer;

	_Get_D3D_Device8()->GetDepthStencilSurface(&depthbuffer);
	DX8_RECORD_DX8_CALLS();

	if (depthbuffer)
	{
		D3DSURFACE_DESC desc;
		depthbuffer->GetDesc(&desc);
		has_stencil=
		(
			desc.Format==D3DFMT_D15S1 ||
			desc.Format==D3DFMT_D24S8 ||
			desc.Format==D3DFMT_D24X4S4
		);

		// release ref
		depthbuffer->Release();
	}

	DWORD flags = 0;
	if (clear_color) flags |= D3DCLEAR_TARGET;
	if (clear_z_stencil) flags |= D3DCLEAR_ZBUFFER;
	if (clear_z_stencil && has_stencil) flags |= D3DCLEAR_STENCIL;
	if (flags)
	{
		DX8CALL(Clear(0, nullptr, flags, Convert_Color(color,dest_alpha), z, stencil));
	}
}

bool DX8Wrapper::Debug_Capture_BackBuffer_BMP(const char* path)
{
	IDirect3DDevice8* dev = _Get_D3D_Device8();
	if (!dev) { fprintf(stderr, "[CAP] no device\n"); return false; }

	IDirect3DSurface8* bb = nullptr;
	HRESULT hr = dev->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &bb);
	if (FAILED(hr) || !bb) { fprintf(stderr, "[CAP] GetBackBuffer failed 0x%lx\n", (unsigned long)hr); return false; }

	D3DSURFACE_DESC d; bb->GetDesc(&d);
	IDirect3DSurface8* sys = nullptr;
	hr = dev->CreateImageSurface(d.Width, d.Height, d.Format, &sys);
	if (FAILED(hr) || !sys) { fprintf(stderr, "[CAP] CreateImageSurface failed 0x%lx\n", (unsigned long)hr); bb->Release(); return false; }

	hr = dev->CopyRects(bb, nullptr, 0, sys, nullptr);
	fprintf(stderr, "[CAP] CopyRects hr=0x%lx fmt=%d %ux%u\n", (unsigned long)hr, (int)d.Format, d.Width, d.Height);

	D3DLOCKED_RECT lr;
	hr = sys->LockRect(&lr, nullptr, D3DLOCK_READONLY);
	if (FAILED(hr)) { fprintf(stderr, "[CAP] LockRect failed 0x%lx\n", (unsigned long)hr); sys->Release(); bb->Release(); return false; }

	FILE* f = fopen(path, "wb");
	if (!f) { fprintf(stderr, "[CAP] fopen '%s' failed\n", path); sys->UnlockRect(); sys->Release(); bb->Release(); return false; }

	const int W = (int)d.Width, H = (int)d.Height;
	const int rowSize = (W * 3 + 3) & ~3;            // padded to 4 bytes
	const unsigned dataSize = (unsigned)rowSize * H;
	const unsigned fileSize = 54 + dataSize;
	unsigned char fh[14] = {'B','M', 0,0,0,0, 0,0, 0,0, 54,0,0,0};
	fh[2]=fileSize&0xff; fh[3]=(fileSize>>8)&0xff; fh[4]=(fileSize>>16)&0xff; fh[5]=(fileSize>>24)&0xff;
	unsigned char ih[40] = {40,0,0,0, 0,0,0,0, 0,0,0,0, 1,0, 24,0, 0,0,0,0, 0,0,0,0, 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
	ih[4]=W&0xff; ih[5]=(W>>8)&0xff; ih[6]=(W>>16)&0xff; ih[7]=(W>>24)&0xff;
	ih[8]=H&0xff; ih[9]=(H>>8)&0xff; ih[10]=(H>>16)&0xff; ih[11]=(H>>24)&0xff;
	fwrite(fh,1,14,f); fwrite(ih,1,40,f);

	// Back buffer is 32-bit BGRA/BGRX (little-endian ARGB); BMP rows are bottom-up, BGR.
	std::vector<unsigned char> row(rowSize, 0);
	const unsigned char* base = (const unsigned char*)lr.pBits;
	for (int y = H - 1; y >= 0; --y) {
		const unsigned char* src = base + (size_t)y * lr.Pitch;
		for (int x = 0; x < W; ++x) { row[x*3+0]=src[x*4+0]; row[x*3+1]=src[x*4+1]; row[x*3+2]=src[x*4+2]; }
		fwrite(row.data(), 1, rowSize, f);
	}
	fclose(f);
	sys->UnlockRect(); sys->Release(); bb->Release();
	fprintf(stderr, "[CAP] wrote %s (%dx%d)\n", path, W, H);
	return true;
}

void DX8Wrapper::Set_Viewport(CONST D3DVIEWPORT8* pViewport)
{
	DX8_THREAD_ASSERT();
	// Retro42: route through the RHI when enabled (identical call).
	if (s_rhiDevice && pViewport) {
		s_rhiDevice->SetViewport((int)pViewport->X, (int)pViewport->Y,
		                         (int)pViewport->Width, (int)pViewport->Height,
		                         pViewport->MinZ, pViewport->MaxZ);
		return;
	}
	DX8CALL(SetViewport(pViewport));
}

// ----------------------------------------------------------------------------
//
// Set vertex buffer. A reference to previous vertex buffer is released and
// this one is assigned the current vertex buffer. The DX8 vertex buffer will
// actually be set in Apply() which is called by Draw_Indexed_Triangles().
//
// ----------------------------------------------------------------------------

void DX8Wrapper::Set_Vertex_Buffer(const VertexBufferClass* vb, unsigned stream)
{
	render_state.vba_offset=0;
	render_state.vba_count=0;
	if (render_state.vertex_buffers[stream]) {
		render_state.vertex_buffers[stream]->Release_Engine_Ref();
	}
	REF_PTR_SET(render_state.vertex_buffers[stream],const_cast<VertexBufferClass*>(vb));
	if (vb) {
		vb->Add_Engine_Ref();
		render_state.vertex_buffer_types[stream]=vb->Type();
	}
	else {
		render_state.vertex_buffer_types[stream]=BUFFER_TYPE_INVALID;
	}
	render_state_changed|=VERTEX_BUFFER_CHANGED;
}

// ----------------------------------------------------------------------------
//
// Set index buffer. A reference to previous index buffer is released and
// this one is assigned the current index buffer. The DX8 index buffer will
// actually be set in Apply() which is called by Draw_Indexed_Triangles().
//
// ----------------------------------------------------------------------------

void DX8Wrapper::Set_Index_Buffer(const IndexBufferClass* ib,unsigned short index_base_offset)
{
	render_state.iba_offset=0;
	if (render_state.index_buffer) {
		render_state.index_buffer->Release_Engine_Ref();
	}
	REF_PTR_SET(render_state.index_buffer,const_cast<IndexBufferClass*>(ib));
	render_state.index_base_offset=index_base_offset;
	if (ib) {
		ib->Add_Engine_Ref();
		render_state.index_buffer_type=ib->Type();
	}
	else {
		render_state.index_buffer_type=BUFFER_TYPE_INVALID;
	}
	render_state_changed|=INDEX_BUFFER_CHANGED;
}

// ----------------------------------------------------------------------------
//
// Set vertex buffer using dynamic access object.
//
// ----------------------------------------------------------------------------

void DX8Wrapper::Set_Vertex_Buffer(const DynamicVBAccessClass& vba_)
{
	// Release all streams (only one stream allowed in the legacy pipeline)
	for (int i=1;i<MAX_VERTEX_STREAMS;++i) {
		DX8Wrapper::Set_Vertex_Buffer(nullptr, i);
	}

	if (render_state.vertex_buffers[0]) render_state.vertex_buffers[0]->Release_Engine_Ref();
	DynamicVBAccessClass& vba=const_cast<DynamicVBAccessClass&>(vba_);
	render_state.vertex_buffer_types[0]=vba.Get_Type();
	render_state.vba_offset=vba.VertexBufferOffset;
	render_state.vba_count=vba.Get_Vertex_Count();
	REF_PTR_SET(render_state.vertex_buffers[0],vba.VertexBuffer);
	render_state.vertex_buffers[0]->Add_Engine_Ref();
	render_state_changed|=VERTEX_BUFFER_CHANGED;
	render_state_changed|=INDEX_BUFFER_CHANGED;		// vba_offset changes so index buffer needs to be reset as well.
}

// ----------------------------------------------------------------------------
//
// Set index buffer using dynamic access object.
//
// ----------------------------------------------------------------------------

void DX8Wrapper::Set_Index_Buffer(const DynamicIBAccessClass& iba_,unsigned short index_base_offset)
{
	if (render_state.index_buffer) render_state.index_buffer->Release_Engine_Ref();

	DynamicIBAccessClass& iba=const_cast<DynamicIBAccessClass&>(iba_);
	render_state.index_base_offset=index_base_offset;
	render_state.index_buffer_type=iba.Get_Type();
	render_state.iba_offset=iba.IndexBufferOffset;
	REF_PTR_SET(render_state.index_buffer,iba.IndexBuffer);
	render_state.index_buffer->Add_Engine_Ref();
	render_state_changed|=INDEX_BUFFER_CHANGED;
}

// ----------------------------------------------------------------------------
//
// Private function for the special case of rendering polygons from sorting
// index and vertex buffers.
//
// ----------------------------------------------------------------------------

void DX8Wrapper::Draw_Sorting_IB_VB(
	unsigned primitive_type,
	unsigned short start_index,
	unsigned short polygon_count,
	unsigned short min_vertex_index,
	unsigned short vertex_count)
{
	WWASSERT(render_state.vertex_buffer_types[0]==BUFFER_TYPE_SORTING || render_state.vertex_buffer_types[0]==BUFFER_TYPE_DYNAMIC_SORTING);
	WWASSERT(render_state.index_buffer_type==BUFFER_TYPE_SORTING || render_state.index_buffer_type==BUFFER_TYPE_DYNAMIC_SORTING);

	// Fill dynamic vertex buffer with sorting vertex buffer vertices
	DynamicVBAccessClass dyn_vb_access(BUFFER_TYPE_DYNAMIC_DX8,dynamic_fvf_type,vertex_count);
	{
		DynamicVBAccessClass::WriteLockClass lock(&dyn_vb_access);
		VertexFormatXYZNDUV2* src = static_cast<SortingVertexBufferClass*>(render_state.vertex_buffers[0])->VertexBuffer;
		VertexFormatXYZNDUV2* dest= lock.Get_Formatted_Vertex_Array();
		src += render_state.vba_offset + render_state.index_base_offset + min_vertex_index;
		unsigned  size = dyn_vb_access.FVF_Info().Get_FVF_Size()*vertex_count/sizeof(unsigned);
		unsigned *dest_u =(unsigned*) dest;
		unsigned *src_u = (unsigned*) src;

		for (unsigned i=0;i<size;++i) {
			*dest_u++=*src_u++;
		}
	}

	DX8CALL(SetStreamSource(
		0,
		static_cast<DX8VertexBufferClass*>(dyn_vb_access.VertexBuffer)->Get_DX8_Vertex_Buffer(),
		dyn_vb_access.FVF_Info().Get_FVF_Size()));
	// If using FVF format VB, set the FVF as vertex shader (may not be needed here KM)
	unsigned fvf=dyn_vb_access.FVF_Info().Get_FVF();
	if (fvf!=0) {
		DX8CALL(SetVertexShader(fvf));
	}
	DX8_RECORD_VERTEX_BUFFER_CHANGE();

	unsigned index_count=0;
	switch (primitive_type) {
	case D3DPT_TRIANGLELIST: index_count=polygon_count*3; break;
	case D3DPT_TRIANGLESTRIP: index_count=polygon_count+2; break;
	case D3DPT_TRIANGLEFAN: index_count=polygon_count+2; break;
	default: WWASSERT(0); break; // Unsupported primitive type
	}

	// Fill dynamic index buffer with sorting index buffer vertices
	DynamicIBAccessClass dyn_ib_access(BUFFER_TYPE_DYNAMIC_DX8,index_count);
	{
		DynamicIBAccessClass::WriteLockClass lock(&dyn_ib_access);
		unsigned short* dest=lock.Get_Index_Array();
		unsigned short* src=nullptr;
		src=static_cast<SortingIndexBufferClass*>(render_state.index_buffer)->index_buffer;
		src+=render_state.iba_offset+start_index;

		for (unsigned short i=0;i<index_count;++i) {
			unsigned short index=*src++;
			index-=min_vertex_index;
			WWASSERT(index<vertex_count);
			*dest++=index;
		}
	}

	DX8CALL(SetIndices(
		static_cast<DX8IndexBufferClass*>(dyn_ib_access.IndexBuffer)->Get_DX8_Index_Buffer(),
		dyn_vb_access.VertexBufferOffset));
	DX8_RECORD_INDEX_BUFFER_CHANGE();

	DX8_RECORD_DRAW_CALLS();
	DX8CALL(DrawIndexedPrimitive(
		D3DPT_TRIANGLELIST,
		0,		// start vertex
		vertex_count,
		dyn_ib_access.IndexBufferOffset,
		polygon_count));

	DX8_RECORD_RENDER(polygon_count,vertex_count,render_state.shader);
}

// ----------------------------------------------------------------------------
//
//
//
// ----------------------------------------------------------------------------

void DX8Wrapper::Draw(
	unsigned primitive_type,
	unsigned short start_index,
	unsigned short polygon_count,
	unsigned short min_vertex_index,
	unsigned short vertex_count)
{
	if (DrawPolygonLowBoundLimit && DrawPolygonLowBoundLimit>=polygon_count) return;

	DX8_THREAD_ASSERT();
	SNAPSHOT_SAY(("DX8 - draw"));

	Apply_Render_State_Changes();

	// Debug feature to disable triangle drawing...
	if (!_Is_Triangle_Draw_Enabled()) return;

#ifdef MESH_RENDER_SNAPSHOT_ENABLED
	if (WW3D::Is_Snapshot_Activated()) {
		DWORD passes=0;		// GeneralsX @build BenderAI 10/02/2026 - Use DWORD (32-bit) instead of unsigned long (platform-dependent)
		SNAPSHOT_SAY(("ValidateDevice:"));
		HRESULT res=D3DDevice->ValidateDevice(&passes);
		switch (res) {
		case D3D_OK:
			SNAPSHOT_SAY(("OK"));
			break;

		case D3DERR_CONFLICTINGTEXTUREFILTER:
			SNAPSHOT_SAY(("D3DERR_CONFLICTINGTEXTUREFILTER"));
			break;
		case D3DERR_CONFLICTINGTEXTUREPALETTE:
			SNAPSHOT_SAY(("D3DERR_CONFLICTINGTEXTUREPALETTE"));
			break;
		case D3DERR_DEVICELOST:
			SNAPSHOT_SAY(("D3DERR_DEVICELOST"));
			break;
		case D3DERR_TOOMANYOPERATIONS:
			SNAPSHOT_SAY(("D3DERR_TOOMANYOPERATIONS"));
			break;
		case D3DERR_UNSUPPORTEDALPHAARG:
			SNAPSHOT_SAY(("D3DERR_UNSUPPORTEDALPHAARG"));
			break;
		case D3DERR_UNSUPPORTEDALPHAOPERATION:
			SNAPSHOT_SAY(("D3DERR_UNSUPPORTEDALPHAOPERATION"));
			break;
		case D3DERR_UNSUPPORTEDCOLORARG:
			SNAPSHOT_SAY(("D3DERR_UNSUPPORTEDCOLORARG"));
			break;
		case D3DERR_UNSUPPORTEDCOLOROPERATION:
			SNAPSHOT_SAY(("D3DERR_UNSUPPORTEDCOLOROPERATION"));
			break;
		case D3DERR_UNSUPPORTEDFACTORVALUE:
			SNAPSHOT_SAY(("D3DERR_UNSUPPORTEDFACTORVALUE"));
			break;
		case D3DERR_UNSUPPORTEDTEXTUREFILTER:
			SNAPSHOT_SAY(("D3DERR_UNSUPPORTEDTEXTUREFILTER"));
			break;
		case D3DERR_WRONGTEXTUREFORMAT:
			SNAPSHOT_SAY(("D3DERR_WRONGTEXTUREFORMAT"));
			break;
		default:
			SNAPSHOT_SAY(("UNKNOWN Error"));
			break;
		}
	}
#endif	// MESH_RENDER_SNAPSHOT_ENABLED


	SNAPSHOT_SAY(("DX8 - draw %d polygons (%d vertices)",polygon_count,vertex_count));

	if (vertex_count<3) {
		min_vertex_index=0;
		switch (render_state.vertex_buffer_types[0]) {
		case BUFFER_TYPE_DX8:
		case BUFFER_TYPE_SORTING:
			vertex_count=render_state.vertex_buffers[0]->Get_Vertex_Count()-render_state.index_base_offset-render_state.vba_offset-min_vertex_index;
			break;
		case BUFFER_TYPE_DYNAMIC_DX8:
		case BUFFER_TYPE_DYNAMIC_SORTING:
			vertex_count=render_state.vba_count;
			break;
		}
	}

	switch (render_state.vertex_buffer_types[0]) {
	case BUFFER_TYPE_DX8:
	case BUFFER_TYPE_DYNAMIC_DX8:
		switch (render_state.index_buffer_type) {
		case BUFFER_TYPE_DX8:
		case BUFFER_TYPE_DYNAMIC_DX8:
			{
				// Retro42: route this draw through the RHI when enabled.
				if (s_rhiDevice) {
					DrawViaRhi(render_state, primitive_type, start_index, polygon_count, min_vertex_index, vertex_count);
					break;
				}
				DX8_RECORD_RENDER(polygon_count,vertex_count,render_state.shader);
				DX8_RECORD_DRAW_CALLS();
				DX8CALL(DrawIndexedPrimitive(
					(D3DPRIMITIVETYPE)primitive_type,
					min_vertex_index,
					vertex_count,
					start_index+render_state.iba_offset,
					polygon_count));
			}
			break;
		case BUFFER_TYPE_SORTING:
		case BUFFER_TYPE_DYNAMIC_SORTING:
			WWASSERT_PRINT(0,"VB and IB must of same type (sorting or dx8)");
			break;
		case BUFFER_TYPE_INVALID:
			WWASSERT(0);
			break;
		}
		break;
	case BUFFER_TYPE_SORTING:
	case BUFFER_TYPE_DYNAMIC_SORTING:
		switch (render_state.index_buffer_type) {
		case BUFFER_TYPE_DX8:
		case BUFFER_TYPE_DYNAMIC_DX8:
			WWASSERT_PRINT(0,"VB and IB must of same type (sorting or dx8)");
			break;
		case BUFFER_TYPE_SORTING:
		case BUFFER_TYPE_DYNAMIC_SORTING:
			Draw_Sorting_IB_VB(primitive_type,start_index,polygon_count,min_vertex_index,vertex_count);
			break;
		case BUFFER_TYPE_INVALID:
			WWASSERT(0);
			break;
		}
		break;
	case BUFFER_TYPE_INVALID:
		WWASSERT(0);
		break;
	}
}

// ----------------------------------------------------------------------------
//
//
//
// ----------------------------------------------------------------------------

void DX8Wrapper::Draw_Triangles(
	unsigned buffer_type,
	unsigned short start_index,
	unsigned short polygon_count,
	unsigned short min_vertex_index,
	unsigned short vertex_count)
{
	if (buffer_type==BUFFER_TYPE_SORTING || buffer_type==BUFFER_TYPE_DYNAMIC_SORTING) {
		SortingRendererClass::Insert_Triangles(start_index,polygon_count,min_vertex_index,vertex_count);
	}
	else {
		Draw(D3DPT_TRIANGLELIST,start_index,polygon_count,min_vertex_index,vertex_count);
	}
}

// ----------------------------------------------------------------------------
//
//
//
// ----------------------------------------------------------------------------

void DX8Wrapper::Draw_Triangles(
	unsigned short start_index,
	unsigned short polygon_count,
	unsigned short min_vertex_index,
	unsigned short vertex_count)
{
	Draw(D3DPT_TRIANGLELIST,start_index,polygon_count,min_vertex_index,vertex_count);
}

// ----------------------------------------------------------------------------
//
//
//
// ----------------------------------------------------------------------------

void DX8Wrapper::Draw_Strip(
	unsigned short start_index,
	unsigned short polygon_count,
	unsigned short min_vertex_index,
	unsigned short vertex_count)
{
	Draw(D3DPT_TRIANGLESTRIP,start_index,polygon_count,min_vertex_index,vertex_count);
}

// Immediate-mode user-pointer draw (the shape of DrawPrimitiveUP). This is the single
// translation boundary: build a minimal Rhi::VertexLayout (stride + FVF) and a Topology, then
// issue the RHI's DrawUserPrimitives. With no RHI device there is nothing left to draw
// through, so the call does nothing.
void DX8Wrapper::Draw_User_Primitives(
	D3DPRIMITIVETYPE primitive_type,
	const void* vertices,
	unsigned vertex_count,
	unsigned stride,
	DWORD fvf)
{
	if (!vertices || vertex_count == 0) return;

	if (s_rhiDevice) {
		Rhi::VertexLayout layout;
		layout.stride[0] = stride;
		layout.fvf       = fvf;
		Rhi::Topology topo = (primitive_type == D3DPT_TRIANGLESTRIP) ? Rhi::Topology::TriangleStrip
		                   : (primitive_type == D3DPT_LINELIST)      ? Rhi::Topology::LineList
		                   :                                           Rhi::Topology::TriangleList;

		// Retro42: the RHI backend draws only what a bound pipeline encodes (a D3D8 device instead
		// kept its render states live) — and immediate-mode user primitives
		// (the stencil-shadow darkening quad) never go through Apply_Render_State_Changes, so no
		// pipeline reflecting the caller's raw render-state pokes is bound. Build one inline from the
		// cached states (stencil test + blend) and the user FVF here. No texturing (activeStageCount=0
		// -> FragColor is the vertex diffuse colour); the screen-space XYZRHW path is selected by FVF.
		{
			Rhi::PipelineDesc pd;
			pd.vertexLayout      = layout;
			pd.topology          = topo;
			pd.activeStageCount  = 0;
			pd.lightingEnable    = false;
			pd.cull              = Rhi::CullMode::None;   // 2D screen quad: winding-independent
			pd.colorWriteMask    = 0xF;

			pd.depthTest  = Get_DX8_Render_State(D3DRS_ZENABLE) != 0;
			pd.depthFunc  = RhiCmpFromD3D(Get_DX8_Render_State(D3DRS_ZFUNC));
			pd.depthWrite = Get_DX8_Render_State(D3DRS_ZWRITEENABLE) != 0;

			const unsigned abe = Get_DX8_Render_State(D3DRS_ALPHABLENDENABLE);
			pd.blendEnable = (abe != 0x12345678u) && (abe != 0);
			if (pd.blendEnable) {
				pd.srcBlend = RhiBlendFromD3D(Get_DX8_Render_State(D3DRS_SRCBLEND));
				pd.dstBlend = RhiBlendFromD3D(Get_DX8_Render_State(D3DRS_DESTBLEND));
			}

			if (Get_DX8_Render_State(D3DRS_STENCILENABLE)) {
				pd.stencilEnable    = true;
				pd.stencilFunc      = RhiCmpFromD3D(Get_DX8_Render_State(D3DRS_STENCILFUNC));
				pd.stencilRef       = Get_DX8_Render_State(D3DRS_STENCILREF);
				pd.stencilReadMask  = Get_DX8_Render_State(D3DRS_STENCILMASK);
				pd.stencilWriteMask = Get_DX8_Render_State(D3DRS_STENCILWRITEMASK);
				pd.stencilFail      = RhiStencilOpFromD3D(Get_DX8_Render_State(D3DRS_STENCILFAIL));
				pd.stencilDepthFail = RhiStencilOpFromD3D(Get_DX8_Render_State(D3DRS_STENCILZFAIL));
				pd.stencilPass      = RhiStencilOpFromD3D(Get_DX8_Render_State(D3DRS_STENCILPASS));
			}

			Rhi::PipelineHandle ph = s_rhiDevice->CreatePipeline(pd);
			s_rhiDevice->SetPipeline(ph);
			s_rhiDevice->SetConstants(s_rhiConsts);
			s_rhiDevice->DrawUserPrimitives(pd.vertexLayout, topo, vertices, vertex_count);
			s_rhiDevice->Destroy(ph);
			return;
		}

		// Fallback (no custom pipeline): draw with the current bound state.
		s_rhiDevice->DrawUserPrimitives(layout, topo, vertices, vertex_count);
		return;
	}
}

// Thin CreateVertexBuffer wrapper — moves the raw device call out of effect code into the
// chokepoint. Returns the raw buffer (so the caller can Lock/stream it directly) or nullptr.
IDirect3DVertexBuffer8* DX8Wrapper::_Create_DX8_Vertex_Buffer(unsigned length, DWORD usage, DWORD fvf, D3DPOOL pool)
{
	IDirect3DDevice8* dev = _Get_D3D_Device8();
	if (!dev) return nullptr;
	IDirect3DVertexBuffer8* vb = nullptr;
	if (FAILED(dev->CreateVertexBuffer(length, usage, fvf, pool, &vb)))
		return nullptr;
	return vb;
}

// Thin CreateIndexBuffer wrapper (sibling of _Create_DX8_Vertex_Buffer) so effect code that
// streams its own raw index buffer creates it through the chokepoint.
IDirect3DIndexBuffer8* DX8Wrapper::_Create_DX8_Index_Buffer(unsigned length, DWORD usage, D3DFORMAT format, D3DPOOL pool)
{
	IDirect3DDevice8* dev = _Get_D3D_Device8();
	if (!dev) return nullptr;
	IDirect3DIndexBuffer8* ib = nullptr;
	if (FAILED(dev->CreateIndexBuffer(length, usage, format, pool, &ib)))
		return nullptr;
	return ib;
}

// Reads back a width×height region of the current render target into buf via a temp system
// surface. Absorbs the raw framebuffer-readback (GetRenderTarget/CreateImageSurface/CopyRects/
// Lock) out of effect code. (A native path would implement this as a vkCmdCopyImageToBuffer
// staging readback behind the same signature.)
int DX8Wrapper::Copy_Render_Target_Region(void* buf, int bufSize, int x, int y, int width, int height)
{
	IDirect3DDevice8* dev = _Get_D3D_Device8();
	if (!dev) return 0;

	IDirect3DSurface8* surface = nullptr;     // current render target
	IDirect3DSurface8* tempSurface = nullptr; // system-memory copy we can lock
	int result = 0;
	HRESULT hr;
	D3DSURFACE_DESC desc;
	RECT srcRect;
	POINT dstPoint;
	D3DLOCKED_RECT lrect;

	dev->GetRenderTarget(&surface);
	if (!surface) goto done;

	surface->GetDesc(&desc);

	srcRect.left = x; srcRect.top = y; srcRect.right = x + width; srcRect.bottom = y + height;
	dstPoint.x = 0; dstPoint.y = 0;

	hr = dev->CreateImageSurface(width, height, desc.Format, &tempSurface);
	if (hr != S_OK) goto done;

	hr = dev->CopyRects(surface, &srcRect, 1, tempSurface, &dstPoint);
	if (hr != S_OK) goto done;

	hr = tempSurface->LockRect(&lrect, nullptr, D3DLOCK_READONLY);
	if (hr != S_OK) goto done;

	tempSurface->GetDesc(&desc);
	if ((int)desc.Size < bufSize) bufSize = (int)desc.Size;
	memcpy(buf, lrect.pBits, bufSize);
	result = bufSize;
	tempSurface->UnlockRect();

done:
	if (surface) surface->Release();
	if (tempSurface) tempSurface->Release();
	return result;
}

// Non-indexed draw from a caller-owned raw IDirect3DVertexBuffer8 (snow point-sprites). The D3D8
// "adopt" backend used to wrap the buffer and route it through DrawBufferPrimitives; the native
// Vulkan backend never implemented that override (it is a no-op), so this path has always drawn
// nothing on Vulkan. With the D3D8 backend retired it is now an explicit no-op.
// ⚠ KNOWN GAP: snow does not render through here on Vulkan — needs a native buffer-draw path
// (dynamic-ring upload), tracked in docs/vulkan-only-migration.md.
void DX8Wrapper::Draw_Buffer_Primitives(
	D3DPRIMITIVETYPE /*primitive_type*/,
	IDirect3DVertexBuffer8* /*vertex_buffer*/,
	unsigned /*stride*/,
	DWORD /*fvf*/,
	unsigned /*start_vertex*/,
	unsigned /*vertex_count*/)
{
}

// Indexed sibling of Draw_Buffer_Primitives (projected terrain shadow). Same story: the native
// Vulkan backend's DrawIndexedBufferPrimitives is a no-op, so this drew nothing on Vulkan; now an
// explicit no-op after the D3D8 adopt backend was retired. Callers that have a native path (e.g.
// W3DVolumetricShadow) branch to it before reaching here.
// ⚠ KNOWN GAP: projected terrain shadows via this path do not render on Vulkan — see
// docs/vulkan-only-migration.md.
void DX8Wrapper::Draw_Buffer_Indexed_Primitives(
	D3DPRIMITIVETYPE /*primitive_type*/,
	IDirect3DVertexBuffer8* /*vertex_buffer*/, unsigned /*stride*/, DWORD /*fvf*/,
	IDirect3DIndexBuffer8* /*index_buffer*/, unsigned /*base_vertex_index*/,
	unsigned /*min_index*/, unsigned /*num_vertices*/, unsigned /*start_index*/, unsigned /*prim_count*/,
	const Matrix4x4& /*world_transform*/)
{
}

// ----------------------------------------------------------------------------
//
//
//
// ----------------------------------------------------------------------------

void DX8Wrapper::Apply_Render_State_Changes()
{
	SNAPSHOT_SAY(("DX8Wrapper::Apply_Render_State_Changes()"));

	if (!render_state_changed) return;
	if (render_state_changed&SHADER_CHANGED) {
		SNAPSHOT_SAY(("DX8 - apply shader"));
		render_state.shader.Apply();
	}

	unsigned mask=TEXTURE0_CHANGED;
	int i=0;
	for (;i<CurrentCaps->Get_Max_Textures_Per_Pass();++i,mask<<=1)
	{
		if (render_state_changed&mask)
		{
			SNAPSHOT_SAY(("DX8 - apply texture %d (%s)",i,render_state.Textures[i] ? render_state.Textures[i]->Get_Full_Path().str() : "null"));

			if (render_state.Textures[i])
			{
				render_state.Textures[i]->Apply(i);
			}
			else
			{
				TextureBaseClass::Apply_Null(i);
			}
		}
	}

	if (render_state_changed&MATERIAL_CHANGED)
	{
		SNAPSHOT_SAY(("DX8 - apply material"));
		VertexMaterialClass* material=const_cast<VertexMaterialClass*>(render_state.material);
		if (material)
		{
			material->Apply();
		}
		else VertexMaterialClass::Apply_Null();
	}

	if (render_state_changed&LIGHTS_CHANGED)
	{
		unsigned mask=LIGHT0_CHANGED;
		for (unsigned index=0;index<4;++index,mask<<=1) {
			if (render_state_changed&mask) {
				SNAPSHOT_SAY(("DX8 - apply light %d",index));
				if (render_state.LightEnable[index]) {
#ifdef MESH_RENDER_SNAPSHOT_ENABLED
					if ( WW3D::Is_Snapshot_Activated() ) {
						D3DLIGHT8 * light = &(render_state.Lights[index]);
						static const char * _light_types[] = { "Unknown", "Point","Spot", "Directional" };
						WWASSERT((light->Type >= 0) && (light->Type <= 3));

						SNAPSHOT_SAY((" type = %s amb = %4.2f,%4.2f,%4.2f  diff = %4.2f,%4.2f,%4.2f spec = %4.2f, %4.2f, %4.2f",
							_light_types[light->Type],
							light->Ambient.r,light->Ambient.g,light->Ambient.b,
							light->Diffuse.r,light->Diffuse.g,light->Diffuse.b,
							light->Specular.r,light->Specular.g,light->Specular.b ));
						SNAPSHOT_SAY((" pos = %f, %f, %f  dir = %f, %f, %f",
							light->Position.x, light->Position.y, light->Position.z,
							light->Direction.x, light->Direction.y, light->Direction.z ));
					}
#endif

					Set_DX8_Light(index,&render_state.Lights[index]);
				}
				else {
					Set_DX8_Light(index,nullptr);
					SNAPSHOT_SAY((" clearing light to null"));
				}
			}
		}
	}

	if (render_state_changed&WORLD_CHANGED) {
		SNAPSHOT_SAY(("DX8 - apply world matrix"));
		// GeneralsX @refactor BenderAI 10/02/2026 - pass Matrix4x4 directly (no D3DMATRIX conversion)
		_Set_DX8_Transform(D3DTS_WORLD, render_state.world);
	}
	if (render_state_changed&VIEW_CHANGED) {
		SNAPSHOT_SAY(("DX8 - apply view matrix"));
		// GeneralsX @refactor BenderAI 10/02/2026 - pass Matrix4x4 directly (no D3DMATRIX conversion)
		_Set_DX8_Transform(D3DTS_VIEW, render_state.view);
	}
	if (render_state_changed&VERTEX_BUFFER_CHANGED) {
		SNAPSHOT_SAY(("DX8 - apply vb change"));
		for (i=0;i<MAX_VERTEX_STREAMS;++i) {
			if (render_state.vertex_buffers[i]) {
				switch (render_state.vertex_buffer_types[i]) {//->Type()) {
				case BUFFER_TYPE_DX8:
				case BUFFER_TYPE_DYNAMIC_DX8:
					DX8CALL(SetStreamSource(
						i,
						static_cast<DX8VertexBufferClass*>(render_state.vertex_buffers[i])->Get_DX8_Vertex_Buffer(),
						render_state.vertex_buffers[i]->FVF_Info().Get_FVF_Size()));
					DX8_RECORD_VERTEX_BUFFER_CHANGE();
					{
						// If the VB format is FVF, set the FVF as a vertex shader
						unsigned fvf=render_state.vertex_buffers[i]->FVF_Info().Get_FVF();
						if (fvf!=0) {
							Set_Vertex_Shader(fvf);
						}
					}
					break;
				case BUFFER_TYPE_SORTING:
				case BUFFER_TYPE_DYNAMIC_SORTING:
					break;
				default:
					WWASSERT(0);
				}
			} else {
				DX8CALL(SetStreamSource(i,nullptr,0));
				DX8_RECORD_VERTEX_BUFFER_CHANGE();
			}
		}
	}
	if (render_state_changed&INDEX_BUFFER_CHANGED) {
		SNAPSHOT_SAY(("DX8 - apply ib change"));
		if (render_state.index_buffer) {
			switch (render_state.index_buffer_type) {//->Type()) {
			case BUFFER_TYPE_DX8:
			case BUFFER_TYPE_DYNAMIC_DX8:
				DX8CALL(SetIndices(
					static_cast<DX8IndexBufferClass*>(render_state.index_buffer)->Get_DX8_Index_Buffer(),
					render_state.index_base_offset+render_state.vba_offset));
				DX8_RECORD_INDEX_BUFFER_CHANGE();
				break;
			case BUFFER_TYPE_SORTING:
			case BUFFER_TYPE_DYNAMIC_SORTING:
				break;
			default:
				WWASSERT(0);
			}
		}
		else {
			DX8CALL(SetIndices(
				nullptr,
				0));
			DX8_RECORD_INDEX_BUFFER_CHANGE();
		}
	}

	// Retro42: compute the equivalent RHI state from render_state.
	// Compute-only — the result is not yet used to draw (3.5.3-B routes Draw), so this is a
	// no-op render-wise; it just exercises the translation so we can validate it builds/boots.
	if (s_rhiDevice) {
		BuildRhiState(render_state, s_rhiPipe, s_rhiConsts);
	}

	render_state_changed&=((unsigned)WORLD_IDENTITY|(unsigned)VIEW_IDENTITY);

	SNAPSHOT_SAY(("DX8Wrapper::Apply_Render_State_Changes() - finished"));
}

IDirect3DTexture8 * DX8Wrapper::_Create_DX8_Texture
(
	unsigned int width,
	unsigned int height,
	WW3DFormat format,
	MipCountType mip_level_count,
	D3DPOOL pool,
	bool rendertarget
)
{
	DX8_THREAD_ASSERT();
	DX8_Assert();
	IDirect3DTexture8 *texture = nullptr;
	IDirect3DDevice8 *d3d_device = DX8Wrapper::_Get_D3D_Device8();

	// GeneralsX @bugfix fbraz 04/05/2026 Avoid null device calls during headless replay texture requests.
	if (d3d_device == nullptr)
	{
		return nullptr;
	}

	// Paletted textures not supported!
	WWASSERT(format!=D3DFMT_P8);

	// NOTE: If 'format' is not supported as a texture format, this function will find the closest
	// format that is supported and use that instead.

	// Render target may return NOTAVAILABLE, in
	// which case we return null.
	if (rendertarget) {
		unsigned ret=D3DXCreateTexture(
			d3d_device,
			width,
			height,
			mip_level_count,
			D3DUSAGE_RENDERTARGET,
			WW3DFormat_To_D3DFormat(format),
			pool,
			&texture);

		if (ret==D3DERR_NOTAVAILABLE) {
			Non_Fatal_Log_DX8_ErrorCode(ret,__FILE__,__LINE__);
			return nullptr;
		}

		// If ran out of texture ram, try invalidating some textures and mesh cache.
		if (ret==D3DERR_OUTOFVIDEOMEMORY) {
			WWDEBUG_SAY(("Error: Out of memory while creating render target. Trying to release assets..."));
			// Free all textures that haven't been used in the last 5 seconds
			TextureClass::Invalidate_Old_Unused_Textures(5000);

			// Invalidate the mesh cache
			WW3D::_Invalidate_Mesh_Cache();

			ret=D3DXCreateTexture(
				d3d_device,
				width,
				height,
				mip_level_count,
				D3DUSAGE_RENDERTARGET,
				WW3DFormat_To_D3DFormat(format),
				pool,
				&texture);

			if (SUCCEEDED(ret)) {
				WWDEBUG_SAY(("...Render target creation successful."));
			}
			else {
				WWDEBUG_SAY(("...Render target creation failed."));
			}
			if (ret==D3DERR_OUTOFVIDEOMEMORY) {
				Non_Fatal_Log_DX8_ErrorCode(ret,__FILE__,__LINE__);
				return nullptr;
			}
		}

		DX8_ErrorCode(ret);
		// Just return the texture, no reduction
		// allowed for render targets.
		return texture;
	}

	// We should never run out of video memory when allocating a non-rendertarget texture.
	// However, it seems to happen sometimes when there are a lot of textures in memory and so
	// if it happens we'll release assets and try again (anything is better than crashing).
	unsigned ret=D3DXCreateTexture(
		d3d_device,
		width,
		height,
		mip_level_count,
		0,
		WW3DFormat_To_D3DFormat(format),
		pool,
		&texture);

	// If ran out of texture ram, try invalidating some textures and mesh cache.
	if (ret==D3DERR_OUTOFVIDEOMEMORY) {
		WWDEBUG_SAY(("Error: Out of memory while creating texture. Trying to release assets..."));
		// Free all textures that haven't been used in the last 5 seconds
		TextureClass::Invalidate_Old_Unused_Textures(5000);

		// Invalidate the mesh cache
		WW3D::_Invalidate_Mesh_Cache();

		ret=D3DXCreateTexture(
			d3d_device,
			width,
			height,
			mip_level_count,
			0,
			WW3DFormat_To_D3DFormat(format),
			pool,
			&texture);
		if (SUCCEEDED(ret)) {
			WWDEBUG_SAY(("...Texture creation successful."));
		}
		else {
			StringClass format_name(0,true);
			Get_WW3D_Format_Name(format, format_name);
			WWDEBUG_SAY(("...Texture creation failed. (%d x %d, format: %s, mips: %d",width,height,format_name.str(),mip_level_count));
		}

	}
	DX8_ErrorCode(ret);

	// GeneralsX @bugfix felipebraz 10/06/2025 On non-Windows builds DX8_ErrorCode is a silent no-op
	// in non-debug builds (WWASSERT expands to nothing). Log failures to stderr so crashes can be
	// diagnosed without a debugger attached.
#if !defined(_WIN32)
	if (!SUCCEEDED(ret)) {
		StringClass format_name(0, true);
		Get_WW3D_Format_Name(static_cast<WW3DFormat>(format), format_name);
		fprintf(stderr, "[GeneralsX] _Create_DX8_Texture FAILED: hresult=0x%08X %dx%d fmt=%s mips=%d pool=%d rendertarget=%d\n",
			ret, (int)width, (int)height, format_name.str(), (int)mip_level_count, (int)pool, (int)rendertarget);
	}
#endif

	return texture;
}

IDirect3DTexture8 * DX8Wrapper::_Create_DX8_Texture
(
	const char *filename,
	MipCountType mip_level_count
)
{
	DX8_THREAD_ASSERT();
	DX8_Assert();
	IDirect3DTexture8 *texture = nullptr;

	// NOTE: If the original image format is not supported as a texture format, it will
	// automatically be converted to an appropriate format.
	// NOTE: It is possible to get the size and format of the original image file from this
	// function as well, so if we later want to second-guess D3DX's format conversion decisions
	// we can do so after this function is called..
	unsigned result = D3DXCreateTextureFromFileExA(
		_Get_D3D_Device8(),
		filename,
		D3DX_DEFAULT,
		D3DX_DEFAULT,
		mip_level_count,//create_mipmaps ? 0 : 1,
		0,
		D3DFMT_UNKNOWN,
		D3DPOOL_MANAGED,
		D3DX_FILTER_BOX,
		D3DX_FILTER_BOX,
		0,
		nullptr,
		nullptr,
		&texture);

	if (result != D3D_OK) {
		return MissingTexture::_Get_Missing_Texture();
	}

	// Make sure texture wasn't paletted!
	D3DSURFACE_DESC desc;
	texture->GetLevelDesc(0,&desc);
	if (desc.Format==D3DFMT_P8) {
		texture->Release();
		return MissingTexture::_Get_Missing_Texture();
	}
	return texture;
}

IDirect3DTexture8 * DX8Wrapper::_Create_DX8_Texture
(
	IDirect3DSurface8 *surface,
	MipCountType mip_level_count
)
{
	DX8_THREAD_ASSERT();
	DX8_Assert();
	IDirect3DTexture8 *texture = nullptr;

	D3DSURFACE_DESC surface_desc;
	::ZeroMemory(&surface_desc, sizeof(D3DSURFACE_DESC));
	surface->GetDesc(&surface_desc);

	// This function will create a texture with a different (but similar) format if the surface is
	// not in a supported texture format.
	WW3DFormat format=D3DFormat_To_WW3DFormat(surface_desc.Format);
	texture = _Create_DX8_Texture(surface_desc.Width, surface_desc.Height, format, mip_level_count);

	// Copy the surface to the texture
	IDirect3DSurface8 *tex_surface = nullptr;
	texture->GetSurfaceLevel(0, &tex_surface);
	DX8_ErrorCode(D3DXLoadSurfaceFromSurface(tex_surface, nullptr, nullptr, surface, nullptr, nullptr, D3DX_FILTER_BOX, 0));
	tex_surface->Release();

	// Create mipmaps if needed
	if (mip_level_count!=MIP_LEVELS_1)
	{
		DX8_ErrorCode(D3DXFilterTexture(texture, nullptr, 0, D3DX_FILTER_BOX));
	}

	return texture;

}

/*!
 * KJM create depth stencil texture
 */
IDirect3DTexture8 * DX8Wrapper::_Create_DX8_ZTexture
(
	unsigned int width,
	unsigned int height,
	WW3DZFormat zformat,
	MipCountType mip_level_count,
	D3DPOOL pool
)
{
	DX8_THREAD_ASSERT();
	DX8_Assert();
	IDirect3DTexture8* texture = nullptr;

	D3DFORMAT zfmt=WW3DZFormat_To_D3DFormat(zformat);

	unsigned ret=DX8Wrapper::_Get_D3D_Device8()->CreateTexture
	(
		width,
		height,
		mip_level_count,
		D3DUSAGE_DEPTHSTENCIL,
		zfmt,
		pool,
		&texture
	);

	if (ret==D3DERR_NOTAVAILABLE)
	{
		Non_Fatal_Log_DX8_ErrorCode(ret,__FILE__,__LINE__);
		return nullptr;
	}

	// If ran out of texture ram, try invalidating some textures and mesh cache.
	if (ret==D3DERR_OUTOFVIDEOMEMORY)
	{
		WWDEBUG_SAY(("Error: Out of memory while creating render target. Trying to release assets..."));
		// Free all textures that haven't been used in the last 5 seconds
		TextureClass::Invalidate_Old_Unused_Textures(5000);

		// Invalidate the mesh cache
		WW3D::_Invalidate_Mesh_Cache();

		ret=DX8Wrapper::_Get_D3D_Device8()->CreateTexture
		(
			width,
			height,
			mip_level_count,
			D3DUSAGE_DEPTHSTENCIL,
			zfmt,
			pool,
			&texture
		);

		if (SUCCEEDED(ret))
		{
			WWDEBUG_SAY(("...Render target creation successful."));
		}
		else
		{
			WWDEBUG_SAY(("...Render target creation failed."));
		}
		if (ret==D3DERR_OUTOFVIDEOMEMORY)
		{
			Non_Fatal_Log_DX8_ErrorCode(ret,__FILE__,__LINE__);
			return nullptr;
		}
	}

	DX8_ErrorCode(ret);

	texture->AddRef(); // don't release this texture

	// Just return the texture, no reduction
	// allowed for render targets.

	return texture;
}

/*!
 * KJM create cube map texture
 */
IDirect3DCubeTexture8* DX8Wrapper::_Create_DX8_Cube_Texture
(
	unsigned int width,
	unsigned int height,
	WW3DFormat format,
	MipCountType mip_level_count,
	D3DPOOL pool,
	bool rendertarget
)
{
	WWASSERT(width==height);
	DX8_THREAD_ASSERT();
	DX8_Assert();
	IDirect3DCubeTexture8* texture=nullptr;

	// Paletted textures not supported!
	WWASSERT(format!=D3DFMT_P8);

	// NOTE: If 'format' is not supported as a texture format, this function will find the closest
	// format that is supported and use that instead.

	// Render target may return NOTAVAILABLE, in
	// which case we return null.
	if (rendertarget)
	{
		unsigned ret=D3DXCreateCubeTexture
		(
			DX8Wrapper::_Get_D3D_Device8(),
			width,
			mip_level_count,
			D3DUSAGE_RENDERTARGET,
			WW3DFormat_To_D3DFormat(format),
			pool,
			&texture
		);

		if (ret==D3DERR_NOTAVAILABLE)
		{
			Non_Fatal_Log_DX8_ErrorCode(ret,__FILE__,__LINE__);
			return nullptr;
		}

		// If ran out of texture ram, try invalidating some textures and mesh cache.
		if (ret==D3DERR_OUTOFVIDEOMEMORY)
		{
			WWDEBUG_SAY(("Error: Out of memory while creating render target. Trying to release assets..."));
			// Free all textures that haven't been used in the last 5 seconds
			TextureClass::Invalidate_Old_Unused_Textures(5000);

			// Invalidate the mesh cache
			WW3D::_Invalidate_Mesh_Cache();

			ret=D3DXCreateCubeTexture
			(
				DX8Wrapper::_Get_D3D_Device8(),
				width,
				mip_level_count,
				D3DUSAGE_RENDERTARGET,
				WW3DFormat_To_D3DFormat(format),
				pool,
				&texture
			);

			if (SUCCEEDED(ret))
			{
				WWDEBUG_SAY(("...Render target creation successful."));
			}
			else
			{
				WWDEBUG_SAY(("...Render target creation failed."));
			}
			if (ret==D3DERR_OUTOFVIDEOMEMORY)
			{
				Non_Fatal_Log_DX8_ErrorCode(ret,__FILE__,__LINE__);
				return nullptr;
			}
		}

		DX8_ErrorCode(ret);
		// Just return the texture, no reduction
		// allowed for render targets.
		return texture;
	}

	// We should never run out of video memory when allocating a non-rendertarget texture.
	// However, it seems to happen sometimes when there are a lot of textures in memory and so
	// if it happens we'll release assets and try again (anything is better than crashing).
	unsigned ret=D3DXCreateCubeTexture
	(
		DX8Wrapper::_Get_D3D_Device8(),
		width,
		mip_level_count,
		0,
		WW3DFormat_To_D3DFormat(format),
		pool,
		&texture
	);

	// If ran out of texture ram, try invalidating some textures and mesh cache.
	if (ret==D3DERR_OUTOFVIDEOMEMORY)
	{
		WWDEBUG_SAY(("Error: Out of memory while creating texture. Trying to release assets..."));
		// Free all textures that haven't been used in the last 5 seconds
		TextureClass::Invalidate_Old_Unused_Textures(5000);

		// Invalidate the mesh cache
		WW3D::_Invalidate_Mesh_Cache();

		ret=D3DXCreateCubeTexture
		(
			DX8Wrapper::_Get_D3D_Device8(),
			width,
			mip_level_count,
			0,
			WW3DFormat_To_D3DFormat(format),
			pool,
			&texture
		);
		if (SUCCEEDED(ret))
		{
			WWDEBUG_SAY(("...Texture creation successful."));
		}
		else
		{
			StringClass format_name(0,true);
			Get_WW3D_Format_Name(format, format_name);
			WWDEBUG_SAY(("...Texture creation failed. (%d x %d, format: %s, mips: %d",width,height,format_name.str(),mip_level_count));
		}

	}
	DX8_ErrorCode(ret);

	return texture;
}

/*!
 * KJM create volume texture
 */
IDirect3DVolumeTexture8* DX8Wrapper::_Create_DX8_Volume_Texture
(
	unsigned int width,
	unsigned int height,
	unsigned int depth,
	WW3DFormat format,
	MipCountType mip_level_count,
	D3DPOOL pool
)
{
	DX8_THREAD_ASSERT();
	DX8_Assert();
	IDirect3DVolumeTexture8* texture=nullptr;

	// Paletted textures not supported!
	WWASSERT(format!=D3DFMT_P8);

	// NOTE: If 'format' is not supported as a texture format, this function will find the closest
	// format that is supported and use that instead.


	// We should never run out of video memory when allocating a non-rendertarget texture.
	// However, it seems to happen sometimes when there are a lot of textures in memory and so
	// if it happens we'll release assets and try again (anything is better than crashing).
	unsigned ret=D3DXCreateVolumeTexture
	(
		DX8Wrapper::_Get_D3D_Device8(),
		width,
		height,
		depth,
		mip_level_count,
		0,
		WW3DFormat_To_D3DFormat(format),
		pool,
		&texture
	);

	// If ran out of texture ram, try invalidating some textures and mesh cache.
	if (ret==D3DERR_OUTOFVIDEOMEMORY)
	{
		WWDEBUG_SAY(("Error: Out of memory while creating texture. Trying to release assets..."));
		// Free all textures that haven't been used in the last 5 seconds
		TextureClass::Invalidate_Old_Unused_Textures(5000);

		// Invalidate the mesh cache
		WW3D::_Invalidate_Mesh_Cache();

		ret=D3DXCreateVolumeTexture
		(
			DX8Wrapper::_Get_D3D_Device8(),
			width,
			height,
			depth,
			mip_level_count,
			0,
			WW3DFormat_To_D3DFormat(format),
			pool,
			&texture
		);
		if (SUCCEEDED(ret))
		{
			WWDEBUG_SAY(("...Texture creation successful."));
		}
		else
		{
			StringClass format_name(0,true);
			Get_WW3D_Format_Name(format, format_name);
			WWDEBUG_SAY(("...Texture creation failed. (%d x %d, format: %s, mips: %d",width,height,format_name.str(),mip_level_count));
		}

	}
	DX8_ErrorCode(ret);

	return texture;
}


IDirect3DSurface8 * DX8Wrapper::_Create_DX8_Surface(unsigned int width, unsigned int height, WW3DFormat format)
{
	DX8_THREAD_ASSERT();
	DX8_Assert();

	IDirect3DSurface8 *surface = nullptr;

	// Paletted surfaces not supported!
	WWASSERT(format!=D3DFMT_P8);

	DX8CALL(CreateImageSurface(width, height, WW3DFormat_To_D3DFormat(format), &surface));

	return surface;
}

IDirect3DSurface8 * DX8Wrapper::_Create_DX8_Surface(const char *filename_)
{
	DX8_THREAD_ASSERT();
	DX8_Assert();

	// Note: Since there is no "D3DXCreateSurfaceFromFile" and no "GetSurfaceInfoFromFile" (the
	// latter is supposed to be added to D3DX in a future version), we create a texture from the
	// file (w/o mipmaps), check that its surface is equal to the original file data (which it
	// will not be if the file is not in a texture-supported format or size). If so, copy its
	// surface (we might be able to just get its surface and add a ref to it but I'm not sure so
	// I'm not going to risk it) and release the texture. If not, create a surface according to
	// the file data and use D3DXLoadSurfaceFromFile. This is a horrible hack, but it saves us
	// having to write file loaders. Will fix this when D3DX provides us with the right functions.
	// Create a surface the size of the file image data
	IDirect3DSurface8 *surface = nullptr;

	{

		file_auto_ptr myfile(_TheFileFactory,filename_);
		// If file not found, create a surface with missing texture in it

		if (!myfile->Is_Available()) {
			// If file not found, try the dds format
			// else create a surface with missing texture in it
			char compressed_name[200];
			strlcpy(compressed_name,filename_, sizeof(compressed_name));
			char *ext = strstr(compressed_name, ".");
			if ( ext && (strlen(ext)==4) &&
				  ( (ext[1] == 't') || (ext[1] == 'T') ) &&
				  ( (ext[2] == 'g') || (ext[2] == 'G') ) &&
				  ( (ext[3] == 'a') || (ext[3] == 'A') ) ) {
				ext[1]='d';
				ext[2]='d';
				ext[3]='s';
			}
			file_auto_ptr myfile2(_TheFileFactory,compressed_name);
			if (!myfile2->Is_Available())
				return MissingTexture::_Create_Missing_Surface();
		}
	}

	StringClass filename_string(filename_,true);
	surface=TextureLoader::Load_Surface_Immediate(
		filename_string,
		WW3D_FORMAT_UNKNOWN,
		true);
	return surface;
}


/***********************************************************************************************
 * DX8Wrapper::_Update_Texture -- Copies a texture from system memory to video memory          *
 *                                                                                             *
 *                                                                                             *
 *                                                                                             *
 *                                                                                             *
 * INPUT:                                                                                      *
 *                                                                                             *
 * OUTPUT:                                                                                     *
 *                                                                                             *
 * WARNINGS:                                                                                   *
 *                                                                                             *
 * HISTORY:                                                                                    *
 *   4/26/2001  hy : Created.                                                                  *
 *=============================================================================================*/
void DX8Wrapper::_Update_Texture(TextureClass *system, TextureClass *video)
{
	WWASSERT(system);
	WWASSERT(video);
	WWASSERT(system->Get_Pool()==TextureClass::POOL_SYSTEMMEM);
	WWASSERT(video->Get_Pool()==TextureClass::POOL_DEFAULT);
	DX8CALL(UpdateTexture(system->Peek_D3D_Base_Texture(),video->Peek_D3D_Base_Texture()));
}

void DX8Wrapper::Compute_Caps(WW3DFormat display_format)
{
	// Retro42: there is no IDirect3D8/Device8 to query. Synthesize a D3DCAPS8
	// with sane values for a modern programmable GPU and build the caps via the caps-by-value
	// DX8Caps ctor (which does NOT call Init_Caps / touch the null device). Leave PS/VS versions 0
	// so the engine takes its fixed-function paths (handled by the ubershader). Texture/RT/
	// depth format support is assumed (Direct3D==null short-circuits the CheckDeviceFormat probes).
	{
		D3DCAPS8 caps;
		memset(&caps, 0, sizeof(caps));
		caps.DevCaps                = D3DDEVCAPS_HWTRANSFORMANDLIGHT;
		caps.MaxSimultaneousTextures= 8;
		caps.MaxTextureBlendStages  = 8;
		caps.MaxActiveLights        = 8;
		caps.MaxStreams             = 1;
		caps.MaxTextureWidth        = 8192;
		caps.MaxTextureHeight       = 8192;
		caps.MaxPointSize           = 64.0f;          // particles / snow point sprites
		caps.RasterCaps             = D3DPRASTERCAPS_ZBIAS;   // terrain/decal depth layering
		caps.TextureOpCaps          = D3DTEXOPCAPS_MODULATEALPHA_ADDCOLOR | D3DTEXOPCAPS_DOTPRODUCT3;
		caps.TextureCaps            = D3DPTEXTURECAPS_MIPMAP;
		delete CurrentCaps;
		CurrentCaps = new DX8Caps(nullptr, caps, display_format, Get_Current_Adapter_Identifier());
		return;
	}
}


void DX8Wrapper::Set_Light(unsigned index, const D3DLIGHT8* light)
{
	if (light) {
		render_state.Lights[index]=*light;
		render_state.LightEnable[index]=true;
	}
	else {
		render_state.LightEnable[index]=false;
	}
	render_state_changed|=(LIGHT0_CHANGED<<index);
}

void DX8Wrapper::Set_Light(unsigned index,const LightClass &light)
{
	D3DLIGHT8 dlight;
	Vector3 temp;
	memset(&dlight,0,sizeof(D3DLIGHT8));

	switch (light.Get_Type())
	{
	case LightClass::POINT:
		{
			dlight.Type=D3DLIGHT_POINT;
		}
		break;
	case LightClass::DIRECTIONAL:
		{
			dlight.Type=D3DLIGHT_DIRECTIONAL;
		}
		break;
	case LightClass::SPOT:
		{
			dlight.Type=D3DLIGHT_SPOT;
		}
		break;
	}

	light.Get_Diffuse(&temp);
	temp*=light.Get_Intensity();
	dlight.Diffuse.r=temp.X;
	dlight.Diffuse.g=temp.Y;
	dlight.Diffuse.b=temp.Z;
	dlight.Diffuse.a=1.0f;

	light.Get_Specular(&temp);
	temp*=light.Get_Intensity();
	dlight.Specular.r=temp.X;
	dlight.Specular.g=temp.Y;
	dlight.Specular.b=temp.Z;
	dlight.Specular.a=1.0f;

	light.Get_Ambient(&temp);
	temp*=light.Get_Intensity();
	dlight.Ambient.r=temp.X;
	dlight.Ambient.g=temp.Y;
	dlight.Ambient.b=temp.Z;
	dlight.Ambient.a=1.0f;

	temp=light.Get_Position();
	dlight.Position=*(D3DVECTOR*) &temp;

	light.Get_Spot_Direction(temp);
	dlight.Direction=*(D3DVECTOR*) &temp;

	dlight.Range=light.Get_Attenuation_Range();
	dlight.Falloff=light.Get_Spot_Exponent();
	dlight.Theta=light.Get_Spot_Angle();
	dlight.Phi=light.Get_Spot_Angle();

	// Inverse linear light 1/(1+D)
	double a,b;
	light.Get_Far_Attenuation_Range(a,b);
	dlight.Attenuation0=1.0f;
	if (fabs(a-b)<1e-5)
		// if the attenuation range is too small assume uniform with cutoff
		dlight.Attenuation1=0.0f;
	else
		// this will cause the light to drop to half intensity at the first far attenuation
		dlight.Attenuation1=(float) 1.0/a;
	dlight.Attenuation2=0.0f;

	Set_Light(index,&dlight);
}

//**********************************************************************************************
//! Set the light environment. This is a lighting model which used up to four
//! directional lights to produce the lighting.
/*! 5/27/02 KJM Added shader light environment support
*/
void DX8Wrapper::Set_Light_Environment(LightEnvironmentClass* light_env)
{
	// Shader light environment support															*
	Light_Environment=light_env;

	if (light_env)
	{
		int light_count = light_env->Get_Light_Count();
		unsigned int color=Convert_Color(light_env->Get_Equivalent_Ambient(),0.0f);
		if (RenderStates[D3DRS_AMBIENT]!=color)
		{
			Set_DX8_Render_State(D3DRS_AMBIENT,color);
//buggy Radeon 9700 driver doesn't apply new ambient unless the material also changes.
#if 1
			render_state_changed|=MATERIAL_CHANGED;
#endif
		}

		D3DLIGHT8 light;
		int l=0;
		for (;l<light_count;++l) {

			::ZeroMemory(&light, sizeof(D3DLIGHT8));

			light.Type=D3DLIGHT_DIRECTIONAL;
			(Vector3&)light.Diffuse=light_env->Get_Light_Diffuse(l);
			Vector3 dir=-light_env->Get_Light_Direction(l);
			light.Direction=(const D3DVECTOR&)(dir);

			// (gth) TODO: put specular into LightEnvironment?  Much work to be done on lights :-)'
			if (l==0) {
				light.Specular.r = light.Specular.g = light.Specular.b = 1.0f;
			}

			if (light_env->isPointLight(l)) {
				light.Type = D3DLIGHT_POINT;
				(Vector3&)light.Diffuse=light_env->getPointDiffuse(l);
				(Vector3&)light.Ambient=light_env->getPointAmbient(l);
				light.Position = (const D3DVECTOR&)light_env->getPointCenter(l);
				light.Range = light_env->getPointOrad(l);

				// Inverse linear light 1/(1+D)
				double a,b;
				b = light_env->getPointOrad(l);
				a = light_env->getPointIrad(l);

//(gth) CNC3 Generals code for the attenuation factors is causing the lights to over-brighten
//I'm changing the Attenuation0 parameter to 1.0 to avoid this problem.
#if 0
				light.Attenuation0=0.01f;
#else
				light.Attenuation0=1.0f;
#endif
				if (fabs(a-b)<1e-5)
					// if the attenuation range is too small assume uniform with cutoff
					light.Attenuation1=0.0f;
				else
					// this will cause the light to drop to half intensity at the first far attenuation
					light.Attenuation1=(float) 0.1/a;

				light.Attenuation2=8.0f/(b*b);
			}

			Set_Light(l,&light);
		}

		for (;l<4;++l) {
			Set_Light(l,nullptr);
		}
	}
/*	else {
		for (int l=0;l<4;++l) {
			Set_Light(l,nullptr);
		}
	}
*/
}

IDirect3DSurface8 * DX8Wrapper::_Get_DX8_Front_Buffer()
{
	DX8_THREAD_ASSERT();
	D3DDISPLAYMODE mode;

	DX8CALL(GetDisplayMode(&mode));

	IDirect3DSurface8 * fb=nullptr;

	DX8CALL(CreateImageSurface(mode.Width,mode.Height,D3DFMT_A8R8G8B8,&fb));

	DX8CALL(GetFrontBuffer(fb));
	return fb;
}

SurfaceClass * DX8Wrapper::_Get_DX8_Back_Buffer(unsigned int num)
{
	DX8_THREAD_ASSERT();

	IDirect3DSurface8 * bb = nullptr;   // Retro42: GetBackBuffer no-ops with no device; must
	SurfaceClass *surf=nullptr;          // not be left uninitialized (also a latent D3D8 failure bug).
	DX8CALL(GetBackBuffer(num,D3DBACKBUFFER_TYPE_MONO,&bb));
	if (bb)
	{
		surf=NEW_REF(SurfaceClass,(bb));
		bb->Release();
	}

	return surf;
}


TextureClass *
DX8Wrapper::Create_Render_Target (int width, int height, WW3DFormat format)
{
	DX8_THREAD_ASSERT();
	DX8_Assert();
	DX8_RECORD_DX8_CALLS();

	// Retro42 Vulkan: no D3D device/caps to consult — create the TextureClass with the
	// render-target flag; the RHI backend forces render targets to the swapchain format (so every
	// pipeline can draw into them) and the D3D-surface checks below don't apply.
	if (s_rhiDevice) {
		TextureClass* tex = NEW_REF(TextureClass,(width,height,WW3D_FORMAT_A8R8G8B8,MIP_LEVELS_1,TextureClass::POOL_DEFAULT,true));
		if (tex && tex->Get_RHI_Handle() == 0) {
			WWDEBUG_SAY(("DX8Wrapper - RHI render target creation failed!"));
			REF_PTR_RELEASE(tex);
			return nullptr;
		}
		return tex;
	}

	// Use the current display format if format isn't specified
	if (format==WW3D_FORMAT_UNKNOWN) {
		D3DDISPLAYMODE mode;
		DX8CALL(GetDisplayMode(&mode));
		format=D3DFormat_To_WW3DFormat(mode.Format);
	}

	// If render target format isn't supported return null
	if (!Get_Current_Caps()->Support_Render_To_Texture_Format(format)) {
		WWDEBUG_SAY(("DX8Wrapper - Render target format is not supported"));
		return nullptr;
	}

	//
	//	Note: We're going to force the width and height to be powers of two and equal
	//
	const D3DCAPS8& dx8caps=Get_Current_Caps()->Get_DX8_Caps();
	float poweroftwosize = width;
	if (height > 0 && height < width) {
		poweroftwosize = height;
	}
	poweroftwosize = ::Find_POT (poweroftwosize);

	if (poweroftwosize>dx8caps.MaxTextureWidth) {
		poweroftwosize=dx8caps.MaxTextureWidth;
	}
	if (poweroftwosize>dx8caps.MaxTextureHeight) {
		poweroftwosize=dx8caps.MaxTextureHeight;
	}

	width = height = poweroftwosize;

	//
	//	Attempt to create the render target
	//
	TextureClass * tex = NEW_REF(TextureClass,(width,height,format,MIP_LEVELS_1,TextureClass::POOL_DEFAULT,true));

	// 3dfx drivers are lying in the CheckDeviceFormat call and claiming
	// that they support render targets!
	if (tex->Peek_D3D_Base_Texture() == nullptr)
	{
		WWDEBUG_SAY(("DX8Wrapper - Render target creation failed!"));
		REF_PTR_RELEASE(tex);
	}

	return tex;
}

//**********************************************************************************************
//! Create render target with associated depth stencil buffer
/*! KJM
*/
void DX8Wrapper::Create_Render_Target
(
	int width,
	int height,
	WW3DFormat format,
	WW3DZFormat zformat,
	TextureClass** target,
	ZTextureClass** depth_buffer
)
{
	DX8_THREAD_ASSERT();
	DX8_Assert();
	DX8_RECORD_DX8_CALLS();

	// Use the current display format if format isn't specified
	if (format==WW3D_FORMAT_UNKNOWN)
	{
		*target=nullptr;
		*depth_buffer=nullptr;
		return;
/*		D3DDISPLAYMODE mode;
		DX8CALL(GetDisplayMode(&mode));
		format=D3DFormat_To_WW3DFormat(mode.Format);*/
	}

	// If render target format isn't supported return null
	if (!Get_Current_Caps()->Support_Render_To_Texture_Format(format) ||
		 !Get_Current_Caps()->Support_Depth_Stencil_Format(zformat))
	{
		WWDEBUG_SAY(("DX8Wrapper - Render target with depth format is not supported"));
		return;
	}

	//	Note: We're going to force the width and height to be powers of two and equal
	const D3DCAPS8& dx8caps=Get_Current_Caps()->Get_DX8_Caps();
	float poweroftwosize = width;
	if (height > 0 && height < width)
	{
		poweroftwosize = height;
	}
	poweroftwosize = ::Find_POT (poweroftwosize);

	if (poweroftwosize>dx8caps.MaxTextureWidth)
	{
		poweroftwosize=dx8caps.MaxTextureWidth;
	}

	if (poweroftwosize>dx8caps.MaxTextureHeight)
	{
		poweroftwosize=dx8caps.MaxTextureHeight;
	}

	width = height = poweroftwosize;

	//	Attempt to create the render target
	TextureClass* tex=NEW_REF(TextureClass,(width,height,format,MIP_LEVELS_1,TextureClass::POOL_DEFAULT,true));

	// 3dfx drivers are lying in the CheckDeviceFormat call and claiming
	// that they support render targets!
	if (tex->Peek_D3D_Base_Texture() == nullptr)
	{
		WWDEBUG_SAY(("DX8Wrapper - Render target creation failed!"));
		REF_PTR_RELEASE(tex);
	}

	*target=tex;

	// attempt to create the depth stencil buffer
	*depth_buffer=NEW_REF
	(
		ZTextureClass,
		(
			width,
			height,
			zformat,
			MIP_LEVELS_1,
			TextureClass::POOL_DEFAULT
		)
	);
}

/*!
 * Set render target
 * KM Added optional custom z target
 */
void DX8Wrapper::Set_Render_Target_With_Z
(
	TextureClass* texture,
	ZTextureClass* ztexture
)
{
	WWASSERT(texture!=nullptr);
	IDirect3DSurface8 * d3d_surf = texture->Get_D3D_Surface_Level();
	WWASSERT(d3d_surf != nullptr);

	IDirect3DSurface8* d3d_zbuf=nullptr;
	if (ztexture!=nullptr)
	{

		d3d_zbuf=ztexture->Get_D3D_Surface_Level();
		WWASSERT(d3d_zbuf!=nullptr);
		Set_Render_Target(d3d_surf,d3d_zbuf);
		d3d_zbuf->Release();
	}
	else
	{
		Set_Render_Target(d3d_surf,true);
	}
	d3d_surf->Release();

	IsRenderToTexture = true;
}

void
DX8Wrapper::Set_Render_Target(IDirect3DSwapChain8 *swap_chain)
{
	DX8_THREAD_ASSERT();
	WWASSERT (swap_chain != nullptr);

	//
	//	Get the back buffer for the swap chain
	//
	LPDIRECT3DSURFACE8 render_target = nullptr;
	swap_chain->GetBackBuffer (0, D3DBACKBUFFER_TYPE_MONO, &render_target);

	//
	//	Set this back buffer as the render target
	//
	Set_Render_Target (render_target, true);

	//
	//	Release our hold on the back buffer
	//
	if (render_target != nullptr) {
		render_target->Release ();
		render_target = nullptr;
	}

	IsRenderToTexture = false;
}

void
DX8Wrapper::Set_Render_Target(IDirect3DSurface8 *render_target, bool use_default_depth_buffer)
{
	DX8_THREAD_ASSERT();
	DX8_Assert();

	//
	//	Should we restore the default render target set a new one?
	//
	if (render_target == nullptr || render_target == DefaultRenderTarget)
	{
		// If there is currently a custom render target, default must NOT be null.
		if (CurrentRenderTarget)
		{
			WWASSERT(DefaultRenderTarget!=nullptr);
		}

		//
		//	Restore the default render target
		//
		if (DefaultRenderTarget != nullptr)
		{
			DX8CALL(SetRenderTarget (DefaultRenderTarget, DefaultDepthBuffer));
			DefaultRenderTarget->Release ();
			DefaultRenderTarget = nullptr;
			if (DefaultDepthBuffer)
			{
				DefaultDepthBuffer->Release ();
				DefaultDepthBuffer = nullptr;
			}
		}

		//
		//	Release our hold on the "current" render target
		//
		if (CurrentRenderTarget != nullptr)
		{
			CurrentRenderTarget->Release ();
			CurrentRenderTarget = nullptr;
		}

		if (CurrentDepthBuffer!=nullptr)
		{
			CurrentDepthBuffer->Release();
			CurrentDepthBuffer=nullptr;
		}

	}
	else if (render_target != CurrentRenderTarget)
	{
		WWASSERT(DefaultRenderTarget==nullptr);

		//
		//	We'll need the depth buffer later...
		//
		if (DefaultDepthBuffer == nullptr)
		{
//		IDirect3DSurface8 *depth_buffer = nullptr;
			DX8CALL(GetDepthStencilSurface (&DefaultDepthBuffer));
		}

		//
		//	Get a pointer to the default render target (if necessary)
		//
		if (DefaultRenderTarget == nullptr)
		{
			DX8CALL(GetRenderTarget (&DefaultRenderTarget));
		}

		//
		//	Release our hold on the old "current" render target
		//
		if (CurrentRenderTarget != nullptr)
		{
			CurrentRenderTarget->Release ();
			CurrentRenderTarget = nullptr;
		}

		if (CurrentDepthBuffer!=nullptr)
		{
			CurrentDepthBuffer->Release();
			CurrentDepthBuffer=nullptr;
		}

		//
		//	Keep a copy of the current render target (for housekeeping)
		//
		CurrentRenderTarget = render_target;
		WWASSERT (CurrentRenderTarget != nullptr);
		if (CurrentRenderTarget != nullptr)
		{
			CurrentRenderTarget->AddRef ();

			//
			//	Switch render targets
			//
			if (use_default_depth_buffer)
			{
				DX8CALL(SetRenderTarget (CurrentRenderTarget, DefaultDepthBuffer));
			}
			else
			{
				DX8CALL(SetRenderTarget (CurrentRenderTarget, nullptr));
			}
		}
	}

	//
	//	Free our hold on the depth buffer
	//
//	if (depth_buffer != nullptr) {
//		depth_buffer->Release ();
//		depth_buffer = nullptr;
//	}

	IsRenderToTexture = false;
}


//**********************************************************************************************
//! Set render target with depth stencil buffer
/*! KJM
*/
void DX8Wrapper::Set_Render_Target
(
	IDirect3DSurface8* render_target,
	IDirect3DSurface8* depth_buffer
)
{
	DX8_THREAD_ASSERT();
	DX8_Assert();

	//
	//	Should we restore the default render target set a new one?
	//
	if (render_target == nullptr || render_target == DefaultRenderTarget)
	{
		// If there is currently a custom render target, default must NOT be null.
		if (CurrentRenderTarget)
		{
			WWASSERT(DefaultRenderTarget!=nullptr);
		}

		//
		//	Restore the default render target
		//
		if (DefaultRenderTarget != nullptr)
		{
			DX8CALL(SetRenderTarget (DefaultRenderTarget, DefaultDepthBuffer));
			DefaultRenderTarget->Release ();
			DefaultRenderTarget = nullptr;
			if (DefaultDepthBuffer)
			{
				DefaultDepthBuffer->Release ();
				DefaultDepthBuffer = nullptr;
			}
		}

		//
		//	Release our hold on the "current" render target
		//
		if (CurrentRenderTarget != nullptr)
		{
			CurrentRenderTarget->Release ();
			CurrentRenderTarget = nullptr;
		}

		if (CurrentDepthBuffer!=nullptr)
		{
			CurrentDepthBuffer->Release();
			CurrentDepthBuffer=nullptr;
		}
	}
	else if (render_target != CurrentRenderTarget)
	{
		WWASSERT(DefaultRenderTarget==nullptr);

		//
		//	We'll need the depth buffer later...
		//
		if (DefaultDepthBuffer == nullptr)
		{
//		IDirect3DSurface8 *depth_buffer = nullptr;
			DX8CALL(GetDepthStencilSurface (&DefaultDepthBuffer));
		}

		//
		//	Get a pointer to the default render target (if necessary)
		//
		if (DefaultRenderTarget == nullptr)
		{
			DX8CALL(GetRenderTarget (&DefaultRenderTarget));
		}

		//
		//	Release our hold on the old "current" render target
		//
		if (CurrentRenderTarget != nullptr)
		{
			CurrentRenderTarget->Release ();
			CurrentRenderTarget = nullptr;
		}

		if (CurrentDepthBuffer!=nullptr)
		{
			CurrentDepthBuffer->Release();
			CurrentDepthBuffer=nullptr;
		}

		//
		//	Keep a copy of the current render target (for housekeeping)
		//
		CurrentRenderTarget = render_target;
		CurrentDepthBuffer = depth_buffer;
		WWASSERT (CurrentRenderTarget != nullptr);
		if (CurrentRenderTarget != nullptr)
		{
			CurrentRenderTarget->AddRef ();
			CurrentDepthBuffer->AddRef();

			//
			//	Switch render targets
			//
			DX8CALL(SetRenderTarget (CurrentRenderTarget, CurrentDepthBuffer));
		}
	}

	IsRenderToTexture=true;
}


IDirect3DSwapChain8 *
DX8Wrapper::Create_Additional_Swap_Chain (HWND render_window)
{
	DX8_Assert();

	//
	//	Configure the presentation parameters for a windowed render target
	//
	D3DPRESENT_PARAMETERS params				= { 0 };
	params.BackBufferFormat						= _PresentParameters.BackBufferFormat;
	params.BackBufferCount						= 1;
	params.MultiSampleType						= D3DMULTISAMPLE_NONE;
	params.SwapEffect								= D3DSWAPEFFECT_COPY_VSYNC;
	params.hDeviceWindow							= render_window;
	params.Windowed								= TRUE;
	params.EnableAutoDepthStencil				= TRUE;
	params.AutoDepthStencilFormat				= _PresentParameters.AutoDepthStencilFormat;
	params.Flags									= 0;
	params.FullScreen_RefreshRateInHz		= D3DPRESENT_RATE_DEFAULT;
	params.FullScreen_PresentationInterval	= D3DPRESENT_INTERVAL_DEFAULT;

	//
	//	Create the swap chain
	//
	IDirect3DSwapChain8 *swap_chain = nullptr;
	DX8CALL(CreateAdditionalSwapChain(&params, &swap_chain));
	return swap_chain;
}

void DX8Wrapper::Flush_DX8_Resource_Manager(unsigned int bytes)
{
	DX8_Assert();
	DX8CALL(ResourceManagerDiscardBytes(bytes));
}

unsigned int DX8Wrapper::Get_Free_Texture_RAM()
{
	DX8_Assert();
	DX8_RECORD_DX8_CALLS();
	return DX8Wrapper::_Get_D3D_Device8()->GetAvailableTextureMem();
}

// Converts a linear gamma ramp to one that is controlled by:
// Gamma - controls the curvature of the middle of the curve
// Bright - controls the minimum value of the curve
// Contrast - controls the difference between the maximum and the minimum of the curve
void DX8Wrapper::Set_Gamma(float gamma,float bright,float contrast,bool calibrate,bool uselimit)
{
	gamma=Bound(gamma,0.6f,6.0f);
	bright=Bound(bright,-0.5f,0.5f);
	contrast=Bound(contrast,0.5f,2.0f);
	float oo_gamma=1.0f/gamma;

	DX8_Assert();
	DX8_RECORD_DX8_CALLS();

	DWORD flag=(calibrate?D3DSGR_CALIBRATE:D3DSGR_NO_CALIBRATION);

	D3DGAMMARAMP ramp;
	float			 limit;

	// IML: I'm not really sure what the intent of the 'limit' variable is. It does not produce useful results for my purposes.
	if (uselimit) {
		limit=(contrast-1)/2*contrast;
	} else {
		limit = 0.0f;
	}

	// HY - arrived at this equation after much trial and error.
	for (int i=0; i<256; i++) {
		float in,out;
		in=i/256.0f;
		float x=in-limit;
		x=Bound(x,0.0f,1.0f);
		x=powf(x,oo_gamma);
		out=contrast*x+bright;
		out=Bound(out,0.0f,1.0f);
		ramp.red[i]=(WORD) (out*65535);
		ramp.green[i]=(WORD) (out*65535);
		ramp.blue[i]=(WORD) (out*65535);
	}

	if (Get_Current_Caps()->Support_Gamma())	{
		DX8Wrapper::_Get_D3D_Device8()->SetGammaRamp(flag,&ramp);
	}
	// GeneralsX @build fbraz 10/02/2026 GDI gamma fallback Windows-only
	// Linux: Gamma adjustment via device only (no GDI fallback)
#ifdef _WIN32
	else {
		HWND hwnd = GetDesktopWindow();
		HDC hdc = GetDC(hwnd);
		if (hdc)
		{
			SetDeviceGammaRamp (hdc, &ramp);
			ReleaseDC (hwnd, hdc);
		}
	}
#endif
}

namespace wrapper
{
void D3DMatrixIdentity(D3DMATRIX* dxm)
{
	memset(dxm, 0, sizeof(*dxm));
	dxm->_11 = 1.0f;
	dxm->_22 = 1.0f;
	dxm->_33 = 1.0f;
	dxm->_44 = 1.0f;
}
} // namespace wrapper

void DX8Wrapper::Set_World_Identity()
{
	if (render_state_changed&(unsigned)WORLD_IDENTITY)
		return;
	// GeneralsX @build fbraz 10/02/2026 Use Matrix4x4 native method
	render_state.world.Make_Identity();
	render_state_changed|=(unsigned)WORLD_CHANGED|(unsigned)WORLD_IDENTITY;
}

void DX8Wrapper::Set_View_Identity()
{
	if (render_state_changed&(unsigned)VIEW_IDENTITY)
		return;
	// GeneralsX @build fbraz 10/02/2026 Use Matrix4x4 native method
	render_state.view.Make_Identity();
	render_state_changed|=(unsigned)VIEW_CHANGED|(unsigned)VIEW_IDENTITY;
}

//**********************************************************************************************
//! Resets render device to default state
/*!
*/
void DX8Wrapper::Apply_Default_State()
{
	SNAPSHOT_SAY(("DX8Wrapper::Apply_Default_State()"));

	// only set states used in game
	Set_DX8_Render_State(D3DRS_ZENABLE, TRUE);
//	Set_DX8_Render_State(D3DRS_FILLMODE, D3DFILL_SOLID);
	Set_DX8_Render_State(D3DRS_SHADEMODE, D3DSHADE_GOURAUD);
	//Set_DX8_Render_State(D3DRS_LINEPATTERN, 0);
	Set_DX8_Render_State(D3DRS_ZWRITEENABLE, TRUE);
	Set_DX8_Render_State(D3DRS_ALPHATESTENABLE, FALSE);
	//Set_DX8_Render_State(D3DRS_LASTPIXEL, FALSE);
	Set_DX8_Render_State(D3DRS_SRCBLEND, D3DBLEND_ONE);
	Set_DX8_Render_State(D3DRS_DESTBLEND, D3DBLEND_ZERO);
	Set_DX8_Render_State(D3DRS_CULLMODE, D3DCULL_CW);
	Set_DX8_Render_State(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
	Set_DX8_Render_State(D3DRS_ALPHAREF, 0);
	Set_DX8_Render_State(D3DRS_ALPHAFUNC, D3DCMP_LESSEQUAL);
	Set_DX8_Render_State(D3DRS_DITHERENABLE, FALSE);
	Set_DX8_Render_State(D3DRS_ALPHABLENDENABLE, FALSE);
	Set_DX8_Render_State(D3DRS_FOGENABLE, FALSE);
	Set_DX8_Render_State(D3DRS_SPECULARENABLE, FALSE);
//	Set_DX8_Render_State(D3DRS_ZVISIBLE, FALSE);
//	Set_DX8_Render_State(D3DRS_FOGCOLOR, 0);
//	Set_DX8_Render_State(D3DRS_FOGTABLEMODE, D3DFOG_NONE);
//	Set_DX8_Render_State(D3DRS_FOGSTART, 0);

//	Set_DX8_Render_State(D3DRS_FOGEND, WWMath::Float_As_Int(1.0f));
//	Set_DX8_Render_State(D3DRS_FOGDENSITY, WWMath::Float_As_Int(1.0f));

	//Set_DX8_Render_State(D3DRS_EDGEANTIALIAS, FALSE);
	Set_DX8_Render_State(D3DRS_ZBIAS, 0);
//	Set_DX8_Render_State(D3DRS_RANGEFOGENABLE, FALSE);
	Set_DX8_Render_State(D3DRS_STENCILENABLE, FALSE);
	Set_DX8_Render_State(D3DRS_STENCILFAIL, D3DSTENCILOP_KEEP);
	Set_DX8_Render_State(D3DRS_STENCILZFAIL, D3DSTENCILOP_KEEP);
	Set_DX8_Render_State(D3DRS_STENCILPASS, D3DSTENCILOP_KEEP);
	Set_DX8_Render_State(D3DRS_STENCILFUNC, D3DCMP_ALWAYS);
	Set_DX8_Render_State(D3DRS_STENCILREF, 0);
	Set_DX8_Render_State(D3DRS_STENCILMASK, 0xffffffff);
	Set_DX8_Render_State(D3DRS_STENCILWRITEMASK, 0xffffffff);
	Set_DX8_Render_State(D3DRS_TEXTUREFACTOR, 0);
/*	Set_DX8_Render_State(D3DRS_WRAP0, D3DWRAP_U| D3DWRAP_V);
	Set_DX8_Render_State(D3DRS_WRAP1, D3DWRAP_U| D3DWRAP_V);
	Set_DX8_Render_State(D3DRS_WRAP2, D3DWRAP_U| D3DWRAP_V);
	Set_DX8_Render_State(D3DRS_WRAP3, D3DWRAP_U| D3DWRAP_V);
	Set_DX8_Render_State(D3DRS_WRAP4, D3DWRAP_U| D3DWRAP_V);
	Set_DX8_Render_State(D3DRS_WRAP5, D3DWRAP_U| D3DWRAP_V);
	Set_DX8_Render_State(D3DRS_WRAP6, D3DWRAP_U| D3DWRAP_V);
	Set_DX8_Render_State(D3DRS_WRAP7, D3DWRAP_U| D3DWRAP_V);*/
	Set_DX8_Render_State(D3DRS_CLIPPING, TRUE);
	Set_DX8_Render_State(D3DRS_LIGHTING, FALSE);
	//Set_DX8_Render_State(D3DRS_AMBIENT, 0);
//	Set_DX8_Render_State(D3DRS_FOGVERTEXMODE, D3DFOG_NONE);
	Set_DX8_Render_State(D3DRS_COLORVERTEX, TRUE);
/*	Set_DX8_Render_State(D3DRS_LOCALVIEWER, TRUE);
	Set_DX8_Render_State(D3DRS_NORMALIZENORMALS, FALSE);
	Set_DX8_Render_State(D3DRS_DIFFUSEMATERIALSOURCE, D3DMCS_COLOR1);
	Set_DX8_Render_State(D3DRS_SPECULARMATERIALSOURCE, D3DMCS_COLOR2);
	Set_DX8_Render_State(D3DRS_AMBIENTMATERIALSOURCE, D3DMCS_MATERIAL);
	Set_DX8_Render_State(D3DRS_EMISSIVEMATERIALSOURCE, D3DMCS_MATERIAL);
	Set_DX8_Render_State(D3DRS_VERTEXBLEND, D3DVBF_DISABLE);*/
	//Set_DX8_Render_State(D3DRS_CLIPPLANEENABLE, 0);
	Set_DX8_Render_State(D3DRS_SOFTWAREVERTEXPROCESSING, FALSE);
	//Set_DX8_Render_State(D3DRS_POINTSIZE, 0x3f800000);
	//Set_DX8_Render_State(D3DRS_POINTSIZE_MIN, 0);
	//Set_DX8_Render_State(D3DRS_POINTSPRITEENABLE, FALSE);
	//Set_DX8_Render_State(D3DRS_POINTSCALEENABLE, FALSE);
	//Set_DX8_Render_State(D3DRS_POINTSCALE_A, 0);
	//Set_DX8_Render_State(D3DRS_POINTSCALE_B, 0);
	//Set_DX8_Render_State(D3DRS_POINTSCALE_C, 0);
	//Set_DX8_Render_State(D3DRS_MULTISAMPLEANTIALIAS, TRUE);
	//Set_DX8_Render_State(D3DRS_MULTISAMPLEMASK, 0xffffffff);
	//Set_DX8_Render_State(D3DRS_PATCHEDGESTYLE, D3DPATCHEDGE_DISCRETE);
	//Set_DX8_Render_State(D3DRS_PATCHSEGMENTS, 0x3f800000);
	//Set_DX8_Render_State(D3DRS_DEBUGMONITORTOKEN, D3DDMT_ENABLE);
	//Set_DX8_Render_State(D3DRS_POINTSIZE_MAX, Float_At_Int(64.0f));
	//Set_DX8_Render_State(D3DRS_INDEXEDVERTEXBLENDENABLE, FALSE);
	Set_DX8_Render_State(D3DRS_COLORWRITEENABLE, 0x0000000f);
	//Set_DX8_Render_State(D3DRS_TWEENFACTOR, 0);
	Set_DX8_Render_State(D3DRS_BLENDOP, D3DBLENDOP_ADD);
	//Set_DX8_Render_State(D3DRS_POSITIONORDER, D3DORDER_CUBIC);
	//Set_DX8_Render_State(D3DRS_NORMALORDER, D3DORDER_LINEAR);

	// disable TSS stages
	int i;
	for (i=0; i<CurrentCaps->Get_Max_Textures_Per_Pass(); i++)
	{
		Set_DX8_Texture_Stage_State(i, D3DTSS_COLOROP, D3DTOP_DISABLE);
		Set_DX8_Texture_Stage_State(i, D3DTSS_COLORARG1, D3DTA_TEXTURE);
		Set_DX8_Texture_Stage_State(i, D3DTSS_COLORARG2, D3DTA_DIFFUSE);

		Set_DX8_Texture_Stage_State(i, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
		Set_DX8_Texture_Stage_State(i, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
		Set_DX8_Texture_Stage_State(i, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);

		/*Set_DX8_Texture_Stage_State(i, D3DTSS_BUMPENVMAT00, 0);
		Set_DX8_Texture_Stage_State(i, D3DTSS_BUMPENVMAT01, 0);
		Set_DX8_Texture_Stage_State(i, D3DTSS_BUMPENVMAT10, 0);
		Set_DX8_Texture_Stage_State(i, D3DTSS_BUMPENVMAT11, 0);
		Set_DX8_Texture_Stage_State(i, D3DTSS_BUMPENVLSCALE, 0);
		Set_DX8_Texture_Stage_State(i, D3DTSS_BUMPENVLOFFSET, 0);*/

		Set_DX8_Texture_Stage_State(i, D3DTSS_TEXCOORDINDEX, i);


		Set_DX8_Texture_Stage_State(i, D3DTSS_ADDRESSU, D3DTADDRESS_WRAP);
		Set_DX8_Texture_Stage_State(i, D3DTSS_ADDRESSV, D3DTADDRESS_WRAP);
		Set_DX8_Texture_Stage_State(i, D3DTSS_BORDERCOLOR, 0);
//		Set_DX8_Texture_Stage_State(i, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
//		Set_DX8_Texture_Stage_State(i, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
//		Set_DX8_Texture_Stage_State(i, D3DTSS_MIPFILTER, D3DTEXF_LINEAR);
//		Set_DX8_Texture_Stage_State(i, D3DTSS_MIPMAPLODBIAS, 0);
//		Set_DX8_Texture_Stage_State(i, D3DTSS_MAXMIPLEVEL, 0);
//		Set_DX8_Texture_Stage_State(i, D3DTSS_MAXANISOTROPY, 1);
		//Set_DX8_Texture_Stage_State(i, D3DTSS_ADDRESSW, D3DTADDRESS_WRAP);
		//Set_DX8_Texture_Stage_State(i, D3DTSS_COLORARG0, D3DTA_CURRENT);
		//Set_DX8_Texture_Stage_State(i, D3DTSS_ALPHAARG0, D3DTA_CURRENT);
		//Set_DX8_Texture_Stage_State(i, D3DTSS_RESULTARG, D3DTA_CURRENT);

		Set_DX8_Texture_Stage_State(i, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
		Set_Texture(i,nullptr);
	}

//	DX8Wrapper::Set_Material(nullptr);
	VertexMaterialClass::Apply_Null();

	for (unsigned index=0;index<4;++index) {
		SNAPSHOT_SAY(("Clearing light %d to null",index));
		Set_DX8_Light(index,nullptr);
	}

	// set up simple default TSS
	Vector4 vconst[MAX_VERTEX_SHADER_CONSTANTS];
	memset(vconst,0,sizeof(Vector4)*MAX_VERTEX_SHADER_CONSTANTS);
	Set_Vertex_Shader_Constant(0, vconst, MAX_VERTEX_SHADER_CONSTANTS);

	Vector4 pconst[MAX_PIXEL_SHADER_CONSTANTS];
	memset(pconst,0,sizeof(Vector4)*MAX_PIXEL_SHADER_CONSTANTS);
	Set_Pixel_Shader_Constant(0, pconst, MAX_PIXEL_SHADER_CONSTANTS);

	Set_Vertex_Shader(DX8_FVF_XYZNDUV2);
	Set_Pixel_Shader(0);

	ShaderClass::Invalidate();
}

const char* DX8Wrapper::Get_DX8_Render_State_Name(D3DRENDERSTATETYPE state)
{
	switch (state) {
	case D3DRS_ZENABLE                       : return "D3DRS_ZENABLE";
	case D3DRS_FILLMODE                      : return "D3DRS_FILLMODE";
	case D3DRS_SHADEMODE                     : return "D3DRS_SHADEMODE";
	case D3DRS_LINEPATTERN                   : return "D3DRS_LINEPATTERN";
	case D3DRS_ZWRITEENABLE                  : return "D3DRS_ZWRITEENABLE";
	case D3DRS_ALPHATESTENABLE               : return "D3DRS_ALPHATESTENABLE";
	case D3DRS_LASTPIXEL                     : return "D3DRS_LASTPIXEL";
	case D3DRS_SRCBLEND                      : return "D3DRS_SRCBLEND";
	case D3DRS_DESTBLEND                     : return "D3DRS_DESTBLEND";
	case D3DRS_CULLMODE                      : return "D3DRS_CULLMODE";
	case D3DRS_ZFUNC                         : return "D3DRS_ZFUNC";
	case D3DRS_ALPHAREF                      : return "D3DRS_ALPHAREF";
	case D3DRS_ALPHAFUNC                     : return "D3DRS_ALPHAFUNC";
	case D3DRS_DITHERENABLE                  : return "D3DRS_DITHERENABLE";
	case D3DRS_ALPHABLENDENABLE              : return "D3DRS_ALPHABLENDENABLE";
	case D3DRS_FOGENABLE                     : return "D3DRS_FOGENABLE";
	case D3DRS_SPECULARENABLE                : return "D3DRS_SPECULARENABLE";
	case D3DRS_ZVISIBLE                      : return "D3DRS_ZVISIBLE";
	case D3DRS_FOGCOLOR                      : return "D3DRS_FOGCOLOR";
	case D3DRS_FOGTABLEMODE                  : return "D3DRS_FOGTABLEMODE";
	case D3DRS_FOGSTART                      : return "D3DRS_FOGSTART";
	case D3DRS_FOGEND                        : return "D3DRS_FOGEND";
	case D3DRS_FOGDENSITY                    : return "D3DRS_FOGDENSITY";
	case D3DRS_EDGEANTIALIAS                 : return "D3DRS_EDGEANTIALIAS";
	case D3DRS_ZBIAS                         : return "D3DRS_ZBIAS";
	case D3DRS_RANGEFOGENABLE                : return "D3DRS_RANGEFOGENABLE";
	case D3DRS_STENCILENABLE                 : return "D3DRS_STENCILENABLE";
	case D3DRS_STENCILFAIL                   : return "D3DRS_STENCILFAIL";
	case D3DRS_STENCILZFAIL                  : return "D3DRS_STENCILZFAIL";
	case D3DRS_STENCILPASS                   : return "D3DRS_STENCILPASS";
	case D3DRS_STENCILFUNC                   : return "D3DRS_STENCILFUNC";
	case D3DRS_STENCILREF                    : return "D3DRS_STENCILREF";
	case D3DRS_STENCILMASK                   : return "D3DRS_STENCILMASK";
	case D3DRS_STENCILWRITEMASK              : return "D3DRS_STENCILWRITEMASK";
	case D3DRS_TEXTUREFACTOR                 : return "D3DRS_TEXTUREFACTOR";
	case D3DRS_WRAP0                         : return "D3DRS_WRAP0";
	case D3DRS_WRAP1                         : return "D3DRS_WRAP1";
	case D3DRS_WRAP2                         : return "D3DRS_WRAP2";
	case D3DRS_WRAP3                         : return "D3DRS_WRAP3";
	case D3DRS_WRAP4                         : return "D3DRS_WRAP4";
	case D3DRS_WRAP5                         : return "D3DRS_WRAP5";
	case D3DRS_WRAP6                         : return "D3DRS_WRAP6";
	case D3DRS_WRAP7                         : return "D3DRS_WRAP7";
	case D3DRS_CLIPPING                      : return "D3DRS_CLIPPING";
	case D3DRS_LIGHTING                      : return "D3DRS_LIGHTING";
	case D3DRS_AMBIENT                       : return "D3DRS_AMBIENT";
	case D3DRS_FOGVERTEXMODE                 : return "D3DRS_FOGVERTEXMODE";
	case D3DRS_COLORVERTEX                   : return "D3DRS_COLORVERTEX";
	case D3DRS_LOCALVIEWER                   : return "D3DRS_LOCALVIEWER";
	case D3DRS_NORMALIZENORMALS              : return "D3DRS_NORMALIZENORMALS";
	case D3DRS_DIFFUSEMATERIALSOURCE         : return "D3DRS_DIFFUSEMATERIALSOURCE";
	case D3DRS_SPECULARMATERIALSOURCE        : return "D3DRS_SPECULARMATERIALSOURCE";
	case D3DRS_AMBIENTMATERIALSOURCE         : return "D3DRS_AMBIENTMATERIALSOURCE";
	case D3DRS_EMISSIVEMATERIALSOURCE        : return "D3DRS_EMISSIVEMATERIALSOURCE";
	case D3DRS_VERTEXBLEND                   : return "D3DRS_VERTEXBLEND";
	case D3DRS_CLIPPLANEENABLE               : return "D3DRS_CLIPPLANEENABLE";
	case D3DRS_SOFTWAREVERTEXPROCESSING      : return "D3DRS_SOFTWAREVERTEXPROCESSING";
	case D3DRS_POINTSIZE                     : return "D3DRS_POINTSIZE";
	case D3DRS_POINTSIZE_MIN                 : return "D3DRS_POINTSIZE_MIN";
	case D3DRS_POINTSPRITEENABLE             : return "D3DRS_POINTSPRITEENABLE";
	case D3DRS_POINTSCALEENABLE              : return "D3DRS_POINTSCALEENABLE";
	case D3DRS_POINTSCALE_A                  : return "D3DRS_POINTSCALE_A";
	case D3DRS_POINTSCALE_B                  : return "D3DRS_POINTSCALE_B";
	case D3DRS_POINTSCALE_C                  : return "D3DRS_POINTSCALE_C";
	case D3DRS_MULTISAMPLEANTIALIAS          : return "D3DRS_MULTISAMPLEANTIALIAS";
	case D3DRS_MULTISAMPLEMASK               : return "D3DRS_MULTISAMPLEMASK";
	case D3DRS_PATCHEDGESTYLE                : return "D3DRS_PATCHEDGESTYLE";
	case D3DRS_PATCHSEGMENTS                 : return "D3DRS_PATCHSEGMENTS";
	case D3DRS_DEBUGMONITORTOKEN             : return "D3DRS_DEBUGMONITORTOKEN";
	case D3DRS_POINTSIZE_MAX                 : return "D3DRS_POINTSIZE_MAX";
	case D3DRS_INDEXEDVERTEXBLENDENABLE      : return "D3DRS_INDEXEDVERTEXBLENDENABLE";
	case D3DRS_COLORWRITEENABLE              : return "D3DRS_COLORWRITEENABLE";
	case D3DRS_TWEENFACTOR                   : return "D3DRS_TWEENFACTOR";
	case D3DRS_BLENDOP                       : return "D3DRS_BLENDOP";
//	case D3DRS_POSITIONORDER                 : return "D3DRS_POSITIONORDER";
//	case D3DRS_NORMALORDER                   : return "D3DRS_NORMALORDER";
	default											  : return "UNKNOWN";
	}
}

const char* DX8Wrapper::Get_DX8_Texture_Stage_State_Name(D3DTEXTURESTAGESTATETYPE state)
{
	switch (state) {
	case D3DTSS_COLOROP                   : return "D3DTSS_COLOROP";
	case D3DTSS_COLORARG1                 : return "D3DTSS_COLORARG1";
	case D3DTSS_COLORARG2                 : return "D3DTSS_COLORARG2";
	case D3DTSS_ALPHAOP                   : return "D3DTSS_ALPHAOP";
	case D3DTSS_ALPHAARG1                 : return "D3DTSS_ALPHAARG1";
	case D3DTSS_ALPHAARG2                 : return "D3DTSS_ALPHAARG2";
	case D3DTSS_BUMPENVMAT00              : return "D3DTSS_BUMPENVMAT00";
	case D3DTSS_BUMPENVMAT01              : return "D3DTSS_BUMPENVMAT01";
	case D3DTSS_BUMPENVMAT10              : return "D3DTSS_BUMPENVMAT10";
	case D3DTSS_BUMPENVMAT11              : return "D3DTSS_BUMPENVMAT11";
	case D3DTSS_TEXCOORDINDEX             : return "D3DTSS_TEXCOORDINDEX";
	case D3DTSS_ADDRESSU                  : return "D3DTSS_ADDRESSU";
	case D3DTSS_ADDRESSV                  : return "D3DTSS_ADDRESSV";
	case D3DTSS_BORDERCOLOR               : return "D3DTSS_BORDERCOLOR";
	case D3DTSS_MAGFILTER                 : return "D3DTSS_MAGFILTER";
	case D3DTSS_MINFILTER                 : return "D3DTSS_MINFILTER";
	case D3DTSS_MIPFILTER                 : return "D3DTSS_MIPFILTER";
	case D3DTSS_MIPMAPLODBIAS             : return "D3DTSS_MIPMAPLODBIAS";
	case D3DTSS_MAXMIPLEVEL               : return "D3DTSS_MAXMIPLEVEL";
	case D3DTSS_MAXANISOTROPY             : return "D3DTSS_MAXANISOTROPY";
	case D3DTSS_BUMPENVLSCALE             : return "D3DTSS_BUMPENVLSCALE";
	case D3DTSS_BUMPENVLOFFSET            : return "D3DTSS_BUMPENVLOFFSET";
	case D3DTSS_TEXTURETRANSFORMFLAGS     : return "D3DTSS_TEXTURETRANSFORMFLAGS";
	case D3DTSS_ADDRESSW                  : return "D3DTSS_ADDRESSW";
	case D3DTSS_COLORARG0                 : return "D3DTSS_COLORARG0";
	case D3DTSS_ALPHAARG0                 : return "D3DTSS_ALPHAARG0";
	case D3DTSS_RESULTARG                 : return "D3DTSS_RESULTARG";
	default										  : return "UNKNOWN";
	}
}

void DX8Wrapper::Get_DX8_Render_State_Value_Name(StringClass& name, D3DRENDERSTATETYPE state, unsigned value)
{
	switch (state) {
	case D3DRS_ZENABLE:
		name=Get_DX8_ZBuffer_Type_Name(value);
		break;

	case D3DRS_FILLMODE:
		name=Get_DX8_Fill_Mode_Name(value);
		break;

	case D3DRS_SHADEMODE:
		name=Get_DX8_Shade_Mode_Name(value);
		break;

	case D3DRS_LINEPATTERN:
	case D3DRS_FOGCOLOR:
	case D3DRS_ALPHAREF:
	case D3DRS_STENCILMASK:
	case D3DRS_STENCILWRITEMASK:
	case D3DRS_TEXTUREFACTOR:
	case D3DRS_AMBIENT:
	case D3DRS_CLIPPLANEENABLE:
	case D3DRS_MULTISAMPLEMASK:
		name.Format("0x%x",value);
		break;

	case D3DRS_ZWRITEENABLE:
	case D3DRS_ALPHATESTENABLE:
	case D3DRS_LASTPIXEL:
	case D3DRS_DITHERENABLE:
	case D3DRS_ALPHABLENDENABLE:
	case D3DRS_FOGENABLE:
	case D3DRS_SPECULARENABLE:
	case D3DRS_STENCILENABLE:
	case D3DRS_RANGEFOGENABLE:
	case D3DRS_EDGEANTIALIAS:
	case D3DRS_CLIPPING:
	case D3DRS_LIGHTING:
	case D3DRS_COLORVERTEX:
	case D3DRS_LOCALVIEWER:
	case D3DRS_NORMALIZENORMALS:
	case D3DRS_SOFTWAREVERTEXPROCESSING:
	case D3DRS_POINTSPRITEENABLE:
	case D3DRS_POINTSCALEENABLE:
	case D3DRS_MULTISAMPLEANTIALIAS:
	case D3DRS_INDEXEDVERTEXBLENDENABLE:
		name=value ? "TRUE" : "FALSE";
		break;

	case D3DRS_SRCBLEND:
	case D3DRS_DESTBLEND:
		name=Get_DX8_Blend_Name(value);
		break;

	case D3DRS_CULLMODE:
		name=Get_DX8_Cull_Mode_Name(value);
		break;

	case D3DRS_ZFUNC:
	case D3DRS_ALPHAFUNC:
	case D3DRS_STENCILFUNC:
		name=Get_DX8_Cmp_Func_Name(value);
		break;

	case D3DRS_ZVISIBLE:
		name="NOTSUPPORTED";
		break;

	case D3DRS_FOGTABLEMODE:
	case D3DRS_FOGVERTEXMODE:
		name=Get_DX8_Fog_Mode_Name(value);
		break;

	case D3DRS_FOGSTART:
	case D3DRS_FOGEND:
	case D3DRS_FOGDENSITY:
	case D3DRS_POINTSIZE:
	case D3DRS_POINTSIZE_MIN:
	case D3DRS_POINTSCALE_A:
	case D3DRS_POINTSCALE_B:
	case D3DRS_POINTSCALE_C:
	case D3DRS_PATCHSEGMENTS:
	case D3DRS_POINTSIZE_MAX:
	case D3DRS_TWEENFACTOR:
		name.Format("%f",*(float*)&value);
		break;

	case D3DRS_ZBIAS:
	case D3DRS_STENCILREF:
		name.Format("%d",value);
		break;

	case D3DRS_STENCILFAIL:
	case D3DRS_STENCILZFAIL:
	case D3DRS_STENCILPASS:
		name=Get_DX8_Stencil_Op_Name(value);
		break;

	case D3DRS_WRAP0:
	case D3DRS_WRAP1:
	case D3DRS_WRAP2:
	case D3DRS_WRAP3:
	case D3DRS_WRAP4:
	case D3DRS_WRAP5:
	case D3DRS_WRAP6:
	case D3DRS_WRAP7:
		name="0";
		if (value&D3DWRAP_U) name+="|D3DWRAP_U";
		if (value&D3DWRAP_V) name+="|D3DWRAP_V";
		if (value&D3DWRAP_W) name+="|D3DWRAP_W";
		break;

	case D3DRS_DIFFUSEMATERIALSOURCE:
	case D3DRS_SPECULARMATERIALSOURCE:
	case D3DRS_AMBIENTMATERIALSOURCE:
	case D3DRS_EMISSIVEMATERIALSOURCE:
		name=Get_DX8_Material_Source_Name(value);
		break;

	case D3DRS_VERTEXBLEND:
		name=Get_DX8_Vertex_Blend_Flag_Name(value);
		break;

	case D3DRS_PATCHEDGESTYLE:
		name=Get_DX8_Patch_Edge_Style_Name(value);
		break;

	case D3DRS_DEBUGMONITORTOKEN:
		name=Get_DX8_Debug_Monitor_Token_Name(value);
		break;

	case D3DRS_COLORWRITEENABLE:
		name="0";
		if (value&D3DCOLORWRITEENABLE_RED) name+="|D3DCOLORWRITEENABLE_RED";
		if (value&D3DCOLORWRITEENABLE_GREEN) name+="|D3DCOLORWRITEENABLE_GREEN";
		if (value&D3DCOLORWRITEENABLE_BLUE) name+="|D3DCOLORWRITEENABLE_BLUE";
		if (value&D3DCOLORWRITEENABLE_ALPHA) name+="|D3DCOLORWRITEENABLE_ALPHA";
		break;
	case D3DRS_BLENDOP:
		name=Get_DX8_Blend_Op_Name(value);
		break;
	default:
		name.Format("UNKNOWN (%d)",value);
		break;
	}
}

void DX8Wrapper::Get_DX8_Texture_Stage_State_Value_Name(StringClass& name, D3DTEXTURESTAGESTATETYPE state, unsigned value)
{
	switch (state) {
	case D3DTSS_COLOROP:
	case D3DTSS_ALPHAOP:
		name=Get_DX8_Texture_Op_Name(value);
		break;

	case D3DTSS_COLORARG0:
	case D3DTSS_COLORARG1:
	case D3DTSS_COLORARG2:
	case D3DTSS_ALPHAARG0:
	case D3DTSS_ALPHAARG1:
	case D3DTSS_ALPHAARG2:
	case D3DTSS_RESULTARG:
		name=Get_DX8_Texture_Arg_Name(value);
		break;

	case D3DTSS_ADDRESSU:
	case D3DTSS_ADDRESSV:
	case D3DTSS_ADDRESSW:
		name=Get_DX8_Texture_Address_Name(value);
		break;

	case D3DTSS_MAGFILTER:
	case D3DTSS_MINFILTER:
	case D3DTSS_MIPFILTER:
		name=Get_DX8_Texture_Filter_Name(value);
		break;

	case D3DTSS_TEXTURETRANSFORMFLAGS:
		name=Get_DX8_Texture_Transform_Flag_Name(value);
		break;

	// Floating point values
	case D3DTSS_MIPMAPLODBIAS:
	case D3DTSS_BUMPENVMAT00:
	case D3DTSS_BUMPENVMAT01:
	case D3DTSS_BUMPENVMAT10:
	case D3DTSS_BUMPENVMAT11:
	case D3DTSS_BUMPENVLSCALE:
	case D3DTSS_BUMPENVLOFFSET:
		name.Format("%f",*(float*)&value);
		break;

	case D3DTSS_TEXCOORDINDEX:
		if ((value&0xffff0000)==D3DTSS_TCI_CAMERASPACENORMAL) {
			name.Format("D3DTSS_TCI_CAMERASPACENORMAL|%d",value&0xffff);
		}
		else if ((value&0xffff0000)==D3DTSS_TCI_CAMERASPACEPOSITION) {
			name.Format("D3DTSS_TCI_CAMERASPACEPOSITION|%d",value&0xffff);
		}
		else if ((value&0xffff0000)==D3DTSS_TCI_CAMERASPACEREFLECTIONVECTOR) {
			name.Format("D3DTSS_TCI_CAMERASPACEREFLECTIONVECTOR|%d",value&0xffff);
		}
		else {
			name.Format("%d",value);
		}
		break;

	// Integer value
	case D3DTSS_MAXMIPLEVEL:
	case D3DTSS_MAXANISOTROPY:
		name.Format("%d",value);
		break;
	// Hex values
	case D3DTSS_BORDERCOLOR:
		name.Format("0x%x",value);
		break;

	default:
		name.Format("UNKNOWN (%d)",value);
		break;
	}
}

const char* DX8Wrapper::Get_DX8_Texture_Op_Name(unsigned value)
{
	switch (value) {
	case D3DTOP_DISABLE                      : return "D3DTOP_DISABLE";
	case D3DTOP_SELECTARG1                   : return "D3DTOP_SELECTARG1";
	case D3DTOP_SELECTARG2                   : return "D3DTOP_SELECTARG2";
	case D3DTOP_MODULATE                     : return "D3DTOP_MODULATE";
	case D3DTOP_MODULATE2X                   : return "D3DTOP_MODULATE2X";
	case D3DTOP_MODULATE4X                   : return "D3DTOP_MODULATE4X";
	case D3DTOP_ADD                          : return "D3DTOP_ADD";
	case D3DTOP_ADDSIGNED                    : return "D3DTOP_ADDSIGNED";
	case D3DTOP_ADDSIGNED2X                  : return "D3DTOP_ADDSIGNED2X";
	case D3DTOP_SUBTRACT                     : return "D3DTOP_SUBTRACT";
	case D3DTOP_ADDSMOOTH                    : return "D3DTOP_ADDSMOOTH";
	case D3DTOP_BLENDDIFFUSEALPHA            : return "D3DTOP_BLENDDIFFUSEALPHA";
	case D3DTOP_BLENDTEXTUREALPHA            : return "D3DTOP_BLENDTEXTUREALPHA";
	case D3DTOP_BLENDFACTORALPHA             : return "D3DTOP_BLENDFACTORALPHA";
	case D3DTOP_BLENDTEXTUREALPHAPM          : return "D3DTOP_BLENDTEXTUREALPHAPM";
	case D3DTOP_BLENDCURRENTALPHA            : return "D3DTOP_BLENDCURRENTALPHA";
	case D3DTOP_PREMODULATE                  : return "D3DTOP_PREMODULATE";
	case D3DTOP_MODULATEALPHA_ADDCOLOR       : return "D3DTOP_MODULATEALPHA_ADDCOLOR";
	case D3DTOP_MODULATECOLOR_ADDALPHA       : return "D3DTOP_MODULATECOLOR_ADDALPHA";
	case D3DTOP_MODULATEINVALPHA_ADDCOLOR    : return "D3DTOP_MODULATEINVALPHA_ADDCOLOR";
	case D3DTOP_MODULATEINVCOLOR_ADDALPHA    : return "D3DTOP_MODULATEINVCOLOR_ADDALPHA";
	case D3DTOP_BUMPENVMAP                   : return "D3DTOP_BUMPENVMAP";
	case D3DTOP_BUMPENVMAPLUMINANCE          : return "D3DTOP_BUMPENVMAPLUMINANCE";
	case D3DTOP_DOTPRODUCT3                  : return "D3DTOP_DOTPRODUCT3";
	case D3DTOP_MULTIPLYADD                  : return "D3DTOP_MULTIPLYADD";
	case D3DTOP_LERP                         : return "D3DTOP_LERP";
	default										     : return "UNKNOWN";
	}
}

const char* DX8Wrapper::Get_DX8_Texture_Arg_Name(unsigned value)
{
	switch (value) {
	case D3DTA_CURRENT			: return "D3DTA_CURRENT";
	case D3DTA_DIFFUSE			: return "D3DTA_DIFFUSE";
	case D3DTA_SELECTMASK		: return "D3DTA_SELECTMASK";
	case D3DTA_SPECULAR			: return "D3DTA_SPECULAR";
	case D3DTA_TEMP				: return "D3DTA_TEMP";
	case D3DTA_TEXTURE			: return "D3DTA_TEXTURE";
	case D3DTA_TFACTOR			: return "D3DTA_TFACTOR";
	case D3DTA_ALPHAREPLICATE	: return "D3DTA_ALPHAREPLICATE";
	case D3DTA_COMPLEMENT		: return "D3DTA_COMPLEMENT";
	default					      : return "UNKNOWN";
	}
}

const char* DX8Wrapper::Get_DX8_Texture_Filter_Name(unsigned value)
{
	switch (value) {
	case D3DTEXF_NONE				: return "D3DTEXF_NONE";
	case D3DTEXF_POINT			: return "D3DTEXF_POINT";
	case D3DTEXF_LINEAR			: return "D3DTEXF_LINEAR";
	case D3DTEXF_ANISOTROPIC	: return "D3DTEXF_ANISOTROPIC";
	case D3DTEXF_FLATCUBIC		: return "D3DTEXF_FLATCUBIC";
	case D3DTEXF_GAUSSIANCUBIC	: return "D3DTEXF_GAUSSIANCUBIC";
	default					      : return "UNKNOWN";
	}
}

const char* DX8Wrapper::Get_DX8_Texture_Address_Name(unsigned value)
{
	switch (value) {
	case D3DTADDRESS_WRAP		: return "D3DTADDRESS_WRAP";
	case D3DTADDRESS_MIRROR		: return "D3DTADDRESS_MIRROR";
	case D3DTADDRESS_CLAMP		: return "D3DTADDRESS_CLAMP";
	case D3DTADDRESS_BORDER		: return "D3DTADDRESS_BORDER";
	case D3DTADDRESS_MIRRORONCE: return "D3DTADDRESS_MIRRORONCE";
	default					      : return "UNKNOWN";
	}
}

const char* DX8Wrapper::Get_DX8_Texture_Transform_Flag_Name(unsigned value)
{
	switch (value) {
	case D3DTTFF_DISABLE			: return "D3DTTFF_DISABLE";
	case D3DTTFF_COUNT1			: return "D3DTTFF_COUNT1";
	case D3DTTFF_COUNT2			: return "D3DTTFF_COUNT2";
	case D3DTTFF_COUNT3			: return "D3DTTFF_COUNT3";
	case D3DTTFF_COUNT4			: return "D3DTTFF_COUNT4";
	case D3DTTFF_PROJECTED		: return "D3DTTFF_PROJECTED";
	default					      : return "UNKNOWN";
	}
}

const char* DX8Wrapper::Get_DX8_ZBuffer_Type_Name(unsigned value)
{
	switch (value) {
	case D3DZB_FALSE				: return "D3DZB_FALSE";
	case D3DZB_TRUE				: return "D3DZB_TRUE";
	case D3DZB_USEW				: return "D3DZB_USEW";
	default					      : return "UNKNOWN";
	}
}

const char* DX8Wrapper::Get_DX8_Fill_Mode_Name(unsigned value)
{
	switch (value) {
	case D3DFILL_POINT			: return "D3DFILL_POINT";
	case D3DFILL_WIREFRAME		: return "D3DFILL_WIREFRAME";
	case D3DFILL_SOLID			: return "D3DFILL_SOLID";
	default					      : return "UNKNOWN";
	}
}

const char* DX8Wrapper::Get_DX8_Shade_Mode_Name(unsigned value)
{
	switch (value) {
	case D3DSHADE_FLAT			: return "D3DSHADE_FLAT";
	case D3DSHADE_GOURAUD		: return "D3DSHADE_GOURAUD";
	case D3DSHADE_PHONG			: return "D3DSHADE_PHONG";
	default							: return "UNKNOWN";
	}
}

const char* DX8Wrapper::Get_DX8_Blend_Name(unsigned value)
{
	switch (value) {
	case D3DBLEND_ZERO                : return "D3DBLEND_ZERO";
	case D3DBLEND_ONE                 : return "D3DBLEND_ONE";
	case D3DBLEND_SRCCOLOR            : return "D3DBLEND_SRCCOLOR";
	case D3DBLEND_INVSRCCOLOR         : return "D3DBLEND_INVSRCCOLOR";
	case D3DBLEND_SRCALPHA            : return "D3DBLEND_SRCALPHA";
	case D3DBLEND_INVSRCALPHA         : return "D3DBLEND_INVSRCALPHA";
	case D3DBLEND_DESTALPHA           : return "D3DBLEND_DESTALPHA";
	case D3DBLEND_INVDESTALPHA        : return "D3DBLEND_INVDESTALPHA";
	case D3DBLEND_DESTCOLOR           : return "D3DBLEND_DESTCOLOR";
	case D3DBLEND_INVDESTCOLOR        : return "D3DBLEND_INVDESTCOLOR";
	case D3DBLEND_SRCALPHASAT         : return "D3DBLEND_SRCALPHASAT";
	case D3DBLEND_BOTHSRCALPHA        : return "D3DBLEND_BOTHSRCALPHA";
	case D3DBLEND_BOTHINVSRCALPHA     : return "D3DBLEND_BOTHINVSRCALPHA";
	default									 : return "UNKNOWN";
	}
}

const char* DX8Wrapper::Get_DX8_Cull_Mode_Name(unsigned value)
{
	switch (value) {
	case D3DCULL_NONE				: return "D3DCULL_NONE";
	case D3DCULL_CW				: return "D3DCULL_CW";
	case D3DCULL_CCW				: return "D3DCULL_CCW";
	default							: return "UNKNOWN";
	}
}

const char* DX8Wrapper::Get_DX8_Cmp_Func_Name(unsigned value)
{
	switch (value) {
	case D3DCMP_NEVER          : return "D3DCMP_NEVER";
	case D3DCMP_LESS           : return "D3DCMP_LESS";
	case D3DCMP_EQUAL          : return "D3DCMP_EQUAL";
	case D3DCMP_LESSEQUAL      : return "D3DCMP_LESSEQUAL";
	case D3DCMP_GREATER        : return "D3DCMP_GREATER";
	case D3DCMP_NOTEQUAL       : return "D3DCMP_NOTEQUAL";
	case D3DCMP_GREATEREQUAL   : return "D3DCMP_GREATEREQUAL";
	case D3DCMP_ALWAYS         : return "D3DCMP_ALWAYS";
	default							: return "UNKNOWN";
	}
}

const char* DX8Wrapper::Get_DX8_Fog_Mode_Name(unsigned value)
{
	switch (value) {
	case D3DFOG_NONE				: return "D3DFOG_NONE";
	case D3DFOG_EXP				: return "D3DFOG_EXP";
	case D3DFOG_EXP2				: return "D3DFOG_EXP2";
	case D3DFOG_LINEAR			: return "D3DFOG_LINEAR";
	default							: return "UNKNOWN";
	}
}

const char* DX8Wrapper::Get_DX8_Stencil_Op_Name(unsigned value)
{
	switch (value) {
	case D3DSTENCILOP_KEEP		: return "D3DSTENCILOP_KEEP";
	case D3DSTENCILOP_ZERO		: return "D3DSTENCILOP_ZERO";
	case D3DSTENCILOP_REPLACE	: return "D3DSTENCILOP_REPLACE";
	case D3DSTENCILOP_INCRSAT	: return "D3DSTENCILOP_INCRSAT";
	case D3DSTENCILOP_DECRSAT	: return "D3DSTENCILOP_DECRSAT";
	case D3DSTENCILOP_INVERT	: return "D3DSTENCILOP_INVERT";
	case D3DSTENCILOP_INCR		: return "D3DSTENCILOP_INCR";
	case D3DSTENCILOP_DECR		: return "D3DSTENCILOP_DECR";
	default							: return "UNKNOWN";
	}
}

const char* DX8Wrapper::Get_DX8_Material_Source_Name(unsigned value)
{
	switch (value) {
	case D3DMCS_MATERIAL			: return "D3DMCS_MATERIAL";
	case D3DMCS_COLOR1			: return "D3DMCS_COLOR1";
	case D3DMCS_COLOR2			: return "D3DMCS_COLOR2";
	default							: return "UNKNOWN";
	}
}

const char* DX8Wrapper::Get_DX8_Vertex_Blend_Flag_Name(unsigned value)
{
	switch (value) {
	case D3DVBF_DISABLE			: return "D3DVBF_DISABLE";
	case D3DVBF_1WEIGHTS			: return "D3DVBF_1WEIGHTS";
	case D3DVBF_2WEIGHTS			: return "D3DVBF_2WEIGHTS";
	case D3DVBF_3WEIGHTS			: return "D3DVBF_3WEIGHTS";
	case D3DVBF_TWEENING			: return "D3DVBF_TWEENING";
	case D3DVBF_0WEIGHTS			: return "D3DVBF_0WEIGHTS";
	default							: return "UNKNOWN";
	}
}

const char* DX8Wrapper::Get_DX8_Patch_Edge_Style_Name(unsigned value)
{
	switch (value) {
	case D3DPATCHEDGE_DISCRETE	: return "D3DPATCHEDGE_DISCRETE";
   case D3DPATCHEDGE_CONTINUOUS:return "D3DPATCHEDGE_CONTINUOUS";
	default							: return "UNKNOWN";
	}
}

const char* DX8Wrapper::Get_DX8_Debug_Monitor_Token_Name(unsigned value)
{
	switch (value) {
	case D3DDMT_ENABLE			: return "D3DDMT_ENABLE";
	case D3DDMT_DISABLE			: return "D3DDMT_DISABLE";
	default							: return "UNKNOWN";
	}
}

const char* DX8Wrapper::Get_DX8_Blend_Op_Name(unsigned value)
{
	switch (value) {
	case D3DBLENDOP_ADD			: return "D3DBLENDOP_ADD";
	case D3DBLENDOP_SUBTRACT	: return "D3DBLENDOP_SUBTRACT";
	case D3DBLENDOP_REVSUBTRACT: return "D3DBLENDOP_REVSUBTRACT";
	case D3DBLENDOP_MIN			: return "D3DBLENDOP_MIN";
	case D3DBLENDOP_MAX			: return "D3DBLENDOP_MAX";
	default							: return "UNKNOWN";
	}
}


//============================================================================
// DX8Wrapper::getBackBufferFormat
//============================================================================

WW3DFormat	DX8Wrapper::getBackBufferFormat()
{
	return D3DFormat_To_WW3DFormat( _PresentParameters.BackBufferFormat );
}
