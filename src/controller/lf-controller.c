/*
 * lf-controller.c - controller families, the one-click setup and the pad's profile
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * See lf-controller.h and docs/game/controller.org.
 */

#include "librefall.h"
#include "controller/lf-controller-private.h"

#include <libregnum.h>
#include <math.h>
#include <string.h>

struct _LfController {
	GObject               parent_instance;

	LfConfig             *config;          /* owned */
	LrgInput             *source;          /* owned, may be NULL */
	LrgControllerMonitor *monitor;         /* owned */
	gchar                *override_nick;   /* the controller.family last given to the monitor */

	LfControllerFamily    family;          /* as of the last poll */
	gboolean              connected;
	gboolean              pad_in_use;      /* the pad was the last device used */

	/* tests and window scripts: a made-up pad in place of the input's */
	gboolean              test_active;
	LfControllerFamily    test_family;
	gboolean              test_connected;

	LrgControllerRumble  *rumble;          /* owned, created on the first rumble */
	gchar                *rumble_name;
	gboolean              rumble_failed;
};

G_DEFINE_FINAL_TYPE(LfController, lf_controller, G_TYPE_OBJECT)

enum {
	SIGNAL_FAMILY_CHANGED,
	SIGNAL_CONNECTED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
lf_controller_dispose(GObject *object)
{
	LfController *self;

	self = LF_CONTROLLER(object);
	g_clear_object(&self->rumble);
	g_clear_object(&self->monitor);
	g_clear_object(&self->source);
	g_clear_object(&self->config);
	G_OBJECT_CLASS(lf_controller_parent_class)->dispose(object);
}

static void
lf_controller_finalize(GObject *object)
{
	LfController *self;

	self = LF_CONTROLLER(object);
	g_free(self->override_nick);
	g_free(self->rumble_name);
	G_OBJECT_CLASS(lf_controller_parent_class)->finalize(object);
}

static void
lf_controller_class_init(LfControllerClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_controller_dispose;
	object_class->finalize = lf_controller_finalize;

	/**
	 * LfController::family-changed:
	 * @self: the #LfController
	 * @old_family: the family before
	 * @new_family: the family now
	 *
	 * A pad was connected, swapped for another family or removed
	 * (%LF_CONTROLLER_FAMILY_UNKNOWN is "none").
	 */
	signals[SIGNAL_FAMILY_CHANGED] = g_signal_new("family-changed", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2,
		LF_TYPE_CONTROLLER_FAMILY, LF_TYPE_CONTROLLER_FAMILY);

	/**
	 * LfController::connected:
	 * @self: the #LfController
	 * @family: the family of the pad that appeared
	 *
	 * Emitted after family-changed when no pad was connected before: the
	 * game checks lf_controller_should_offer() and asks.
	 */
	signals[SIGNAL_CONNECTED] = g_signal_new("connected", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_CONTROLLER_FAMILY);
}

static void
lf_controller_init(LfController *self)
{
	self->family = LF_CONTROLLER_FAMILY_UNKNOWN;
}

LfController *
lf_controller_new(
	LfConfig *config,
	GObject  *source
){
	LfController *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(source == NULL || LRG_IS_INPUT(source), NULL);

	self = (LfController *)g_object_new(LF_TYPE_CONTROLLER, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	/* without a source the monitor watches an input that has no pad */
	if (source != NULL)
		self->source = LRG_INPUT(g_object_ref(source));
	else
		self->source = LRG_INPUT(lrg_input_mock_new());
	self->monitor = lrg_controller_monitor_new(self->source, 0);
	return self;
}

/* the monitor's override from `controller.family`, when it changed */
static void
sync_override(LfController *self)
{
	g_autofree gchar *nick = NULL;
	LrgControllerFamily family;

	g_object_get(self->config, "controller-family", &nick, NULL);
	if (g_strcmp0(nick, self->override_nick) == 0)
		return;
	g_free(self->override_nick);
	self->override_nick = g_strdup(nick);
	/* "auto" and anything unknown detect; the monitor keeps its own
	 * environment override when the option does not force one */
	if (nick != NULL && lrg_controller_family_from_nick(nick, &family) &&
	    family != LRG_CONTROLLER_FAMILY_UNKNOWN)
		lrg_controller_monitor_set_family_override(self->monitor, family);
	else
		lrg_controller_monitor_set_family_override(self->monitor, LRG_CONTROLLER_FAMILY_UNKNOWN);
}

gboolean
lf_controller_poll(LfController *self)
{
	LfControllerFamily old_family;
	LfControllerFamily family;
	gboolean connected;

	g_return_val_if_fail(LF_IS_CONTROLLER(self), FALSE);

	if (self->test_active) {
		connected = self->test_connected;
		family = connected ? self->test_family : LF_CONTROLLER_FAMILY_UNKNOWN;
	} else {
		sync_override(self);
		lrg_controller_monitor_poll(self->monitor);
		connected = lrg_controller_monitor_is_connected(self->monitor);
		family = LF_CONTROLLER_FROM_LRG(lrg_controller_monitor_get_family(self->monitor));
	}
	old_family = self->family;
	self->connected = connected;
	if (family == old_family)
		return FALSE;
	self->family = family;
	g_signal_emit(self, signals[SIGNAL_FAMILY_CHANGED], 0, old_family, family);
	if (old_family == LF_CONTROLLER_FAMILY_UNKNOWN && family != LF_CONTROLLER_FAMILY_UNKNOWN)
		g_signal_emit(self, signals[SIGNAL_CONNECTED], 0, family);
	return TRUE;
}

LfControllerFamily
lf_controller_get_family(LfController *self)
{
	g_return_val_if_fail(LF_IS_CONTROLLER(self), LF_CONTROLLER_FAMILY_UNKNOWN);

	return self->family;
}

gboolean
lf_controller_is_connected(LfController *self)
{
	g_return_val_if_fail(LF_IS_CONTROLLER(self), FALSE);

	return self->connected;
}

const gchar *
lf_controller_get_name(LfController *self)
{
	g_return_val_if_fail(LF_IS_CONTROLLER(self), NULL);

	if (self->test_active)
		return self->test_connected ? lrg_controller_family_get_display_name(LF_CONTROLLER_TO_LRG(self->test_family)) : NULL;
	return lrg_controller_monitor_get_name(self->monitor);
}

gboolean
lf_controller_is_steam_deck(LfController *self)
{
	g_return_val_if_fail(LF_IS_CONTROLLER(self), FALSE);

	return self->family == LF_CONTROLLER_FAMILY_STEAM_DECK ||
	       lrg_controller_monitor_get_steam_deck_host(self->monitor);
}

void
lf_controller_set_pad_in_use(
	LfController *self,
	gboolean      in_use
){
	g_return_if_fail(LF_IS_CONTROLLER(self));

	self->pad_in_use = in_use;
}

gboolean
lf_controller_get_pad_in_use(LfController *self)
{
	g_return_val_if_fail(LF_IS_CONTROLLER(self), FALSE);

	return self->pad_in_use && self->connected;
}

void
lf_controller_set_test_pad(
	LfController        *self,
	LfControllerFamily  family,
	gboolean             connected
){
	g_return_if_fail(LF_IS_CONTROLLER(self));

	self->test_active = TRUE;
	self->test_family = family;
	self->test_connected = connected;
}

void
lf_controller_clear_test_pad(LfController *self)
{
	g_return_if_fail(LF_IS_CONTROLLER(self));

	self->test_active = FALSE;
}

LrgControllerMonitor *
lf_controller_get_monitor(LfController *self)
{
	g_return_val_if_fail(LF_IS_CONTROLLER(self), NULL);

	return self->monitor;
}

#define UI_DATA_KEY "lf-controller"

void
lf_controller_attach_ui(
	LfController *self,
	LfUiManager  *ui
){
	g_return_if_fail(LF_IS_CONTROLLER(self));
	g_return_if_fail(LF_IS_UI_MANAGER(ui));

	/* a plain pointer: the game owns both and drops the controller after the UI */
	g_object_set_data(G_OBJECT(ui), UI_DATA_KEY, self);
}

LfController *
lf_controller_get_for_ui(LfUiManager *ui)
{
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	return (LfController *)g_object_get_data(G_OBJECT(ui), UI_DATA_KEY);
}

gboolean
lf_controller_is_steam_deck_host(void)
{
	return lrg_controller_is_steam_deck_host();
}

/* ------------------------------------------------------------------ */
/* glyphs                                                              */
/* ------------------------------------------------------------------ */

/* the label of a small disc: long glyph names shortened */
static const gchar *
short_glyph(const gchar *glyph)
{
	static const struct {
		const gchar *glyph;
		const gchar *short_form;
	} shorts[] = {
		{ "Cross", "Cr" }, { "Circle", "Ci" }, { "Square", "Sq" }, { "Triangle", "Tr" },
		{ "DPad Up", "DU" }, { "DPad Down", "DD" }, { "DPad Left", "DL" }, { "DPad Right", "DR" },
		{ "Share", "Sh" }, { "Create", "Cn" }, { "Options", "Op" }, { "Guide", "G" },
		{ "Steam", "St" }, { "Start", "St" }, { "Menu", "Mn" }, { "View", "Vw" }, { "Back", "Bk" },
		{ "Home", "Hm" }, { "Left Grip", "LG" }, { "Right Grip", "RG" }, { "Left Fn", "LF" },
		{ "Right Fn", "RF" }, { "Left Paddle", "LP" }, { "Right Paddle", "RP" },
		{ "Touchpad", "Tp" }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(shorts); i++)
		if (strcmp(shorts[i].glyph, glyph) == 0)
			return shorts[i].short_form;
	return glyph;
}

/* the label of one input (no chord) */
static gchar *
single_label(
	LfControllerFamily  family,
	const gchar         *key,
	gboolean             short_form
){
	LfInputDevice device;
	gint code;

	if (!lf_input_parse_key(key, &device, &code) || device != LF_INPUT_DEVICE_GAMEPAD)
		return lf_key_bindings_key_label(key);

	if (code < LF_INPUT_GAMEPAD_AXIS_BASE) {
		const gchar *glyph;

		glyph = lrg_controller_get_button_glyph(LF_CONTROLLER_TO_LRG(family), (GrlGamepadButton)code);
		return g_strdup(short_form ? short_glyph(glyph) : glyph);
	} else {
		static const gchar *const directions[] = { "Left", "Right", "Up", "Down" };
		gint axis;
		gboolean positive;
		const gchar *stick;
		const gchar *direction;

		axis = (code - LF_INPUT_GAMEPAD_AXIS_BASE) / 2;
		positive = (code - LF_INPUT_GAMEPAD_AXIS_BASE) % 2 == 1;
		stick = axis < (gint)GRL_GAMEPAD_AXIS_RIGHT_X ? "LS" : "RS";
		/* the axis pair is X (left, right) then Y (up, down) */
		direction = directions[(axis % 2) * 2 + (positive ? 1 : 0)];
		return short_form ? g_strdup_printf("%s%c", stick, direction[0])
		                  : g_strdup_printf("%s %s", stick, direction);
	}
}

gchar *
lf_controller_key_label(
	LfControllerFamily  family,
	const gchar         *key,
	gboolean             short_form
){
	g_autofree gchar *first = NULL;
	g_autofree gchar *second = NULL;
	g_autofree gchar *mod_label = NULL;
	g_autofree gchar *main_label = NULL;
	const gchar *plus;

	if (key == NULL)
		return g_strdup("");
	plus = strchr(key, '+');
	if (plus == NULL)
		return single_label(family, key, short_form);

	first = g_strndup(key, (gsize)(plus - key));
	second = g_strdup(plus + 1);
	mod_label = single_label(family, first, short_form);
	main_label = single_label(family, second, short_form);
	return g_strdup_printf(short_form ? "%s+%s" : "%s + %s", mod_label, main_label);
}

gchar *
lf_controller_ui_key_label(
	LfUiManager *ui,
	const gchar *key,
	gboolean     short_form
){
	LfController *controller;

	if (key == NULL)
		return g_strdup("");
	if (!lf_key_bindings_key_is_gamepad(key))
		return lf_key_bindings_key_label(key);
	controller = ui != NULL ? lf_controller_get_for_ui(ui) : NULL;
	return lf_controller_key_label(controller != NULL ? controller->family : LF_CONTROLLER_FAMILY_UNKNOWN,
	                               key, short_form);
}

gchar *
lf_controller_ui_key_text(
	LfUiManager *ui,
	const gchar *key
){
	LfController *controller;

	if (key == NULL)
		return g_strdup("");
	controller = ui != NULL && lf_key_bindings_key_is_gamepad(key) ? lf_controller_get_for_ui(ui) : NULL;
	if (controller == NULL || !controller->connected)
		return g_strdup(key);
	return lf_controller_key_label(controller->family, key, FALSE);
}

const gchar *
lf_controller_get_button_glyph(
	LfController *self,
	gint          button
){
	g_return_val_if_fail(LF_IS_CONTROLLER(self), NULL);

	return lrg_controller_get_button_glyph(LF_CONTROLLER_TO_LRG(self->family), (GrlGamepadButton)button);
}

const gchar *
lf_controller_family_get_nick(LfControllerFamily family)
{
	return lrg_controller_family_get_nick(LF_CONTROLLER_TO_LRG(family));
}

const gchar *
lf_controller_family_get_display_name(LfControllerFamily family)
{
	return lrg_controller_family_get_display_name(LF_CONTROLLER_TO_LRG(family));
}

gboolean
lf_controller_family_from_nick(
	const gchar        *nick,
	LfControllerFamily *family
){
	LrgControllerFamily found;

	g_return_val_if_fail(family != NULL, FALSE);

	if (!lrg_controller_family_from_nick(nick, &found))
		return FALSE;
	*family = LF_CONTROLLER_FROM_LRG(found);
	return TRUE;
}

gboolean
lf_controller_family_is_playstation(LfControllerFamily family)
{
	return lrg_controller_family_get_gamepad_type(LF_CONTROLLER_TO_LRG(family)) == LRG_GAMEPAD_TYPE_PLAYSTATION;
}

/* the glyph the family prints on the button a preset role lands on */
static const gchar *
role_glyph(
	LfControllerFamily  family,
	const gchar         *role
){
	gboolean is_axis;
	gboolean positive;
	gint code;

	if (!lrg_controller_preset_lookup(LF_CONTROLLER_TO_LRG(family), role, &is_axis, &code, &positive) || is_axis)
		return "?";
	return lrg_controller_get_button_glyph(LF_CONTROLLER_TO_LRG(family), (GrlGamepadButton)code);
}

gchar *
lf_controller_get_prompt_line(LfController *self)
{
	LfControllerFamily family;

	g_return_val_if_fail(LF_IS_CONTROLLER(self), NULL);

	family = self->family;
	return g_strdup_printf("%s %s    %s %s    %s / %s %s",
	                       role_glyph(family, "confirm"), LF_TR("Select"),
	                       role_glyph(family, "cancel"), LF_TR("Back"),
	                       role_glyph(family, "page-previous"), role_glyph(family, "page-next"),
	                       LF_TR("Tabs"));
}

const gchar *
lf_controller_get_keyboard_hint(LfController *self)
{
	gboolean wanted;

	g_return_val_if_fail(LF_IS_CONTROLLER(self), NULL);

	g_object_get(self->config, "controller-keyboard-hint", &wanted, NULL);
	if (!wanted || !lrg_controller_family_is_steam(LF_CONTROLLER_TO_LRG(self->family)))
		return NULL;
	return LF_TR("Press Steam + X for the on-screen keyboard");
}

/* ------------------------------------------------------------------ */
/* the preset                                                          */
/* ------------------------------------------------------------------ */

/*
 * One row per action: the roles (lrg_controller_preset_get_roles()) its
 * pad key is, a chord written "modifier-role+button-role".  The world:
 * A jumps, B crouches, X uses, Y readies the weapon, the right trigger
 * attacks, the left casts, the stick clicks run and change the camera,
 * the d-pad opens inventory, journal, map and spellbook, Menu pauses and
 * View opens the mode wheel.  Left bumper held turns the face buttons and
 * the d-pad into action bar slots 1 .. 8, right bumper held turns the
 * face buttons into slots 9 .. 12, the d-pad's sides into the bar's
 * previous / next page and its up / down into the character sheet and
 * rest.  Windows: the d-pad moves the focus, confirm / cancel click and
 * close, the bumpers cycle the tabs.
 */
static const struct {
	const gchar *action;
	const gchar *token;
} preset_rows[] = {
	/* the world */
	{ "jump",              "face-south" },
	{ "crouch",            "face-east" },
	{ "activate",          "face-west" },
	{ "ready-weapon",      "face-north" },
	{ "attack",            "trigger-right" },
	{ "cast-spell",        "trigger-left" },
	{ "run",               "stick-left-click" },
	{ "toggle-camera",     "stick-right-click" },
	{ "inventory",         "dpad-up" },
	{ "quest-journal",     "dpad-right" },
	{ "automap",           "dpad-down" },
	{ "spellbook",         "dpad-left" },
	{ "pause",             "menu" },
	{ "interaction-wheel", "view" },
	{ "character-sheet",   "page-next+dpad-up" },
	{ "rest",              "page-next+dpad-down" },
	/* the action bar: left bumper held, slots 1 .. 8 */
	{ "action-bar-1-1",    "page-previous+face-south" },
	{ "action-bar-1-2",    "page-previous+face-east" },
	{ "action-bar-1-3",    "page-previous+face-west" },
	{ "action-bar-1-4",    "page-previous+face-north" },
	{ "action-bar-1-5",    "page-previous+dpad-up" },
	{ "action-bar-1-6",    "page-previous+dpad-right" },
	{ "action-bar-1-7",    "page-previous+dpad-down" },
	{ "action-bar-1-8",    "page-previous+dpad-left" },
	/* right bumper held: slots 9 .. 12 and the pages */
	{ "action-bar-1-9",    "page-next+face-south" },
	{ "action-bar-1-10",   "page-next+face-east" },
	{ "action-bar-1-11",   "page-next+face-west" },
	{ "action-bar-1-12",   "page-next+face-north" },
	{ "action-bar-page-next",     "page-next+dpad-right" },
	{ "action-bar-page-previous", "page-next+dpad-left" },
	/* the windows */
	{ "ui-click",          "confirm" },
	{ "ui-back",           "cancel" },
	{ "ui-right-click",    "face-north" },
	{ "ui-middle-click",   "face-west" },
	{ "ui-nav-up",         "dpad-up" },
	{ "ui-nav-down",       "dpad-down" },
	{ "ui-nav-left",       "dpad-left" },
	{ "ui-nav-right",      "dpad-right" },
	{ "ui-tab-previous",   "page-previous" },
	{ "ui-tab-next",       "page-next" },
	/* M21 integration: the other units' pad seams */
	{ "ui-compare",        "trigger-left" },
	{ "photo-mode",        "page-next+view" },
	{ "spirit",            "page-previous+view" }
};

const gchar * const *
lf_controller_preset_get_actions(void)
{
	static const gchar *names[G_N_ELEMENTS(preset_rows) + 1];
	static gsize initialised = 0;

	if (g_once_init_enter(&initialised)) {
		guint i;

		for (i = 0; i < G_N_ELEMENTS(preset_rows); i++)
			names[i] = preset_rows[i].action;
		names[G_N_ELEMENTS(preset_rows)] = NULL;
		g_once_init_leave(&initialised, 1);
	}
	return names;
}

/* the key name of a role's button ("PadA"), NULL for a role without one */
static gchar *
role_key(
	LfControllerFamily  family,
	const gchar         *role
){
	gboolean is_axis;
	gboolean positive;
	gint code;

	if (!lrg_controller_preset_lookup(LF_CONTROLLER_TO_LRG(family), role, &is_axis, &code, &positive))
		return NULL;
	if (is_axis)
		code = LF_INPUT_GAMEPAD_AXIS_BASE + code * 2 + (positive ? 1 : 0);
	return lf_input_gamepad_name(code);
}

gchar **
lf_controller_preset_get_keys(
	LfControllerFamily  family,
	const gchar         *action
){
	GPtrArray *keys;
	guint i;

	g_return_val_if_fail(action != NULL, NULL);

	for (i = 0; i < G_N_ELEMENTS(preset_rows); i++) {
		g_autofree gchar *first = NULL;
		g_autofree gchar *second = NULL;
		const gchar *plus;

		if (strcmp(preset_rows[i].action, action) != 0)
			continue;

		keys = g_ptr_array_new();
		plus = strchr(preset_rows[i].token, '+');
		if (plus == NULL) {
			first = role_key(family, preset_rows[i].token);
			if (first != NULL)
				g_ptr_array_add(keys, g_steal_pointer(&first));
		} else {
			g_autofree gchar *modifier_role = g_strndup(preset_rows[i].token,
			                                            (gsize)(plus - preset_rows[i].token));

			first = role_key(family, modifier_role);
			second = role_key(family, plus + 1);
			if (first != NULL && second != NULL)
				g_ptr_array_add(keys, g_strdup_printf("%s+%s", first, second));
		}
		g_ptr_array_add(keys, NULL);
		return (gchar **)g_ptr_array_free(keys, FALSE);
	}
	return NULL;
}

/* whether @action is one of the preset's */
static gboolean
in_preset(const gchar *action)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS(preset_rows); i++)
		if (strcmp(preset_rows[i].action, action) == 0)
			return TRUE;
	return FALSE;
}

