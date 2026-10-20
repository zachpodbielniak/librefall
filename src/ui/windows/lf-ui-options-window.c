/*
 * lf-ui-options-window.c - the options window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Classic Daggerfall has no settings window beyond the pause panel;
 * the option set follows Daggerfall Unity's AdvancedSettingsWindow
 * (MIT License, Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity) mapped onto librefall's
 * own LfConfig keys; no DFU code is ported.  The window is a 320x200
 * panel with six pages (video, audio, controls, keys, gameplay,
 * enhancements).  Every option row is generic: the LfConfig property
 * behind its key gives the type, range and enum values, so a row is
 * just "key, label, step, flags".  A click on the row or its ">" button
 * steps forward, "<" steps back; booleans toggle.
 *
 * Changes apply to the session's LfConfig at once and are saved to the
 * user YAML file (lf_config_get_user_yaml_path()): the saved document
 * is the user file as it is on disk (or, before there is one, the first
 * configuration lf_config_find_yaml() finds, or the defaults) with only
 * the options and bindings edited in this window replaced, so command
 * line overrides of this run (--set, --seed, --arena2) are never
 * written.  A user file that does not parse is never overwritten.
 *
 * The keys page lists every bound action; clicking one waits for a key
 * (DFU's controls window: click, then press): typed text arrives as
 * OnKeyDown of the focused row, every other key (function keys, arrows,
 * Escape) is read from the keyboard in the root's OnUpdate.  Escape
 * cancels, Backspace unbinds.  While waiting, the input-action hook is
 * consumed so the game does not act on the key.  lf_config_set_binding()
 * emits LfConfig::binding-changed, on which a running LfGame re-resolves
 * its LfInput, so a new binding works at once.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

#include <math.h>
#include <string.h>

#define OPT_ROWS          (13)
#define OPT_ROW_X         (12.0f)
#define OPT_ROW_Y         (30.0f)
#define OPT_ROW_H         (10.0f)
#define OPT_ROW_W         (174.0f)
#define OPT_LESS_X        (188.0f)
#define OPT_VALUE_X       (244.0f)
#define OPT_MORE_X        (288.0f)
#define OPT_ARROW_W       (12.0f)
#define OPT_TAB_X         (10.0f)
#define OPT_TAB_Y         (15.0f)
#define OPT_TAB_W         (41.0f)
#define OPT_TAB_STEP      (43.0f)
#define OPT_TAB_H         (10.0f)

/* click ids: kind * 100 + index */
#define OPT_ID_TAB         (100)
#define OPT_ID_ROW         (200)
#define OPT_ID_LESS        (300)
#define OPT_ID_MORE        (400)
#define OPT_ID_SCROLL_UP   (500)
#define OPT_ID_SCROLL_DOWN (600)
#define OPT_ID_CLOSE       (700)
#define OPT_ID_OVERHAULS   (800)

typedef enum {
	OPT_PAGE_VIDEO,
	OPT_PAGE_AUDIO,
	OPT_PAGE_CONTROLS,
	OPT_PAGE_KEYS,
	OPT_PAGE_GAMEPLAY,
	OPT_PAGE_ENHANCEMENTS,
	OPT_PAGE_LOOK,
	OPT_PAGE_COUNT
} OptPage;

/* row flags */
#define OPT_PERCENT     (1u << 0)   /* a 0..1 number shown as a percentage */
#define OPT_RESTART     (1u << 1)   /* read at start-up: the next start */
#define OPT_RESOLUTION  (1u << 2)   /* video.width + video.height presets */
#define OPT_SOUNDFONT   (1u << 3)   /* auto or one of the found SoundFonts */
#define OPT_PRESET      (1u << 4)   /* M8 (U8.6): the graphics presets over the video options */
#define OPT_USE_PAD     (1u << 5)   /* M21 (U21.1): the "Use controller" action row */
#define OPT_PAD_FAMILY  (1u << 6)   /* M21 (U21.1): auto, or one of the controller families */
#define OPT_MODERN_UI   (1u << 7)   /* the modern UI preset (lf_config_apply_modern_ui()) */

typedef struct {
	const gchar *key;     /* dotted LfConfig key */
	const gchar *label;
	gdouble      step;    /* numbers: one click */
	guint        flags;
} OptRow;

static const gchar *const page_names[OPT_PAGE_COUNT] = {
	LF_N("Video"), LF_N("Audio"), LF_N("Controls"), LF_N("Keys"), LF_N("Gameplay"), LF_N("Enhance"),
	LF_N("Look")
};

static const OptRow video_rows[] = {
	{ "video.width", LF_N("Resolution"), 0.0, OPT_RESOLUTION | OPT_RESTART },
	{ "video.fullscreen", LF_N("Full screen"), 0.0, OPT_RESTART },
	{ "video.vsync", LF_N("Vertical sync"), 0.0, OPT_RESTART },
	{ "video.target-fps", LF_N("Frame limit"), 30.0, OPT_RESTART },
	{ "video.fov", LF_N("Field of view"), 5.0, OPT_RESTART },
	{ "video.intro", LF_N("Intro cinematics"), 0.0, 0 },
	{ "ui.scale", LF_N("Interface scale"), 1.0, 0 },
	{ "ui.crosshair", LF_N("Crosshair"), 0.0, 0 },
	/* M14 (U14.5): the skin switches live */
	{ "ui.skin", LF_N("Interface skin"), 0.0, 0 },
	{ "ui.theme", LF_N("Interface theme"), 0.0, 0 },
	/* the modern UI preset: the plus skin, the modern HUD and the rest */
	{ "ui.modern-hud", LF_N("Modern UI"), 0.0, OPT_MODERN_UI },
	/* M7 parity (U7.3) */
	{ "ui.large-hud", LF_N("Large HUD"), 0.0, 0 },
	{ "ui.tooltips", LF_N("Tooltips"), 0.0, 0 },
	/* M7 acceptance */
	{ "video.retro-mode", LF_N("Retro mode"), 0.0, 0 },
	{ "ui.enhanced-item-lists", LF_N("16-item lists"), 0.0, 0 },
	/* M8 (U8.6): the presets set view distance, texture filter and render
	 * scale; the menu of the front end */
	{ "video.render-scale", LF_N("Graphics preset"), 0.0, OPT_PRESET },
	{ "video.render-scale", LF_N("Render scale"), 0.05, OPT_PERCENT },
	{ "ui.main-menu", LF_N("Main menu"), 0.0, 0 },
	{ NULL, NULL, 0.0, 0 }
};

static const OptRow audio_rows[] = {
	{ "audio.master-volume", LF_N("Master volume"), 0.05, OPT_PERCENT },
	{ "audio.music-volume", LF_N("Music volume"), 0.05, OPT_PERCENT },
	{ "audio.sfx-volume", LF_N("Sound volume"), 0.05, OPT_PERCENT },
	{ "audio.music-enabled", LF_N("Music"), 0.0, 0 },
	{ "audio.alternate-music", LF_N("Alternate music"), 0.0, 0 },
	{ "audio.positional-sfx", LF_N("Positional sound"), 0.0, 0 },
	{ "audio.soundfont", "SoundFont", 0.0, OPT_SOUNDFONT | OPT_RESTART },
	/* M14 integration: the immersive audio (U14.6) */
	{ "audio.footsteps", LF_N("Footsteps"), 0.0, 0 },
	{ "audio.armor-sway", LF_N("Armour sway"), 0.0, 0 },
	{ "audio.reverb", LF_N("Reverb"), 0.0, 0 },
	{ "audio.low-pass", LF_N("Muffled sounds"), 0.0, 0 },
	{ "audio.dungeon-fog", LF_N("Dungeon fog"), 0.0, 0 },
	{ "audio.sound-beds", LF_N("Sound beds"), 0.0, 0 },
	{ "audio.sound-bed-volume", LF_N("Sound bed volume"), 0.05, OPT_PERCENT },
	/* M14 gaps (U14.10): LrgFoley's generated clip families */
	{ "audio.generated-clips", LF_N("Generated sounds"), 0.0, 0 },
	{ NULL, NULL, 0.0, 0 }
};

