#!/usr/bin/env bash
# Fluorine Manager installer.
#
# Downloads the latest Stable or Nightly build from GitHub releases and
# installs it the same way the bundled launcher does on first run: an overlay
# copy into ~/.local/share/fluorine/bin plus a desktop entry and icon. Running
# it again updates an existing install. Instances, plugins and other files you
# added to the install directory are kept.
#
# Usage: bash fluorine-installer.sh [--stable | --nightly] [options]
#   --stable          Install the latest stable release
#   --nightly         Install the rolling nightly build from main
#   --no-bin-link     Do not create ~/.local/bin/fluorine-manager
#   --launch          Start Fluorine Manager when the install finishes
#   --force           Install even if Fluorine Manager is running
#   -y, --yes         Do not ask questions; defaults to --stable
#   -h, --help        Show this help

# Re-run under bash when started as `sh fluorine-installer.sh` (dash on
# Debian/Ubuntu cannot run this script). Must stay POSIX sh up to here.
if [ -z "${BASH_VERSION:-}" ]; then
    if [ -f "$0" ] && command -v bash >/dev/null 2>&1; then
        exec bash "$0" "$@"
    fi
    echo "This installer needs bash. Run it with: bash fluorine-installer.sh" >&2
    exit 1
fi
set -euo pipefail

REPO="SulfurNitride/Fluorine-Manager"
API="https://api.github.com/repos/${REPO}/releases"
WEB="https://github.com/${REPO}/releases"
NIGHTLY_ASSET="fluorine-manager-nightly-linux-x86_64.tar.gz"

CHANNEL=""
BIN_LINK=1
LAUNCH=""
FORCE=0
ASSUME_YES=0
PAUSE_ON_EXIT=0

usage() { sed -n '2,/^$/{/^$/d;s/^# \{0,1\}//;p}' "$0"; }

while [ $# -gt 0 ]; do
    case "$1" in
        --stable) CHANNEL=stable ;;
        --nightly) CHANNEL=nightly ;;
        --channel) shift; CHANNEL="${1:-}" ;;
        --channel=*) CHANNEL="${1#*=}" ;;
        --no-bin-link) BIN_LINK=0 ;;
        --launch) LAUNCH=1 ;;
        --force) FORCE=1 ;;
        -y|--yes) ASSUME_YES=1 ;;
        --pause-on-exit) PAUSE_ON_EXIT=1 ;;  # internal: set when we opened a terminal
        -h|--help) usage; exit 0 ;;
        *) echo "Unknown option: $1" >&2; usage >&2; exit 2 ;;
    esac
    shift
done

case "${CHANNEL}" in
    ""|stable|nightly) ;;
    *) echo "Channel must be 'stable' or 'nightly', got '${CHANNEL}'." >&2; exit 2 ;;
esac

# ── Open a terminal when started by double-clicking in a file manager ──
# Without a terminal there is no way to show progress or ask questions.
if [ ! -t 0 ] && [ ! -t 1 ] && [ "${ASSUME_YES}" -eq 0 ] && [ -n "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ]; then
    SELF="$(readlink -f "$0")"
    ARGS=(bash "${SELF}" --pause-on-exit)
    [ -n "${CHANNEL}" ] && ARGS+=("--${CHANNEL}")
    [ "${BIN_LINK}" -eq 0 ] && ARGS+=(--no-bin-link)
    [ "${FORCE}" -eq 1 ] && ARGS+=(--force)
    [ -n "${LAUNCH}" ] && ARGS+=(--launch)
    for term in "${TERMINAL:-}" konsole gnome-terminal kgx ptyxis xfce4-terminal \
                mate-terminal lxterminal tilix alacritty kitty foot wezterm xterm; do
        [ -n "${term}" ] && command -v "${term}" >/dev/null 2>&1 || continue
        case "${term}" in
            gnome-terminal|kgx|ptyxis|tilix) exec "${term}" -- "${ARGS[@]}" ;;
            wezterm) exec "${term}" start -- "${ARGS[@]}" ;;
            kitty|foot|alacritty) exec "${term}" "${ARGS[@]}" ;;
            *) exec "${term}" -e "${ARGS[@]}" ;;
        esac
    done
    # No terminal emulator found: continue non-interactively with defaults.
    ASSUME_YES=1
fi

if [ -t 1 ]; then
    BOLD=$'\e[1m'; RED=$'\e[31m'; GREEN=$'\e[32m'; YELLOW=$'\e[33m'; RESET=$'\e[0m'
else
    BOLD=""; RED=""; GREEN=""; YELLOW=""; RESET=""
