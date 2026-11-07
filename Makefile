# Makefile - librefall
#
# Copyright (C) 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# A native GLib/GObject Daggerfall engine built on libregnum.
#
#   make              build libregnum (submodule), liblibrefall, librefall, tools
#   make tests        build and run the hermetic GTest suite
#   make test-arena2  run the opt-in suite against real Daggerfall data
#   make test-play    run the scripted play-throughs and the certification
#                     (tests/play/*.lua, tests/certify/*.lua, real data)
#   make test-window  windowed checks with screenshots (tests/window/*.lua, display)
#   make gir          build Librefall-1.gir/.typelib
#   make DEBUG=1      debug build into build/debug
#   make DEBUG=1 ASAN=1   sanitized build into build/sanitize (libregnum SANITIZE=1)
#   make help         list every target

include config.mk

# config.mk's show-config is the first rule in the file, so without this
# a bare `make` prints the build configuration and exits.  The documented
# default is the build.
.DEFAULT_GOAL := all

# =============================================================================
# Sources
# =============================================================================

# Library sources: every .c under src/ (three directory levels deep, e.g.
# src/ui/windows/chargen/) except the program entry point.
LIB_SRCS := $(filter-out src/main.c,$(wildcard src/*.c) $(wildcard src/*/*.c) $(wildcard src/*/*/*.c) $(wildcard src/*/*/*/*.c))
LIB_HDRS := $(wildcard src/*.h) $(wildcard src/*/*.h) $(wildcard src/*/*/*.h) $(wildcard src/*/*/*/*.h)
PUBLIC_HDRS := $(filter-out %-private.h,$(LIB_HDRS))
LIB_OBJS := $(patsubst src/%.c,$(OBJDIR)/%.o,$(LIB_SRCS))

# Headers that make up the public, introspected API (generated version
# header included once it exists).
GIR_HDRS := $(filter-out %-private.h,$(LIB_HDRS))

BIN_SRCS := src/main.c
BIN_OBJS := $(OBJDIR)/main.o
BIN := $(OUTDIR)/librefall

# Every tools/*.c is one tool, except tools/lf-dump-*.c: those are
# lf-dump's subcommands (tools/lf-dump.h) and link into lf-dump.
LF_DUMP_SRCS := $(wildcard tools/lf-dump-*.c)
TOOL_SRCS := $(filter-out $(LF_DUMP_SRCS),$(wildcard tools/*.c))
TOOL_BINS := $(patsubst tools/%.c,$(OUTDIR)/%,$(TOOL_SRCS))

TEST_SRCS := $(wildcard tests/test-*.c)
TEST_BINS := $(patsubst tests/%.c,$(OUTDIR)/tests/%,$(TEST_SRCS))
TEST_HELPER_SRCS := $(wildcard tests/fixtures/*.c)
TEST_HELPER_OBJS := $(patsubst tests/fixtures/%.c,$(OBJDIR)/tests/fixtures/%.o,$(TEST_HELPER_SRCS))

LIB_STATIC := $(OUTDIR)/liblibrefall.a
LIB_SHARED := $(OUTDIR)/liblibrefall.so
LIB_SHARED_SONAME := $(LIB_SHARED).$(SO_VERSION)
LIB_SHARED_VERSION := $(LIB_SHARED).$(VERSION)

PC_FILE := librefall-$(API_VERSION).pc

GEN_VERSION_H := src/lf-version.h
GEN_DEFAULT_CONFIG_H := $(OUTDIR)/gen/lf-default-config.h

# Numeric tables (data/tables/*.yaml, provenance-tagged; see
# docs/rules/tables.org) are embedded into the library as C strings so
# LfTables works without installed data.  Only src/rules/lf-tables.c
# includes the generated header.
TABLE_SRCS := $(sort $(wildcard data/tables/*.yaml))
GEN_TABLES_H := $(OUTDIR)/gen/lf-tables-data.h

# The achievement catalogue (data/achievements.yaml, U8.5) is embedded the
# same way; only src/achievement/lf-achievements.c includes it.
GEN_ACHIEVEMENTS_H := $(OUTDIR)/gen/lf-achievements-data.h
# The built-in English string table (data/l10n/en.csv, written by
# `make regen` from the LF_TR / LF_TRN / LF_N markers in src/) is
# embedded the same way; only src/l10n/lf-l10n.c includes it.
GEN_L10N_H := $(OUTDIR)/gen/lf-l10n-en.h
# The world quest templates (data/world-quests.yaml, U13.2) are embedded
# the same way; only src/worldquests/lf-world-quest-template.c includes it.
GEN_WORLD_QUESTS_H := $(OUTDIR)/gen/lf-world-quests-data.h
# The big content catalogue (data/big-content.yaml, U19.4) is embedded the
# same way; only src/bigcontent/lf-content-defs.c includes it.
GEN_BIG_CONTENT_H := $(OUTDIR)/gen/lf-big-content-data.h

# =============================================================================
# Top-level targets
# =============================================================================

.PHONY: all deps lib bin tools tests test test-arena2 test-play test-play-scripts test-play-crux test-certify test-window gir check-deps help regen test-brain-certify brain-train test-brain-replay

all: check-deps deps
	@$(MAKE) --no-print-directory lib bin tools
ifeq ($(BUILD_GIR),1)
	@$(MAKE) --no-print-directory gir
endif

check-deps:
	$(foreach dep,$(DEPS_REQUIRED),$(call check_dep,$(dep)))
	@test -f $(LIBREGNUM_DIR)/Makefile || \
		{ echo "deps/libregnum missing: run 'git submodule update --init --recursive'"; exit 1; }
	@test -f $(MCP_GLIB_DIR)/Makefile || \
		{ echo "deps/mcp-glib missing: run 'git submodule update --init --recursive'"; exit 1; }

# libregnum decides its own incrementality; always delegate.  Our own
# command-line variables (ASAN=1, ...) must not leak through MAKEFLAGS into
# libregnum's vendored sub-makes: crispy would build an instrumented
# archive into the build/debug directory a plain debug build shares.
# LRG_MAKE_FLAGS passes everything libregnum needs explicitly.
deps: MAKEOVERRIDES :=
deps:
	@$(MAKE) --no-print-directory -C $(LIBREGNUM_DIR) $(LRG_MAKE_FLAGS)
	@$(MAKE) --no-print-directory -C $(MCP_GLIB_DIR) build/libmcp-glib-1.0.a

# M22 (U22.2): the mcp-glib archive liblibrefall.so takes whole (config.mk);
# `make deps` rebuilds it when its sources change, this rule makes it when
# a bare `make lib` finds none.
$(MCP_GLIB_LIB): MAKEOVERRIDES :=
$(MCP_GLIB_LIB):
	@$(MAKE) --no-print-directory -C $(MCP_GLIB_DIR) build/libmcp-glib-1.0.a

lib: $(GEN_VERSION_H) $(LIB_STATIC) $(LIB_SHARED) $(PC_FILE)

bin: lib $(BIN)

tools: lib $(TOOL_BINS)

gir: lib $(GIROUTDIR)/$(TYPELIB_FILE)

# Build every test binary, then run each one, counting results.  A failed
# build or a single failed test fails the target.  The executable is built
# first: test-world-load runs it headless against a synthetic ARENA2.
# librefallctl is built too: test-librefallctl spawns that tool beside the
# game, and a fresh tree has no tools until something asks for them.
# Test runs are parallel after the build: tests/run-parallel.sh runs at
# most TEST_JOBS items at once (default: one per CPU), each in its own
# temporary XDG and saves directories, and prints the results in order,
# each with its seconds, with the tail of every failing log.
# TEST_JOBS=1 runs everything serially with live output; pass a smaller
# TEST_JOBS when other builds share the machine.  Window scripts run
# WINDOW_JOBS at once (below).
TEST_JOBS ?= $(shell nproc 2> /dev/null || echo 4)
RUN_PARALLEL := $(CURDIR)/tests/run-parallel.sh

tests: lib $(BIN) $(OUTDIR)/librefallctl $(TEST_BINS)
	@LIBREFALL_NO_AUTODETECT=1 G_DEBUG=fatal-criticals \
	LSAN_OPTIONS="suppressions=$(CURDIR)/tests/lsan.supp" \
	$(RUN_PARALLEL) $(TEST_JOBS) TEST "Test binaries" $(TEST_BINS) -- @ITEM@

# The skill installer touches no build products.  Its test writes only
# under a temporary home (tests/install-skill.sh).
tests: test-install-skill

test: tests

# The opt-in real-data targets never touch the user's directories:
# tests/run-parallel.sh points each item's XDG data, config, cache and
# state directories and its saves directory into a temporary directory
# (saves.dir defaults below XDG_DATA_HOME, addon variables below
# XDG_CONFIG_HOME, compiled mods below XDG_CACHE_HOME), which is removed
# afterwards.  The install locator finds Steam, Flatpak Steam, GOG and
# Wine installs from $HOME, which stays.

# Opt-in: exercises readers, builders and importers against a real
# ARENA2 directory.  Uses LIBREFALL_ARENA2 when set, otherwise the
# autodetected install.  Every tests/arena2/test-arena2-*.c is one
# binary (the $(OUTDIR)/tests/arena2/% rule builds them); all run, and
# the first failure fails the target.  Isolated as above.  The suite
# spawns librefall, librefall-server and lf-dump next to the test
# binaries, so those are built first (a fresh tree has none).
ARENA2_TEST_SRCS := $(sort $(wildcard tests/arena2/test-arena2-*.c))
ARENA2_TEST_BINS := $(patsubst tests/arena2/%.c,$(OUTDIR)/tests/arena2/%,$(ARENA2_TEST_SRCS))

# The player's installed asset packs (test-arena2-asset-packs), named
# before the runner moves XDG_DATA_HOME into its scratch tree.
LIBREFALL_ASSETS_DIR ?= $(if $(XDG_DATA_HOME),$(XDG_DATA_HOME),$(HOME)/.local/share)/librefall/assets

test-arena2: lib $(BIN) $(OUTDIR)/librefall-server $(OUTDIR)/lf-dump $(ARENA2_TEST_BINS)
	@LIBREFALL_ASSETS_DIR="$(LIBREFALL_ASSETS_DIR)" $(RUN_PARALLEL) $(TEST_JOBS) ARENA2 \
		"Real-data test binaries" $(ARENA2_TEST_BINS) -- @ITEM@

# Opt-in: scripted play-throughs against real data (LIBREFALL_ARENA2 or
# the autodetected install).  Each tests/play/*.lua drives a headless
# new game; the run passes when the script calls lf.test.quit(0) and
# fails on any other exit status (a failed lf.test.assert, a script
# error, or running out of frames).  User configuration and mods are
# skipped so runs are reproducible; saves go to a temporary directory
# (--saves-dir) that is removed afterwards, never the user's saves.  See
# tests/play/README.org.
# The long play scripts (minutes each) are opt-in targets of their own:
# g7-crux-levers.lua, the Mantellan Crux's lever search (about 8 minutes),
# runs with `make test-play-crux`.
PLAY_LONG := tests/play/g7-crux-levers.lua
PLAY_SCRIPTS := $(filter-out $(PLAY_LONG),$(sort $(wildcard tests/play/*.lua)))
PLAY_FRAMES ?= 216000
PLAY_FLAGS ?= --no-window --no-sound --no-yaml-config --no-c-config --no-mods \
	--new-game --seed 1 --fixed-dt 0.0166 --frames $(PLAY_FRAMES)

# test-play runs the play scripts, then the certification scripts
# (test-certify below: the opening, the guilds, the main quest and its
# endings); test-play-scripts runs the play scripts alone.
test-play: bin
	@$(MAKE) --no-print-directory test-play-scripts; play=$$?; \
	$(MAKE) --no-print-directory test-certify; certify=$$?; \
	echo ""; \
	echo "test-play: play scripts $$([ $$play -eq 0 ] && echo passed || echo FAILED)," \
	     "certification scripts $$([ $$certify -eq 0 ] && echo passed || echo FAILED)"; \
	[ $$play -eq 0 ] && [ $$certify -eq 0 ]

test-play-scripts: bin
	@if [ -z "$(PLAY_SCRIPTS)" ]; then echo "No tests/play/*.lua scripts."; fi; \
	$(RUN_PARALLEL) $(TEST_JOBS) PLAY "Play scripts" $(PLAY_SCRIPTS) -- \
		$(abspath $(BIN)) $(PLAY_FLAGS) --saves-dir @SAVES@ --script @ITEM@

# Opt-in: the long play scripts (PLAY_LONG), same isolation and flags as
# test-play-scripts; not part of test-play.
test-play-crux: bin
	@$(RUN_PARALLEL) $(TEST_JOBS) PLAY "Long play scripts" $(PLAY_LONG) -- \
		$(abspath $(BIN)) $(PLAY_FLAGS) --saves-dir @SAVES@ --script @ITEM@

# Opt-in: windowed checks against real data on a real display (Wayland
# or X11).  Each tests/window/*.lua drives a new game in the game window
# and writes one PNG per step (lf.test.screenshot) into
# $(WINDOW_SHOTS)/<script>/, which is kept for review: the scripts
# assert what they can, the screenshots show what was drawn.  Same
# isolation as test-play (no user config or mods, temporary saves); a
# run that hangs is killed after WINDOW_TIMEOUT seconds.  Scripts start
# a new game with the quick-start character (WINDOW_START, so world-ready
# fires and the script loads in the world); a script whose header has a
# "-- window-start: FLAGS" line starts with FLAGS instead (empty: the
# intro and the title, the script loading with the front end).  Every
# run goes through tests/window/run-window.sh and run-display.sh with
# WINDOW_DISPLAY: auto (default) uses a private headless mutter when it
# is installed (a window the session does not show gets no frames and
# freezes the check), else the session's display unless its screen
# shield is up, else xvfb; host, headless and xvfb force one (host to
# watch a run).  Every private display is a compositor of its own, so
# tests/run-parallel.sh runs WINDOW_JOBS scripts at once (they share the
# GPU: the default is half TEST_JOBS, at most 4); on the host display
# they run one at a time with live output.  See tests/window/README.org.
WINDOW_SCRIPTS := $(sort $(wildcard tests/window/*.lua))
WINDOW_SHOTS ?= $(OUTDIR)/screenshots
WINDOW_TIMEOUT ?= 180
WINDOW_DISPLAY ?= auto
WINDOW_FLAGS ?= --no-sound --no-yaml-config --no-c-config --no-mods --seed 1
WINDOW_START ?= --new-game --quick-start
WINDOW_JOBS ?= $(shell j=$$(( $(TEST_JOBS) / 2 )); [ $$j -lt 1 ] && j=1; [ $$j -gt 4 ] && j=4; echo $$j)

test-window: bin
	@if [ -z "$(WINDOW_SCRIPTS)" ]; then echo "No tests/window/*.lua scripts."; fi; \
	mode="$(WINDOW_DISPLAY)"; \
	if [ "$$mode" = auto ]; then mode=$$($(CURDIR)/tests/window/run-display.sh --pick); fi; \
	jobs=$(WINDOW_JOBS); if [ "$$mode" = host ]; then jobs=1; fi; \
	$(RUN_PARALLEL) $$jobs WINDOW "Window scripts" $(WINDOW_SCRIPTS) -- \
		$(CURDIR)/tests/window/run-window.sh $(abspath $(WINDOW_SHOTS)) $$mode $(WINDOW_TIMEOUT) \
		"$(WINDOW_START)" @ITEM@ -- $(abspath $(BIN)) $(WINDOW_FLAGS) --saves-dir @SAVES@; \
	status=$$?; echo "Screenshots in $(WINDOW_SHOTS)"; exit $$status

# Opt-in: the certification scripts (M7, docs/testing/certification.org).
# Each tests/certify/*.lua plays a whole stretch of the game headless on
# the user's data: the opening, each guild's first quest, the main quest
# and every ending, driving the player through lf.test's quest helpers.
# Same isolation and flags as test-play with a longer frame budget;
# CERTIFY_SCRIPTS selects a subset.  The long scripts (the main quest
# walk, its saves and the seven endings, minutes each) start first so a
# TEST_JOBS smaller than the list still ends with the short ones.
CERTIFY_ALL := $(sort $(wildcard tests/certify/*.lua))
CERTIFY_LONG := $(filter tests/certify/cert-mainquest.lua tests/certify/cert-save.lua \
	tests/certify/cert-endings-%.lua,$(CERTIFY_ALL))
CERTIFY_SCRIPTS ?= $(CERTIFY_LONG) $(filter-out $(CERTIFY_LONG),$(CERTIFY_ALL))
# CERTIFY_OPTIONS adds options to every script's run, e.g. a milestone's
# new options (-s ai.navigation=navmesh -s combat.poise=true).
CERTIFY_FRAMES ?= 2000000
CERTIFY_OPTIONS ?=
CERTIFY_FLAGS ?= --no-window --no-sound --no-yaml-config --no-c-config --no-mods \
	--new-game --seed 1 --fixed-dt 0.0166 --frames $(CERTIFY_FRAMES) $(CERTIFY_OPTIONS)

test-certify: bin
	@if [ -z "$(CERTIFY_SCRIPTS)" ]; then echo "No tests/certify/*.lua scripts."; fi; \
	$(RUN_PARALLEL) $(TEST_JOBS) CERTIFY "Certification scripts" $(CERTIFY_SCRIPTS) -- \
		$(abspath $(BIN)) $(CERTIFY_FLAGS) --saves-dir @SAVES@ --script @ITEM@

# M24: the brain (src/brain/, docs/brain/) plays the certifications.
# Each tests/brain/*.lua names a goal (the opening, a guild, the main
# quest, an ending), lets the brain play it from a new game headless and
# silent, and checks the certification's end states; the harness's
# actions refuse while the brain plays.  Items are SCRIPT:SEED.
#
#   test-brain-certify   one round with the live model (brain.provider;
#                        TypeSafe's Jev needs TYPESAFE_API_KEY): journals,
#                        logs and statuses in BRAIN_OUT
#   brain-train          BRAIN_ROUNDS rounds of it, a scoreboard each
#                        (tools/lf-brain-score.sh); the journals of the
#                        runs that passed are kept in BRAIN_JOURNALS
#   test-brain-replay    every scenario that has a kept journal, answered
#                        from it (no model, no network: deterministic)
#
# The journals hold the game's own text: they stay on this machine
# (BRAIN_JOURNALS), never in the repository.
BRAIN_ALL := $(sort $(wildcard tests/brain/*.lua))
BRAIN_SCENARIOS ?= $(BRAIN_ALL)
BRAIN_SEEDS ?= 1
BRAIN_ROUNDS ?= 1
BRAIN_FRAMES ?= 3000000
BRAIN_OPTIONS ?= -s ai.navigation=navmesh
BRAIN_JOBS ?= $(TEST_JOBS)
BRAIN_TRAIN_DIR ?= build/brain-train
BRAIN_OUT ?= $(BRAIN_TRAIN_DIR)/latest
BRAIN_JOURNALS ?= $(HOME)/.local/state/librefall/brain
# the story scenarios' start saves, story-SEED.yaml: games the brain itself
# played to the middle of the main quest (docs/brain/scenarios.org); real
# data like the journals, never in the repository
BRAIN_STORY ?= $(HOME)/.local/state/librefall/brain/story
BRAIN_ITEMS = $(foreach s,$(BRAIN_SCENARIOS),$(foreach n,$(BRAIN_SEEDS),$(s):$(n)))
BRAIN_ENV = LIBREFALL=$(abspath $(BIN)) BRAIN_FRAMES=$(BRAIN_FRAMES) BRAIN_OPTIONS="$(BRAIN_OPTIONS)" \
	BRAIN_STORY=$(BRAIN_STORY)

test-brain-certify: bin
	@if [ -z "$$TYPESAFE_API_KEY" ] && [ -z "$$OLLAMA_HOST" ]; then \
		echo "test-brain-certify: no model (TYPESAFE_API_KEY or OLLAMA_HOST): skipped"; exit 0; fi; \
	$(BRAIN_ENV) BRAIN_OUT=$(abspath $(BRAIN_OUT)) \
	$(RUN_PARALLEL) $(BRAIN_JOBS) BRAIN "Brain scenarios" $(BRAIN_ITEMS) -- \
		$(CURDIR)/tests/brain/run-scenario.sh live @ITEM@ @SAVES@; \
	status=$$?; $(CURDIR)/tools/lf-brain-score.sh $(abspath $(BRAIN_OUT)) > $(abspath $(BRAIN_OUT))/scoreboard.yaml; \
	echo "Scoreboard: $(BRAIN_OUT)/scoreboard.yaml"; exit $$status

brain-train: bin
	@status=0; for round in $$(seq 1 $(BRAIN_ROUNDS)); do \
		out=$(abspath $(BRAIN_TRAIN_DIR))/round-$$(date +%Y%m%dT%H%M%S)-$$round; \
		echo "== brain training round $$round of $(BRAIN_ROUNDS): $$out"; \
		$(MAKE) --no-print-directory test-brain-certify BRAIN_OUT=$$out || status=1; \
		mkdir -p $(BRAIN_JOURNALS); \
		for exit_file in $$out/*.exit; do \
			[ -e "$$exit_file" ] || continue; \
			if [ "$$(cat $$exit_file)" = "0" ]; then cp -- "$${exit_file%.exit}.jsonl" $(BRAIN_JOURNALS)/; fi; \
		done; \
		yq '.totals' $$out/scoreboard.yaml; \
	done; exit $$status

test-brain-replay: bin
	@items=""; for item in $(BRAIN_ITEMS); do \
		name=$$(basename "$${item%:*}" .lua)-$${item##*:}; \
		if [ -s "$(BRAIN_JOURNALS)/$$name.jsonl" ]; then items="$$items $$item"; \
		else echo "  BRAIN   $$item: no journal in $(BRAIN_JOURNALS): skipped"; fi; \
	done; \
	$(BRAIN_ENV) BRAIN_JOURNALS=$(BRAIN_JOURNALS) \
	$(RUN_PARALLEL) $(BRAIN_JOBS) BRAIN "Brain replays" $$items -- \
		$(CURDIR)/tests/brain/run-scenario.sh replay @ITEM@ @SAVES@

# Regenerate files derived from the LfConfig schema.  test-config fails
# when data/default-config.yaml drifts from the schema.
regen: bin tools
	@echo "  REGEN   data/default-config.yaml docs/configuration/reference.org docs/control/commands.org data/l10n/en.csv"
	@$(BIN) --generate-yaml-config > data/default-config.yaml
	@$(MKDIR_P) docs/configuration
	@$(BIN) --generate-config-reference > docs/configuration/reference.org
	@$(MKDIR_P) docs/control
	@$(BIN) --generate-control-reference > docs/control/commands.org
	@$(MKDIR_P) data/l10n
	@$(OUTDIR)/lf-l10n-scan $(sort $(LIB_SRCS) src/main.c) > data/l10n/en.csv.tmp && \
		mv data/l10n/en.csv.tmp data/l10n/en.csv

help:
	@echo "librefall $(VERSION) targets:"
	@echo "  all          libregnum + liblibrefall + librefall + tools (+ gir)"
	@echo "  deps         build the libregnum submodule"
	@echo "  lib          liblibrefall.a / .so and $(PC_FILE)"
	@echo "  bin          the librefall executable"
	@echo "  tools        lf-dump and other tools"
	@echo "  tests        build and run the hermetic GTest suite"
	@echo "  test-arena2  run reader tests against real Daggerfall data"
	@echo "  test-play    run tests/play/*.lua, then tests/certify/*.lua, headless against real data"
	@echo "  test-play-scripts  only tests/play/*.lua"
	@echo "  test-play-crux     the long play scripts (the Crux lever search, ~8 min)"
	@echo "  test-certify run tests/certify/*.lua: opening, guilds, main quest, endings"
	@echo "  test-window  run tests/window/*.lua in a window, keep screenshots"
	@echo "               (WINDOW_DISPLAY=auto|host|headless|xvfb, WINDOW_TIMEOUT=180, WINDOW_JOBS)"
	@echo "  gir          $(GIR_FILE) and $(TYPELIB_FILE)"
	@echo "  regen        regenerate default-config.yaml, the option and the control command references"
	@echo "  compile-commands  write compile_commands.json for clangd"
	@echo "  install-deps install (or, on an image-based host, print) the build packages"
	@echo "               (INSTALL_DEPS_ARGS=\"--print\", \"--dry-run\", \"--minimal\", \"--dev\")"
	@echo "  regen-deps   rewrite the package tables of README.org and docs/building.org"
	@echo "  appimage     build-appimage in a podman container: build/appimage/librefall-VERSION-ARCH.AppImage"
	@echo "  test-appimage  smoke-test that AppImage (LIBREFALL_ARENA2 adds a headless game)"
	@echo "  distrobox    build and install into a distrobox (DISTRO=fedora|ubuntu|arch, DISTROBOX_ARGS)"
	@echo "  build-container  podman images $(CONTAINER_REGISTRY)/librefall[-server]:$(VERSION)"
	@echo "  push-container   push them (needs podman login quay.io first)"
	@echo "  install      install library, binaries, headers, data, gir"
	@echo "  install-skill  copy skills/ to ~/.agents/skills and link Claude and Grok"
	@echo "               (install-skill-claude|grok|opencode, uninstall-skill, list-skill)"
	@echo "               (HOME=, or AGENTS_HOME CLAUDE_DIR GROK_DIR OPENCODE_DIR)"
	@echo "  test-install-skill  installer checks in a temporary home (also part of tests)"
	@echo "  clean        remove the current build type's outputs"
	@echo "  clean-all    remove every build output, and make clean in maintained submodules"
	@echo "  show-config  print the effective configuration"
	@echo ""
	@echo "Options: DEBUG=1 ASAN=1 UBSAN=1 BUILD_GIR=0 PREFIX=/usr TEST_JOBS=N (default: nproc)"
	@echo "         FEDORA_VERSION=$(FEDORA_VERSION) UBUNTU_VERSION=$(UBUNTU_VERSION) PACKAGING_JOBS=$(PACKAGING_JOBS)"

# The /librefall skill.  Same directories as agent-skills: a copy in
# $(AGENTS_HOME)/skills and links for Claude and Grok.  Not part of
# `install` (that target installs the game).  Passed on the recipe
# command line so a build does not inherit them.  docs/control/skill.org.
AGENTS_HOME ?= $(HOME)/.agents
CLAUDE_DIR ?= $(HOME)/.claude
GROK_DIR ?= $(HOME)/.grok
OPENCODE_DIR ?= $(HOME)/.config/opencode
SKILL_INSTALL_ENV = AGENTS_HOME="$(AGENTS_HOME)" CLAUDE_DIR="$(CLAUDE_DIR)" \
	GROK_DIR="$(GROK_DIR)" OPENCODE_DIR="$(OPENCODE_DIR)"

.PHONY: install-skill install-skill-claude install-skill-grok install-skill-opencode \
	uninstall-skill list-skill test-install-skill

install-skill:
	@$(SKILL_INSTALL_ENV) bash scripts/install-skill.sh install all

install-skill-claude install-skill-grok install-skill-opencode:
	@$(SKILL_INSTALL_ENV) bash scripts/install-skill.sh install $(patsubst install-skill-%,%,$@)

uninstall-skill:
	@$(SKILL_INSTALL_ENV) bash scripts/install-skill.sh uninstall all

list-skill:
	@$(SKILL_INSTALL_ENV) bash scripts/install-skill.sh list all

test-install-skill:
	@bash tests/install-skill.sh

include rules.mk
include packaging/packaging.mk

-include $(LIB_OBJS:.o=.d) $(BIN_OBJS:.o=.d)
