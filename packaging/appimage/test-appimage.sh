#!/bin/bash
# packaging/appimage/test-appimage.sh - smoke-test a built AppImage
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
# Checks an AppImage the way a player would run it, with every XDG
# directory in a temporary home (the user's configuration, saves and
# mods are never read or written):
#
#   * the .sha256 beside it matches;
#   * extracted (--appimage-extract): no bundled library is missing
#     (ldd), and --version, --help, --license, lf-dump --help,
#     librefallctl --version, librefall-mcp --version work;
#   * with game data: --headless answers the bundled librefallctl
#     (info, status) and quits when told;
#   * the bundled data loads: --generate-yaml-config, --list-mods (the
#     example mods, through the bundled Lua backend), --list-saves;
#   * run as an AppImage (FUSE), or with APPIMAGE_EXTRACT_AND_RUN=1 when
#     FUSE is missing: --version;
#   * with game data ($LIBREFALL_ARENA2, never autodetected): a headless
#     --no-window new game for a few hundred frames, plain and with
#     --sandbox.  Without game data that part is skipped and said so.

set -euo pipefail

# a CDPATH in the environment makes `cd DIR` print DIR, which breaks
# every $(cd DIR && pwd) below
unset CDPATH

APPIMAGE=""
FAILED=0

usage () {
	cat <<'EOF'
Usage: packaging/appimage/test-appimage.sh [OPTIONS] FILE.AppImage

Smoke-test a librefall AppImage in a temporary home.  The headless game
run needs LIBREFALL_ARENA2 (the Daggerfall data); without it that check
is skipped.

Options:
  -h, --help    Show this help
  --license     Show the license

Examples:
  packaging/appimage/test-appimage.sh build/appimage/librefall-0.14.0-x86_64.AppImage
  LIBREFALL_ARENA2=~/games/DAGGER/ARENA2 make test-appimage
EOF
}

pass () {
	echo "ok   - $*"
}

fail () {
	echo "FAIL - $*"
	FAILED=$((FAILED + 1))
}

skip () {
	echo "skip - $*"
}

# headless_control <appdir>
#
# M22: `--headless` with its control socket, driven from outside by the
# bundled librefallctl (info, status, quit); the game must end with 0.
headless_control () {
	local root="${1}"
	local pid
	local -i up=0

	"${root}/AppRun" --headless --no-yaml-config --no-c-config --new-game --quick-start \
		--seed 1 --saves-dir "${WORK}/saves" -s control.instance=appimage-test \
		>> "${WORK}/log" 2>&1 &
	pid=$!
	for _ in $(seq 1 300)
	do
		if "${root}/AppRun" librefallctl -i appimage-test -q -T 2 info >> "${WORK}/log" 2>&1
		then
			up=1
			break
		fi
		kill -0 "${pid}" 2> /dev/null || break
		sleep 0.2
	done
	if [[ "${up}" -ne 1 ]]
	then
		kill "${pid}" 2> /dev/null
		wait "${pid}"
		return 1
	fi
	"${root}/AppRun" librefallctl -i appimage-test status >> "${WORK}/log" 2>&1 || { kill "${pid}"; wait "${pid}"; return 1; }
	"${root}/AppRun" librefallctl -i appimage-test quit >> "${WORK}/log" 2>&1 || { kill "${pid}"; wait "${pid}"; return 1; }
	wait "${pid}"
}

# check <description> <command...>
#
# Runs the command with its output in the log; one ok/FAIL line.
check () {
	local what="${1}"

	shift
	if "$@" >> "${WORK}/log" 2>&1
	then
		pass "${what}"
	else
		fail "${what} (exit $?; see ${WORK}/log)"
	fi
}

# output_has <description> <pattern> <command...>
output_has () {
	local what="${1}"
	local pattern="${2}"
	local out

	shift 2
	if out="$("$@" 2>&1)" && grep -Eq -- "${pattern}" <<< "${out}"
	then
		pass "${what}"
	else
		echo "${out}" >> "${WORK}/log"
		fail "${what} (no /${pattern}/; see ${WORK}/log)"
	fi
}

