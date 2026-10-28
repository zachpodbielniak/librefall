/*
 * main.c - librefall entry point
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Startup order:
 *   1. command line parsed; informational flags exit early
 *   2. YAML configuration
 *   3. C configuration (compiled with crispy, may connect hooks)
 *   4. command line overrides
 *   5. Daggerfall data directory resolved (LIBREFALL_ARENA2 wins)
 *   6. mods discovered and loaded (overlays over ARENA2, script handlers);
 *      with --sandbox the process is sandboxed right after (tooling lane)
 *   7. a new game (the default: LfSession + LfNewGame, windowed through
 *      LfGame or headless with --no-window), or the viewer when a viewer
 *      flag is given (--location, --dungeon, --building, --overworld,
 *      --list-locations): one scene, or the streamed overworld
 */

#include "librefall.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <math.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <signal.h>
#include <glib-unix.h>

/* exit codes */
#define LF_EXIT_OK          (0)
#define LF_EXIT_USAGE       (1)
#define LF_EXIT_NO_DATA     (2)
#define LF_EXIT_CONFIG      (3)
#define LF_EXIT_GAME        (4)  /* the session, new game or game loop failed */
#define LF_EXIT_SCRIPT      (5)  /* --script could not be loaded */
#define LF_EXIT_TIMEOUT     (6)  /* --script never called lf.test.quit() */
#define LF_EXIT_LOAD        (7)  /* --load could not restore the slot */
#define LF_EXIT_UPGRADE     (8)  /* --upgrade-saves could not convert a slot */
#define LF_EXIT_VR          (9)  /* --vr: no OpenXR runtime, headset or VR build */
#define LF_EXIT_SANDBOX     (10) /* --sandbox could not be applied */
#define LF_EXIT_CONTROL     (11) /* --headless: the control socket could not be opened */
#define LF_EXIT_ASSETS      (12) /* --fetch-assets / --install-asset left a pack uninstalled */
#define LF_EXIT_BRAIN       (13) /* --brain: the brain failed or could not start */

static gchar     *opt_config = NULL;
static gchar     *opt_c_config = NULL;
static gboolean   opt_no_c_config = FALSE;
static gboolean   opt_no_yaml_config = FALSE;
static gboolean   opt_recompile = FALSE;
static gboolean   opt_generate_yaml = FALSE;
static gboolean   opt_generate_c = FALSE;
static gboolean   opt_generate_l10n = FALSE;
static gboolean   opt_generate_reference = FALSE;
static gchar     *opt_arena2 = NULL;
static gboolean   opt_list_installs = FALSE;
static gchar     *opt_camera = NULL;
static gchar     *opt_location = NULL;
static gchar     *opt_region = NULL;
static gchar     *opt_dungeon = NULL;
static gchar     *opt_building = NULL;
static gboolean   opt_overworld = FALSE;
static gboolean   opt_list_locations = FALSE;
static gboolean   opt_list_features = FALSE;
static gboolean   opt_no_window = FALSE;
static gboolean   opt_list_mods = FALSE;
static gboolean   opt_list_packs = FALSE;
static gchar     *opt_assets_dir = NULL;
static gchar     *opt_fetch_assets = NULL;
static gchar    **opt_install_asset = NULL;
static gchar     *opt_asset_pack = NULL;
static gboolean   opt_list_assets = FALSE;
/* M9 (U9.1): the replacement packs, handed to the game's Overhauls window */
static LfOverhauls *replacement_packs = NULL;
static gboolean   opt_no_mods = FALSE;
static gboolean   opt_new_game = FALSE;
static gboolean   opt_quick_start = FALSE;
static gboolean   opt_start_in_dungeon = FALSE;
static gboolean   opt_no_start_in_dungeon = FALSE;
static gchar     *opt_start_cell = NULL;
static gchar     *opt_script = NULL;
static gint       opt_frames = 0;
/* text, not a number: the unset flag and an out-of-range value must
 * stay distinct.  Parsed in check_new_game() into the *_value fields. */
static gchar     *opt_seed_text = NULL;
static gboolean   opt_seed_set = FALSE;
static gint       opt_seed_value = 0;
static gchar     *opt_fixed_dt_text = NULL;
static gboolean   opt_fixed_dt_set = FALSE;
static gdouble    opt_fixed_dt_value = 0.0;
static gchar     *opt_load = NULL;
static gboolean   opt_list_saves = FALSE;
static gboolean   opt_upgrade_saves = FALSE;
static gchar     *opt_saves_dir = NULL;
static gchar     *opt_perf_log = NULL;
static gchar     *opt_profile = NULL;
static gchar    **opt_set = NULL;
static gchar     *opt_spells = NULL;
static gboolean   opt_unlimited_magicka = FALSE;
static gboolean   opt_god_mode = FALSE;
static gboolean   opt_no_sound = FALSE;
static gboolean   opt_vr = FALSE;
static gboolean   opt_tab_targeting = FALSE;
static gboolean   opt_sandbox = FALSE;
static gchar     *opt_quest_source = NULL;
static gchar     *opt_dfu_path = NULL;
static gchar    **opt_start_quest = NULL;
static gint       opt_import_classic = -1;
static gboolean   opt_list_classic_saves = FALSE;
static gboolean   opt_verbose = FALSE;
static gboolean   opt_version = FALSE;
static gboolean   opt_license = FALSE;
/* M16 (U16.4): start N clients of one's own side by side */
static gint       opt_multibox = 0;
static gchar     *opt_box_command = NULL;
/* the modern UI for this run (lf_config_apply_modern_ui()), not saved */
static gboolean   opt_modern_ui = FALSE;
/* M22 (U22.1): headless play, the control socket, autoplay */
static gboolean   opt_headless = FALSE;
static gboolean   opt_no_control = FALSE;
static gchar     *opt_time_scale_text = NULL;
static gboolean   opt_time_scale_set = FALSE;
static gdouble    opt_time_scale_value = 1.0;
static gchar     *opt_autoplay = NULL;
static gchar     *opt_brain = NULL;
static gboolean   opt_generate_control_reference = FALSE;
/* the game's control layer (headless always, windowed with control.enabled) */
static LfControl *game_control = NULL;
/* M22 (U22.2): the MCP server (docs/control/mcp.org) */
static gboolean   opt_mcp = FALSE;
static gchar     *opt_mcp_socket = NULL;
static gboolean   opt_mcp_stdio = FALSE;
static gchar     *opt_mcp_http = NULL;

static GOptionEntry entries[] = {
	{ "config", 'c', 0, G_OPTION_ARG_FILENAME, &opt_config,
	  "Use this YAML configuration file", "FILE" },
	{ "c-config", 0, 0, G_OPTION_ARG_FILENAME, &opt_c_config,
	  "Use this C configuration source", "FILE" },
	{ "no-c-config", 0, 0, G_OPTION_ARG_NONE, &opt_no_c_config,
	  "Skip the C configuration", NULL },
	{ "no-yaml-config", 0, 0, G_OPTION_ARG_NONE, &opt_no_yaml_config,
	  "Skip the YAML configuration (built-in defaults only)", NULL },
	{ "recompile", 0, 0, G_OPTION_ARG_NONE, &opt_recompile,
	  "Force-compile the C configuration and exit", NULL },
	{ "generate-yaml-config", 0, 0, G_OPTION_ARG_NONE, &opt_generate_yaml,
	  "Print the default YAML configuration and exit", NULL },
	{ "generate-c-config", 0, 0, G_OPTION_ARG_NONE, &opt_generate_c,
	  "Print the C configuration template and exit", NULL },
	{ "generate-config-reference", 0, 0, G_OPTION_ARG_NONE, &opt_generate_reference,
	  "Print the option reference as org-mode and exit", NULL },
	{ "generate-l10n-template", 0, 0, G_OPTION_ARG_NONE, &opt_generate_l10n,
	  "Print the engine's English string table (Librefall_Strings.csv) and exit", NULL },
	{ "arena2", 'a', 0, G_OPTION_ARG_FILENAME, &opt_arena2,
	  "Daggerfall install root, DAGGER or ARENA2 directory", "DIR" },
	{ "list-installs", 0, 0, G_OPTION_ARG_NONE, &opt_list_installs,
	  "List every Daggerfall install found and exit", NULL },
	{ "camera", 0, 0, G_OPTION_ARG_STRING, &opt_camera,
	  "Start camera: free, first-person (first), third-person (third)", "MODE" },
	{ "location", 'l', 0, G_OPTION_ARG_STRING, &opt_location,
	  "Start at this location", "NAME" },
	{ "region", 'r', 0, G_OPTION_ARG_STRING, &opt_region,
	  "Region of the start location (disambiguation)", "NAME" },
	{ "dungeon", 'd', 0, G_OPTION_ARG_STRING, &opt_dungeon,
	  "Enter the dungeon of this location", "NAME" },
	{ "building", 'b', 0, G_OPTION_ARG_STRING, &opt_building,
	  "Enter building N of block (X,Y) of --location (X,Y:N, or N for block 0,0)",
	  "[X,Y:]N" },
	{ "overworld", 'o', 0, G_OPTION_ARG_NONE, &opt_overworld,
	  "Start on the streamed overworld at --location (or world.start-location)", NULL },
	{ "list-locations", 0, 0, G_OPTION_ARG_NONE, &opt_list_locations,
	  "List locations (all, or of --region) and exit", NULL },
	{ "list-features", 0, 0, G_OPTION_ARG_NONE, &opt_list_features,
	  "List optional features with their configured state and exit", NULL },
	{ "no-window", 0, 0, G_OPTION_ARG_NONE, &opt_no_window,
	  "Build the scene (or load the overworld), print statistics and exit (no graphics)", NULL },
	{ "list-mods", 0, 0, G_OPTION_ARG_NONE, &opt_list_mods,
	  "Load the mods, print id, version, type and state, and exit", NULL },
	{ "list-packs", 0, 0, G_OPTION_ARG_NONE, &opt_list_packs,
	  "Find the replacement packs (replacements.dir), print their order, state and contents, "
	  "and exit", NULL },
	{ "assets-dir", 0, 0, G_OPTION_ARG_FILENAME, &opt_assets_dir,
	  "Directory of the downloaded asset packs for this run (assets.dir)", "DIR" },
	{ "fetch-assets", 0, 0, G_OPTION_ARG_STRING, &opt_fetch_assets,
	  "Download asset packs from Nexus Mods with your API key into assets.dir and exit: all, "
	  "or pack ids separated by commas (the packs they require come too)", "LIST" },
	{ "install-asset", 0, 0, G_OPTION_ARG_FILENAME_ARRAY, &opt_install_asset,
	  "Install an asset pack from an archive you downloaded or from the site's nxm:// link "
	  "and exit (repeatable)", "FILE|NXM" },
	{ "asset-pack", 0, 0, G_OPTION_ARG_STRING, &opt_asset_pack,
	  "The pack id one --install-asset archive installs as, when its file name does not say", "ID" },
	{ "list-assets", 0, 0, G_OPTION_ARG_NONE, &opt_list_assets,
	  "List the asset packs: installed or not, version, Nexus file id and the option that "
	  "turns each on, and exit", NULL },
	{ "no-mods", 0, 0, G_OPTION_ARG_NONE, &opt_no_mods,
	  "Start without loading any mod", NULL },
	{ "new-game", 'n', 0, G_OPTION_ARG_NONE, &opt_new_game,
	  "Start a new game (the default without a viewer flag)", NULL },
	{ "quick-start", 'q', 0, G_OPTION_ARG_NONE, &opt_quick_start,
	  "Start new games with the quick-start character (start.quick-character)", NULL },
	{ "start-in-dungeon", 0, 0, G_OPTION_ARG_NONE, &opt_start_in_dungeon,
	  "New game starts inside the start location's dungeon (start.in-dungeon=true)", NULL },
	{ "no-start-in-dungeon", 0, 0, G_OPTION_ARG_NONE, &opt_no_start_in_dungeon,
	  "New game starts outside (start.in-dungeon=false)", NULL },
	{ "start-cell", 0, 0, G_OPTION_ARG_STRING, &opt_start_cell,
	  "New game start world map pixel (start.cell-x, start.cell-y)", "X,Y" },
	{ "spells", 0, 0, G_OPTION_ARG_FILENAME, &opt_spells,
	  "Read the standard spells from this SPELLS.STD (magic.spells-path)", "FILE" },
	{ "unlimited-magicka", 0, 0, G_OPTION_ARG_NONE, &opt_unlimited_magicka,
	  "The player's spells cost nothing (debug.unlimited-magicka)", NULL },
	{ "god-mode", 0, 0, G_OPTION_ARG_NONE, &opt_god_mode,
	  "The player takes no damage (debug.god-mode)", NULL },
	{ "no-sound", 0, 0, G_OPTION_ARG_NONE, &opt_no_sound,
	  "Never open the sound device: no sound effects, music, ambience or cinematic sound "
	  "(audio.enabled false)", NULL },
	{ "quest-source", 0, 0, G_OPTION_ARG_STRING, &opt_quest_source,
	  "Where quests come from: qbn, dfu or qbn+dfu-override (quests.source)", "MODE" },
	{ "dfu-path", 0, 0, G_OPTION_ARG_FILENAME, &opt_dfu_path,
	  "A Daggerfall Unity install for quest text (quests.dfu-path)", "PATH" },
	{ "start-quest", 0, 0, G_OPTION_ARG_STRING_ARRAY, &opt_start_quest,
	  "Start this quest when the new game starts (repeatable)", "NAME" },
	{ "import-classic", 0, 0, G_OPTION_ARG_INT, &opt_import_classic,
	  "Import classic save SAVE<N> (0..5) beside ARENA2 after the new game starts", "N" },
	{ "list-classic-saves", 0, 0, G_OPTION_ARG_NONE, &opt_list_classic_saves,
	  "List the classic saves beside ARENA2 and exit", NULL },
	{ "script", 0, 0, G_OPTION_ARG_FILENAME, &opt_script,
	  "Run this script (.lua, .py, .js, .c) after world-ready, or with the windowed "
	  "front end; see tests/play/README.org", "FILE" },
	{ "frames", 0, 0, G_OPTION_ARG_INT, &opt_frames,
	  "With --no-window: simulation frames to run (with --script, 0 runs until lf.test.quit)", "N" },
	{ "seed", 0, 0, G_OPTION_ARG_STRING, &opt_seed_text,
	  "Seed of the simulation's random source (debug.seed; 0 .. 2147483647, "
	  "0 seeds from the clock)", "N" },
	{ "fixed-dt", 0, 0, G_OPTION_ARG_STRING, &opt_fixed_dt_text,
	  "Fixed simulation tick in seconds (debug.fixed-dt; 0 .. 1, "
	  "0 follows the frame time)", "S" },
	{ "load", 0, 0, G_OPTION_ARG_STRING, &opt_load,
	  "Start by loading a save slot instead of a new game (quicksave, autosave or a name)", "SLOT" },
	{ "list-saves", 0, 0, G_OPTION_ARG_NONE, &opt_list_saves,
	  "List the save slots of saves.dir and exit", NULL },
	{ "upgrade-saves", 0, 0, G_OPTION_ARG_NONE, &opt_upgrade_saves,
	  "Convert every save slot of saves.dir written by an older librefall to the current "
	  "format (originals kept as SLOT.vN.yaml) and exit", NULL },
	{ "saves-dir", 0, 0, G_OPTION_ARG_FILENAME, &opt_saves_dir,
	  "Directory of save games (saves.dir)", "DIR" },
	{ "perf-log", 0, 0, G_OPTION_ARG_FILENAME, &opt_perf_log,
	  "Write the frame timing breakdown to FILE, - for stderr (debug.perf-log)", "FILE" },
	{ "profile", 0, 0, G_OPTION_ARG_STRING, &opt_profile,
	  "Use the profile NAME: its own configuration, key bindings, saves and account files "
	  "(created when missing; default: the default profile)", "NAME" },
	{ "set", 's', 0, G_OPTION_ARG_STRING_ARRAY, &opt_set,
	  "Override an option, e.g. -s video.fov=75 (repeatable)", "KEY=VALUE" },
	{ "vr", 0, 0, G_OPTION_ARG_NONE, &opt_vr,
	  "Play in a VR headset through OpenXR (video.vr); exit 9 without a runtime or headset", NULL },
	{ "sandbox", 0, 0, G_OPTION_ARG_NONE, &opt_sandbox,
	  "Run sandboxed (sandbox.enabled): no programs, no writes but the saves and saved variables, "
	  "no network offline; exit 10 when the sandbox cannot be applied", NULL },
	{ "verbose", 'v', 0, G_OPTION_ARG_NONE, &opt_verbose,
	  "Print debug messages", NULL },
	{ "version", 'V', 0, G_OPTION_ARG_NONE, &opt_version,
	  "Print version and exit", NULL },
	{ "license", 0, 0, G_OPTION_ARG_NONE, &opt_license,
	  "Print license information and exit", NULL },
	{ "multibox", 0, 0, G_OPTION_ARG_INT, &opt_multibox,
	  "Start N (2 .. 10) clients of your own in a multibox layout: profiles BASE-1 .. BASE-N (BASE: "
	  "--profile, else box), one local broadcast group led by the first, the windows placed through "
	  "gowl or sway (multibox.layout, multibox.placement); the other options go to every client", "N" },
	{ "box-command", 0, 0, G_OPTION_ARG_STRING, &opt_box_command,
	  "Send a command to a running --multibox launch of group BASE (--profile, else box) and print "
	  "its answer: main N, swap A B, focus N, next, previous, lineup, layout [NAME], broadcast on|off "
	  "[GROUP], round-robin on|off, label N TEXT, save, restore, status", "LINE" },
	{ "modern-ui", 0, 0, G_OPTION_ARG_NONE, &opt_modern_ui,
	  "Use the modern UI for this run, without saving it: ui.skin=plus, ui.modern-hud, "
	  "ui.modern-talk-style, ui.item-tooltips, ui.enhanced-item-lists, ui.map-window=unified, "
	  "ui.shop-quality=hud (-s options still override)", NULL },
	{ "tab-targeting", 0, 0, G_OPTION_ARG_NONE, &opt_tab_targeting,
	  "Play with tab targeting for this run (combat.tab-targeting): click or Tab to target, "
	  "right-click to auto-attack, a focus, /assist and /startattack macros", NULL },
	{ "headless", 0, 0, G_OPTION_ARG_NONE, &opt_headless,
	  "Play without a window, GPU or sound, in real time, until quit (librefallctl quit); the "
	  "control socket is open (librefallctl, agents, MCP) unless --no-control", NULL },
	{ "no-control", 0, 0, G_OPTION_ARG_NONE, &opt_no_control,
	  "Do not open the control socket (control.enabled), headless or windowed", NULL },
	{ "time-scale", 0, 0, G_OPTION_ARG_STRING, &opt_time_scale_text,
	  "Run the simulation S times faster (0.05 .. 64; a value outside that range "
	  "is an error; librefallctl time-scale changes it later)", "S" },
	{ "autoplay", 0, 0, G_OPTION_ARG_STRING, &opt_autoplay,
	  "Let the game play itself once it is running: grind, hunt, follow, town, quest, rest, or a "
	  "script's path (autoplay.* limits it)", "NAME" },
	{ "brain", 0, 0, G_OPTION_ARG_STRING, &opt_brain,
	  "Let the brain (a decision model, brain.provider) play towards GOAL: play, opening, guild:NAME, "
	  "daedra:NAME, mainquest, ending:NAME; the game quits when it is reached (0) or the brain fails "
	  "(13) unless a window or the control socket keeps it running", "GOAL" },
	{ "generate-control-reference", 0, 0, G_OPTION_ARG_NONE, &opt_generate_control_reference,
	  "Print the control commands' reference (org) and exit", NULL },
	{ "mcp", 0, 0, G_OPTION_ARG_NONE, &opt_mcp,
	  "Serve MCP (AI agents play this character) on a Unix socket: "
	  "$XDG_RUNTIME_DIR/librefall/mcp/PROFILE.sock (librefall-mcp relays to it)", NULL },
	{ "mcp-socket", 0, 0, G_OPTION_ARG_FILENAME, &opt_mcp_socket,
	  "Serve MCP on this Unix socket (implies --mcp)", "PATH" },
	{ "mcp-stdio", 0, 0, G_OPTION_ARG_NONE, &opt_mcp_stdio,
	  "Serve one MCP client on standard input and output (headless agents; other output goes "
	  "to standard error)", NULL },
	{ "mcp-http", 0, 0, G_OPTION_ARG_STRING, &opt_mcp_http,
	  "Serve MCP over HTTP on [HOST:]PORT (127.0.0.1 by default; another host needs "
	  "$LIBREFALL_MCP_TOKEN)", "[HOST:]PORT" },
	{ NULL }
};

