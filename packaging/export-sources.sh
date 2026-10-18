#!/bin/bash
# packaging/export-sources.sh - a sources-only copy of the checkout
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
# The distrobox, AppImage and container builds never build in the
# checkout: objects linked against another distribution's libraries would
# overwrite the host's, and a host .o, .d or .pc in their tree would leak
# the host's paths into theirs.  They build in a copy that holds only the
# sources: the files git tracks (and untracked files git does not
# ignore) in librefall and, recursively, in libregnum and its
# submodules.  Submodule checkouts that are symlinks (libregnum
# worktrees sharing their deps) are followed.  A rerun copies only what
# changed (rsync --checksum, so make stays incremental) and removes files
# that are no longer sources.

set -euo pipefail

# a CDPATH in the environment makes `cd DIR` print DIR, which breaks
# every $(cd DIR && pwd) below
unset CDPATH

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" >/dev/null && pwd)"
SRC_ROOT="$(cd -- "${SCRIPT_DIR}/.." >/dev/null && pwd)"

LIBREGNUM_DIR=""
LIST_ONLY=0
DEST=""

usage () {
	cat <<'EOF'
Usage: packaging/export-sources.sh [OPTIONS] DEST

Copy the sources of librefall and libregnum (with its submodules) into
DEST, or update a previous copy: only tracked and untracked-but-not-
ignored files, never build outputs.  libregnum lands in DEST/deps/libregnum.

Options:
  --libregnum DIR   The libregnum tree to copy (default: deps/libregnum,
                    or $LIBREGNUM_DIR); a worktree with symlinked deps works
  --list            Print the DEST-relative file list instead of copying
  -h, --help        Show this help
  --license         Show the license

Examples:
  packaging/export-sources.sh build/appimage/src
  packaging/export-sources.sh --libregnum trees/my-lrg build/container/src
  packaging/export-sources.sh --list . | wc -l
EOF
}

license () {
	sed -n '4,18p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
}

die () {
	echo "export-sources: $*" >&2
	exit 1
}