/* @action's keys without the pad's, then @pad_keys */
static void
rebind_pad_keys(
	LfConfig            *config,
	const gchar         *action,
	const gchar * const *pad_keys
){
	const gchar * const *old;
	g_autoptr(GPtrArray) keys = NULL;
	guint i;

	keys = g_ptr_array_new();
	old = lf_config_get_binding(config, action);
	for (i = 0; old != NULL && old[i] != NULL; i++)
		if (!lf_key_bindings_key_is_gamepad(old[i]))
			g_ptr_array_add(keys, (gpointer)old[i]);
	for (i = 0; pad_keys != NULL && pad_keys[i] != NULL; i++)
		g_ptr_array_add(keys, (gpointer)pad_keys[i]);
	g_ptr_array_add(keys, NULL);
	lf_config_set_binding(config, action, (const gchar * const *)keys->pdata);
}

/* the options a profile changes (and saves) */
static const gchar *const profile_options[] = {
	"controls.enable-controller", "controller.profile", "controller.vibration", "controller.offered"
};

/* copies one option from @from to @to by its dotted key */
static void
copy_option(
	LfConfig    *from,
	LfConfig    *to,
	const gchar *key
){
	GValue value = G_VALUE_INIT;
	GParamSpec *pspec;
	g_autofree gchar *property = NULL;
	gchar *dot;

	property = g_strdup(key);
	dot = strchr(property, '.');
	if (dot != NULL)
		*dot = '-';
	pspec = g_object_class_find_property(G_OBJECT_GET_CLASS(from), property);
	if (pspec == NULL)
		return;
	g_value_init(&value, pspec->value_type);
	g_object_get_property(G_OBJECT(from), pspec->name, &value);
	g_object_set_property(G_OBJECT(to), pspec->name, &value);
	g_value_unset(&value);
}

