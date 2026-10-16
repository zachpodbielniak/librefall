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
- Status and phase plan: `docs/roadmap.org`

## Build Commands

```bash
make                 # libregnum submodule + liblibrefall + librefall + tools + GIR
make DEBUG=1         # debug build in build/debug
make tests           # build AND run the hermetic GTest suite
make gir             # Librefall-1.gir / .typelib (scanner warnings are fatal)
make regen           # regenerate data/default-config.yaml + docs/configuration/reference.org
make test-arena2     # opt-in: readers against real data ($LIBREFALL_ARENA2 or autodetected)
make test-play       # opt-in: tests/play/*.lua headless new games against real data
make test-window     # opt-in: tests/window/*.lua in the game window (display), keeps screenshots
make clean           # current build type; never `make -j clean all`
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
  vfs/                   LfInstall, LfInstallLocator (+ ARENA2 archives, later)
  util/                  lf-fs (case-insensitive path helpers)
  formats/ assets/ world/ game/ features/ mod/ scripting/   (added per roadmap phase)
  session/ physics/ interact/ ui/   M2 spine (see docs/design/m2-contract.org)
  rules/ entity/ items/ combat/ save/ audio/ ui/windows/   M3 (docs/design/m3-contract.org)
  media/ game/states/ ui/windows/chargen/   M4 (docs/design/m4-contract.org)
  magic/ magic/effects/ ui/windows/magic/   M5 (docs/design/m5-contract.org)
  quest/ travel/ automap/ ui/addons/ save/classic/   lanes merged by the M6 contract
  society/ talk/ economy/ crime/ ui/windows/<area>/  M6 (docs/design/m6-contract.org)
tools/                   standalone CLIs linked against liblibrefall; tools/lf-dump-*.c are
                         lf-dump subcommands (table in tools/lf-dump.h), not separate tools
tests/                   test-*.c, one GTest binary each; tests/arena2/ is opt-in;
                         tests/play/*.lua are scripted play-throughs (make test-play, opt-in);
                         tests/window/*.lua windowed checks with screenshots (make test-window)
data/                    default-config.yaml (generated), default-config.c, example-config.c, mods/,
                         tables/*.yaml (provenance-tagged numeric tables, embedded into the library)
docs/                    org-mode documentation, one directory per subsystem
deps/libregnum           engine submodule (brings graylib, raylib, yaml-glib, crispy)
```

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

## Testing

- `tests/test-<area>.c`, GTest, one binary each; `make tests` builds and runs them all.
- Tests are hermetic: `G_TEST_OPTION_ISOLATE_DIRS`, fake home trees, synthetic data files. Nothing
  may read the developer's real home, Steam library or ARENA2.
- Tests touching real game data go in `tests/arena2/` and run only via `make test-arena2`.
- Nothing may write to the developer's real saves: `make test-play` and `make test-window` pass
  `--saves-dir` with a temporary directory; manual headless runs that save use `--saves-dir` too.
- What is drawn is checked with `make test-window`: review its PNGs (build/<type>/screenshots)
  after rendering, UI or camera changes; never commit them (they show the user's game art).
- Once a milestone is integrated, tests assert the real behaviour; skips are only for missing
  real data or opt-in devices, never for contract stubs.
- Cover failure paths: malformed input returns `GError`, never crashes (`make DEBUG=1 ASAN=1 BUILD_GIR=0 deps tests`, built into `build/sanitize`).
  `tests/lsan.supp` may only suppress leaks inside third-party code (GLFW, Mesa), never ours.
- Sessions that tick play random ambient sounds (`LfAmbience`): tests that count sounds skip them
  with `lf_ambience_clip_is_ambient()` instead of relying on a seed.

## Things to Avoid

- No meson/cmake, no Dockerfile (Containerfile + podman only), no `make install` unless asked.
- No `//` comments, no mid-block declarations, no camelCase.
- Do not add options, hooks or properties without a use and documentation.
- Do not write markdown docs other than this file; documentation is org-mode under `docs/`.
- Do not create `CLAUDE.md`; this file is the agent guide.