# list_repo <repo-dir> <prefix>
#
# Prints (NUL-separated) "<prefix><path>" for every tracked and
# untracked-not-ignored file of the git repository at <repo-dir>, and
# recurses into its checked-out submodules (gitlinks), following
# symlinked checkouts.
list_repo () {
	if [[ $# -ne 2 ]]
	then
		echo 'list_repo() requires 2 positional arguments' >&2
		echo 'list_repo <repo-dir> <prefix>' >&2
		exit 1
	fi

	local dir="${1}"
	local prefix="${2}"
	local info path mode sub

	# tracked files; gitlinks (mode 160000) are submodules
	while IFS= read -r -d '' info
	do
		mode="${info%% *}"
		path="${info#*$'\t'}"
		if [[ "${mode}" == "160000" ]]
		then
			sub="$(cd -P -- "${dir}/${path}" 2>/dev/null && pwd || true)"
			if [[ -n "${sub}" && -e "${sub}/.git" ]]
			then
				list_repo "${sub}" "${prefix}${path}/"
			fi
			continue
		fi
		if [[ -e "${dir}/${path}" || -L "${dir}/${path}" ]]
		then
			printf '%s\0' "${prefix}${path}"
		fi
	done < <(git -C "${dir}" ls-files -s -z)

	# new files not committed yet still build
	while IFS= read -r -d '' path
	do
		if [[ -f "${dir}/${path}" ]]
		then
			printf '%s\0' "${prefix}${path}"
		fi
	done < <(git -C "${dir}" ls-files -z --others --exclude-standard)
}

# sync_repo <repo-dir> <prefix> <dest> <list-file>
#
# Copies one repository's part of the list (paths under <prefix>) from
# <repo-dir> into <dest>/<prefix>.  Content is compared, times are not
# copied: a changed file lands with the current time so make rebuilds
# what depends on it, an unchanged one keeps its time.
sync_repo () {
	local dir="${1}"
	local prefix="${2}"
	local dest="${3}"
	local list="${4}"
	local part

	part="$(mktemp)"
	tr '\0' '\n' < "${list}" \
		| awk -v p="${prefix}" 'p == "" || index($0, p) == 1 { print substr($0, length(p) + 1) }' \
		| tr '\n' '\0' > "${part}"
	mkdir -p "${dest}/${prefix}"
	rsync -rlpD --copy-unsafe-links --checksum --from0 --files-from="${part}" \
		"${dir}/" "${dest}/${prefix}"
	rm -f -- "${part}"
}

main () {
	local list old_list path lrg_list

	while [[ $# -gt 0 ]]
	do
		case "${1}" in
			-h|--help)    usage; exit 0 ;;
			--license)    license; exit 0 ;;
			--libregnum)  LIBREGNUM_DIR="${2:?--libregnum needs a directory}"; shift ;;
			--list)       LIST_ONLY=1 ;;
			-*)           usage >&2; die "unknown option '${1}'" ;;
			*)
				[[ -z "${DEST}" ]] || die "one DEST only"
				DEST="${1}"
				;;
		esac
		shift
	done
	[[ -n "${DEST}" ]] || { usage >&2; exit 1; }

	if [[ -z "${LIBREGNUM_DIR}" ]]
	then
		LIBREGNUM_DIR="${SRC_ROOT}/deps/libregnum"
	fi
	LIBREGNUM_DIR="$(cd -P -- "${LIBREGNUM_DIR}" && pwd)" \
		|| die "no libregnum at ${LIBREGNUM_DIR}"
	[[ -f "${LIBREGNUM_DIR}/Makefile" ]] \
		|| die "${LIBREGNUM_DIR} is empty: git submodule update --init --recursive, or pass --libregnum"

	list="$(mktemp)"
	lrg_list="$(mktemp)"
	# shellcheck disable=SC2064
	trap "rm -f -- '${list}' '${lrg_list}'" EXIT

	# librefall without its libregnum gitlink, then libregnum under deps/
	list_repo "${SRC_ROOT}" "" \
		| tr '\0' '\n' | grep -v '^deps/libregnum/' | grep -v '^trees/' \
		| tr '\n' '\0' > "${list}"
	list_repo "${LIBREGNUM_DIR}" "deps/libregnum/" > "${lrg_list}"
	cat "${lrg_list}" >> "${list}"

	if [[ "${LIST_ONLY}" -eq 1 ]]
	then
		tr '\0' '\n' < "${list}" | sort -u
		return 0
	fi

	command -v rsync >/dev/null 2>&1 || die "rsync is not installed"
	mkdir -p "${DEST}"
	DEST="$(cd -P -- "${DEST}" && pwd)"
	# inside the checkout only under build/ (ignored, never re-exported)
	if [[ "${DEST}/" == "${SRC_ROOT}/"* && "${DEST}/" != "${SRC_ROOT}/build/"* ]]
	then
		die "DEST inside the checkout must be under build/"
	fi

	sync_repo "${SRC_ROOT}" "" "${DEST}" <(tr '\0' '\n' < "${list}" | grep -v '^deps/libregnum/' | tr '\n' '\0')
	sync_repo "${LIBREGNUM_DIR}" "deps/libregnum/" "${DEST}" "${lrg_list}"

	# files copied last time that are no longer sources go; only regular
	# files and links from our own list, never build outputs
	old_list="${DEST}/.export-sources.list"
	tr '\0' '\n' < "${list}" | sort -u > "${old_list}.new"
	if [[ -f "${old_list}" ]]
	then
		comm -23 "${old_list}" "${old_list}.new" | while IFS= read -r path
		do
			if [[ -f "${DEST}/${path}" || -L "${DEST}/${path}" ]]
			then
				rm -f -- "${DEST:?}/${path}"
			fi
		done
	fi
	mv -f "${old_list}.new" "${old_list}"
}

main "$@"
