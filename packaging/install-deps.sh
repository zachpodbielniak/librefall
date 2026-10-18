#!/bin/bash
# packaging/install-deps.sh - install (or print) librefall's build packages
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
# Reads packaging/deps.yaml (the one package map), detects Fedora, Arch or
# Ubuntu/Debian from /etc/os-release and installs the packages with the
# distribution's package manager.  On an image-based host (rpm-ostree /
# bootc: /run/ostree-booted outside a container) it never installs:
# packages belong in the image build, so it prints the list instead.
# `make install-deps` runs it; the distrobox, AppImage and container
# builds run it inside their containers.

set -euo pipefail

# a CDPATH in the environment makes `cd DIR` print DIR, which breaks
# every $(cd DIR && pwd) below
unset CDPATH

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" >/dev/null && pwd)"
DEPS_FILE="${LIBREFALL_DEPS_FILE:-${SCRIPT_DIR}/deps.yaml}"

MODE="install"
DISTRO=""
KINDS="required recommended optional"
SELECTED_GROUPS=""
ASSUME_YES=0
ORG_FILES=()

usage () {
	cat <<'EOF'
Usage: packaging/install-deps.sh [OPTIONS]

Install the packages librefall needs to build and run, read from
packaging/deps.yaml, with the distribution's package manager (dnf,
pacman or apt-get).  On an image-based host (Fedora Atomic, Immutablue,
bootc) nothing is installed: the list is printed for the image build.

Options:
  --print           Print the package list (one line) and exit
  --dry-run         Print the install command instead of running it
  --org             Print the org-mode package table for all distros
  --write-org FILE  Replace the table between the "# BEGIN deps.yaml" and
                    "# END deps.yaml" lines of FILE (make regen-deps)
  --distro NAME     fedora, arch or ubuntu (default: /etc/os-release;
                    Debian and Ubuntu derivatives map to ubuntu, Arch
                    derivatives to arch)
  --minimal         Only the required groups (no Wayland, sound,
                    scripting, .dfmod, VR, bubblewrap)
  --dev             Also the test and sanitizer groups
  --groups A,B,...  Exactly these groups (deps.yaml ids), whatever their kind
  -y, --yes         Do not ask the package manager for confirmation
  -h, --help        Show this help
  --license         Show the license

Examples:
  packaging/install-deps.sh --print
  packaging/install-deps.sh --distro arch --print --minimal
  packaging/install-deps.sh --dry-run --dev
  packaging/install-deps.sh --print --groups toolchain,glib,scripting-lua
  packaging/install-deps.sh --write-org README.org
  packaging/install-deps.sh --yes              # inside a container or box
  make install-deps ARGS=--print
EOF
}

license () {
	cat <<'EOF'
librefall install-deps.sh
Copyright (C) 2026 Zach Podbielniak

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU Affero General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU Affero General Public License for more details.

You should have received a copy of the GNU Affero General Public License
along with this program.  If not, see <https://www.gnu.org/licenses/>.
EOF
}

die () {
	echo "install-deps: $*" >&2
	exit 1
}

# deps_records
#
# Prints one tab-separated record per group of deps.yaml:
#   id <TAB> kind <TAB> purpose <TAB> fedora <TAB> arch <TAB> ubuntu
# The file's shape is fixed (see its header), so awk reads it before any
# YAML tool exists on a fresh box.
deps_records () {
	[[ -r "${DEPS_FILE}" ]] || die "cannot read ${DEPS_FILE}"
	awk '
		function unquote(s) {
			sub(/^[ \t]+/, "", s)
			sub(/[ \t]+$/, "", s)
			if (s ~ /^".*"$/)
				s = substr(s, 2, length(s) - 2)
			return s
		}
		function flush() {
			if (id != "")
				printf "%s\t%s\t%s\t%s\t%s\t%s\n", id, f["kind"], f["purpose"], f["fedora"], f["arch"], f["ubuntu"]
			id = ""
			delete f
		}
		/^[ \t]*#/ || /^[ \t]*$/ { next }
		/^groups:/ { in_groups = 1; next }
		in_groups && /^  [a-z0-9-]+:[ \t]*$/ {
			flush()
			id = $1
			sub(/:$/, "", id)
			next
		}
		in_groups && /^    [a-z]+:/ {
			key = $1
			sub(/:$/, "", key)
			value = $0
			sub(/^    [a-z]+:/, "", value)
			f[key] = unquote(value)
			next
		}
		END { flush() }
	' "${DEPS_FILE}"
}

