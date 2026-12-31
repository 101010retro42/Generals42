#!/bin/bash
# GeneralsX @build BenderAI 24/02/2026 Deploy macOS build to runtime directory
# Copies Generals42ZH binary and required dylibs to ~/Generals42/GeneralsZH (legacy fallback: ~/Generals42/GeneralsMD)

set -e

# GeneralsX @bugfix BenderAI 09/03/2026 Resolve repository root correctly from scripts/build/macos.
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "${SCRIPT_DIR}/../../.." && pwd)"
BUILD_DIR="${PROJECT_ROOT}/build/macos-vulkan"
SDL3_LIB_DIR="${BUILD_DIR}/_deps/sdl3-build"
SDL3_IMAGE_LIB_DIR="${BUILD_DIR}/_deps/sdl3_image-build"
FONTCONFIG_ETC_DIR="${BUILD_DIR}/vcpkg_installed/arm64-osx/etc/fonts"
GAMESPY_LIB="${BUILD_DIR}/libgamespy.dylib"
# GeneralsX @bugfix BenderAI 01/04/2026 Align deploy runtime selection with launcher logic by preferring the directory that contains .big assets.
# Retro42: the game folder; an existing ~/GeneralsX (the earlier name) keeps being used.
GAME_ROOT="${HOME}/Generals42"
if [[ ! -d "${GAME_ROOT}" && -d "${HOME}/GeneralsX" ]]; then GAME_ROOT="${HOME}/GeneralsX"; fi
PREFERRED_RUNTIME_DIR="${GAME_ROOT}/GeneralsZH"
LEGACY_RUNTIME_DIR="${GAME_ROOT}/GeneralsMD"
RUNTIME_DIR="${PREFERRED_RUNTIME_DIR}"

