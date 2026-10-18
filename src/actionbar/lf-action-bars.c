/*
 * lf-action-bars.c - the player's action bars
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The bars are libregnum LrgActionBar objects with a fixed layout: the
 * first has LF_ACTION_BAR_SLOTS slots on LF_ACTION_BAR_MAX_PAGES pages
 * (ui.action-bar-pages says how many the player turns through, so a
 * smaller setting never loses the contents of the other pages), the
 * others one page.  A slot's content is an LrgActionSlot whose kind is
 * an LfActionSlotKind nick and whose id is resolved again every time it
 * is shown or used, so a renamed macro or a re-sorted spellbook still
 * works; the label and icon captured when it was placed show only when
 * the content is gone.
 *
 * Cooldowns: the one cooldown Daggerfall has for these is the cast's
 * recovery (the hand's animation, LF_PLAYER_ACTIONS_CAST_SECONDS) on the
 * category "spell", started by every cast from a slot or a macro; while
 * the session's caster is busy, spell slots are not usable either.
 * Potions and items have none (classic and Daggerfall Unity have none).
 */

#include "librefall.h"
#include "save/lf-save-migrations-private.h"

#include <libregnum.h>
#include <stdlib.h>
#include <string.h>

#define BARS_DATA_KEY  "lf-action-bars"
#define BARS_OWNER     "action-bars"
#define SPELL_CATEGORY "spell"

struct _LfActionBars {
	GObject          parent_instance;

	LfSession       *session;     /* weak pointer */
	LfHookBus       *hooks;       /* owned, nullable */
	LfConfig        *config;      /* owned */
	LrgActionBar    *bars[LF_ACTION_BARS_MAX];
	LfEquipmentSets *sets;
	LrgCooldownSet  *cooldowns;
	GHashTable      *durations;   /* category -> gdouble* (the last start's length) */
	GWeakRef         input;
	GArray          *hook_ids;
	gboolean         bars_loaded;  /* this load's save had the sections */
	gboolean         sets_loaded;
};

static void lf_action_bars_provider_init(LrgActionSlotProviderInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(LfActionBars, lf_action_bars, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LRG_TYPE_ACTION_SLOT_PROVIDER, lf_action_bars_provider_init))

/* ------------------------------------------------------------------ */
/* helpers                                                              */
/* ------------------------------------------------------------------ */

static LfEntity *
player_of(LfActionBars *self)
{
	LfPlayer *player;

	player = self->session != NULL ? lf_session_get_player(self->session) : NULL;
	return player != NULL ? LF_ENTITY(player) : NULL;
}

static LfMacroRunner *
runner_of(LfActionBars *self)
{
	return self->session != NULL ? lf_macro_runner_get_for_session(self->session) : NULL;
}

/* the kind of a slot, FALSE for one of another game */
static gboolean
slot_kind(
	const LrgActionSlot *slot,
	LfActionSlotKind    *out_kind
){
	gint value;

	if (slot == NULL || !lf_enum_from_nick(LF_TYPE_ACTION_SLOT_KIND, lrg_action_slot_get_kind(slot), &value))
		return FALSE;
	*out_kind = (LfActionSlotKind)value;
	return TRUE;
}

static LrgActionBar *
bar_at(
	LfActionBars *self,
	guint         bar
){
	return bar < LF_ACTION_BARS_MAX ? self->bars[bar] : NULL;
}

static guint
config_int(
	LfActionBars *self,
	const gchar  *key
){
	gint value;

	g_object_get(self->config, key, &value, NULL);
	return (guint)MAX(value, 0);
}

/* the icon of a spell, item, set or macro as a name the HUD resolves */
static gchar *
spell_icon(LfEffectBundleSettings *spell)
{
	return g_strdup_printf("spell:%d", spell->icon_index);
}

static gchar *
item_icon(LfItem *item)
{
	gint archive;
	gint record;

	archive = record = 0;
	lf_item_get_inventory_texture(item, &archive, &record);
	if (archive <= 0)
		return NULL;
	return g_strdup_printf("texture:%d/%d/0", archive, record);
}

static void
start_cooldown(
	LfActionBars *self,
	const gchar  *category,
	gdouble       seconds
){
	gdouble *length;

	lrg_cooldown_set_start_category(self->cooldowns, category, seconds);
	length = g_new(gdouble, 1);
	*length = seconds;
	g_hash_table_replace(self->durations, g_strdup(category), length);
}

/* ------------------------------------------------------------------ */
/* the provider                                                         */
/* ------------------------------------------------------------------ */

