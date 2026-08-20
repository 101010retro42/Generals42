set(GAMEENGINEDEVICE_SRC
#    Include/MilesAudioDevice/MilesAudioManager.h
#    Include/VideoDevice/Bink/BinkVideoPlayer.h
#    Include/W3DDevice/Common/W3DRadar.h
#    Include/W3DDevice/GameClient/BaseHeightMap.h
#    Include/W3DDevice/GameClient/camerashakesystem.h
#    Include/W3DDevice/GameClient/FlatHeightMap.h
#    Include/W3DDevice/GameClient/HeightMap.h
#    Include/W3DDevice/GameClient/Module/W3DDebrisDraw.h
#    Include/W3DDevice/GameClient/Module/W3DDefaultDraw.h
#    Include/W3DDevice/GameClient/Module/W3DDependencyModelDraw.h
#    Include/W3DDevice/GameClient/Module/W3DLaserDraw.h
#    Include/W3DDevice/GameClient/Module/W3DModelDraw.h
#    Include/W3DDevice/GameClient/Module/W3DOverlordAircraftDraw.h
#    Include/W3DDevice/GameClient/Module/W3DOverlordTankDraw.h
#    Include/W3DDevice/GameClient/Module/W3DOverlordTruckDraw.h
#    Include/W3DDevice/GameClient/Module/W3DPoliceCarDraw.h
#    Include/W3DDevice/GameClient/Module/W3DProjectileStreamDraw.h
#    Include/W3DDevice/GameClient/Module/W3DPropDraw.h
#    Include/W3DDevice/GameClient/Module/W3DRopeDraw.h
#    Include/W3DDevice/GameClient/Module/W3DScienceModelDraw.h
#    Include/W3DDevice/GameClient/Module/W3DSupplyDraw.h
#    Include/W3DDevice/GameClient/Module/W3DTankDraw.h
#    Include/W3DDevice/GameClient/Module/W3DTankTruckDraw.h
#    Include/W3DDevice/GameClient/Module/W3DTracerDraw.h
#    Include/W3DDevice/GameClient/Module/W3DTreeDraw.h
#    Include/W3DDevice/GameClient/Module/W3DTruckDraw.h
#    Include/W3DDevice/GameClient/TerrainTex.h
#    Include/W3DDevice/GameClient/TileData.h
    Include/W3DDevice/GameClient/W3DAssetManager.h
    Include/W3DDevice/GameClient/W3DBridgeBuffer.h
    Include/W3DDevice/GameClient/W3DDebugDisplay.h
    Include/W3DDevice/GameClient/W3DDisplayString.h
    Include/W3DDevice/GameClient/W3DScene.h
    Include/W3DDevice/GameClient/W3DDynamicLight.h
#    Include/W3DDevice/GameClient/W3DGadget.h
    Include/W3DDevice/GameClient/W3DGameClient.h
#    Include/W3DDevice/GameClient/W3DMouse.h
    Include/W3DDevice/GameClient/W3DPoly.h
#    Include/W3DDevice/GameClient/W3DPropBuffer.h
    Include/W3DDevice/GameClient/W3DRoadBuffer.h
#    Include/W3DDevice/GameClient/W3DShaderManager.h
#    Include/W3DDevice/GameClient/W3DSmudge.h
#    Include/W3DDevice/GameClient/W3DSnow.h
#    Include/W3DDevice/GameClient/W3DTerrainBackground.h
#    Include/W3DDevice/GameClient/W3DTerrainTracks.h
#    Include/W3DDevice/GameClient/W3DTerrainVisual.h
#    Include/W3DDevice/GameClient/W3DTreeBuffer.h
#    Include/W3DDevice/GameClient/W3DVideoBuffer.h
#    Include/W3DDevice/GameClient/W3DView.h
#    Include/W3DDevice/GameClient/W3DWater.h
#    Include/W3DDevice/GameClient/W3DWaterTracks.h
#    Include/W3DDevice/GameClient/WorldHeightMap.h
#    Include/Win32Device/Common/Win32BIGFile.h
#    Include/Win32Device/Common/Win32BIGFileSystem.h
    Include/Win32Device/Common/Win32GameEngine.h
#    Include/Win32Device/Common/Win32LocalFile.h
#    Include/Win32Device/Common/Win32LocalFileSystem.h
#    Source/MilesAudioDevice/MilesAudioManager.cpp
#    Source/VideoDevice/Bink/BinkVideoPlayer.cpp
#    Source/W3DDevice/Common/System/W3DRadar.cpp
    Source/W3DDevice/Common/Thing/W3DModuleFactory.cpp
#    Source/W3DDevice/GameClient/BaseHeightMap.cpp
#    Source/W3DDevice/GameClient/camerashakesystem.cpp
#    Source/W3DDevice/GameClient/Drawable/Draw/W3DDebrisDraw.cpp
#    Source/W3DDevice/GameClient/Drawable/Draw/W3DDefaultDraw.cpp
#    Source/W3DDevice/GameClient/Drawable/Draw/W3DDependencyModelDraw.cpp
#    Source/W3DDevice/GameClient/Drawable/Draw/W3DLaserDraw.cpp
#    Source/W3DDevice/GameClient/Drawable/Draw/W3DModelDraw.cpp
#    Source/W3DDevice/GameClient/Drawable/Draw/W3DOverlordAircraftDraw.cpp
#    Source/W3DDevice/GameClient/Drawable/Draw/W3DOverlordTankDraw.cpp
#    Source/W3DDevice/GameClient/Drawable/Draw/W3DOverlordTruckDraw.cpp
#    Source/W3DDevice/GameClient/Drawable/Draw/W3DPoliceCarDraw.cpp
#    Source/W3DDevice/GameClient/Drawable/Draw/W3DProjectileStreamDraw.cpp
#    Source/W3DDevice/GameClient/Drawable/Draw/W3DPropDraw.cpp
#    Source/W3DDevice/GameClient/Drawable/Draw/W3DRopeDraw.cpp
#    Source/W3DDevice/GameClient/Drawable/Draw/W3DScienceModelDraw.cpp
#    Source/W3DDevice/GameClient/Drawable/Draw/W3DSupplyDraw.cpp
#    Source/W3DDevice/GameClient/Drawable/Draw/W3DTankDraw.cpp
#    Source/W3DDevice/GameClient/Drawable/Draw/W3DTankTruckDraw.cpp
#    Source/W3DDevice/GameClient/Drawable/Draw/W3DTracerDraw.cpp
#    Source/W3DDevice/GameClient/Drawable/Draw/W3DTreeDraw.cpp
#    Source/W3DDevice/GameClient/Drawable/Draw/W3DTruckDraw.cpp
#    Source/W3DDevice/GameClient/FlatHeightMap.cpp
#    Source/W3DDevice/GameClient/GUI/Gadget/W3DCheckBox.cpp
#    Source/W3DDevice/GameClient/GUI/Gadget/W3DComboBox.cpp
#    Source/W3DDevice/GameClient/GUI/Gadget/W3DHorizontalSlider.cpp
#    Source/W3DDevice/GameClient/GUI/Gadget/W3DListBox.cpp
#    Source/W3DDevice/GameClient/GUI/Gadget/W3DProgressBar.cpp
#    Source/W3DDevice/GameClient/GUI/Gadget/W3DPushButton.cpp
#    Source/W3DDevice/GameClient/GUI/Gadget/W3DRadioButton.cpp
#    Source/W3DDevice/GameClient/GUI/Gadget/W3DStaticText.cpp
#    Source/W3DDevice/GameClient/GUI/Gadget/W3DTabControl.cpp
#    Source/W3DDevice/GameClient/GUI/Gadget/W3DTextEntry.cpp
#    Source/W3DDevice/GameClient/GUI/Gadget/W3DVerticalSlider.cpp
#    Source/W3DDevice/GameClient/GUI/GUICallbacks/W3DControlBar.cpp
    Source/W3DDevice/GameClient/GUI/GUICallbacks/W3DMainMenu.cpp
    Source/W3DDevice/GameClient/GUI/W3DGameFont.cpp
#    Source/W3DDevice/GameClient/HeightMap.cpp
#    Source/W3DDevice/GameClient/TerrainTex.cpp
#    Source/W3DDevice/GameClient/TileData.cpp
    Source/W3DDevice/GameClient/W3DAssetManager.cpp
    Source/W3DDevice/GameClient/W3DBibBuffer.cpp
    Source/W3DDevice/GameClient/W3DBridgeBuffer.cpp
    Source/W3DDevice/GameClient/W3DScene.cpp
    Source/W3DDevice/GameClient/W3DFileSystem.cpp
    Source/W3DDevice/GameClient/W3DGameClient.cpp
#    Source/W3DDevice/GameClient/W3DMouse.cpp
#    Source/W3DDevice/GameClient/W3DParticleSys.cpp
    Source/W3DDevice/GameClient/W3DPoly.cpp
#    Source/W3DDevice/GameClient/W3DPropBuffer.cpp
    Source/W3DDevice/GameClient/W3DRoadBuffer.cpp
#    Source/W3DDevice/GameClient/W3DShaderManager.cpp
#    Source/W3DDevice/GameClient/W3DSmudge.cpp
#    Source/W3DDevice/GameClient/W3DSnow.cpp
    Source/W3DDevice/GameClient/W3DStatusCircle.cpp
#    Source/W3DDevice/GameClient/W3DTerrainBackground.cpp
#    Source/W3DDevice/GameClient/W3DTerrainTracks.cpp
#    Source/W3DDevice/GameClient/W3DTerrainVisual.cpp
#    Source/W3DDevice/GameClient/W3DTreeBuffer.cpp
#    Source/W3DDevice/GameClient/W3DVideoBuffer.cpp
#    Source/W3DDevice/GameClient/W3DView.cpp
    Source/W3DDevice/GameClient/W3dWaypointBuffer.cpp
    Source/W3DDevice/GameClient/W3DWebBrowser.cpp
#    Source/W3DDevice/GameClient/Water/W3DWater.cpp
#    Source/W3DDevice/GameClient/Water/W3DWaterTracks.cpp
#    Source/W3DDevice/GameClient/WorldHeightMap.cpp
    Source/W3DDevice/GameLogic/W3DGhostObject.cpp
    Source/W3DDevice/GameLogic/W3DTerrainLogic.cpp
)

