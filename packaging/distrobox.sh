#!/bin/bash
# packaging/distrobox.sh - build librefall for another distribution in a
# distrobox and install it there
#
# Copyright (C) 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU Affero General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU Affero General Public License for more details.
#
# You should have received a copy of the GNU Affero General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.
#
# The distrobox counterpart of the container build (`make distrobox`):
# the result is installed into /usr of a long-lived box named after its
# target, so `librefall' inside the box is that distribution's build:
#
#   fedora (44)  ->  librefall-fedora-44   registry.fedoraproject.org/fedora:44
#   ubuntu       ->  librefall-ubuntu-24.04  docker.io/library/ubuntu:24.04
#   arch         ->  librefall-arch        docker.io/library/archlinux:latest
#
# ── Where it builds ─────────────────────────────────────────────────
#
# Not in the checkout: objects linked against another distribution's
# libraries would overwrite the host's.  Each box gets its own sources-only
# copy at build/distrobox/<box>/ (packaging/export-sources.sh: tracked and
# untracked-not-ignored files of librefall and libregnum with its
# submodules, never build outputs), which the box sees because it shares
# $HOME.  A rerun copies only what changed, so the box's make is
# incremental.
#
# ── Resuming ────────────────────────────────────────────────────────
#
# Every step is safe to rerun: packages are skipped while a stamp records
# the deps.yaml this box installed from; make is incremental; the install
# stages into a fresh DESTDIR, copies it over / and prunes the files the
# previous install had and this one does not (a manifest).
#
# ── Environment ─────────────────────────────────────────────────────
#
# The box build runs under `env -i' with a plain system PATH: distrobox
# forwards the host environment, and a host PATH or PKG_CONFIG_PATH
# reaching into linuxbrew, nix or ~/.local would make the build find the
# host's libraries.

set -euo pipefail

# a CDPATH in the environment makes `cd DIR` print DIR, which breaks
# every $(cd DIR && pwd) below
unset CDPATH

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" >/dev/null && pwd)"
SRC_ROOT="$(cd -- "${SCRIPT_DIR}/.." >/dev/null && pwd)"

TARGET="fedora"
JOBS=""
DRY_RUN=0
INSIDE=0
FORCE_PACKAGES=0
ENTER_AFTER=0
EXPORT_BINS=1
EXPORT_PATH="${HOME}/bin/export"
BOX_NAME=""
LIBREGNUM_DIR="${LIBREGNUM_DIR:-}"
FEDORA_VERSION="${FEDORA_VERSION:-44}"
UBUNTU_VERSION="${UBUNTU_VERSION:-24.04}"

# filled by resolve_target
BASE_IMAGE=""
DISTRO=""
RELEASE=""
BOX=""

# the commands exported to the host after every install
EXPORTED_BINS=(
	librefall
	lf-dump
	librefall-server
	librefallctl
	librefall-mcp
)

usage () {
	cat <<'EOF'
Usage: packaging/distrobox.sh [OPTIONS] [TARGET]

Create (or reuse) a distrobox for TARGET, build librefall inside it from a
sources-only copy of this checkout, install it into the box's /usr and
export its commands to the host (distrobox-export --bin).

  TARGET              fedora (default; FEDORA_VERSION, 44), fedora-NN,
                      ubuntu (UBUNTU_VERSION, 24.04), ubuntu-NN.NN, or arch
  --name BOX          Box name (default: librefall-<distro>[-<version>])
  --jobs N            Build parallelism (default: every core)
  --libregnum DIR     The libregnum tree to build against (default:
                      deps/libregnum, or $LIBREGNUM_DIR)
  --force-packages    Reinstall the packages even if the stamp says the
                      box already has them
  --enter             Open a shell in the box when the install finishes
  --export-path DIR   Export librefall, lf-dump, librefallctl, librefall-mcp (and librefall-server) to
                      DIR on the host (default: ~/bin/export)
  --no-export         Do not export any command
  --dry-run           Print the box, image and build tree; change nothing
  -h, --help          Show this help
  --license           Show the license

Rerunning the same command resumes or updates a box, whatever step it
stopped at.  The build tree is build/distrobox/<box>/ in this checkout.

Examples:
  packaging/distrobox.sh                      # librefall-fedora-44
  packaging/distrobox.sh ubuntu --jobs 4      # librefall-ubuntu-24.04
  packaging/distrobox.sh arch --no-export
  packaging/distrobox.sh fedora-43 --dry-run
  make distrobox DISTRO=arch DISTROBOX_ARGS="--jobs 4"
  distrobox enter librefall-arch -- librefall --version
EOF
}

