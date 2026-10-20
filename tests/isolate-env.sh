#!/usr/bin/env bash
#
# isolate-env.sh - point a test run's XDG directories into a scratch tree
#
# Copyright (C) 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# Sourced by the test runners (tests/run-parallel.sh, which the tests,
# test-arena2, test-play, test-certify and test-window targets use;
# tests/perf/run-perf.sh; tests/window/run-control.sh).  M22 integration:
# the games those runners start must never write the player's own
# configuration, data, caches or state (macros.yaml, appearances.yaml,
# photo.yaml, the profiles ...), nor put control or MCP sockets, the
# multibox channel or the sandbox's runtime files beside the player's
# running instances, nor reach the player's own compositor IPC (gowl,
# sway).  lf_isolate_env DIR moves every XDG base directory, the runtime
# directory included, below DIR; what lives in the old runtime directory
# that a windowed run still needs (the Wayland display, the sound server)
# is named by absolute path first, so the session's display and sound
# keep working.  $HOME stays: the install locator finds Steam, GOG and
# Wine installs from it.
#
#   source tests/isolate-env.sh
#   lf_isolate_env "$(mktemp -d)"     # exports into the current shell
#   ...
#   lf_isolate_cleanup DIR            # removes DIR (and a runtime moved out)
#
# A Unix socket's path holds at most 107 bytes: when DIR is too deep for
# the runtime directory's sockets (a long $TMPDIR), the runtime directory
# is made under /tmp instead and DIR/.runtime-dir names it, which
# lf_isolate_cleanup removes too.
#
# Run it in a subshell (or the process that then execs the game) when
# the caller's own environment must stay as it was.

# lf_isolate_env DIR: exports XDG_{DATA,CONFIG,CACHE,STATE}_HOME and
# XDG_RUNTIME_DIR below DIR (created, the runtime directory 0700)
lf_isolate_env () {
	if [[ $# -ne 1 ]]
	then
		echo 'lf_isolate_env() requires 1 positional argument' >&2
		echo 'lf_isolate_env <dir>' >&2
		return 2
	fi

	local iso="${1}"
	local runtime="${XDG_RUNTIME_DIR:-}"

	local run_dir="${iso}/runtime"

	mkdir -p -- "${iso}/data" "${iso}/config" "${iso}/cache" "${iso}/state" || return 1
	# room for librefall/mcp/<instance>.sock (instances up to 40 bytes)
	if [[ $(( ${#run_dir} + 60 )) -gt 107 ]]
	then
		run_dir="$(mktemp -d /tmp/lf-run.XXXXXX)" || return 1
		printf '%s\n' "${run_dir}" > "${iso}/.runtime-dir"
	else
		mkdir -p -- "${run_dir}" || return 1
	fi
	chmod 0700 -- "${run_dir}" || return 1

	# what a windowed or audible run needs from the session's runtime
	# directory, by absolute path (libwayland, PulseAudio and PipeWire
	# all accept one)
	if [[ -n "${runtime}" ]]
	then
		if [[ -n "${WAYLAND_DISPLAY:-}" && "${WAYLAND_DISPLAY}" != /* ]]
		then
			export WAYLAND_DISPLAY="${runtime}/${WAYLAND_DISPLAY}"
		fi
		if [[ -z "${PULSE_SERVER:-}" && -S "${runtime}/pulse/native" ]]
		then
			export PULSE_SERVER="unix:${runtime}/pulse/native"
		fi
		export PIPEWIRE_RUNTIME_DIR="${PIPEWIRE_RUNTIME_DIR:-${runtime}}"
	fi

	export XDG_DATA_HOME="${iso}/data"
	export XDG_CONFIG_HOME="${iso}/config"
	export XDG_CACHE_HOME="${iso}/cache"
	export XDG_STATE_HOME="${iso}/state"
	export XDG_RUNTIME_DIR="${run_dir}"
	# never the player's own compositor (U22.3's placers look these up)
	unset GOWL_SOCKET SWAYSOCK
}

# lf_isolate_cleanup DIR: removes DIR and a runtime directory
# lf_isolate_env DIR made outside it
lf_isolate_cleanup () {
	if [[ $# -ne 1 ]]
	then
		echo 'lf_isolate_cleanup() requires 1 positional argument' >&2
		echo 'lf_isolate_cleanup <dir>' >&2
		return 2
	fi

	local iso="${1}"
	local run_dir

	if [[ -f "${iso}/.runtime-dir" ]]
	then
		run_dir="$(< "${iso}/.runtime-dir")"
		[[ "${run_dir}" == /tmp/lf-run.* ]] && rm -rf -- "${run_dir}"
	fi
	rm -rf -- "${iso}"
}
