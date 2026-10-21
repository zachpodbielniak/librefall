/*
 * lf-key-bindings.c - the grouped catalogue of rebindable actions
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The catalogue (libregnum's LrgBindingCatalog) is filled from the
 * built-in table below, the action bar slots and whatever else the
 * configuration binds; every change made through it is written back
 * with lf_config_set_binding(), and every binding the configuration
 * changes by itself (the options window, a YAML load) is read back on
 * LfConfig::binding-changed.
 */

#include "librefall.h"

#include <libregnum.h>
#include <string.h>

#define BINDINGS_DATA_KEY "lf-key-bindings"

G_DEFINE_ENUM_TYPE(LfBindingConflict, lf_binding_conflict,
	G_DEFINE_ENUM_VALUE(LF_BINDING_CONFLICT_REFUSE, "refuse"),
	G_DEFINE_ENUM_VALUE(LF_BINDING_CONFLICT_REPLACE, "replace"),
	G_DEFINE_ENUM_VALUE(LF_BINDING_CONFLICT_SWAP, "swap"),
	G_DEFINE_ENUM_VALUE(LF_BINDING_CONFLICT_KEEP, "keep"))

/* the groups, in screen order */
static const struct {
	const gchar *id;
	const gchar *label;
} groups[] = {
	{ "movement", "Movement" },
	{ "combat", "Combat" },
	{ "interaction", "Interaction" },
	{ "magic", "Magic" },
	{ "interface", "Interface" },
	{ "camera", "Camera" },
	{ "action-bars", "Action bars" },
	{ "gamepad", "Gamepad" },
	{ LF_KEY_BINDINGS_MOD_GROUP, "Mods" },
	{ "other", "Other" }
};

