#!/bin/bash
# GeneralsX @build felipebraz 16/02/2026 Deploy Linux build to runtime directory
# GeneralsX @bugfix BenderAI 19/02/2026 Add non-empty check to guard against stale CMake placeholder files

set -e

# Directories
# GeneralsX @bugfix BenderAI 09/03/2026 Resolve repository root correctly from scripts/build/linux.
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "${SCRIPT_DIR}/../../.." && pwd)"
BUILD_DIR="${BUILD_DIR:-${PROJECT_ROOT}/build/linux64-deploy}"
SDL3_LIB_DIR="${BUILD_DIR}/_deps/sdl3-build"
SDL3_IMAGE_LIB_DIR="${BUILD_DIR}/_deps/sdl3_image-build"
SDL3_MIXER_LIB_DIR="${BUILD_DIR}/_deps/sdl3_mixer-build"
GAMESPY_LIB="${BUILD_DIR}/libgamespy.so"
FFMPEG_LIB_DIR="/usr/lib/x86_64-linux-gnu"
if [[ -d "/usr/lib64" ]]; then
    FFMPEG_LIB_DIR="/usr/lib64"
fi
FFMPEG_DEP_LIB_DIR="/lib/x86_64-linux-gnu"
if [[ -d "/lib64" ]]; then
    FFMPEG_DEP_LIB_DIR="/lib64"
fi
# GeneralsX @bugfix BenderAI 01/04/2026 Align deploy runtime selection with launcher logic by preferring the directory that contains .big assets.
# Retro42: the game folder; an existing ~/GeneralsX (the earlier name) keeps being used.
GAME_ROOT="${HOME}/Generals42"
if [[ ! -d "${GAME_ROOT}" && -d "${HOME}/GeneralsX" ]]; then GAME_ROOT="${HOME}/GeneralsX"; fi
PREFERRED_RUNTIME_DIR="${GAME_ROOT}/GeneralsZH"
LEGACY_RUNTIME_DIR="${GAME_ROOT}/GeneralsMD"
# Retro42: RUNTIME_DIR=<dir> overrides the auto-detection (e.g. a clean test deploy).
if [[ -n "${RUNTIME_DIR:-}" ]]; then
    echo "INFO: RUNTIME_DIR override: ${RUNTIME_DIR}"
