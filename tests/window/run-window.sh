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
#
# A script whose header has a "-- window-realm: [SERVER FLAGS]" line
# plays against a live realm (the gaps unit): before the game starts this
# wrapper starts an isolated librefall-server (the one next to LIBREFALL)
# on 127.0.0.1 and a free port, with a fresh self-signed certificate and
# a SQLite store in a temporary directory, plus SERVER FLAGS (the word
# @ARENA2@ stands for the game data: $LIBREFALL_ARENA2, else the first
# install librefall --list-installs finds).  The accounts of a
# "-- window-accounts: NAME..." line are created first, all with one
# random password the game reads from $LIBREFALL_ONLINE_PASSWORD for
# lf.online.log_in() (scripts never see it).  The game then runs with
# features.online, online.server, online.ca-file and online.account (the
# first account) set after the start flags; the realm is stopped when
# the game ends and its log is kept as SHOTS/<script name>/server.log.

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
	echo ''
	echo 'A script with a "-- window-realm: [SERVER FLAGS]" header line plays against an'
	echo 'isolated librefall-server started here (accounts from "-- window-accounts: A B").'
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

# REALM_DIR / REALM_PID: the live realm of a "-- window-realm:" script
REALM_DIR=''
REALM_PID=''
REALM_LOG_KEEP=''

# stop_realm:
# Stops the realm (SIGTERM: it tells its players and saves), keeps its
# log next to the screenshots and removes its directory.
stop_realm () {
	local waited=0

	if [[ -n "${REALM_PID}" ]]
	then
		kill -TERM "${REALM_PID}" 2> /dev/null
		while kill -0 "${REALM_PID}" 2> /dev/null && [[ "${waited}" -lt 100 ]]
		do
			sleep 0.1
			waited=$((waited + 1))
		done
		kill -KILL "${REALM_PID}" 2> /dev/null
		wait "${REALM_PID}" 2> /dev/null
		REALM_PID=''
	fi
	if [[ -n "${REALM_DIR}" ]]
	then
		if [[ -n "${REALM_LOG_KEEP}" && -f "${REALM_DIR}/server.log" ]]
		then
			cp "${REALM_DIR}/server.log" "${REALM_LOG_KEEP}"
		fi
		rm -rf "${REALM_DIR}"
		REALM_DIR=''
	fi
}