/* the built-in actions: id, label, group */
static const struct {
	const gchar *id;
	const gchar *label;
	const gchar *group;
} actions[] = {
	{ "move-forward", "Move forward", "movement" },
	{ "move-backward", "Move backward", "movement" },
	{ "strafe-left", "Strafe left", "movement" },
	{ "strafe-right", "Strafe right", "movement" },
	{ "turn-left", "Turn left", "movement" },
	{ "turn-right", "Turn right", "movement" },
	{ "jump", "Jump", "movement" },
	{ "crouch", "Crouch", "movement" },
	{ "run", "Run", "movement" },
	{ "sneak", "Sneak", "movement" },
	{ "auto-run", "Auto-run", "movement" },
	{ "slide", "Slide", "movement" },
	{ "look-up", "Look up", "movement" },
	{ "look-down", "Look down", "movement" },
	{ "center-view", "Centre the view", "movement" },
	{ "attack", "Attack", "combat" },
	{ "ready-weapon", "Ready weapon", "combat" },
	{ "switch-hand", "Switch hand", "combat" },
	{ "activate", "Activate", "interaction" },
	{ "interaction-wheel", "Interaction mode wheel", "interaction" },
	{ "quick-loot-take", "Quick loot: take", "interaction" },
	{ "quick-loot-take-all", "Quick loot: take all", "interaction" },
	{ "quick-loot-next", "Quick loot: next item", "interaction" },
	{ "quick-loot-previous", "Quick loot: previous item", "interaction" },
	{ "mode-steal", "Steal mode", "interaction" },
	{ "mode-grab", "Grab mode", "interaction" },
	{ "mode-info", "Info mode", "interaction" },
	{ "mode-talk", "Talk mode", "interaction" },
	{ "cast-spell", "Cast a spell", "magic" },
	{ "spellbook", "Spellbook", "magic" },
	{ "recast-spell", "Recast the last spell", "magic" },
	{ "abort-spell", "Abort the spell", "magic" },
	{ "use-magic-item", "Use a magic item", "magic" },
	{ "spellmaker", "Spellmaker", "magic" },
	{ "potion-maker", "Potion maker", "magic" },
	{ "item-maker", "Item maker", "magic" },
	{ "inventory", "Inventory", "interface" },
	{ "character-sheet", "Character sheet", "interface" },
	{ "rest", "Rest", "interface" },
	{ "nameplates", "Nameplates", "interface" },
	{ "travel-map", "Travel map", "interface" },
	{ "transport", "Transport", "interface" },
	{ "quest-journal", "Quest journal", "interface" },
	{ "quest-log", "Quest log", "interface" },
	{ "automap", "Automap", "interface" },
	/* M10 (U10.1): unbound; M and V open the map with ui.map-window unified */
	{ "map", "Map", "interface" },
	{ "held-map", "Held map", "interface" },
	{ "macros", "Macros", "interface" },
	{ "keybindings", "Key bindings", "interface" },
	{ "hud-layout", "HUD layout", "interface" },
	{ "skills", "Skills", "interface" },
	{ "reputation", "Reputation", "interface" },
	{ "achievements", "Achievements", "interface" },
	{ "map-pin", "Map pin here", "interface" },
	{ "sense-pulse", "Dungeon sense", "interaction" },
	{ "follow-road", "Follow the road", "movement" },
	{ "travel-view", "Travel view", "interface" },
	{ "holdings", "Holdings", "interface" },
	{ "call-steed", "Call your steeds", "interaction" },
	{ "loot-codex", "Loot codex", "interface" },
	{ "quick-heal", "Quick heal", "interaction" },
	{ "fletch-arrows", "Fletch arrows", "interaction" },
	{ "delve-board", "Delve board", "interface" },
	{ "fish", "Fish (cast, reel, repeat)", "interaction" },
	{ "professions", "Professions", "interface" },
	{ "materials-bag", "Materials bag", "interface" },
	{ "world-quests", "World quest board", "interface" },
	{ "hunt-board", "Hunt board", "interface" },
	{ "estate", "Estate: properties, businesses, investments", "interface" },
	{ "furniture-move", "Carry furniture (pick up the aimed piece, set it down)", "interaction" },
	{ "survival-use", "Eat or drink", "interaction" },
	{ "camp", "Make camp", "interaction" },
	{ "campfire", "Light a campfire", "interaction" },
	{ "law", "Law and standing", "interface" },
	{ "activities", "Activities of the place", "interface" },
	/* M15 (U15.1): unbound (at the helm the movement keys, Run and Jump
	 * steer, set the sails and drop the anchor) */
	{ "ship-helm", "Take or leave the helm", "movement" },
	/* M23 (U23.4): unbound. Y is not bound. */
	{ "chalk-place", "Place a chalk mark on the dungeon floor", "interface" },
	{ "chalk-remove", "Clear chalk marks at your feet", "interface" },
	{ "ship-anchor", "Drop or weigh the anchor", "movement" },
	{ "ship-sail-raise", "Set more sail", "movement" },
	{ "ship-sail-lower", "Take in sail", "movement" },
	/* M15 (U15.2): unbound (at the helm Crouch fires the side you look
	 * at and Activate alongside throws the grapples) */
	{ "naval-fire-port", "Fire the port broadside", "interaction" },
	{ "naval-fire-starboard", "Fire the starboard broadside", "interaction" },
	{ "naval-grapple", "Throw the grapples", "interaction" },
	/* M15 (U15.3): unbound (go below to the cabin at the helm, or back up) */
	{ "ship-cabin", "Go below to the cabin", "interaction" },
	/* M16 (U16.1): unbound by default (features: online) */
	{ "online", "Online window", "interface" },
	/* M16 (U16.2): unbound by default (features: online) */
	{ "chat", "Type a chat line", "interface" },
	{ "chat-window", "Chat window", "interface" },
	{ "roster", "Players online", "interface" },
	/* M16 (U16.4): unbound by default (features: online) */
	{ "follow", "Follow the party target", "interaction" },
	{ "assist", "Assist the party target", "interaction" },
	{ "multibox-broadcast", "Key broadcast on / off", "interface" },
	/* M18 (U18.1): unbound by default (features: online) */
	{ "trade", "Trade with the nearest player", "interface" },
	/* M18 (U18.2): unbound by default (features: online) */
	{ "crafting-orders", "Crafting orders (the notice board)", "interface" },
	/* M18 (U18.3): unbound by default (online, the realm's holdings) */
	{ "realty", "Realty: the realm's houses, businesses, shares, wagons", "interface" },
	/* M19 (U19.1): unbound by default (features: online) */
	{ "group-finder", "Group finder", "interface" },
	/* M19 (U19.2): unbound by default (features: online) */
	{ "pvp", "PvP window", "interface" },
	/* M19 (U19.4): unbound by default (bigcontent.serpents) */
	{ "harpoon", "Throw a harpoon at the sea serpent", "interaction" },
	/* M21 (U21.2): unbound (the appearance collection, the transmogrifier) */
	{ "collections", "Appearance collection", "interface" },
	{ "transmog", "Transmogrifier", "interface" },
	/* M21 (U21.3): unbound; Shift holds the comparison already, this is the seam for a pad button */
	{ "item-tooltip-compare", "Hold to compare an item tooltip with what is worn", "interface" },
	/* G9: unbound (the perks window: specialisation, perk tree, signature spell, master perks) */
	{ "perks", "Perks", "interface" },
	/* M21 (U21.6): unbound (resurrect a ghost at its corpse or healer) */
	{ "spirit", "Resurrect (a ghost, with death.mode spirit)", "interaction" },
	/* tab targeting: bound while combat.tab-targeting is on (Tab, the right
	 * and side mouse buttons, the pad's stick clicks), else unbound */
	{ "target-next", "Target the next enemy (Shift: previous, Control: a friend)", "combat" },
	{ "target-previous", "Target the previous enemy", "combat" },
	{ "target-friend", "Target the next friend", "combat" },
	{ "target-last", "Target the last target", "combat" },
	{ "clear-target", "Clear the target", "combat" },
	{ "auto-attack", "Auto-attack the target (on / off)", "combat" },
	{ "focus-target", "Focus the target (again: clear the focus)", "combat" },
	{ "target-focus", "Target the focus", "combat" },
	{ "quicksave", "Quicksave", "interface" },
	{ "quickload", "Quickload", "interface" },
	{ "screenshot", "Screenshot", "interface" },
	/* M21 (U21.5): unbound (every spare key is taken; photo mode's own keys are listed in its panel) */
	{ "photo-mode", "Photo mode", "interface" },
	/* G7: the list of the map pins (unbound by default; the pin key is Slash) */
	{ "map-pins", "Map pins list", "interface" },
	{ "console", "Developer console", "interface" },
	{ "pause", "Pause menu", "interface" },
	{ "toggle-camera", "First / third person", "camera" },
	{ "toggle-free-camera", "Free camera", "camera" },
	{ "camera-zoom-in", "Zoom in", "camera" },
	{ "camera-zoom-out", "Zoom out", "camera" },
	{ "action-bar-page-next", "Next action bar page", "action-bars" },
	{ "action-bar-page-previous", "Previous action bar page", "action-bars" },
	{ "ui-click", "Pointer click", "gamepad" },
	{ "ui-right-click", "Pointer right click", "gamepad" },
	{ "ui-middle-click", "Pointer middle click", "gamepad" },
	{ "ui-back", "Back", "gamepad" },
	/* M21 (U21.1): the pad's window navigation (the d-pad moves the focus
	 * ring, the bumpers cycle the tabs; Pointer click confirms) */
	{ "ui-nav-up", "Focus up", "gamepad" },
	{ "ui-nav-down", "Focus down", "gamepad" },
	{ "ui-nav-left", "Focus left", "gamepad" },
	{ "ui-nav-right", "Focus right", "gamepad" },
	{ "ui-tab-previous", "Previous tab", "gamepad" },
	{ "ui-tab-next", "Next tab", "gamepad" },
	/* M21 integration: the item tooltips' comparison held by the pad */
	{ "ui-compare", "Compare an item tooltip (held)", "gamepad" },
	/* gaps (G10, U13.7): unbound (keypad 0, the last spare key, stays the
	 * mods'; the survival page: needs, temperature, the pack) */
	{ "survival-pack", "Survival pack", "interface" },
	/* M22 (U22.3): unbound (a box of a --multibox launch: /box main N,
	 * focus N, next, previous, lineup; chords such as Shift+F1 are fine) */
	{ "box-main-1", "Make box 1 the main box", "interface" },
	{ "box-main-2", "Make box 2 the main box", "interface" },
	{ "box-main-3", "Make box 3 the main box", "interface" },
	{ "box-main-4", "Make box 4 the main box", "interface" },
	{ "box-main-5", "Make box 5 the main box", "interface" },
	{ "box-main-6", "Make box 6 the main box", "interface" },
	{ "box-main-7", "Make box 7 the main box", "interface" },
	{ "box-main-8", "Make box 8 the main box", "interface" },
	{ "box-main-9", "Make box 9 the main box", "interface" },
	{ "box-main-10", "Make box 10 the main box", "interface" },
	{ "box-main-here", "Make this window's box the main box", "interface" },
	{ "box-focus-1", "Focus box 1", "interface" },
	{ "box-focus-2", "Focus box 2", "interface" },
	{ "box-focus-3", "Focus box 3", "interface" },
	{ "box-focus-4", "Focus box 4", "interface" },
	{ "box-focus-5", "Focus box 5", "interface" },
	{ "box-focus-6", "Focus box 6", "interface" },
	{ "box-focus-7", "Focus box 7", "interface" },
	{ "box-focus-8", "Focus box 8", "interface" },
	{ "box-focus-9", "Focus box 9", "interface" },
	{ "box-focus-10", "Focus box 10", "interface" },
	{ "box-focus-next", "Focus the next box", "interface" },
	{ "box-focus-previous", "Focus the previous box", "interface" },
	{ "box-lineup", "Line the boxes up again", "interface" }
};

