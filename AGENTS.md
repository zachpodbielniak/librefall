# AGENTS.md - librefall

Guide for AI agents and contributors working in this repository.

## Project Overview

librefall is a native GLib/GObject engine for The Elder Scrolls II: Daggerfall, built on
[libregnum](deps/libregnum) (the author's GObject game engine). It reads the original game data
(`ARENA2/`) from the user's own install and renders it with libregnum, adding Daggerfall Online
style features (third-person camera, real-time travel, MMO play, quality-of-life systems) and a
mod system built on libregnum's `LrgScripting` backends (Lua, Python, PyGObject, Gjs, crispy C,
native).

- Library: `liblibrefall` (`Lf` / `lf_` / `LF_`), GIR namespace `Librefall-1`
- Executable: `librefall`; tools in `tools/` (e.g. `lf-dump`)
- License: AGPL-3.0-or-later
- Status and phase plan: `docs/roadmap.org`; user manual: `docs/manual/`; docs index: `docs/00_index.org`;
  architecture: `docs/architecture.org`; current milestone contract: `docs/design/m23-contract.org`

## Build Commands

```bash
make                 # libregnum submodule + liblibrefall + librefall + tools + GIR
make lib bin tools   # librefall only (libregnum already built); LIBREGNUM_DIR=... for another tree
make DEBUG=1         # debug build in build/debug
make tests           # build AND run the hermetic GTest suite ("Test binaries passed: N, failed: 0")
make gir             # Librefall-1.gir / .typelib (scanner warnings are fatal)
make regen           # regenerate data/default-config.yaml + docs/configuration/reference.org
make test-arena2     # opt-in: readers and builders against real data ($LIBREFALL_ARENA2 or autodetected)
make test-play       # opt-in: tests/play/*.lua headless new games against real data
make test-window     # opt-in: tests/window/*.lua in the game window (display), keeps screenshots
make test-certify    # opt-in: tests/certify/*.lua: opening, guilds, main quest, endings (M7)
make tests TEST_JOBS=1   # test targets run nproc items at once after the build (tests/run-parallel.sh); 1 = serial, live output
make test-certify CERTIFY_OPTIONS="-s ai.navigation=navmesh"   # the certification with a milestone's options on
make DEBUG=1 ASAN=1 BUILD_GIR=0 deps tests   # sanitizers (build/sanitize)
make clean           # current build type; never `make -j clean all`
make install-skill   # copy skills/librefall to ~/.agents/skills and link Claude and Grok
```

Zero warnings across `make clean all`, `make clean tests` and `make gir`. Never silence a
warning with `-Wno-*`; fix the code.

## Directory Structure

