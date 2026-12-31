#!/bin/bash
# GeneralsX @build felipebraz 16/02/2026 Deploy Linux build to runtime directory
# GeneralsX @bugfix BenderAI 19/02/2026 Add non-empty check to guard against stale CMake placeholder files

set -e

# Directories
# GeneralsX @bugfix BenderAI 14/03/2026 Resolve repo root and base-game runtime paths after script reorganization.
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "${SCRIPT_DIR}/../../.." && pwd)"
BUILD_DIR="${PROJECT_ROOT}/build/linux64-deploy"
SDL3_LIB_DIR="${BUILD_DIR}/_deps/sdl3-build"
SDL3_IMAGE_LIB_DIR="${BUILD_DIR}/_deps/sdl3_image-build"
GAMESPY_LIB="${BUILD_DIR}/libgamespy.so"
FFMPEG_LIB_DIR="/usr/lib/x86_64-linux-gnu"
FFMPEG_DEP_LIB_DIR="/lib/x86_64-linux-gnu"
# Retro42: the game folder; an existing ~/GeneralsX (the earlier name) keeps being used.
GAME_ROOT="${HOME}/Generals42"
if [[ ! -d "${GAME_ROOT}" && -d "${HOME}/GeneralsX" ]]; then GAME_ROOT="${HOME}/GeneralsX"; fi
RUNTIME_DIR="${GAME_ROOT}/Generals"
# Note: CMakeLists.txt uses OUTPUT_NAME Generals42 on Linux (see Generals/Code/Main/CMakeLists.txt)
BINARY_SRC="${BUILD_DIR}/Generals/Generals42"

echo "Deploying Generals42 (Linux) to ${RUNTIME_DIR}"

# Check if binary exists and is non-zero (CMake creates a 0-byte placeholder before the link step)
if [[ ! -f "${BINARY_SRC}" ]]; then
    echo "ERROR: Binary not found at ${BINARY_SRC}"
    echo "Build first: ./scripts/build/linux/docker-build-linux-generals.sh linux64-deploy"
    exit 1
fi
if [[ ! -s "${BINARY_SRC}" ]]; then
    echo "ERROR: Binary at ${BINARY_SRC} is empty (0 bytes) - build may have failed"
    echo "Check build logs: ./scripts/build/linux/docker-build-linux-generals.sh linux64-deploy"
    exit 1
fi

# Check if SDL3 libraries exist
if [[ ! -d "${SDL3_LIB_DIR}" ]]; then
    echo "ERROR: SDL3 libraries not found at ${SDL3_LIB_DIR}"
    echo "Build first: ./scripts/build/linux/docker-build-linux-generals.sh linux64-deploy"
    exit 1
fi

if [[ ! -d "${SDL3_IMAGE_LIB_DIR}" ]]; then
    echo "ERROR: SDL3_image libraries not found at ${SDL3_IMAGE_LIB_DIR}"
    echo "Build first: ./scripts/build/linux/docker-build-linux-generals.sh linux64-deploy"
    exit 1
fi

# Check if GameSpy library exists
if [[ ! -f "${GAMESPY_LIB}" ]]; then
    echo "ERROR: GameSpy library not found at ${GAMESPY_LIB}"
    echo "Build first: ./scripts/build/linux/docker-build-linux-generals.sh linux64-deploy"
    exit 1
fi

# Create runtime directory if needed
mkdir -p "${RUNTIME_DIR}"

# Copy executable (deploy as Generals42 for run script compatibility)
echo "  Copying Generals42..."
cp -v "${BINARY_SRC}" "${RUNTIME_DIR}/Generals42"
chmod +x "${RUNTIME_DIR}/Generals42"

# Copy SDL3 and SDL3_image libraries (for cursor loading and window management)
echo "  Copying SDL3 libraries..."
cp -v "${SDL3_LIB_DIR}"/libSDL3.so* "${RUNTIME_DIR}/"
cp -v "${SDL3_IMAGE_LIB_DIR}"/libSDL3_image.so* "${RUNTIME_DIR}/"

# Copy GameSpy library (for online multiplayer)
echo "  Copying GameSpy library..."
cp -v "${GAMESPY_LIB}" "${RUNTIME_DIR}/"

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
patchelf --set-rpath '$ORIGIN' "${RUNTIME_DIR}/Generals42" 2>/dev/null || {
    echo "WARNING: patchelf not found. Install with: sudo apt install patchelf"
    echo "    Libraries will need LD_LIBRARY_PATH or manual RPATH setting"
}