struct _LfKeyBindings {
	GObject            parent_instance;
	LfConfig          *config;      /* owned */
	LrgBindingCatalog *catalog;     /* owned */
	gulong             config_id;
	gboolean           writing;     /* our own lf_config_set_binding() */
};

G_DEFINE_FINAL_TYPE(LfKeyBindings, lf_key_bindings, G_TYPE_OBJECT)

enum {
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
lf_key_bindings_dispose(GObject *object)
{
	LfKeyBindings *self;

	self = LF_KEY_BINDINGS(object);
	if (self->config_id != 0 && self->config != NULL)
		g_signal_handler_disconnect(self->config, self->config_id);
	self->config_id = 0;
	g_clear_object(&self->catalog);
	g_clear_object(&self->config);
	G_OBJECT_CLASS(lf_key_bindings_parent_class)->dispose(object);
}

static void
lf_key_bindings_class_init(LfKeyBindingsClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_key_bindings_dispose;

	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lf_key_bindings_init(LfKeyBindings *self)
{
	guint i;

	self->catalog = lrg_binding_catalog_new();
	for (i = 0; i < G_N_ELEMENTS(groups); i++)
		lrg_binding_catalog_add_group(self->catalog, groups[i].id, groups[i].label);
}

static void
emit_changed(LfKeyBindings *self)
{
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

/* the configuration's keys of @action into the catalogue */
static void
read_keys(
	LfKeyBindings *self,
	const gchar   *action
){
	lrg_binding_catalog_set_keys(self->catalog, action, lf_config_get_binding(self->config, action));
}

/* the catalogue's keys of @action into the configuration */
static void
write_keys(
	LfKeyBindings *self,
	const gchar   *action
){
	static const gchar *const none[] = { NULL };
	const gchar * const *keys;

	keys = lrg_binding_catalog_get_keys(self->catalog, action);
	self->writing = TRUE;
	lf_config_set_binding(self->config, action, keys != NULL ? keys : none);
	self->writing = FALSE;
}

/* an action the configuration binds that the catalogue lacks goes to "other" */
static void
adopt_config_actions(LfKeyBindings *self)
{
	g_auto(GStrv) names = NULL;
	guint i;

	names = lf_config_list_actions(self->config);
	for (i = 0; names[i] != NULL; i++) {
		if (!lrg_binding_catalog_has_action(self->catalog, names[i]))
			lrg_binding_catalog_add_action(self->catalog, names[i], NULL, "other", NULL,
			                               lf_config_get_binding(self->config, names[i]));
	}
}

static void
on_binding_changed(
	LfConfig    *config,
	const gchar *action,
	gpointer     user_data
){
	LfKeyBindings *self;

	(void)config;
	self = LF_KEY_BINDINGS(user_data);
	if (self->writing || action == NULL)
		return;
	if (lrg_binding_catalog_has_action(self->catalog, action))
		read_keys(self, action);
	else
		adopt_config_actions(self);
	emit_changed(self);
}

LfKeyBindings *
lf_key_bindings_new(LfConfig *config)
{
	LfKeyBindings *self;
	guint bar;
	guint slot;
	guint i;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);

	self = (LfKeyBindings *)g_object_new(LF_TYPE_KEY_BINDINGS, NULL);
	self->config = (LfConfig *)g_object_ref(config);

	/* --- the built-in actions --- */
	for (i = 0; i < G_N_ELEMENTS(actions); i++)
		lrg_binding_catalog_add_action(self->catalog, actions[i].id, actions[i].label, actions[i].group,
		                               NULL, lf_config_get_binding(config, actions[i].id));

	/* --- every slot of every bar --- */
	for (bar = 0; bar < LF_ACTION_BARS_MAX; bar++) {
		for (slot = 0; slot < LF_ACTION_BAR_SLOTS; slot++) {
			g_autofree gchar *id = NULL;
			g_autofree gchar *label = NULL;

			id = lf_action_bars_get_action_name(bar, slot);
			label = g_strdup_printf("Bar %u, button %u", bar + 1, slot + 1);
			lrg_binding_catalog_add_action(self->catalog, id, label, "action-bars", NULL,
			                               lf_config_get_binding(config, id));
		}
	}

	adopt_config_actions(self);
	self->config_id = g_signal_connect(config, "binding-changed", G_CALLBACK(on_binding_changed), self);
	return self;
}

LfKeyBindings *
lf_key_bindings_attach(LfSession *session)
{
	LfKeyBindings *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_key_bindings_get_for_session(session);
	if (self != NULL)
		return self;
	self = lf_key_bindings_new(lf_session_get_config(session));
	g_object_set_data_full(G_OBJECT(session), BINDINGS_DATA_KEY, self, g_object_unref);
	return self;
}

LfKeyBindings *
lf_key_bindings_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfKeyBindings *)g_object_get_data(G_OBJECT(session), BINDINGS_DATA_KEY);
}