```
src/
  librefall.h            umbrella header (only public include)
  lf-types.h lf-error.* lf-enums.* lf-version.h.in   core declarations
  main.c                 executable entry point (thin; logic lives in the library)
  config/                LfConfig (YAML schema), LfConfigCompiler (crispy C config)
  hooks/                 LfHookBus, LfHookEvent
  vfs/                   LfInstall, LfInstallLocator, LfVfs (ARENA2 + mod overlays)
  util/                  lf-fs (case-insensitive path helpers), the private perf log
  formats/ assets/ world/ game/ features/ mod/ scripting/   M1
  session/ physics/ interact/ ui/   M2 spine (docs/design/m2-contract.org)
  rules/ entity/ items/ combat/ save/ audio/ ui/windows/   M3 (docs/design/m3-contract.org)
  media/ game/states/ ui/windows/chargen/   M4 (docs/design/m4-contract.org)
  magic/ magic/effects/ ui/windows/magic/   M5 (docs/design/m5-contract.org)
  quest/ travel/ automap/ ui/addons/ save/classic/   lanes merged by the M6 contract
  society/ talk/ economy/ crime/ ui/windows/<area>/  M6 (docs/design/m6-contract.org)
  magic/special/ magic/artifacts/ quest/special/ ui/windows/{daedra,credits}/   M7 (docs/design/m7-contract.org)
  assets/                LfAssets, model batching and registry; the downloadable asset packs: the
                         catalogue (data/tables/asset-packs.yaml), the store (assets.dir, libarchive)
                         and the Nexus Mods client (--fetch-assets, docs/assets/fetching.org)
  mw/                    M9 U9.4: the opt-in Morrowind readers (install, BSA, ESM, NIF, KF, VFS)
  sandbox/               tooling lane: --sandbox, librefall's policy on libregnum's LrgSandbox
tools/                   standalone CLIs linked against liblibrefall; tools/lf-dump-*.c are
                         lf-dump subcommands (table in tools/lf-dump.h), not separate tools
tests/                   test-*.c, one GTest binary each (wildcards: no Makefile edit for new ones);
                         fixtures/lf-test-*.{c,h} synthetic data writers shared by the tests;
                         arena2/ real-data C tests (make test-arena2);
                         play/*.lua headless play-throughs (make test-play);
                         window/*.lua windowed checks with screenshots (make test-window);
                         certify/*.lua certification play-throughs (make test-certify);
                         perf/ the perf scenes (tests/perf/run-perf.sh SCENE, not a make target)
data/                    default-config.yaml (generated), default-config.c, example-config.c, mods/
                         (example mods and the example UI addon), tables/*.yaml (provenance-tagged
                         numeric tables, embedded into the library)
docs/                    org-mode documentation, one directory per subsystem; docs/manual/ is the
                         user manual, docs/api/headers.org maps every public header to its page,
                         docs/design/ holds the milestone contracts and the parity audit
deps/libregnum           engine submodule (brings graylib, raylib, yaml-glib, crispy)
packaging/               tooling lane: deps.yaml (the one package map), install-deps.sh, export-sources.sh,
                         distrobox.sh, appimage/, packaging.mk (make install-deps, appimage,
                         distrobox, build-container); Containerfile and .forgejo/ at the top
scripts/                 install-skill.sh (`make install-skill`)
skills/                  the /librefall agent skill (`skills/librefall/`)
trees/                   git worktrees for feature work (not committed)
```

## Workflow

- Work happens in a git worktree under `trees/<name>` on its own branch
  (`git worktree add trees/<name> -b <branch> master`), never in the main checkout; merging into
  master is the integration step's job.
- Commits follow Conventional Commits (`feat(scope): ...`, `fix`, `docs`, `test`, `refactor`, ...),
  without attribution or `Co-Authored-By` lines. Do not push unless asked, except that a
  version bump is always pushed with its tag (see Versioning).
- A milestone starts with its contract (below); units then implement exactly their files against
  the declared headers, with tests and docs in the same change; an integration step merges them
  in the contract's order and runs every target (`make clean all`, `make tests`, `make gir`, the
  ASAN build, `test-arena2`, `test-play`, `test-certify`, `test-window`).
- libregnum work happens in its own worktree (`git -C deps/libregnum worktree add
  ../../trees/<name> -b <branch> master`), built there, used with `LIBREGNUM_DIR=<that tree>`;
  never run `make deps`, `make clean` or a build inside the shared `deps/libregnum` checkout
  from a unit.
- Never mutate the host system to get a package: report the Fedora package name instead.
  New build or run-time packages go into `packaging/deps.yaml` (Fedora, Arch and Ubuntu names),
  then `make regen-deps`; `tests/test-packaging.c` fails when README.org or docs/building.org drift.

## Versioning

The version lives in `config.mk` (`VERSION_MAJOR`, `VERSION_MINOR`, `VERSION_MICRO`) and every
release on master carries an annotated tag `v<MAJOR>.<MINOR>.<MICRO>` (e.g. `v0.1.0`) on the
commit that sets it. `v0.1.0` is the first playable base game.

- **Micro** (+1): every change landing on master that changes what is built: bug fixes, patches,
  small features, options, polish (`fix`, `perf`, small `feat`, `refactor`). Changes that touch
  only docs, tests or tooling (`docs`, `test`, `ci`, `chore`) do not bump; they ride with the
  next release.
- **Minor** (+1, micro back to 0): a major feature: a new subsystem, a milestone, or anything
  that breaks compatibility with earlier versions (save format, config keys, mod/script API,
  hook values, GIR API).
- **Major**: never bumped without asking the user first.
- `API_VERSION` (GIR namespace) and `SO_VERSION` are separate and not changed by these bumps.

One bump per landing, the highest kind it contains: an integration that merges several units
bumps once (minor if any unit is a major feature, else micro).

- **Every landing is released at once.** Each landing on master that changes the build (a fix,
  a feature, a unit merged between milestones, an integration step) bumps micro, is tagged and
  pushed immediately; nothing that changes the build waits on master untagged for a later
  release.
