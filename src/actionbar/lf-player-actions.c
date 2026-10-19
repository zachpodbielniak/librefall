/*
 * lf-player-actions.c - what the player's action bars and macros do
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The same steps the spellbook window (pick, then the attack's cast)
 * and the inventory window's "use" take, so a bar button or a macro
 * line follows every rule the windows follow: costs and silence in the
 * effect manager, one cast at a time in the session's caster, potions
 * and powers through lf_potion_drink() / lf_enchant_use_item().
 */

#include "librefall.h"

#include <stdlib.h>
#include <string.h>

/* a lycanthrope's shape spell costs nothing (the spellbook's rule; the
 * tag of lf-ui-magic-private.h / lf-effects-c-private.h) */
#define LYCANTHROPE_TAG "lycanthrope"

static LfEntity *
player_of(LfSession *session)
{
	LfPlayer *player;

	player = session != NULL ? lf_session_get_player(session) : NULL;
	return player != NULL ? LF_ENTITY(player) : NULL;
}

LfEffectBundleSettings *
lf_player_actions_find_spell(
	LfSession   *session,
	const gchar *name
){
	LfSpellbook *book;
	LfEntity *player;
	gint index;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	if (name == NULL)
		return NULL;
	player = player_of(session);
	book = player != NULL ? lf_entity_get_spellbook(player) : NULL;
	if (book == NULL)
		return NULL;
	if (name[0] == '#' && g_ascii_isdigit(name[1])) {
		guint64 n;

		if (!g_ascii_string_to_unsigned(name + 1, 10, 0, G_MAXUINT, &n, NULL))
			return NULL;
		return lf_spellbook_get_spell(book, (guint)n);
	}
	index = lf_spellbook_find(book, name);
	return index >= 0 ? lf_spellbook_get_spell(book, (guint)index) : NULL;
}

static gboolean
spell_is_free(LfEffectBundleSettings *spell)
{
	return g_strcmp0(spell->tag, LYCANTHROPE_TAG) == 0;
}

gint
lf_player_actions_get_spell_cost(
	LfSession              *session,
	LfEffectBundleSettings *spell
){
	LfEffectManager *effects;
	LfEntity *player;
	gint points;

	g_return_val_if_fail(LF_IS_SESSION(session), -1);
	g_return_val_if_fail(spell != NULL, -1);

	player = player_of(session);
	effects = player != NULL ? lf_entity_get_effects(player) : NULL;
	if (effects == NULL)
		return -1;
	if (spell_is_free(spell))
		return 0;
	points = 0;
	lf_magic_total_costs(lf_effect_manager_get_registry(effects), spell, player, NULL, &points);
	return points;
}

gboolean
lf_player_actions_can_cast(
	LfSession               *session,
	LfEffectBundleSettings  *spell,
	GError                 **error
){
	LfEntity *player;
	gboolean unlimited;
	gint cost;

	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(spell != NULL, FALSE);

	player = player_of(session);
	if (player == NULL || lf_session_is_player_dead(session) || lf_spirit_session_is_ghost(session)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You cannot cast now.");
		return FALSE;
	}
	if (lf_session_get_spell_cast(session) != NULL &&
	    lf_spell_cast_is_casting(lf_session_get_spell_cast(session))) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You are still casting.");
		return FALSE;
	}
	cost = lf_player_actions_get_spell_cost(session, spell);
	unlimited = FALSE;
	g_object_get(lf_session_get_config(session), "debug-unlimited-magicka", &unlimited, NULL);
	if (LF_IS_PLAYER(player) && lf_player_get_god_mode(LF_PLAYER(player)))
		unlimited = TRUE;
	if (!unlimited && cost > lf_entity_get_magicka(player)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You do not have the spell points.");
		return FALSE;
	}
	return TRUE;
}