gdouble
lf_action_bars_get_cooldown(
	LfActionBars *self,
	const gchar  *category,
	gdouble      *out_duration
){
	const gdouble *length;
	gdouble left;

	g_return_val_if_fail(LF_IS_ACTION_BARS(self), 0.0);
	g_return_val_if_fail(category != NULL, 0.0);

	left = lrg_cooldown_set_get_category_remaining(self->cooldowns, category);
	length = (const gdouble *)g_hash_table_lookup(self->durations, category);
	if (out_duration != NULL)
		*out_duration = left > 0.0 && length != NULL ? *length : 0.0;
	return left;
}

static gboolean
provider_query(
	LrgActionSlotProvider *provider,
	const LrgActionSlot   *slot,
	LrgActionSlotState    *state
){
	LfActionBars *self;
	LfActionSlotKind kind;
	LfEntity *player;
	const gchar *id;

	self = LF_ACTION_BARS(provider);
	if (!slot_kind(slot, &kind))
		return FALSE;
	id = lrg_action_slot_get_id(slot);
	player = player_of(self);

	switch (kind) {
	case LF_ACTION_SLOT_KIND_SPELL: {
		LfEffectBundleSettings *spell;

		spell = self->session != NULL ? lf_player_actions_find_spell(self->session, id) : NULL;
		if (spell == NULL) {
			state->available = FALSE;
			state->usable = FALSE;
			break;
		}
		state->cooldown_remaining = lf_action_bars_get_cooldown(self, SPELL_CATEGORY,
		                                                        &state->cooldown_duration);
		state->usable = state->cooldown_remaining <= 0.0 &&
		                lf_player_actions_can_cast(self->session, spell, NULL);
		break;
	}
	case LF_ACTION_SLOT_KIND_ITEM: {
		LfItem *item;

		item = self->session != NULL ? lf_player_actions_find_item(self->session, id) : NULL;
		if (item == NULL) {
			state->available = FALSE;
			state->usable = FALSE;
			state->count = 0;
			break;
		}
		state->count = lf_item_get_stack_count(item);
		state->usable = lf_player_actions_item_is_usable(self->session, item);
		/* M11 (U11.5): the healing supply's cooldown on its slots */
		if (lf_combat_feel_get_for_session(self->session) != NULL) {
			state->cooldown_remaining = lf_combat_feel_get_item_cooldown(
				lf_combat_feel_get_for_session(self->session), item, &state->cooldown_duration);
			if (state->cooldown_remaining > 0.0)
				state->usable = FALSE;
		}
		state->active = player != NULL && lf_entity_get_equipment(player) != NULL &&
		                lf_equip_table_get_slot(lf_entity_get_equipment(player), item) != LF_EQUIP_SLOT_NONE;
		break;
	}
	case LF_ACTION_SLOT_KIND_EQUIPMENT_SET:
		if (lf_equipment_sets_find(self->sets, id) == NULL || player == NULL) {
			state->available = FALSE;
			state->usable = FALSE;
			break;
		}
		state->active = lf_equipment_sets_is_worn(self->sets, id, player);
		state->usable = lf_equipment_sets_count_carried(self->sets, id, player) > 0;
		break;
	case LF_ACTION_SLOT_KIND_MACRO: {
		LfMacroRunner *runner;

		runner = runner_of(self);
		if (runner == NULL || lf_user_macro_book_get(lf_macro_runner_get_book(runner), id) == NULL) {
			state->available = FALSE;
			state->usable = FALSE;
			break;
		}
		state->active = lf_macro_runner_is_running(runner, id);
		break;
	}
	case LF_ACTION_SLOT_KIND_ACTION:
	default: {
		g_autoptr(LfInput) input = NULL;

		input = (LfInput *)g_weak_ref_get(&self->input);
		state->usable = input != NULL && lf_input_has_action(input, id);
		break;
	}
	}
	return TRUE;
}