gpointer
lf_key_bindings_get_catalog(LfKeyBindings *self)
{
	g_return_val_if_fail(LF_IS_KEY_BINDINGS(self), NULL);
	return self->catalog;
}

gchar **
lf_key_bindings_get_groups(LfKeyBindings *self)
{
	g_return_val_if_fail(LF_IS_KEY_BINDINGS(self), NULL);
	return lrg_binding_catalog_get_groups(self->catalog);
}

const gchar *
lf_key_bindings_get_group_label(
	LfKeyBindings *self,
	const gchar   *group
){
	g_return_val_if_fail(LF_IS_KEY_BINDINGS(self), NULL);
	return group != NULL ? lrg_binding_catalog_get_group_label(self->catalog, group) : NULL;
}

gchar **
lf_key_bindings_get_actions(
	LfKeyBindings *self,
	const gchar   *group
){
	g_return_val_if_fail(LF_IS_KEY_BINDINGS(self), NULL);
	return lrg_binding_catalog_get_actions(self->catalog, group);
}

const gchar *
lf_key_bindings_get_label(
	LfKeyBindings *self,
	const gchar   *action
){
	g_return_val_if_fail(LF_IS_KEY_BINDINGS(self), NULL);
	return action != NULL ? lrg_binding_catalog_get_label(self->catalog, action) : NULL;
}

