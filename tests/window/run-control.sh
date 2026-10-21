#!/usr/bin/env bash
#
# run-control.sh - a windowed game with the control socket, driven by librefallctl
#
# Copyright (C) 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# M22 (U22.1).  Starts `librefall` windowed with control.enabled on the
# display run-display.sh gives (a private headless mutter by default),
# then drives it from outside over its socket with librefallctl, as an
# agent or a multibox layout would: status, a walk, the window commands,
# screenshots of the window at each step, autoplay, a save and quit.  The
# PNGs land in SHOTS/m22-control/ for a person to look at.
#
#   tests/window/run-control.sh SHOTS MODE -- LIBREFALL [ARGS...]
#
# Exit status: 0 when every step passed, 1 when one failed (the step is
# printed), 2 on usage.

set -o pipefail

SELF_DIR="$(CDPATH="" cd -- "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# lf_isolate_env
# shellcheck source=tests/isolate-env.sh
source "${SELF_DIR}/../isolate-env.sh"

usage () {
	echo 'run-control.sh - a windowed game with the control socket, driven by librefallctl'
	echo ''
	echo 'run-control.sh SHOTS MODE -- LIBREFALL [ARGS...]'
	echo '  SHOTS  screenshot root (the PNGs go to SHOTS/m22-control/)'
	echo '  MODE   run-display.sh mode: auto, host, headless, xvfb'
	echo ''
	echo 'Examples:'
	echo "  tests/window/run-control.sh build/release/screenshots headless -- \\"
	echo '      build/release/librefall --no-sound --no-yaml-config --no-c-config --no-mods --seed 1'
	echo ''
	echo 'Options: -h/--help this text, --license the license'
}

license () {
	echo 'run-control.sh is part of librefall.'
	echo 'Copyright (C) 2026 Zach Podbielniak'
	echo 'License: GNU AGPL version 3 or later <https://www.gnu.org/licenses/agpl-3.0.html>'
}

# the inner part: runs on the display, inside run-display.sh
drive () {
	local shots="${1}"
	shift
	local game="${1}"
	local ctl
	ctl="$(dirname -- "${game}")/librefallctl"
	local saves
	saves="$(mktemp -d)"
	local log="${shots}/game.log"
	local pid
	local -i failed=0

	step () {
		local name="${1}"
		shift
		echo "== ${name}: librefallctl $*"
		if ! "${ctl}" -i m22-control "$@"
		then
			echo "FAILED: ${name}"
			failed=1
		fi
	}

	shot () {
		step "shot ${1}" screenshot "${shots}/${1}.png"
	}

	"$@" --new-game --quick-start --saves-dir "${saves}" -s control.enabled=true \
		-s control.instance=m22-control > "${log}" 2>&1 &
	pid=$!
	for _ in $(seq 1 600)
	do
		"${ctl}" -i m22-control -q -T 2 info > /dev/null 2>&1 && break
		sleep 0.2
	done

	step status status
	shot 01-start
	# the quick start's message boxes hold the game, as for a player: close them
	while "${ctl}" -i m22-control -q answer -1 > /dev/null 2>&1
	do
		sleep 0.3
	done
	step window-info window info
	step window-title window title 'librefall: box 1'
	step window-geometry window geometry 0 0 1024 640
	step window-focus window focus
	shot 02-geometry
	step look look 90 0
	step walk move forward 1.5 run=true
	shot 03-walked
	step nearby nearby 20
	step autoplay-start autoplay start hunt radius=15
	sleep 6
	step autoplay-status autoplay status
	shot 04-autoplay
	step autoplay-stop autoplay stop
	step save save m22-control
	step quit quit
	wait "${pid}"
	rm -rf -- "${saves}"
	return "${failed}"
}

main () {
	if [[ "${1:-}" == "-h" || "${1:-}" == "--help" ]]
	then
		usage
		exit 0
	fi
	if [[ "${1:-}" == "--license" ]]
	then
		license
		exit 0
	fi
	if [[ "${1:-}" == "--drive" ]]
	then
		shift
		drive "$@"
		exit $?
	fi
	if [[ $# -lt 4 || "${3}" != "--" ]]
	then
		usage >&2
		exit 2
	fi

	local shots="${1}/m22-control"
	local mode="${2}"
	shift 3
	mkdir -p -- "${shots}"
	shots="$(CDPATH="" cd -- "${shots}" && pwd)"
	export GIO_USE_PROXY_RESOLVER=dummy
	# never the user's configuration, data, caches, state or runtime
	# directory (the socket, instance m22-control, goes there too)
	local home
	home="$(mktemp -d)"
	lf_isolate_env "${home}" || return 1
	"${SELF_DIR}/run-display.sh" "${mode}" "${SELF_DIR}/run-control.sh" --drive "${shots}" "$@"
	local status=$?
	lf_isolate_cleanup "${home}"
	return "${status}"
}

main "$@"