static gboolean
provider_activate(
	LrgActionSlotProvider  *provider,
	const LrgActionSlot    *slot,
	GError                **error
){
	LfActionBars *self;
	LfActionSlotKind kind;
	LfEntity *player;
	const gchar *id;

	self = LF_ACTION_BARS(provider);
	if (!slot_kind(slot, &kind) || self->session == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "This button does nothing here.");
		return FALSE;
	}
	id = lrg_action_slot_get_id(slot);
	player = player_of(self);

	switch (kind) {
	case LF_ACTION_SLOT_KIND_SPELL: {
		LfEffectBundleSettings *spell;

		spell = lf_player_actions_find_spell(self->session, id);
		if (spell == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "You no longer know %s.", id);
			return FALSE;
		}
		if (lf_action_bars_get_cooldown(self, SPELL_CATEGORY, NULL) > 0.0) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You are still casting.");
			return FALSE;
		}
		if (!lf_player_actions_cast_spell(self->session, spell, error))
			return FALSE;
		lf_action_bars_note_cast(self);
		return TRUE;
	}
	case LF_ACTION_SLOT_KIND_ITEM: {
		LfItem *item;

		item = lf_player_actions_find_item(self->session, id);
		if (item == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "You no longer carry %s.",
			            lrg_action_slot_get_label(slot) != NULL ? lrg_action_slot_get_label(slot) : "that");
			return FALSE;
		}
		return lf_player_actions_use_item(self->session, item, error) != NULL;
	}
	case LF_ACTION_SLOT_KIND_EQUIPMENT_SET:
		if (player == NULL ||
		    !lf_equipment_sets_equip(self->sets, id, player, NULL, NULL, error))
			return FALSE;
		lf_player_actions_notify_inventory(self->session, "equip-set", NULL);
		return TRUE;
	case LF_ACTION_SLOT_KIND_MACRO: {
		LfMacroRunner *runner;

		runner = runner_of(self);
		if (runner == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Macros cannot run here.");
			return FALSE;
		}
		/* the slot of a running macro stops it (a fishing loop's off switch) */
		if (lf_macro_runner_is_running(runner, id)) {
			lf_macro_runner_stop(runner, id);
			return TRUE;
		}
		return lf_macro_runner_run(runner, id, error) != 0;
	}
	case LF_ACTION_SLOT_KIND_ACTION:
	default:
		return lf_action_bars_do_action(self, id, error);
	}
}

static void
lf_action_bars_provider_init(LrgActionSlotProviderInterface *iface)
{
	iface->query = provider_query;
	iface->activate = provider_activate;
}

/* ------------------------------------------------------------------ */
/* the object                                                           */
/* ------------------------------------------------------------------ */

static void
lf_action_bars_dispose(GObject *object)
{
	LfActionBars *self;
	guint i;

	self = LF_ACTION_BARS(object);
	if (self->hooks != NULL) {
		for (i = 0; i < self->hook_ids->len; i++)
			lf_hook_bus_disconnect(self->hooks, g_array_index(self->hook_ids, guint, i));
		g_array_set_size(self->hook_ids, 0);
	}
	g_clear_object(&self->hooks);
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	G_OBJECT_CLASS(lf_action_bars_parent_class)->dispose(object);
}

static void
lf_action_bars_finalize(GObject *object)
{
	LfActionBars *self;
	guint i;

	self = LF_ACTION_BARS(object);
	for (i = 0; i < LF_ACTION_BARS_MAX; i++)
		g_clear_object(&self->bars[i]);
	g_clear_object(&self->sets);
	g_clear_object(&self->cooldowns);
	g_clear_object(&self->config);
	g_hash_table_unref(self->durations);
	g_weak_ref_clear(&self->input);
	g_array_unref(self->hook_ids);
	G_OBJECT_CLASS(lf_action_bars_parent_class)->finalize(object);
}

static void
lf_action_bars_class_init(LfActionBarsClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_action_bars_dispose;
	object_class->finalize = lf_action_bars_finalize;
}

static void
lf_action_bars_init(LfActionBars *self)
{
	guint i;

	for (i = 0; i < LF_ACTION_BARS_MAX; i++) {
		g_autofree gchar *name = g_strdup_printf("bar-%u", i + 1);

		self->bars[i] = lrg_action_bar_new(name, LF_ACTION_BAR_SLOTS, i == 0 ? LF_ACTION_BAR_MAX_PAGES : 1);
	}
	self->sets = lf_equipment_sets_new();
	self->cooldowns = lrg_cooldown_set_new();
	self->durations = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	self->hook_ids = g_array_new(FALSE, FALSE, sizeof(guint));
	g_weak_ref_init(&self->input, NULL);
}

LfEquipmentSets *
lf_action_bars_get_equipment_sets(LfActionBars *self)
{
	g_return_val_if_fail(LF_IS_ACTION_BARS(self), NULL);
	return self->sets;
}

gpointer
lf_action_bars_get_bar(
	LfActionBars *self,
	guint         bar
){
	g_return_val_if_fail(LF_IS_ACTION_BARS(self), NULL);
	return bar_at(self, bar);
}

gboolean
lf_action_bars_get_enabled(LfActionBars *self)
{
	g_return_val_if_fail(LF_IS_ACTION_BARS(self), FALSE);
	/* M8 (U8.4): ui.modern-hud turns the bars on too */
	return lf_config_get_hud_piece(self->config, "ui-action-bars");
}

guint
lf_action_bars_get_count(LfActionBars *self)
{
	g_return_val_if_fail(LF_IS_ACTION_BARS(self), 0);
	return CLAMP(config_int(self, "ui-action-bar-count"), 1, LF_ACTION_BARS_MAX);
}