const gchar * const *
lf_key_bindings_get_keys(
	LfKeyBindings *self,
	const gchar   *action
){
	g_return_val_if_fail(LF_IS_KEY_BINDINGS(self), NULL);
	return action != NULL ? lrg_binding_catalog_get_keys(self->catalog, action) : NULL;
}

gchar **
lf_key_bindings_find_conflicts(
	LfKeyBindings *self,
	const gchar   *key,
	const gchar   *except
){
	g_return_val_if_fail(LF_IS_KEY_BINDINGS(self), NULL);
	g_return_val_if_fail(key != NULL, NULL);
	return lrg_binding_catalog_find_actions(self->catalog, key, except);
}

gboolean
lf_key_bindings_bind(
	LfKeyBindings       *self,
	const gchar         *action,
	guint                slot,
	const gchar         *key,
	LfBindingConflict    policy,
	gchar             ***out_conflicts,
	GError             **error
){
	g_auto(GStrv) conflicts = NULL;
	LfInputDevice device;
	gint code;
	guint i;

	g_return_val_if_fail(LF_IS_KEY_BINDINGS(self), FALSE);

	if (out_conflicts != NULL)
		*out_conflicts = NULL;
	if (action == NULL || !lrg_binding_catalog_has_action(self->catalog, action)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "there is no action '%s' to bind",
		            action != NULL ? action : "");
		return FALSE;
	}
	if (key == NULL || !lf_input_parse_binding(key, &device, &code, NULL)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "'%s' is not a key name", key != NULL ? key : "");
		return FALSE;
	}

	/* --- the catalogue decides, then the configuration follows --- */
	if (!lrg_binding_catalog_bind(self->catalog, action, slot, key, (LrgBindingConflictPolicy)policy,
	                              &conflicts)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s is bound to %s already", key,
		            conflicts != NULL && conflicts[0] != NULL
		                ? lrg_binding_catalog_get_label(self->catalog, conflicts[0]) : "another action");
		if (out_conflicts != NULL)
			*out_conflicts = g_steal_pointer(&conflicts);
		return FALSE;
	}
	write_keys(self, action);
	for (i = 0; conflicts != NULL && conflicts[i] != NULL; i++)
		write_keys(self, conflicts[i]);
	if (out_conflicts != NULL)
		*out_conflicts = g_steal_pointer(&conflicts);
	emit_changed(self);
	return TRUE;
}