gboolean
lf_player_actions_cast_spell(
	LfSession               *session,
	LfEffectBundleSettings  *spell,
	GError                 **error
){
	g_autoptr(GError) refused = NULL;
	LfEffectManager *effects;
	LfEntity *player;

	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(spell != NULL, FALSE);

	if (!lf_player_actions_can_cast(session, spell, error))
		return FALSE;
	player = player_of(session);
	effects = lf_entity_get_effects(player);
	if (effects == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You cannot cast now.");
		return FALSE;
	}

	/* --- ready it, then cast it as the attack would --- */
	if (!lf_effect_manager_set_ready_spell(effects, spell, spell_is_free(spell), &refused)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s", refused->message);
		return FALSE;
	}
	if (!lf_effect_manager_cast_ready_spell(effects, &refused)) {
		/* nothing stays readied behind the player's back */
		lf_effect_manager_abort_ready_spell(effects);
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s", refused->message);
		return FALSE;
	}
	return TRUE;
}

LfItem *
lf_player_actions_find_item(
	LfSession   *session,
	const gchar *what
){
	LfItemCollection *items;
	LfEntity *player;
	const gchar *digits;
	guint i;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	player = player_of(session);
	items = player != NULL ? lf_entity_get_items(player) : NULL;
	if (items == NULL || what == NULL || *what == '\0')
		return NULL;

	/* --- a stable id --- */
	digits = what[0] == '#' ? what + 1 : what;
	if (*digits != '\0' && strspn(digits, "0123456789") == strlen(digits)) {
		guint64 uid;

		if (g_ascii_string_to_unsigned(digits, 10, 1, G_MAXUINT64, &uid, NULL))
			return lf_item_collection_find(items, uid);
		return NULL;
	}

	/* --- a name --- */
	for (i = 0; i < lf_item_collection_get_count(items); i++) {
		g_autofree gchar *name = NULL;
		LfItem *item;

		item = lf_item_collection_get_item(items, i);
		name = lf_item_get_name(item);
		if (name != NULL && g_ascii_strcasecmp(name, what) == 0)
			return item;
	}
	return NULL;
}

/* a potion (a recipe sheet is a misc item, read, not drunk) */
static gboolean
is_potion(LfItem *item)
{
	return lf_item_get_potion_recipe(item) != 0 && lf_item_get_group(item) == LF_ITEM_GROUP_USELESS_ITEMS1;
}

gboolean
lf_player_actions_item_is_usable(
	LfSession *session,
	LfItem    *item
){
	LfEffectManager *effects;
	LfEntity *player;

	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);

	player = player_of(session);
	effects = player != NULL ? lf_entity_get_effects(player) : NULL;
	if (is_potion(item))
		return TRUE;
	/* M11 (U11.5): bandages and repair kits with their options */
	if (lf_combat_feel_get_for_session(session) != NULL &&
	    lf_combat_feel_item_is_usable(lf_combat_feel_get_for_session(session), item))
		return TRUE;
	if (effects != NULL && lf_enchant_is_usable(item, lf_effect_manager_get_registry(effects)))
		return TRUE;
	if (lf_item_get_equip_slot(item) != LF_EQUIP_SLOT_NONE)
		return TRUE;
	return lf_item_get_quest_uid(item) != 0;
}

void
lf_player_actions_notify_inventory(
	LfSession   *session,
	const gchar *reason,
	LfItem      *item
){
	g_autoptr(LfHookEvent) event = NULL;
	LfEntity *player;

	g_return_if_fail(LF_IS_SESSION(session));
	player = player_of(session);
	if (player == NULL || lf_session_get_hooks(session) == NULL)
		return;
	event = lf_hook_event_new(LF_HOOK_INVENTORY_CHANGED);
	lf_hook_event_set_subject(event, G_OBJECT(player));
	lf_hook_event_set_int(event, "load-id", (gint64)lf_entity_get_load_id(player));
	lf_hook_event_set_string(event, "reason", reason != NULL ? reason : "use");
	if (item != NULL)
		lf_hook_event_set_int(event, "uid", (gint64)lf_item_get_uid(item));
	lf_hook_bus_emit(lf_session_get_hooks(session), event);
}

/*
 * lf_player_actions_emit_item_used:
 * The consumable report of an item's use; nothing is emitted without a
 * bus or a handler on it.
 */