static const gchar license_text[] =
	"librefall - a native GLib/GObject Daggerfall engine\n"
	"Copyright (C) 2026 Zach Podbielniak\n"
	"\n"
	"This program is free software: you can redistribute it and/or modify\n"
	"it under the terms of the GNU Affero General Public License as published\n"
	"by the Free Software Foundation, either version 3 of the License, or\n"
	"(at your option) any later version.\n"
	"\n"
	"This program is distributed in the hope that it will be useful,\n"
	"but WITHOUT ANY WARRANTY; without even the implied warranty of\n"
	"MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the\n"
	"GNU Affero General Public License for more details.\n"
	"\n"
	"You should have received a copy of the GNU Affero General Public License\n"
	"along with this program.  If not, see <https://www.gnu.org/licenses/>.\n"
	"\n"
	"Portions are ported from Daggerfall Unity (MIT, Daggerfall Workshop) and\n"
	"Daggerfall Online (MIT); see docs/licenses.org.  The Elder Scrolls II:\n"
	"Daggerfall game data is not included and is read from your own install.\n";

static const gchar help_description[] =
	"Configuration precedence (lowest to highest):\n"
	"  built-in defaults < config.yaml < config.c < command line\n"
	"\n"
	"Daggerfall data directory precedence:\n"
	"  $" LF_INSTALL_ENV " > --arena2 > config.c > arena2.path > autodetect\n"
	"  (Steam, Flatpak Steam, Heroic/GOG, Wine/Bottles/Lutris, Daggerfall Unity,\n"
	"   arena2.search-paths, standard directories)\n"
	"\n"
	"Files (the default profile; --profile NAME uses .../librefall/profiles/NAME/):\n"
	"  ~/.config/librefall/config.yaml   YAML configuration\n"
	"  ~/.config/librefall/config.c      C configuration (hooks, scripting)\n"
	"  ~/.cache/librefall/config/        compiled C configuration cache\n"
	"  ~/.local/share/librefall/mods/    mods (then mods.search-paths)\n"
	"  ~/.cache/librefall/mods/          compiled crispy C mod cache\n"
	"  ~/.local/share/librefall/assets/  downloaded asset packs (assets.dir, --assets-dir)\n"
	"  ~/.config/librefall/nexus-api-key your Nexus Mods API key (chmod 600; or $NEXUS_API_KEY)\n"
	"\n"
	"Exit status:\n"
	"  0 ok, 1 usage, 2 data missing or unreadable, 3 configuration,\n"
	"  4 game failed, 5 --script failed to load, 6 --script never quit,\n"
	"  7 --load failed, 8 --upgrade-saves failed, 9 --vr found no OpenXR\n"
	"  runtime or headset, 10 --sandbox could not be applied, 11 the control\n"
	"  socket could not be opened (--headless), 12 an asset pack was not\n"
	"  installed (--fetch-assets, --install-asset);\n"
	"  a --script's lf.test.quit(N) exits with N\n"
	"\n"
	"Examples:\n"
	"  librefall\n"
	"  librefall --new-game --quick-start\n"
	"  librefall --modern-ui --new-game -s ui.hud-text-scale=1.25\n"
	"  librefall --vr --new-game -s vr.turn=smooth -s vr.seated=true\n"
	"  librefall --vr --no-window --frames 0      (is the headset ready?)\n"
	"  librefall --tab-targeting --new-game -s combat.tab-targeting-auto-face=true\n"
	"  librefall --sandbox --new-game\n"
	"  librefall --sandbox -s sandbox.bubblewrap=auto -s sandbox.write-paths=~/Pictures\n"
	"  librefall --new-game --spells ~/games/DAGGER/SPELLS.STD --unlimited-magicka --god-mode\n"
	"  librefall -s start.skip-intro=true -s start.skip-chargen=true\n"
	"  librefall --new-game --no-start-in-dungeon --camera third\n"
	"  librefall --new-game --start-cell 207,213\n"
	"  librefall --headless --new-game                (then: librefallctl status)\n"
	"  librefall --headless --profile agent-1 --load agent-1 --autoplay grind\n"
	"  librefall --headless --new-game --time-scale 4 --autoplay ~/autoplay/hunt-rats.lua\n"
	"  librefall --new-game -s control.enabled=true  (a windowed game librefallctl can drive)\n"
	"  librefall --no-window --no-sound --new-game --brain 'guild:The Fighters Guild'  (Jev plays)\n"
	"  librefall --no-window --no-sound --new-game --brain opening -s brain.replay=run.jsonl\n"
	"  librefall --no-window --new-game --seed 1 --fixed-dt 0.0166 --frames 600\n"
	"  librefall --no-window --new-game --seed 1 --fixed-dt 0.0166 --frames 100000 \\\n"
	"            --script tests/play/m2-opening.lua\n"
	"  librefall --load quicksave\n"
	"  librefall --new-game --import-classic 0\n"
	"  librefall --list-classic-saves\n"
	"  librefall --profile wren --mcp      (agents attach with librefall-mcp --instance wren)\n"
	"  librefall --no-window --load wren --mcp-stdio\n"
	"  librefall --new-game --quest-source qbn+dfu-override --dfu-path ~/games/DaggerfallUnity\n"
	"  librefall --no-window --new-game --start-quest M0B00Y16 --frames 600\n"
	"  librefall --list-saves --saves-dir ~/games/librefall-saves\n"
	"  librefall --upgrade-saves --saves-dir ~/games/librefall-saves\n"
	"  librefall --new-game --perf-log - -s video.target-fps=0\n"
	"  librefall --list-installs\n"
	"  librefall --profile alt\n"
	"  librefall --list-features\n"
	"  " LF_INSTALL_ENV "=~/games/DAGGER/ARENA2 librefall\n"
	"  librefall --arena2 ~/GOG\\ Games/Daggerfall --camera third\n"
	"  librefall --location \"Daggerfall\" -s video.fov=75 -s world.time-scale=24\n"
	"  librefall --dungeon \"Privateer's Hold\" --camera free\n"
	"  librefall --location Daggerfall --building 2 --no-window\n"
	"  librefall --location Daggerfall --building 3,1:5\n"
	"  librefall --list-locations --region \"Daggerfall\"\n"
	"  librefall --location Wayrest --no-window\n"
	"  librefall --overworld\n"
	"  librefall --overworld --location Wayrest --camera third -s world.view-distance=3\n"
	"  librefall --overworld --location \"Privateer's Hold\" --region \"Daggerfall\" --no-window\n"
	"  librefall --list-mods\n"
	"  librefall --list-packs\n"
	"  librefall --list-assets\n"
	"  librefall --fetch-assets all\n"
	"  librefall --fetch-assets beautiful-cities,enemy-expansion --assets-dir ~/games/df-assets\n"
	"  librefall --install-asset ~/Downloads/World\\ of\\ Daggerfall-249-1-3-1700000000.7z\n"
	"  librefall --install-asset ~/Downloads/wod.7z --asset-pack world-of-daggerfall\n"
	"  librefall --install-asset 'nxm://daggerfallunity/mods/249/files/1234?key=K&expires=E&user_id=U'\n"
	"  librefall --no-mods --location Wayrest\n"
	"  librefall -s mods.disabled=example-lua,example-python\n"
	"  librefall --generate-yaml-config > ~/.config/librefall/config.yaml\n"
	"  librefall --generate-c-config > ~/.config/librefall/config.c\n"
	"  librefall --recompile\n"
	"  librefall --generate-l10n-template > pack/Text/Librefall_Strings.csv\n"
	"  librefall -s ui.language=de -s ui.translation-pack=~/packs/german\n";

/*
 * The asset packs (docs/assets/fetching.org): --install-asset, then
 * --fetch-assets, then --list-assets, in that order when several are
 * given, all before any game data is looked for.  Progress goes to
 * stderr, the listing to stdout.  A pack left uninstalled exits
 * LF_EXIT_ASSETS.
 */

/* the Nexus client, made on first need (it needs the API key) */
static LfNexusClient *
assets_client(
	LfConfig        *config,
	LfAssetCatalog  *catalog,
	LfNexusClient  **client
){
	g_autoptr(GError) error = NULL;

	if (*client != NULL)
		return *client;
	*client = lf_nexus_client_new_for_config(config, catalog, &error);
	if (*client == NULL)
		g_printerr("librefall: %s\n", error->message);
	return *client;
}

/* one --install-asset argument: a local archive or an nxm:// link */
static gboolean
assets_install_one(
	LfConfig        *config,
	LfAssetCatalog  *catalog,
	LfAssetStore    *store,
	LfNexusClient  **client,
	const gchar     *argument
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfAssetManifest) manifest = NULL;

	if (g_ascii_strncasecmp(argument, "nxm://", 6) == 0) {
		if (assets_client(config, catalog, client) == NULL)
			return FALSE;
		g_printerr("assets: installing from an nxm:// link\n");
		manifest = lf_nexus_client_install_nxm(*client, store, catalog, argument, opt_asset_pack, &error);
	} else {
		g_autofree gchar *path = NULL;
		g_autofree gchar *base = NULL;
		g_autofree gchar *version = NULL;
		LfAssetPack *pack;

		path = lf_fs_expand_user_path(argument);
		base = g_path_get_basename(path);
		if (opt_asset_pack != NULL) {
			pack = lf_asset_catalog_lookup(catalog, opt_asset_pack);
			if (pack == NULL) {
				g_printerr("librefall: --asset-pack: unknown asset pack \"%s\" (--list-assets lists them)\n",
				           opt_asset_pack);
				return FALSE;
			}
			lf_asset_catalog_infer_file(catalog, base, &version);
		} else {
			pack = lf_asset_catalog_infer_file(catalog, base, &version);
			if (pack == NULL) {
				g_printerr("librefall: --install-asset: cannot tell which pack %s is (Nexus names "
				           "archives NAME-MOD-VERSION-TIME.7z); name it with --asset-pack ID\n", base);
				return FALSE;
			}
		}
		g_printerr("assets: installing %s from %s\n", lf_asset_pack_get_id(pack), path);
		manifest = lf_asset_store_install_archive(store, lf_asset_pack_get_id(pack), path,
		                                          lf_asset_pack_get_nexus_mod(pack), 0, base, version,
		                                          &error);
	}
	if (manifest == NULL) {
		g_printerr("librefall: --install-asset: %s\n", error->message);
		return FALSE;
	}
	g_printerr("assets: %s installed in %s\n", manifest->id, manifest->path);
	return TRUE;
}

/* --fetch-assets LIST */
static gint
assets_fetch(
	LfConfig        *config,
	LfAssetCatalog  *catalog,
	LfAssetStore    *store,
	LfNexusClient  **client
){
	g_autoptr(GPtrArray) packs = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *account = NULL;
	gboolean premium;
	guint installed;
	guint i;

	packs = lf_asset_catalog_resolve(catalog, opt_fetch_assets, &error);
	if (packs == NULL) {
		g_printerr("librefall: --fetch-assets: %s\n", error->message);
		return LF_EXIT_USAGE;
	}
	if (!lf_asset_store_can_extract()) {
		g_printerr("librefall: --fetch-assets: this librefall was built without libarchive and "
		           "cannot unpack the packs (install the Fedora package libarchive-devel and rebuild)\n");
		return LF_EXIT_ASSETS;
	}
	if (assets_client(config, catalog, client) == NULL)
		return LF_EXIT_ASSETS;
	if (!lf_nexus_client_validate(*client, &premium, &account, &error)) {
		g_printerr("librefall: --fetch-assets: %s\n", error->message);
		return LF_EXIT_ASSETS;
	}
	g_printerr("assets: Nexus Mods account %s (%s), into %s\n", account != NULL ? account : "?",
	           premium ? "premium" : "free: the files pages are listed for you to download",
	           lf_asset_store_get_dir(store));

	installed = 0;
	for (i = 0; i < packs->len; i++) {
		g_autoptr(LfAssetManifest) manifest = NULL;
		g_autoptr(GError) fetch_error = NULL;
		LfAssetPack *pack;
		gboolean up_to_date;

		pack = (LfAssetPack *)g_ptr_array_index(packs, i);
		g_printerr("assets: [%u/%u] %s (%s)\n", i + 1, packs->len, lf_asset_pack_get_id(pack),
		           lf_asset_pack_get_name(pack));
		manifest = lf_nexus_client_fetch_pack(*client, store, pack, premium, &up_to_date, &fetch_error);
		if (manifest == NULL) {
			g_printerr("assets:   not installed: %s\n", fetch_error->message);
			continue;
		}
		installed++;
		g_printerr("assets:   %s %s (file %u)\n", up_to_date ? "up to date at" : "installed",
		           manifest->version != NULL ? manifest->version : "?", manifest->file_id);
	}
	g_printerr("assets: %u of %u packs installed\n", installed, packs->len);
	return installed == packs->len ? LF_EXIT_OK : LF_EXIT_ASSETS;
}