fi
info() { printf '%s==>%s %s\n' "${BOLD}" "${RESET}" "$*"; }
warn() { printf '%sWarning:%s %s\n' "${YELLOW}" "${RESET}" "$*" >&2; }

WORK=""
finish() {
    local status=$?
    [ -n "${WORK}" ] && rm -rf "${WORK}"
    if [ "${PAUSE_ON_EXIT}" -eq 1 ]; then
        echo
        read -r -p "Press Enter to close this window..." _ || true
    fi
    exit "${status}"
}
trap finish EXIT
die() { printf '%sError:%s %s\n' "${RED}" "${RESET}" "$*" >&2; exit 1; }

ask_yes_no() {  # ask_yes_no "question" default(y|n)
    local reply
    [ "${ASSUME_YES}" -eq 1 ] && { [ "$2" = y ]; return; }
    read -r -p "$1 [$( [ "$2" = y ] && echo Y/n || echo y/N )] " reply || reply=""
    reply="${reply:-$2}"
    [[ "${reply}" =~ ^[Yy] ]]
}

# ── Preconditions ──
[ "$(uname -s)" = Linux ] || die "Fluorine Manager only runs on Linux."
[ "$(uname -m)" = x86_64 ] || die "Fluorine Manager builds are x86_64 only (this machine is $(uname -m))."
[ "$(id -u)" -ne 0 ] || die "Do not run this installer as root; it installs for your user only."
for tool in tar gzip sha256sum sort comm; do
    command -v "${tool}" >/dev/null 2>&1 || die "'${tool}' is required but was not found."
done
if command -v curl >/dev/null 2>&1; then
    fetch() { curl -fsSL --retry 3 -H 'User-Agent: fluorine-installer' "$1"; }
    download() { curl -fL --retry 3 -H 'User-Agent: fluorine-installer' -o "$2" "$1"; }
    final_url() { curl -fsSIL -o /dev/null -w '%{url_effective}' -H 'User-Agent: fluorine-installer' "$1"; }
elif command -v wget >/dev/null 2>&1; then
    fetch() { wget -qO- --tries=3 --user-agent=fluorine-installer "$1"; }
    download() { wget -O "$2" --tries=3 --user-agent=fluorine-installer "$1"; }
    final_url() {
        wget -S --spider --user-agent=fluorine-installer "$1" 2>&1 |
            sed -n 's/^ *[Ll]ocation: *\([^ ]*\).*/\1/p' | tr -d '\r' | tail -n1
    }
else
    die "curl or wget is required to download Fluorine Manager."
fi

case "${XDG_DATA_HOME:-}" in
    /*) DATA_HOME="${XDG_DATA_HOME}" ;;
    *)  DATA_HOME="${HOME}/.local/share" ;;
esac
FLUORINE_DATA="${DATA_HOME}/fluorine"
BIN_DST="${FLUORINE_DATA}/bin"

# ── Choose a channel ──
if [ -z "${CHANNEL}" ]; then
    if [ "${ASSUME_YES}" -eq 1 ]; then
        CHANNEL=stable
    else
        echo "${BOLD}Fluorine Manager installer${RESET}"
        echo
        echo "  1) Stable   - tested releases (recommended)"
        echo "  2) Nightly  - latest build from main, updated on every change"
        echo
        read -r -p "Choose a channel [1]: " choice || choice=""
        case "${choice:-1}" in
            1|s|S|stable) CHANNEL=stable ;;
            2|n|N|nightly) CHANNEL=nightly ;;
            *) die "Unknown choice '${choice}'." ;;
        esac
    fi
fi

# ── Refuse to overwrite a running install ──
if [ "${FORCE}" -eq 0 ] && command -v pgrep >/dev/null 2>&1 &&
   pgrep -u "$(id -u)" -f "${BIN_DST}/ModOrganizer-core" >/dev/null 2>&1; then
    die "Fluorine Manager is running. Close it and run the installer again (or pass --force)."
fi

# ── Resolve the release asset ──
info "Looking up the latest ${CHANNEL} release..."
if [ "${CHANNEL}" = stable ]; then
    RELEASE_JSON="$(fetch "${API}/latest" 2>/dev/null)" || RELEASE_JSON=""
else
    RELEASE_JSON="$(fetch "${API}/tags/nightly" 2>/dev/null)" || RELEASE_JSON=""
fi
ARCHIVE_URL=""
SUMS_URL=""
TITLE=""
if [ -n "${RELEASE_JSON}" ]; then
    # Pull download URLs out of the JSON without needing jq.
    URLS="$(printf '%s' "${RELEASE_JSON}" | grep -o '"browser_download_url": *"[^"]*"' | sed 's/.*"\(https[^"]*\)"$/\1/')" || true
    TITLE="$(printf '%s' "${RELEASE_JSON}" | grep -o '"name": *"Fluorine Manager[^"]*"' | head -n1 | sed 's/.*"\([^"]*\)"$/\1/')" || true
    if [ "${CHANNEL}" = stable ]; then
        ARCHIVE_URL="$(printf '%s\n' "${URLS}" | grep -E '/fluorine-manager-[0-9][^/]*\.tar\.gz$' | head -n1)" || true
        SUMS_URL="$(printf '%s\n' "${URLS}" | grep -E '/SHA256SUMS$' | head -n1)" || true
    else
        ARCHIVE_URL="$(printf '%s\n' "${URLS}" | grep -F "/${NIGHTLY_ASSET}" | head -n1)" || true
    fi
fi
if [ -z "${ARCHIVE_URL}" ]; then
    # The API allows 60 anonymous requests per hour per IP, which shared or
    # CGNAT connections can exhaust. Fall back to the release asset naming CI
    # uses, which only needs the github.com website.
    if [ "${CHANNEL}" = stable ]; then
        TAG_URL="$(final_url "${WEB}/latest" 2>/dev/null)" || TAG_URL=""
        TAG="${TAG_URL##*/tag/}"
        [[ "${TAG_URL}" == */tag/v* && "${TAG}" =~ ^v[0-9A-Za-z.+-]+$ ]] ||
            die "Could not reach GitHub to find the latest release. Check your connection and try again."
        ARCHIVE_URL="${WEB}/download/${TAG}/fluorine-manager-${TAG#v}.tar.gz"
        SUMS_URL="${WEB}/download/${TAG}/SHA256SUMS"
        TITLE="Fluorine Manager ${TAG#v}"
    else
        ARCHIVE_URL="${WEB}/download/nightly/${NIGHTLY_ASSET}"
        TITLE="Fluorine Manager nightly"
    fi