static const OptRow controls_rows[] = {
	{ "camera.mouse-sensitivity", LF_N("Mouse sensitivity"), 0.05, 0 },
	{ "camera.invert-y", LF_N("Invert mouse"), 0.0, 0 },
	{ "controls.head-bobbing", LF_N("Head bobbing"), 0.0, 0 },
	{ "controls.toggle-sneak", LF_N("Toggle sneak"), 0.0, 0 },
	{ "controls.handedness", LF_N("Handedness"), 0.0, 0 },
	{ "controls.weapon-swing-mode", LF_N("Weapon swing"), 0.0, 0 },
	{ "controls.weapon-sensitivity", LF_N("Swing sensitivity"), 0.1, 0 },
	{ "controls.camera-recoil", LF_N("Camera recoil"), 0.0, 0 },
	{ "camera.mode", LF_N("Start camera"), 0.0, OPT_RESTART },
	/* M7 parity (U7.3) */
	{ "controls.enable-controller", LF_N("Gamepad"), 0.0, 0 },
	{ "controls.joystick-deadzone", LF_N("Stick dead zone"), 0.05, OPT_PERCENT },
	/* M7 acceptance */
	{ "controls.mouse-smoothing", LF_N("Mouse smoothing"), 0.1, OPT_PERCENT },
	{ "controls.bow-drawback", LF_N("Bow drawback"), 0.0, 0 },
	{ "controls.joystick-look-sensitivity", LF_N("Stick look speed"), 0.1, 0 },
	{ "controls.joystick-cursor-sensitivity", LF_N("Stick pointer speed"), 0.1, 0 },
	{ "controls.joystick-movement-threshold", LF_N("Stick full speed at"), 0.05, OPT_PERCENT },
	/* M21 (U21.1): the controller (the page scrolls) */
	{ "controller.profile", LF_N("Use controller"), 0.0, OPT_USE_PAD },
	{ "controller.family", LF_N("Controller type"), 0.0, OPT_PAD_FAMILY },
	{ "controller.invert-look-y", LF_N("Invert stick look"), 0.0, 0 },
	{ "controller.look-curve", LF_N("Stick look curve"), 0.25, 0 },
	{ "controller.vibration", LF_N("Vibration"), 0.0, 0 },
	{ "controller.vibration-strength", LF_N("Vibration strength"), 0.1, OPT_PERCENT },
	{ "controller.prompts", LF_N("Pad prompts"), 0.0, 0 },
	{ "controller.keyboard-hint", LF_N("Keyboard hint"), 0.0, 0 },
	{ "controller.offer", LF_N("Offer pad setup"), 0.0, 0 },
	{ "controller.steam-deck-layout", LF_N("Steam Deck layout"), 0.0, OPT_RESTART },
	{ NULL, NULL, 0.0, 0 }
};

static const OptRow gameplay_rows[] = {
	{ "start.in-dungeon", LF_N("Start in dungeon"), 0.0, 0 },
	{ "start.skip-intro", LF_N("Skip intro and title"), 0.0, 0 },
	{ "start.skip-chargen", LF_N("Random character"), 0.0, 0 },
	{ "start.quick-character", LF_N("Quick-start character"), 0.0, 0 },
	{ "start.cell-x", LF_N("Start cell X"), 1.0, 0 },
	{ "start.cell-y", LF_N("Start cell Y"), 1.0, 0 },
	{ "start.tutorial", LF_N("Tutorial"), 0.0, 0 },
	/* M7 parity (U7.3) */
	{ "ui.illegal-rest-warning", LF_N("Illegal rest warning"), 0.0, 0 },
	{ "ui.dungeon-exit-wagon-prompt", LF_N("Wagon at dungeon exits"), 0.0, 0 },
	/* post-M7: the large HUD's placement (the video page is full) */
	{ "ui.large-hud-docked", LF_N("Dock large HUD"), 0.0, 0 },
	{ "ui.large-hud-undocked-scale", LF_N("Undocked HUD size"), 0.05, OPT_PERCENT },
	{ "ui.large-hud-undocked-alignment", LF_N("Undocked HUD place"), 0.0, 0 },
	{ "ui.large-hud-undocked-offset-weapon", LF_N("Weapon above HUD"), 0.0, 0 },
	{ NULL, NULL, 0.0, 0 }
};

static const OptRow enhancement_rows[] = {
	{ "enhancements.dungeon-ambient-light-scale", LF_N("Dungeon light"), 0.1, OPT_PERCENT },
	{ "enhancements.night-ambient-light-scale", LF_N("Night light"), 0.1, OPT_PERCENT },
	{ "enhancements.player-torch-light-scale", LF_N("Torch light"), 0.1, OPT_PERCENT },
	{ "enhancements.player-torch-from-items", LF_N("Torch needs an item"), 0.0, 0 },
	{ "enhancements.loiter-limit-hours", LF_N("Loiter limit (hours)"), 1.0, 0 },
	{ "enhancements.enemy-infighting", LF_N("Enemy infighting"), 0.0, 0 },
	{ "enhancements.enhanced-combat-ai", LF_N("Enhanced combat AI"), 0.0, 0 },
	/* M7 parity (U7.3) */
	{ "enhancements.near-death-warning", LF_N("Near-death warning"), 0.0, 0 },
	/* M7 acceptance */
	{ "enhancements.bow-left-hand-with-switching", LF_N("Bow in left hand"), 0.0, 0 },
	/* post-M7: Daggerfall Unity's dungeon options */
	{ "video.dungeon-textures", LF_N("Dungeon textures"), 0.0, 0 },
	{ "enhancements.smaller-dungeons", LF_N("Smaller dungeons"), 0.0, 0 },
	{ "enhancements.alternate-random-enemy-selection", LF_N("Varied random enemies"), 0.0, 0 },
	/* M9 (U9.1): the loose-file packs (the Overhauls button orders them) */
	{ "replacements.enabled", LF_N("Replacement packs"), 0.0, OPT_RESTART },
	{ NULL, NULL, 0.0, 0 }
};