/* --list-assets: one line per catalogue pack */
static void
assets_list(
	LfAssetCatalog *catalog,
	LfAssetStore   *store
){
	GPtrArray *packs;
	guint i;

	packs = lf_asset_catalog_get_packs(catalog);
	g_print("Asset packs in %s%s:\n", lf_asset_store_get_dir(store),
	        lf_asset_store_can_extract() ? "" : " (built without libarchive: cannot install)");
	g_print("%-26s %-14s %-12s %-9s %s\n", "ID", "STATE", "VERSION", "FILE", "TURNED ON BY");
	for (i = 0; i < packs->len; i++) {
		g_autoptr(LfAssetManifest) manifest = NULL;
		g_autoptr(GString) needed = NULL;
		g_autofree gchar *file = NULL;
		LfAssetPack *pack;
		const gchar *option;
		guint j;

		pack = (LfAssetPack *)g_ptr_array_index(packs, i);
		manifest = lf_asset_store_get_manifest(store, lf_asset_pack_get_id(pack));
		option = lf_asset_pack_get_option(pack);
		needed = g_string_new(NULL);
		if (option == NULL) {
			/* a dependency: which packs need it, or loaded whenever installed */
			for (j = 0; j < packs->len; j++) {
				LfAssetPack *other;

				other = (LfAssetPack *)g_ptr_array_index(packs, j);
				if (g_strv_contains(lf_asset_pack_get_requires(other), lf_asset_pack_get_id(pack)))
					g_string_append_printf(needed, "%s%s", needed->len == 0 ? "needed by " : ", ",
					                       lf_asset_pack_get_id(other));
			}
			if (needed->len == 0)
				g_string_append(needed, "loads when installed");
		}
		file = manifest != NULL && manifest->file_id != 0 ? g_strdup_printf("%u", manifest->file_id) :
		       g_strdup(manifest != NULL ? "local" : "-");
		g_print("%-26s %-14s %-12s %-9s %s\n", lf_asset_pack_get_id(pack),
		        manifest != NULL ? "installed" : "not installed",
		        manifest != NULL && manifest->version != NULL ? manifest->version : "-",
		        file, option != NULL ? option : needed->str);
	}
}

static gint
run_assets(LfConfig *config)
{
	g_autoptr(LfAssetStore) store = NULL;
	g_autoptr(LfNexusClient) client = NULL;
	LfAssetCatalog *catalog;
	gint status;
	guint i;

	catalog = lf_asset_catalog_get_default();
	if (catalog == NULL) {
		g_printerr("librefall: the built-in asset catalogue is unusable\n");
		return LF_EXIT_ASSETS;
	}
	if (opt_asset_pack != NULL &&
	    (opt_install_asset == NULL || g_strv_length(opt_install_asset) != 1)) {
		g_printerr("librefall: --asset-pack names the pack of exactly one --install-asset\n");
		return LF_EXIT_USAGE;
	}
	store = lf_asset_store_new_for_config(config);
	status = LF_EXIT_OK;

	for (i = 0; opt_install_asset != NULL && opt_install_asset[i] != NULL; i++) {
		if (!assets_install_one(config, catalog, store, &client, opt_install_asset[i]))
			status = LF_EXIT_ASSETS;
	}
	if (opt_fetch_assets != NULL) {
		gint fetched;

		fetched = assets_fetch(config, catalog, store, &client);
		if (fetched != LF_EXIT_OK)
			status = fetched;
	}
	if (opt_list_assets)
		assets_list(catalog, store);
	return status;
}

/*
 * apply_c_config:
 * Compiles and runs config.c.  A failing C configuration is reported and
 * skipped (the YAML configuration stays in effect) unless it was named
 * explicitly with --c-config or --recompile was requested, in which
 * case the failure is fatal.
 */
static gboolean
apply_c_config(
	LfConfig   *config,
	LfHookBus  *hooks,
	gboolean   *out_fatal
){
	g_autoptr(LfConfigCompiler) compiler = NULL;
	g_autofree gchar *source = NULL;
	g_autofree gchar *so_path = NULL;
	g_autoptr(GError) error = NULL;
	gboolean explicit_request;

	*out_fatal = FALSE;
	explicit_request = opt_c_config != NULL || opt_recompile;

	source = lf_config_compiler_find_source(opt_c_config);
	if (source == NULL) {
		if (opt_c_config != NULL) {
			g_autofree gchar *shown = NULL;

			shown = lf_fs_expand_user_path(opt_c_config);
			g_printerr("librefall: C configuration '%s' not found\n", shown);
			*out_fatal = TRUE;
			return FALSE;
		}
		if (opt_recompile) {
			g_printerr("librefall: no C configuration to compile\n");
			*out_fatal = TRUE;
			return FALSE;
		}
		return TRUE;
	}

	compiler = lf_config_compiler_new(&error);
	if (compiler == NULL)
		goto failed;

	so_path = lf_config_compiler_compile(compiler, source, opt_recompile, &error);
	if (so_path == NULL)
		goto failed;

	if (opt_recompile) {
		g_print("compiled %s -> %s\n", source, so_path);
		return TRUE;
	}

	if (!lf_config_compiler_load(compiler, so_path, config, hooks, &error))
		goto failed;

	g_debug("C configuration applied from %s", source);
	return TRUE;

failed:
	g_printerr("librefall: C configuration %s: %s\n", source, error->message);
	if (explicit_request)
		*out_fatal = TRUE;
	else
		g_printerr("librefall: continuing with the YAML configuration only\n");
	return FALSE;
}

/*
 * parse_start_cell:
 * "X,Y" world map pixel, X in 0..999 and Y in 0..499 (the range of
 * start.cell-x / start.cell-y).
 */
static gboolean
parse_start_cell(
	const gchar *spec,
	gint        *cell_x,
	gint        *cell_y
){
	g_auto(GStrv) xy = NULL;
	guint64 x;
	guint64 y;

	xy = g_strsplit(spec, ",", 2);
	if (xy[0] == NULL || xy[1] == NULL)
		return FALSE;
	if (!g_ascii_string_to_unsigned(g_strstrip(xy[0]), 10, 0, 999, &x, NULL) ||
	    !g_ascii_string_to_unsigned(g_strstrip(xy[1]), 10, 0, 499, &y, NULL))
		return FALSE;
	*cell_x = (gint)x;
	*cell_y = (gint)y;
	return TRUE;
}

/*
 * is_viewer_run:
 * The M1 viewer runs when a viewer flag is given without --new-game;
 * everything else (plain `librefall` included) is a new game.
 */
static gboolean
is_viewer_run(void)
{
	if (opt_new_game || opt_load != NULL)
		return FALSE;
	return opt_location != NULL || opt_dungeon != NULL || opt_building != NULL ||
	       opt_overworld || opt_list_locations;
}

/*
 * parse_cli_int:
 * @text is a whole decimal integer in @min .. @max.  A leading sign is
 * allowed; trailing junk, a non-finite parse and a value outside the
 * range are rejected.  The result is stored only on success.
 */
static gboolean
parse_cli_int(
	const gchar *text,
	gint         min_value,
	gint         max_value,
	gint        *out
){
	gchar *end;
	gint64 value;

	errno = 0;
	value = g_ascii_strtoll(text, &end, 10);
	if (text[0] == '\0' || end == text || *end != '\0' || errno == ERANGE ||
	    value < (gint64)min_value || value > (gint64)max_value)
		return FALSE;
	*out = (gint)value;
	return TRUE;
}

/*
 * parse_cli_double:
 * @text is a finite decimal in @min_value .. @max_value.  "nan" and
 * "inf" are rejected, as is anything outside the range.
 */
static gboolean
parse_cli_double(
	const gchar *text,
	gdouble      min_value,
	gdouble      max_value,
	gdouble     *out
){
	gchar *end;
	gdouble value;

	errno = 0;
	value = g_ascii_strtod(text, &end);
	if (text[0] == '\0' || end == text || *end != '\0' || errno == ERANGE ||
	    !isfinite(value) || value < min_value || value > max_value)
		return FALSE;
	*out = value;
	return TRUE;
}

/*
 * check_new_game:
 * Usage errors of the new game flags, reported before the data
 * directory is resolved.  --location with --new-game names the start
 * location (start.location); the other viewer flags cannot be combined
 * with it, and the harness flags need a new game.
 */
static gboolean
check_new_game(void)
{
	gint cell_x;
	gint cell_y;

	if (opt_new_game && (opt_dungeon != NULL || opt_building != NULL ||
	                     opt_overworld || opt_list_locations)) {
		g_printerr("librefall: --new-game cannot be combined with --dungeon, --building, "
		           "--overworld or --list-locations\n");
		return FALSE;
	}
	/* --- M3: --load replaces the new game --- */
	if (opt_load != NULL && opt_new_game) {
		g_printerr("librefall: --load and --new-game exclude each other\n");
		return FALSE;
	}
	if (opt_load != NULL && (opt_location != NULL || opt_dungeon != NULL ||
	                         opt_building != NULL || opt_overworld || opt_list_locations)) {
		g_printerr("librefall: --load cannot be combined with a viewer flag\n");
		return FALSE;
	}
	if (opt_load != NULL && !lf_save_game_is_valid_slot_name(opt_load)) {
		g_printerr("librefall: --load expects a slot name (letters, digits, '-', '_'), "
		           "got '%s'\n", opt_load);
		return FALSE;
	}
	if (opt_start_in_dungeon && opt_no_start_in_dungeon) {
		g_printerr("librefall: --start-in-dungeon and --no-start-in-dungeon exclude each other\n");
		return FALSE;
	}
	if (opt_start_cell != NULL && !parse_start_cell(opt_start_cell, &cell_x, &cell_y)) {
		g_printerr("librefall: --start-cell expects X,Y (X 0..999, Y 0..499), got '%s'\n",
		           opt_start_cell);
		return FALSE;
	}
	if (opt_frames < 0) {
		g_printerr("librefall: --frames must not be negative\n");
		return FALSE;
	}
	/* --- ranges of debug.seed, debug.fixed-dt and the session speed ---
	 * Stored as text so an omitted flag stays distinct from a value the
	 * old sentinels (-1, 0) used to swallow.  Out of range is a usage
	 * error, not a silent clock seed, a frame-time step or real time. */
	opt_seed_set = FALSE;
	if (opt_seed_text != NULL) {
		if (!parse_cli_int(opt_seed_text, 0, G_MAXINT, &opt_seed_value)) {
			g_printerr("librefall: --seed must be 0..%d, got '%s'\n",
			           G_MAXINT, opt_seed_text);
			return FALSE;
		}
		opt_seed_set = TRUE;
	}
	opt_fixed_dt_set = FALSE;
	if (opt_fixed_dt_text != NULL) {
		if (!parse_cli_double(opt_fixed_dt_text, 0.0, 1.0, &opt_fixed_dt_value)) {
			g_printerr("librefall: --fixed-dt must be 0..1, got '%s'\n",
			           opt_fixed_dt_text);
			return FALSE;
		}
		opt_fixed_dt_set = TRUE;
	}
	opt_time_scale_set = FALSE;
	if (opt_time_scale_text != NULL) {
		if (!parse_cli_double(opt_time_scale_text, LF_SESSION_MIN_TIME_SCALE,
		                      LF_SESSION_MAX_TIME_SCALE, &opt_time_scale_value)) {
			g_printerr("librefall: --time-scale must be %.2f..%.0f, got '%s'\n",
			           LF_SESSION_MIN_TIME_SCALE, LF_SESSION_MAX_TIME_SCALE,
			           opt_time_scale_text);
			return FALSE;
		}
		opt_time_scale_set = TRUE;
	}
	/* --- lanes applied by the M6 contract --- */
	if (opt_quest_source != NULL) {
		LfQuestSourceMode mode;

		if (!lf_quest_source_mode_parse(opt_quest_source, &mode)) {
			g_printerr("librefall: --quest-source expects qbn, dfu or qbn+dfu-override, "
			           "got '%s'\n", opt_quest_source);
			return FALSE;
		}
	}
	if (opt_import_classic != -1 && (opt_import_classic < 0 || opt_import_classic > 5)) {
		g_printerr("librefall: --import-classic expects a slot 0..5, got %d\n",
		           opt_import_classic);
		return FALSE;
	}
	if ((opt_import_classic >= 0 || opt_start_quest != NULL) &&
	    (opt_load != NULL || is_viewer_run())) {
		g_printerr("librefall: --import-classic and --start-quest need a new game\n");
		return FALSE;
	}
	if (is_viewer_run() && (opt_script != NULL || opt_frames > 0)) {
		g_printerr("librefall: --script and --frames need a new game, not a viewer flag\n");
		return FALSE;
	}
	return TRUE;
}

/* applies --camera, --location, --region, the new game flags and --set */
static gboolean
apply_cli_overrides(LfConfig *config)
{
	guint i;

	if (opt_camera != NULL) {
		gint mode;

		if (!lf_enum_from_nick(LF_TYPE_CAMERA_MODE, opt_camera, &mode)) {
			g_printerr("librefall: unknown camera mode '%s' "
			           "(free, first-person, third-person)\n", opt_camera);
			return FALSE;
		}
		lf_config_set_camera_mode(config, (LfCameraMode)mode);
	}

	if (opt_location != NULL)
		lf_config_set_start_location(config, opt_location);
	if (opt_region != NULL)
		g_object_set(config, "world-start-region", opt_region, NULL);

	/* --- new game options (validated by check_new_game()) --- */
	if (opt_new_game && opt_location != NULL)
		g_object_set(config, "start-location", opt_location, NULL);
	if (opt_quick_start)
		g_object_set(config, "start-quick-character", TRUE, NULL);
	/* M5: the standard spells and free casting */
	if (opt_spells != NULL)
		g_object_set(config, "magic-spells-path", opt_spells, NULL);
	if (opt_unlimited_magicka)
		g_object_set(config, "debug-unlimited-magicka", TRUE, NULL);
	if (opt_god_mode)
		g_object_set(config, "debug-god-mode", TRUE, NULL);
	/* a silent run: the device is never opened (test runners use it) */
	if (opt_no_sound)
		g_object_set(config, "audio-enabled", FALSE, NULL);
	/* M14 (U14.7): the headset */
	if (opt_vr)
		g_object_set(config, "video-vr", TRUE, NULL);
	/* tab targeting for this run */
	if (opt_tab_targeting)
		g_object_set(config, "combat-tab-targeting", TRUE, NULL);
	/* tooling lane: the sandbox */
	if (opt_sandbox)
		g_object_set(config, "sandbox-enabled", TRUE, NULL);
	/* lanes: the quest sources */
	if (opt_quest_source != NULL)
		g_object_set(config, "quests-source", opt_quest_source, NULL);
	if (opt_dfu_path != NULL)
		g_object_set(config, "quests-dfu-path", opt_dfu_path, NULL);
	/* --new-game goes straight to character creation (or the quick
	 * start): no intro, no title menu */
	if (opt_new_game)
		g_object_set(config, "start-skip-intro", TRUE, NULL);
	if (opt_start_in_dungeon)
		g_object_set(config, "start-in-dungeon", TRUE, NULL);
	if (opt_no_start_in_dungeon)
		g_object_set(config, "start-in-dungeon", FALSE, NULL);
	if (opt_start_cell != NULL) {
		gint cell_x;
		gint cell_y;

		parse_start_cell(opt_start_cell, &cell_x, &cell_y);
		g_object_set(config, "start-cell-x", cell_x, "start-cell-y", cell_y, NULL);
	}
	if (opt_seed_set)
		g_object_set(config, "debug-seed", opt_seed_value, NULL);
	if (opt_fixed_dt_set)
		g_object_set(config, "debug-fixed-dt", opt_fixed_dt_value, NULL);
	if (opt_saves_dir != NULL)
		g_object_set(config, "saves-dir", opt_saves_dir, NULL);
	if (opt_assets_dir != NULL)
		g_object_set(config, "assets-dir", opt_assets_dir, NULL);
	if (opt_perf_log != NULL)
		g_object_set(config, "debug-perf-log", opt_perf_log, NULL);
	/* the modern UI preset, before -s so single options still override */
	if (opt_modern_ui) {
		g_autoptr(GError) error = NULL;

		if (!lf_config_apply_modern_ui(config, &error)) {
			g_printerr("librefall: --modern-ui: %s\n", error->message);
			return FALSE;
		}
	}

	for (i = 0; opt_set != NULL && opt_set[i] != NULL; i++) {
		g_auto(GStrv) kv = NULL;
		g_autoptr(GError) error = NULL;

		kv = g_strsplit(opt_set[i], "=", 2);
		if (kv[0] == NULL || kv[1] == NULL) {
			g_printerr("librefall: --set expects KEY=VALUE, got '%s'\n", opt_set[i]);
			return FALSE;
		}
		if (!lf_config_set_from_string(config, g_strstrip(kv[0]), g_strstrip(kv[1]), &error)) {
			g_printerr("librefall: --set %s: %s\n", opt_set[i], error->message);
			return FALSE;
		}
	}

	return TRUE;
}

static void
print_installs(LfInstallLocator *locator)
{
	g_autoptr(GPtrArray) installs = NULL;
	guint i;

	installs = lf_install_locator_scan(locator);
	if (installs->len == 0) {
		g_print("No Daggerfall installation found.\n");
		return;
	}

	for (i = 0; i < installs->len; i++) {
		g_autofree gchar *line = NULL;

		line = lf_install_describe((LfInstall *)g_ptr_array_index(installs, i));
		g_print("%s\n", line);
	}
}