# GeneralsX @TheSuperHackers @build BenderAI 11/02/2026 Separate Windows and Linux platform-specific files
# Retro42 16/08/2026 The Win32Device layer is the RETAIL Windows path (D3D8, Miles, DirectInput).
# The Windows SDL3/Vulkan build (SAGE_USE_SDL3) uses the shared SDL3 layer from Core instead.
if(WIN32 AND NOT SAGE_USE_SDL3)
    # Windows-specific files (DirectX 8, Miles Sound, Win32 API)
    list(APPEND GAMEENGINEDEVICE_SRC
#        Source/Win32Device/Common/Win32BIGFile.cpp
#        Source/Win32Device/Common/Win32BIGFileSystem.cpp
        Source/Win32Device/Common/Win32GameEngine.cpp
#        Source/Win32Device/Common/Win32LocalFile.cpp
#        Source/Win32Device/Common/Win32LocalFileSystem.cpp
        Source/Win32Device/Common/Win32OSDisplay.cpp
        Source/Win32Device/GameClient/Win32DIKeyboard.cpp
#        Source/Win32Device/GameClient/Win32DIMouse.cpp
        Source/Win32Device/GameClient/Win32Mouse.cpp
    )
else()
    # Linux-specific files (SDL3, OpenAL+FFmpeg audio)
    # Retro42 @build 13/08/2026 The SDL3 platform layer (engine, mouse, keyboard) now lives in
    # Core/GameEngineDevice and is provided by corei_gameenginedevice_private — shared by both games.
    list(APPEND GAMEENGINEDEVICE_SRC
        Source/VideoDevice/BinkVideoPlayerStub.cpp
    )

    # Retro42 @feature 13/08/2026 The audio backend sources live in Core/GameEngineDevice
    # and are provided by corei_gameenginedevice_private when SAGE_USE_SDL3MIXER is enabled.