/* M8 (U8.8): colour and brightness, and the exploration aids */
static const OptRow look_rows[] = {
	{ "colour.preset", LF_N("Colour preset"), 0.0, 0 },
	{ "colour.exposure", LF_N("Brightness"), 0.1, 0 },
	{ "colour.gamma", LF_N("Gamma"), 0.05, 0 },
	{ "colour.contrast", LF_N("Contrast"), 0.05, OPT_PERCENT },
	{ "colour.saturation", LF_N("Colour strength"), 0.05, OPT_PERCENT },
	{ "colour.warmth", LF_N("Warmth"), 0.05, 0 },
	{ "colour.dungeon-ambient-floor", LF_N("Dungeon light floor"), 0.05, OPT_PERCENT },
	{ "colour.night-ambient-floor", LF_N("Night light floor"), 0.05, OPT_PERCENT },
	{ "explore.way-out-compass", LF_N("Way-out compass"), 0.0, 0 },
	{ "explore.sense-pulse", LF_N("Dungeon sense"), 0.0, 0 },
	{ "explore.sense-cooldown", LF_N("Sense cooldown (s)"), 5.0, 0 },
	{ "explore.lever-echo", LF_N("Lever echo"), 0.0, 0 },
	/* M14 (U14.5): the first-person effects and widgets */
	{ "video.weapon-glow", LF_N("Weapon glow"), 0.0, 0 },
	{ "video.blood-decals", LF_N("Blood decals"), 0.0, 0 },
	{ "video.handheld-torch", LF_N("Handheld torch"), 0.0, 0 },
	{ "ui.shield-widget", LF_N("Shield in view"), 0.0, 0 },
	{ "ui.weapon-widget", LF_N("Weapon condition"), 0.0, 0 },
	/* M14 (U14.8): accessibility and the retro view (the page scrolls) */
	{ "a11y.reduced-motion", LF_N("Reduced motion"), 0.0, 0 },
	{ "a11y.flash-intensity", LF_N("Flash strength"), 0.1, OPT_PERCENT },
	{ "a11y.colour-blind", LF_N("Colour-blind filter"), 0.0, 0 },
	{ "a11y.colour-blind-mode", LF_N("Colour-blind mode"), 0.0, 0 },
	{ "a11y.high-contrast", LF_N("High contrast"), 0.0, 0 },
	{ "video.palettize", LF_N("256 colours"), 0.0, 0 },
	{ "video.dither", LF_N("Dither"), 0.0, 0 },
	{ "video.aspect-correct", LF_N("4:3 view"), 0.0, 0 },
	/* M14 integration: lighting (U14.1), the sky (U14.2), the world look
	 * (U14.3) and the Morrowind layer (U14.4); the graphics preset sets
	 * the lighting, sky and world rows together */
	{ "video.shadows", LF_N("Shadows"), 0.0, 0 },
	{ "video.volumetric-air", LF_N("Light in the air"), 0.0, 0 },
	{ "video.clustered-lights", LF_N("Clustered lights"), 0.0, 0 },
	{ "video.interior-lighting", LF_N("Interior lighting"), 0.0, 0 },
	{ "video.lut-time-of-day", LF_N("Time-of-day colours"), 0.0, 0 },
	{ "video.sky-bodies", LF_N("Sun, moons and stars"), 0.0, 0 },
	{ "video.sky-procedural", LF_N("Procedural sky"), 0.0, 0 },
	{ "video.sky-clouds", LF_N("Clouds"), 0.0, 0 },
	{ "video.sky-cloud-shadows", LF_N("Cloud shadows"), 0.0, 0 },
	{ "video.sky-time-lapse", LF_N("Sky time-lapse"), 0.0, 0 },
	{ "video.water", LF_N("Water"), 0.0, 0 },
	{ "video.windows", LF_N("Windows"), 0.0, 0 },
	{ "video.heat-haze", LF_N("Heat haze"), 0.0, 0 },
	{ "video.horizon-ring", LF_N("Distant land"), 0.0, 0 },
	{ "video.grass", LF_N("Grass"), 0.0, 0 },
	{ "video.trees", LF_N("Trees"), 0.0, 0 },
	{ "morrowind.bodies", LF_N("Morrowind bodies"), 0.0, 0 },
	{ "morrowind.first-person", LF_N("Morrowind arms"), 0.0, 0 },
	{ "morrowind.npc-bodies", LF_N("Morrowind townspeople"), 0.0, 0 },
	{ NULL, NULL, 0.0, 0 }
};

/* the rows of a page; NULL for the keys page */
static const OptRow *
page_rows(gint page)
{
	switch (page) {
	case OPT_PAGE_VIDEO:
		return video_rows;
	case OPT_PAGE_AUDIO:
		return audio_rows;
	case OPT_PAGE_CONTROLS:
		return controls_rows;
	case OPT_PAGE_GAMEPLAY:
		return gameplay_rows;
	case OPT_PAGE_ENHANCEMENTS:
		return enhancement_rows;
	case OPT_PAGE_LOOK:
		return look_rows;
	default:
		return NULL;
	}
}

/* the number of rows of a page's table */
static gint
row_count(const OptRow *rows)
{
	gint count;

	count = 0;
	while (rows != NULL && rows[count].key != NULL)
		count++;
	return count;
}

/* common window sizes for the resolution row */
static const gint resolutions[][2] = {
	{ 640, 400 }, { 800, 500 }, { 960, 600 }, { 1024, 640 }, { 1280, 720 },
	{ 1280, 800 }, { 1366, 768 }, { 1600, 900 }, { 1920, 1080 }, { 2560, 1440 },
	{ 3840, 2160 }
};

/* the window's view state (w->options_state) */
typedef struct {
	gint        page;
	guint       scroll;           /* keys page: first action shown */
	gchar     **actions;          /* keys page: the bound actions, sorted */
	gchar      *capture;          /* the action waiting for a key, or NULL */
	gchar      *status;
	GHashTable *edited_keys;      /* dotted keys changed here (set) */
	GHashTable *edited_actions;   /* actions rebound here (set) */
	guint       capture_hook;     /* LF_HOOK_INPUT_ACTION consumer while capturing */
	GWeakRef    capture_hooks;
} OptState;

static void
opt_state_free(gpointer data)
{
	g_autoptr(LfHookBus) hooks = NULL;
	OptState *st;

	st = (OptState *)data;
	hooks = (LfHookBus *)g_weak_ref_get(&st->capture_hooks);
	if (hooks != NULL && st->capture_hook != 0)
		lf_hook_bus_disconnect(hooks, st->capture_hook);
	g_weak_ref_clear(&st->capture_hooks);
	g_strfreev(st->actions);
	g_free(st->capture);
	g_free(st->status);
	g_hash_table_unref(st->edited_keys);
	g_hash_table_unref(st->edited_actions);
	g_free(st);
}

static OptState *
opt_state(LfUiWindows *w)
{
	OptState *st;

	if (w->options_state != NULL)
		return (OptState *)w->options_state;
	st = g_new0(OptState, 1);
	st->page = OPT_PAGE_VIDEO;
	st->edited_keys = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	st->edited_actions = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	g_weak_ref_init(&st->capture_hooks, NULL);
	lf_ui_win_set_state(&w->options_state, &w->options_state_free, st, opt_state_free);
	return st;
}

static void
set_status(
	OptState    *st,
	const gchar *status
){
	g_free(st->status);
	st->status = g_strdup(status);
}

/* ------------------------------------------------------------------ */
/* option values                                                      */
/* ------------------------------------------------------------------ */

/* "video.width" -> the LfConfig property "video-width" */
static gchar *
key_to_property(const gchar *key)
{
	gchar *property;
	gchar *dot;

	property = g_strdup(key);
	dot = strchr(property, '.');
	if (dot != NULL)
		*dot = '-';
	return property;
}

static GParamSpec *
key_pspec(
	LfConfig    *config,
	const gchar *key
){
	g_autofree gchar *property = NULL;

	property = key_to_property(key);
	return g_object_class_find_property(G_OBJECT_GET_CLASS(config), property);
}

/* the existing SoundFont choices: auto first, then every found file */
static GPtrArray *
soundfont_choices(LfConfig *config)
{
	const gchar * const *candidates;
	g_autofree gchar *current = NULL;
	GPtrArray *choices;
	guint i;

	choices = g_ptr_array_new_with_free_func(g_free);
	g_ptr_array_add(choices, NULL);
	candidates = lf_music_player_get_soundfont_candidates();
	for (i = 0; candidates != NULL && candidates[i] != NULL; i++)
		if (g_file_test(candidates[i], G_FILE_TEST_IS_REGULAR))
			g_ptr_array_add(choices, g_strdup(candidates[i]));
	g_object_get(config, "audio-soundfont", &current, NULL);
	if (current != NULL) {
		gboolean listed;

		listed = FALSE;
		for (i = 1; i < choices->len; i++)
			if (g_strcmp0((const gchar *)g_ptr_array_index(choices, i), current) == 0)
				listed = TRUE;
		if (!listed)
			g_ptr_array_add(choices, g_strdup(current));
	}
	return choices;
}