/*
 * print_mw_installs:
 * @config: supplies morrowind.path and morrowind.autodetect
 *
 * Lists the Morrowind candidates (opt-in, M9 U9.4) after the
 * Daggerfall ones; a missing Morrowind install is not an error.
 */
static void
print_mw_installs(LfConfig *config)
{
	g_autoptr(LfMwLocator) locator = NULL;
	g_autoptr(GPtrArray) installs = NULL;
	guint i;

	locator = lf_mw_locator_new();
	lf_mw_locator_apply_config(locator, config);
	installs = lf_mw_locator_scan(locator);
	if (installs->len == 0) {
		g_print("No Morrowind installation found (optional).\n");
		return;
	}
	for (i = 0; i < installs->len; i++) {
		g_autofree gchar *line = NULL;

		line = lf_mw_install_describe((LfMwInstall *)g_ptr_array_index(installs, i));
		g_print("morrowind %s\n", line);
	}
}

/*
 * list_features:
 * @config: decides the configured state
 *
 * Prints every registered feature: id, configured state, default state
 * and description.
 */
static void
list_features(LfConfig *config)
{
	g_autoptr(GArray) types = NULL;
	guint i;

	lf_feature_registry_ensure_builtin();
	types = lf_feature_registry_list();
	g_print("%-22s %-8s %-8s %s\n", "FEATURE", "STATE", "DEFAULT", "DESCRIPTION");
	for (i = 0; i < types->len; i++) {
		g_autoptr(GTypeClass) klass = NULL;
		LfFeatureClass *fc;

		klass = (GTypeClass *)g_type_class_ref(g_array_index(types, GType, i));
		fc = (LfFeatureClass *)klass;
		g_print("%-22s %-8s %-8s %s\n", fc->id,
		        lf_config_feature_is_enabled(config, fc->id, fc->default_enabled) ? "on" : "off",
		        fc->default_enabled ? "on" : "off",
		        fc->description != NULL ? fc->description : "");
	}
}

/*
 * list_locations:
 * Prints "Region: Location" for every location, or for one region.
 */
static gint
list_locations(LfMapsFile *maps)
{
	guint r;
	guint printed;

	printed = 0;
	for (r = 0; r < lf_maps_file_get_region_count(maps); r++) {
		g_autoptr(LfRegion) region = NULL;
		g_autoptr(GError) error = NULL;
		const LfLocationSummary *locations;
		guint n;
		guint i;

		region = lf_maps_file_get_region(maps, r, &error);
		if (region == NULL)
			continue;
		if (opt_region != NULL &&
		    g_ascii_strcasecmp(lf_region_get_name(region), opt_region) != 0)
			continue;

		locations = lf_region_get_locations(region, &n);
		for (i = 0; i < n; i++) {
			g_print("%s: %s (%s)\n", lf_region_get_name(region), locations[i].name,
			        lf_enum_to_nick(LF_TYPE_LOCATION_TYPE, (gint)locations[i].location_type));
			printed++;
		}
	}

	if (printed == 0) {
		g_printerr("librefall: no locations%s%s\n",
		           opt_region != NULL ? " in region " : "",
		           opt_region != NULL ? opt_region : "");
		return LF_EXIT_USAGE;
	}
	return LF_EXIT_OK;
}

static void
print_scene_stats(
	LfScene     *scene,
	const gchar *title
){
	LfModelBatch *models;
	gfloat min[3];
	gfloat max[3];
	gfloat start[3];

	models = lf_scene_get_models(scene);
	lf_scene_get_bounds(scene, min, max);
	g_print("%s\n", title);
	g_print("  triangles  %u\n", lf_model_batch_get_triangle_count(models));
	g_print("  textures   %u\n", lf_model_batch_get_material_count(models));
	g_print("  flats      %u\n", lf_scene_get_flat_count(scene));
	g_print("  lights     %u\n", lf_scene_get_marker_count(scene, LF_SCENE_MARKER_LIGHT));
	g_print("  starts     %u\n", lf_scene_get_marker_count(scene, LF_SCENE_MARKER_START));
	g_print("  enters     %u\n", lf_scene_get_marker_count(scene, LF_SCENE_MARKER_ENTER));
	g_print("  doors      %u\n", lf_scene_get_marker_count(scene, LF_SCENE_MARKER_DOOR));
	g_print("  bounds     (%.1f, %.1f, %.1f) - (%.1f, %.1f, %.1f)\n",
	        (gdouble)min[0], (gdouble)min[1], (gdouble)min[2],
	        (gdouble)max[0], (gdouble)max[1], (gdouble)max[2]);
	if (lf_scene_get_start(scene, start))
		g_print("  start      (%.1f, %.1f, %.1f)\n",
		        (gdouble)start[0], (gdouble)start[1], (gdouble)start[2]);
}

/*
 * parse_building:
 * Parses --building: "X,Y:N" is building subrecord N of the block at
 * layout column X, row Y (Daggerfall Unity's BuildingDirectory key
 * layoutX, layoutY, recordIndex); a bare "N" means block (0, 0).
 */
static gboolean
parse_building(
	const gchar *spec,
	guint       *block_x,
	guint       *block_y,
	guint       *building
){
	g_auto(GStrv) parts = NULL;
	g_auto(GStrv) xy = NULL;
	guint64 value;
	const gchar *index;

	*block_x = 0;
	*block_y = 0;

	parts = g_strsplit(spec, ":", 2);
	if (parts[0] == NULL)
		return FALSE;

	if (parts[1] != NULL) {
		xy = g_strsplit(parts[0], ",", 2);
		if (xy[0] == NULL || xy[1] == NULL)
			return FALSE;
		if (!g_ascii_string_to_unsigned(g_strstrip(xy[0]), 10, 0, G_MAXUINT, &value, NULL))
			return FALSE;
		*block_x = (guint)value;
		if (!g_ascii_string_to_unsigned(g_strstrip(xy[1]), 10, 0, G_MAXUINT, &value, NULL))
			return FALSE;
		*block_y = (guint)value;
		index = parts[1];
	} else {
		index = parts[0];
	}

	if (!g_ascii_string_to_unsigned(index, 10, 0, LF_RMB_MAX_SUBRECORDS - 1, &value, NULL))
		return FALSE;
	*building = (guint)value;
	return TRUE;
}

/*
 * check_building:
 * --building needs --location, excludes --dungeon and must parse; checked
 * before the data directory is resolved so usage errors come first.
 */
static gboolean
check_building(void)
{
	guint block_x;
	guint block_y;
	guint building;

	if (opt_building == NULL)
		return TRUE;
	if (opt_dungeon != NULL || opt_location == NULL) {
		g_printerr("librefall: --building needs --location and cannot be "
		           "combined with --dungeon\n");
		return FALSE;
	}
	if (!parse_building(opt_building, &block_x, &block_y, &building)) {
		g_printerr("librefall: --building expects N or X,Y:N "
		           "(N from 0 to %d), got '%s'\n",
		           LF_RMB_MAX_SUBRECORDS - 1, opt_building);
		return FALSE;
	}
	return TRUE;
}

/*
 * check_overworld:
 * --overworld streams the exterior world, so it cannot be combined with
 * --dungeon or --building; checked before the data directory is
 * resolved so usage errors come first.
 */
static gboolean
check_overworld(void)
{
	if (opt_overworld && (opt_dungeon != NULL || opt_building != NULL)) {
		g_printerr("librefall: --overworld cannot be combined with --dungeon or --building\n");
		return FALSE;
	}
	return TRUE;
}

/*
 * print_overworld_stats:
 * --no-window --overworld: where the player is and what the initial
 * load of the full view distance produced.
 */
static void
print_overworld_stats(
	LfOverworld  *overworld,
	const gchar  *title,
	const gfloat *start
){
	LfWorldTime *clock;
	gint x;
	gint y;

	clock = lf_overworld_get_world_time(overworld);
	lf_overworld_get_current_map_pixel(overworld, &x, &y);
	g_print("%s\n", title);
	g_print("  map pixel  %d, %d\n", x, y);
	g_print("  view       %d\n",
	        lf_streaming_plan_get_view_distance(lf_overworld_get_streaming_plan(overworld)));
	g_print("  loaded     %u\n", lf_overworld_get_loaded_count(overworld));
	g_print("  chunks     %u\n", lf_overworld_get_terrain_chunk_count(overworld));
	g_print("  flats      %u\n", lf_overworld_get_flat_count(overworld));
	g_print("  locations  %u\n", lf_overworld_get_location_count(overworld));
	/* day and month are zero-based in LfWorldTime */
	g_print("  time       %02d:%02d 3E %d-%02d-%02d\n",
	        lf_world_time_get_hour(clock), lf_world_time_get_minute(clock),
	        lf_world_time_get_year(clock), lf_world_time_get_month(clock) + 1,
	        lf_world_time_get_day(clock) + 1);
	g_print("  start      (%.1f, %.1f, %.1f)\n",
	        (gdouble)start[0], (gdouble)start[1], (gdouble)start[2]);
}

/*
 * run_overworld:
 * --overworld: opens WOODS.WLD, runs Daggerfall Unity's start-up
 * terrain passes, starts the streamed overworld at the start location
 * and shows it (or loads the full view distance and prints statistics
 * with --no-window).  The overworld emits map-pixel-changed and
 * location-enter itself at its first update.
 */
static gint
run_overworld(
	LfConfig     *config,
	LfHookBus    *hooks,
	LfVfs        *vfs,
	LfAssets     *assets,
	LfMapsFile   *maps,
	LfBlocksFile *blocks
){
	g_autoptr(LfWoodsFile) woods = NULL;
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(LfOverworld) overworld = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *woods_path = NULL;
	g_autofree gchar *region = NULL;
	g_autofree gchar *title = NULL;
	const gchar *wanted;
	gfloat start[3];
	guint r;
	guint l;

	woods_path = lf_vfs_find_arena2(vfs, "WOODS.WLD");
	if (woods_path == NULL) {
		g_printerr("librefall: WOODS.WLD missing from %s\n", lf_vfs_get_arena2_path(vfs));
		return LF_EXIT_NO_DATA;
	}
	woods = lf_woods_file_new_from_file(woods_path, &error);
	if (woods == NULL)
		goto failed;

	/* StreamingWorld start-up: soften coasts and location surroundings */
	lf_terrain_dilate_coastal_climate(maps, 2);
	/* World of Daggerfall - Biomes: its climate map over the dilated coast */
	(void)lf_wod_biomes_apply_for_vfs(vfs, maps);
	if (!lf_terrain_smooth_location_neighbourhood(woods, maps, 20, &error))
		goto failed;

	/* the start: --location / world.start-location, the city of
	 * Daggerfall in the Daggerfall region when nothing else is set */
	wanted = lf_config_get_start_location(config);
	g_object_get(config, "world-start-region", &region, NULL);
	if (wanted == NULL)
		wanted = "Daggerfall";
	if (region == NULL && opt_location == NULL && g_ascii_strcasecmp(wanted, "Daggerfall") == 0)
		region = g_strdup("Daggerfall");

	if (!lf_maps_file_find_location(maps, region, wanted, &r, &l, &error))
		goto failed;
	location = lf_maps_file_get_location(maps, r, l, &error);
	if (location == NULL)
		goto failed;

	overworld = lf_overworld_new(config, hooks, assets, woods, maps, blocks);
	if (!lf_overworld_start_at_location(overworld, location, start, &error))
		goto failed;

	title = g_strdup_printf("%s, %s (overworld)", lf_location_get_name(location),
	                        lf_location_get_region_name(location));

	if (opt_no_window) {
		/* first update: map pixel and location hooks, then everything */
		lf_overworld_update(overworld, start, 0.0, NULL);
		lf_overworld_load_pending(overworld);
		print_overworld_stats(overworld, title, start);
		return LF_EXIT_OK;
	}

	{
		g_autoptr(LfGame) game = NULL;

		game = lf_game_new_overworld(config, hooks, overworld, title);
		if (!lf_game_run(game, &error))
			goto failed;
	}
	return LF_EXIT_OK;

failed:
	g_printerr("librefall: %s\n", error->message);
	/* M14 (U14.7): the headset session did not start */
	return error->domain == LRG_VR_ERROR ? LF_EXIT_VR : LF_EXIT_NO_DATA;
}

/*
 * build_interior:
 * Loads the RMB block at (block_x, block_y) of @location and builds
 * one of its building interiors into @scene.  Fills @block_name and
 * @building_type for the hook event and title.
 */
static gboolean
build_interior(
	LfScene               *scene,
	LfBlocksFile          *blocks,
	LfLocation            *location,
	guint                  block_x,
	guint                  block_y,
	guint                  building,
	const LfBuildOptions  *options,
	gchar                **block_name,
	gint                  *building_type,
	GError               **error
){
	const gchar *raw;
	const gchar *name;
	guint index;
	g_autoptr(LfRmbBlock) block = NULL;

	if (block_x >= lf_location_get_width(location) ||
	    block_y >= lf_location_get_height(location)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "%s has no block (%u, %u); its grid is %u x %u",
		            lf_location_get_name(location), block_x, block_y,
		            lf_location_get_width(location), lf_location_get_height(location));
		return FALSE;
	}

	raw = lf_location_get_block_name(location, block_x, block_y);
	name = raw != NULL ? lf_blocks_file_check_name(blocks, raw) : NULL;
	if (name == NULL || !lf_blocks_file_find_block(blocks, name, &index)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "%s: block %s at (%u, %u) not found in BLOCKS.BSA",
		            lf_location_get_name(location), raw != NULL ? raw : "?",
		            block_x, block_y);
		return FALSE;
	}

	block = lf_blocks_file_get_rmb(blocks, index, error);
	if (block == NULL)
		return FALSE;
	if (!lf_interior_builder_build(scene, block, building, options, error))
		return FALSE;

	*block_name = g_strdup(name);
	*building_type = lf_interior_builder_get_building_type(block, building);
	return TRUE;
}

/*
 * load_mods:
 * Discovers and loads mods (honouring mods.enabled and mods.disabled) and
 * emits mods-loaded.  A failing mod is reported and skipped; the game
 * starts with the others.  @vfs is NULL when only listing mods.
 */
static LfModHost *
load_mods(
	LfConfig  *config,
	LfHookBus *hooks,
	LfVfs     *vfs
){
	g_autoptr(GError) error = NULL;
	LfModHost *host;
	GPtrArray *failures;
	guint i;

	host = lf_mod_host_new(config, hooks, vfs);
	/* U8.7: the built-in mods (data/mods), off unless mods.builtin-enabled */
	lf_mod_host_add_bundled_search_paths(host);
	lf_mod_host_discover(host, &error);
	if (error != NULL) {
		g_printerr("librefall: mod discovery: %s\n", error->message);
		g_clear_error(&error);
	}

	if (!lf_mod_host_load_all(host, &error)) {
		failures = lf_mod_host_get_failures(host);
		for (i = 0; i < failures->len; i++)
			g_printerr("librefall: mod %s\n", ((GError *)g_ptr_array_index(failures, i))->message);
	}
	g_debug("%u mod(s) loaded", lf_mod_host_get_loaded_count(host));
	return host;
}

/*
 * load_dfmods:
 * M9 (U9.2): opens the player's Daggerfall Unity .dfmod bundles
 * (dfmod.mods-dir, dfmod.dfu-path or an autodetected install) and, when
 * @vfs is given, mounts them below the librefall mods.  Broken bundles
 * and paths are reported and skipped; the game starts with the others.
 */
static LfDfmodLibrary *
load_dfmods(
	LfConfig *config,
	LfVfs    *vfs
){
	g_autoptr(GError) error = NULL;
	LfDfmodLibrary *library;
	GPtrArray *failures;
	guint i;

	library = lf_dfmod_library_new();
	if (!lf_dfmod_library_configure(library, config, &error)) {
		g_printerr("librefall: %s\n", error->message);
		g_clear_error(&error);
	}
	if (!lf_dfmod_library_discover(library, &error)) {
		failures = lf_dfmod_library_get_failures(library);
		for (i = 0; i < failures->len; i++)
			g_printerr("librefall: dfmod %s\n", ((GError *)g_ptr_array_index(failures, i))->message);
	}
	if (vfs != NULL)
		lf_dfmod_library_mount(library, vfs);
	return library;
}

/* --list-mods, M9 (U9.2): "name version dfmod state" per .dfmod bundle */
static void
print_dfmods(LfDfmodLibrary *library)
{
	GPtrArray *mods;
	const gchar * const *skipped;
	guint i;

	mods = lf_dfmod_library_get_mods(library);
	for (i = 0; i < mods->len; i++) {
		LfDfmod *mod;
		const gchar *version;

		mod = (LfDfmod *)g_ptr_array_index(mods, i);
		version = lf_dfmod_get_version(mod);
		g_print("%-24s %-10s %-7s loaded (%u of %u assets used; %s)\n", lf_dfmod_get_name(mod),
		        version != NULL ? version : "-", "dfmod", lf_dfmod_get_exposed_count(mod),
		        lf_dfmod_get_assets(mod)->len, lf_dfmod_get_title(mod));
	}
	skipped = lf_dfmod_library_get_skipped(library);
	for (i = 0; skipped[i] != NULL; i++)
		g_print("%-24s %-10s %-7s disabled\n", skipped[i], "-", "dfmod");
}

