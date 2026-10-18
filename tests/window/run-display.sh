#!/usr/bin/env bash
#
# run-display.sh - run one windowed check on a display that presents frames
#
# Copyright (C) 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# `make test-window` runs every tests/window/*.lua through this wrapper:
#
#   tests/window/run-display.sh MODE COMMAND [ARGS...]
#
# A game window only advances when the compositor presents its frames:
# eglSwapBuffers blocks until it does.  While the GNOME screen shield is
# up (the screen locked or blanked), or the window sits on a hidden
# workspace, nothing is presented, so a windowed check never draws its
# first frame and dies at the timeout.  MODE picks the display:
#
#   host      the session's own display ($WAYLAND_DISPLAY or $DISPLAY)
#   headless  a private headless mutter (Wayland, the real GPU, a virtual
#             monitor of $WINDOW_SIZE) on a private D-Bus session bus;
#             it presents every frame whatever the session's state
#   xvfb      xvfb-run (X11, software GL through llvmpipe: slow)
#   auto      headless when mutter is installed; else host when a
#             display is set and the screen shield is down; else xvfb
#             when xvfb-run is installed; else host
#
# auto prefers the private compositor because the host display starves
# a window it does not show: with the window on another workspace,
# behind other windows or on a hidden output, the session presents no
# frames, eglSwapBuffers blocks and the check freezes until its timeout
# (seen with GNOME and with gowl: full runs on the host lost 1 .. 4 of
# 11 scripts at random steps, the same runs headless lost none).  Use
# host to watch a check in your own session.
#
# run-display.sh --pick prints the mode auto stands for here (headless,
# host or xvfb) and exits: `make test-window` runs one script at a time
# on the host display (windows on one session hide each other) and
# WINDOW_JOBS at once on the private displays.
#
# The exit status is COMMAND's (the headless compositor's own status is
# not used: the command writes its status to a file before mutter quits).
# The headless compositor's log goes to ./mutter.log; the command's output
# reaches this script's stdout and stderr as it happens.

set -o pipefail

# the virtual monitor (and Xvfb screen) size; the window opens inside it
WINDOW_SIZE="${WINDOW_SIZE:-1280x800}"

SELF="$(readlink -f "${BASH_SOURCE[0]}")"

usage () {
	echo 'run-display.sh - run one windowed check on a display that presents frames'
	echo ''
	echo 'run-display.sh MODE COMMAND [ARGS...]'
	echo 'run-display.sh --pick'
	echo '  MODE: auto, host, headless (private mutter), xvfb (xvfb-run)'
	echo '  --pick: print the mode auto picks (headless, host or xvfb) and exit'
	echo ''
	echo 'Environment: WINDOW_SIZE (default 1280x800)'
	echo ''
	echo 'Examples:'
	echo '  tests/window/run-display.sh auto timeout 180 build/release/librefall --new-game'
	echo '  tests/window/run-display.sh headless build/release/librefall --script s.lua'
	echo '  WINDOW_SIZE=1920x1080 tests/window/run-display.sh xvfb build/release/librefall'
	echo '  tests/window/run-display.sh --pick'
	echo ''
	echo 'Options: -h/--help this text, --license the license'
}

license () {
	echo 'run-display.sh is part of librefall.'
	echo 'Copyright (C) 2026 Zach Podbielniak'
	echo 'License: GNU AGPL version 3 or later <https://www.gnu.org/licenses/agpl-3.0.html>'
	echo 'This is free software: you are free to change and redistribute it.'
	echo 'There is NO WARRANTY, to the extent permitted by law.'
}

# true when the GNOME screen shield is up (locked or blanked); false when
# it is down or there is no GNOME screensaver to ask
screen_shield_active () {
	local reply

	if ! command -v gdbus > /dev/null 2>&1
	then
		return 1
	fi
	reply="$(timeout 3 gdbus call --session --dest org.gnome.ScreenSaver \
		--object-path /org/gnome/ScreenSaver \
		--method org.gnome.ScreenSaver.GetActive 2> /dev/null)" || return 1
	[[ "${reply}" == '(true,)' ]]
}

