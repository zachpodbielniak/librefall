#!/usr/bin/env bash
#
# run-window.sh - run one tests/window/*.lua script for make test-window
#
# Copyright (C) 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# `make test-window` hands every window script to tests/run-parallel.sh,
# which runs this wrapper per script in fresh XDG and saves directories:
#
#   tests/window/run-window.sh SHOTS MODE TIMEOUT START SCRIPT -- LIBREFALL [ARGS...]
#
# The script's screenshots go to SHOTS/<script name>/ (emptied first;
# lf.test.screenshot writes into the working directory, so the game runs
# there); the game starts with START (e.g. "--new-game --quick-start"),
# or with the flags of the script's "-- window-start: FLAGS" header line
# when it has one (empty: the intro and the title), on a private display of
# the size its "-- window-size: WxH" line names (else run-display.sh's
# WINDOW_SIZE); the run goes through
# tests/window/run-display.sh MODE and is killed after TIMEOUT seconds.
# Each run on a private display (headless, xvfb) has its own compositor,
# so several scripts can run at once; see run-display.sh.

set -o pipefail

SELF_DIR="$(CDPATH="" cd -- "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

usage () {
	echo 'run-window.sh - run one tests/window/*.lua script for make test-window'
	echo ''
	echo 'run-window.sh SHOTS MODE TIMEOUT START SCRIPT -- LIBREFALL [ARGS...]'
	echo '  SHOTS    screenshot root; the script writes into SHOTS/<script name>/'
	echo '  MODE     run-display.sh mode: auto, host, headless, xvfb'
	echo '  TIMEOUT  seconds before the run is killed'
	echo '  START    new-game flags unless the script has a "-- window-start:" line'
	echo '  SCRIPT   the window script'
	echo ''
	echo 'Examples:'
	echo "  tests/window/run-window.sh build/release/screenshots headless 180 \\"
	echo "      \"--new-game --quick-start\" tests/window/m8-hud.lua -- \\"
	echo '      build/release/librefall --no-yaml-config --no-c-config --no-mods --seed 1'
	echo ''
	echo 'Options: -h/--help this text, --license the license'
}

license () {
	echo 'run-window.sh is part of librefall.'
	echo 'Copyright (C) 2026 Zach Podbielniak'
	echo 'License: GNU AGPL version 3 or later <https://www.gnu.org/licenses/agpl-3.0.html>'
	echo 'This is free software: you are free to change and redistribute it.'
	echo 'There is NO WARRANTY, to the extent permitted by law.'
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
	if [[ $# -lt 7 || "${6}" != '--' ]]
	then
		usage >&2
		exit 2
	fi

	local shots_root="${1}"
	local mode="${2}"
	local timeout_s="${3}"
	local start="${4}"
	local script="${5}"
	local shots
	local -a start_flags=()
	shift 6

	# absolute paths: the game runs in the screenshot directory
	script="$(readlink -f "${script}")" || exit 2
	mkdir -p "${shots_root}" || exit 1
	shots="$(readlink -f "${shots_root}")/$(basename "${script}" .lua)"
	rm -rf "${shots}"
	mkdir -p "${shots}" || exit 1
	echo "  WINDOW  ${script} -> ${shots}"

	# the script's own start flags, when its header names them
	if grep -q '^-- window-start:' "${script}"
	then
		start="$(sed -n 's/^-- window-start:[[:space:]]*//p' "${script}" | head -n 1)"
	fi
	read -r -a start_flags <<< "${start}"
	# the private display's size, when the header names one ("-- window-size:
	# WxH", a little taller than the window for its title bar)
	if grep -q '^-- window-size:' "${script}"
	then
		WINDOW_SIZE="$(sed -n 's/^-- window-size:[[:space:]]*//p' "${script}" | head -n 1)"
		export WINDOW_SIZE
	fi

	cd "${shots}" || exit 1
	"${SELF_DIR}/run-display.sh" "${mode}" timeout "${timeout_s}" "$@" \
		"${start_flags[@]}" --script "${script}"
}

main "$@"
