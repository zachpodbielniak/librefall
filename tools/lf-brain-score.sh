#!/usr/bin/env bash
# lf-brain-score.sh - the brain's training scoreboard from one round's runs
#
# Copyright (C) 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# `make brain-train` runs every brain scenario (tests/brain) for every
# seed into a round directory: per run NAME-SEED.jsonl (the decision
# journal), .log (the run's output) and .exit (its status).  This prints
# the round as YAML: per run whether it passed, the ticks it took, its
# decisions and questions, where it stopped, the model's errors and its
# mean answer time; then the totals.  docs/brain/training.org reads it.
#
# Usage:
#   lf-brain-score.sh ROUND_DIR
#   lf-brain-score.sh -h | --help
#   lf-brain-score.sh --license
#
# Examples:
#   tools/lf-brain-score.sh build/brain-train/round-1 > build/brain-train/round-1/scoreboard.yaml
#   tools/lf-brain-score.sh build/brain-train/round-3 | yq '.totals'

set -uo pipefail

usage () {
	cat <<'EOF'
lf-brain-score.sh - the brain's training scoreboard from one round's runs

Usage:
  lf-brain-score.sh ROUND_DIR      the scoreboard as YAML on stdout
  lf-brain-score.sh -h | --help    this help
  lf-brain-score.sh --license      the license

Examples:
  tools/lf-brain-score.sh build/brain-train/round-1 > build/brain-train/round-1/scoreboard.yaml
  tools/lf-brain-score.sh build/brain-train/round-3 | yq '.totals'
EOF
}

license () {
	cat <<'EOF'
lf-brain-score.sh is part of librefall.
Copyright (C) 2026 Zach Podbielniak
License AGPL-3.0-or-later: GNU Affero General Public License version 3 or later
<https://www.gnu.org/licenses/agpl-3.0.html>
This is free software: you are free to change and redistribute it.
There is NO WARRANTY, to the extent permitted by law.
EOF
}

# the last value of "KEY N" in a log line like "... 1234 ticks, 56 decisions"
log_number () {
	if [[ $# -ne 2 ]]
	then
		echo 'log_number() requires 2 positional arguments' >&2
		return 2
	fi

	local log="${1}"
	local word="${2}"

	grep -oE "[0-9]+ ${word}" "${log}" 2>/dev/null | tail -n 1 | cut -d' ' -f1
}

# one run's YAML entry
score_run () {
	if [[ $# -ne 1 ]]
	then
		echo 'score_run() requires 1 positional argument' >&2
		return 2
	fi

	local base="${1}"
	local name
	local status="-1"
	local passed="false"
	local ticks
	local decisions
	local questions
	local stage
	local message
	local errors=0
	local answers=0
	local mean_ms=0

	name="$(basename "${base}")"
	if [[ -f "${base}.exit" ]]
	then
		status="$(< "${base}.exit")"
	fi
	if [[ "${status}" == "0" ]]
	then
		passed="true"
	fi
	ticks="$(log_number "${base}.log" ticks)"
	decisions="$(log_number "${base}.log" decisions)"
	questions="$(log_number "${base}.log" questions)"
	stage="$(grep -oE 'brain: stage [^ ]+ -> [^ ]+' "${base}.log" 2>/dev/null | tail -n 1 | awk '{print $NF}')"
	message="$(grep -oE 'brain: (done|failed|stopped): .*' "${base}.log" 2>/dev/null | tail -n 1 | cut -d' ' -f3-)"
	if [[ -s "${base}.jsonl" ]]
	then
		errors="$(grep -c '"error"' "${base}.jsonl")"
		answers="$(grep -c '"response"' "${base}.jsonl")"
		mean_ms="$(yq -p json -o y '.elapsed_ms' "${base}.jsonl" 2>/dev/null |
		           awk '$1 ~ /^[0-9.]+$/ && $1 > 0 { s += $1; n++ } END { if (n) printf "%.0f", s / n; else print 0 }')"
	fi

	printf '  - run: "%s"\n' "${name}"
	printf '    passed: %s\n' "${passed}"
	printf '    status: %s\n' "${status}"
	printf '    ticks: %s\n' "${ticks:-0}"
	printf '    decisions: %s\n' "${decisions:-0}"
	printf '    questions: %s\n' "${questions:-0}"
	printf '    last_stage: "%s"\n' "${stage:-}"
	printf '    message: "%s"\n' "${message//\"/\'}"
	printf '    model_answers: %s\n' "${answers}"
	printf '    model_errors: %s\n' "${errors}"
	printf '    mean_answer_ms: %s\n' "${mean_ms:-0}"
}

score_round () {
	if [[ $# -ne 1 ]]
	then
		echo 'score_round() requires 1 positional argument' >&2
		echo 'lf-brain-score.sh <round-dir>' >&2
		exit 2
	fi

	local dir="${1}"
	local total=0
	local passed=0
	local exit_file

	if [[ ! -d "${dir}" ]]
	then
		echo "lf-brain-score.sh: no round directory ${dir}" >&2
		exit 1
	fi
	printf 'round: "%s"\n' "$(basename "${dir}")"
	printf 'runs:\n'
	for exit_file in "${dir}"/*.exit
	do
		[[ -e "${exit_file}" ]] || continue
		score_run "${exit_file%.exit}"
		total=$(( total + 1 ))
		if [[ "$(< "${exit_file}")" == "0" ]]
		then
			passed=$(( passed + 1 ))
		fi
	done
	printf 'totals:\n'
	printf '  runs: %d\n' "${total}"
	printf '  passed: %d\n' "${passed}"
	printf '  failed: %d\n' "$(( total - passed ))"
}

main () {
	case "${1:-}" in
		-h|--help)
			usage
			exit 0
			;;
		--license)
			license
			exit 0
			;;
		'')
			usage >&2
			exit 2
			;;
	esac
	score_round "$@"
}

main "$@"
