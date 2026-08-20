# Retro42 15/08/2026: give the runtime directory a Data directory we may write to, WITHOUT ever
# writing into the player's game installation.
#
# The engine reads loose files from <gamedir>/Data and prefers them over the .big archives, which is
# how our overlays work: the unit-stance INI, and the HD-cameo INI that apply.py generates. Pointing
# Data at the installation with a single symlink is cheap, but then those writes land inside the
# installation -- not ours to modify, and a store's "verify integrity" can undo them.
#
# Copying all of Data would cost ~300MB per game, nearly all of it movies we never touch. So we
# mirror instead: Data becomes a real directory whose entries are symlinks back to the installation,
# except Data/INI -- the only place we write -- which is a real copy. That is ~24KB.
#
# Usage:  ensure_writable_data <runtime_dir>
# Source, in order: $GAME_DATA_SRC, the existing symlink's target, then a prompt.
# Returns 0 when <runtime_dir>/Data/INI is a real directory we may write to, 1 otherwise.

ensure_writable_data() {
    local runtime_dir="$1"
    local data_dir="${runtime_dir}/Data"
    local src=""
    local entry name

    # Already mirrored: Data is real and so is the INI subtree we write into.
    if [[ -d "${data_dir}" && ! -L "${data_dir}" ]]; then
        local ini_dir
        ini_dir="$(find "${data_dir}" -maxdepth 1 -iname INI 2>/dev/null | head -1)"
        if [[ -n "${ini_dir}" && -d "${ini_dir}" && ! -L "${ini_dir}" ]]; then
            return 0
        fi
    fi

    if [[ -n "${GAME_DATA_SRC:-}" ]]; then
        src="${GAME_DATA_SRC}"
    elif [[ -L "${data_dir}" ]]; then
        src="$(readlink -f "${data_dir}")"
        echo "  Data currently points at: ${src}"
    fi

    if [[ -z "${src}" ]]; then
        if [[ -t 0 ]]; then
            echo "  This runtime directory needs a Data directory it can write to."
            echo "  Path to Data in your game installation (blank to skip):"
            printf "    > "
            read -r src
        else
            echo "  NOTE: no Data directory here yet, and nothing to mirror from."
            echo "        Re-run with GAME_DATA_SRC=/path/to/your/game/Data"
            return 1
        fi
    fi

    if [[ -z "${src}" || ! -d "${src}" ]]; then
        echo "  NOTE: no usable Data source, so the loose-file overlays are skipped."
        echo "        The game still runs -- it reads everything from its .big archives."
        return 1
    fi

    echo "  Mirroring Data from ${src}"
    echo "  (symlinks for the bulk, a real copy of INI so our overlays never touch your game)"

    local staging="${runtime_dir}/.Data.new"
    rm -rf "${staging}"
    mkdir -p "${staging}" || return 1

    for entry in "${src}"/*; do
        [[ -e "${entry}" ]] || continue
        name="$(basename "${entry}")"
        # Case varies between the two games (english vs English); INI is the one we write into.
        if [[ "$(printf '%s' "${name}" | tr '[:upper:]' '[:lower:]')" == "ini" ]]; then
            cp -R "${entry}" "${staging}/${name}" || { rm -rf "${staging}"; return 1; }
        else
            ln -s "${entry}" "${staging}/${name}" || { rm -rf "${staging}"; return 1; }
        fi
    done

    # Swapping in: removing a symlink removes the link, never what it points at. An existing real
    # directory is kept as .Data.previous rather than deleted -- it may hold earlier overlays.
    if [[ -L "${data_dir}" ]]; then
        rm -f "${data_dir}"
    elif [[ -d "${data_dir}" ]]; then
        rm -rf "${runtime_dir}/.Data.previous"
        mv "${data_dir}" "${runtime_dir}/.Data.previous"
        echo "  Kept the previous Data directory as .Data.previous"
    fi
    mv "${staging}" "${data_dir}" || return 1

    echo "  Data is now writable here; your game installation is never written to."
    return 0
}