/* the value of a row as the window shows it */
static gchar *
row_value_text(
	LfConfig     *config,
	const OptRow *row
){
	GValue value = G_VALUE_INIT;
	GParamSpec *pspec;
	gchar *text;

	if ((row->flags & OPT_RESOLUTION) != 0) {
		gint width;
		gint height;

		g_object_get(config, "video-width", &width, "video-height", &height, NULL);
		return g_strdup_printf("%dx%d", width, height);
	}
	if ((row->flags & OPT_PRESET) != 0)
		return g_strdup(lf_graphics_preset_get_label(lf_graphics_preset_detect(config)));
	if ((row->flags & OPT_MODERN_UI) != 0)
		return g_strdup(lf_config_is_modern_ui(config) ? LF_N("On") : LF_N("Off"));
	if ((row->flags & OPT_USE_PAD) != 0) {
		g_autofree gchar *profile = NULL;

		profile = lf_controller_get_profile(config);
		return g_strdup(profile != NULL ? profile : LF_N("Set up"));
	}
	pspec = key_pspec(config, row->key);
	if (pspec == NULL)
		return g_strdup("?");

	g_value_init(&value, pspec->value_type);
	g_object_get_property(G_OBJECT(config), pspec->name, &value);
	if (G_VALUE_HOLDS_BOOLEAN(&value)) {
		text = g_strdup(g_value_get_boolean(&value) ? LF_N("On") : LF_N("Off"));
	} else if (G_VALUE_HOLDS_INT(&value)) {
		text = g_strdup_printf("%d", g_value_get_int(&value));
	} else if (G_VALUE_HOLDS_DOUBLE(&value)) {
		if ((row->flags & OPT_PERCENT) != 0)
			text = g_strdup_printf("%d%%", (gint)floor(g_value_get_double(&value) * 100.0 + 0.5));
		else
			text = g_strdup_printf("%.2f", g_value_get_double(&value));
	} else if (G_VALUE_HOLDS_ENUM(&value)) {
		const gchar *nick;

		nick = lf_enum_to_nick(pspec->value_type, g_value_get_enum(&value));
		text = g_strdup(nick != NULL ? nick : "?");
	} else if (G_VALUE_HOLDS_STRING(&value)) {
		const gchar *string;

		string = g_value_get_string(&value);
		if (string == NULL)
			text = g_strdup(LF_N("Auto"));
		else
			text = g_path_get_basename(string);
	} else {
		text = g_strdup("?");
	}
	g_value_unset(&value);
	return text;
}

/* steps the resolution through the presets; TRUE when it changed */
static gboolean
step_resolution(
	LfConfig *config,
	gint      direction
){
	gint width;
	gint height;
	gint area;
	gint pick;
	gint i;
	gint count;

	g_object_get(config, "video-width", &width, "video-height", &height, NULL);
	count = (gint)G_N_ELEMENTS(resolutions);
	area = width * height;
	pick = -1;
	for (i = 0; i < count; i++) {
		if (resolutions[i][0] == width && resolutions[i][1] == height) {
			pick = i + direction;
			break;
		}
	}
	/* a size between presets steps to the nearest one that way */
	if (i == count) {
		if (direction > 0) {
			for (i = 0; i < count && pick < 0; i++)
				if (resolutions[i][0] * resolutions[i][1] > area)
					pick = i;
		} else {
			for (i = count - 1; i >= 0 && pick < 0; i--)
				if (resolutions[i][0] * resolutions[i][1] < area)
					pick = i;
		}
	}
	if (pick < 0 || pick >= count)
		return FALSE;
	g_object_set(config, "video-width", resolutions[pick][0],
	             "video-height", resolutions[pick][1], NULL);
	return TRUE;
}

/* the next or previous SoundFont choice (wrapping) */
static gboolean
step_soundfont(
	LfConfig *config,
	gint      direction
){
	g_autoptr(GPtrArray) choices = NULL;
	g_autofree gchar *current = NULL;
	guint index;
	guint i;

	choices = soundfont_choices(config);
	g_object_get(config, "audio-soundfont", &current, NULL);
	index = 0;
	for (i = 0; i < choices->len; i++)
		if (g_strcmp0((const gchar *)g_ptr_array_index(choices, i), current) == 0)
			index = i;
	if (choices->len < 2)
		return FALSE;
	index = (index + choices->len + (guint)(direction > 0 ? 1 : choices->len - 1)) % choices->len;
	g_object_set(config, "audio-soundfont", (const gchar *)g_ptr_array_index(choices, index), NULL);
	return TRUE;
}

/* auto, then every controller family (wrapping) */
static gboolean
step_pad_family(
	LfConfig *config,
	gint      direction
){
	g_autofree gchar *current = NULL;
	LfControllerFamily family;
	gint index;
	gint count;

	/* index 0 is "auto"; 1 .. count the families after "unknown" */
	count = (gint)LF_CONTROLLER_FAMILY_STEAM_FRAME;
	g_object_get(config, "controller-family", &current, NULL);
	index = 0;
	if (current != NULL && lf_controller_family_from_nick(current, &family) &&
	    family != LF_CONTROLLER_FAMILY_UNKNOWN)
		index = (gint)family;
	index = (index + direction + count + 1) % (count + 1);
	g_object_set(config, "controller-family",
	             index == 0 ? "auto" : lf_controller_family_get_nick((LfControllerFamily)index), NULL);
	return TRUE;
}

/*
 * step_row:
 * One click on a row: booleans toggle, numbers move by the row's step
 * (snapped to it and clamped to the property's range), enums cycle
 * through their values.  Returns TRUE when the value changed.
 */
static gboolean
step_row(
	LfConfig     *config,
	const OptRow *row,
	gint          direction
){
	GValue value = G_VALUE_INIT;
	GParamSpec *pspec;
	gboolean changed;

	if ((row->flags & OPT_RESOLUTION) != 0)
		return step_resolution(config, direction);
	if ((row->flags & OPT_SOUNDFONT) != 0)
		return step_soundfont(config, direction);
	if ((row->flags & OPT_PAD_FAMILY) != 0)
		return step_pad_family(config, direction);
	/* the modern UI: on sets the whole preset, off puts it back to classic */
	if ((row->flags & OPT_MODERN_UI) != 0) {
		if (lf_config_is_modern_ui(config)) {
			lf_config_clear_modern_ui(config);
			return TRUE;
		}
		return lf_config_apply_modern_ui(config, NULL);
	}
	if ((row->flags & OPT_PRESET) != 0) {
		gint preset;

		/* custom steps to low or ultra; the others to their neighbour */
		preset = (gint)lf_graphics_preset_detect(config) + direction;
		if (preset < (gint)LF_GRAPHICS_PRESET_LOW)
			preset = LF_GRAPHICS_PRESET_ULTRA;
		if (preset > (gint)LF_GRAPHICS_PRESET_ULTRA)
			preset = LF_GRAPHICS_PRESET_LOW;
		return lf_graphics_preset_apply(config, (LfGraphicsPreset)preset);
	}
	pspec = key_pspec(config, row->key);
	if (pspec == NULL)
		return FALSE;

	changed = FALSE;
	g_value_init(&value, pspec->value_type);
	g_object_get_property(G_OBJECT(config), pspec->name, &value);
	if (G_VALUE_HOLDS_BOOLEAN(&value)) {
		g_value_set_boolean(&value, !g_value_get_boolean(&value));
		changed = TRUE;
	} else if (G_VALUE_HOLDS_INT(&value)) {
		GParamSpecInt *spec;
		gint old;
		gint now;

		spec = G_PARAM_SPEC_INT(pspec);
		old = g_value_get_int(&value);
		now = CLAMP(old + direction * (gint)MAX(row->step, 1.0), spec->minimum, spec->maximum);
		g_value_set_int(&value, now);
		changed = now != old;
	} else if (G_VALUE_HOLDS_DOUBLE(&value)) {
		GParamSpecDouble *spec;
		gdouble old;
		gdouble now;
		gdouble step;

		spec = G_PARAM_SPEC_DOUBLE(pspec);
		step = row->step > 0.0 ? row->step : 1.0;
		old = g_value_get_double(&value);
		now = (floor(old / step + 0.5) + (gdouble)direction) * step;
		now = CLAMP(now, spec->minimum, spec->maximum);
		g_value_set_double(&value, now);
		changed = fabs(now - old) > 1e-9;
	} else if (G_VALUE_HOLDS_ENUM(&value)) {
		GEnumClass *klass;
		guint index;
		guint i;

		klass = G_PARAM_SPEC_ENUM(pspec)->enum_class;
		index = 0;
		for (i = 0; i < klass->n_values; i++)
			if (klass->values[i].value == g_value_get_enum(&value))
				index = i;
		if (klass->n_values > 1) {
			index = (index + klass->n_values + (direction > 0 ? 1u : klass->n_values - 1u)) %
			        klass->n_values;
			g_value_set_enum(&value, klass->values[index].value);
			changed = TRUE;
		}
	}
	if (changed)
		g_object_set_property(G_OBJECT(config), pspec->name, &value);
	g_value_unset(&value);
	return changed;
}

