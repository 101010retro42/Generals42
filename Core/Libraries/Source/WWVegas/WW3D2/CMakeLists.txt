set(WW3D2_SRC
    aabtree.cpp
    aabtree.h
    #aabtreebuilder.cpp
    #aabtreebuilder.h
    agg_def.cpp
    agg_def.h
    animatedsoundmgr.cpp
    animatedsoundmgr.h
    #animobj.cpp
    #animobj.h
    #assetmgr.cpp
    #assetmgr.h
    assetstatus.cpp
    assetstatus.h
    bitmaphandler.cpp
    bitmaphandler.h
    bmp2d.cpp
    bmp2d.h
    #boxrobj.cpp
    #boxrobj.h
    bwrender.cpp
    bwrender.h
    #camera.cpp
    #camera.h
    #classid.h # unused
    collect.cpp
    collect.h
    colorspace.h
    coltest.cpp
    coltest.h
    coltype.h
    composite.cpp
    composite.h
    #dazzle.cpp
    #dazzle.h
    #ddsfile.cpp
    #ddsfile.h
    #decalmsh.cpp
    #decalmsh.h
    decalsys.cpp
    decalsys.h
    distlod.cpp
    distlod.h
    dllist.h
    dx8caps.cpp
    dx8caps.h
    dx8fvf.cpp
    dx8fvf.h
    dx8indexbuffer.cpp
    dx8indexbuffer.h
    dx8list.h
    dx8polygonrenderer.cpp
    dx8polygonrenderer.h
    dx8renderer.cpp
    dx8renderer.h
    dx8rendererdebugger.cpp
    dx8rendererdebugger.h
    dx8texman.cpp
    dx8texman.h
    dx8vertexbuffer.cpp
    dx8vertexbuffer.h
    dx8webbrowser.cpp
    dx8webbrowser.h
    dx8wrapper.cpp
    dx8wrapper.h
    dynamesh.cpp
    dynamesh.h
    font3d.cpp
    font3d.h
    formconv.cpp
    formconv.h
    # GeneralsX @build fbraz 10/02/2026 BenderAI - FramGrab uses Windows-only VFW/AVI APIs (Phase 3 out-of-scope)
    #FramGrab.cpp
    #framgrab.h
    hanim.cpp
    hanim.h
    #hanimmgr.cpp
    #hanimmgr.h
    hcanim.cpp
    hcanim.h
    #hlod.cpp
    #hlod.h
    hmdldef.cpp
    hmdldef.h
    #hmorphanim.cpp
    #hmorphanim.h
    #hrawanim.cpp
    #hrawanim.h
    htree.cpp
    htree.h
    #htreemgr.cpp
    #htreemgr.h
    intersec.cpp
    intersec.h
    intersec.inl
    inttest.h
    layer.cpp
    layer.h
    #light.cpp
    #light.h
    #lightenvironment.cpp
    #lightenvironment.h
    line3d.cpp
    line3d.h
    #linegrp.cpp
    #linegrp.h
    #mapper.cpp
    #mapper.h
    matinfo.cpp
    matinfo.h
    matpass.cpp
    matpass.h
    #matrixmapper.cpp
    #matrixmapper.h
    #mesh.cpp
    #mesh.h
    #meshbuild.cpp
    #meshbuild.h
    meshdam.cpp
    meshdam.h
    #meshgeometry.cpp
    #meshgeometry.h
    #meshmatdesc.cpp
    #meshmatdesc.h
    #meshmdl.cpp
    #meshmdl.h
    #meshmdlio.cpp
    metalmap.cpp
    metalmap.h
    missingtexture.cpp
    missingtexture.h
    #motchan.cpp
    #motchan.h
    #nullrobj.cpp
    #nullrobj.h
    #part_buf.cpp
    #part_buf.h
    #part_emt.cpp
    #part_emt.h
    #part_ldr.cpp
    #part_ldr.h
    pivot.cpp
    pivot.h
    pointgr.cpp
    pointgr.h
    polyinfo.cpp
    polyinfo.h
    predlod.cpp
    predlod.h
    prim_anim.cpp
    prim_anim.h
    projector.cpp
    projector.h
    proto.cpp
    proto.h
    proxy.h
    rddesc.h
    #render2d.cpp
    #render2d.h
    render2dsentence.cpp
    render2dsentence.h
    renderobjectrecycler.cpp
    renderobjectrecycler.h
    rendobj.cpp
    rendobj.h
    #rinfo.cpp
    #rinfo.h
    ringobj.cpp
    ringobj.h
    robjlist.h
    #scene.cpp
    #scene.h
    segline.cpp
    segline.h
    seglinerenderer.cpp
    seglinerenderer.h
    #shader.cpp
    #shader.h
    shattersystem.cpp
    shattersystem.h
    shdlib.h
    snappts.cpp
    snapPts.h
    sortingrenderer.cpp
    sortingrenderer.h
    soundlibrarybridge.h
    soundrobj.cpp
    soundrobj.h
    sphereobj.cpp
    sphereobj.h
    static_sort_list.cpp
    static_sort_list.h
    statistics.cpp
    statistics.h
    streak.cpp
    streak.h
    streakRender.cpp
    streakRender.h
    stripoptimizer.cpp
    stripoptimizer.h
    surfaceclass.cpp
    surfaceclass.h
    texproject.cpp
    texproject.h
    #textdraw.cpp # unused
    textdraw.h
    texture.cpp
    texture.h
    texturefilter.cpp
    texturefilter.h
    textureloader.cpp
    textureloader.h
    texturethumbnail.cpp
    texturethumbnail.h
    #vertmaterial.cpp
    #vertmaterial.h
    visrasterizer.cpp
    visrasterizer.h
    w3d_dep.cpp
    w3d_dep.h
    #w3d_file.h
    w3d_obsolete.h
    w3d_util.cpp
    w3d_util.h
    w3derr.h
    w3dexclusionlist.cpp
    w3dexclusionlist.h
    ww3d.cpp
    ww3d.h
    ww3dformat.cpp
    ww3dformat.h
    ww3dids.h
    ww3dtrig.h
    # Retro42 RHI (renderer abstraction). Vulkan-only since the
    # D3D8/DXVK and GLES3 backends were retired at feature parity.
    rhi/rhi.h
    rhi/rhi_internal.h
    rhi/rhi.cpp
    # Fixed-function desc -> shader mapping (shared by the Vulkan backend and the golden test).
    # Guarded by the golden test (scripts/tests/ffshader_golden.sh).
    rhi/common/ffshader_gen.h
    rhi/common/ffshader_gen.cpp
    # Retro42 RHI native Vulkan backend. Body guarded by SAGE_HAS_VULKAN, so this
    # compiles to an empty TU (and links nothing extra) unless SAGE_USE_VULKAN=ON. See below.
    rhi/vulkan/rhi_vulkan.cpp
)