gboolean
lf_action_bars_is_shown(
	LfActionBars *self,
	guint         bar
){
	g_autofree gchar *shown = NULL;
	g_auto(GStrv) parts = NULL;
	guint i;

	g_return_val_if_fail(LF_IS_ACTION_BARS(self), FALSE);
	if (!lf_action_bars_get_enabled(self) || bar >= lf_action_bars_get_count(self))
		return FALSE;
	g_object_get(self->config, "ui-action-bar-shown", &shown, NULL);
	if (shown == NULL)
		return FALSE;
	parts = g_strsplit(shown, ",", -1);
	for (i = 0; parts[i] != NULL; i++) {
		guint64 number;

		g_strstrip(parts[i]);
		if (g_ascii_string_to_unsigned(parts[i], 10, 1, LF_ACTION_BARS_MAX, &number, NULL) &&
		    number == bar + 1)
			return TRUE;
	}
	return FALSE;
}

gchar *
lf_action_bars_get_action_name(
	guint bar,
	guint index
){
	return g_strdup_printf("action-bar-%u-%u", bar + 1, index + 1);
}

gboolean
lf_action_bars_parse_action_name(
	const gchar *action,
	guint       *out_bar,
	guint       *out_index
){
	g_auto(GStrv) parts = NULL;
	guint64 bar;
	guint64 index;

	if (action == NULL || !g_str_has_prefix(action, "action-bar-"))
		return FALSE;
	parts = g_strsplit(action + strlen("action-bar-"), "-", -1);
	if (g_strv_length(parts) != 2 ||
	    !g_ascii_string_to_unsigned(parts[0], 10, 1, LF_ACTION_BARS_MAX, &bar, NULL) ||
	    !g_ascii_string_to_unsigned(parts[1], 10, 1, LF_ACTION_BAR_SLOTS, &index, NULL))
		return FALSE;
	if (out_bar != NULL)
		*out_bar = (guint)bar - 1;
	if (out_index != NULL)
		*out_index = (guint)index - 1;
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* contents                                                             */
/* ------------------------------------------------------------------ */

gboolean
lf_action_bars_place(
	LfActionBars      *self,
	guint              bar,
	guint              index,
	LfActionSlotKind   kind,
	const gchar       *id,
	GError           **error
){
	g_autoptr(LrgActionSlot) slot = NULL;
	g_autofree gchar *canonical = NULL;
	g_autofree gchar *label = NULL;
	g_autofree gchar *icon = NULL;
	LrgActionBar *target;
	const gchar *nick;

	g_return_val_if_fail(LF_IS_ACTION_BARS(self), FALSE);

	target = bar_at(self, bar);
	if (target == NULL || index >= LF_ACTION_BAR_SLOTS) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "there is no slot %u on bar %u", index + 1, bar + 1);
		return FALSE;
	}
	if (id == NULL || *id == '\0' || self->session == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "nothing to put on the bar");
		return FALSE;
	}

	/* --- the content must exist; its id, label and icon now --- */
	switch (kind) {
	case LF_ACTION_SLOT_KIND_SPELL: {
		LfEffectBundleSettings *spell;

		spell = lf_player_actions_find_spell(self->session, id);
		if (spell == NULL || spell->name == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "the spellbook has no spell '%s'", id);
			return FALSE;
		}
		canonical = g_strdup(spell->name);
		label = g_strdup(spell->name);
		icon = spell_icon(spell);
		break;
	}
	case LF_ACTION_SLOT_KIND_ITEM: {
		LfItem *item;

		item = lf_player_actions_find_item(self->session, id);
		if (item == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "the player carries no item '%s'", id);
			return FALSE;
		}
		canonical = g_strdup_printf("%" G_GUINT64_FORMAT, lf_item_get_uid(item));
		label = lf_item_get_name(item);
		icon = item_icon(item);
		break;
	}
	case LF_ACTION_SLOT_KIND_EQUIPMENT_SET: {
		LfEquipmentSet *set;

		set = lf_equipment_sets_find(self->sets, id);
		if (set == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "there is no equipment set '%s'", id);
			return FALSE;
		}
		canonical = g_strdup(lf_equipment_set_get_name(set));
		label = g_strdup(lf_equipment_set_get_name(set));
		icon = g_strdup(lf_equipment_set_get_icon(set));
		break;
	}
	case LF_ACTION_SLOT_KIND_MACRO: {
		LfUserMacroBook *book;
		LfUserMacro *macro;

		book = runner_of(self) != NULL ? lf_macro_runner_get_book(runner_of(self)) : NULL;
		macro = book != NULL ? lf_user_macro_book_get(book, id) : NULL;
		if (macro == NULL && book != NULL)
			macro = lf_user_macro_book_find(book, id);
		if (macro == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "there is no macro '%s'", id);
			return FALSE;
		}
		canonical = g_strdup(lf_user_macro_get_id(macro));
		label = g_strdup(lf_user_macro_get_name(macro));
		icon = g_strdup(lf_user_macro_get_icon(macro));
		break;
	}
	case LF_ACTION_SLOT_KIND_ACTION:
	default: {
		LfKeyBindings *bindings;

		bindings = lf_key_bindings_get_for_session(self->session);
		if (lf_config_get_binding(self->config, id) == NULL &&
		    (bindings == NULL || lf_key_bindings_get_label(bindings, id) == NULL)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "there is no action '%s'", id);
			return FALSE;
		}
		/* an action bar's own key on a bar would call itself */
		if (lf_action_bars_parse_action_name(id, NULL, NULL)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "an action bar button cannot hold another");
			return FALSE;
		}
		canonical = g_strdup(id);
		label = g_strdup(bindings != NULL && lf_key_bindings_get_label(bindings, id) != NULL
		                     ? lf_key_bindings_get_label(bindings, id) : id);
		break;
	}
	}
	nick = lf_enum_to_nick(LF_TYPE_ACTION_SLOT_KIND, (gint)kind);
	slot = lrg_action_slot_new(nick, canonical, label, icon);
	return lrg_action_bar_set_slot(target, index, slot);
}