# find_arena2:
# Prints the game data directory for @ARENA2@: $LIBREFALL_ARENA2, else the
# first valid Daggerfall install the game finds.
find_arena2 () {
	if [[ $# -ne 1 ]]
	then
		echo 'find_arena2() requires 1 positional argument'
		echo 'find_arena2 <librefall>'
		exit 1
	fi

	local game="${1}"

	if [[ -n "${LIBREFALL_ARENA2:-}" ]]
	then
		echo "${LIBREFALL_ARENA2}"
		return 0
	fi
	"${game}" --list-installs 2> /dev/null | grep -v '^morrowind ' | grep ' valid ' | head -n 1 |
		sed 's/^[^ ]*[ ]*valid[ ]*//; s/  (.*$//'
}

# start_realm:
# Starts the isolated realm of a "-- window-realm:" script and prints the
# game flags that reach it (one per line).  Fails when the server does
# not listen within 60 seconds.
start_realm () {
	if [[ $# -ne 4 ]]
	then
		echo 'start_realm() requires 4 positional arguments'
		echo 'start_realm <librefall> <server flags> <accounts> <log copy>'
		exit 1
	fi

	local game="${1}"
	local flags_line="${2}"
	local accounts_line="${3}"
	local server
	local arena2=''
	local port=''
	local waited=0
	local account
	local flag
	local -a flags=()
	local -a accounts=()

	server="$(dirname "${game}")/librefall-server"
	if [[ ! -x "${server}" ]]
	then
		echo "run-window.sh: ${server}: no realm server (make tools)" >&2
		return 1
	fi
	REALM_DIR="$(mktemp -d)" || return 1
	REALM_LOG_KEEP="${4}"
	read -r -a flags <<< "${flags_line}"
	read -r -a accounts <<< "${accounts_line}"
	for flag in "${!flags[@]}"
	do
		if [[ "${flags[${flag}]}" == *@ARENA2@* ]]
		then
			if [[ -z "${arena2}" ]]
			then
				arena2="$(find_arena2 "${game}")"
			fi
			if [[ -z "${arena2}" ]]
			then
				echo 'run-window.sh: @ARENA2@: no Daggerfall install found (set LIBREFALL_ARENA2)' >&2
				return 1
			fi
			flags[flag]="${flags[${flag}]//@ARENA2@/${arena2}}"
		fi
	done

	# one random password for every account of the run, never on a command line
	LIBREFALL_ONLINE_PASSWORD="window-$(od -An -N16 -tx1 /dev/urandom | tr -d ' \n')"
	export LIBREFALL_ONLINE_PASSWORD
	"${server}" --tls-cert "${REALM_DIR}/cert.pem" --tls-key "${REALM_DIR}/key.pem" \
		--generate-cert localhost --days 2 > /dev/null || return 1
	for account in "${accounts[@]}"
	do
		LIBREFALL_SERVER_PASSWORD="${LIBREFALL_ONLINE_PASSWORD}" "${server}" \
			--store "${REALM_DIR}/realm.db" --create-account "${account}" > /dev/null < /dev/null ||
			return 1
	done

	"${server}" --realm 'Window Realm' --bind 127.0.0.1 --port 0 --no-console \
		--store "${REALM_DIR}/realm.db" --tls-cert "${REALM_DIR}/cert.pem" \
		--tls-key "${REALM_DIR}/key.pem" "${flags[@]}" \
		> "${REALM_DIR}/server.log" 2>&1 < /dev/null &
	REALM_PID=$!
	while [[ -z "${port}" && "${waited}" -lt 600 ]]
	do
		if ! kill -0 "${REALM_PID}" 2> /dev/null
		then
			echo 'run-window.sh: the realm server stopped:' >&2
			tail -n 20 "${REALM_DIR}/server.log" >&2
			REALM_PID=''
			return 1
		fi
		port="$(sed -n 's/^librefall-server .*: realm ".*" on port \([0-9][0-9]*\)$/\1/p' \
			"${REALM_DIR}/server.log" | head -n 1)"
		if [[ -z "${port}" ]]
		then
			sleep 0.1
			waited=$((waited + 1))
		fi
	done
	if [[ -z "${port}" ]]
	then
		echo 'run-window.sh: the realm server did not listen in 60 s' >&2
		return 1
	fi
	echo "  REALM   127.0.0.1:${port} (${accounts_line:-guests only})" >&2

	echo '--set'
	echo 'features.online=true'
	echo '--set'
	echo "online.server=localhost:${port}"
	echo '--set'
	echo "online.ca-file=${REALM_DIR}/cert.pem"
	if [[ "${#accounts[@]}" -gt 0 ]]
	then
		echo '--set'
		echo "online.account=${accounts[0]}"
	fi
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
	# Headless mutter exposes a generic gamepad. Its one-time setup box
	# covers the clicks these scripts make and, while it is open, the
	# session does not tick. A script that photographs the question
	# (m21-controller.lua) turns controller.offer back on itself.
	if [[ "${start_flags[*]}" != *controller.offer=* ]]
	then
		start_flags+=(-s controller.offer=false)
	fi
	# the private display's size, when the header names one ("-- window-size:
	# WxH", a little taller than the window for its title bar)
	if grep -q '^-- window-size:' "${script}"
	then
		WINDOW_SIZE="$(sed -n 's/^-- window-size:[[:space:]]*//p' "${script}" | head -n 1)"
		export WINDOW_SIZE
	fi

	# the display's size when the script names one
	if grep -q '^-- window-size:' "${script}"
	then
		WINDOW_SIZE="$(sed -n 's/^-- window-size:[[:space:]]*//p' "${script}" | head -n 1)"
		export WINDOW_SIZE
	fi

	# M22: environment variables for the game ("-- window-env: NAME=VALUE ...");
	# @EMPTYDIR@ stands for a fresh empty directory (LIBDECOR_PLUGIN_DIR=@EMPTYDIR@:
	# no toolkit plugin iterates the GLib main context for the game)
	if grep -q '^-- window-env:' "${script}"
	then
		local env_words
		local word
		local empty_dir

		empty_dir="$(mktemp -d)"
		read -r -a env_words <<< "$(sed -n 's/^-- window-env:[[:space:]]*//p' "${script}" | head -n 1)"
		for word in "${env_words[@]}"
		do
			export "${word//@EMPTYDIR@/${empty_dir}}"
		done
	fi

	# a live realm when the script asks for one
	if grep -q '^-- window-realm:' "${script}"
	then
		local realm_flags
		local realm_accounts
		local realm_out
		local rc

		realm_flags="$(sed -n 's/^-- window-realm:[[:space:]]*//p' "${script}" | head -n 1)"
		realm_accounts="$(sed -n 's/^-- window-accounts:[[:space:]]*//p' "${script}" | head -n 1)"
		trap stop_realm EXIT
		export GIO_USE_PROXY_RESOLVER=dummy
		# not in a $( ): the server must stay this shell's child
		realm_out="$(mktemp)" || exit 1
		if ! start_realm "${1}" "${realm_flags}" "${realm_accounts}" "${shots}/server.log" > "${realm_out}"
		then
			rm -f "${realm_out}"
			exit 1
		fi
		mapfile -t -O "${#start_flags[@]}" start_flags < "${realm_out}"
		rm -f "${realm_out}"

		cd "${shots}" || exit 1
		"${SELF_DIR}/run-display.sh" "${mode}" timeout "${timeout_s}" "$@" \
			"${start_flags[@]}" --script "${script}"
		rc=$?
		stop_realm
		exit "${rc}"
	fi

	cd "${shots}" || exit 1
	"${SELF_DIR}/run-display.sh" "${mode}" timeout "${timeout_s}" "$@" \
		"${start_flags[@]}" --script "${script}"
}

main "$@"