# detect_distro
#
# fedora, arch or ubuntu from /etc/os-release (ID, then ID_LIKE).
detect_distro () {
	local id=""
	local id_like=""

	[[ -r /etc/os-release ]] || die "no /etc/os-release; pass --distro"
	# shellcheck source=/dev/null
	id="$(. /etc/os-release && echo "${ID:-}")"
	# shellcheck source=/dev/null
	id_like="$(. /etc/os-release && echo "${ID_LIKE:-}")"

	case " ${id} ${id_like} " in
		*" fedora "*)                     echo fedora ;;
		*" arch "*)                       echo arch ;;
		*" ubuntu "*|*" debian "*)        echo ubuntu ;;
		*) die "unsupported distribution '${id}' (ID_LIKE '${id_like}'); pass --distro" ;;
	esac
}

# in_container
#
# True inside podman, docker, toolbox or distrobox containers.
in_container () {
	[[ -f /run/.containerenv || -f /.dockerenv || -n "${container:-}" ]]
}

# is_image_based_host
#
# True on rpm-ostree / bootc hosts (Fedora Atomic, Immutablue, Hyacinth
# Macaw): their /usr is the image's, so packages go into the image build.
is_image_based_host () {
	if in_container
	then
		return 1
	fi
	[[ -e /run/ostree-booted ]]
}

# packages_for <distro>
#
# The packages of the selected kinds, in deps.yaml order, deduplicated.
packages_for () {
	if [[ $# -ne 1 ]]
	then
		echo 'packages_for() requires 1 positional argument' >&2
		echo 'packages_for <distro>' >&2
		exit 1
	fi

	local distro="${1}"
	local column=4
	local id kind purpose fedora arch ubuntu
	local -a out=()
	local -A seen=()
	local pkg list

	case "${distro}" in
		fedora) column=4 ;;
		arch)   column=5 ;;
		ubuntu) column=6 ;;
		*) die "unknown distro '${distro}'" ;;
	esac

	while IFS=$'\t' read -r id kind purpose fedora arch ubuntu
	do
		: "${purpose}"
		if [[ -n "${SELECTED_GROUPS}" ]]
		then
			if [[ ",${SELECTED_GROUPS}," != *",${id},"* ]]
			then
				continue
			fi
		elif [[ " ${KINDS} " != *" ${kind} "* ]]
		then
			continue
		fi
		case "${column}" in
			4) list="${fedora}" ;;
			5) list="${arch}" ;;
			*) list="${ubuntu}" ;;
		esac
		for pkg in ${list}
		do
			if [[ -z "${seen[${pkg}]:-}" ]]
			then
				seen["${pkg}"]=1
				out+=("${pkg}")
			fi
		done
	done < <(deps_records)

	echo "${out[*]}"
}

# print_org
#
# The org table README.org and docs/building.org carry (make regen-deps).
print_org () {
	local id kind purpose fedora arch ubuntu

	echo "| Purpose | Kind | Fedora | Arch | Ubuntu / Debian |"
	echo "|---------+------+--------+------+-----------------|"
	while IFS=$'\t' read -r id kind purpose fedora arch ubuntu
	do
		: "${id}"
		printf '| %s | %s | %s | %s | %s |\n' "${purpose}" "${kind}" \
			"${fedora:+=${fedora}=}" "${arch:+=${arch}=}" "${ubuntu:+=${ubuntu}=}"
	done < <(deps_records)
}

# write_org <file>
#
# Splices the current table into <file> between its marker lines (kept),
# through a temporary file so a failure leaves the file as it was.
write_org () {
	local file="${1}"
	local table tmp

	[[ -f "${file}" ]] || die "no ${file}"
	if ! grep -q '^# BEGIN deps.yaml' "${file}" || ! grep -q '^# END deps.yaml' "${file}"
	then
		die "${file} has no '# BEGIN deps.yaml' / '# END deps.yaml' lines"
	fi
	table="$(mktemp)"
	tmp="$(mktemp)"
	print_org > "${table}"
	awk -v table="${table}" '
		/^# BEGIN deps.yaml/ { print; while ((getline line < table) > 0) print line; skip = 1; next }
		/^# END deps.yaml/ { skip = 0 }
		!skip { print }
	' "${file}" > "${tmp}"
	cat "${tmp}" > "${file}"
	rm -f -- "${table}" "${tmp}"
}