gboolean
lf_action_bars_clear_slot(
	LfActionBars *self,
	guint         bar,
	guint         index
){
	LrgActionBar *target;

	g_return_val_if_fail(LF_IS_ACTION_BARS(self), FALSE);
	target = bar_at(self, bar);
	if (target == NULL || lrg_action_bar_get_slot(target, index) == NULL)
		return FALSE;
	return lrg_action_bar_set_slot(target, index, NULL);
}

gboolean
lf_action_bars_move(
	LfActionBars *self,
	guint         from_bar,
	guint         from_index,
	guint         to_bar,
	guint         to_index
){
	g_autoptr(LrgActionSlot) from = NULL;
	g_autoptr(LrgActionSlot) to = NULL;
	LrgActionBar *a;
	LrgActionBar *b;

	g_return_val_if_fail(LF_IS_ACTION_BARS(self), FALSE);
	a = bar_at(self, from_bar);
	b = bar_at(self, to_bar);
	if (a == NULL || b == NULL || from_index >= LF_ACTION_BAR_SLOTS || to_index >= LF_ACTION_BAR_SLOTS)
		return FALSE;
	if (a == b)
		return lrg_action_bar_swap_slots(a, from_index, to_index);
	if (lrg_action_bar_get_slot(a, from_index) != NULL)
		from = lrg_action_slot_ref(lrg_action_bar_get_slot(a, from_index));
	if (lrg_action_bar_get_slot(b, to_index) != NULL)
		to = lrg_action_slot_ref(lrg_action_bar_get_slot(b, to_index));
	lrg_action_bar_set_slot(b, to_index, from);
	lrg_action_bar_set_slot(a, from_index, to);
	return TRUE;
}

const gchar *
lf_action_bars_get_kind(
	LfActionBars     *self,
	guint             bar,
	guint             index,
	LfActionSlotKind *out_kind
){
	LrgActionSlot *slot;
	LrgActionBar *target;
	LfActionSlotKind kind;

	g_return_val_if_fail(LF_IS_ACTION_BARS(self), NULL);
	target = bar_at(self, bar);
	slot = target != NULL ? lrg_action_bar_get_slot(target, index) : NULL;
	if (slot == NULL || !slot_kind(slot, &kind))
		return NULL;
	if (out_kind != NULL)
		*out_kind = kind;
	return lrg_action_slot_get_id(slot);
}