/* --list-mods: "id version type state", plus the reason a mod failed */
static void
print_mods(LfModHost *host)
{
	g_auto(GStrv) ids = NULL;
	guint i;

	ids = lf_mod_host_list_mods(host);
	if (ids[0] == NULL) {
		g_auto(GStrv) paths = NULL;

		paths = lf_mod_host_get_search_paths(host);
		g_print("No mods found (searched %s).\n", paths[0]);
		return;
	}

	for (i = 0; ids[i] != NULL; i++) {
		const gchar *version;
		const gchar *type;
		const gchar *state;
		const gchar *reason;

		lf_mod_host_get_mod_info(host, ids[i], &version, &type, &state, &reason);
		g_print("%-24s %-10s %-7s %s", ids[i], version != NULL ? version : "-", type, state);
		/* U8.7: built-in mods (data/mods), off unless mods.builtin-enabled */
		if (lf_mod_host_is_builtin(host, ids[i]))
			g_print(" [built-in%s]", lf_mod_host_is_enabled(host, ids[i]) ? "" : ", off");
		if (reason != NULL)
			g_print(" (%s)", reason);
		g_print("\n");
	}
}

/*
 * run_world:
 * Opens the world archives, builds the requested exterior or dungeon
 * into a scene and shows it (or prints statistics with --no-window).
 */
static gint
run_world(
	LfConfig  *config,
	LfHookBus *hooks,
	LfVfs     *vfs
){
	g_autoptr(LfAssets) assets = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfBlocksFile) blocks = NULL;
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(LfScene) scene = NULL;
	g_autoptr(LfHookEvent) enter = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *maps_path = NULL;
	g_autofree gchar *blocks_path = NULL;
	g_autofree gchar *title = NULL;
	g_autofree gchar *block_name = NULL;
	const gchar *wanted;
	g_autofree gchar *region = NULL;
	LfClimateSettings climate;
	LfBuildOptions options;
	gboolean dungeon;
	gboolean interior;
	guint block_x;
	guint block_y;
	guint building;
	gint building_type;
	guint r;
	guint l;

	assets = lf_assets_new(vfs, hooks);

	maps_path = lf_vfs_find_arena2(vfs, "MAPS.BSA");
	blocks_path = lf_vfs_find_arena2(vfs, "BLOCKS.BSA");
	if (maps_path == NULL || blocks_path == NULL) {
		g_printerr("librefall: MAPS.BSA or BLOCKS.BSA missing from %s\n",
		           lf_vfs_get_arena2_path(vfs));
		return LF_EXIT_NO_DATA;
	}

	maps = lf_maps_file_new_from_file(maps_path, &error);
	if (maps == NULL)
		goto failed;

	if (opt_list_locations)
		return list_locations(maps);

	blocks = lf_blocks_file_new_from_file(blocks_path, &error);
	if (blocks == NULL)
		goto failed;

	if (opt_overworld)
		return run_overworld(config, hooks, vfs, assets, maps, blocks);

	/* --building was validated by check_building() in main() */
	interior = opt_building != NULL;
	building = 0;
	block_x = 0;
	block_y = 0;
	building_type = -1;
	if (interior)
		parse_building(opt_building, &block_x, &block_y, &building);

	/* --dungeon wins over the start location */
	dungeon = opt_dungeon != NULL;
	wanted = dungeon ? opt_dungeon : lf_config_get_start_location(config);
	g_object_get(config, "world-start-region", &region, NULL);
	if (wanted == NULL) {
		g_printerr("librefall: no location given (--location or world.start-location)\n");
		return LF_EXIT_USAGE;
	}

	if (!lf_maps_file_find_location(maps, region, wanted, &r, &l, &error))
		goto failed;
	location = lf_maps_file_get_location(maps, r, l, &error);
	if (location == NULL)
		goto failed;

	/* climate and season of the location drive texture swaps */
	lf_location_get_climate_settings(location, &climate);
	lf_build_options_from_climate(&options, &climate, LF_CLIMATE_SEASON_SUMMER);
	lf_build_options_apply_exteriors(&options, config, FALSE);

	scene = lf_scene_new(assets, hooks);
	if (interior) {
		if (!build_interior(scene, blocks, location, block_x, block_y, building,
		                    &options, &block_name, &building_type, &error))
			goto failed;
	} else if (dungeon) {
		LfDungeonTextureMode texture_mode;
		gint table[LF_DUNGEON_TEXTURE_TABLE_LENGTH];

		g_object_get(config, "video-dungeon-textures", &texture_mode, NULL);
		lf_dungeon_texture_table_for_location(maps, location, texture_mode, table);
		if (!lf_dungeon_builder_build(scene, blocks, location, table, &options, &error))
			goto failed;
	} else {
		if (!lf_location_builder_build(scene, blocks, location, &options, &error))
			goto failed;
	}

	if (interior) {
		const gchar *type_name;

		type_name = lf_enum_to_nick(LF_TYPE_BUILDING_TYPE, building_type);
		title = g_strdup_printf("%s building %u (%s), %s, %s", block_name, building,
		                        type_name != NULL ? type_name : "unknown",
		                        lf_location_get_name(location),
		                        lf_location_get_region_name(location));

		enter = lf_hook_event_new(LF_HOOK_INTERIOR_ENTER);
		lf_hook_event_set_int(enter, "building-index", (gint64)building);
		lf_hook_event_set_int(enter, "building-type", (gint64)building_type);
		if (type_name != NULL)
			lf_hook_event_set_string(enter, "building-type-name", type_name);
		lf_hook_event_set_int(enter, "block-x", (gint64)block_x);
		lf_hook_event_set_int(enter, "block-y", (gint64)block_y);
		lf_hook_event_set_string(enter, "block-name", block_name);
	} else {
		title = g_strdup_printf("%s%s, %s", dungeon ? "Dungeon of " : "",
		                        lf_location_get_name(location),
		                        lf_location_get_region_name(location));
		enter = lf_hook_event_new(dungeon ? LF_HOOK_DUNGEON_ENTER : LF_HOOK_LOCATION_ENTER);
	}
	lf_hook_event_set_string(enter, "location-name", lf_location_get_name(location));
	lf_hook_event_set_string(enter, "region-name", lf_location_get_region_name(location));
	lf_hook_bus_emit(hooks, enter);

	if (opt_no_window) {
		print_scene_stats(scene, title);
		return LF_EXIT_OK;
	}

	{
		g_autoptr(LfGame) game = NULL;

		game = lf_game_new(config, hooks, scene, title);
		if (!lf_game_run(game, &error))
			goto failed;
	}
	return LF_EXIT_OK;

failed:
	g_printerr("librefall: %s\n", error->message);
	/* M14 (U14.7): the headset session did not start */
	return error->domain == LRG_VR_ERROR ? LF_EXIT_VR : LF_EXIT_NO_DATA;
}

/*
 * print_session_stats:
 * --no-window new game: where the game started and how far it ran.
 */
static void
print_session_stats(LfSession *session)
{
	LfWorld *world;
	LfLocation *location;
	LfWorldTime *clock;
	const gchar * const *quests;
	gfloat feet[3];
	gint map_x;
	gint map_y;
	guint i;

	world = lf_session_get_world(session);
	location = lf_world_get_location(world);
	clock = lf_session_get_world_time(session);
	lf_session_get_player_position(session, feet);
	lf_world_get_map_pixel(world, &map_x, &map_y);

	g_print("new game\n");
	g_print("  space      %s\n", lf_enum_to_nick(LF_TYPE_SPACE, (gint)lf_world_get_space(world)));
	g_print("  map pixel  %d, %d\n", map_x, map_y);
	if (location != NULL)
		g_print("  location   %s, %s\n", lf_location_get_name(location),
		        lf_location_get_region_name(location));
	else
		g_print("  location   none\n");
	g_print("  character  %s (%s)\n",
	        lf_session_get_player_name(session) != NULL ? lf_session_get_player_name(session) : "?",
	        lf_session_get_player_class(session) != NULL ? lf_session_get_player_class(session) : "?");
	/* day and month are zero-based in LfWorldTime */
	g_print("  time       %02d:%02d 3E %d-%02d-%02d\n",
	        lf_world_time_get_hour(clock), lf_world_time_get_minute(clock),
	        lf_world_time_get_year(clock), lf_world_time_get_month(clock) + 1,
	        lf_world_time_get_day(clock) + 1);
	g_print("  ticks      %" G_GUINT64_FORMAT " (%.3f s)\n",
	        lf_session_get_tick_count(session), lf_session_get_time(session));
	g_print("  position   (%.1f, %.1f, %.1f)\n",
	        (gdouble)feet[0], (gdouble)feet[1], (gdouble)feet[2]);
	g_print("  seed       %u\n", lf_session_get_seed(session));

	/* the quests the machine runs, then any still queued */
	g_print("  quests     ");
	{
		g_autofree guint64 *uids = NULL;
		LfQuestMachine *machine;
		guint n_uids;

		machine = lf_session_get_quest_machine(session);
		n_uids = 0;
		if (machine != NULL)
			uids = lf_quest_machine_get_quest_uids(machine, &n_uids);
		for (i = 0; i < n_uids; i++) {
			LfQuest *quest;

			quest = lf_quest_machine_get_quest(machine, uids[i]);
			g_print("%s%s", i > 0 ? ", " : "",
			        quest != NULL && lf_quest_get_name(quest) != NULL ? lf_quest_get_name(quest)
			                                                          : "?");
		}
		g_print("%s", n_uids == 0 ? "none" : "");
	}
	quests = lf_session_get_pending_quests(session);
	for (i = 0; quests[i] != NULL; i++)
		g_print("%s%s", i == 0 ? " (pending: " : ", ", quests[i]);
	g_print("%s\n", i > 0 ? ")" : "");
}

/*
 * ScriptLoad:
 * --script is loaded by a late world-ready handler, so the file's top
 * level runs once the world exists and after every mod saw world-ready,
 * windowed or headless alike.  The one exception is a windowed run that
 * opens on the front end (intro, title or character creation, M4): the
 * world does not exist until the player starts a game, so the script
 * loads with the front end, before the window runs (load_script()), and
 * drives it through lf.frontend and lf.chargen; it can still wait for
 * world-ready with lf.on().
 */
typedef struct {
	LfConfig   *config;
	LfHookBus  *hooks;
	LfVfs      *vfs;
	LfModHost **mods;     /* main()'s host; created here under --no-mods */
	LfSession  *session;
	gboolean    loaded;
	gboolean    failed;
} ScriptLoad;

/*
 * load_script:
 * Loads --script once into the mod host (created here under --no-mods),
 * handing it the session and, windowed, the game (lf.ui, lf.frontend,
 * lf.test.screenshot).  A script that does not load asks the session to
 * quit with LF_EXIT_SCRIPT and sets @load->failed.
 */
static void
load_script(
	ScriptLoad *load,
	LfGame     *game
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *owner = NULL;

	if (load->loaded || load->failed)
		return;

	/*
	 * a host created here (--no-mods) missed this world-ready, and so do
	 * the script API's own trackers: hand the session (and the game of a
	 * windowed run) over explicitly
	 */
	if (*load->mods == NULL)
		*load->mods = lf_mod_host_new(load->config, load->hooks, load->vfs);
	lf_mod_host_set_session(*load->mods, load->session);
	if (game != NULL)
		lf_mod_host_set_game(*load->mods, game);
	owner = lf_mod_host_load_script_file(*load->mods, opt_script, &error);
	if (owner == NULL) {
		g_printerr("librefall: --script %s: %s\n", opt_script, error->message);
		load->failed = TRUE;
		/* windowed: stop the game loop; headless checks the flag */
		lf_session_request_quit(load->session, LF_EXIT_SCRIPT);
		return;
	}
	g_debug("--script %s loaded as %s", opt_script, owner);
	load->loaded = TRUE;
}

/* the late world-ready handler: load_script() with the event's game */
static gboolean
load_script_on_ready(
	LfHookEvent *event,
	gpointer     user_data
){
	GObject *game;

	/* windowed: the game too; headless has none */
	game = lf_hook_event_get_object(event, "game");
	load_script((ScriptLoad *)user_data,
	            game != NULL && LF_IS_GAME(game) ? (LfGame *)game : NULL);
	return FALSE;
}

/*
 * configured_saves_dir:
 * saves.dir for --list-saves and --upgrade-saves.  NULL is the profile
 * default.  A leading ~/ is the home directory; the stored option stays
 * as written (the same rule as the session's save game).
 */
static gchar *
configured_saves_dir(LfConfig *config)
{
	g_autofree gchar *directory = NULL;

	g_object_get(config, "saves-dir", &directory, NULL);
	if (directory == NULL)
		return lf_save_game_default_directory();
	return lf_fs_expand_user_path(directory);
}

/*
 * print_saves:
 * --list-saves (M3, U3.6): the slots of saves.dir, newest first, two
 * lines each: slot, kind, character, level, location and the real time
 * it was written; then the player-visible description and the game
 * date.  Needs no game data.
 */
static gint
print_saves(LfConfig *config)
{
	g_autoptr(GPtrArray) slots = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfWorldTime) clock = NULL;
	g_autofree gchar *directory = NULL;
	guint i;

	directory = configured_saves_dir(config);
	slots = lf_save_game_list_directory(directory, &error);
	if (slots == NULL) {
		g_printerr("librefall: %s: %s\n", directory, error->message);
		return LF_EXIT_NO_DATA;
	}
	clock = lf_world_time_new();
	g_print("Save slots in %s: %u\n", directory, slots->len);
	for (i = 0; i < slots->len; i++) {
		LfSaveSlotInfo *info;
		g_autoptr(GDateTime) when = NULL;
		g_autofree gchar *stamp = NULL;

		info = (LfSaveSlotInfo *)g_ptr_array_index(slots, i);
		when = g_date_time_new_from_unix_utc(info->real_time / G_USEC_PER_SEC);
		stamp = when != NULL ? g_date_time_format_iso8601(when) : g_strdup("?");
		g_print("  %-16s %-6s %-20s level %2d  %-24s %s\n", info->slot,
		        lf_enum_to_nick(LF_TYPE_SAVE_KIND, (gint)info->kind),
		        info->character_name != NULL ? info->character_name : "",
		        info->level,
		        info->location_name != NULL ? info->location_name : "",
		        stamp);

		/* the game date: day and month are zero-based in LfWorldTime */
		lf_world_time_from_seconds(clock, (guint64)MAX(info->game_time, 0));
		g_print("  %-16s \"%s\", %02d:%02d 3E %d-%02d-%02d, %s\n", "",
		        info->description != NULL ? info->description : info->slot,
		        lf_world_time_get_hour(clock), lf_world_time_get_minute(clock),
		        lf_world_time_get_year(clock), lf_world_time_get_month(clock) + 1,
		        lf_world_time_get_day(clock) + 1,
		        lf_enum_to_nick(LF_TYPE_SPACE, (gint)info->space));
	}
	return LF_EXIT_OK;
}

/*
 * l10n_template:
 * --generate-l10n-template: the built-in table, then (G7) a row for every
 * value of the configuration's enum options ("third-person" and the like,
 * which the options window shows by their nick), so a pack can translate
 * them too.  Keys and values start equal, as in the table.
 */
static gchar *
l10n_template(void)
{
	g_autofree GParamSpec **specs = NULL;
	g_autoptr(GHashTable) seen = NULL;
	GString *out;
	LfConfig *config;
	guint n_specs;
	guint i;

	out = g_string_new(lf_l10n_get_builtin_csv());
	if (out->len > 0 && out->str[out->len - 1] != '\n')
		g_string_append_c(out, '\n');
	config = lf_config_get_default();
	specs = g_object_class_list_properties(G_OBJECT_GET_CLASS(config), &n_specs);
	seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	for (i = 0; i < n_specs; i++) {
		GEnumClass *klass;
		guint v;

		if (!G_IS_PARAM_SPEC_ENUM(specs[i]))
			continue;
		klass = G_PARAM_SPEC_ENUM(specs[i])->enum_class;
		for (v = 0; v < klass->n_values; v++) {
			const gchar *nick;

			nick = klass->values[v].value_nick;
			if (nick == NULL || g_hash_table_contains(seen, nick) || lf_l10n_is_builtin_key(nick))
				continue;
			g_hash_table_add(seen, g_strdup(nick));
			g_string_append_printf(out, "%s,%s\n", nick, nick);
		}
	}
	return g_string_free(out, FALSE);
}

/*
 * UpgradeMods, UpgradeHolder, upgrade_mods_migrator:
 * G7: --upgrade-saves converts a slot that holds a mod's section with the
 * mod's own steps.  For each such slot a headless session is opened with
 * its own hook bus and the mods are loaded into it (they register their
 * sections and steps with lf.save.* while they load); the session's
 * migrator then converts the slot.  Without Daggerfall data, or when a
 * mod does not load, the slot converts with the built-in steps and its
 * mod sections stay as they are.
 */