# Retro42 15/08/2026: make sure Data is ours before we write overlays into it. See the reasoning in
# scripts/build/lib/localize-data.sh.
# shellcheck source=../lib/localize-data.sh
source "${SCRIPT_DIR}/../lib/localize-data.sh"
DATA_IS_LOCAL=0
if ensure_writable_data "${RUNTIME_DIR}"; then
    DATA_IS_LOCAL=1
fi

# Retro42 14/08/2026: deploy the Data/INI overlay (loose files override BIG archives). See
# tools/assetpatch/README.md.
DATA_INI_SRC="${PROJECT_ROOT}/GeneralsBase/Data/INI"
if [[ -d "${DATA_INI_SRC}" && "${DATA_IS_LOCAL}" -eq 1 ]]; then
    mkdir -p "${RUNTIME_DIR}/Data"
    cp -av "${DATA_INI_SRC}" "${RUNTIME_DIR}/Data/"
fi

# Retro42 15/08/2026: generate the HD-cameo overlay from the player's OWN archives, rather than
# shipping a copy. Two reasons it cannot be a checked-in file: it is EA-derived, and it is
# install-specific -- it is built by scanning whichever .big archives are present, so one
# machine's copy is wrong for anyone else. Non-fatal on purpose: this script does not place the
# archives (the player links them), so a deploy that runs before they exist must still leave a
# working game, just with retail cameos.
APPLY_PY="${PROJECT_ROOT}/tools/assetpatch/apply.py"
if [[ -f "${APPLY_PY}" && "${DATA_IS_LOCAL}" -eq 1 ]]; then
    echo "  Generating the HD-cameo overlay from your archives..."
    if ! python3 "${APPLY_PY}" --gamedir "${RUNTIME_DIR}"; then
        echo "  NOTE: HD cameos not generated -- no .big archives found in ${RUNTIME_DIR} yet."
        echo "        The game runs fine with retail cameos. To enable them later:"
        echo "          tools/assetpatch/apply.py --gamedir ${RUNTIME_DIR}"
    fi
fi

# Retro42 14/08/2026: deploy the Art overlay (loose files override BIG archives): the unit-stance
# badge atlas that Data/INI/MappedImages/HandCreated/zz_generals42_stance.ini points at.
ART_SRC="${PROJECT_ROOT}/GeneralsBase/Art"
if [[ -d "${ART_SRC}" ]]; then
    cp -av "${ART_SRC}" "${RUNTIME_DIR}/"
fi
# the two generated image lists under their earlier names
rm -f "${RUNTIME_DIR}"/Data/INI/MappedImages/{HandCreated/zz_generalsx_stance,TextureSize_512/zz_generalsx_cameohd}.ini

# Retro42 14/08/2026: deploy ExtrasMenu.wnd (the Camera Settings overlay) so the engine can load
# it via TheFileSystem — loose files override BIG archives. Mirrors deploy-linux-zh.sh.
EXTRAS_WND_SRC="${PROJECT_ROOT}/GeneralsBase/Data/Window/Menus/ExtrasMenu.wnd"
if [[ -f "${EXTRAS_WND_SRC}" ]]; then
    mkdir -p "${RUNTIME_DIR}/Window/Menus"
    cp -v "${EXTRAS_WND_SRC}" "${RUNTIME_DIR}/Window/Menus/ExtrasMenu.wnd"
fi

# Copy run wrapper script
echo "  Copying run.sh wrapper..."
cat > "${RUNTIME_DIR}/run.sh" << 'EOF'
#!/bin/bash
# GeneralsX @build felipebraz 16/02/2026 - Wrapper script for runtime directory

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"

export LD_LIBRARY_PATH="${SCRIPT_DIR}:${LD_LIBRARY_PATH:-}"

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


# Run game with all arguments
"${SCRIPT_DIR}/Generals42" "$@" 2>&1 | grep --line-buffered -v "Unimplemented render state D3DRS_PATCHSEGMENTS" | grep --line-buffered -v "No accelerated colorspace conversion"
exit ${PIPESTATUS[0]}
EOF
chmod +x "${RUNTIME_DIR}/run.sh"

echo ""
echo "Deploy complete"
echo "   Executable: ${RUNTIME_DIR}/Generals42"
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
echo "  ${PROJECT_ROOT}/scripts/build/linux/run-linux.sh -win"
echo "  or: cd ~/Generals42/Generals && ./run.sh -win"
