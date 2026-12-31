#!/bin/bash
# GeneralsX @build BenderAI 24/02/2026 Launch script for macOS (MoltenVK + SDL3)

set -e

# GeneralsX @bugfix BenderAI 09/03/2026 Resolve repository root correctly from scripts/build/macos.
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "${SCRIPT_DIR}/../../.." && pwd)"
BUILD_DIR="${PROJECT_ROOT}/build/macos-vulkan"
# GeneralsX @feature BenderAI 01/04/2026 Prefer GeneralsZH for user-facing Zero Hour runtime path with GeneralsMD fallback.
# Retro42: the game folder; an existing ~/GeneralsX (the earlier name) keeps being used.
GAME_ROOT="${HOME}/Generals42"
if [[ ! -d "${GAME_ROOT}" && -d "${HOME}/GeneralsX" ]]; then GAME_ROOT="${HOME}/GeneralsX"; fi
PREFERRED_GAME_DIR="${GAME_ROOT}/GeneralsZH"
LEGACY_GAME_DIR="${GAME_ROOT}/GeneralsMD"
GAME_DIR="${PREFERRED_GAME_DIR}"
if [[ -d "${PREFERRED_GAME_DIR}" && -n "$(compgen -G "${PREFERRED_GAME_DIR}/*.big" 2>/dev/null)" ]]; then
    GAME_DIR="${PREFERRED_GAME_DIR}"
elif [[ -d "${LEGACY_GAME_DIR}" && -n "$(compgen -G "${LEGACY_GAME_DIR}/*.big" 2>/dev/null)" ]]; then
    GAME_DIR="${LEGACY_GAME_DIR}"
    echo "INFO: Zero Hour assets detected in legacy path; using ${LEGACY_GAME_DIR}"
elif [[ -d "${PREFERRED_GAME_DIR}" ]]; then
    GAME_DIR="${PREFERRED_GAME_DIR}"
elif [[ -d "${LEGACY_GAME_DIR}" ]]; then
    GAME_DIR="${LEGACY_GAME_DIR}"
    echo "INFO: Using legacy runtime path ${LEGACY_GAME_DIR}"
fi
GAME_BINARY="${GAME_DIR}/Generals42ZH"
LOG_FILE="${PROJECT_ROOT}/logs/run_zh_macos.log"

if [[ ! -f "${GAME_BINARY}" ]]; then
    echo "ERROR: Game binary not found at ${GAME_BINARY}"
    echo "Run deploy first: ./scripts/build/macos/deploy-macos-zh.sh"
    exit 1
fi

if [[ ! -f "${GAME_DIR}/libSDL3.0.dylib" ]]; then
    echo "ERROR: SDL3 library not found in ${GAME_DIR}"
    echo "Run deploy first: ./scripts/build/macos/deploy-macos-zh.sh"
    exit 1
fi

# Dylibs in game dir + Vulkan SDK for MoltenVK
export DYLD_LIBRARY_PATH="${GAME_DIR}:${DYLD_LIBRARY_PATH:-}"

# MoltenVK ICD so Vulkan loader finds MoltenVK.
# deploy-macos-zh.sh copies MoltenVK_icd.json into the game runtime dir;
# fall back to the Vulkan SDK path if it is not there yet.
MVK_ICD="${GAME_DIR}/MoltenVK_icd.json"
if [[ ! -f "${MVK_ICD}" ]]; then
    # Try the Vulkan SDK installation path (LunarG installer layout)
    for sdk_candidate in "${HOME}/VulkanSDK"/*/macOS; do
        if [[ -f "${sdk_candidate}/share/vulkan/icd.d/MoltenVK_icd.json" ]]; then
            MVK_ICD="${sdk_candidate}/share/vulkan/icd.d/MoltenVK_icd.json"
            break
        fi
    done
fi
if [[ -f "${MVK_ICD}" ]]; then
    export VK_ICD_FILENAMES="${MVK_ICD}"
fi

# Disable validation layers in production runs (remove for debug)
export VK_INSTANCE_LAYERS=""

# GeneralsX @bugfix BenderAI 31/03/2026 Ensure bundled Fontconfig is used when launching via this wrapper.
if [[ -f "${GAME_DIR}/fontconfig/fonts.conf" ]]; then
    export FONTCONFIG_FILE="${GAME_DIR}/fontconfig/fonts.conf"
    export FONTCONFIG_PATH="${GAME_DIR}/fontconfig"
else
    echo "WARNING: ${GAME_DIR}/fontconfig/fonts.conf not found; text rendering may fail."
fi

# GeneralsX @bugfix felipebraz 12/07/2026 Default CNC_GENERALS_PATH to ~/GeneralsX/Generals if empty (Issue #205)
if [[ -z "${CNC_GENERALS_PATH:-}" ]]; then
    export CNC_GENERALS_PATH="${GAME_ROOT}/Generals"
fi

mkdir -p "${PROJECT_ROOT}/logs"

echo "Launching Generals42ZH (macOS)"
echo "   Game:  ${GAME_BINARY}"
echo "   SDL3:  ${GAME_DIR}/libSDL3.0.dylib"
echo "   Vulkan ICD: ${VK_ICD_FILENAMES:-system default}"
echo "   Fontconfig file: ${FONTCONFIG_FILE:-unset}"
echo ""

cd "${GAME_DIR}"
"${GAME_BINARY}" "$@" 2>&1 | grep --line-buffered -v "Unimplemented render state D3DRS_PATCHSEGMENTS" | grep --line-buffered -v "No accelerated colorspace conversion" | tee "${LOG_FILE}"
exit ${PIPESTATUS[0]}