typedef struct {
	LfConfig  *config;
	LfInstall *install;    /* nullable: data not found */
} UpgradeMods;

typedef struct {
	LfHookBus *hooks;
	LfVfs     *vfs;
	LfSession *session;
	LfModHost *mods;
} UpgradeHolder;

/* the mods unload (and drop their steps) before the session they ran in */
static void
upgrade_holder_free(gpointer data)
{
	UpgradeHolder *holder;

	holder = (UpgradeHolder *)data;
	g_clear_object(&holder->mods);
	g_clear_object(&holder->session);
	g_clear_object(&holder->vfs);
	g_clear_object(&holder->hooks);
	g_free(holder);
}

static LrgSaveMigrator *
upgrade_mods_migrator(
	const gchar         *slot,
	const gchar * const *mod_sections,
	gpointer             user_data,
	gpointer            *out_holder,
	GDestroyNotify      *out_release,
	GError             **error
){
	UpgradeMods *context;
	UpgradeHolder *holder;
	LrgSaveMigrator *migrator;
	g_autoptr(GError) local = NULL;

	context = (UpgradeMods *)user_data;
	(void)slot;
	(void)mod_sections;
	if (context->install == NULL) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no Daggerfall data to run the mods on");
		return NULL;
	}
	holder = g_new0(UpgradeHolder, 1);
	holder->hooks = lf_hook_bus_new();
	holder->vfs = lf_vfs_new(lf_install_get_arena2_path(context->install));
	holder->session = lf_session_new(context->config, holder->hooks, holder->vfs, &local);
	if (holder->session == NULL) {
		g_propagate_error(error, (GError *)g_steal_pointer(&local));
		upgrade_holder_free(holder);
		return NULL;
	}

	/* the mods, with the session known before they run their top level */
	holder->mods = lf_mod_host_new(context->config, holder->hooks, holder->vfs);
	lf_mod_host_set_session(holder->mods, holder->session);
	lf_mod_host_add_bundled_search_paths(holder->mods);
	lf_mod_host_discover(holder->mods, &local);
	g_clear_error(&local);
	if (!lf_mod_host_load_all(holder->mods, &local)) {
		GPtrArray *failures;
		guint i;

		failures = lf_mod_host_get_failures(holder->mods);
		for (i = 0; i < failures->len; i++)
			g_printerr("librefall: mod %s\n", ((GError *)g_ptr_array_index(failures, i))->message);
	}
	migrator = lf_save_game_get_migrator(lf_session_get_save_game(holder->session));
	*out_holder = holder;
	*out_release = upgrade_holder_free;
	return (LrgSaveMigrator *)g_object_ref(migrator);
}

/*
 * upgrade_saves:
 * --upgrade-saves (U8.1): every slot of saves.dir converted in place
 * (lf_save_upgrade_directory()), one line per slot; LF_EXIT_UPGRADE when
 * any slot could not be converted (it is left untouched).  Needs no
 * game data.
 */
static gint
upgrade_saves(
	LfConfig  *config,
	LfInstall *install
){
	UpgradeMods mods_context;
	g_autoptr(GPtrArray) results = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *directory = NULL;
	gboolean ok;
	guint converted;
	guint failed;
	guint i;

	directory = configured_saves_dir(config);
	mods_context.config = config;
	mods_context.install = install;
	ok = opt_no_mods ? lf_save_upgrade_directory(directory, &results, &error) :
	     lf_save_upgrade_directory_with(directory, upgrade_mods_migrator, &mods_context, &results, &error);
	if (results == NULL) {
		g_printerr("librefall: %s: %s\n", directory, error->message);
		return LF_EXIT_UPGRADE;
	}
	g_print("Upgrading the save slots in %s to format %d: %u\n", directory,
	        LF_SAVE_FORMAT_VERSION, results->len);
	converted = 0;
	failed = 0;
	for (i = 0; i < results->len; i++) {
		LfSaveUpgradeResult *result;

		result = (LfSaveUpgradeResult *)g_ptr_array_index(results, i);
		switch (result->status) {
		case LF_SAVE_UPGRADE_CURRENT:
			g_print("  %-16s current (format %u)\n", result->slot, result->to_format);
			break;
		case LF_SAVE_UPGRADE_CONVERTED:
			converted++;
			g_print("  %-16s converted format %u -> %u in %u step%s, original kept as %s\n",
			        result->slot, result->from_format, result->to_format, result->steps,
			        result->steps == 1 ? "" : "s",
			        result->backup != NULL ? result->backup : "(none)");
			break;
		case LF_SAVE_UPGRADE_FAILED:
		default:
			failed++;
			g_print("  %-16s FAILED, left untouched: %s\n", result->slot,
			        result->message != NULL ? result->message : "unknown error");
			break;
		}
	}
	g_print("%u converted, %u failed\n", converted, failed);
	if (!ok) {
		g_printerr("librefall: %s\n", error->message);
		return LF_EXIT_UPGRADE;
	}
	return LF_EXIT_OK;
}

/*
 * NewGameExtras:
 * What --start-quest and --import-classic do once a new game started
 * (headless at once, windowed when the front end starts the game): a
 * late %LF_HOOK_NEW_GAME handler, after the session started the queued
 * quests.  A classic save that cannot be imported asks the session to
 * quit with LF_EXIT_NO_DATA.
 */
typedef struct {
	LfSession *session;
	LfVfs     *vfs;
	gboolean   failed;
} NewGameExtras;

/* --import-classic N: SAVE<N> beside ARENA2 onto the new game */
static gboolean
import_classic(
	NewGameExtras  *extras,
	GError        **error
){
	g_autofree gchar *saves_dir = NULL;
	g_autoptr(LfClassicSave) save = NULL;
	g_autoptr(LfClassicImport) import = NULL;

	saves_dir = lf_classic_saves_find_dir(lf_vfs_get_arena2_path(extras->vfs));
	if (saves_dir == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no SAVE0..SAVE5 beside %s",
		            lf_vfs_get_arena2_path(extras->vfs));
		return FALSE;
	}
	save = lf_classic_save_open(saves_dir, (guint)opt_import_classic, error);
	if (save == NULL)
		return FALSE;
	import = lf_classic_import_new(save, error);
	if (import == NULL)
		return FALSE;
	return lf_classic_import_apply(import, extras->session, error);
}

static gboolean
on_new_game_extras(
	LfHookEvent *event,
	gpointer     user_data
){
	NewGameExtras *extras;
	LfQuestMachine *machine;
	guint i;

	(void)event;
	extras = (NewGameExtras *)user_data;

	if (opt_import_classic >= 0) {
		g_autoptr(GError) error = NULL;

		if (!import_classic(extras, &error)) {
			g_printerr("librefall: --import-classic %d: %s\n", opt_import_classic,
			           error->message);
			extras->failed = TRUE;
			lf_session_request_quit(extras->session, LF_EXIT_NO_DATA);
			return FALSE;
		}
	}

	machine = lf_session_get_quest_machine(extras->session);
	for (i = 0; opt_start_quest != NULL && opt_start_quest[i] != NULL; i++) {
		g_autoptr(GError) error = NULL;

		if (machine == NULL ||
		    lf_quest_machine_start_quest_by_name(machine, opt_start_quest[i], &error) == 0)
			g_printerr("librefall: --start-quest %s: %s\n", opt_start_quest[i],
			           error != NULL ? error->message : "no quest machine");
	}
	return FALSE;
}

/* --list-classic-saves: the classic slots beside ARENA2 */
static gint
print_classic_saves(const gchar *arena2)
{
	g_autofree gchar *saves_dir = NULL;
	g_autoptr(GArray) slots = NULL;
	guint i;

	saves_dir = lf_classic_saves_find_dir(arena2);
	if (saves_dir == NULL) {
		g_print("No classic saves beside %s\n", arena2);
		return LF_EXIT_OK;
	}
	slots = lf_classic_saves_list(saves_dir);
	g_print("Classic saves in %s: %u\n", saves_dir, slots->len);
	for (i = 0; i < slots->len; i++) {
		g_autoptr(GError) error = NULL;
		g_autoptr(LfClassicSave) save = NULL;
		guint slot;

		slot = g_array_index(slots, guint, i);
		save = lf_classic_save_open(saves_dir, slot, &error);
		if (save == NULL)
			g_print("  SAVE%u  (unreadable: %s)\n", slot, error->message);
		else
			g_print("  SAVE%u  %s\n", slot,
			        lf_classic_save_get_name(save) != NULL ? lf_classic_save_get_name(save) : "");
	}
	return LF_EXIT_OK;
}

/*
 * start_autoplay_on_ready:
 * M22 (U22.1): `--autoplay NAME` starts once the world is ready (the
 * first world-ready, headless or windowed); a failure is reported and
 * the game goes on without it.
 */
static gboolean
start_autoplay_on_ready(
	LfHookEvent *event,
	gpointer     user_data
){
	LfSession *session = user_data;
	g_autoptr(GError) error = NULL;
	static gboolean started = FALSE;

	(void)event;
	if (started || opt_autoplay == NULL)
		return FALSE;
	started = TRUE;
	if (!lf_autoplay_start(lf_autoplay_ensure_for_session(session), opt_autoplay, NULL, &error))
		g_printerr("librefall: --autoplay %s: %s\n", opt_autoplay, error->message);
	return FALSE;
}

/*
 * quit_when_brain_ends:
 * M24: `--brain GOAL` without a window: the game ends with the brain's
 * play (0 reached, LF_EXIT_BRAIN failed or stopped).
 */
static gboolean
quit_when_brain_ends(
	LfHookEvent *event,
	gpointer     user_data
){
	LfSession *session = user_data;
	LfBrain *brain;

	(void)event;
	brain = lf_brain_get_for_session(session);
	if (brain == NULL || lf_brain_is_playing(brain) || lf_brain_get_state(brain) == LF_BRAIN_STATE_IDLE)
		return FALSE;
	if (lf_session_get_quit_requested(session, NULL))
		return FALSE;
	g_print("brain: %s: %s\n", lf_enum_to_nick(LF_TYPE_BRAIN_STATE, (gint)lf_brain_get_state(brain)),
	        lf_brain_get_message(brain) != NULL ? lf_brain_get_message(brain) : "");
	lf_session_request_quit(session, lf_brain_get_state(brain) == LF_BRAIN_STATE_DONE ? LF_EXIT_OK : LF_EXIT_BRAIN);
	return FALSE;
}

/*
 * Quitting on SIGINT / SIGTERM (M22, U22.2).
 *
 * The game's loops do not all run a GLib main context (a windowed front
 * end runs raylib's loop only), so the signal sources live on a context
 * of their own, run by a small thread.  A signal asks the running
 * session to quit (lf_session_request_quit(), exit status 0): every loop
 * already checks that flag each frame, so the game ends the normal way:
 * the control and MCP sockets are closed and removed, the hooks see
 * shutdown.  A signal before the session exists is kept and honoured as
 * soon as it does; a second signal while the first is being honoured
 * ends the process at once (128 + the signal).
 */
static GMutex     quit_signal_lock;
static LfSession *quit_signal_session = NULL;   /* strong, under the lock */
static gint       quit_signal_count = 0;        /* under the lock */

static gboolean
on_quit_signal(gpointer user_data)
{
	gint signo;
	gint count;

	signo = GPOINTER_TO_INT(user_data);
	g_mutex_lock(&quit_signal_lock);
	count = ++quit_signal_count;
	if (count == 1 && quit_signal_session != NULL)
		lf_session_request_quit(quit_signal_session, LF_EXIT_OK);
	g_mutex_unlock(&quit_signal_lock);
	if (count > 1) {
		g_printerr("librefall: %s again; exiting now\n", g_strsignal(signo));
		_exit(128 + signo);
	}
	g_printerr("librefall: %s; quitting\n", g_strsignal(signo));
	return G_SOURCE_CONTINUE;
}

static gpointer
quit_signal_thread(gpointer user_data)
{
	GMainContext *context;

	context = (GMainContext *)user_data;
	g_main_context_push_thread_default(context);
	for (;;)
		g_main_context_iteration(context, TRUE);
	return NULL;
}

/* SIGINT and SIGTERM end the game cleanly from now on */
static void
install_quit_signals(void)
{
	GMainContext *context;
	const gint signals[] = { SIGINT, SIGTERM };
	guint i;

	context = g_main_context_new();
	for (i = 0; i < G_N_ELEMENTS(signals); i++) {
		GSource *source;

		source = g_unix_signal_source_new(signals[i]);
		g_source_set_callback(source, on_quit_signal, GINT_TO_POINTER(signals[i]), NULL);
		g_source_attach(source, context);
		g_source_unref(source);
	}
	g_thread_unref(g_thread_new("lf-signals", quit_signal_thread, context));
}

/* the session the signals quit (NULL to let it go) */
static void
set_quit_signal_session(LfSession *session)
{
	g_mutex_lock(&quit_signal_lock);
	g_clear_object(&quit_signal_session);
	if (session != NULL) {
		quit_signal_session = g_object_ref(session);
		/* a signal that came while loading */
		if (quit_signal_count > 0)
			lf_session_request_quit(session, LF_EXIT_OK);
	}
	g_mutex_unlock(&quit_signal_lock);
}

/*
 * print_to_stderr:
 * --mcp-stdio: stdout carries the MCP client's messages, so everything
 * librefall prints goes to stderr instead.
 */
static void
print_to_stderr(const gchar *text)
{
	fputs(text, stderr);
}

/*
 * start_mcp:
 * M22 (U22.2): --mcp / --mcp-socket / --mcp-stdio / --mcp-http.  The
 * server is named after --profile (else the process id) and serves the
 * session for the whole run.  Returns NULL when none was asked for, or
 * with @error set when one could not start.
 */
static gboolean
mcp_requested(void)
{
	return opt_mcp || opt_mcp_socket != NULL || opt_mcp_stdio || opt_mcp_http != NULL;
}

static LfMcpServer *
start_mcp(
	LfConfig   *config,
	LfSession  *session,
	LfControl  *control,
	GError    **error
){
	g_autoptr(LfMcpServer) mcp = NULL;
	g_autofree gchar *instance = NULL;

	if (!mcp_requested())
		return NULL;
	mcp = lf_mcp_server_new(session);
	/* the control layer's instance name (control.instance, else the
	 * profile, else pid-N), so librefallctl -i and librefall-mcp
	 * --instance take the same name */
	instance = lf_control_instance_name(config, opt_profile);
	lf_mcp_server_set_instance(mcp, instance);
	/* the commands: the registry librefallctl reaches (U22.1) */
	if (control != NULL)
		lf_mcp_server_set_registry(mcp, lf_control_get_registry(control));
	if ((opt_mcp || opt_mcp_socket != NULL) && !lf_mcp_server_listen_socket(mcp, opt_mcp_socket, error))
		return NULL;
	if (opt_mcp_stdio && !lf_mcp_server_serve_stdio(mcp, error))
		return NULL;
	if (opt_mcp_http != NULL) {
		g_autofree gchar *host = NULL;
		const gchar *colon;
		const gchar *port_text;
		gchar *end;
		guint64 port;

		/* [HOST:]PORT; an IPv6 host is [::1]:PORT */
		colon = strrchr(opt_mcp_http, ':');
		port_text = colon != NULL ? colon + 1 : opt_mcp_http;
		if (colon != NULL) {
			host = g_strndup(opt_mcp_http, (gsize)(colon - opt_mcp_http));
			if (host[0] == '[' && host[strlen(host) - 1] == ']') {
				memmove(host, host + 1, strlen(host) - 2);
				host[strlen(host) - 2] = '\0';
			}
		}
		port = g_ascii_strtoull(port_text, &end, 10);
		if (*port_text == '\0' || *end != '\0' || port > G_MAXUINT16) {
			g_set_error(error, LF_ERROR, LF_ERROR_CONFIG, "--mcp-http %s: not [HOST:]PORT", opt_mcp_http);
			return NULL;
		}
		if (!lf_mcp_server_listen_http(mcp, host, (guint)port, NULL, error))
			return NULL;
	}
	return g_steal_pointer(&mcp);
}

/*
 * run_new_game:
 * The default run: an LfSession started with LfNewGame (start.* options,
 * StartNewCharacter rules), or with --load SLOT restored from a save
 * game (M3, U3.6), then
 *
 * - windowed without --load (M4): an LfFrontEnd begins at the stage
 *   lf_front_end_resolve_first_stage() picks (intro, title menu,
 *   character creation; --new-game skips the intro and the title); a
 *   first stage of GAME starts the game before the window opens;
 * - headless: always the quick-start character (no intro, title or
 *   character creation), so play scripts are deterministic;
 *
 * - windowed: LfGame presents the session (world-ready fires once the
 *   first space is uploaded, with "title", "game" and "session");
 * - --no-window: world-ready fires at once with "title" and "session",
 *   then --frames simulation frames run headless.
 *
 * --script loads at world-ready (load_script_on_ready()), or, windowed
 * with a front end that opens on the intro, the title or character
 * creation, before the window runs (load_script()).  The exit
 * status is the script's lf.test.quit(N) when something requested a
 * quit, else LF_EXIT_TIMEOUT for a headless script run and LF_EXIT_OK
 * otherwise.  @mods may point at NULL (--no-mods).
 */