gboolean
lf_controller_save_profile(
	LfConfig  *config,
	GError   **error
){
	g_autoptr(LfConfig) base = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *found = NULL;
	guint i;

	g_return_val_if_fail(LF_IS_CONFIG(config), FALSE);

	/* the user file as it is (or what would be found, or the defaults)
	 * with only the profile's options and bindings replaced */
	path = lf_config_get_user_yaml_path();
	base = lf_config_new();
	found = g_file_test(path, G_FILE_TEST_EXISTS) ? g_strdup(path) : lf_config_find_yaml(NULL);
	if (found != NULL && !lf_config_load_yaml_file(base, found, error)) {
		g_prefix_error(error, "%s is not saved over: ", found);
		return FALSE;
	}
	for (i = 0; i < G_N_ELEMENTS(profile_options); i++)
		copy_option(config, base, profile_options[i]);
	for (i = 0; i < G_N_ELEMENTS(preset_rows); i++)
		lf_config_set_binding(base, preset_rows[i].action,
		                      lf_config_get_binding(config, preset_rows[i].action));
	return lf_config_save_yaml_file(base, path, error);
}

gboolean
lf_controller_apply_preset(
	LfConfig            *config,
	LfControllerFamily  family,
	gboolean             save,
	GError             **error
){
	g_auto(GStrv) others = NULL;
	g_autoptr(GPtrArray) taken = NULL;
	guint i;
	guint j;

	g_return_val_if_fail(LF_IS_CONFIG(config), FALSE);

	/* chunk 1: the preset's actions get the family's pad keys */
	taken = g_ptr_array_new_with_free_func(g_free);
	for (i = 0; i < G_N_ELEMENTS(preset_rows); i++) {
		g_auto(GStrv) keys = NULL;

		keys = lf_controller_preset_get_keys(family, preset_rows[i].action);
		rebind_pad_keys(config, preset_rows[i].action, (const gchar * const *)keys);
		for (j = 0; keys != NULL && keys[j] != NULL; j++)
			g_ptr_array_add(taken, g_strdup(keys[j]));
	}

	/* chunk 2: no other action keeps one of those pad keys */
	others = lf_config_list_actions(config);
	for (i = 0; others != NULL && others[i] != NULL; i++) {
		const gchar * const *old;
		g_autoptr(GPtrArray) keep = NULL;
		gboolean changed;

		if (in_preset(others[i]))
			continue;
		old = lf_config_get_binding(config, others[i]);
		keep = g_ptr_array_new();
		changed = FALSE;
		for (j = 0; old != NULL && old[j] != NULL; j++) {
			gboolean clash;
			guint t;

			clash = FALSE;
			for (t = 0; t < taken->len; t++)
				if (g_ascii_strcasecmp(old[j], (const gchar *)g_ptr_array_index(taken, t)) == 0)
					clash = TRUE;
			if (clash)
				changed = TRUE;
			else
				g_ptr_array_add(keep, (gpointer)old[j]);
		}
		if (changed) {
			g_ptr_array_add(keep, NULL);
			lf_config_set_binding(config, others[i], (const gchar * const *)keep->pdata);
		}
	}

	/* chunk 3: the options and the record of what applied them */
	g_object_set(config,
	             "controls-enable-controller", TRUE,
	             "controller-profile", lrg_controller_family_get_nick(LF_CONTROLLER_TO_LRG(
	                 family == LF_CONTROLLER_FAMILY_UNKNOWN ? LF_CONTROLLER_FAMILY_GENERIC : family)),
	             "controller-vibration", TRUE,
	             "controller-offered", TRUE,
	             NULL);
	return save ? lf_controller_save_profile(config, error) : TRUE;
}