fi
ARCHIVE_NAME="${ARCHIVE_URL##*/}"
info "Found ${TITLE:-${ARCHIVE_NAME}}"

# ── Download and verify ──
mkdir -p "${FLUORINE_DATA}"
# Stage next to the install so extraction space is checked on the same disk.
WORK="$(mktemp -d "${FLUORINE_DATA}/.installer.XXXXXX")"
info "Downloading ${ARCHIVE_NAME}..."
download "${ARCHIVE_URL}" "${WORK}/${ARCHIVE_NAME}" || die "Download failed."

if [ -n "${SUMS_URL}" ]; then
    info "Verifying checksum..."
    fetch "${SUMS_URL}" > "${WORK}/SHA256SUMS" || die "Could not download SHA256SUMS."
    EXPECTED="$(awk -v f="${ARCHIVE_NAME}" '$2 == f || $2 == "*" f { print $1 }' "${WORK}/SHA256SUMS")"
    [ -n "${EXPECTED}" ] || die "SHA256SUMS has no entry for ${ARCHIVE_NAME}."
    ACTUAL="$(sha256sum "${WORK}/${ARCHIVE_NAME}" | cut -d' ' -f1)"
    [ "${EXPECTED}" = "${ACTUAL}" ] || die "Checksum mismatch for ${ARCHIVE_NAME}; the download is corrupt. Please try again."
else
    # Nightly assets are replaced in place and have no published checksum, so
    # at least make sure the archive is complete before touching the install.
    gzip -t "${WORK}/${ARCHIVE_NAME}" 2>/dev/null || die "The downloaded archive is corrupt. Please try again."
fi

info "Extracting..."
mkdir "${WORK}/extract"
tar -C "${WORK}/extract" --no-same-owner -xzf "${WORK}/${ARCHIVE_NAME}" || die "Could not extract ${ARCHIVE_NAME}."
SRC="${WORK}/extract/fluorine-manager"
MANIFEST="${SRC}/fluorine-manifest.txt"
[ -f "${MANIFEST}" ] && [ -f "${SRC}/ModOrganizer-core" ] && [ -f "${SRC}/fluorine-manager" ] ||
    die "The archive does not contain a Fluorine Manager bundle."

# ── Install: same overlay sync the launcher performs ──
# Keep this in step with the launcher in docker/build-inner.sh. Writing the
# same .version marker means the launcher sees the bundle as current and does
# not copy it a second time.
if [ -d "${BIN_DST}" ]; then
    info "Updating Fluorine Manager in ${BIN_DST}..."
else
    info "Installing Fluorine Manager to ${BIN_DST}..."