static gint
run_new_game(
	LfConfig   *config,
	LfHookBus  *hooks,
	LfVfs      *vfs,
	LfModHost **mods
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(LfFrontEnd) front_end = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfMcpServer) mcp = NULL;
	ScriptLoad load;
	NewGameExtras extras;
	const gchar *title;
	gint exit_code;
	guint script_handler;
	guint extras_handler;
	guint autoplay_handler;

	title = "librefall";

	/* lf_session_new() only fails on the game data (missing or
	 * unreadable MAPS.BSA, BLOCKS.BSA, WOODS.WLD) */
	session = lf_session_new(config, hooks, vfs, &error);
	if (session == NULL) {
		g_printerr("librefall: %s\n", error->message);
		return LF_EXIT_NO_DATA;
	}
	/* M22 (U22.2): SIGINT / SIGTERM quit this session */
	set_quit_signal_session(session);

	/* --- M22 (U22.1): the control layer drives this session --- */
	if (game_control != NULL) {
		lf_control_set_session(game_control, session);
		if (*mods != NULL)
			lf_control_set_mod_host(game_control, *mods);
	}
	if (opt_time_scale_set)
		lf_session_set_time_scale(session, opt_time_scale_value);
	autoplay_handler = 0;
	if (opt_autoplay != NULL)
		autoplay_handler = lf_hook_bus_connect_full(hooks, LF_HOOK_WORLD_READY, "librefall",
		                                            start_autoplay_on_ready, session, NULL,
		                                            LF_HOOK_PRIORITY_LATE + 10);

	/* --- M22 (U22.2): the MCP server, from the first frame on --- */
	mcp = start_mcp(config, session, game_control, &error);
	if (mcp == NULL && error != NULL) {
		g_printerr("librefall: MCP: %s\n", error->message);
		return LF_EXIT_CONFIG;
	}

	/* --- --start-quest, --import-classic: after the new game starts --- */
	memset(&extras, 0, sizeof(extras));
	extras.session = session;
	extras.vfs = vfs;
	extras_handler = 0;
	if (opt_import_classic >= 0 || opt_start_quest != NULL)
		extras_handler = lf_hook_bus_connect_full(hooks, LF_HOOK_NEW_GAME, "librefall",
		                                          on_new_game_extras, &extras, NULL,
		                                          LF_HOOK_PRIORITY_LATE);

	if (opt_load != NULL) {
		/* --- M3: a save slot instead of a new game --- */
		if (!lf_save_game_load(lf_session_get_save_game(session), opt_load, &error)) {
			g_printerr("librefall: --load %s: %s\n", opt_load, error->message);
			return LF_EXIT_LOAD;
		}
	} else if (!opt_no_window) {
		/* --- M4: the front end; GAME as first stage starts at once --- */
		front_end = lf_front_end_new(session);
		if (!lf_front_end_begin(front_end, &error)) {
			g_printerr("librefall: new game: %s\n", error->message);
			return LF_EXIT_GAME;
		}
	} else {
		/* headless runs always skip the front end: quick start */
		options = lf_new_game_options_new_from_config(config);
		options->quick_character = TRUE;
		if (!lf_new_game_start(session, options, &error)) {
			g_printerr("librefall: new game: %s\n", error->message);
			return LF_EXIT_GAME;
		}
		if (extras.failed) {
			lf_hook_bus_disconnect(hooks, extras_handler);
			return LF_EXIT_NO_DATA;
		}
	}

	/* --- --script: loaded by the first world-ready --- */
	memset(&load, 0, sizeof(load));
	load.config = config;
	load.hooks = hooks;
	load.vfs = vfs;
	load.mods = mods;
	load.session = session;
	script_handler = 0;
	if (opt_script != NULL)
		script_handler = lf_hook_bus_connect_full(hooks, LF_HOOK_WORLD_READY, "librefall",
		                                          load_script_on_ready, &load, NULL,
		                                          LF_HOOK_PRIORITY_LATE);

	if (!opt_no_window) {
		/* --- windowed: the game emits world-ready --- */
		g_autoptr(LfGame) game = NULL;

		/* lf_game_new_for_session() cannot fail for valid arguments;
		 * window and graphics failures come from lf_game_run() */
		game = lf_game_new_for_session(config, hooks, session, title);
		/* M10 lane: UI addons come from the mods' directories */
		lf_game_set_mod_host(game, *mods);
		/* M9 (U9.1): the options window's Overhauls picker */
		lf_ui_overhauls_window_set_store(lf_game_get_ui(game), replacement_packs, NULL);
		if (front_end != NULL)
			lf_game_set_front_end(game, front_end);
		if (game_control != NULL)
			lf_control_set_game(game_control, game);
		/* a script for a run that opens on the front end loads now */
		if (opt_script != NULL && front_end != NULL &&
		    lf_front_end_get_stage(front_end) != LF_FRONT_END_STAGE_GAME) {
			load_script(&load, game);
			if (load.failed) {
				lf_hook_bus_disconnect(hooks, script_handler);
				return LF_EXIT_SCRIPT;
			}
		}
		if (!lf_game_run(game, &error)) {
			g_printerr("librefall: %s\n", error->message);
			/* M14 (U14.7): the headset session did not start */
			exit_code = error->domain == LRG_VR_ERROR ? LF_EXIT_VR : LF_EXIT_GAME;
		} else if (!lf_session_get_quit_requested(session, &exit_code)) {
			exit_code = LF_EXIT_OK;
		}
	} else {
		/* --- headless: world-ready now, then the frames --- */
		g_autoptr(LfHookEvent) ready = NULL;

		ready = lf_hook_event_new(LF_HOOK_WORLD_READY);
		lf_hook_event_set_string(ready, "title", title);
		lf_hook_event_set_object(ready, "session", G_OBJECT(session));
		/* M22: --headless has a game without a window (its features run) */
		if (opt_headless && game_control != NULL && lf_control_get_game(game_control) != NULL)
			lf_hook_event_set_object(ready, "game", G_OBJECT(lf_control_get_game(game_control)));
		lf_hook_bus_emit(hooks, ready);

		/* M24: --brain plays from here (a character first when none) */
		if (opt_brain != NULL && !lf_session_get_quit_requested(session, NULL)) {
			if (!lf_brain_start(lf_brain_ensure_for_session(session), opt_brain, &error)) {
				g_printerr("librefall: --brain %s: %s\n", opt_brain, error->message);
				return LF_EXIT_BRAIN;
			}
			if (!opt_headless || game_control == NULL || lf_control_get_socket_path(game_control) == NULL)
				lf_hook_bus_connect_full(hooks, LF_HOOK_POST_UPDATE, "librefall", quit_when_brain_ends, session,
				                         NULL, LF_HOOK_PRIORITY_LATE);
		}

		/* a script that failed or quit from its top level skips the loop;
		 * M22 (U22.1): --headless runs in real time until quit */
		exit_code = LF_EXIT_OK;
		if (opt_headless && !lf_session_get_quit_requested(session, NULL)) {
			if (!lf_control_run_headless(game_control, (guint)MAX(opt_frames, 0), &error)) {
				g_printerr("librefall: %s\n", error->message);
				exit_code = LF_EXIT_GAME;
			} else if (!lf_session_get_quit_requested(session, &exit_code)) {
				exit_code = LF_EXIT_OK;
			}
		} else if (!lf_session_get_quit_requested(session, NULL) &&
		    (opt_frames > 0 || opt_script != NULL || mcp != NULL || opt_brain != NULL) &&
		    !lf_session_run_headless(session, (guint)opt_frames, &error)) {
			g_printerr("librefall: %s\n", error->message);
			exit_code = LF_EXIT_GAME;
		} else {
			print_session_stats(session);
			if (lf_session_get_quit_requested(session, &exit_code)) {
				/* the quit's own status */
			} else if (opt_script != NULL) {
				g_printerr("librefall: --script %s did not call lf.test.quit() "
				           "within %d frames\n", opt_script, opt_frames);
				exit_code = LF_EXIT_TIMEOUT;
			}
		}
	}

	if (script_handler != 0)
		lf_hook_bus_disconnect(hooks, script_handler);
	if (extras_handler != 0)
		lf_hook_bus_disconnect(hooks, extras_handler);
	if (autoplay_handler != 0)
		lf_hook_bus_disconnect(hooks, autoplay_handler);
	/* M22 (U22.1): the control layer lets go of the game */
	if (game_control != NULL) {
		lf_control_close(game_control);
		lf_control_set_session(game_control, NULL);
	}
	return exit_code;
}

/*
 * run_multibox:
 * M16 (U16.4), M22 (U22.3): `--multibox N`.  The launcher's own options
 * (config.yaml and -s, for multibox.*) choose the placer and the layout;
 * lf_box_launch() makes the profiles BASE-1 .. BASE-N when missing,
 * starts N clients at their slots (the original options other than
 * --multibox and --profile go to every client, after the launcher's own,
 * so a later --set wins) and keeps them lined up until all have ended.
 * Returns the exit status: 0 when every client ended well.
 */
static gint
run_multibox(
	gchar **original,
	gint    count
){
	g_autoptr(GPtrArray) extra = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfConfig) config = NULL;
	g_autofree gchar *yaml_path = NULL;
	g_autofree gchar *program = NULL;
	gint status;
	guint i;

	/* --- the options every client gets --- */
	extra = g_ptr_array_new();
	for (i = 1; original[i] != NULL; i++) {
		if (strcmp(original[i], "--multibox") == 0 || strcmp(original[i], "--profile") == 0) {
			if (original[i + 1] != NULL)
				i++;
			continue;
		}
		if (g_str_has_prefix(original[i], "--multibox=") || g_str_has_prefix(original[i], "--profile="))
			continue;
		g_ptr_array_add(extra, original[i]);
	}
	g_ptr_array_add(extra, NULL);

	/* --- the launcher's options: the YAML, then -s --- */
	if (count < 2 || count > LF_MULTIBOX_MAX_CLIENTS) {
		g_printerr("librefall: --multibox takes 2 .. %d clients\n", LF_MULTIBOX_MAX_CLIENTS);
		return LF_EXIT_USAGE;
	}
	config = lf_config_new();
	if (!opt_no_yaml_config) {
		yaml_path = lf_config_find_yaml(opt_config);
		if (yaml_path != NULL && !lf_config_load_yaml_file(config, yaml_path, &error)) {
			g_printerr("librefall: %s\n", error->message);
			return LF_EXIT_CONFIG;
		}
	}
	for (i = 0; opt_set != NULL && opt_set[i] != NULL; i++) {
		g_auto(GStrv) kv = NULL;

		kv = g_strsplit(opt_set[i], "=", 2);
		if (kv[0] == NULL || kv[1] == NULL ||
		    !lf_config_set_from_string(config, g_strstrip(kv[0]), g_strstrip(kv[1]), &error)) {
			g_printerr("librefall: --set %s: %s\n", opt_set[i],
			           error != NULL ? error->message : "expects KEY=VALUE");
			return LF_EXIT_USAGE;
		}
	}

	/* the real binary, not /proc/self/exe: gowl execs the path itself */
	program = lf_box_launch_program(original[0]);
	status = lf_box_launch((guint)count, opt_profile, program, config,
	                       (const gchar * const *)extra->pdata, &error);
	if (status < 0) {
		g_printerr("librefall: %s\n", error->message);
		return g_error_matches(error, LF_ERROR, LF_ERROR_INVALID_DATA) ? LF_EXIT_USAGE : LF_EXIT_CONFIG;
	}
	return status == 0 ? LF_EXIT_OK : LF_EXIT_GAME;
}

/*
 * run_box_command:
 * M22 (U22.3): `--box-command LINE` to the controller of a running
 * --multibox launch of group BASE; its answer on stdout.
 */
static gint
run_box_command(void)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *reply = NULL;

	if (!lf_box_send_command(opt_profile != NULL ? opt_profile : "box", NULL, opt_box_command, &reply, &error)) {
		g_printerr("librefall: --box-command: %s\n", error->message);
		return LF_EXIT_GAME;
	}
	g_print("%s\n", reply != NULL ? reply : "");
	return LF_EXIT_OK;
}

/*
 * sandbox_network:
 * What network the sandboxed game keeps.  Offline play needs none.  With
 * the online feature (M16; the M16 integration wired it) the game
 * connects out to its realm only: online.server's port (7710 when it
 * names none), or any port while online.server is unset (the online
 * window then asks for the server; a malformed one keeps the network
 * shut and the online window reports it).
 */
static LrgSandboxNetwork
sandbox_network(
	LfConfig *config,
	guint16  *port
){
	g_autofree gchar *server = NULL;
	g_autofree gchar *host = NULL;
	guint server_port;

	*port = 0;
	if (!lf_config_feature_is_enabled(config, "online", FALSE))
		return LRG_SANDBOX_NETWORK_NONE;
	g_object_get(config, "online-server", &server, NULL);
	if (server == NULL || server[0] == '\0')
		return LRG_SANDBOX_NETWORK_CLIENT;
	if (!lf_online_parse_address(server, &host, &server_port, NULL))
		return LRG_SANDBOX_NETWORK_NONE;
	*port = (guint16)server_port;
	return LRG_SANDBOX_NETWORK_CLIENT;
}

/*
 * sandbox_reexec_bwrap:
 * tooling lane: sandbox.bubblewrap re-executes the process inside bubblewrap
 * (once: the process inside sees LIBREFALL_SANDBOX_OUTER).  Returns only
 * when it did not re-execute: "never", already inside, or "auto" without
 * a usable bwrap; FALSE when "always" cannot have it (reported).
 */
static gboolean
sandbox_reexec_bwrap(
	LfConfig     *config,
	const gchar  *arena2,
	gchar       **original
){
	g_autoptr(LrgSandbox) policy = NULL;
	g_autofree gchar *bwrap = NULL;
	g_autofree gchar *exe = NULL;
	g_auto(GStrv) command = NULL;
	g_auto(GStrv) args = NULL;
	LrgSandboxNetwork network;
	gint mode;
	guint16 port;

	g_object_get(config, "sandbox-bubblewrap", &mode, NULL);
	if (mode == LF_SANDBOX_BUBBLEWRAP_NEVER || g_getenv(LF_SANDBOX_OUTER_ENV) != NULL)
		return TRUE;
	bwrap = g_find_program_in_path("bwrap");
	if (bwrap == NULL) {
		if (mode == LF_SANDBOX_BUBBLEWRAP_ALWAYS) {
			g_printerr("librefall: --sandbox: sandbox.bubblewrap=always but bwrap is not installed\n");
			return FALSE;
		}
		g_message("sandbox: bwrap is not installed; the in-process sandbox only");
		return TRUE;
	}

	/* the same program and arguments, inside bubblewrap */
	exe = g_file_read_link("/proc/self/exe", NULL);
	command = g_strdupv(original);
	if (exe != NULL) {
		g_free(command[0]);
		command[0] = g_steal_pointer(&exe);
	}
	network = sandbox_network(config, &port);
	policy = lf_sandbox_new_game_policy(config, arena2, network, port);
	args = lf_sandbox_build_bwrap_argv(policy, bwrap, (const gchar * const *)command);
	g_debug("sandbox: re-executing inside %s", bwrap);
	execv(bwrap, args);
	if (mode == LF_SANDBOX_BUBBLEWRAP_ALWAYS) {
		g_printerr("librefall: --sandbox: cannot run %s: %s\n", bwrap, g_strerror(errno));
		return FALSE;
	}
	g_message("sandbox: cannot run %s (%s); the in-process sandbox only", bwrap, g_strerror(errno));
	return TRUE;
}

/*
 * apply_sandbox:
 * tooling lane: the lock.  Called once the mods are loaded (their crispy C code
 * is compiled and loaded by now) and before the window opens.
 */
static gboolean
apply_sandbox(
	LfConfig    *config,
	const gchar *arena2
){
	g_autoptr(LrgSandbox) policy = NULL;
	g_autoptr(GError) error = NULL;
	LrgSandboxNetwork network;
	guint16 port;

	network = sandbox_network(config, &port);
	policy = lf_sandbox_new_game_policy(config, arena2, network, port);
	if (!lf_sandbox_apply(policy, &error)) {
		g_printerr("librefall: %s\n", error->message);
		return FALSE;
	}
	if (opt_verbose) {
		g_autofree gchar *text = lrg_sandbox_describe(policy);

		g_printerr("librefall: sandbox applied\n%s", text);
	}
	g_message("sandbox applied (Landlock ABI %d%s)", lrg_sandbox_get_applied_abi(policy),
	          lrg_sandbox_get_threads_synced(policy) ? "" : ", earlier threads unrestricted");
	return TRUE;
}

/*
 * restart_into_profile:
 * M8 (U8.6): the profiles page's "Use" asked for another profile.  The
 * process starts itself again with the original command line, any
 * --profile replaced by the requested one.  Returns only when exec
 * failed (reported).
 */