gboolean
lf_controller_clear_preset(
	LfConfig  *config,
	gboolean   save,
	GError   **error
){
	g_autoptr(LfConfig) fresh = NULL;
	guint i;

	g_return_val_if_fail(LF_IS_CONFIG(config), FALSE);

	/* the pad keys go back to what a fresh configuration binds */
	fresh = lf_config_new();
	for (i = 0; i < G_N_ELEMENTS(preset_rows); i++) {
		const gchar * const *defaults;
		g_autoptr(GPtrArray) pad = NULL;
		guint j;

		defaults = lf_config_get_binding(fresh, preset_rows[i].action);
		pad = g_ptr_array_new();
		for (j = 0; defaults != NULL && defaults[j] != NULL; j++)
			if (lf_key_bindings_key_is_gamepad(defaults[j]))
				g_ptr_array_add(pad, (gpointer)defaults[j]);
		g_ptr_array_add(pad, NULL);
		rebind_pad_keys(config, preset_rows[i].action, (const gchar * const *)pad->pdata);
	}
	g_object_set(config, "controller-profile", NULL, NULL);
	return save ? lf_controller_save_profile(config, error) : TRUE;
}

gchar *
lf_controller_get_profile(LfConfig *config)
{
	gchar *profile;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);

	g_object_get(config, "controller-profile", &profile, NULL);
	if (profile == NULL || profile[0] == '\0') {
		g_free(profile);
		return NULL;
	}
	return profile;
}