main () {
	local root missing sum_file

	while [[ $# -gt 0 ]]
	do
		case "${1}" in
			-h|--help)  usage; exit 0 ;;
			--license)  sed -n '4,18p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit 0 ;;
			-*)         usage >&2; exit 1 ;;
			*)          APPIMAGE="$(readlink -f -- "${1}")" ;;
		esac
		shift
	done
	[[ -n "${APPIMAGE}" && -f "${APPIMAGE}" ]] || { usage >&2; exit 1; }

	WORK="$(mktemp -d "${TMPDIR:-/tmp}/librefall-appimage-test.XXXXXX")"
	export WORK
	# shellcheck disable=SC2064
	trap "rm -rf -- '${WORK}'" EXIT
	export HOME="${WORK}/home"
	export XDG_CONFIG_HOME="${HOME}/.config" XDG_DATA_HOME="${HOME}/.local/share"
	export XDG_CACHE_HOME="${HOME}/.cache" XDG_STATE_HOME="${HOME}/.local/state"
	# the runtime directory too: the control and MCP sockets, the sandbox's files
	export XDG_RUNTIME_DIR="${WORK}/runtime"
	export LIBREFALL_NO_AUTODETECT=1
	mkdir -p "${XDG_CONFIG_HOME}" "${XDG_DATA_HOME}" "${XDG_CACHE_HOME}" "${XDG_RUNTIME_DIR}"
	chmod 0700 "${XDG_RUNTIME_DIR}"
	unset GOWL_SOCKET SWAYSOCK
	: > "${WORK}/log"
	chmod +x "${APPIMAGE}"

	# --- the checksum ---
	sum_file="${APPIMAGE}.sha256"
	if [[ -f "${sum_file}" ]]
	then
		check "sha256 matches" bash -c "cd '$(dirname -- "${APPIMAGE}")' && sha256sum -c '$(basename -- "${sum_file}")'"
	else
		fail "no ${sum_file}"
	fi

	# --- extracted ---
	( cd -- "${WORK}" && "${APPIMAGE}" --appimage-extract >/dev/null 2>&1 ) \
		|| APPIMAGE_EXTRACT_AND_RUN=1 bash -c "cd '${WORK}' && '${APPIMAGE}' --appimage-extract" >/dev/null 2>&1 \
		|| true
	root="${WORK}/squashfs-root"
	if [[ ! -x "${root}/AppRun" ]]
	then
		fail "--appimage-extract produced no AppRun"
		echo "${FAILED} check(s) failed"
		exit 1
	fi
	pass "--appimage-extract"

	missing="$(for f in "${root}"/usr/bin/* "${root}"/usr/lib/*.so*; do
			file -b "${f}" | grep -q '^ELF' && ldd "${f}" 2>/dev/null | grep 'not found'
		done | sort -u || true)"
	if [[ -z "${missing}" ]]
	then
		pass "no library missing (ldd)"
	else
		echo "${missing}" >> "${WORK}/log"
		fail "libraries missing: ${missing//$'\n'/ }"
	fi

	output_has "--version" '^librefall [0-9]+\.[0-9]+\.[0-9]+' "${root}/AppRun" --version
	output_has "--help (with examples)" 'Examples:' "${root}/AppRun" --help
	output_has "--license" 'GNU Affero General Public License' "${root}/AppRun" --license
	output_has "lf-dump --help" 'lf-dump' "${root}/AppRun" lf-dump --help
	output_has "librefallctl --version" 'librefallctl' "${root}/AppRun" librefallctl --version
	output_has "librefall-mcp --version" 'librefall-mcp' "${root}/AppRun" librefall-mcp --version
	if [[ -x "${root}/usr/bin/librefall-server" ]]
	then
		output_has "librefall-server --version" 'librefall-server' "${root}/AppRun" librefall-server --version
	fi
	output_has "--generate-yaml-config" '^sandbox:' "${root}/AppRun" --generate-yaml-config
	output_has "--list-mods (bundled example mods)" 'example-lua' "${root}/AppRun" --no-yaml-config --no-c-config --list-mods
	output_has "--list-saves" '.' "${root}/AppRun" --no-yaml-config --no-c-config --list-saves --saves-dir "${WORK}/saves"

	# --- as an AppImage ---
	if "${APPIMAGE}" --version > "${WORK}/fuse.out" 2>&1
	then
		output_has "runs mounted (FUSE)" '^librefall ' cat "${WORK}/fuse.out"
	else
		output_has "runs with APPIMAGE_EXTRACT_AND_RUN=1 (no FUSE)" '^librefall ' \
			env APPIMAGE_EXTRACT_AND_RUN=1 "${APPIMAGE}" --version
	fi

	# --- a headless game, plain and sandboxed ---
	if [[ -n "${LIBREFALL_ARENA2:-}" && -d "${LIBREFALL_ARENA2}" ]]
	then
		check "headless new game (--no-window, 300 frames)" \
			"${root}/AppRun" --no-window --no-yaml-config --no-c-config --new-game --quick-start \
			--seed 1 --fixed-dt 0.0166 --frames 300 --saves-dir "${WORK}/saves"
		check "headless new game with --sandbox" \
			"${root}/AppRun" --sandbox --no-window --no-yaml-config --no-c-config --new-game --quick-start \
			--seed 1 --fixed-dt 0.0166 --frames 300 --saves-dir "${WORK}/saves"
		check "--headless driven by librefallctl (info, status, quit)" headless_control "${root}"
	else
		skip "headless new game: set LIBREFALL_ARENA2 to the Daggerfall data"
	fi

	if [[ "${FAILED}" -ne 0 ]]
	then
		echo "--- log ---"
		tail -n 60 "${WORK}/log"
		echo "${FAILED} check(s) failed"
		exit 1
	fi
	echo "all checks passed"
}

main "$@"