# the mode auto stands for, on stdout, with the reason on stderr
pick_mode () {
	if command -v mutter > /dev/null 2>&1 && command -v dbus-run-session > /dev/null 2>&1
	then
		echo 'headless'
		return 0
	fi
	echo 'run-display: mutter or dbus-run-session is not installed; no private compositor' >&2
	if [[ -n "${WAYLAND_DISPLAY:-}" || -n "${DISPLAY:-}" ]]
	then
		if ! screen_shield_active
		then
			echo 'run-display: using the session display; keep the window visible or it freezes' >&2
			echo 'host'
			return 0
		fi
		echo 'run-display: the screen shield is up, the session presents no frames' >&2
	else
		echo 'run-display: no display in the environment' >&2
	fi
	if command -v xvfb-run > /dev/null 2>&1
	then
		echo 'xvfb'
	else
		echo 'run-display: xvfb-run is not installed either; trying the session display' >&2
		echo 'host'
	fi
}

# inside the headless compositor: run the command on its Wayland socket,
# output to the parent's FIFO, and leave the status in STATUS_FILE
run_child () {
	if [[ $# -lt 4 ]]
	then
		echo 'run_child() requires 4 or more positional arguments'
		echo 'run_child <status-file> <output-fifo> <socket> <command> [args...]'
		exit 2
	fi

	local status_file="${1}"
	local output="${2}"
	local socket="${3}"
	local status
	shift 3

	exec > "${output}" 2>&1
	unset DISPLAY
	export WAYLAND_DISPLAY="${socket}"
	export XDG_SESSION_TYPE='wayland'
	"$@"
	status=$?
	echo "${status}" > "${status_file}"
	exit "${status}"
}

# a private headless mutter on a private session bus runs the command
run_headless () {
	local work
	local status
	local relay

	work="$(mktemp -d)" || return 1
	mkfifo "${work}/output" || { rm -rf "${work}"; return 1; }

	# the command's output is relayed live; the compositor's goes to a log
	cat "${work}/output" &
	relay=$!
	dbus-run-session -- mutter --headless --wayland --no-x11 \
		--virtual-monitor "${WINDOW_SIZE}" \
		--wayland-display "librefall-window-$$" \
		-- "${SELF}" --child "${work}/status" "${work}/output" "librefall-window-$$" "$@" \
		> mutter.log 2>&1
	# a compositor that failed before starting the child leaves the relay
	# waiting for a writer: open the FIFO once so it ends (bounded, in case
	# the relay already ended)
	if [[ ! -s "${work}/status" ]]
	then
		timeout 2 tee "${work}/output" < /dev/null > /dev/null
	fi
	wait "${relay}"

	if [[ -s "${work}/status" ]]
	then
		status="$(< "${work}/status")"
	else
		echo 'run-display: the headless compositor did not run the command; mutter.log:' >&2
		tail -n 20 mutter.log >&2
		status=1
	fi
	rm -rf "${work}"
	return "${status}"
}

main () {
	if [[ $# -ge 1 && ( "${1}" == '-h' || "${1}" == '--help' ) ]]
	then
		usage
		exit 0
	fi
	if [[ $# -ge 1 && "${1}" == '--license' ]]
	then
		license
		exit 0
	fi
	if [[ $# -ge 1 && "${1}" == '--pick' ]]
	then
		pick_mode 2> /dev/null
		exit 0
	fi
	if [[ $# -ge 1 && "${1}" == '--child' ]]
	then
		shift
		run_child "$@"
	fi
	if [[ $# -lt 2 ]]
	then
		usage >&2
		exit 2
	fi

	local mode="${1}"
	shift

	if [[ "${mode}" == 'auto' ]]
	then
		mode="$(pick_mode)"
	fi
	echo "run-display: ${mode} display" >&2
	case "${mode}" in
	host)
		"$@"
		;;
	headless)
		run_headless "$@"
		;;
	xvfb)
		env -u WAYLAND_DISPLAY XDG_SESSION_TYPE=x11 \
			xvfb-run -a -s "-screen 0 ${WINDOW_SIZE}x24" "$@"
		;;
	*)
		echo "run-display: unknown mode '${mode}' (auto, host, headless, xvfb)" >&2
		exit 2
		;;
	esac
}

main "$@"