endif()

add_library(z_gameenginedevice STATIC)

target_sources(z_gameenginedevice PRIVATE ${GAMEENGINEDEVICE_SRC})

target_include_directories(z_gameenginedevice PUBLIC
    Include
)

target_precompile_headers(z_gameenginedevice PRIVATE
    [["Utility/CppMacros.h"]] # Must be first, to be removed when abandoning VC6
    [["Common/STLTypedefs.h"]]
    [["Common/SubsystemInterface.h"]]
    [["WWLib/INI.h"]]
    [["WWLib/WWCommon.h"]]
    [["PchCompat.h"]] # TheSuperHackers @build 08/02/2026 Platform-safe windows.h wrapper
)

target_link_libraries(z_gameenginedevice PRIVATE
    corei_gameenginedevice_private
    zi_always
    zi_main
    stb
)

target_link_libraries(z_gameenginedevice PUBLIC
    corei_gameenginedevice_public
    z_gameengine
)

# Linux SDL3 windowing/input (Phase 1)
# GeneralsX @build BenderAI 11/02/2026
if(SAGE_USE_SDL3)
    target_link_libraries(z_gameenginedevice PUBLIC sdl3lib)
endif()
# Retro42 @feature 13/08/2026 SDL3_mixer audio backend
if(SAGE_USE_SDL3MIXER)
    if(NOT TARGET SDL3_mixer::SDL3_mixer)
        message(FATAL_ERROR "SAGE_USE_SDL3MIXER is ON but SDL3_mixer::SDL3_mixer was not found. Include cmake/sdl3mixer.cmake first.")
    endif()
    target_link_libraries(z_gameenginedevice PUBLIC SDL3_mixer::SDL3_mixer)
endif()


# CURL::libcurl is now propagated transitively via corei_gameengine_public (Core/GameEngine/CMakeLists.txt).