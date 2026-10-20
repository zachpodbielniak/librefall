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

	mkdir -p -- "${iso}/data" "${iso}/config" "${iso}/cache" "${iso}/state" "${iso}/runtime" \
		|| return 1
	chmod 0700 -- "${iso}/runtime" || return 1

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
	export XDG_RUNTIME_DIR="${iso}/runtime"
	# never the player's own compositor (U22.3's placers look these up)
	unset GOWL_SOCKET SWAYSOCK
}