/* ------------------------------------------------------------------ */
/* saving                                                             */
/* ------------------------------------------------------------------ */

/* copies one option from @from to @to (both LfConfig) */
static void
copy_option(
	LfConfig    *from,
	LfConfig    *to,
	const gchar *key
){
	GValue value = G_VALUE_INIT;
	GParamSpec *pspec;

	pspec = key_pspec(from, key);
	if (pspec == NULL)
		return;
	g_value_init(&value, pspec->value_type);
	g_object_get_property(G_OBJECT(from), pspec->name, &value);
	g_object_set_property(G_OBJECT(to), pspec->name, &value);
	g_value_unset(&value);
}

/*
 * save_user_config:
 * The user file (or the configuration found otherwise, or defaults)
 * with the window's edits applied, written atomically.
 */
static gboolean
save_user_config(
	OptState  *st,
	LfConfig  *config,
	GError   **error
){
	g_autoptr(LfConfig) base = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *found = NULL;
	GHashTableIter iter;
	gpointer key;

	path = lf_config_get_user_yaml_path();
	base = lf_config_new();
	found = g_file_test(path, G_FILE_TEST_EXISTS) ? g_strdup(path) : lf_config_find_yaml(NULL);
	if (found != NULL && !lf_config_load_yaml_file(base, found, error)) {
		g_prefix_error(error, "%s is not saved over: ", found);
		return FALSE;
	}

	g_hash_table_iter_init(&iter, st->edited_keys);
	while (g_hash_table_iter_next(&iter, &key, NULL))
		copy_option(config, base, (const gchar *)key);
	g_hash_table_iter_init(&iter, st->edited_actions);
	while (g_hash_table_iter_next(&iter, &key, NULL))
		lf_config_set_binding(base, (const gchar *)key,
		                      lf_config_get_binding(config, (const gchar *)key));
	return lf_config_save_yaml_file(base, path, error);
}

/* records an edit and saves; the status says how it went */
static void
commit(
	OptState    *st,
	LfConfig    *config,
	const gchar *note
){
	g_autoptr(GError) error = NULL;

	if (!save_user_config(st, config, &error)) {
		g_autofree gchar *line = NULL;

		g_warning("options: %s", error->message);
		line = g_strdup_printf(LF_TR("Not saved: %s"), error->message);
		set_status(st, line);
		return;
	}
	set_status(st, note != NULL ? note : LF_N("Saved."));
}

/* ------------------------------------------------------------------ */
/* key capture (keys page)                                            */
/* ------------------------------------------------------------------ */

/* raylib key codes of the names lf_input_parse_key() knows */
typedef struct {
	gint         code;
	const gchar *name;
} KeyCode;

static const KeyCode key_codes[] = {
	{ GRL_KEY_SPACE, LF_N("Space") }, { GRL_KEY_ESCAPE, LF_N("Escape") }, { GRL_KEY_ENTER, LF_N("Enter") },
	{ GRL_KEY_TAB, LF_N("Tab") }, { GRL_KEY_BACKSPACE, LF_N("Backspace") }, { GRL_KEY_INSERT, LF_N("Insert") },
	{ GRL_KEY_DELETE, LF_N("Delete") }, { GRL_KEY_RIGHT, LF_N("Right") }, { GRL_KEY_LEFT, LF_N("Left") },
	{ GRL_KEY_DOWN, LF_N("Down") }, { GRL_KEY_UP, LF_N("Up") }, { GRL_KEY_PAGE_UP, "PageUp" },
	{ GRL_KEY_PAGE_DOWN, "PageDown" }, { GRL_KEY_HOME, LF_N("Home") }, { GRL_KEY_END, LF_N("End") },
	{ GRL_KEY_CAPS_LOCK, "CapsLock" }, { GRL_KEY_PAUSE, LF_N("Pause") },
	{ GRL_KEY_LEFT_SHIFT, "LeftShift" }, { GRL_KEY_RIGHT_SHIFT, "RightShift" },
	{ GRL_KEY_LEFT_CONTROL, "LeftControl" }, { GRL_KEY_RIGHT_CONTROL, "RightControl" },
	{ GRL_KEY_LEFT_ALT, "LeftAlt" }, { GRL_KEY_RIGHT_ALT, "RightAlt" },
	{ GRL_KEY_APOSTROPHE, LF_N("Apostrophe") }, { GRL_KEY_COMMA, LF_N("Comma") },
	{ GRL_KEY_MINUS, LF_N("Minus") }, { GRL_KEY_PERIOD, LF_N("Period") }, { GRL_KEY_SLASH, LF_N("Slash") },
	{ GRL_KEY_SEMICOLON, LF_N("Semicolon") }, { GRL_KEY_EQUAL, LF_N("Equal") },
	{ GRL_KEY_LEFT_BRACKET, "LeftBracket" }, { GRL_KEY_BACKSLASH, LF_N("Backslash") },
	{ GRL_KEY_RIGHT_BRACKET, "RightBracket" }, { GRL_KEY_GRAVE, LF_N("Grave") },
	{ GRL_KEY_KP_ENTER, LF_N("KPEnter") }, { GRL_KEY_KP_ADD, LF_N("KPAdd") },
	{ GRL_KEY_KP_SUBTRACT, LF_N("KPSubtract") }
};

/* typed punctuation -> key names */
static const KeyCode typed_keys[] = {
	{ ' ', LF_N("Space") }, { '\'', LF_N("Apostrophe") }, { ',', LF_N("Comma") }, { '-', LF_N("Minus") },
	{ '.', LF_N("Period") }, { '/', LF_N("Slash") }, { ';', LF_N("Semicolon") }, { '=', LF_N("Equal") },
	{ '[', "LeftBracket" }, { '\\', LF_N("Backslash") }, { ']', "RightBracket" }, { '`', LF_N("Grave") }
};

/* the configuration name of a raylib key code, or NULL */
static gchar *
code_to_name(gint code)
{
	guint i;

	if (code >= GRL_KEY_A && code <= GRL_KEY_Z)
		return g_strdup_printf("%c", (gchar)code);
	if (code >= GRL_KEY_ZERO && code <= GRL_KEY_NINE)
		return g_strdup_printf("%c", (gchar)code);
	if (code >= GRL_KEY_F1 && code <= GRL_KEY_F12)
		return g_strdup_printf("F%d", code - GRL_KEY_F1 + 1);
	if (code >= GRL_KEY_KP_0 && code <= GRL_KEY_KP_9)
		return g_strdup_printf("KP%d", code - GRL_KEY_KP_0);
	for (i = 0; i < G_N_ELEMENTS(key_codes); i++)
		if (key_codes[i].code == code)
			return g_strdup(key_codes[i].name);
	return NULL;
}

/* the key name of an OnKeyDown "key" (typed text or a key name), or NULL */
static gchar *
typed_to_name(const gchar *text)
{
	LfInputDevice device;
	gint code;
	guint i;

	if (text == NULL || text[0] == '\0')
		return NULL;
	if (text[1] == '\0') {
		if (g_ascii_isalnum(text[0]))
			return g_strdup_printf("%c", g_ascii_toupper(text[0]));
		for (i = 0; i < G_N_ELEMENTS(typed_keys); i++)
			if (typed_keys[i].code == text[0])
				return g_strdup(typed_keys[i].name);
		return NULL;
	}
	if (lf_input_parse_key(text, &device, &code) && device == LF_INPUT_DEVICE_KEY) {
		g_autofree gchar *canonical = NULL;

		/* "escape" and "Escape" are one key: name it canonically */
		canonical = code_to_name(code);
		return canonical != NULL ? g_steal_pointer(&canonical) : g_strdup(text);
	}
	return NULL;
}

/* LF_HOOK_INPUT_ACTION while capturing: the game does not see the key */
static gboolean
consume_press(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)user_data;
	return lf_hook_event_get_boolean(event, "pressed", FALSE);
}

