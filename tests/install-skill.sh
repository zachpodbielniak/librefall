#!/usr/bin/env bash
#
# install-skill.sh - the skill installer against a temporary home
#
# Copyright (C) 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# Exercises `make install-skill` and scripts/install-skill.sh.  Every
# destination is under a temporary directory.  The real skill tree is
# only read, except for a checksum taken around the refusal case.

set -euo pipefail
shopt -s nullglob

unset CDPATH

die () {
	printf 'install-skill test: %s\n' "$*" >&2
	exit 1
}

repo_dir="$(CDPATH='' cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)"
real_home="${HOME}"
scratch="$(mktemp -d)"
scratch="$(realpath -m -- "${scratch}")"
trap 'rm -rf -- "${scratch}"' EXIT

home="${scratch}/home with spaces"
preview_home="${scratch}/preview home"
fixture="${scratch}/fixture repo"
agents="${home}/.agents"
claude="${home}/.claude"
grok="${home}/.grok"
opencode="${home}/.config/opencode"
bundle="${agents}/skills/librefall"
source_skill="${repo_dir}/skills/librefall/SKILL.md"

mkdir -p "${home}" "${preview_home}"

run_make () {
	local arg=""

	for arg in "$@"
	do
		if [[ "${arg}" == *"${real_home}"* ]]
		then
			die "refusing a destination under the real home: ${arg}"
		fi
	done
	# A fresh make: the outer `make tests` jobserver must not steer this,
	# and a developer AGENTS_HOME must not leak in.  Command-line paths win.
	env -u AGENTS_HOME -u CLAUDE_DIR -u GROK_DIR -u OPENCODE_DIR \
		MAKEFLAGS= MAKELEVEL= MFLAGS= \
		make --no-print-directory -s -C "${repo_dir}" \
			"AGENTS_HOME=${agents}" \
			"CLAUDE_DIR=${claude}" \
			"GROK_DIR=${grok}" \
			"OPENCODE_DIR=${opencode}" \
			"$@"
}

# Legacy command links that point at this checkout are retired; a
# personal command file is not.  An unrelated shared skill stays.
mkdir -p "${claude}/commands" "${opencode}/skills/librefall" "${agents}/skills/skill-c-project"
ln -s "${source_skill}" "${claude}/commands/librefall.md"
ln -s "${source_skill}" "${opencode}/skills/librefall/SKILL.md"
printf 'mine\n' > "${claude}/commands/personal.md"
printf 'other skill\n' > "${agents}/skills/skill-c-project/SKILL.md"

run_make install-skill > "${scratch}/install.log"
[[ -d "${bundle}" && ! -L "${bundle}" ]]
cmp "${source_skill}" "${bundle}/SKILL.md"
cmp "${repo_dir}/skills/librefall/references/mcp.md" "${bundle}/references/mcp.md"
[[ -f "${bundle}/templates/mcp.json.template" ]]
[[ -f "${agents}/.agent-skills-state/skills/librefall" ]]
[[ "$(readlink "${claude}/skills/librefall")" == "${bundle}" ]]
[[ "$(readlink "${grok}/skills/librefall")" == "${bundle}" ]]
[[ ! -e "${opencode}/skills/librefall/SKILL.md" && ! -L "${opencode}/skills/librefall/SKILL.md" ]]
[[ ! -e "${claude}/commands/librefall.md" && ! -L "${claude}/commands/librefall.md" ]]
[[ "$(cat "${claude}/commands/personal.md")" == mine ]]
[[ "$(cat "${agents}/skills/skill-c-project/SKILL.md")" == "other skill" ]]
[[ ! -L "${opencode}/agents" ]]

# The installed copy does not follow the checkout.  Reinstall replaces
# the whole bundle and keeps the edited copy in the backup directory.
printf 'local edit\n' >> "${bundle}/SKILL.md"
if grep -F -q 'local edit' "${source_skill}"
then
	die "install edited the skill in the repository"
fi
run_make install-skill > "${scratch}/reinstall.log"
cmp "${source_skill}" "${bundle}/SKILL.md"
grep -r -q -F 'local edit' "${agents}/.agent-skills-backups"

# A conflicting tool entry is archived, not deleted in place.
unlink "${grok}/skills/librefall"
mkdir -p "${grok}/skills/librefall"
printf 'personal content\n' > "${grok}/skills/librefall/personal.txt"
run_make install-skill > "${scratch}/collision.log"
[[ "$(readlink "${grok}/skills/librefall")" == "${bundle}" ]]
grep -r -q -F 'personal content' "${agents}/.agent-skills-backups"

run_make list-skill > "${scratch}/list.log"
grep -F -q "${bundle}" "${scratch}/list.log"
grep -F -q "${claude}/skills/librefall -> ${bundle}" "${scratch}/list.log"

# No marker: the shared copy is someone else's and stays.  Links that
# point at it still go.  A foreign link is left alone.
unlink "${agents}/.agent-skills-state/skills/librefall"
unlink "${grok}/skills/librefall"
ln -s /unrelated/librefall "${grok}/skills/librefall"
run_make uninstall-skill > "${scratch}/uninstall-unmarked.log"
[[ -d "${bundle}" ]]
[[ ! -e "${claude}/skills/librefall" && ! -L "${claude}/skills/librefall" ]]
[[ "$(readlink "${grok}/skills/librefall")" == /unrelated/librefall ]]