gboolean
lf_player_actions_emit_item_used(
	LfSession *session,
	LfItem    *item
){
	g_autoptr(LfHookEvent) event = NULL;
	g_autofree gchar *name = NULL;
	LfHookBus *hooks;
	gint group_index;

	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);

	hooks = lf_session_get_hooks(session);
	if (hooks == NULL || lf_hook_bus_get_handler_count(hooks, LF_HOOK_ITEM_USED) == 0)
		return FALSE;
	name = lf_item_get_name(item);
	group_index = lf_item_get_group_index(item);
	event = lf_hook_event_new(LF_HOOK_ITEM_USED);
	lf_hook_event_set_subject(event, G_OBJECT(item));
	lf_hook_event_set_int(event, "uid", (gint64)lf_item_get_uid(item));
	lf_hook_event_set_int(event, "template", lf_item_get_template_index(item));
	lf_hook_event_set_string(event, "group", lf_enum_to_nick(LF_TYPE_ITEM_GROUP, (gint)lf_item_get_group(item)));
	lf_hook_event_set_int(event, "group-index", group_index);
	lf_hook_event_set_string(event, "name", name);
	lf_hook_event_set_int(event, "count", lf_item_get_stack_count(item));
	return lf_hook_bus_emit(hooks, event);
}

const gchar *
lf_player_actions_use_item(
	LfSession  *session,
	LfItem     *item,
	GError    **error
){
	g_autoptr(LfItem) keep = NULL;
	g_autoptr(GError) refused = NULL;
	LfEffectManager *effects;
	LfItemCollection *items;
	LfEquipTable *equipment;
	LfEntity *player;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(LF_IS_ITEM(item), NULL);

	player = player_of(session);
	if (player == NULL || lf_session_is_player_dead(session) || lf_spirit_session_is_ghost(session)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You cannot use this now.");
		return NULL;
	}
	/* drinking may remove the last bottle: keep it alive for the call */
	keep = (LfItem *)g_object_ref(item);
	effects = lf_entity_get_effects(player);
	items = lf_entity_get_items(player);

	/* --- M11 (U11.3): a mod's use (the bandage) --- */
	if (lf_player_actions_emit_item_used(session, keep)) {
		lf_player_actions_notify_inventory(session, "use", keep);
		return "mod";
	}

	/* --- M11 (U11.5): the healing supply and repair kits, after the mods'
	 * uses: a mod that consumed the item (Roleplay & Realism's bandage,
	 * U11.3) replaces the supply's use, so an item takes one path --- */
	if (lf_combat_feel_get_for_session(session) != NULL) {
		const gchar *done;
		gboolean handled;

		done = lf_combat_feel_use_item(lf_combat_feel_get_for_session(session), keep, &handled,
		                               &refused);
		if (handled) {
			if (done == NULL) {
				g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s", refused->message);
				return NULL;
			}
			return done;
		}
	}

	/* --- potions --- */
	if (is_potion(keep) && effects != NULL) {
		if (!lf_potion_drink(effects, keep, items, &refused)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s", refused->message);
			return NULL;
		}
		lf_player_actions_notify_inventory(session, "use", keep);
		return "drink";
	}

	/* --- magic items with a "used" power --- */
	if (effects != NULL && lf_enchant_is_usable(keep, lf_effect_manager_get_registry(effects))) {
		if (!lf_enchant_use_item(effects, keep, items, &refused)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s", refused->message);
			return NULL;
		}
		lf_player_actions_notify_inventory(session, "use", keep);
		return "use";
	}

	/* --- wearables toggle (classic's use on armour and weapons) --- */
	equipment = lf_entity_get_equipment(player);
	if (lf_item_get_equip_slot(keep) != LF_EQUIP_SLOT_NONE && equipment != NULL) {
		if (lf_equip_table_get_slot(equipment, keep) != LF_EQUIP_SLOT_NONE) {
			lf_equip_table_unequip(equipment, keep);
			lf_player_actions_notify_inventory(session, "unequip", keep);
			return "unequip";
		}
		if (lf_equip_table_equip(equipment, keep, NULL) == LF_EQUIP_SLOT_NONE) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You cannot wear this.");
			return NULL;
		}
		lf_player_actions_notify_inventory(session, "equip", keep);
		return "equip";
	}

	/* --- quest items: a letter shows its "used" message --- */
	if (lf_session_get_quest_world(session) != NULL &&
	    lf_quest_session_world_use_item(lf_session_get_quest_world(session), keep)) {
		lf_player_actions_notify_inventory(session, "use", keep);
		return "read";
	}

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You cannot use this item.");
	return NULL;
}