static void
end_capture(OptState *st)
{
	g_autoptr(LfHookBus) hooks = NULL;

	g_clear_pointer(&st->capture, g_free);
	hooks = (LfHookBus *)g_weak_ref_get(&st->capture_hooks);
	if (hooks != NULL && st->capture_hook != 0)
		lf_hook_bus_disconnect(hooks, st->capture_hook);
	st->capture_hook = 0;
	g_weak_ref_set(&st->capture_hooks, NULL);
}

static void
begin_capture(
	LfUiWindows *w,
	OptState    *st,
	const gchar *action
){
	g_autoptr(LfSession) session = NULL;
	g_autofree gchar *line = NULL;
	LfHookBus *hooks;

	end_capture(st);
	st->capture = g_strdup(action);
	line = g_strdup_printf(LF_TR("Press a key for %s (Escape cancels, Backspace unbinds)."), action);
	set_status(st, line);
	session = lf_ui_windows_get_session(w);
	hooks = session != NULL ? lf_session_get_hooks(session) : NULL;
	if (hooks != NULL) {
		g_weak_ref_set(&st->capture_hooks, hooks);
		st->capture_hook = lf_hook_bus_connect(hooks, LF_HOOK_INPUT_ACTION, consume_press,
		                                       NULL, NULL, LF_HOOK_PRIORITY_EARLY - 100);
	}
}

/* the actions other than @action that @key is bound to, comma separated */
static gchar *
conflicts(
	LfConfig    *config,
	const gchar *action,
	const gchar *key
){
	g_auto(GStrv) actions = NULL;
	GString *out;
	guint i;

	out = g_string_new(NULL);
	actions = lf_config_list_actions(config);
	for (i = 0; actions[i] != NULL; i++) {
		const gchar * const *keys;
		guint k;

		if (strcmp(actions[i], action) == 0)
			continue;
		keys = lf_config_get_binding(config, actions[i]);
		for (k = 0; keys != NULL && keys[k] != NULL; k++) {
			if (g_ascii_strcasecmp(keys[k], key) == 0) {
				if (out->len > 0)
					g_string_append(out, ", ");
				g_string_append(out, actions[i]);
				break;
			}
		}
	}
	if (out->len == 0) {
		g_string_free(out, TRUE);
		return NULL;
	}
	return g_string_free(out, FALSE);
}

/*
 * capture_key:
 * The key the waiting action gets: it replaces the action's first
 * binding (secondary bindings stay, without duplicates).  Escape
 * cancels, Backspace unbinds the action.  Returns TRUE when a capture
 * was waiting.
 */