# Marked uninstall archives the copy and removes an owned link.  The
# foreign link is put back after install, which would otherwise archive
# it while publishing the owned one.
run_make install-skill > /dev/null
unlink "${grok}/skills/librefall"
ln -s /unrelated/librefall "${grok}/skills/librefall"
printf 'edited before uninstall\n' >> "${bundle}/SKILL.md"
run_make uninstall-skill > "${scratch}/uninstall.log"
[[ ! -e "${bundle}" && ! -L "${bundle}" ]]
[[ ! -e "${agents}/.agent-skills-state/skills/librefall" ]]
[[ ! -L "${claude}/skills/librefall" ]]
[[ "$(readlink "${grok}/skills/librefall")" == /unrelated/librefall ]]
grep -r -q -F 'edited before uninstall' "${agents}/.agent-skills-backups"
[[ "$(cat "${agents}/skills/skill-c-project/SKILL.md")" == "other skill" ]]
if grep -F -q 'edited before uninstall' "${source_skill}"
then
	die "uninstall edited the skill in the repository"
fi
run_make uninstall-skill > /dev/null

# One tool: the shared copy is still published.  OpenCode gets no link.
run_make install-skill-grok > /dev/null
[[ -d "${bundle}" && -L "${grok}/skills/librefall" ]]
[[ ! -e "${claude}/skills/librefall" && ! -L "${claude}/skills/librefall" ]]
run_make uninstall-skill > /dev/null
run_make install-skill-opencode > /dev/null
[[ -d "${bundle}" ]]
[[ ! -L "${claude}/skills/librefall" && ! -L "${grok}/skills/librefall" ]]
run_make uninstall-skill > /dev/null

# ~/.claude/skills already aliasing the shared directory must not turn
# the shared bundle into a link.
mkdir -p "${agents}/skills"
if [[ -d "${claude}/skills" && ! -L "${claude}/skills" ]]
then
	mv "${claude}/skills" "${home}/old-claude-skills"
fi
ln -s "${agents}/skills" "${claude}/skills"
run_make install-skill > /dev/null
[[ -d "${bundle}" && ! -L "${bundle}" ]]
[[ -L "${claude}/skills" ]]
run_make uninstall-skill > /dev/null

# A destination parent that resolves inside the checkout is refused
# before anything is written there.
before="$(cksum "${source_skill}")"
mkdir -p "${scratch}/aliased/.agents"
ln -s "${repo_dir}/skills" "${scratch}/aliased/.agents/skills"
if env -u AGENTS_HOME -u CLAUDE_DIR -u GROK_DIR -u OPENCODE_DIR \
	MAKEFLAGS= MAKELEVEL= MFLAGS= \
	make --no-print-directory -s -C "${repo_dir}" \
		"AGENTS_HOME=${scratch}/aliased/.agents" \
		"CLAUDE_DIR=${scratch}/aliased/.claude" \
		"GROK_DIR=${scratch}/aliased/.grok" \
		"OPENCODE_DIR=${scratch}/aliased/.config/opencode" \
		install-skill > "${scratch}/refuse.log" 2>&1
then
	die "install through a parent alias into the repository succeeded"
fi
grep -F -q 'Refusing destination parent inside the repository' "${scratch}/refuse.log"
[[ "$(cksum "${source_skill}")" == "${before}" ]]

# HOME= relocates every default when the specific directories are unset.
env -u AGENTS_HOME -u CLAUDE_DIR -u GROK_DIR -u OPENCODE_DIR \
	MAKEFLAGS= MAKELEVEL= MFLAGS= \
	make --no-print-directory -s -C "${repo_dir}" \
		"HOME=${preview_home}" install-skill > /dev/null
[[ -d "${preview_home}/.agents/skills/librefall" && ! -L "${preview_home}/.agents/skills/librefall" ]]
[[ "$(readlink "${preview_home}/.claude/skills/librefall")" == "${preview_home}/.agents/skills/librefall" ]]
[[ "$(readlink "${preview_home}/.grok/skills/librefall")" == "${preview_home}/.agents/skills/librefall" ]]
[[ ! -e "${preview_home}/.config/opencode/skills/librefall" ]]

# Followed bundle links become regular files, so the copy outlives the
# checkout.  This fixture is not the real skill tree.
mkdir -p "${fixture}/scripts" "${fixture}/skills/widget/references"
cp "${repo_dir}/scripts/install-skill.sh" "${fixture}/scripts/install-skill.sh"
cp "${repo_dir}/LICENSE" "${fixture}/LICENSE"
printf 'skill\n' > "${fixture}/skills/widget/SKILL.md"
printf 'note\n' > "${fixture}/skills/widget/references/note.md"
ln -s references/note.md "${fixture}/skills/widget/alias.md"
env -u AGENTS_HOME -u CLAUDE_DIR -u GROK_DIR -u OPENCODE_DIR \
	"AGENTS_HOME=${scratch}/fixture-home/.agents" \
	"CLAUDE_DIR=${scratch}/fixture-home/.claude" \
	"GROK_DIR=${scratch}/fixture-home/.grok" \
	"OPENCODE_DIR=${scratch}/fixture-home/.config/opencode" \
	bash "${fixture}/scripts/install-skill.sh" install all > /dev/null
copied="${scratch}/fixture-home/.agents/skills/widget"
[[ -f "${copied}/alias.md" && ! -L "${copied}/alias.md" ]]
cmp "${fixture}/skills/widget/references/note.md" "${copied}/alias.md"
printf 'source changed\n' > "${fixture}/skills/widget/references/note.md"
[[ "$(cat "${copied}/alias.md")" == note ]]

bash "${repo_dir}/scripts/install-skill.sh" --help > "${scratch}/help.txt"
grep -F -q 'Examples:' "${scratch}/help.txt"
bash "${repo_dir}/scripts/install-skill.sh" --license > "${scratch}/license.txt"
grep -F -q 'GNU Affero General Public License' "${scratch}/license.txt"
if bash "${repo_dir}/scripts/install-skill.sh" nonsense > /dev/null 2>&1
then
	die "bad arguments were accepted"
fi

printf 'install-skill tests passed.\n'