license () {
	sed -n '5,19p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
}

log () {
	echo "==> [${BOX:-librefall-distrobox}] $*"
}

die () {
	echo "distrobox: $*" >&2
	exit 1
}

# resolve_target <target>
#
# Maps the target onto base image, distribution, release and box name.
resolve_target () {
	if [[ $# -ne 1 ]]
	then
		echo 'resolve_target() requires 1 positional argument' >&2
		echo 'resolve_target <target>' >&2
		exit 1
	fi

	local target="${1}"

	case "${target}" in
		arch|archlinux)
			BASE_IMAGE="docker.io/library/archlinux:latest"
			DISTRO="arch"
			RELEASE="rolling"
			BOX="librefall-arch"
			;;
		ubuntu|ubuntu-*)
			RELEASE="${target#ubuntu}"
			RELEASE="${RELEASE#-}"
			RELEASE="${RELEASE:-${UBUNTU_VERSION}}"
			[[ "${RELEASE}" =~ ^[0-9]+\.[0-9]+$ ]] || die "ubuntu takes a version like 24.04, not '${RELEASE}'"
			BASE_IMAGE="docker.io/library/ubuntu:${RELEASE}"
			DISTRO="ubuntu"
			BOX="librefall-ubuntu-${RELEASE}"
			;;
		fedora|fedora-*)
			RELEASE="${target#fedora}"
			RELEASE="${RELEASE#-}"
			RELEASE="${RELEASE:-${FEDORA_VERSION}}"
			[[ "${RELEASE}" =~ ^[0-9]+$ ]] || die "fedora takes a version like 44, not '${RELEASE}'"
			BASE_IMAGE="registry.fedoraproject.org/fedora:${RELEASE}"
			DISTRO="fedora"
			BOX="librefall-fedora-${RELEASE}"
			;;
		*)
			die "unknown target '${target}'; expected fedora[-NN], ubuntu[-NN.NN] or arch"
			;;
	esac
	if [[ -n "${BOX_NAME}" ]]
	then
		BOX="${BOX_NAME}"
	fi
}

# ════════════════════════════════════════════════════════════════════
# Host side
# ════════════════════════════════════════════════════════════════════

# box_exists <name>
box_exists () {
	local name="${1}"

	distrobox list --no-color 2>/dev/null \
		| awk -F'|' 'NR > 1 { gsub(/^[ \t]+|[ \t]+$/, "", $2); print $2 }' \
		| grep -Fxq -- "${name}"
}

ensure_box () {
	if box_exists "${BOX}"
	then
		log "distrobox exists; reusing it"
		return
	fi
	log "creating distrobox from ${BASE_IMAGE}"
	distrobox create --yes --name "${BOX}" --image "${BASE_IMAGE}" 9>&-
}