static gboolean
capture_key(
	LfUiWindows *w,
	const gchar *name
){
	g_autoptr(LfSession) session = NULL;
	g_autofree gchar *action = NULL;
	g_autofree gchar *also = NULL;
	g_autofree gchar *note = NULL;
	OptState *st;
	LfConfig *config;
	GPtrArray *keys;
	const gchar * const *old;
	guint i;

	st = opt_state(w);
	if (st->capture == NULL || name == NULL)
		return FALSE;
	action = g_strdup(st->capture);
	end_capture(st);
	session = lf_ui_windows_get_session(w);
	if (session == NULL)
		return TRUE;
	config = lf_session_get_config(session);

	if (strcmp(name, "Escape") == 0) {
		set_status(st, LF_N("Cancelled."));
		return TRUE;
	}
	if (strcmp(name, "Backspace") == 0) {
		static const gchar *const none[] = { NULL };

		/* an empty list, not NULL: the action stays listed (and saved
		 * as "[]", which overrides a default binding) */
		lf_config_set_binding(config, action, none);
		g_hash_table_add(st->edited_actions, g_strdup(action));
		note = g_strdup_printf(LF_TR("%s is unbound; saved."), action);
		commit(st, config, note);
		return TRUE;
	}

	keys = g_ptr_array_new();
	g_ptr_array_add(keys, (gpointer)name);
	old = lf_config_get_binding(config, action);
	for (i = 1; old != NULL && old[0] != NULL && old[i] != NULL; i++)
		if (g_ascii_strcasecmp(old[i], name) != 0)
			g_ptr_array_add(keys, (gpointer)old[i]);
	g_ptr_array_add(keys, NULL);
	lf_config_set_binding(config, action, (const gchar * const *)keys->pdata);
	g_ptr_array_free(keys, TRUE);
	g_hash_table_add(st->edited_actions, g_strdup(action));

	also = conflicts(config, action, name);
	if (also != NULL)
		note = g_strdup_printf(LF_TR("%s: %s (also %s); saved."), action, name, also);
	else
		note = g_strdup_printf(LF_TR("%s: %s; saved."), action, name);
	commit(st, config, note);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* refresh                                                            */
/* ------------------------------------------------------------------ */

static void
refresh(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;
	LfConfig *config;
	const OptRow *rows;
	OptState *st;
	LfUiFrame *mark;
	gboolean restart;
	guint count;
	guint i;

	st = opt_state(w);
	session = lf_ui_windows_get_session(w);
	config = session != NULL ? lf_session_get_config(session) : NULL;

	/* the tab marker under the current page */
	mark = lf_ui_win_get(w, "OptionsWindowTabMark", LF_TYPE_UI_TEXTURE);
	if (mark != NULL)
		lf_ui_win_place(mark, OPT_TAB_X + OPT_TAB_STEP * (gfloat)st->page,
		                OPT_TAB_Y + OPT_TAB_H, OPT_TAB_W, 1.0f);

	rows = page_rows(st->page);
	restart = FALSE;
	g_strfreev(st->actions);
	st->actions = NULL;
	if (rows == NULL && config != NULL)
		st->actions = lf_config_list_actions(config);
	count = 0;
	if (rows != NULL)
		count = (guint)row_count(rows);
	else if (st->actions != NULL)
		count = g_strv_length(st->actions);
	/* a page longer than the window scrolls (the keys page, and option
	 * pages past OPT_ROWS rows such as the controls) */
	if (count <= OPT_ROWS)
		st->scroll = 0;
	else if (st->scroll > count - OPT_ROWS)
		st->scroll = count - OPT_ROWS;

	for (i = 0; i < OPT_ROWS; i++) {
		g_autofree gchar *row_name = NULL;
		g_autofree gchar *value_name = NULL;
		g_autofree gchar *less_name = NULL;
		g_autofree gchar *more_name = NULL;
		g_autofree gchar *label = NULL;
		g_autofree gchar *value = NULL;
		LfUiFrame *row;
		guint index;
		gboolean shown;
		gboolean arrows;

		row_name = g_strdup_printf("OptionsWindowRow%u", i);
		value_name = g_strdup_printf("OptionsWindowRow%uValue", i);
		less_name = g_strdup_printf("OptionsWindowRow%uLess", i);
		more_name = g_strdup_printf("OptionsWindowRow%uMore", i);
		index = st->scroll + i;
		shown = index < count && config != NULL;
		arrows = shown && rows != NULL;

		if (shown && rows != NULL) {
			restart |= (rows[index].flags & OPT_RESTART) != 0;
			/* G7: the label is translated by itself, so the restart star does not hide it
			 * from the table */
			label = g_strdup_printf("%s%s", lf_tr(rows[index].label),
			                        (rows[index].flags & OPT_RESTART) != 0 ? " *" : "");
			value = row_value_text(config, &rows[index]);
		} else if (shown) {
			const gchar * const *keys;

			label = g_strdup(st->actions[index]);
			keys = lf_config_get_binding(config, st->actions[index]);
			if (g_strcmp0(st->capture, st->actions[index]) == 0)
				value = g_strdup("...");
			else if (keys == NULL || keys[0] == NULL)
				value = g_strdup("-");
			else {
				/* M21 (U21.1): a gamepad key reads as the connected family's glyph while a pad is connected */
				g_autoptr(GString) text = g_string_new(NULL);
				guint k;

				for (k = 0; keys[k] != NULL; k++) {
					g_autofree gchar *shown = NULL;

					shown = lf_controller_ui_key_text(w->ui, keys[k]);
					g_string_append_printf(text, "%s%s", k > 0 ? ", " : "", shown);
				}
				value = g_strdup(text->str);
			}
		}

		row = lf_ui_win_get(w, row_name, LF_TYPE_UI_BUTTON);
		if (row != NULL) {
			lf_ui_button_set_text(LF_UI_BUTTON(row), label != NULL ? label : "");
			/* only key rows take the keyboard (rebinding) */
			lf_ui_frame_set_keyboard_enabled(row, shown && rows == NULL);
		}
		lf_ui_win_set_shown(w, row_name, shown);
		lf_ui_win_set_text(w, value_name, value);
		lf_ui_win_set_shown(w, value_name, shown);
		lf_ui_win_set_shown(w, less_name, arrows);
		lf_ui_win_set_shown(w, more_name, arrows);
	}
	lf_ui_win_set_shown(w, "OptionsWindowScrollUp", st->scroll > 0);
	lf_ui_win_set_shown(w, "OptionsWindowScrollDown", st->scroll + OPT_ROWS < count);
	lf_ui_win_set_text(w, "OptionsWindowStatus", st->status);
	lf_ui_win_set_text(w, "OptionsWindowNote",
	                   restart ? LF_N("* takes effect on the next start") :
	                   rows == NULL ? LF_N("Click an action, then press its new key.") : NULL);
}

/* ------------------------------------------------------------------ */
/* actions                                                            */
/* ------------------------------------------------------------------ */

/*
 * use_controller:
 * The "Use controller" row (M21, U21.1): the one-click setup for the
 * connected pad (or for `controller.family` when it names one and no pad
 * is connected), saved to the user's file; with @undo the pad's bindings
 * go back to the engine's.  The status line says how it went.
 */
static void
use_controller(
	LfUiWindows *w,
	OptState    *st,
	LfConfig    *config,
	gboolean     undo
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *line = NULL;
	g_autofree gchar *nick = NULL;
	LfController *controller;
	LfControllerFamily family;
	gboolean ok;

	if (undo) {
		if (lf_controller_clear_preset(config, TRUE, &error))
			set_status(st, LF_N("Controller bindings reset; keyboard keys untouched."));
		else
			set_status(st, error->message);
		return;
	}
	controller = lf_controller_get_for_ui(w->ui);
	family = controller != NULL && lf_controller_is_connected(controller)
	             ? lf_controller_get_family(controller) : LF_CONTROLLER_FAMILY_UNKNOWN;
	/* no pad: a type chosen below still sets its layout up */
	if (family == LF_CONTROLLER_FAMILY_UNKNOWN) {
		g_object_get(config, "controller-family", &nick, NULL);
		if (nick == NULL || !lf_controller_family_from_nick(nick, &family) ||
		    family == LF_CONTROLLER_FAMILY_UNKNOWN) {
			set_status(st, LF_N("No controller found: plug one in, or pick its type below."));
			return;
		}
	}
	ok = lf_controller_apply_preset(config, family, TRUE, &error);
	if (ok)
		line = g_strdup_printf(LF_TR("%s set up and saved."), lf_controller_family_get_display_name(family));
	else
		line = g_strdup_printf(LF_TR("Set up, but not saved: %s"), error->message);
	set_status(st, line);
}

static void
options_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	g_autoptr(LfSession) session = NULL;
	LfConfig *config;
	const OptRow *rows;
	OptState *st;
	gint kind;
	gint index;

	(void)args;
	st = opt_state(w);
	session = lf_ui_windows_get_session(w);
	config = session != NULL ? lf_session_get_config(session) : NULL;
	kind = id / 100 * 100;
	index = id % 100;
	rows = page_rows(st->page);

	/* a click anywhere ends a capture that is waiting */
	if (st->capture != NULL && kind != OPT_ID_ROW) {
		end_capture(st);
		set_status(st, LF_N("Cancelled."));
	}

	switch (kind) {
	case OPT_ID_TAB:
		if (index >= 0 && index < OPT_PAGE_COUNT && index != st->page) {
			st->page = index;
			st->scroll = 0;
			set_status(st, NULL);
		}
		break;
	case OPT_ID_ROW:
	case OPT_ID_LESS:
	case OPT_ID_MORE:
		if (config == NULL)
			break;
		if (rows == NULL) {
			guint action;

			action = st->scroll + (guint)index;
			if (kind == OPT_ID_ROW && st->actions != NULL &&
			    action < g_strv_length(st->actions))
				begin_capture(w, st, st->actions[action]);
			break;
		}
		/* the row on screen is the page's row past the scroll */
		index += (gint)st->scroll;
		if (index >= row_count(rows))
			break;
		/* M21 (U21.1): "Use controller" sets the pad up (">" or the row), "<" takes it back */
		if ((rows[index].flags & OPT_USE_PAD) != 0) {
			use_controller(w, st, config, kind == OPT_ID_LESS);
			break;
		}
		if (step_row(config, &rows[index], kind == OPT_ID_LESS ? -1 : 1)) {
			g_hash_table_add(st->edited_keys, g_strdup(rows[index].key));
			if ((rows[index].flags & OPT_RESOLUTION) != 0)
				g_hash_table_add(st->edited_keys, g_strdup("video.height"));
			/* M8 (U8.6): a preset changes the options it names */
			if ((rows[index].flags & OPT_PRESET) != 0) {
				/* M14: and the lighting (U14.1), the sky (U14.2) and the
				 * world look (U14.3) the presets set since the M14
				 * integration (lf_graphics_preset_apply()) */
				static const gchar * const preset_keys[] = {
					"world.view-distance", "video.texture-filter", "video.retro-mode",
					"video.shadows", "video.clustered-lights", "video.volumetric-air",
					"video.interior-lighting", "video.lut-time-of-day", "video.sky-bodies",
					"video.sky-procedural", "video.sky-clouds", "video.sky-cloud-shadows",
					"video.water", "video.windows", "video.horizon-ring", "video.grass",
					"video.trees", "video.heat-haze"
				};
				guint k;

				for (k = 0; k < G_N_ELEMENTS(preset_keys); k++)
					g_hash_table_add(st->edited_keys, g_strdup(preset_keys[k]));
			}
			/* the modern UI preset persists every option it sets */
			if ((rows[index].flags & OPT_MODERN_UI) != 0) {
				const gchar * const *settings;
				guint k;

				settings = lf_config_get_modern_ui_settings();
				for (k = 0; settings[k] != NULL; k++) {
					const gchar *equals;

					equals = strchr(settings[k], '=');
					g_hash_table_add(st->edited_keys, g_strndup(settings[k], (gsize)(equals - settings[k])));
				}
			}
			commit(st, config, NULL);
		}
		break;
	case OPT_ID_SCROLL_UP:
		if (st->scroll > 0)
			st->scroll = st->scroll > OPT_ROWS ? st->scroll - OPT_ROWS : 0;
		break;
	case OPT_ID_SCROLL_DOWN:
		st->scroll += OPT_ROWS;
		break;
	case OPT_ID_CLOSE:
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_OPTIONS);
		return;
	case OPT_ID_OVERHAULS:
		/* M9 (U9.1): the replacement pack picker takes this window's
		 * place; its Close brings this window back */
		if (lf_ui_overhauls_window_get_store(w->ui) == NULL) {
			set_status(st, "The Overhauls picker is not available here.");
			break;
		}
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_OPTIONS);
		if (!lf_ui_overhauls_window_open_from(w->ui, LF_UI_WINDOW_KIND_OPTIONS)) {
			lf_ui_windows_open(w->ui, LF_UI_WINDOW_KIND_OPTIONS);
			set_status(st, "The Overhauls picker is not available here.");
			break;
		}
		return;
	default:
		break;
	}
	refresh(w);
}

/* OnKeyDown of a key row (it has the focus after a click) */
static void
on_row_key(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	g_autofree gchar *name = NULL;
	LfUiWindows *w;
	OptState *st;
	const gchar *key;

	(void)frame;
	(void)slot;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	st = opt_state(w);
	key = lf_hook_event_get_string(args, "key");
	if (st->capture != NULL) {
		name = typed_to_name(key);
		if (name != NULL)
			capture_key(w, name);
		refresh(w);
	} else if (g_strcmp0(key, "Escape") == 0) {
		/* the focused row took Escape from the window routing */
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_OPTIONS);
	}
	lf_ui_windows_state_unref(w);
}

