#!/usr/bin/env bash
# scripts/install-skill.sh - copy skills/ into the shared agent directories
#
# Copyright (C) 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU Affero General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU Affero General Public License for more details.
#
# You should have received a copy of the GNU Affero General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.
#
# Same layout as agent-skills' scripts/install.sh, for this repository's
# skills only (skills/<name>/SKILL.md, today skills/librefall):
#
#   ~/.agents/skills/<name>/              independent copy of the bundle
#   ~/.claude/skills/<name>               link to that copy
#   ~/.grok/skills/<name>                 link to that copy
#   OpenCode and Codex read ~/.agents/skills directly
#
# State markers live in ~/.agents/.agent-skills-state/skills/<name> and
# replaced entries move to ~/.agents/.agent-skills-backups/, the same
# directories the agent-skills installer uses.  Only names present in
# this repository's skills/ are recorded or removed.  `make install`
# (the game) does not run this.

set -euo pipefail
shopt -s nullglob

unset CDPATH

repo_dir="$(CDPATH='' cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)"
shared_dir="${AGENTS_HOME:-${HOME}/.agents}"
claude_dir="${CLAUDE_DIR:-${HOME}/.claude}"
grok_dir="${GROK_DIR:-${HOME}/.grok}"
opencode_dir="${OPENCODE_DIR:-${HOME}/.config/opencode}"
legacy_dir="${repo_dir}"
git_dir=""

if git_dir="$(git -C "${repo_dir}" rev-parse --path-format=absolute --git-common-dir 2>/dev/null)"
then
	legacy_dir="$(dirname -- "${git_dir}")"
fi

usage () {
	cat <<'HELP'
Usage: install-skill.sh <install|uninstall|list> [all|claude|grok|opencode]
       install-skill.sh -h|--help|--license

Copy each skills/<name> bundle to ${AGENTS_HOME}/skills/<name> and link it
for Claude Code and Grok Build.  OpenCode and Codex read the shared copy.
A tool name publishes the shared copy and links only that tool.

Examples:
  bash scripts/install-skill.sh install all
  bash scripts/install-skill.sh install grok
  AGENTS_HOME=/tmp/agents bash scripts/install-skill.sh list all
  bash scripts/install-skill.sh uninstall all

Environment: AGENTS_HOME, CLAUDE_DIR, GROK_DIR, OPENCODE_DIR (default under HOME).
HELP
}

archive_entry () {
	# Move a collision out of the discovery roots.  mv does not follow
	# the entry, so a link is archived as a link and its target stays.
	local entry="${1}"
	local backup_dir=""

	if [[ -e "${entry}" || -L "${entry}" ]]
	then
		mkdir -p -- "${shared_dir}/.agent-skills-backups"
		backup_dir="$(mktemp -d "${shared_dir}/.agent-skills-backups/entry.XXXXXXXX")"
		mv -T -- "${entry}" "${backup_dir}/$(basename -- "${entry}")"
		printf 'Archived %s in %s\n' "${entry}" "${backup_dir}"
	fi
}

matches_link () {
	local entry="${1}"
	local target="${2}"

	[[ -L "${entry}" && "$(readlink -m -- "${entry}")" == "$(realpath -m -- "${target}")" ]]
}

remove_link () {
	local entry="${1}"
	local target="${2}"

	if matches_link "${entry}" "${target}"
	then
		unlink -- "${entry}"
	fi
}

install_link () {
	# A tool directory that already is the shared directory (a link from
	# ~/.claude/skills to ~/.agents/skills) needs no per-skill link, and
	# must not be replaced by one: the shared copy is the entry.
	local entry="${1}"
	local target="${2}"

	if [[ ! -L "${entry}" && "$(realpath -m -- "${entry}")" == "$(realpath -m -- "${target}")" ]]
	then
		return
	fi
	if matches_link "${entry}" "${target}"
	then
		return
	fi
	mkdir -p -- "$(dirname -- "${entry}")"
	archive_entry "${entry}"
	ln -sT -- "${target}" "${entry}"
}