# install_command <distro> <packages...>
#
# Prints the install command, one word per line (so callers can build an
# array without word-splitting surprises).
install_command () {
	local distro="${1}"
	local sudo_cmd=()

	shift
	if [[ "$(id -u)" -ne 0 ]]
	then
		command -v sudo >/dev/null 2>&1 || die "not root and no sudo"
		sudo_cmd=(sudo)
	fi
	case "${distro}" in
		fedora)
			printf '%s\n' "${sudo_cmd[@]}" dnf install
			[[ "${ASSUME_YES}" -eq 1 ]] && echo "-y"
			;;
		arch)
			printf '%s\n' "${sudo_cmd[@]}" pacman -S --needed
			[[ "${ASSUME_YES}" -eq 1 ]] && echo "--noconfirm"
			;;
		ubuntu)
			printf '%s\n' "${sudo_cmd[@]}" env DEBIAN_FRONTEND=noninteractive apt-get install --no-install-recommends
			[[ "${ASSUME_YES}" -eq 1 ]] && echo "-y"
			;;
	esac
	printf '%s\n' "$@"
}

main () {
	local packages
	local -a pkg_words=()
	local -a cmd=()

	while [[ $# -gt 0 ]]
	do
		case "${1}" in
			-h|--help)   usage; exit 0 ;;
			--license)   license; exit 0 ;;
			--print)     MODE="print" ;;
			--dry-run)   MODE="dry-run" ;;
			--org)       MODE="org" ;;
			--write-org) MODE="write-org"; ORG_FILES+=("${2:?--write-org needs a file}"); shift ;;
			--distro)    DISTRO="${2:?--distro needs fedora, arch or ubuntu}"; shift ;;
			--minimal)   KINDS="required" ;;
			--dev)       KINDS="${KINDS} dev" ;;
			--groups)    SELECTED_GROUPS="${2:?--groups needs a comma separated list}"; shift ;;
			-y|--yes)    ASSUME_YES=1 ;;
			*)           usage >&2; die "unknown option '${1}'" ;;
		esac
		shift
	done

	if [[ "${MODE}" == "org" ]]
	then
		print_org
		return 0
	fi
	if [[ "${MODE}" == "write-org" ]]
	then
		local file
		for file in "${ORG_FILES[@]}"
		do
			write_org "${file}"
		done
		return 0
	fi

	if [[ -z "${DISTRO}" ]]
	then
		DISTRO="$(detect_distro)"
	fi
	case "${DISTRO}" in
		fedora|arch|ubuntu) ;;
		debian) DISTRO="ubuntu" ;;
		*) die "--distro takes fedora, arch or ubuntu, not '${DISTRO}'" ;;
	esac

	if [[ -n "${SELECTED_GROUPS}" ]]
	then
		local known group
		known=",$(deps_records | cut -f1 | paste -sd, -),"
		for group in ${SELECTED_GROUPS//,/ }
		do
			[[ "${known}" == *",${group},"* ]] || die "unknown group '${group}' (see ${DEPS_FILE})"
		done
	fi

	packages="$(packages_for "${DISTRO}")"
	read -r -a pkg_words <<< "${packages}"

	if [[ "${MODE}" == "print" ]]
	then
		echo "${packages}"
		return 0
	fi

	if [[ "${MODE}" == "install" ]] && is_image_based_host
	then
		echo "install-deps: this is an image-based host (/run/ostree-booted); nothing is installed."
		echo "install-deps: add these ${DISTRO} packages to the image build (or use a distrobox):"
		echo "${packages}"
		return 0
	fi

	mapfile -t cmd < <(install_command "${DISTRO}" "${pkg_words[@]}")
	if [[ "${MODE}" == "dry-run" ]]
	then
		echo "${cmd[*]}"
		return 0
	fi

	if [[ "${DISTRO}" == "ubuntu" ]]
	then
		if [[ "$(id -u)" -ne 0 ]]
		then
			sudo env DEBIAN_FRONTEND=noninteractive apt-get update
		else
			env DEBIAN_FRONTEND=noninteractive apt-get update
		fi
	fi
	"${cmd[@]}"
}

main "$@"