# export_binaries
#
# Host wrappers for the box's commands (distrobox-export runs inside the
# box with distrobox's own environment, so it is a separate enter).
export_binaries () {
	local dest="${EXPORT_PATH}"

	if [[ "${EXPORT_BINS}" -ne 1 ]]
	then
		return
	fi
	case "${dest}" in
		"~"/*) dest="${HOME}/${dest#"~/"}" ;;
	esac
	mkdir -p "${dest}"
	log "exporting ${EXPORTED_BINS[*]} to ${dest}"
	# shellcheck disable=SC2016
	distrobox enter "${BOX}" 9>&- -- bash -c '
		dest="$1"; shift
		for b in "$@"
		do
			if [ -x "/usr/bin/${b}" ]
			then
				distrobox-export --bin "/usr/bin/${b}" --export-path "${dest}" \
					>/dev/null || echo "    could not export ${b}" >&2
			fi
		done' _ "${dest}" "${EXPORTED_BINS[@]}"
	case ":${PATH}:" in
		*":${dest}:"*) ;;
		*) echo "    NOTE: ${dest} is not on your PATH" ;;
	esac
}

run_host () {
	local tree="${SRC_ROOT}/build/distrobox/${BOX}"
	local lock="${tree}.lock"
	local -a export_args=()

	command -v distrobox >/dev/null 2>&1 || die "distrobox is not installed"
	command -v rsync >/dev/null 2>&1 || die "rsync is not installed"

	if [[ "${DRY_RUN}" -eq 1 ]]
	then
		echo "box:    ${BOX}"
		echo "image:  ${BASE_IMAGE}"
		echo "distro: ${DISTRO} ${RELEASE}"
		echo "tree:   ${tree}"
		if box_exists "${BOX}"
		then
			echo "state:  box exists; would build in it"
		else
			echo "state:  box missing; would create it"
		fi
		return
	fi

	mkdir -p "${tree}"
	# one build per box at a time; different boxes run side by side
	exec 9>"${lock}"
	flock -n 9 || die "another build of ${BOX} is running (lock: ${lock})"

	ensure_box
	log "syncing sources into ${tree#"${SRC_ROOT}"/}"
	if [[ -n "${LIBREGNUM_DIR}" ]]
	then
		export_args=(--libregnum "${LIBREGNUM_DIR}")
	fi
	"${SRC_ROOT}/packaging/export-sources.sh" "${export_args[@]}" "${tree}"

	# 9>&-: the first enter starts the container, and conmon would keep
	# the lock fd for as long as the box runs
	log "building inside the box"
	distrobox enter "${BOX}" 9>&- -- env -i \
		HOME="${HOME}" \
		USER="${USER:-$(id -un)}" \
		LOGNAME="${LOGNAME:-$(id -un)}" \
		TERM="${TERM:-xterm}" \
		LANG=C.UTF-8 \
		PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin \
		LIBREFALL_DBOX_JOBS="${JOBS}" \
		LIBREFALL_DBOX_FORCE_PACKAGES="${FORCE_PACKAGES}" \
		bash "${tree}/packaging/distrobox.sh" --inside --name "${BOX}" "${TARGET}"

	export_binaries
	log "done: \`distrobox enter ${BOX} -- librefall' runs this build"
	if [[ "${ENTER_AFTER}" -eq 1 ]]
	then
		exec distrobox enter "${BOX}" 9>&-
	fi
}

# ════════════════════════════════════════════════════════════════════
# Box side: runs as the user, from the copy, with sudo for /usr
# ════════════════════════════════════════════════════════════════════

# check_box_matches_target
#
# A box can carry the right name and the wrong image; refuse up front.
check_box_matches_target () {
	local id=""
	local id_like=""
	local version_id=""

	[[ -f /run/.containerenv || -f /.dockerenv ]] \
		|| die "--inside must run inside the distrobox, not on the host"
	# shellcheck source=/dev/null
	id="$(. /etc/os-release && echo "${ID:-}")"
	# shellcheck source=/dev/null
	id_like="$(. /etc/os-release && echo "${ID_LIKE:-}")"
	# shellcheck source=/dev/null
	version_id="$(. /etc/os-release && echo "${VERSION_ID:-}")"

	case "${DISTRO}" in
		fedora)
			[[ "${id}" == "fedora" && "${version_id}" == "${RELEASE}" ]] \
				|| die "${BOX} is ${id} ${version_id}, expected fedora ${RELEASE}"
			;;
		ubuntu)
			[[ "${id}" == "ubuntu" && "${version_id}" == "${RELEASE}" ]] \
				|| die "${BOX} is ${id} ${version_id}, expected ubuntu ${RELEASE}"
			;;
		arch)
			[[ "${id}" == "arch" || " ${id_like} " == *" arch "* ]] \
				|| die "${BOX} is ${id} ${version_id}, expected arch"
			;;
	esac
}

# install_packages <state-dir>
#
# packaging/install-deps.sh (the one package map), stamped with a hash of
# deps.yaml and the installer so a rerun skips it until one changes.
install_packages () {
	local state="${1}"
	local stamp="${state}/packages.stamp"
	local want

	want="$(cat packaging/deps.yaml packaging/install-deps.sh | sha256sum | cut -d' ' -f1)"
	if [[ "${LIBREFALL_DBOX_FORCE_PACKAGES:-0}" != "1" && -f "${stamp}" \
	      && "$(cat "${stamp}")" == "${want}" ]]
	then
		log "system packages: up to date (stamp)"
		return
	fi
	# an Arch box upgrades first: a bare -S against stale databases is a
	# partial upgrade
	if [[ "${DISTRO}" == "arch" ]]
	then
		sudo pacman -Syu --noconfirm
	fi
	log "system packages: packaging/install-deps.sh --yes"
	packaging/install-deps.sh --yes --distro "${DISTRO}"
	echo "${want}" > "${stamp}"
}

# stage_install <stage> <jobs>
#
# make install of librefall and libregnum into a fresh DESTDIR as the user
# (nothing root-owned is left in the tree in $HOME).
stage_install () {
	local stage="${1}"
	local jobs="${2}"
	local libdir

	libdir="/usr/lib64"
	if [[ "${DISTRO}" != "fedora" ]]
	then
		libdir="/usr/lib"
	fi
	rm -rf -- "${stage}"
	mkdir -p "${stage}"
	log "install: staging (LIBDIR=${libdir})"
	make -j"${jobs}" install PREFIX=/usr LIBDIR="${libdir}" DESTDIR="${stage}"
	make -C deps/libregnum install PREFIX=/usr LIBDIR="${libdir}" DESTDIR="${stage}" \
		DEBUG=0 SANITIZE=0 STEAM=0 CAD=0 MCP=0 BUILD_GIR=1 BUILD_EXAMPLES=0 BUILD_TESTS=0
	mkdir -p "${stage}/usr/share/librefall"
	{
		echo "distro=${DISTRO}"
		echo "release=${RELEASE}"
		echo "box=${BOX}"
		echo "arch=$(uname -m)"
		echo "built=$(date -u +%Y-%m-%dT%H:%M:%SZ)"
	} > "${stage}/usr/share/librefall/distrobox-release"
}

# install_stage <stage> <state-dir>
#
# Copy the stage over / and prune what the previous install had and this
# one does not.  Copy first, prune second.
install_stage () {
	local stage="${1}"
	local state="${2}"
	local manifest="/usr/share/librefall/distrobox-manifest"
	local new_manifest="${state}/manifest.new"
	local path

	( cd -- "${stage}" >/dev/null && find . \( -type f -o -type l \) -print0 \
		| sed -z 's|^\.||' | sort -z ) > "${new_manifest}"
	# tar, not cp -a: Arch's /usr/lib64 is a symlink to lib
	log "install: copying into /"
	tar -C "${stage}" -cf - . | sudo tar -C / -xf - --keep-directory-symlink --no-same-owner
	if [[ -f "${manifest}" ]]
	then
		comm -z -23 "${manifest}" "${new_manifest}" \
			| while IFS= read -r -d '' path
			do
				if [[ "${path}" == /* && ( -f "${path}" || -L "${path}" ) ]]
				then
					echo "    pruning ${path}"
					sudo rm -f -- "${path}"
				fi
			done
	fi
	sudo install -D -m 0644 "${new_manifest}" "${manifest}"
	sudo ldconfig
}

run_inside () {
	local tree="${SRC_ROOT}"
	local state="${tree}/.dbox"
	local jobs="${LIBREFALL_DBOX_JOBS:-}"

	if [[ -z "${jobs}" ]]
	then
		jobs="$(nproc)"
	fi
	cd -- "${tree}" >/dev/null
	mkdir -p "${state}"
	check_box_matches_target
	install_packages "${state}"

	log "make -j${jobs} all"
	make -j"${jobs}" all PREFIX=/usr
	stage_install "${state}/stage" "${jobs}"
	install_stage "${state}/stage" "${state}"
	log "installed: $(command -v librefall) -- $(librefall --version)"
}

main () {
	local target_given=0

	while [[ $# -gt 0 ]]
	do
		case "${1}" in
			-h|--help)        usage; exit 0 ;;
			--license)        license; exit 0 ;;
			--name)           BOX_NAME="${2:?--name needs a box name}"; shift ;;
			--jobs)           JOBS="${2:?--jobs needs a number}"; shift ;;
			--libregnum)      LIBREGNUM_DIR="${2:?--libregnum needs a directory}"; shift ;;
			--force-packages) FORCE_PACKAGES=1 ;;
			--enter)          ENTER_AFTER=1 ;;
			--export-path)    EXPORT_PATH="${2:?--export-path needs a directory}"; shift ;;
			--no-export)      EXPORT_BINS=0 ;;
			--dry-run)        DRY_RUN=1 ;;
			--inside)         INSIDE=1 ;;
			-*)               usage >&2; die "unknown option ${1}" ;;
			*)
				[[ "${target_given}" -eq 0 ]] || die "one TARGET only"
				TARGET="${1}"
				target_given=1
				;;
		esac
		shift
	done
	if [[ -n "${JOBS}" && ! "${JOBS}" =~ ^[1-9][0-9]*$ ]]
	then
		die "--jobs takes a positive number, not '${JOBS}'"
	fi

	resolve_target "${TARGET}"
	if [[ "${INSIDE}" -eq 1 ]]
	then
		run_inside
	else
		run_host
	fi
}

main "$@"