elif [[ -d "${PREFERRED_RUNTIME_DIR}" && -n "$(compgen -G "${PREFERRED_RUNTIME_DIR}/*.big" 2>/dev/null)" ]]; then
    RUNTIME_DIR="${PREFERRED_RUNTIME_DIR}"
    echo "INFO: Detected Zero Hour assets in ${PREFERRED_RUNTIME_DIR}; deploying there"
elif [[ -d "${LEGACY_RUNTIME_DIR}" && -n "$(compgen -G "${LEGACY_RUNTIME_DIR}/*.big" 2>/dev/null)" ]]; then
    RUNTIME_DIR="${LEGACY_RUNTIME_DIR}"
    echo "INFO: Detected Zero Hour assets in legacy runtime ${LEGACY_RUNTIME_DIR}; deploying there"
elif [[ -d "${LEGACY_RUNTIME_DIR}" ]]; then
    RUNTIME_DIR="${LEGACY_RUNTIME_DIR}"
    echo "INFO: No .big assets found; using existing legacy runtime ${LEGACY_RUNTIME_DIR}"
else
    RUNTIME_DIR="${PREFERRED_RUNTIME_DIR}"
fi
# Note: CMakeLists.txt uses OUTPUT_NAME Generals42ZH on Linux (see GeneralsMD/Code/Main/CMakeLists.txt)
BINARY_SRC="${BUILD_DIR}/GeneralsMD/Generals42ZH"

echo "Deploying Generals42ZH (Linux) to ${RUNTIME_DIR}"

# Check if binary exists and is non-zero (CMake creates a 0-byte placeholder before the link step)
if [[ ! -f "${BINARY_SRC}" ]]; then
    echo "ERROR: Binary not found at ${BINARY_SRC}"
    echo "Build the game first, see docs/BUILD/LINUX.md"
    exit 1
fi
if [[ ! -s "${BINARY_SRC}" ]]; then
    echo "ERROR: Binary at ${BINARY_SRC} is empty (0 bytes) - build may have failed"
    echo "Build the game first, see docs/BUILD/LINUX.md"
    exit 1
fi

# Check if SDL3 libraries exist (optional if using system SDL3)
if [[ ! -d "${SDL3_LIB_DIR}" ]]; then
    echo "INFO: SDL3 build directory not found, assuming system SDL3 is used"
fi

if [[ ! -d "${SDL3_IMAGE_LIB_DIR}" ]]; then
    echo "INFO: SDL3_image build directory not found, assuming system SDL3_image is used"
fi

# GameSpy check removed (it is static and built into the binary)

# Create runtime directory if needed
mkdir -p "${RUNTIME_DIR}"

# Copy executable (deploy as Generals42ZH for run script compatibility)
echo "  Copying Generals42ZH..."
cp -v "${BINARY_SRC}" "${RUNTIME_DIR}/Generals42ZH"
chmod +x "${RUNTIME_DIR}/Generals42ZH"

# Copy SDL3 and SDL3_image libraries (for cursor loading and window management)
if compgen -G "${SDL3_LIB_DIR}/libSDL3.so*" > /dev/null; then
    echo "  Copying SDL3 libraries..."
    cp -v "${SDL3_LIB_DIR}"/libSDL3.so* "${RUNTIME_DIR}/"
fi
if compgen -G "${SDL3_IMAGE_LIB_DIR}/libSDL3_image.so*" > /dev/null; then
    echo "  Copying SDL3_image libraries..."
    cp -v "${SDL3_IMAGE_LIB_DIR}"/libSDL3_image.so* "${RUNTIME_DIR}/"
fi
if compgen -G "${SDL3_MIXER_LIB_DIR}/libSDL3_mixer.so*" > /dev/null; then
    echo "  Copying SDL3_mixer libraries..."
    cp -v "${SDL3_MIXER_LIB_DIR}"/libSDL3_mixer.so* "${RUNTIME_DIR}/"
fi

# Copy GameSpy library (only if built as shared)
if [[ -f "${GAMESPY_LIB}" ]]; then
    echo "  Copying GameSpy library..."
    cp -v "${GAMESPY_LIB}" "${RUNTIME_DIR}/"
fi

copy_ldd_deps() {
    local root="$1"
    [[ -e "${root}" ]] || return 0

    while IFS= read -r dep; do
        case "${dep}" in
            linux-vdso.so.1 | \
            /lib64/ld-linux* | /lib/*/ld-linux* | /usr/lib/*/ld-linux* | /usr/lib64/ld-linux* | \
            /lib/*/libc.so.* | /lib64/libc.so.* | /usr/lib/*/libc.so.* | /usr/lib64/libc.so.* | \
            /lib/*/libm.so.* | /lib64/libm.so.* | /usr/lib/*/libm.so.* | /usr/lib64/libm.so.* | \
            /lib/*/libpthread.so.* | /lib64/libpthread.so.* | /usr/lib/*/libpthread.so.* | /usr/lib64/libpthread.so.* | \
            /lib/*/librt.so.* | /lib64/librt.so.* | /usr/lib/*/librt.so.* | /usr/lib64/librt.so.* | \
            /lib/*/libdl.so.* | /lib64/libdl.so.* | /usr/lib/*/libdl.so.* | /usr/lib64/libdl.so.*)
                continue
                ;;
        esac

        cp -a "${dep}" "${RUNTIME_DIR}/" 2>/dev/null || true
        if [[ -L "${dep}" ]]; then
            local resolved
            resolved="$(readlink -f "${dep}")"
            cp -a "${resolved}" "${RUNTIME_DIR}/" 2>/dev/null || true
        fi
    done < <(ldd "${root}" | awk '{for (i = 1; i <= NF; ++i) { if ($i ~ /^\//) { print $i; break } }}' | sort -u)
}

# GeneralsX @build GitHubCopilot 17/05/2026 Deploy FFmpeg runtime libs transitively so runtime does not depend on host SONAME layout.
# GeneralsX @tweak Antigravity 09/07/2026 Support multiple host architectures and paths (Fedora/Red Hat, Arch, Debian/Ubuntu)
echo "  Copying FFmpeg runtime libraries..."
shopt -s nullglob
ffmpeg_roots=()
for dir in "${FFMPEG_LIB_DIR}" "${FFMPEG_DEP_LIB_DIR}" "/usr/lib64" "/lib64" "/usr/lib" "/lib"; do
    ffmpeg_roots+=(
        "${dir}"/libavcodec.so*
        "${dir}"/libavformat.so*
        "${dir}"/libavutil.so*
        "${dir}"/libswresample.so*
        "${dir}"/libswscale.so*
    )
done
shopt -u nullglob
for ffmpeg_root in "${ffmpeg_roots[@]}"; do
    cp -a "${ffmpeg_root}" "${RUNTIME_DIR}/" 2>/dev/null || true
    copy_ldd_deps "${ffmpeg_root}"
done

if ldd "${BINARY_SRC}" | grep -q "libavcodec.so"; then
    if ! compgen -G "${RUNTIME_DIR}/libavcodec.so*" > /dev/null; then
        echo "ERROR: Missing required runtime library: libavcodec.so*"
        echo "Install FFmpeg runtime/dev packages (e.g. libavcodec-dev) and rebuild/deploy"
        exit 1
    fi
fi

# Set RPATH so executable finds libraries in same directory
echo "  Setting RPATH to \$ORIGIN..."
patchelf --set-rpath '$ORIGIN' "${RUNTIME_DIR}/Generals42ZH" 2>/dev/null || {
    echo "WARNING: patchelf not found. Install with: sudo apt install patchelf"
    echo "    Libraries will need LD_LIBRARY_PATH or manual RPATH setting"
}

# SagePatch (optional, gated by RTS_BUILD_OPTION_SAGE_PATCH at configure time).
# When the .so exists, deploy it. The engine auto-creates SagePatch.ini with
# defaults in the user data directory on first run.
SAGE_PATCH_LIB="${BUILD_DIR}/Patches/SagePatch/libsage_patch.so"
if [[ -f "${SAGE_PATCH_LIB}" ]]; then
    echo "  Deploying SagePatch (libsage_patch.so)..."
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

# Retro42 15/08/2026: generate the HD-cameo overlay from the player's OWN archives. Until now this
# was a manual apply.py run, so a fresh deploy silently had no HD cameos. It is install-specific
# (built by scanning whichever .big archives are present) and EA-derived, so it can never be a
# checked-in file. Non-fatal on purpose: this script does not place the archives (the player links
# them), so a deploy that runs before they exist must still leave a working game.
APPLY_PY="${PROJECT_ROOT}/tools/assetpatch/apply.py"
if [[ -f "${APPLY_PY}" && "${DATA_IS_LOCAL}" -eq 1 ]]; then
    echo "  Generating the HD-cameo overlay from your archives..."
    if ! python3 "${APPLY_PY}" --gamedir "${RUNTIME_DIR}"; then
        echo "  NOTE: HD cameos not generated -- no .big archives found in ${RUNTIME_DIR} yet."
        echo "        The game runs fine with retail cameos. To enable them later:"
        echo "          tools/assetpatch/apply.py --gamedir ${RUNTIME_DIR}"
    fi
fi

# Retro42: deploy the Art overlay (loose files override BIG archives): the unit-stance badge atlas that
# Data/INI/MappedImages/HandCreated/zz_generals42_stance.ini points at.
ART_SRC="${PROJECT_ROOT}/GeneralsZH/Art"
if [[ -d "${ART_SRC}" ]]; then
    cp -av "${ART_SRC}" "${RUNTIME_DIR}/"
fi
# the two generated image lists under their earlier names
rm -f "${RUNTIME_DIR}"/Data/INI/MappedImages/{HandCreated/zz_generalsx_stance,TextureSize_512/zz_generalsx_cameohd}.ini

# Copy run wrapper script
echo "  Copying run.sh wrapper..."
cat > "${RUNTIME_DIR}/run.sh" << 'EOF'
#!/bin/bash
# GeneralsX @build felipebraz 16/02/2026 - Wrapper script for runtime directory

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"

export LD_LIBRARY_PATH="${SCRIPT_DIR}:${LD_LIBRARY_PATH:-}"

# SagePatch (optional QoL features). Loaded via LD_PRELOAD so it can interpose
# SDL3 functions for hot-keys (F11 screenshot, Scroll Lock cursor lock,
# Ctrl+PageUp/PageDown brightness, Ctrl+1..5 window snap).
if [[ -f "${SCRIPT_DIR}/libsage_patch.so" && "${SAGE_PATCH_DISABLED:-0}" != "1" ]]; then
    if [[ -n "${LD_PRELOAD:-}" ]]; then
        export LD_PRELOAD="${SCRIPT_DIR}/libsage_patch.so:${LD_PRELOAD}"
    else
        export LD_PRELOAD="${SCRIPT_DIR}/libsage_patch.so"
    fi
fi

# GeneralsX @bugfix felipebraz 12/07/2026 Default CNC_GENERALS_PATH to ~/GeneralsX/Generals if empty (Issue #205)
if [[ -z "${CNC_GENERALS_PATH:-}" ]]; then
    export CNC_GENERALS_PATH="${HOME}/Generals42/Generals"
    if [[ ! -d "${CNC_GENERALS_PATH}" ]]; then export CNC_GENERALS_PATH="${HOME}/GeneralsX/Generals"; fi   # the earlier name
fi

# GeneralsX @feature felipebraz 25/02/2026 Auto-detect base Generals install path
# Set CNC_GENERALS_INSTALLPATH if not already set and ../Generals/ exists
if [[ -z "${CNC_GENERALS_INSTALLPATH:-}" && -d "${SCRIPT_DIR}/../Generals" ]]; then
    export CNC_GENERALS_INSTALLPATH="${SCRIPT_DIR}/../Generals/"
fi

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


# The engine resolves Local FS lookups (Data/INI/Default/... overrides, etc.)
# relative to the binary's cwd. Without this cd, anything launched via absolute
# path misses every loose INI / asset and only sees BIG-archived data.
cd "${SCRIPT_DIR}"

# Run game with all arguments
"./Generals42ZH" "$@" 2>&1 | grep --line-buffered -v "Unimplemented render state D3DRS_PATCHSEGMENTS" | grep --line-buffered -v "No accelerated colorspace conversion"
exit ${PIPESTATUS[0]}
EOF
chmod +x "${RUNTIME_DIR}/run.sh"

echo ""
echo "Deploy complete"
echo "   Executable: ${RUNTIME_DIR}/Generals42ZH"
echo "   SDL3 libs:  ${RUNTIME_DIR}/libSDL3*.so* + ${RUNTIME_DIR}/libSDL3_image*.so*"
echo "   GameSpy:    ${RUNTIME_DIR}/libgamespy.so"
echo "   FFmpeg:     ${RUNTIME_DIR}/libavcodec*.so* + libavformat*.so* + libavutil*.so*"
# GeneralsX @tweak BenderAI 28/04/2026 Mirror macOS deploy summary labels/order for cross-platform script UX consistency.
echo "   Vulkan:     system loader (not deployed by this script)"
echo "   MoltenVK:   n/a on Linux"
echo "   VK ICD:     system JSONs (/usr/share/vulkan/icd.d or /etc/vulkan/icd.d)"
echo "   Wrapper:    ${RUNTIME_DIR}/run.sh"
echo ""
# GeneralsX @tweak BenderAI 28/04/2026 Keep Linux deploy run instructions aligned across Generals and Zero Hour scripts.
echo "Run with:"
echo "  ${PROJECT_ROOT}/scripts/build/linux/run-linux-zh.sh -win"
echo "  or: cd ${RUNTIME_DIR} && ./run.sh -win"