static void
restart_into_profile(
	gchar       **original,
	const gchar  *profile
){
	g_autoptr(GPtrArray) args = NULL;
	guint i;

	args = g_ptr_array_new();
	for (i = 0; original[i] != NULL; i++) {
		if (i > 0 && strcmp(original[i], "--profile") == 0) {
			if (original[i + 1] != NULL)
				i++;
			continue;
		}
		if (i > 0 && g_str_has_prefix(original[i], "--profile="))
			continue;
		g_ptr_array_add(args, original[i]);
	}
	g_ptr_array_add(args, (gpointer)"--profile");
	g_ptr_array_add(args, (gpointer)profile);
	g_ptr_array_add(args, NULL);
	/* tooling lane: a sandboxed process cannot start programs, itself included */
	if (lf_sandbox_is_active()) {
		g_printerr("librefall: the sandbox cannot restart the game; start it again with "
		           "--profile %s\n", profile);
		return;
	}
	g_message("restarting with the profile %s", profile);
	execv("/proc/self/exe", (gchar **)args->pdata);
	execvp(original[0], (gchar **)args->pdata);
	g_printerr("librefall: cannot restart with the profile %s: %s\n", profile, g_strerror(errno));
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_autoptr(GOptionContext) context = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfInstallLocator) locator = NULL;
	g_autoptr(LfInstall) install = NULL;
	g_autoptr(LfHookEvent) mounted = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfModHost) mods = NULL;
	g_autofree gchar *yaml_path = NULL;
	g_autofree gchar *yaml_arena2 = NULL;
	LfConfig *config;
	LfHookBus *hooks;
	gboolean fatal;
	gint status;
	g_auto(GStrv) original_argv = NULL;

	/* the command line as given, for a restart into another profile */
	original_argv = g_strdupv(argv);

	/* --- 1. command line --- */
	context = g_option_context_new("- run The Elder Scrolls II: Daggerfall on libregnum");
	g_option_context_set_summary(context,
		"A native GLib/GObject Daggerfall engine with mods (Lua, Python,\n"
		"PyGObject, Gjs, crispy C), third-person play and MMO features.");
	g_option_context_set_description(context, help_description);
	g_option_context_add_main_entries(context, entries, NULL);

	if (!g_option_context_parse(context, &argc, &argv, &error)) {
		g_printerr("librefall: %s\n", error->message);
		return LF_EXIT_USAGE;
	}

	if (opt_verbose)
		g_setenv("G_MESSAGES_DEBUG", "all", TRUE);
	/* M22 (U22.2): stdout belongs to the MCP client */
	if (opt_mcp_stdio)
		g_set_print_handler(print_to_stderr);

	if (opt_version) {
		g_print("librefall %s\n", lf_get_version());
		return LF_EXIT_OK;
	}
	if (opt_license) {
		g_print("%s", license_text);
		return LF_EXIT_OK;
	}
	if (opt_generate_yaml) {
		g_autoptr(LfConfig) defaults = NULL;
		g_autofree gchar *yaml = NULL;

		defaults = lf_config_new();
		yaml = lf_config_to_yaml(defaults);
		g_print("%s", yaml);
		return LF_EXIT_OK;
	}
	if (opt_generate_c) {
		g_print("%s", lf_config_get_default_c_source());
		return LF_EXIT_OK;
	}
	if (opt_generate_reference) {
		g_autofree gchar *org = NULL;

		org = lf_config_to_org_reference();
		g_print("%s", org);
		return LF_EXIT_OK;
	}
	if (opt_generate_l10n) {
		g_autofree gchar *template = NULL;

		template = l10n_template();
		g_print("%s", template);
		return LF_EXIT_OK;
	}
	if (opt_generate_control_reference) {
		g_autoptr(LfConfig) defaults = NULL;
		g_autoptr(LfHookBus) bus = NULL;
		g_autoptr(LfControl) reference = NULL;
		g_autofree gchar *org = NULL;

		defaults = lf_config_new();
		bus = lf_hook_bus_new();
		reference = lf_control_new(defaults, bus);
		org = lf_control_generate_reference(reference);
		g_print("%s", org);
		return LF_EXIT_OK;
	}

	/* M22 (U22.1): headless is a windowless game run until quit */
	if (opt_headless)
		opt_no_window = TRUE;

	if (!check_building() || !check_overworld() || !check_new_game())
		return LF_EXIT_USAGE;

	/* --- M16 (U16.4): --multibox starts the clients and waits --- */
	if (opt_multibox != 0)
		return run_multibox(original_argv, opt_multibox);
	/* --- M22 (U22.3): --box-command talks to a running launch --- */
	if (opt_box_command != NULL)
		return run_box_command();

	/* --- M8 (U8.6): the profile picks every path read from here on --- */
	if (opt_profile != NULL) {
		g_autoptr(LfProfile) profile = NULL;

		profile = lf_profile_new(opt_profile, &error);
		if (profile == NULL) {
			g_printerr("librefall: --profile: %s\n", error->message);
			return LF_EXIT_USAGE;
		}
		if (!lf_profile_ensure(profile, &error)) {
			g_printerr("librefall: --profile %s: %s\n", opt_profile, error->message);
			return LF_EXIT_CONFIG;
		}
		lf_profile_set_active(profile);
	}

	config = lf_config_get_default();
	hooks = lf_hook_bus_get_default();

	/* --- 2. YAML configuration --- */
	if (!opt_no_yaml_config) {
		yaml_path = lf_config_find_yaml(opt_config);
		if (yaml_path == NULL && opt_config != NULL) {
			g_autofree gchar *shown = NULL;

			shown = lf_fs_expand_user_path(opt_config);
			g_printerr("librefall: configuration '%s' not found\n", shown);
			return LF_EXIT_CONFIG;
		}
		if (yaml_path != NULL) {
			if (!lf_config_load_yaml_file(config, yaml_path, &error)) {
				g_printerr("librefall: %s\n", error->message);
				return LF_EXIT_CONFIG;
			}
			g_debug("YAML configuration loaded from %s", yaml_path);
		}
	}
	yaml_arena2 = g_strdup(lf_config_get_arena2_path(config));

	/* --- 3. C configuration --- */
	if (!opt_no_c_config || opt_recompile) {
		apply_c_config(config, hooks, &fatal);
		if (fatal)
			return LF_EXIT_CONFIG;
		if (opt_recompile)
			return LF_EXIT_OK;
	}

	/* --- 4. command line overrides --- */
	if (!apply_cli_overrides(config))
		return LF_EXIT_USAGE;

	lf_hook_bus_emit_simple(hooks, LF_HOOK_CONFIG_LOADED);

	/* M9: the language and the translation pack; an explicit pack or
	 * font that is not there is an error, later changes switch at once */
	{
		g_autoptr(GError) l10n_error = NULL;

		if (!lf_l10n_apply_config(lf_l10n_get_default(), config, &l10n_error)) {
			g_printerr("librefall: %s\n", l10n_error->message);
			return LF_EXIT_CONFIG;
		}
		lf_l10n_bind_config(lf_l10n_get_default(), config);
	}

	/* asset packs are fetched, installed and listed with no game data */
	if (opt_fetch_assets != NULL || opt_install_asset != NULL || opt_list_assets)
		return run_assets(config);
	if (opt_asset_pack != NULL) {
		g_printerr("librefall: --asset-pack names the pack of an --install-asset archive\n");
		return LF_EXIT_USAGE;
	}

	/* listing saves needs no game data either */
	if (opt_list_saves)
		return print_saves(config);

	/* listing mods needs no game data: they load without overlays */
	if (opt_list_mods) {
		g_autoptr(LfDfmodLibrary) dfmods = NULL;

		mods = load_mods(config, hooks, NULL);
		print_mods(mods);
		/* M9 (U9.2): the .dfmod bundles */
		dfmods = load_dfmods(config, NULL);
		print_dfmods(dfmods);
		return LF_EXIT_OK;
	}

	/* nor does listing the replacement packs */
	if (opt_list_packs) {
		g_autoptr(LfOverhauls) packs = NULL;
		g_autofree gchar *text = NULL;

		packs = lf_overhauls_new(config);
		if (!lf_overhauls_scan(packs, &error)) {
			g_printerr("librefall: %s\n", error->message);
			return LF_EXIT_CONFIG;
		}
		text = lf_overhauls_describe(packs);
		g_print("%s", text);
		return LF_EXIT_OK;
	}

	/* M14 (U14.7): --vr (video.vr) needs an OpenXR runtime and a headset;
	 * checked before any data or window, so it fails at once and clearly */
	{
		gboolean vr;

		g_object_get(config, "video-vr", &vr, NULL);
		if (vr) {
			g_autofree gchar *runtime = NULL;
			g_autofree gchar *system = NULL;
			g_autoptr(GError) vr_error = NULL;

			if (!lf_vr_probe(&runtime, &system, &vr_error)) {
				g_printerr("librefall: --vr: %s\n", vr_error->message);
				return LF_EXIT_VR;
			}
			g_message("VR: %s, headset %s", runtime != NULL ? runtime : "OpenXR",
			          system != NULL ? system : "found");
		}
	}

	/* --- 5. Daggerfall data --- */
	locator = lf_install_locator_new();
	{
		gboolean autodetect;
		g_auto(GStrv) search_paths = NULL;

		g_object_get(config,
		             "arena2-autodetect", &autodetect,
		             "arena2-search-paths", &search_paths,
		             NULL);
		lf_install_locator_set_autodetect(locator, autodetect);
		lf_install_locator_set_search_paths(locator, (const gchar * const *)search_paths);
	}
	lf_install_locator_set_explicit(locator, LF_INSTALL_SOURCE_CLI, opt_arena2);
	lf_install_locator_set_explicit(locator, LF_INSTALL_SOURCE_YAML_CONFIG, yaml_arena2);

	/* the C configuration set the path when it differs from the YAML's */
	if (g_strcmp0(yaml_arena2, lf_config_get_arena2_path(config)) != 0) {
		lf_install_locator_set_explicit(locator, LF_INSTALL_SOURCE_C_CONFIG,
		                                lf_config_get_arena2_path(config));
	}

	if (opt_list_features) {
		list_features(config);
		return LF_EXIT_OK;
	}

	if (opt_list_installs) {
		print_installs(locator);
		print_mw_installs(config);
		return LF_EXIT_OK;
	}

	/* G7: --upgrade-saves runs the mods of a slot that holds their sections, so it
	 * looks for the data too, but converts the built-in sections without it */
	if (opt_upgrade_saves) {
		install = lf_install_locator_resolve(locator, &error);
		g_clear_error(&error);
		return upgrade_saves(config, install);
	}

	install = lf_install_locator_resolve(locator, &error);
	if (install == NULL) {
		g_printerr("librefall: %s\n", error->message);
		return LF_EXIT_NO_DATA;
	}
	if (opt_list_classic_saves)
		return print_classic_saves(lf_install_get_arena2_path(install));

	mounted = lf_hook_event_new(LF_HOOK_ARENA2_MOUNTED);
	lf_hook_event_set_string(mounted, "path", lf_install_get_arena2_path(install));
	lf_hook_event_set_string(mounted, "source",
		lf_enum_to_nick(LF_TYPE_INSTALL_SOURCE, (gint)lf_install_get_source(install)));
	lf_hook_bus_emit(hooks, mounted);

	/* tooling lane: an outer bubblewrap layer re-executes the game inside it now,
	 * before the mods are compiled and loaded */
	{
		gboolean sandbox;

		g_object_get(config, "sandbox-enabled", &sandbox, NULL);
		if (sandbox && !sandbox_reexec_bwrap(config, lf_install_get_arena2_path(install), original_argv))
			return LF_EXIT_SANDBOX;
	}

	/* --- 6. mods, layered over ARENA2 before anything is built --- */
	vfs = lf_vfs_new(lf_install_get_arena2_path(install));

	/* M9 (U9.1): the replacement packs, a layer above the mods */
	replacement_packs = lf_overhauls_new(config);
	if (!lf_overhauls_scan(replacement_packs, &error)) {
		g_printerr("librefall: %s; no replacement pack is used\n", error->message);
		g_clear_error(&error);
	}
	g_debug("%u replacement pack(s) mounted", lf_overhauls_apply(replacement_packs, vfs));

	/* G7: the mods' and bundles' translation packs are read through the VFS */
	lf_l10n_attach_vfs(lf_l10n_get_default(), vfs);

	if (opt_no_mods) {
		g_autoptr(LfHookEvent) none = NULL;

		/* mods-loaded still fires so configs need not special-case it */
		none = lf_hook_event_new(LF_HOOK_MODS_LOADED);
		lf_hook_event_set_int(none, "count", 0);
		lf_hook_bus_emit(hooks, none);
	} else {
		g_autoptr(LfDfmodLibrary) dfmods = NULL;

		/* M9 (U9.2): .dfmod bundles first, so librefall mods win over them */
		dfmods = load_dfmods(config, vfs);
		mods = load_mods(config, hooks, vfs);
	}

	/* G7: the bundles' translation packs (the mods' joined as they loaded) */
	{
		g_autoptr(GError) l10n_error = NULL;

		if (!lf_l10n_reload(lf_l10n_get_default(), &l10n_error))
			g_warning("localization: %s; keeping the current language", l10n_error->message);
	}

	/* M22 (U22.2): SIGINT / SIGTERM end a game cleanly (sockets removed) */
	if (!is_viewer_run())
		install_quit_signals();

	/* M22 (U22.1): the control socket opens before the sandbox locks in
	 * (the socket file is created now, connections are accepted later) */
	if (!is_viewer_run()) {
		gboolean enabled;

		g_object_get(config, "control-enabled", &enabled, NULL);
		enabled = !opt_no_control && (opt_headless || enabled);
		/* M22 (U22.2): MCP serves the control layer's commands, socket or not */
		if (opt_headless || enabled || mcp_requested()) {
			game_control = lf_control_new(config, hooks);
			lf_control_set_headless(game_control, opt_headless);
			lf_control_set_default(game_control);
		}
		if (enabled) {
			g_autofree gchar *instance = lf_control_instance_name(config, opt_profile);
			g_autoptr(GError) control_error = NULL;

			if (!lf_control_listen(game_control, instance, &control_error)) {
				if (opt_headless) {
					g_printerr("librefall: control socket: %s\n", control_error->message);
					g_clear_object(&game_control);
					return LF_EXIT_CONTROL;
				}
				g_warning("control socket: %s; the game runs without it", control_error->message);
			} else {
				g_message("control: %s (librefallctl -i %s)", lf_control_get_socket_path(game_control),
				          instance);
			}
		}
	}

	/* tooling lane: the sandbox locks in here: mods and config.c are compiled
	 * and loaded, the window and the sound are not open yet */
	{
		gboolean sandbox;

		g_object_get(config, "sandbox-enabled", &sandbox, NULL);
		if (sandbox && !apply_sandbox(config, lf_install_get_arena2_path(install)))
			return LF_EXIT_SANDBOX;
	}

	/* --- 7. world: the viewer, or a new game --- */
	lf_hook_bus_emit_simple(hooks, LF_HOOK_STARTUP);
	if (is_viewer_run())
		status = run_world(config, hooks, vfs);
	else {
		status = run_new_game(config, hooks, vfs, &mods);
		set_quit_signal_session(NULL);
	}

	lf_hook_bus_emit_simple(hooks, LF_HOOK_SHUTDOWN);

	/* M22 (U22.1): the socket closes with the game */
	if (game_control != NULL) {
		lf_control_close(game_control);
		lf_control_set_default(NULL);
		g_clear_object(&game_control);
	}

	/* mods unload after shutdown so their handlers saw it */
	g_clear_object(&mods);
	g_clear_object(&replacement_packs);

	/* M8 (U8.6): the profiles page asked for another profile */
	if (lf_profile_get_requested_switch() != NULL && status == LF_EXIT_OK)
		restart_into_profile(original_argv, lf_profile_get_requested_switch());

	g_free(opt_config);
	g_free(opt_c_config);
	g_free(opt_arena2);
	g_free(opt_camera);
	g_free(opt_location);
	g_free(opt_region);
	g_free(opt_dungeon);
	g_free(opt_building);
	g_free(opt_start_cell);
	g_free(opt_script);
	g_free(opt_seed_text);
	g_free(opt_fixed_dt_text);
	g_free(opt_time_scale_text);
	g_free(opt_spells);
	g_free(opt_load);
	g_free(opt_saves_dir);
	g_free(opt_perf_log);
	g_free(opt_profile);
	g_free(opt_box_command);
	g_free(opt_quest_source);
	g_free(opt_dfu_path);
	g_free(opt_autoplay);
	g_free(opt_brain);
	g_strfreev(opt_start_quest);
	g_strfreev(opt_set);
	g_free(opt_mcp_socket);
	g_free(opt_mcp_http);
	g_free(opt_assets_dir);
	g_free(opt_fetch_assets);
	g_strfreev(opt_install_asset);
	g_free(opt_asset_pack);

	return status;
}