- **Milestones set the minor.** A milestone's completion bumps the minor to the version the
  roadmap gives it (`docs/roadmap.org`: M8 `v0.2.0`, M9 `v0.3.0`, M10 `v0.4.0` ... M19
  `v0.13.0`, M21 `v0.14.0`, M22 `v0.15.0`, M23 `v0.16.0`; M20 is unscheduled), micro back to 0. Units merged before the milestone completes are micros of the
  previous minor. Tag the milestone right after `make clean all`, `make tests` and `make gir`
  pass with zero warnings; the long opt-in suites (the ASAN build, `test-arena2`, `test-play`,
  `test-certify`, `test-window`) run afterwards, and every fix they need lands as its own micro
  (`v0.3.1`, `v0.3.2`, ...), each tagged and pushed (libregnum's master first when it changed).

- **Merging a branch** (the usual case): bump in the merge commit itself, so the tag marks the
  merge and the branch never carries a version:

  ```bash
  git merge --no-ff --no-commit feat/x     # resolve conflicts if any
  $EDITOR config.mk                        # bump VERSION_MINOR or VERSION_MICRO
  make clean all && make tests             # the targets the change needs
  git commit                               # merge message names the new version
  git tag -a v0.2.0 -m 'v0.2.0'
  git push origin master v0.2.0
  ```

  Fast-forward merges have no commit to hold the bump; use `--no-ff`. A merge that lands only
  docs/tests may fast-forward and is not tagged.
- **Working directly on master**: bump `config.mk` in the change's own commit (or, for a run of
  commits, in the last one), then tag that commit and push it with the tag.
- Tag only a commit whose `config.mk` matches the tag, after its build and tests pass; never move
  or delete a pushed tag; a broken release is fixed by the next micro.

## Code Style

- C, `gcc -std=gnu89`; declarations at the top of blocks; TAB indentation (4 columns).
- `/* */` comments only, never `//`. Comment the why, ownership and failure behaviour.
- Types `LfPascalCase`, functions/variables `lf_snake_case`, macros `LF_UPPER_CASE`; never camelCase.
- Return type on its own line; multi-line parameter lists close with `){`:

```c
gboolean
lf_thing_do(
	LfThing  *self,
	GError  **error
){
	g_autoptr(GBytes) data = NULL;

	return TRUE;
}
```

- Every cast names its type. `g_autoptr`/`g_autofree`/`g_steal_pointer` for ownership.
- New files start with a header comment and `SPDX-License-Identifier: AGPL-3.0-or-later`.
- Public API documentation (gtk-doc/GIR annotations) lives in the **header**; the `.c` file uses
  plain `/*` comments for the same functions, otherwise the scanner reports duplicates.
- Headers are guarded with `LIBREFALL_INSIDE`/`LIBREFALL_COMPILATION` and added to `librefall.h`.
  Private headers end in `-private.h`; they are neither installed nor scanned.

## GObject Patterns

- Leaf types: `G_DECLARE_FINAL_TYPE`. Derivable only for real extension points (features).
- Value records shared across APIs: reference-counted boxed types (see `LfInstall`).
- Enums are registered with `G_DEFINE_ENUM_TYPE`; their value nicks are the stable names used by
  YAML and scripts (`"third-person"`, `"location-enter"`). Use `lf_enum_from_nick()`.
- Recoverable failures return `GError` in the `LF_ERROR` domain; `g_return_*` guards are for
  programming errors only, never for validating data files.

## Configuration and Hooks

- `LfConfig` GObject properties **are** the configuration schema. Property `section-key` maps to
  YAML `section.key`. Adding an option = adding a property in `src/config/lf-config.c`, then
  `make regen` (a test fails if `data/default-config.yaml` is stale).
- Precedence: defaults < YAML < C config < CLI. The data path differs: `LIBREFALL_ARENA2` > `--arena2`
  > C config > `arena2.path` > autodetect. An explicitly set but broken path is an error, never a
  silent fallback.
- YAML loading stages and validates everything before applying; bad input leaves state unchanged.
- The C config (`config.c`) exports `lf_config_init(LfConfig *, LfHookBus *)`. It is compiled with
  crispy, cached, made resident, and rolled back (options restored, `c-config`-owned hooks removed)
  when it returns FALSE.