gboolean
lf_controller_apply_for_pad(
	LfController  *self,
	GError       **error
){
	g_return_val_if_fail(LF_IS_CONTROLLER(self), FALSE);

	if (!self->connected) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		                    "no controller is connected");
		return FALSE;
	}
	return lf_controller_apply_preset(self->config, self->family, TRUE, error);
}

/* ------------------------------------------------------------------ */
/* the offer                                                           */
/* ------------------------------------------------------------------ */

gboolean
lf_controller_should_offer(LfController *self)
{
	g_autofree gchar *profile = NULL;
	gboolean offer;
	gboolean offered;

	g_return_val_if_fail(LF_IS_CONTROLLER(self), FALSE);

	if (!self->connected)
		return FALSE;
	g_object_get(self->config, "controller-offer", &offer, "controller-offered", &offered, NULL);
	profile = lf_controller_get_profile(self->config);
	return offer && !offered && profile == NULL;
}

/* the message box's answer: Yes applies the preset; either way it is asked once */
static void
on_offer_answer(
	gint     button,
	gpointer user_data
){
	g_autoptr(GError) error = NULL;
	LfController *self;

	self = LF_CONTROLLER(user_data);
	if (button == 0) {
		if (!lf_controller_apply_for_pad(self, &error))
			g_warning("controller: %s", error->message);
	} else {
		g_object_set(self->config, "controller-offered", TRUE, NULL);
		if (!lf_controller_save_profile(self->config, &error))
			g_warning("controller: %s", error->message);
	}
}