gchar *
lf_action_bars_describe(
	LfActionBars  *self,
	guint          bar,
	guint          index,
	gchar        **out_icon
){
	LrgActionSlot *slot;
	LrgActionBar *target;
	LfActionSlotKind kind;
	gchar *label;
	gchar *icon;
	const gchar *id;

	g_return_val_if_fail(LF_IS_ACTION_BARS(self), NULL);

	if (out_icon != NULL)
		*out_icon = NULL;
	target = bar_at(self, bar);
	slot = target != NULL ? lrg_action_bar_get_slot(target, index) : NULL;
	if (slot == NULL)
		return NULL;
	label = NULL;
	icon = NULL;
	id = lrg_action_slot_get_id(slot);
	if (slot_kind(slot, &kind) && self->session != NULL) {
		switch (kind) {
		case LF_ACTION_SLOT_KIND_SPELL: {
			LfEffectBundleSettings *spell;

			spell = lf_player_actions_find_spell(self->session, id);
			if (spell != NULL) {
				label = g_strdup(spell->name);
				icon = spell_icon(spell);
			}
			break;
		}
		case LF_ACTION_SLOT_KIND_ITEM: {
			LfItem *item;

			item = lf_player_actions_find_item(self->session, id);
			if (item != NULL) {
				label = lf_item_get_name(item);
				icon = item_icon(item);
			}
			break;
		}
		case LF_ACTION_SLOT_KIND_EQUIPMENT_SET: {
			LfEquipmentSet *set;

			set = lf_equipment_sets_find(self->sets, id);
			if (set != NULL) {
				label = g_strdup(lf_equipment_set_get_name(set));
				icon = g_strdup(lf_equipment_set_get_icon(set));
			}
			break;
		}
		case LF_ACTION_SLOT_KIND_MACRO: {
			LfUserMacro *macro;

			macro = runner_of(self) != NULL
			            ? lf_user_macro_book_get(lf_macro_runner_get_book(runner_of(self)), id) : NULL;
			if (macro != NULL) {
				label = g_strdup(lf_user_macro_get_name(macro));
				icon = g_strdup(lf_user_macro_get_icon(macro));
			}
			break;
		}
		case LF_ACTION_SLOT_KIND_ACTION:
		default: {
			LfKeyBindings *bindings;

			bindings = lf_key_bindings_get_for_session(self->session);
			if (bindings != NULL && lf_key_bindings_get_label(bindings, id) != NULL)
				label = g_strdup(lf_key_bindings_get_label(bindings, id));
			break;
		}
		}
	}
	/* the content is gone: what was kept when it was placed */
	if (label == NULL)
		label = g_strdup(lrg_action_slot_get_label(slot) != NULL ? lrg_action_slot_get_label(slot) : id);
	if (icon == NULL && lrg_action_slot_get_icon(slot) != NULL)
		icon = g_strdup(lrg_action_slot_get_icon(slot));
	if (out_icon != NULL)
		*out_icon = icon;
	else
		g_free(icon);
	return label;
}

gboolean
lf_action_bars_query(
	LfActionBars *self,
	guint         bar,
	guint         index,
	gpointer      out_state
){
	LrgActionBar *target;

	g_return_val_if_fail(LF_IS_ACTION_BARS(self), FALSE);
	g_return_val_if_fail(out_state != NULL, FALSE);

	target = bar_at(self, bar);
	if (target == NULL) {
		lrg_action_slot_state_init((LrgActionSlotState *)out_state);
		return FALSE;
	}
	return lrg_action_bar_query(target, index, LRG_ACTION_SLOT_PROVIDER(self), (LrgActionSlotState *)out_state);
}

gboolean
lf_action_bars_use(
	LfActionBars  *self,
	guint          bar,
	guint          index,
	GError       **error
){
	LrgActionSlot *slot;
	LrgActionBar *target;

	g_return_val_if_fail(LF_IS_ACTION_BARS(self), FALSE);

	target = bar_at(self, bar);
	slot = target != NULL ? lrg_action_bar_get_slot(target, index) : NULL;
	if (slot == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "the button is empty");
		return FALSE;
	}

	/* --- a mod may say no --- */
	if (self->hooks != NULL) {
		g_autoptr(LfHookEvent) event = NULL;

		event = lf_hook_event_new(LF_HOOK_ACTION_USED);
		lf_hook_event_set_int(event, "bar", (gint64)bar + 1);
		lf_hook_event_set_int(event, "slot", (gint64)index + 1);
		lf_hook_event_set_string(event, "kind", lrg_action_slot_get_kind(slot));
		lf_hook_event_set_string(event, "id", lrg_action_slot_get_id(slot));
		if (!lf_hook_bus_emit(self->hooks, event)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "That cannot be used now.");
			return FALSE;
		}
	}
	return lrg_action_bar_activate(target, index, LRG_ACTION_SLOT_PROVIDER(self), error);
}

guint
lf_action_bars_turn_page(
	LfActionBars *self,
	guint         bar,
	gboolean      forward
){
	LrgActionBar *target;
	guint pages;
	guint page;

	g_return_val_if_fail(LF_IS_ACTION_BARS(self), 0);
	target = bar_at(self, bar);
	if (target == NULL)
		return 0;
	/* the first bar turns through ui.action-bar-pages of its pages */
	pages = bar == 0 ? CLAMP(config_int(self, "ui-action-bar-pages"), 1, LF_ACTION_BAR_MAX_PAGES)
	                 : lrg_action_bar_get_page_count(target);
	page = MIN(lrg_action_bar_get_page(target), pages - 1);
	page = forward ? (page + 1) % pages : (page + pages - 1) % pages;
	lrg_action_bar_set_page(target, page);
	return page;
}

