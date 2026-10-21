#!/usr/bin/env bash
#
# run-perf.sh - run one perf scene with the frame timing log
#
# Copyright (C) 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# Concatenates tests/perf/SCENE.steps.lua and tests/perf/driver.lua,
# runs a new game with it in the game window (tests/window/run-display.sh,
# headless by default: a private mutter on the real GPU) and writes the
# LIBREFALL_PERF_LOG lines to OUT/SCENE.perf, the game's output to
# OUT/SCENE.log and one screenshot per measured step to OUT/SCENE/.
# Extra arguments go to librefall (for example --set video.vsync=false).
# See docs/world/performance.org.

set -o pipefail

SELF_DIR="$(CDPATH="" cd -- "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(CDPATH="" cd -- "${SELF_DIR}/../.." && pwd)"

# lf_isolate_env (the scene's XDG directories, the runtime directory too)
# shellcheck source=tests/isolate-env.sh
source "${ROOT}/tests/isolate-env.sh"

usage () {
	echo 'run-perf.sh - run one perf scene with the frame timing log'
	echo ''
	echo 'run-perf.sh [-o OUT] [-d DISPLAY] [-t SECONDS] SCENE [LIBREFALL ARGS...]'
	echo '  SCENE: scenes, city, wild, castle, walk or foes (tests/perf/SCENE.steps.lua)'
	echo '  -o OUT      output directory (default build/<type>/perf)'
	echo '  -d DISPLAY  run-display.sh mode: headless (default), host, auto, xvfb'
	echo '  -t SECONDS  timeout (default 900)'
	echo ''
	echo 'Environment: LIBREFALL_PERF_INTERVAL (frames per line, default 200 here),'
	echo '  LIBREFALL_PERF_SPIKE_MS, LIBREFALL_PERF_GPU=0, PERF_HOLD (frames a scene'
	echo '  is held, default 600), WINDOW_SIZE (the virtual monitor, default 1280x800)'
	echo ''
	echo 'Examples:'
	echo '  tests/perf/run-perf.sh scenes'
	echo '  tests/perf/run-perf.sh scenes --set video.vsync=false --set video.target-fps=0'
	echo '  PERF_HOLD=300 tests/perf/run-perf.sh -o /tmp/perf castle'
	echo '  LIBREFALL_PERF_SPIKE_MS=30 tests/perf/run-perf.sh walk'
	echo ''
	echo 'Options: -h/--help this text, --license the license'
}

license () {
	echo 'run-perf.sh is part of librefall.'
	echo 'Copyright (C) 2026 Zach Podbielniak'
	echo 'License: GNU AGPL version 3 or later <https://www.gnu.org/licenses/agpl-3.0.html>'
	echo 'This is free software: you are free to change and redistribute it.'
	echo 'There is NO WARRANTY, to the extent permitted by law.'
}

main () {
	local out="${ROOT}/build/release/perf"
	local display='headless'
	local timeout_s='900'
	local scene
	local script
	local saves
	local iso
	local status

	while [[ $# -gt 0 ]]
	do
		case "${1}" in
			-h|--help)
				usage
				exit 0
				;;
			--license)
				license
				exit 0
				;;
			-o)
				out="${2:?-o needs a directory}"
				shift 2
				;;
			-d)
				display="${2:?-d needs a mode}"
				shift 2
				;;
			-t)
				timeout_s="${2:?-t needs seconds}"
				shift 2
				;;
			*)
				break
				;;
		esac
	done

	if [[ $# -lt 1 ]]
	then
		usage >&2
		exit 2
	fi
	scene="${1}"
	shift
	if [[ ! -f "${SELF_DIR}/${scene}.steps.lua" ]]
	then
		echo "run-perf.sh: no scene ${scene} (tests/perf/${scene}.steps.lua)" >&2
		exit 2
	fi

	mkdir -p "${out}/${scene}" || exit 1
	out="$(CDPATH="" cd -- "${out}" && pwd)"
	script="${out}/${scene}.lua"
	cat "${SELF_DIR}/${scene}.steps.lua" "${SELF_DIR}/driver.lua" > "${script}" || exit 1
	saves="$(mktemp -d)" || exit 1
	# the user's XDG directories stay untouched (saves, addons, caches)
	iso="$(mktemp -d)" || exit 1
	rm -f "${out}/${scene}.perf"

	(
		cd "${out}/${scene}" || exit 1
		lf_isolate_env "${iso}" || exit 1
		LIBREFALL_PERF_LOG="${out}/${scene}.perf" \
		LIBREFALL_PERF_INTERVAL="${LIBREFALL_PERF_INTERVAL:-200}" \
		"${ROOT}/tests/window/run-display.sh" "${display}" timeout "${timeout_s}" \
			"${ROOT}/build/release/librefall" --no-sound --no-yaml-config --no-c-config --no-mods \
			--seed 1 --new-game --quick-start --saves-dir "${saves}" "$@" \
			--script "${script}"
	) > "${out}/${scene}.log" 2>&1
	status=$?
	rm -rf "${saves}"
	lf_isolate_cleanup "${iso}"

	grep -E 'PERF (scene|timeout|act error)' "${out}/${scene}.log"
	echo "run-perf.sh: ${scene} exited ${status}; ${out}/${scene}.perf"
	exit "${status}"
}

main "$@"