gboolean
lf_controller_offer(
	LfController *self,
	LfUiManager  *ui
){
	g_autofree gchar *found = NULL;
	g_autofree gchar *line = NULL;
	const gchar *lines[5];
	static const gchar *const buttons[] = { "Yes", "No", NULL };

	g_return_val_if_fail(LF_IS_CONTROLLER(self), FALSE);
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	if (!lf_controller_should_offer(self))
		return FALSE;
	found = g_strdup_printf(LF_TR("%s found."), lrg_controller_family_get_display_name(LF_CONTROLLER_TO_LRG(self->family)));
	line = g_strdup_printf("<ce>%s", found);
	lines[0] = line;
	lines[1] = "<ce>";
	lines[2] = LF_TR("<ce>Set it up for librefall?");
	lines[3] = LF_TR("<ce>(buttons for movement, combat, windows and action bars; keyboard keys stay)");
	lines[4] = NULL;
	/* a box that cannot be queued is not an answer: ask again next time */
	return lf_ui_message_box_show(ui, lines, buttons, on_offer_answer, g_object_ref(self),
	                              g_object_unref);
}

/* ------------------------------------------------------------------ */
/* rumble                                                              */
/* ------------------------------------------------------------------ */

gboolean
lf_controller_rumble(
	LfController *self,
	gdouble       intensity,
	guint         duration_ms
){
	g_autoptr(GError) error = NULL;
	const gchar *name;
	gboolean enabled;
	gdouble strength;
	gdouble scaled;

	g_return_val_if_fail(LF_IS_CONTROLLER(self), FALSE);

	g_object_get(self->config, "controller-vibration", &enabled,
	             "controller-vibration-strength", &strength, NULL);
	if (!enabled || !self->connected || self->test_active)
		return FALSE;
	/* Steam owns the Deck's and the Frame's pads; its Input drives the motors */
	if (lrg_controller_family_is_steam(LF_CONTROLLER_TO_LRG(self->family)))
		return FALSE;
	name = lrg_controller_monitor_get_name(self->monitor);
	if (name == NULL)
		return FALSE;

	/* a different pad starts afresh */
	if (self->rumble == NULL || g_strcmp0(name, self->rumble_name) != 0) {
		g_clear_object(&self->rumble);
		g_free(self->rumble_name);
		self->rumble_name = g_strdup(name);
		self->rumble = lrg_controller_rumble_new(name);
		self->rumble_failed = FALSE;
	}
	if (self->rumble_failed)
		return FALSE;

	scaled = CLAMP(intensity, 0.0, 1.0) * strength;
	if (!lrg_controller_rumble_play(self->rumble, scaled, scaled * 0.6, duration_ms, &error)) {
		/* said once per pad; the game goes on without vibration */
		g_message("controller: no rumble on '%s': %s", name, error->message);
		self->rumble_failed = TRUE;
		return FALSE;
	}
	return TRUE;
}