fi
mkdir -p "${BIN_DST}"

# Remove top-level entries an older bundle shipped that this one no longer does.
OLD_MANIFEST="${BIN_DST}/fluorine-manifest.txt"
if [ -f "${OLD_MANIFEST}" ]; then
    while IFS= read -r entry; do
        [ -z "${entry}" ] && continue
        case "${entry}" in /*|*..*|.|..) continue ;; esac
        rm -rf "${BIN_DST:?}/${entry}"
    done < <(comm -23 <(sort -u "${OLD_MANIFEST}") <(sort -u "${MANIFEST}"))
fi

# Overlay copy: our files are replaced, anything the user added is kept.
tar -C "${SRC}" -cf - --files-from="${MANIFEST}" |
    tar -C "${BIN_DST}" --no-same-owner -xf - ||
    die "Copying files into ${BIN_DST} failed. Run the installer again to repair the install."
cp -f "${MANIFEST}" "${BIN_DST}/fluorine-manifest.txt"
if [ -f "${SRC}/fluorine-bundle-version.txt" ]; then
    echo "bundle:$(sha256sum "${SRC}/fluorine-bundle-version.txt" | cut -d' ' -f1)" > "${BIN_DST}/.version"
else
    echo "core:$(stat -c '%s:%Y' "${BIN_DST}/ModOrganizer-core")" > "${BIN_DST}/.version"
fi
chmod +x "${BIN_DST}/fluorine-manager" "${BIN_DST}/ModOrganizer-core"

# ── Desktop integration ──
ICON_SRC="${BIN_DST}/icons/com.fluorine.manager.png"
DESKTOP_SRC="${BIN_DST}/icons/com.fluorine.manager.desktop"
if [ -f "${ICON_SRC}" ]; then
    ICON_DIR="${DATA_HOME}/icons/hicolor/256x256/apps"
    mkdir -p "${ICON_DIR}"
    cp -f "${ICON_SRC}" "${ICON_DIR}/com.fluorine.manager.png"
fi
if [ -f "${DESKTOP_SRC}" ]; then
    APPS_DIR="${DATA_HOME}/applications"
    mkdir -p "${APPS_DIR}"
    BIN_DST_SED="$(printf '%s' "${BIN_DST}" | sed 's/[&|\\]/\\&/g')"
    sed -e "s|^Exec=fluorine-manager %u$|Exec=\"${BIN_DST_SED}/fluorine-manager\" %u|" \
        -e "s|^Exec=fluorine-manager |Exec=\"${BIN_DST_SED}/fluorine-manager\" |" \
        "${DESKTOP_SRC}" > "${APPS_DIR}/com.fluorine.manager.desktop.tmp"
    chmod +x "${APPS_DIR}/com.fluorine.manager.desktop.tmp"
    mv -f "${APPS_DIR}/com.fluorine.manager.desktop.tmp" "${APPS_DIR}/com.fluorine.manager.desktop"
    command -v update-desktop-database >/dev/null 2>&1 &&
        update-desktop-database "${APPS_DIR}" >/dev/null 2>&1 || true
fi

if [ "${BIN_LINK}" -eq 1 ]; then
    LINK="${HOME}/.local/bin/fluorine-manager"
    if [ -e "${LINK}" ] && [ ! -L "${LINK}" ]; then
        warn "${LINK} exists and is not a symlink; leaving it alone."
    else
        mkdir -p "${HOME}/.local/bin"
        ln -sfn "${BIN_DST}/fluorine-manager" "${LINK}"
    fi
fi

echo
printf '%sFluorine Manager (%s) is installed.%s\n' "${GREEN}" "${CHANNEL}" "${RESET}"
echo "  Launch it from your application menu, or run: ${BIN_DST}/fluorine-manager"
[ "${BIN_LINK}" -eq 1 ] && case ":${PATH}:" in
    *":${HOME}/.local/bin:"*) echo "  or simply: fluorine-manager" ;;
esac
echo "  Run this installer again at any time to update."
echo

if [ -z "${LAUNCH}" ] && [ "${ASSUME_YES}" -eq 0 ] && ask_yes_no "Launch Fluorine Manager now?" y; then
    LAUNCH=1
fi
if [ "${LAUNCH}" = 1 ]; then
    # Detach so closing the installer's terminal does not close the app.
    if command -v setsid >/dev/null 2>&1; then
        setsid -f "${BIN_DST}/fluorine-manager" >/dev/null 2>&1 < /dev/null
    else
        nohup "${BIN_DST}/fluorine-manager" >/dev/null 2>&1 < /dev/null &
    fi
    PAUSE_ON_EXIT=0
fi
