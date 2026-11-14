#!/usr/bin/env bash
# run-scenario.sh - one brain scenario run, headless and silent
#
# Copyright (C) 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# Used by `make test-brain-certify`, `make brain-train` and `make
# test-brain-replay` through tests/run-parallel.sh (which gives every
# item its own XDG and saves directories).  An item is SCRIPT:SEED.
#
#   live    the brain asks its model (brain.provider); the run's journal
#           goes to OUT/<scenario>-<seed>.jsonl, its log and exit status
#           beside it (.log, .exit)
#   replay  the brain answers from JOURNALS/<scenario>-<seed>.jsonl (no
#           model, no network); a scenario without a journal is skipped
#           (77)
#
# Usage:
#   run-scenario.sh MODE ITEM SAVES
#
# Environment:
#   LIBREFALL         the binary (required)
#   BRAIN_OUT         live: where journals and logs go (required)
#   BRAIN_JOURNALS    replay: the tuned journals (required)
#   BRAIN_FRAMES      the frame budget (default 3000000)
#   BRAIN_OPTIONS     more librefall options (word split)
#   BRAIN_STORY       a directory of start saves: story-SEED.yaml is copied
#                     into the saves as the slot "story-start", which the
#                     story scenarios load before the brain plays
#
# Examples:
#   LIBREFALL=build/release/librefall BRAIN_OUT=build/brain-train/1 \
#       tests/brain/run-scenario.sh live tests/brain/brain-opening.lua:1 /tmp/saves
#   LIBREFALL=build/release/librefall BRAIN_JOURNALS=~/.local/state/librefall/brain \
#       tests/brain/run-scenario.sh replay tests/brain/brain-opening.lua:1 /tmp/saves

set -uo pipefail

run_scenario () {
	if [[ $# -ne 3 ]]
	then
		echo "run_scenario() requires 3 positional arguments" >&2
		echo 'run-scenario.sh <live|replay> <script:seed> <saves-dir>' >&2
		exit 2
	fi

	local mode="${1}"
	local item="${2}"
	local saves="${3}"
	local script="${item%:*}"
	local seed="${item##*:}"
	local name
	local journal
	local -a options=()

	if [[ "${script}" == "${item}" ]]
	then
		seed=1
	fi
	name="$(basename "${script}" .lua)-${seed}"
	if [[ -z "${LIBREFALL:-}" ]]
	then
		echo 'run-scenario.sh: LIBREFALL is not set' >&2
		exit 2
	fi
	if [[ -n "${BRAIN_OPTIONS:-}" ]]
	then
		read -r -a options <<< "${BRAIN_OPTIONS}"
	fi

	case "${mode}" in
		live)
			if [[ -z "${BRAIN_OUT:-}" ]]
			then
				echo 'run-scenario.sh: BRAIN_OUT is not set' >&2
				exit 2
			fi
			mkdir -p -- "${BRAIN_OUT}" || exit 2
			journal="$(realpath -m -- "${BRAIN_OUT}/${name}.jsonl")"
			: > "${journal}"
			options+=(-s "brain.journal=${journal}")
			;;
		replay)
			if [[ -z "${BRAIN_JOURNALS:-}" ]]
			then
				echo 'run-scenario.sh: BRAIN_JOURNALS is not set' >&2
				exit 2
			fi
			journal="$(realpath -m -- "${BRAIN_JOURNALS}/${name}.jsonl")"
			if [[ ! -s "${journal}" ]]
			then
				echo "run-scenario.sh: no journal ${journal}: skipped"
				exit 77
			fi
			options+=(-s "brain.replay=${journal}" -s "brain.journal=none")
			;;
		*)
			echo "run-scenario.sh: unknown mode '${mode}' (live, replay)" >&2
			exit 2
			;;
	esac

	local status
	local log="/dev/null"

	# the story scenarios start from the middle of the main quest: the
	# seed's start save, when there is one, as the slot "story-start"
	if [[ -n "${BRAIN_STORY:-}" && -f "${BRAIN_STORY}/story-${seed}.yaml" ]]
	then
		mkdir -p -- "${saves}" || exit 2
		cp -- "${BRAIN_STORY}/story-${seed}.yaml" "${saves}/story-start.yaml" || exit 2
	fi

	if [[ "${mode}" == "live" ]]
	then
		log="${BRAIN_OUT}/${name}.log"
	fi
	"${LIBREFALL}" --no-window --no-sound --no-yaml-config --no-c-config --no-mods \
		--new-game --seed "${seed}" --fixed-dt 0.0166 --frames "${BRAIN_FRAMES:-3000000}" \
		--saves-dir "${saves}" "${options[@]}" --script "${script}" 2>&1 | tee "${log}"
	status="${PIPESTATUS[0]}"
	# a run only passes when the scenario said so: a game stopped by a
	# signal quits with 0 too
	if [[ "${mode}" == "live" && "${status}" == "0" ]] && ! grep -q "' reached in " "${log}"
	then
		echo "run-scenario.sh: ${name} ended without its goal reached: failed"
		status=1
	fi
	# the scoreboard (tools/lf-brain-score.sh) reads the status beside the log
	if [[ "${mode}" == "live" ]]
	then
		printf '%s\n' "${status}" > "${BRAIN_OUT}/${name}.exit"
	fi
	# a failed run's saves stay beside its log (the brain's door and stage
	# saves load where it was trapped; the saves directory is scratch)
	if [[ "${mode}" == "live" && "${status}" != "0" && -d "${saves}" ]]
	then
		cp -r -- "${saves}" "${BRAIN_OUT}/${name}-saves"
	fi
	return "${status}"
}

run_scenario "$@"