gboolean
lf_action_bars_handle_action(
	LfActionBars *self,
	const gchar  *action
){
	guint bar;
	guint index;

	g_return_val_if_fail(LF_IS_ACTION_BARS(self), FALSE);
	if (action == NULL || !lf_action_bars_get_enabled(self))
		return FALSE;
	if (strcmp(action, "action-bar-page-next") == 0) {
		lf_action_bars_turn_page(self, 0, TRUE);
		return TRUE;
	}
	if (strcmp(action, "action-bar-page-previous") == 0) {
		lf_action_bars_turn_page(self, 0, FALSE);
		return TRUE;
	}
	if (!lf_action_bars_parse_action_name(action, &bar, &index) || bar >= lf_action_bars_get_count(self))
		return FALSE;
	{
		g_autoptr(GError) error = NULL;

		/* an empty button does nothing; a refusal goes to the message line */
		if (lrg_action_bar_get_slot(self->bars[bar], index) != NULL &&
		    !lf_action_bars_use(self, bar, index, &error) && self->session != NULL)
			lf_session_post_message(self->session, error->message);
	}
	return TRUE;
}

void
lf_action_bars_note_cast(LfActionBars *self)
{
	g_return_if_fail(LF_IS_ACTION_BARS(self));
	start_cooldown(self, SPELL_CATEGORY, LF_PLAYER_ACTIONS_CAST_SECONDS);
}

gboolean
lf_action_bars_do_action(
	LfActionBars  *self,
	const gchar   *action,
	GError       **error
){
	g_autoptr(LfInput) input = NULL;

	g_return_val_if_fail(LF_IS_ACTION_BARS(self), FALSE);

	input = (LfInput *)g_weak_ref_get(&self->input);
	if (input == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "That needs the game window.");
		return FALSE;
	}
	if (action == NULL || lf_action_bars_parse_action_name(action, NULL, NULL) ||
	    !lf_input_trigger(input, action)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "There is no action '%s'.",
		            action != NULL ? action : "");
		return FALSE;
	}
	return TRUE;
}

void
lf_action_bars_update(
	LfActionBars *self,
	gdouble       delta
){
	g_return_if_fail(LF_IS_ACTION_BARS(self));
	lrg_cooldown_set_tick(self->cooldowns, delta);
}

void
lf_action_bars_set_input(
	LfActionBars *self,
	LfInput      *input
){
	g_return_if_fail(LF_IS_ACTION_BARS(self));
	g_return_if_fail(input == NULL || LF_IS_INPUT(input));
	g_weak_ref_set(&self->input, input);
}

void
lf_action_bars_reset(LfActionBars *self)
{
	guint i;

	g_return_if_fail(LF_IS_ACTION_BARS(self));
	for (i = 0; i < LF_ACTION_BARS_MAX; i++) {
		lrg_action_bar_clear(self->bars[i]);
		lrg_action_bar_set_page(self->bars[i], 0);
	}
	lf_equipment_sets_clear(self->sets);
	lrg_cooldown_set_clear(self->cooldowns);
	g_hash_table_remove_all(self->durations);
}

/* ------------------------------------------------------------------ */
/* saving                                                               */
/* ------------------------------------------------------------------ */

GVariant *
lf_action_bars_save_state(LfActionBars *self)
{
	GVariantBuilder bars;
	guint i;

	g_return_val_if_fail(LF_IS_ACTION_BARS(self), NULL);

	g_variant_builder_init(&bars, G_VARIANT_TYPE("a" LRG_ACTION_BAR_VARIANT_TYPE));
	for (i = 0; i < LF_ACTION_BARS_MAX; i++)
		g_variant_builder_add_value(&bars, lrg_action_bar_to_variant(self->bars[i]));
	return g_variant_ref_sink(g_variant_builder_end(&bars));
}

gboolean
lf_action_bars_restore_state(
	LfActionBars  *self,
	GVariant      *state,
	GError       **error
){
	LrgActionBar *staged[LF_ACTION_BARS_MAX];
	gsize count;
	guint i;

	g_return_val_if_fail(LF_IS_ACTION_BARS(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE("a" LRG_ACTION_BAR_VARIANT_TYPE))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "action bars: expected a%s, got %s",
		            LRG_ACTION_BAR_VARIANT_TYPE, g_variant_get_type_string(state));
		return FALSE;
	}
	count = g_variant_n_children(state);
	if (count > LF_ACTION_BARS_MAX) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "action bars: %" G_GSIZE_FORMAT " bars", count);
		return FALSE;
	}

	/* --- every bar staged first: a bad one changes nothing --- */
	memset(staged, 0, sizeof(staged));
	for (i = 0; i < count; i++) {
		g_autoptr(GVariant) bar = NULL;
		g_autoptr(GError) local = NULL;

		bar = g_variant_get_child_value(state, i);
		staged[i] = lrg_action_bar_new(NULL, LF_ACTION_BAR_SLOTS, 1);
		if (!lrg_action_bar_restore(staged[i], bar, &local)) {
			guint k;

			for (k = 0; k <= i; k++)
				g_clear_object(&staged[k]);
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "action bar %u: %s", i + 1, local->message);
			return FALSE;
		}
	}

	/* --- apply, in the fixed layout (what does not fit is dropped) --- */
	for (i = 0; i < LF_ACTION_BARS_MAX; i++) {
		g_autoptr(GVariant) value = NULL;

		lrg_action_bar_clear(self->bars[i]);
		lrg_action_bar_set_page(self->bars[i], 0);
		if (staged[i] == NULL)
			continue;
		lrg_action_bar_resize(staged[i], LF_ACTION_BAR_SLOTS, i == 0 ? LF_ACTION_BAR_MAX_PAGES : 1);
		value = g_variant_ref_sink(lrg_action_bar_to_variant(staged[i]));
		lrg_action_bar_restore(self->bars[i], value, NULL);
		g_clear_object(&staged[i]);
	}
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* attached to a session                                                */
/* ------------------------------------------------------------------ */