gboolean
lf_controller_handle_damage(
	LfController *self,
	LfHookEvent  *event
){
	gint64 amount;
	gint64 max_health;
	gint64 target;
	gint64 attacker;

	g_return_val_if_fail(LF_IS_CONTROLLER(self), FALSE);
	g_return_val_if_fail(LF_IS_HOOK_EVENT(event), FALSE);

	/* the player was not hurt; rumbling would say that they were */
	if (lf_hook_event_get_boolean(event, "god-mode", FALSE))
		return FALSE;

	amount = lf_hook_event_get_int(event, "amount", 0);
	max_health = lf_hook_event_get_int(event, "max-health", 0);
	target = lf_hook_event_get_int(event, "target-load-id", 0);
	attacker = lf_hook_event_get_int(event, "attacker-load-id", -1);
	if (amount <= 0)
		return FALSE;

	/* the player was hit: stronger the more of the health it took */
	if ((guint64)target == LF_ENTITY_PLAYER_LOAD_ID) {
		gdouble share;

		share = max_health > 0 ? (gdouble)amount / (gdouble)max_health : 0.2;
		return lf_controller_rumble(self, 0.35 + MIN(share * 2.5, 0.65), 120 + (guint)(share * 600.0));
	}
	/* the player landed a hit: a short, light tap */
	if ((guint64)attacker == LF_ENTITY_PLAYER_LOAD_ID)
		return lf_controller_rumble(self, 0.3, 60);
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* the Steam Deck                                                      */
/* ------------------------------------------------------------------ */

gboolean
lf_controller_apply_deck_layout(
	LfConfig *config,
	gboolean  steam_deck
){
	gboolean wanted;
	gint width;
	gint height;
	gdouble text_scale;

	g_return_val_if_fail(LF_IS_CONFIG(config), FALSE);

	if (!steam_deck)
		return FALSE;
	g_object_get(config, "controller-steam-deck-layout", &wanted, "video-width", &width,
	             "video-height", &height, "ui-hud-text-scale", &text_scale, NULL);
	/* only a configuration still at the defaults is the Deck's to size */
	if (!wanted || width != 1280 || height != 720 || fabs(text_scale - 1.0) > 1e-9)
		return FALSE;
	g_object_set(config, "video-height", 800, "ui-hud-text-scale", 1.25, NULL);
	return TRUE;
}