process_entry () {
	local source="${1}"
	local name="${2}"
	local destination="${shared_dir}/skills/${name}"
	local marker="${state_dir}/skills/${name}"
	local link=""
	local root=""
	local stage=""
	local -a links=()
	local -a old_links=()
	local old_source="skills/${name}/SKILL.md"

	if [[ "${tool}" == all || "${tool}" == claude ]]
	then
		links+=("${claude_dir}/skills/${name}")
		old_links+=("${claude_dir}/commands/${name}.md")
	fi
	if [[ "${tool}" == all || "${tool}" == grok ]]
	then
		links+=("${grok_dir}/skills/${name}")
	fi
	if [[ "${tool}" == all || "${tool}" == opencode ]]
	then
		old_links+=("${opencode_dir}/skills/${name}/SKILL.md")
	fi

	if [[ "${action}" == list ]]
	then
		if [[ -e "${destination}" || -L "${destination}" ]]
		then
			printf '%s\n' "${destination}"
		fi
		if [[ "${#links[@]}" -gt 0 ]]
		then
			for link in "${links[@]}"
			do
				if [[ -L "${link}" ]]
				then
					printf '  %s -> %s\n' "${link}" "$(readlink -- "${link}")"
				fi
			done
		fi
		return
	fi

	if [[ "${action}" == install ]]
	then
		mkdir -p -- "${shared_dir}/skills" "${state_dir}/skills"
		# -L follows links inside the bundle so the copy does not point
		# back at this checkout.  The stage directory is on the same
		# filesystem as the destination, so the publish is a rename.
		stage="$(mktemp -d "${shared_dir}/.librefall-skill-stage.XXXXXXXX")"
		if ! cp -aL -- "${source}" "${stage}/${name}"
		then
			archive_entry "${stage}"
			return 1
		fi
		archive_entry "${destination}"
		mv -T -- "${stage}/${name}" "${destination}"
		rmdir -- "${stage}"
		: > "${marker}"
		if [[ "${#links[@]}" -gt 0 ]]
		then
			for link in "${links[@]}"
			do
				install_link "${link}" "${destination}"
			done
		fi
		printf 'Installed %s\n' "${destination}"
	else
		if [[ "${#links[@]}" -gt 0 ]]
		then
			for link in "${links[@]}"
			do
				remove_link "${link}" "${destination}"
				for root in "${repo_dir}" "${legacy_dir}"
				do
					remove_link "${link}" "${root}/${old_source}"
				done
			done
		fi
		if [[ -f "${marker}" ]]
		then
			archive_entry "${destination}"
			unlink -- "${marker}"
		fi
	fi

	# Drop the old command-file and per-file skill links only when they
	# point at this checkout or its main worktree.
	if [[ "${#old_links[@]}" -gt 0 ]]
	then
		for link in "${old_links[@]}"
		do
			for root in "${repo_dir}" "${legacy_dir}"
			do
				remove_link "${link}" "${root}/${old_source}"
			done
		done
	fi
}

refuse_repo_parent () {
	local parent="${1}"
	local resolved=""
	local root=""

	resolved="$(realpath -m -- "${parent}")"
	for root in "${repo_dir}" "${legacy_dir}"
	do
		if [[ "${resolved}" == "${root}" || "${resolved}" == "${root}/"* ]]
		then
			printf 'Refusing destination parent inside the repository: %s\n' "${parent}" >&2
			exit 1
		fi
	done
}

case "${1:-}" in
	-h|--help)
		usage
		exit 0
		;;
	--license)
		cat "${repo_dir}/LICENSE"
		exit 0
		;;
esac

action="${1:-}"
tool="${2:-all}"
if [[ $# -gt 2 || ! "${action}" =~ ^(install|uninstall|list)$ || ! "${tool}" =~ ^(all|claude|grok|opencode)$ ]]
then
	usage >&2
	exit 2
fi

shared_dir="$(realpath -m -- "${shared_dir}")"
state_dir="${shared_dir}/.agent-skills-state"

if [[ "${action}" != list ]]
then
	for parent in \
		"${shared_dir}" \
		"${shared_dir}/skills" \
		"${state_dir}" \
		"${state_dir}/skills" \
		"${shared_dir}/.agent-skills-backups" \
		"${claude_dir}/skills" \
		"${claude_dir}/commands" \
		"${grok_dir}/skills" \
		"${opencode_dir}/skills"
	do
		refuse_repo_parent "${parent}"
	done
fi

for source in "${repo_dir}"/skills/*/SKILL.md
do
	bundle="$(dirname -- "${source}")"
	process_entry "${bundle}" "$(basename -- "${bundle}")"
done