static GVariant *
bars_save(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_action_bars_save_state(LF_ACTION_BARS(user_data));
}

static gboolean
bars_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GError) local = NULL;

	(void)error;
	LF_ACTION_BARS(user_data)->bars_loaded = TRUE;
	/* a broken section costs the bars, never the character */
	if (!lf_action_bars_restore_state(LF_ACTION_BARS(user_data), state, &local))
		g_message("action bars: save section skipped: %s", local->message);
	return TRUE;
}

static GVariant *
sets_save(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_equipment_sets_save_state(LF_ACTION_BARS(user_data)->sets);
}

static gboolean
sets_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GError) local = NULL;

	(void)error;
	LF_ACTION_BARS(user_data)->sets_loaded = TRUE;
	if (!lf_equipment_sets_restore_state(LF_ACTION_BARS(user_data)->sets, state, &local))
		g_message("equipment sets: save section skipped: %s", local->message);
	return TRUE;
}

static gboolean
on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	lf_action_bars_update(LF_ACTION_BARS(user_data), lf_hook_event_get_double(event, "delta", 0.0));
	return FALSE;
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_action_bars_reset(LF_ACTION_BARS(user_data));
	return FALSE;
}

/*
 * on_load:
 * After every section: a save without the bars (older than U8.3, or of
 * another build) belongs to a character without any, not to the one
 * played before the load.
 */
static gboolean
on_load(
	LfHookEvent *event,
	gpointer     user_data
){
	LfActionBars *self;
	guint i;

	(void)event;
	self = LF_ACTION_BARS(user_data);
	if (!self->bars_loaded) {
		for (i = 0; i < LF_ACTION_BARS_MAX; i++) {
			lrg_action_bar_clear(self->bars[i]);
			lrg_action_bar_set_page(self->bars[i], 0);
		}
	}
	if (!self->sets_loaded)
		lf_equipment_sets_clear(self->sets);
	lrg_cooldown_set_clear(self->cooldowns);
	self->bars_loaded = self->sets_loaded = FALSE;
	return FALSE;
}

static void
connect_hook(
	LfActionBars *self,
	LfHookPoint   point,
	LfHookFunc    func,
	gint          priority
){
	guint id;

	id = lf_hook_bus_connect_full(self->hooks, point, BARS_OWNER, func, self, NULL, priority);
	g_array_append_val(self->hook_ids, id);
}

LfActionBars *
lf_action_bars_attach(LfSession *session)
{
	LfActionBars *self;
	LfSaveGame *save;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_action_bars_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfActionBars *)g_object_new(LF_TYPE_ACTION_BARS, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	self->config = (LfConfig *)g_object_ref(lf_session_get_config(session));
	g_object_set_data_full(G_OBJECT(session), BARS_DATA_KEY, self, g_object_unref);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		connect_hook(self, LF_HOOK_POST_UPDATE, on_post_update, 0);
		connect_hook(self, LF_HOOK_NEW_GAME, on_new_game, -95);
		connect_hook(self, LF_HOOK_LOAD, on_load, LF_HOOK_PRIORITY_EARLY);
	}
	save = lf_session_get_save_game(session);
	if (save != NULL) {
		lf_save_game_register_section(save, LF_ACTION_BARS_SAVE_SECTION, LF_SAVE_VERSION_ACTION_BARS,
		                              bars_save, bars_load, g_object_ref(self), g_object_unref);
		lf_save_game_register_section(save, LF_EQUIPMENT_SETS_SAVE_SECTION, LF_SAVE_VERSION_EQUIPMENT_SETS,
		                              sets_save, sets_load, g_object_ref(self), g_object_unref);
	}
	return self;
}

LfActionBars *
lf_action_bars_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfActionBars *)g_object_get_data(G_OBJECT(session), BARS_DATA_KEY);
}