- Hook points are `LfHookPoint`; each has a reduction (broadcast, consumable, transform, decision)
  defined in `lf_hook_point_get_reduction()`. Adding a hook point means: enum value + nick, a case
  in the reduction switch, and an entry in `docs/hooks/reference.org` listing its event fields.

## Mods and Scripting

Mods use libregnum's `LrgModManager` (`mod.yaml` manifests) and `LrgScripting` backends, driven by
`LfModHost` (`src/mod/`). Scripts reach the engine through `LfScriptApi` (`src/scripting/`): the hook
bus by function *name* (`lf.on("location-enter", "on_enter", 0)`), `lf.config_get/set`, `lf.log`,
`lf.event_*`, and for PyGObject/Gjs the full `Librefall-1` typelib plus `hooks`/`config` globals.
Every handler a mod connects (including C API handlers, via the bus's default owner) is owned by the
mod id; the host removes hooks and VFS overlays *before* libregnum unloads the mod, because unloading
closes crispy/native modules. Which `LRG_HAS_*` backends exist is probed in `config.mk` with the same
pkg-config checks as libregnum; tests skip a backend only when the linked libregnum lacks it
(`lrg_scripting_manager_is_available()`). See `docs/mods/`.

Script API host functions live in area modules (`src/scripting/lf-script-api-<area>.c`) listed in
`LF_SCRIPT_API_MODULES` (`lf-script-api-private.h`); add an area with one file and one line.

## Milestone Contracts

Each milestone starts with a contract unit that alone edits the shared files (`src/lf-enums.h`, hook
reductions and `docs/hooks/reference.org`, `src/config/lf-config.c` + `make regen`, `src/main.c`,
`src/librefall.h`, the script API module list, the lf-dump command table) and documents who owns
which file in `docs/design/<milestone>-contract.org`. Hook point values are append-only.

## libregnum and Dependency Policy

- Generic engine features (billboards, terrain streaming, mesh collision, MIDI, sky, palette
  textures) belong **upstream** in libregnum or graylib, as separate commits with their own tests
  and `docs/modules/*/index.org`, following libregnum's AGENTS.md.
- Only modify repositories hosted at `git.podbielniak.com` / `git-ssh.podbielniak.com`,
  `gitlab.com/zachpodbielniak` or `gitlab.com/copyleft-games`.
- **Never modify third-party code**: raylib (and its raudio/raygui/rpng/rres), steamworks_sdk,
  manifold, solvespace, or any vendored library. Wrap it instead.

## Licensing and Porting Rules

- Daggerfall Unity (MIT) and Daggerfall Online (MIT) code may be ported; keep the notices in the
  file header and in `docs/licenses.org`.
- Do **not** port DFO's OpenMW-derived `mw*` files (GPLv3, need Morrowind data) or DFO vendor mods
  whose only license is "permission granted to Mac" (eye-of-the-beholder, immersive-travel,
  horse-cart-and-cargo, grimoire-ui, low-poly-trees, weapon-widget, ...). Re-derive those features
  from their behaviour descriptions.
- Never commit or redistribute Bethesda game data, quest/book transcriptions or repainted textures.
- Morrowind assets are opt-in and read from the user's own Morrowind install (`Morrowind.bsa`,
  the `.esm` masters, loose `meshes/`/`textures/`), exactly like ARENA2: never committed, never
  required. The readers (TES3 BSA, ESM, NIF, KF, DDS) are written from public format
  descriptions; the `mw*` exclusion above still applies to DFO's code.

## Testing

- `tests/test-<area>.c`, GTest, one binary each; `make tests` builds and runs them all, and `tests/install-skill.sh`.
- Tests are hermetic: `G_TEST_OPTION_ISOLATE_DIRS`, fake home trees, synthetic data files
  (`tests/fixtures/lf-test-*`). Nothing may read the developer's real home, Steam library or
  ARENA2; tests may read the source tree (`LF_DEV_PROJECT_DIR`), e.g. data/ and docs/.