gboolean
lf_key_bindings_unbind(
	LfKeyBindings *self,
	const gchar   *action,
	const gchar   *key
){
	g_return_val_if_fail(LF_IS_KEY_BINDINGS(self), FALSE);
	if (action == NULL || !lrg_binding_catalog_unbind(self->catalog, action, key))
		return FALSE;
	write_keys(self, action);
	emit_changed(self);
	return TRUE;
}

static gboolean
valid_action_id(const gchar *id)
{
	const gchar *p;

	if (id == NULL || *id == '\0' || strlen(id) > 64)
		return FALSE;
	for (p = id; *p != '\0'; p++) {
		if (!g_ascii_isalnum(*p) && *p != '-' && *p != '_' && *p != '.')
			return FALSE;
	}
	return TRUE;
}

gboolean
lf_key_bindings_register_action(
	LfKeyBindings        *self,
	const gchar          *action,
	const gchar          *label,
	const gchar          *owner,
	const gchar * const  *keys,
	GError              **error
){
	g_autoptr(GPtrArray) free_keys = NULL;
	guint i;

	g_return_val_if_fail(LF_IS_KEY_BINDINGS(self), FALSE);

	if (!valid_action_id(action)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "an action id is 1 to 64 letters, digits, '-', '_' or '.'");
		return FALSE;
	}
	if (lrg_binding_catalog_has_action(self->catalog, action)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the action '%s' exists already", action);
		return FALSE;
	}

	/* --- a binding the player made before wins; defaults stay off taken keys --- */
	free_keys = g_ptr_array_new_with_free_func(g_free);
	if (lf_config_get_binding(self->config, action) == NULL) {
		for (i = 0; keys != NULL && keys[i] != NULL; i++) {
			g_auto(GStrv) taken = NULL;
			LfInputDevice device;
			gint code;

			if (!lf_input_parse_binding(keys[i], &device, &code, NULL)) {
				g_message("key bindings: %s: '%s' is not a key name", action, keys[i]);
				continue;
			}
			taken = lrg_binding_catalog_find_actions(self->catalog, keys[i], NULL);
			if (taken[0] != NULL) {
				g_message("key bindings: %s: %s is bound to %s, left unbound", action, keys[i], taken[0]);
				continue;
			}
			g_ptr_array_add(free_keys, g_strdup(keys[i]));
		}
	}
	g_ptr_array_add(free_keys, NULL);
	lrg_binding_catalog_add_action(self->catalog, action, label, LF_KEY_BINDINGS_MOD_GROUP, owner,
	                               lf_config_get_binding(self->config, action) != NULL
	                                   ? lf_config_get_binding(self->config, action)
	                                   : (const gchar * const *)free_keys->pdata);
	write_keys(self, action);
	emit_changed(self);
	return TRUE;
}

guint
lf_key_bindings_remove_owner(
	LfKeyBindings *self,
	const gchar   *owner
){
	guint removed;

	g_return_val_if_fail(LF_IS_KEY_BINDINGS(self), 0);
	g_return_val_if_fail(owner != NULL, 0);

	removed = lrg_binding_catalog_remove_owner(self->catalog, owner);
	if (removed > 0)
		emit_changed(self);
	return removed;
}

void
lf_key_bindings_reload(LfKeyBindings *self)
{
	g_auto(GStrv) names = NULL;
	guint i;

	g_return_if_fail(LF_IS_KEY_BINDINGS(self));
	names = lrg_binding_catalog_get_actions(self->catalog, NULL);
	for (i = 0; names[i] != NULL; i++)
		read_keys(self, names[i]);
	adopt_config_actions(self);
	emit_changed(self);
}

/* --- labels --- */

gboolean
lf_key_bindings_key_is_gamepad(const gchar *key)
{
	return key != NULL && g_ascii_strncasecmp(key, "Pad", 3) == 0;
}