/* OnUpdate of the root: keys without text while a capture waits */
static void
on_root_update(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	g_autofree gchar *name = NULL;
	LfUiWindows *w;
	gint code;

	(void)frame;
	(void)slot;
	(void)args;
	w = (LfUiWindows *)user_data;
	if (opt_state(w)->capture == NULL)
		return;
	/* raylib's key queue; empty without a window */
	while ((code = (gint)grl_input_get_key_pressed()) != 0) {
		name = code_to_name(code);
		if (name != NULL)
			break;
	}
	if (name == NULL)
		return;
	w = lf_ui_windows_state_ref(w);
	capture_key(w, name);
	refresh(w);
	lf_ui_windows_state_unref(w);
}

/* OnShow / OnHide of the root: a fresh view; a capture never survives */
static void
on_root_visibility(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	OptState *st;

	(void)frame;
	(void)args;
	w = (LfUiWindows *)user_data;
	st = opt_state(w);
	end_capture(st);
	if (slot == LF_UI_SCRIPT_ON_SHOW) {
		set_status(st, NULL);
		refresh(w);
	}
}

/* ------------------------------------------------------------------ */
/* building                                                           */
/* ------------------------------------------------------------------ */

static LfUiFrame *
make_button(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gfloat        height,
	const gchar  *label,
	LfUiPoint     label_point,
	gint          id,
	GError      **error
){
	LfUiFrame *button;
	LfUiFontString *text;

	button = lf_ui_win_make(w, "Button", name, parent, error);
	if (button == NULL)
		return NULL;
	lf_ui_win_place(button, x, y, width, height);
	lf_ui_button_set_text(LF_UI_BUTTON(button), label != NULL ? label : "");
	text = lf_ui_button_get_font_string(LF_UI_BUTTON(button));
	if (text != NULL) {
		lf_ui_frame_clear_all_points(LF_UI_FRAME(text));
		lf_ui_frame_set_point(LF_UI_FRAME(text), label_point, NULL, label_point,
		                      label_point == LF_UI_POINT_LEFT ? 2.0f : 0.0f, 0.0f);
	}
	lf_ui_win_on_click(button, w, options_action, id);
	return button;
}

static void
state_unref_notify(gpointer data)
{
	lf_ui_windows_state_unref(data);
}

/*
 * lf_ui_options_window_create:
 * OptionsWindow > OptionsWindowPanel (320x200) > background, title,
 * tabs, 13 rows (label button, "<", value, ">"), scroll buttons, status
 * and note lines, Close.
 */
LfUiFrame *
lf_ui_options_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *child;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_OPTIONS_WINDOW_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already",
		            LF_UI_OPTIONS_WINDOW_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);
	opt_state(w);
	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_OPTIONS_WINDOW_NAME, 0.5f, &panel, &local);

	/* a dark parchment-less panel: classic has no art for it */
	child = lf_ui_win_make(w, "Texture", "OptionsWindowBackground", panel, &local);
	if (child != NULL) {
		lf_ui_frame_set_all_points(child, NULL);
		lf_ui_texture_set_color(LF_UI_TEXTURE(child), 0.10f, 0.08f, 0.06f, 0.95f);
	}
	child = lf_ui_win_make(w, "FontString", "OptionsWindowTitle", panel, &local);
	if (child != NULL) {
		lf_ui_frame_set_point(child, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f, 4.0f);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_CENTER);
		lf_ui_font_string_set_text(LF_UI_FONT_STRING(child), LF_N("Options"));
	}

	for (i = 0; i < OPT_PAGE_COUNT; i++) {
		g_autofree gchar *name = NULL;

		name = g_strdup_printf("OptionsWindowTab%u", i);
		make_button(w, panel, name, OPT_TAB_X + OPT_TAB_STEP * (gfloat)i, OPT_TAB_Y,
		            OPT_TAB_W, OPT_TAB_H, page_names[i], LF_UI_POINT_CENTER,
		            OPT_ID_TAB + (gint)i, &local);
	}
	child = lf_ui_win_make(w, "Texture", "OptionsWindowTabMark", panel, &local);
	if (child != NULL) {
		lf_ui_win_place(child, OPT_TAB_X, OPT_TAB_Y + OPT_TAB_H, OPT_TAB_W, 1.0f);
		lf_ui_texture_set_color(LF_UI_TEXTURE(child), 0.70f, 0.55f, 0.35f, 1.0f);
	}

	for (i = 0; i < OPT_ROWS; i++) {
		g_autofree gchar *name = NULL;
		gfloat y;
		LfUiFrame *row;

		y = OPT_ROW_Y + OPT_ROW_H * (gfloat)i;
		name = g_strdup_printf("OptionsWindowRow%u", i);
		row = make_button(w, panel, name, OPT_ROW_X, y, OPT_ROW_W, OPT_ROW_H - 1.0f, NULL,
		                  LF_UI_POINT_LEFT, OPT_ID_ROW + (gint)i, &local);
		if (row != NULL)
			lf_ui_frame_set_script(row, LF_UI_SCRIPT_ON_KEY_DOWN, on_row_key,
			                       lf_ui_windows_state_ref(w), state_unref_notify);
		g_free(name);
		name = g_strdup_printf("OptionsWindowRow%uLess", i);
		make_button(w, panel, name, OPT_LESS_X, y, OPT_ARROW_W, OPT_ROW_H - 1.0f, "<",
		            LF_UI_POINT_CENTER, OPT_ID_LESS + (gint)i, &local);
		g_free(name);
		name = g_strdup_printf("OptionsWindowRow%uMore", i);
		make_button(w, panel, name, OPT_MORE_X, y, OPT_ARROW_W, OPT_ROW_H - 1.0f, ">",
		            LF_UI_POINT_CENTER, OPT_ID_MORE + (gint)i, &local);
		g_free(name);
		name = g_strdup_printf("OptionsWindowRow%uValue", i);
		child = lf_ui_win_make(w, "FontString", name, panel, &local);
		if (child != NULL) {
			lf_ui_frame_set_point(child, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP_LEFT,
			                      OPT_VALUE_X, y + 1.0f);
			lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_CENTER);
		}
	}
	make_button(w, panel, "OptionsWindowScrollUp", 302.0f, OPT_ROW_Y, 12.0f, 9.0f, "^",
	            LF_UI_POINT_CENTER, OPT_ID_SCROLL_UP, &local);
	make_button(w, panel, "OptionsWindowScrollDown", 302.0f,
	            OPT_ROW_Y + OPT_ROW_H * (gfloat)(OPT_ROWS - 1), 12.0f, 9.0f, "v",
	            LF_UI_POINT_CENTER, OPT_ID_SCROLL_DOWN, &local);

	child = lf_ui_win_make(w, "FontString", "OptionsWindowStatus", panel, &local);
	if (child != NULL)
		lf_ui_frame_set_point(child, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT,
		                      OPT_ROW_X, 165.0f);
	child = lf_ui_win_make(w, "FontString", "OptionsWindowNote", panel, &local);
	if (child != NULL)
		lf_ui_frame_set_point(child, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT,
		                      OPT_ROW_X, 186.0f);
	make_button(w, panel, "OptionsWindowClose", 258.0f, 184.0f, 50.0f, 11.0f, LF_N("Close"),
	            LF_UI_POINT_CENTER, OPT_ID_CLOSE, &local);
	make_button(w, panel, "OptionsWindowOverhauls", 200.0f, 184.0f, 54.0f, 11.0f, LF_N("Overhauls"),
	            LF_UI_POINT_CENTER, OPT_ID_OVERHAULS, &local);

	if (root != NULL) {
		lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_root_visibility,
		                       lf_ui_windows_state_ref(w), state_unref_notify);
		lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_HIDE, on_root_visibility,
		                       lf_ui_windows_state_ref(w), state_unref_notify);
		lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_UPDATE, on_root_update,
		                       lf_ui_windows_state_ref(w), state_unref_notify);
	}

	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_OPTIONS_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}
	refresh(w);
	return root;
}
