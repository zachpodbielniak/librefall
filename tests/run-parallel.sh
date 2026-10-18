#!/usr/bin/env bash
#
# run-parallel.sh - run test commands with a bounded number of jobs
#
# Copyright (C) 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# Used by the Makefile's test targets (tests, test-arena2,
# test-play-scripts, test-certify).  Every item runs as its own process
# with its own temporary XDG directories and saves directory, so jobs
# never share state.  Output of each job goes to a log; once all jobs
# finish the results are printed in item order, with the tail of every
# failing log, followed by the summary line the Makefile used to print.
#
# With JOBS=1 every item runs in the foreground with live output, which
# is how the targets behaved before.
#
# Usage:
#   run-parallel.sh JOBS LABEL SUMMARY ITEM... -- COMMAND ARG...
#
#   JOBS     maximum number of items running at once (>= 1)
#   LABEL    short tag printed per item, e.g. "PLAY"
#   SUMMARY  summary prefix, e.g. "Play scripts" -> "Play scripts passed: N, failed: M"
#   ITEM     test binaries or scripts
#   COMMAND  the command for one item; in COMMAND and ARG the word
#            @ITEM@ is replaced by the item and @SAVES@ by a fresh
#            temporary saves directory
#
# Examples:
#   run-parallel.sh 4 TEST "Test binaries" build/release/tests/test-* -- @ITEM@
#   run-parallel.sh 4 PLAY "Play scripts" tests/play/*.lua -- \
#       build/release/librefall --no-window --new-game \
#       --saves-dir @SAVES@ --script @ITEM@

set -u

usage () {
    echo 'run-parallel.sh JOBS LABEL SUMMARY ITEM... -- COMMAND ARG...'
    echo 'example: run-parallel.sh 4 TEST "Test binaries" t1 t2 -- @ITEM@'
}

# run_item:
# Runs one item in fresh temporary XDG and saves directories.  The
# exit status of the command is the function's status.
run_item () {
    if [[ $# -lt 1 ]]
    then
        echo "\`run_item()\` requires the item"
        exit 1
    fi

    local item="${1}"
    local iso
    local rc
    local arg
    local -a argv=()

    iso="$(mktemp -d)"
    mkdir -p "${iso}/data" "${iso}/config" "${iso}/cache" "${iso}/state" "${iso}/saves"

    for arg in "${COMMAND[@]}"
    do
        arg="${arg//@ITEM@/${item}}"
        arg="${arg//@SAVES@/${iso}/saves}"
        argv+=("${arg}")
    done

    XDG_DATA_HOME="${iso}/data" \
    XDG_CONFIG_HOME="${iso}/config" \
    XDG_CACHE_HOME="${iso}/cache" \
    XDG_STATE_HOME="${iso}/state" \
        "${argv[@]}"
    rc=$?

    rm -rf "${iso}"
    return "${rc}"
}

main () {
    if [[ $# -lt 5 ]]
    then
        usage
        exit 1
    fi

    local jobs="${1}"
    local label="${2}"
    local summary="${3}"
    shift 3

    local -a items=()
    while [[ $# -gt 0 && "${1}" != "--" ]]
    do
        items+=("${1}")
        shift
    done

    if [[ $# -lt 2 ]]
    then
        usage
        exit 1
    fi
    shift
    COMMAND=("$@")

    if ! [[ "${jobs}" =~ ^[1-9][0-9]*$ ]]
    then
        echo "run-parallel.sh: JOBS must be a positive integer, got '${jobs}'"
        exit 1
    fi

    local pass=0
    local fail=0
    local failed=""
    local i
    local item
    local secs
    local started_all="${SECONDS}"

    if [[ "${#items[@]}" -eq 0 ]]
    then
        echo "${summary} passed: 0, failed: 0"
        exit 0
    fi

    # serial: live output, as before
    if [[ "${jobs}" -eq 1 ]]
    then
        for item in "${items[@]}"
        do
            printf '  %-7s %s\n' "${label}" "${item}"
            if run_item "${item}"
            then
                pass=$((pass + 1))
            else
                fail=$((fail + 1))
                failed="${failed} ${item}"
            fi
        done
    else
        local logs
        logs="$(mktemp -d)"

        # start at most JOBS items at once; each writes its log and status
        for i in "${!items[@]}"
        do
            while [[ "$(jobs -rp | wc -l)" -ge "${jobs}" ]]
            do
                wait -n
            done
            (
                local started="${SECONDS}"
                run_item "${items[i]}" > "${logs}/${i}.log" 2>&1
                echo $? > "${logs}/${i}.rc"
                echo $((SECONDS - started)) > "${logs}/${i}.secs"
            ) &
        done
        wait

        # report in item order
        for i in "${!items[@]}"
        do
            item="${items[i]}"
            secs="$(cat "${logs}/${i}.secs" 2> /dev/null)"
            if [[ "$(cat "${logs}/${i}.rc" 2> /dev/null)" == "0" ]]
            then
                printf '  %-7s %s ok (%s s)\n' "${label}" "${item}" "${secs:-?}"
                pass=$((pass + 1))
            else
                printf '  %-7s %s FAILED after %s s (last lines of its log follow)\n' \
                    "${label}" "${item}" "${secs:-?}"
                tail -n 40 "${logs}/${i}.log" | sed 's/^/        | /'
                fail=$((fail + 1))
                failed="${failed} ${item}"
            fi
        done
        rm -rf "${logs}"
    fi

    echo ""
    echo "${summary} passed: ${pass}, failed: ${fail} ($((SECONDS - started_all)) s, ${jobs} at once)"
    if [[ "${fail}" -ne 0 ]]
    then
        echo "Failed:${failed}"
        exit 1
    fi
}

main "$@"