gchar *
lf_key_bindings_key_label(const gchar *key)
{
	static const struct {
		const gchar *key;
		const gchar *label;
	} labels[] = {
		{ "Minus", "-" }, { "Equal", "=" }, { "Comma", "," }, { "Period", "." },
		{ "Slash", "/" }, { "Semicolon", ";" }, { "Apostrophe", "'" }, { "Grave", "`" },
		{ "LeftBracket", "[" }, { "RightBracket", "]" }, { "Backslash", "\\" },
		{ "Space", "Spc" }, { "Escape", "Esc" }, { "Enter", "Ent" }, { "Return", "Ent" },
		{ "Tab", "Tab" }, { "Backspace", "BkS" }, { "Insert", "Ins" }, { "Delete", "Del" },
		{ "Home", "Hm" }, { "End", "End" }, { "PageUp", "PgU" }, { "PageDown", "PgD" },
		{ "Up", "Up" }, { "Down", "Dn" }, { "Left", "Lt" }, { "Right", "Rt" },
		{ "LeftShift", "Sh" }, { "RightShift", "RSh" }, { "LeftControl", "Ctl" },
		{ "RightControl", "RCt" }, { "LeftAlt", "Alt" }, { "RightAlt", "RAl" },
		{ "CapsLock", "Cap" }, { "Pause", "Pau" }, { "KPEnter", "KEn" }, { "KPAdd", "K+" },
		{ "KPSubtract", "K-" },
		{ "MouseLeft", "M1" }, { "MouseRight", "M2" }, { "MouseMiddle", "M3" },
		{ "MouseSide", "M4" }, { "MouseExtra", "M5" },
		/* gamepad glyphs */
		{ "PadA", "A" }, { "PadB", "B" }, { "PadX", "X" }, { "PadY", "Y" },
		{ "PadLB", "LB" }, { "PadRB", "RB" }, { "PadLT", "LT" }, { "PadRT", "RT" },
		{ "PadBack", "Bk" }, { "PadGuide", "G" }, { "PadStart", "St" },
		{ "PadLeftStick", "LS" }, { "PadRightStick", "RS" },
		{ "PadUp", "DU" }, { "PadDown", "DD" }, { "PadLeft", "DL" }, { "PadRight", "DR" },
		{ "PadLeftStickUp", "LSU" }, { "PadLeftStickDown", "LSD" },
		{ "PadLeftStickLeft", "LSL" }, { "PadLeftStickRight", "LSR" },
		{ "PadRightStickUp", "RSU" }, { "PadRightStickDown", "RSD" },
		{ "PadRightStickLeft", "RSL" }, { "PadRightStickRight", "RSR" }
	};
	guint i;

	if (key == NULL)
		return g_strdup("");
	/* G7: a chord ("RightShift+1") is its two labels */
	if (strchr(key, '+') != NULL && key[0] != '+' && key[strlen(key) - 1] != '+') {
		g_autofree gchar *first_name = NULL;
		g_autofree gchar *first = NULL;
		g_autofree gchar *second = NULL;
		const gchar *plus;

		plus = strchr(key, '+');
		first_name = g_strndup(key, (gsize)(plus - key));
		first = lf_key_bindings_key_label(first_name);
		second = lf_key_bindings_key_label(plus + 1);
		return g_strdup_printf("%s+%s", first, second);
	}
	for (i = 0; i < G_N_ELEMENTS(labels); i++) {
		if (g_ascii_strcasecmp(labels[i].key, key) == 0)
			return g_strdup(labels[i].label);
	}
	/* KP0 .. KP9, F1 .. F12, letters and digits as they are */
	if (g_ascii_strncasecmp(key, "KP", 2) == 0)
		return g_strdup_printf("K%s", key + 2);
	return g_ascii_strup(key, -1);
}

const gchar *
lf_key_bindings_get_key_for_device(
	LfKeyBindings *self,
	const gchar   *action,
	gboolean       gamepad
){
	const gchar * const *keys;
	guint i;

	g_return_val_if_fail(LF_IS_KEY_BINDINGS(self), NULL);
	keys = action != NULL ? lrg_binding_catalog_get_keys(self->catalog, action) : NULL;
	for (i = 0; keys != NULL && keys[i] != NULL; i++) {
		if (lf_key_bindings_key_is_gamepad(keys[i]) == gamepad)
			return keys[i];
	}
	return NULL;
}