add_library(corei_ww3d2 INTERFACE)

target_sources(corei_ww3d2 INTERFACE ${WW3D2_SRC})

# GeneralsX @build fbraz 11/02/2026 BenderAI - Enable FreeType text rendering on Linux/macOS
target_compile_definitions(corei_ww3d2 INTERFACE
    $<$<PLATFORM_ID:Linux,Darwin>:SAGE_USE_FREETYPE>
)

target_include_directories(corei_ww3d2 INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}"
)

if (MSVC AND NOT IS_VS6_BUILD)
    target_link_libraries(corei_ww3d2 INTERFACE
        comsuppw
    )
endif()

# GeneralsX @build fbraz 11/02/2026 BenderAI - FreeType2 for Unix text rendering (Linux + macOS Phase 5)
if(UNIX)
    find_package(Freetype REQUIRED)
    # GeneralsX @build felipebraz 20/06/2025 fontconfig needed on macOS too (render2dsentence.cpp uses Locate_Font_FontConfig)
    find_package(Fontconfig REQUIRED)
    # GeneralsX @build felipebraz 24/02/2026 fontconfig static lib (vcpkg) links iconv; must be explicit on macOS
    find_package(Iconv REQUIRED)
    # Retro42 @build fontconfig static lib (vcpkg) links expat; must be explicit on Unix
    find_package(expat REQUIRED)
endif()

# Retro42 @feature 09/08/2026 libpng: screenshots are written as PNG (BMP at 2880x1920 is ~16MB
# a shot). Already an indirect dependency via freetype; linked explicitly because we call it.
# Retro42 16/08/2026 The Windows SDL3/Vulkan build takes the same RHI PNG screenshot path (the
# GDI/BMP one read a D3D8 front buffer that no longer exists), so it needs libpng too (vcpkg).
if(UNIX OR (WIN32 AND SAGE_USE_SDL3))
    find_package(PNG REQUIRED)
endif()

target_link_libraries(corei_ww3d2 INTERFACE
    core_browserengine
    core_wwlib
    core_wwmath
    $<$<PLATFORM_ID:Linux>:PNG::PNG>
    $<$<PLATFORM_ID:Darwin>:PNG::PNG>
    $<$<AND:$<PLATFORM_ID:Windows>,$<BOOL:${SAGE_USE_SDL3}>>:PNG::PNG>
    $<$<PLATFORM_ID:Linux>:Freetype::Freetype>
    $<$<PLATFORM_ID:Darwin>:Freetype::Freetype>
    $<$<PLATFORM_ID:Linux>:Fontconfig::Fontconfig>
    $<$<PLATFORM_ID:Darwin>:Fontconfig::Fontconfig>
    $<$<PLATFORM_ID:Linux>:expat::expat>
    $<$<PLATFORM_ID:Darwin>:expat::expat>
    $<$<PLATFORM_ID:Darwin>:Iconv::Iconv>
)

if(UNIX OR (WIN32 AND SAGE_USE_SDL3))
    target_compile_definitions(corei_ww3d2 INTERFACE SAGE_HAS_LIBPNG)
endif()

# Retro42 — native Vulkan backend (rhi/vulkan/rhi_vulkan.cpp). Its SAGE_HAS_VULKAN define +
# Vulkan::Vulkan link come globally from core_config (cmake/config-build.cmake, gated on SAGE_USE_VULKAN)
# so the SDL surface thunks in Main/SDL3Main.cpp get them too. When OFF the backend is an empty TU.
# Build-time SPIR-V: the checked-in artifacts under
# rhi/shaders/spv/ are embedded as uint32_t arrays at configure time. No shader toolchain is
# needed to build the game; tools/compile_shaders.sh regenerates the artifacts after GLSL edits.
# Unconditional (not gated on SAGE_USE_VULKAN): dx8wrapper.cpp includes the header on every platform.
include(${CMAKE_SOURCE_DIR}/cmake/embed_spv.cmake)
embed_spv(${CMAKE_CURRENT_SOURCE_DIR}/rhi/shaders/spv
          ${CMAKE_CURRENT_BINARY_DIR}/spv_embed/rhi_spv_embedded.h)
target_include_directories(corei_ww3d2 INTERFACE ${CMAKE_CURRENT_BINARY_DIR}/spv_embed)

# (The shaderc runtime-compile dependency — find_library on libshaderc_shared with a hardcoded
# Fedora fallback path, the vendored headers under rhi/vulkan/shaderc/, and SAGE_HAS_SHADERC —
# was removed when shaders moved to precompiled SPIR-V: every shader is embedded at build time.
# The developer-side compiler headers live on in tools/include/ for tools/glsl2spv.c.)