if [[ -d "${PREFERRED_RUNTIME_DIR}" && -n "$(compgen -G "${PREFERRED_RUNTIME_DIR}/*.big" 2>/dev/null)" ]]; then
    RUNTIME_DIR="${PREFERRED_RUNTIME_DIR}"
    echo "INFO: Detected Zero Hour assets in ${PREFERRED_RUNTIME_DIR}; deploying there"
elif [[ -d "${LEGACY_RUNTIME_DIR}" && -n "$(compgen -G "${LEGACY_RUNTIME_DIR}/*.big" 2>/dev/null)" ]]; then
    RUNTIME_DIR="${LEGACY_RUNTIME_DIR}"
    echo "INFO: Detected Zero Hour assets in legacy runtime ${LEGACY_RUNTIME_DIR}; deploying there"
elif [[ -d "${PREFERRED_RUNTIME_DIR}" ]]; then
    RUNTIME_DIR="${PREFERRED_RUNTIME_DIR}"
elif [[ -d "${LEGACY_RUNTIME_DIR}" ]]; then
    RUNTIME_DIR="${LEGACY_RUNTIME_DIR}"
    echo "INFO: No .big assets found; using existing legacy runtime ${LEGACY_RUNTIME_DIR}"
fi

# Locate the installed Vulkan SDK (tries ~/VulkanSDK/ by convention)
VULKAN_SDK_ROOT=""
for sdk_candidate in "${HOME}/VulkanSDK"/*/macOS; do
    if [[ -f "${sdk_candidate}/lib/libvulkan.dylib" ]]; then
        VULKAN_SDK_ROOT="${sdk_candidate}"
    fi
done
BINARY_SRC="${BUILD_DIR}/GeneralsMD/Generals42ZH"

echo "Deploying Generals42ZH (macOS) to ${RUNTIME_DIR}"

if [[ ! -f "${BINARY_SRC}" ]]; then
    echo "ERROR: Binary not found at ${BINARY_SRC}"
    echo "Build first: cmake --build build/macos-vulkan --target z_generals"
    exit 1
fi
if [[ ! -s "${BINARY_SRC}" ]]; then
    echo "ERROR: Binary at ${BINARY_SRC} is empty - build may have failed"
    exit 1
fi

mkdir -p "${RUNTIME_DIR}"

echo "  Copying Generals42ZH..."
cp -v "${BINARY_SRC}" "${RUNTIME_DIR}/Generals42ZH"
chmod +x "${RUNTIME_DIR}/Generals42ZH"

echo "  Copying SDL3 libraries..."
cp -v "${SDL3_LIB_DIR}"/libSDL3.0.dylib "${RUNTIME_DIR}/"
ln -sf libSDL3.0.dylib "${RUNTIME_DIR}/libSDL3.dylib" 2>/dev/null || true
cp -v "${SDL3_IMAGE_LIB_DIR}"/libSDL3_image.0.4.0.dylib "${RUNTIME_DIR}/"
ln -sf libSDL3_image.0.4.0.dylib "${RUNTIME_DIR}/libSDL3_image.0.dylib" 2>/dev/null || true
ln -sf libSDL3_image.0.4.0.dylib "${RUNTIME_DIR}/libSDL3_image.dylib" 2>/dev/null || true

echo "  Copying GameSpy library..."
cp -v "${GAMESPY_LIB}" "${RUNTIME_DIR}/"

echo "  Deploying Vulkan + MoltenVK libraries..."
if [[ -n "${VULKAN_SDK_ROOT}" ]]; then
    cp -v "${VULKAN_SDK_ROOT}/lib/libvulkan.dylib" "${RUNTIME_DIR}/"
    cp -v "${VULKAN_SDK_ROOT}/lib/libvulkan.1.dylib" "${RUNTIME_DIR}/" 2>/dev/null || true
    # Copy MoltenVK ICD driver (provides vkGetInstanceProcAddr via libvulkan.dylib)
    cp -v "${VULKAN_SDK_ROOT}/lib/libMoltenVK.dylib" "${RUNTIME_DIR}/"
    # Write MoltenVK ICD manifest (Vulkan loader needs VK_ICD_FILENAMES to point here)
    cat > "${RUNTIME_DIR}/MoltenVK_icd.json" <<'EOF'
{
    "file_format_version": "1.0.0",
    "ICD": {
        "library_path": "./libMoltenVK.dylib",
        "api_version": "1.4.0",
        "is_portability_driver": true
    }
}
EOF
    echo "  Vulkan SDK libs deployed from: ${VULKAN_SDK_ROOT}"
else
    echo "WARNING: Vulkan SDK not found at ~/VulkanSDK/*/macOS."
    echo "  Install the Vulkan SDK from https://vulkan.lunarg.com/"
fi

# Write wrapper run script that sets DYLD_LIBRARY_PATH at launch time

# SagePatch (optional, gated by RTS_BUILD_OPTION_SAGE_PATCH at configure time).
# When the dylib exists, deploy it. The engine auto-creates SagePatch.ini with
# defaults in the user data directory on first run.
SAGE_PATCH_LIB="${BUILD_DIR}/Patches/SagePatch/libsage_patch.dylib"
if [[ -f "${SAGE_PATCH_LIB}" ]]; then
    echo "  Deploying SagePatch (libsage_patch.dylib)..."
    cp -v "${SAGE_PATCH_LIB}" "${RUNTIME_DIR}/"
fi

# GeneralsX @build BenderAI 08/06/2026 Deploy ExtrasMenu.wnd so the engine can
# load it via TheFileSystem (local files override BIG archives).
EXTRAS_WND_SRC="${PROJECT_ROOT}/GeneralsZH/Data/Window/Menus/ExtrasMenu.wnd"
if [[ -f "${EXTRAS_WND_SRC}" ]]; then
    mkdir -p "${RUNTIME_DIR}/Window/Menus"
    cp -v "${EXTRAS_WND_SRC}" "${RUNTIME_DIR}/Window/Menus/ExtrasMenu.wnd"
fi

# Retro42: deploy the Data/INI overlay (loose files override BIG archives), e.g. the
# assetpatch cameo-hd MappedImages override. See tools/assetpatch/README.md.
# Retro42 15/08/2026: make sure Data is ours before we write overlays into it. See the reasoning in
# scripts/build/lib/localize-data.sh.
# shellcheck source=../lib/localize-data.sh
source "${SCRIPT_DIR}/../lib/localize-data.sh"
DATA_IS_LOCAL=0
if ensure_writable_data "${RUNTIME_DIR}"; then
    DATA_IS_LOCAL=1
fi

DATA_INI_SRC="${PROJECT_ROOT}/GeneralsZH/Data/INI"
if [[ -d "${DATA_INI_SRC}" && "${DATA_IS_LOCAL}" -eq 1 ]]; then
    mkdir -p "${RUNTIME_DIR}/Data"
    cp -av "${DATA_INI_SRC}" "${RUNTIME_DIR}/Data/"
fi

# Retro42 15/08/2026: generate the HD-cameo overlay from the player's OWN archives. Mirrors
# deploy-linux-zh.sh -- see the reasoning there. Non-fatal on purpose. Untested on macOS: nobody
# here has run a macOS deploy, so treat a failure as this step needing a look, not the game.
APPLY_PY="${PROJECT_ROOT}/tools/assetpatch/apply.py"
if [[ -f "${APPLY_PY}" && "${DATA_IS_LOCAL}" -eq 1 ]]; then
    echo "  Generating the HD-cameo overlay from your archives..."
    if ! python3 "${APPLY_PY}" --gamedir "${RUNTIME_DIR}"; then
        echo "  NOTE: HD cameos not generated -- no .big archives found in ${RUNTIME_DIR} yet."
        echo "        The game runs fine with retail cameos. To enable them later:"
        echo "          tools/assetpatch/apply.py --gamedir ${RUNTIME_DIR}"
    fi
fi

# GeneralsX @bugfix Copilot 24/03/2026 Deploy Fontconfig config into runtime dir so FreeType/Fontconfig can resolve fonts on macOS.
# GeneralsX @bugfix BenderAI 24/03/2026 Guard Fontconfig conf.d copy so missing directory does not abort deploy under set -e.
echo "  Deploying Fontconfig config..."
if [[ -f "${FONTCONFIG_ETC_DIR}/fonts.conf" ]]; then
    mkdir -p "${RUNTIME_DIR}/fontconfig"
    cp -v "${FONTCONFIG_ETC_DIR}/fonts.conf" "${RUNTIME_DIR}/fontconfig/fonts.conf"
    rm -rf "${RUNTIME_DIR}/fontconfig/conf.d"
    if [[ -d "${FONTCONFIG_ETC_DIR}/conf.d" ]]; then
        cp -R "${FONTCONFIG_ETC_DIR}/conf.d" "${RUNTIME_DIR}/fontconfig/conf.d"
    else
        echo "WARNING: Fontconfig conf.d directory not found at ${FONTCONFIG_ETC_DIR}/conf.d."
        echo "  Runtime may fail to resolve some fonts if per-font configs are missing."
    fi
else
    echo "WARNING: Fontconfig config not found at ${FONTCONFIG_ETC_DIR}."
    echo "  Runtime may fail to resolve fonts in Save/Load/Replay menus."
fi

echo "  Writing run.sh wrapper..."
cat > "${RUNTIME_DIR}/run.sh" << WRAPPER
#!/bin/bash
# GeneralsX @build BenderAI 24/02/2026 - macOS wrapper for runtime directory
SCRIPT_DIR="\$(cd "\$(dirname "\$0")" && pwd)"

# SDL3 and gamespy dylibs are in same dir; Vulkan/MoltenVK stays in SDK
export DYLD_LIBRARY_PATH="\${SCRIPT_DIR}:\${DYLD_LIBRARY_PATH:-}"

# SagePatch (optional QoL features). Loaded via DYLD_INSERT_LIBRARIES so it
# can interpose SDL3 functions for hot-keys (F11 screenshot, Scroll Lock cursor
# lock, Ctrl+PageUp/PageDown brightness, Ctrl+1..5 window snap).
if [[ -f "\${SCRIPT_DIR}/libsage_patch.dylib" && "\${SAGE_PATCH_DISABLED:-0}" != "1" ]]; then
    if [[ -n "\${DYLD_INSERT_LIBRARIES:-}" ]]; then
        export DYLD_INSERT_LIBRARIES="\${SCRIPT_DIR}/libsage_patch.dylib:\${DYLD_INSERT_LIBRARIES}"
    else
        export DYLD_INSERT_LIBRARIES="\${SCRIPT_DIR}/libsage_patch.dylib"
    fi
fi

# MoltenVK ICD manifest — deployed alongside the binary by deploy-macos-zh.sh
if [[ -f "\${SCRIPT_DIR}/MoltenVK_icd.json" ]]; then
    export VK_ICD_FILENAMES="\${SCRIPT_DIR}/MoltenVK_icd.json"
    # GeneralsX @bugfix fbraz3 20/03/2026 Vulkan Loader 1.3.236+ uses VK_DRIVER_FILES; keep VK_ICD_FILENAMES for older loaders
    export VK_DRIVER_FILES="\${SCRIPT_DIR}/MoltenVK_icd.json"
fi

# GeneralsX @bugfix Copilot 24/03/2026 Set bundled Fontconfig config path to avoid "Cannot load default config file: (null)" on macOS.
if [[ -f "\${SCRIPT_DIR}/fontconfig/fonts.conf" ]]; then
    export FONTCONFIG_FILE="\${SCRIPT_DIR}/fontconfig/fonts.conf"
    export FONTCONFIG_PATH="\${SCRIPT_DIR}/fontconfig"
fi

# GeneralsX @bugfix felipebraz 12/07/2026 Default CNC_GENERALS_PATH to ~/GeneralsX/Generals if empty (Issue #205)
if [[ -z "\${CNC_GENERALS_PATH:-}" ]]; then
    export CNC_GENERALS_PATH="\${HOME}/Generals42/Generals"
    if [[ ! -d "\${CNC_GENERALS_PATH}" ]]; then export CNC_GENERALS_PATH="\${HOME}/GeneralsX/Generals"; fi   # the earlier name
fi

# Auto-detect base Generals install path
if [[ -z "\${CNC_GENERALS_INSTALLPATH:-}" && -d "\${SCRIPT_DIR}/../Generals" ]]; then
    export CNC_GENERALS_INSTALLPATH="\${SCRIPT_DIR}/../Generals/"
fi

# The engine resolves Local FS lookups (e.g. INI overrides under
# Data/INI/Default/...) relative to the binary's cwd. Without this cd, anything
# launched via absolute path (Finder, gtimeout, full-path invocation) misses
# every loose INI / asset and only sees what is bundled inside the BIG files.
cd "\${SCRIPT_DIR}"

"./Generals42ZH" "\$@" 2>&1 | grep --line-buffered -v "Unimplemented render state D3DRS_PATCHSEGMENTS" | grep --line-buffered -v "No accelerated colorspace conversion"
exit \${PIPESTATUS[0]}
WRAPPER
chmod +x "${RUNTIME_DIR}/run.sh"

echo ""
echo "Deploy complete"
echo "   Executable: ${RUNTIME_DIR}/Generals42ZH"
echo "   SDL3 libs:  ${RUNTIME_DIR}/libSDL3*.dylib"
echo "   GameSpy:    ${RUNTIME_DIR}/libgamespy.dylib"
echo "   Vulkan:     ${RUNTIME_DIR}/libvulkan.dylib"
echo "   MoltenVK:   ${RUNTIME_DIR}/libMoltenVK.dylib"
echo "   VK ICD:     ${RUNTIME_DIR}/MoltenVK_icd.json"
# GeneralsX @bugfix BenderAI 24/03/2026 Show Fontconfig status only when deployed to avoid misleading summary output.
if [[ -f "${RUNTIME_DIR}/fontconfig/fonts.conf" ]]; then
    echo "   Fontconfig: ${RUNTIME_DIR}/fontconfig/fonts.conf"
else
    echo "   Fontconfig: (not deployed)"
fi
echo "   Wrapper:    ${RUNTIME_DIR}/run.sh"
echo ""
echo "Run with:"
echo "  ${PROJECT_ROOT}/scripts/build/macos/run-macos-zh.sh -win"
echo "  or: cd ~/Generals42/GeneralsZH && ./run.sh -win"
