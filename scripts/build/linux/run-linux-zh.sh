#!/bin/bash

set -e

LOG_FILE="logs/run_zh.log"

# Runtime directory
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

# Check if binary exists
if [[ ! -f "${GAME_BINARY}" ]]; then
    echo "❌ ERROR: Game binary not found at ${GAME_BINARY}"
    echo "Run deploy first: ./scripts/build/linux/deploy-linux-zh.sh"
    exit 1
fi

export LD_LIBRARY_PATH="${GAME_DIR}:${LD_LIBRARY_PATH:-}"

# GeneralsX @bugfix BenderAI 06/03/2026 - Exclude LLVMpipe Vulkan ICD (LLVM 20.x crash workaround)
# libvulkan_lvp.so (LLVMpipe) crashes during static initialization with LLVM 20.x.
# Filter hardware-only ICDs via VK_DRIVER_FILES to prevent loading the crashing library.
# User can override by setting VK_DRIVER_FILES or VK_ICD_FILENAMES before running.
if [[ -z "${VK_DRIVER_FILES:-}" && -z "${VK_ICD_FILENAMES:-}" ]]; then
    _hw_icds=""
    for _dir in /usr/share/vulkan/icd.d /etc/vulkan/icd.d; do
        [[ -d "$_dir" ]] || continue
        for _f in "$_dir"/*.json; do
            [[ -f "$_f" ]] || continue
            _base="$(basename "$_f")"
            case "${_base,,}" in
                *lvp* | *lavapipe* | *softpipe* | *llvmpipe*)
                    echo "INFO: Vulkan ICD filter: skipping software ICD '$_base'" ;;
                *)
                    _hw_icds="${_hw_icds:+${_hw_icds}:}$_f" ;;
            esac
        done
    done
    if [[ -n "$_hw_icds" ]]; then
        export VK_DRIVER_FILES="$_hw_icds"
        echo "INFO: Vulkan ICD filter: VK_DRIVER_FILES=$VK_DRIVER_FILES"
    else
        echo "WARNING: Vulkan ICD filter: no hardware ICDs found, LLVMpipe exclusion skipped"
        echo "WARNING: If startup crashes, set VK_DRIVER_FILES to your hardware Vulkan ICD JSON"
    fi
fi


# GeneralsX @bugfix felipebraz 12/07/2026 Default CNC_GENERALS_PATH to ~/GeneralsX/Generals if empty (Issue #205)
if [[ -z "${CNC_GENERALS_PATH:-}" ]]; then
    export CNC_GENERALS_PATH="${GAME_ROOT}/Generals"
fi

# GeneralsX @feature felipebraz 18/02/2026 - Base Generals path and language are
# auto-detected by the game from filesystem (ZH_Generals/ or ../Generals/).
# Override by setting CNC_GENERALS_INSTALLPATH and/or CNC_ZH_LANGUAGE explicitly.

echo "🚀 Launching Generals42ZH (Linux)"
echo "   Game: ${GAME_BINARY}"
echo ""

# Change to game directory (needs game data files)
cd "${GAME_DIR}"

# Ensure logs directory exists in game dir
mkdir -p logs

# Launch with arguments (pass all script args to game)
"${GAME_BINARY}" "$@" 2>&1 | grep --line-buffered -v "Unimplemented render state D3DRS_PATCHSEGMENTS" | grep --line-buffered -v "No accelerated colorspace conversion" | tee "${LOG_FILE}"
exit ${PIPESTATUS[0]}

echo 
echo "------------------------"
echo "✅ Run complete:"
echo "Exit code: $?"
echo "Log file: ${LOG_FILE}"