- Real game data is opt-in and never committed:

  | Target | What | Isolation |
  |--------|------|-----------|
  | `make test-arena2` | `tests/arena2/*.c` against the autodetected install | finds the install, then `g_test_init(G_TEST_OPTION_ISOLATE_DIRS)` |
  | `make test-play` | `tests/play/*.lua`, headless, `--seed 1 --fixed-dt 0.0166` | XDG dirs and `--saves-dir` in temporary directories |
  | `make test-window` | `tests/window/*.lua` in the game window, one PNG per step | the same; `WINDOW_DISPLAY=auto` uses a private headless mutter when installed (`host` to watch) |
  | `make test-certify` | `tests/certify/*.lua`: opening, guilds' first quests, main quest, endings | the same as test-play |
  | `make test-brain-certify` | `tests/brain/*.lua`: the certifications played by the brain (M24) with the live decision model; journals in `BRAIN_OUT` | the same; skipped without a model |
  | `make test-brain-replay` | the same scenarios answered from the kept journals (no model, no network) | the same |
  | `tests/perf/run-perf.sh SCENE` | perf scenes with the frame timing log | the same |

- Every test, real-data test, play, window, certify or perf script points `saves.dir` and the XDG
  directories at temporary directories, `XDG_RUNTIME_DIR` included (control and MCP sockets, the
  multibox channel; `tests/isolate-env.sh`, `lf_isolate_env`, which every runner sources); manual
  runs (headless, `librefallctl`, MCP, agents' demos) use `--saves-dir` and scratch XDG
  directories too, or an agent's own `--profile`, never the user's files
  (`docs/manual/headless.org`, "Your own files").
- The brain (M24, `src/brain/`, `docs/brain/`): a decision model (TypeSafe's Jev through
  libregnum's `LrgDecider`, `AI=1`) plays through the control layer's commands and the game's
  services, never the certification harness's actions (they refuse while it plays) and never a
  task set by hand. Its questions are synchronous, so a journal replays a run exactly. Brain
  journals hold the game's own text: they stay in `~/.local/state/librefall/brain/`, never in the
  repository. Every brain run is headless and silent (`tests/brain/run-scenario.sh`).
- Every test runner and every manual or agent run of the game passes `--no-sound` (`audio.enabled`
  false): the sound device is never opened, so parallel windows do not play into the user's ears.
  `PLAY_FLAGS`, `WINDOW_FLAGS`, `CERTIFY_FLAGS`, `tests/perf/run-perf.sh` and the real-data spawners
  already do.
- What is drawn is checked with `make test-window`: review its PNGs (build/<type>/screenshots)
  after rendering, UI or camera changes; never commit them (they show the user's game art).
- Performance: `--perf-log FILE` (or `LIBREFALL_PERF_LOG`) logs the frame stages; the targets
  and scenes are in `docs/world/performance.org`.
- Once a milestone is integrated, tests assert the real behaviour; skips are only for missing
  real data or opt-in devices, never for contract stubs.
- Cover failure paths: malformed input returns `GError`, never crashes (`make DEBUG=1 ASAN=1 BUILD_GIR=0 deps tests`, built into `build/sanitize`).
  `tests/lsan.supp` may only suppress leaks inside third-party code (GLFW, Mesa), never ours.
- Sessions that tick play random ambient sounds (`LfAmbience`): tests that count sounds skip them
  with `lf_ambience_clip_is_ambient()` instead of relying on a seed.
- `tests/test-m7-docs.c` keeps the docs honest: every docs directory has a `00_index.org` linking
  all its pages, every `file:` link resolves, every public header is listed in
  `docs/api/headers.org` (or named by a page), and the manual names every config key, input
  action and long CLI option. A new header, option, action or flag therefore comes with its docs.

## Documentation

- Org-mode under `docs/`, one directory per subsystem, each with a `00_index.org` that links every
  page; updated in the same change as the code.
- Player-facing changes also update the user manual (`docs/manual/`): options in `options.org`,
  keys in `controls.org`, flags in `command-line.org`, behaviour in the relevant page.
- New public headers get a row in `docs/api/headers.org` pointing at their design page.
- Hooks are documented in `docs/hooks/reference.org`, script functions in
  `docs/mods/scripting-api.org`, ports in `docs/licenses.org`.

## Things to Avoid

- No meson/cmake, no Dockerfile (Containerfile + podman only), no `make install` unless asked.
- No `//` comments, no mid-block declarations, no camelCase.
- Do not add options, hooks or properties without a use and documentation.
- Do not write markdown docs other than this file; documentation is org-mode under `docs/`.
- Do not create `CLAUDE.md`; this file is the agent guide.
