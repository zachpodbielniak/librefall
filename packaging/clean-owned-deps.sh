#!/usr/bin/env bash
# packaging/clean-owned-deps.sh - make clean in the submodules we maintain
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
# Walks .gitmodules from the repository root.  Each submodule whose remote
# is one we will update gets `make clean`, then the walk continues into
# that submodule.  Third-party remotes are not cleaned and not entered, so
# a maintained project nested only under raylib, Steamworks, manifold or
# solvespace is left alone.  `make clean` runs with a default make: the
# parent invocation's DEBUG and jobserver are not forwarded, so the trees
# removed are the ones a following `make all` rebuilds.

set -euo pipefail

MAKE="${MAKE:-make}"
PRINT=0
ROOT=""

usage () {
	cat <<'EOF'
Usage: packaging/clean-owned-deps.sh [--print] [--root DIR]

Run `make clean` in every checked-out submodule we maintain, and in the
maintained submodules of those, so the next `make all` rebuilds them.
A submodule with no Makefile is skipped.

A maintained remote is git.podbielniak.com, git-ssh.podbielniak.com,
gitlab.com/zachpodbielniak or gitlab.com/copyleft-games.  Other remotes
(raylib and its libraries, the Steamworks SDK, manifold, solvespace) are
left built.

Options:
  --print       List the maintained submodule paths, one per line, and
                do not run make
  --root DIR    Walk DIR instead of this repository
  -h, --help    Show this help
  --license     Show the license

Examples:
  packaging/clean-owned-deps.sh --print
  packaging/clean-owned-deps.sh
  packaging/clean-owned-deps.sh --root /tmp/fixture --print
  make clean-all
EOF
}

license () {
	cat <<'EOF'
Copyright (C) 2026 Zach Podbielniak
SPDX-License-Identifier: AGPL-3.0-or-later

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU Affero General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.
EOF
}

# True when $1 is a remote we will update.
owned_url () {
	local url="$1"
	local host=""
	local path=""

	url="${url%.git}"
	url="${url%/}"
	if [[ "$url" =~ ^[a-zA-Z][a-zA-Z0-9+.-]*://([^/]+)/(.+)$ ]]; then
		host="${BASH_REMATCH[1]}"
		path="${BASH_REMATCH[2]}"
		host="${host#*@}"
		host="${host%%:*}"
	elif [[ "$url" =~ ^([^@/[:space:]]+@)?([^:/[:space:]]+):(.+)$ ]]; then
		host="${BASH_REMATCH[2]}"
		path="${BASH_REMATCH[3]}"
	else
		return 1
	fi

	case "$host" in
	git.podbielniak.com|git-ssh.podbielniak.com)
		return 0
		;;
	gitlab.com)
		case "$path" in
		zachpodbielniak/*|copyleft-games/*)
			return 0
			;;
		esac
		;;
	esac
	return 1
}

# Print "path<TAB>url" for each submodule record in $1.
parse_gitmodules () {
	local file="$1"
	local line=""
	local path=""
	local url=""
	local value=""

	while IFS= read -r line || [[ -n "$line" ]]; do
		line="${line%$'\r'}"
		if [[ "$line" =~ ^\[submodule[[:space:]] ]]; then
			if [[ -n "$path" && -n "$url" ]]; then
				printf '%s\t%s\n' "$path" "$url"
			fi
			path=""
			url=""
			continue
		fi
		if [[ "$line" =~ ^[[:space:]]*path[[:space:]]*=[[:space:]]*(.*)$ ]]; then
			value="${BASH_REMATCH[1]}"
			value="${value#"${value%%[![:space:]]*}"}"
			value="${value%"${value##*[![:space:]]}"}"
			path="$value"
		elif [[ "$line" =~ ^[[:space:]]*url[[:space:]]*=[[:space:]]*(.*)$ ]]; then
			value="${BASH_REMATCH[1]}"
			value="${value#"${value%%[![:space:]]*}"}"
			value="${value%"${value##*[![:space:]]}"}"
			url="$value"
		fi
	done < "$file"
	if [[ -n "$path" && -n "$url" ]]; then
		printf '%s\t%s\n' "$path" "$url"
	fi
}

# Default make, not the parent's DEBUG or jobserver.  A forwarded DEBUG=1
# would clean yaml-glib's debug tree and leave the release tree `make all`
# rebuilds.
run_clean () {
	local dir="$1"

	(
		unset MAKEFLAGS MFLAGS MAKEOVERRIDES DEBUG ASAN UBSAN SANITIZE
		"$MAKE" -C "$dir" clean
	)
}

# $1 is the directory to read .gitmodules from.  $2 is its path relative
# to the walk root (empty at the top).
walk () {
	local root="$1"
	local prefix="$2"
	local gm="$root/.gitmodules"
	local path=""
	local url=""
	local rel=""
	local dir=""

	if [[ ! -f "$gm" ]]; then
		return 0
	fi
	while IFS=$'\t' read -r path url; do
		if [[ -z "$path" ]]; then
			continue
		fi
		if ! owned_url "$url"; then
			continue
		fi
		if [[ -n "$prefix" ]]; then
			rel="$prefix/$path"
		else
			rel="$path"
		fi
		dir="$root/$path"
		if [[ "$PRINT" -eq 1 ]]; then
			printf '%s\n' "$rel"
		elif [[ -f "$dir/Makefile" || -f "$dir/makefile" || -f "$dir/GNUmakefile" ]]; then
			printf '  CLEAN   %s\n' "$rel"
			run_clean "$dir"
		else
			printf '  SKIP    %s (no Makefile)\n' "$rel" >&2
		fi
		if [[ -d "$dir" ]]; then
			walk "$dir" "$rel"
		fi
	done < <(parse_gitmodules "$gm")
}

while [[ $# -gt 0 ]]; do
	case "$1" in
	--print)
		PRINT=1
		;;
	--root)
		if [[ $# -lt 2 ]]; then
			echo "clean-owned-deps.sh: --root needs a directory" >&2
			exit 2
		fi
		ROOT="$2"
		shift
		;;
	-h|--help)
		usage
		exit 0
		;;
	--license)
		license
		exit 0
		;;
	*)
		echo "clean-owned-deps.sh: unknown argument: $1" >&2
		usage >&2
		exit 2
		;;
	esac
	shift
done

if [[ -z "$ROOT" ]]; then
	ROOT="$(unset CDPATH; cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
fi
if [[ ! -d "$ROOT" ]]; then
	echo "clean-owned-deps.sh: not a directory: $ROOT" >&2
	exit 2
fi

walk "$ROOT" ""
