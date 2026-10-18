/*
 * lf-script-api-fx.c - lf.fx.*: weapon glow, blood decals, the hands
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M14 unit U14.5).  What the
 * first-person effects show (docs/combat/first-person-widgets.org,
 * docs/combat/blood-decals.org) and the props a window script needs to
 * show them: a shield, a light source, an enchantment on the readied
 * weapon, a spray of blood.
 *
 *   school() -> string              the school the readied weapon glows in
 *                                   ("destruction" ..), "none"
 *   enchant_weapon(type, param) -> bool
 *                                   gives the readied weapon this one classic
 *                                   enchantment (an LfEnchantmentType number;
 *                                   its others go); false without a weapon
 *   give_shield(shape[, material]) -> uid
 *                                   a "buckler", "round", "kite" or "tower"
 *                                   shield (material: an armour material,
 *                                   default 0x201 steel) into the inventory
 *   give_light(kind) -> uid         a "torch", "lantern" or "candle"
 *   hands() -> string               what the off hand shows: "shield:<shape>",
 *                                   "light:<kind>" or "none" (the widgets of
 *                                   the window; "none" headless)
 *   condition() -> number           the weapon widget's weapon condition 0..1,
 *                                   -1 for none
 *   spray() -> int                  sprays blood from a metre ahead of the
 *                                   eye along the look: the decals added
 *                                   (0 without a window's decals)
 *   decals() -> int                 the decals lying in the space
 *   clear_decals() -> true
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

#include <math.h>

/* the armour group indices of the shields (DFU Armor) */
#define ARMOR_BUCKLER (7)

/* the session's player (after an arity check), or an error */
static LfPlayer *
require_player(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	LfSession   **out_session,
	GError      **error
){
	LfSession *session;
	LfPlayer *player;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	player = lf_session_get_player(session);
	if (player == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: no player", name);
		return NULL;
	}
	if (out_session != NULL)
		*out_session = session;
	return player;
}

/* the readied weapon (the melee's), NULL for bare hands */
static LfItem *
readied_weapon(LfSession *session)
{
	LfMelee *melee;

	melee = lf_session_get_melee(session);
	return melee != NULL ? lf_melee_get_weapon(melee) : NULL;
}

/* puts @item into the player's inventory and returns its uid */
static gboolean
give(
	LfPlayer *player,
	LfItem   *item,
	GValue   *return_value
){
	g_autoptr(LfItem) owned = item;
	LfItem *stack;

	stack = lf_item_collection_add(lf_entity_get_items(LF_ENTITY(player)), owned);
	lf_script_return_load_id(return_value, lf_item_get_uid(stack));
	return TRUE;
}

/* lf.fx.school() -> string */
static gboolean
host_fx_school(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfItem *weapon;
	LfSkill school;

	(void)scripting;
	(void)args;
	session = NULL;
	if (require_player(user_data, "lf.fx.school", n_args, 0, 0, &session, error) == NULL)
		return FALSE;
	weapon = readied_weapon(session);
	school = weapon != NULL ? lf_weapon_glow_get_school(weapon, NULL) : LF_SKILL_NONE;
	lf_script_return_string(return_value, school == LF_SKILL_NONE ? "none" :
	                        lf_enum_to_nick(LF_TYPE_SKILL, (gint)school));
	return TRUE;
}

/* lf.fx.enchant_weapon(type, param) -> bool */
static gboolean
host_fx_enchant_weapon(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfItem *weapon;
	gdouble type;
	gdouble param;

	(void)scripting;
	session = NULL;
	if (require_player(user_data, "lf.fx.enchant_weapon", n_args, 2, 2, &session, error) == NULL)
		return FALSE;
	if (!lf_script_require_number("lf.fx.enchant_weapon", args, 0, &type, error) ||
	    !lf_script_require_number("lf.fx.enchant_weapon", args, 1, &param, error))
		return FALSE;
	if (!(type >= 0.0) || type > (gdouble)LF_ENCHANTMENT_TYPE_SPECIAL_ARTIFACT_EFFECT) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.fx.enchant_weapon: %g is not an enchantment type", type);
		return FALSE;
	}
	weapon = readied_weapon(session);
	if (weapon == NULL) {
		lf_script_return_boolean(return_value, FALSE);
		return TRUE;
	}
	/* the prop replaces what the weapon had, so a script can show one
	 * school after another (the first enchantment with a school glows) */
	lf_item_clear_enchantments(weapon);
	lf_item_add_enchantment(weapon, (gint)type, (gint)param);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.fx.give_shield(shape[, material]) -> uid */
static gboolean
host_fx_give_shield(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfPlayer *player;
	LfItem *item;
	const gchar *shape;
	gdouble material;
	gint value;

	(void)scripting;
	session = NULL;
	player = require_player(user_data, "lf.fx.give_shield", n_args, 1, 2, &session, error);
	if (player == NULL)
		return FALSE;
	shape = lf_script_require_string("lf.fx.give_shield", args, 0, error);
	if (shape == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_FP_SHIELD_SHAPE, shape, &value) ||
	    value == (gint)LF_FP_SHIELD_SHAPE_NONE) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.fx.give_shield: '%s' is not buckler, round, kite or tower", shape);
		return FALSE;
	}
	material = (gdouble)0x201;
	if (n_args > 1 && !lf_script_require_number("lf.fx.give_shield", args, 1, &material, error))
		return FALSE;
	if (lf_session_get_item_templates(session) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "lf.fx.give_shield: no item templates");
		return FALSE;
	}
	item = lf_item_new_armor(lf_session_get_item_templates(session),
	                         ARMOR_BUCKLER + value - (gint)LF_FP_SHIELD_SHAPE_BUCKLER,
	                         (gint)material, error);
	if (item == NULL)
		return FALSE;
	return give(player, item, return_value);
}

/* lf.fx.give_light(kind) -> uid */
static gboolean
host_fx_give_light(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfPlayer *player;
	LfItemTemplateTable *templates;
	LfItemGroup group;
	LfItem *item;
	const gchar *kind;
	gint value;
	gint template_index;
	gint group_index;

	(void)scripting;
	session = NULL;
	player = require_player(user_data, "lf.fx.give_light", n_args, 1, 1, &session, error);
	if (player == NULL)
		return FALSE;
	kind = lf_script_require_string("lf.fx.give_light", args, 0, error);
	if (kind == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_FP_LIGHT_KIND, kind, &value) ||
	    value == (gint)LF_FP_LIGHT_KIND_NONE) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.fx.give_light: '%s' is not torch, lantern or candle", kind);
		return FALSE;
	}
	templates = lf_session_get_item_templates(session);
	if (templates == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "lf.fx.give_light: no item templates");
		return FALSE;
	}
	template_index = value == (gint)LF_FP_LIGHT_KIND_LANTERN ? LF_FP_WIDGETS_LANTERN_TEMPLATE :
	                 value == (gint)LF_FP_LIGHT_KIND_CANDLE ? LF_FP_WIDGETS_CANDLE_TEMPLATE :
	                 LF_FP_WIDGETS_TORCH_TEMPLATE;
	group_index = -1;
	group = lf_item_template_table_get_group(templates, template_index, &group_index);
	if (group == LF_ITEM_GROUP_NONE || group_index < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "lf.fx.give_light: template %d is not in the item templates", template_index);
		return FALSE;
	}
	item = lf_item_new(templates, group, group_index, error);
	if (item == NULL)
		return FALSE;
	return give(player, item, return_value);
}

/* lf.fx.hands() -> string */
static gboolean
host_fx_hands(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	LfSession *session;
	LfFpWidgets *widgets;

	(void)scripting;
	(void)args;
	session = NULL;
	if (require_player(user_data, "lf.fx.hands", n_args, 0, 0, &session, error) == NULL)
		return FALSE;
	widgets = lf_fp_widgets_get_for_session(session);
	if (widgets != NULL && lf_fp_widgets_get_shield_shape(widgets) != LF_FP_SHIELD_SHAPE_NONE)
		text = g_strdup_printf("shield:%s", lf_enum_to_nick(LF_TYPE_FP_SHIELD_SHAPE,
		                       (gint)lf_fp_widgets_get_shield_shape(widgets)));
	else if (widgets != NULL && lf_fp_widgets_get_light_kind(widgets) != LF_FP_LIGHT_KIND_NONE)
		text = g_strdup_printf("light:%s", lf_enum_to_nick(LF_TYPE_FP_LIGHT_KIND,
		                       (gint)lf_fp_widgets_get_light_kind(widgets)));
	else
		text = g_strdup("none");
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.fx.condition() -> number */
static gboolean
host_fx_condition(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfFpWidgets *widgets;

	(void)scripting;
	(void)args;
	session = NULL;
	if (require_player(user_data, "lf.fx.condition", n_args, 0, 0, &session, error) == NULL)
		return FALSE;
	widgets = lf_fp_widgets_get_for_session(session);
	lf_script_return_double(return_value, widgets != NULL ?
	                        (gdouble)lf_fp_widgets_get_weapon_condition(widgets) : -1.0);
	return TRUE;
}

/* lf.fx.spray() -> int */
static gboolean
host_fx_spray(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfDecals *decals;
	LfWorld *world;
	gfloat eye[3];
	gfloat direction[3];
	gfloat origin[3];
	guint added;

	(void)scripting;
	(void)args;
	session = NULL;
	if (require_player(user_data, "lf.fx.spray", n_args, 0, 0, &session, error) == NULL)
		return FALSE;
	decals = lf_decals_get_for_session(session);
	world = lf_session_get_world(session);
	added = 0;
	if (decals != NULL && world != NULL && lf_world_get_collision(world) != NULL) {
		lf_session_get_player_ray(session, eye, direction);
		origin[0] = eye[0] + direction[0];
		origin[1] = eye[1] + direction[1];
		origin[2] = eye[2] + direction[2];
		added = lf_decals_spray(decals, lf_world_get_collision(world), origin, direction,
		                        (guint32)(lf_decals_get_count(decals) * 2654435761u + 17u));
	}
	lf_script_return_int(return_value, (gint64)added);
	return TRUE;
}

/* lf.fx.decals() -> int */
static gboolean
host_fx_decals(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfDecals *decals;

	(void)scripting;
	(void)args;
	session = NULL;
	if (require_player(user_data, "lf.fx.decals", n_args, 0, 0, &session, error) == NULL)
		return FALSE;
	decals = lf_decals_get_for_session(session);
	lf_script_return_int(return_value, decals != NULL ? (gint64)lf_decals_get_count(decals) : 0);
	return TRUE;
}

/* lf.fx.clear_decals() -> true */
static gboolean
host_fx_clear_decals(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfDecals *decals;

	(void)scripting;
	(void)args;
	session = NULL;
	if (require_player(user_data, "lf.fx.clear_decals", n_args, 0, 0, &session, error) == NULL)
		return FALSE;
	decals = lf_decals_get_for_session(session);
	if (decals != NULL)
		lf_decals_clear(decals);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

const LfHostFunction lf_script_api_fx_functions[] = {
	{ "lf_fx_school", host_fx_school },
	{ "lf_fx_enchant_weapon", host_fx_enchant_weapon },
	{ "lf_fx_give_shield", host_fx_give_shield },
	{ "lf_fx_give_light", host_fx_give_light },
	{ "lf_fx_hands", host_fx_hands },
	{ "lf_fx_condition", host_fx_condition },
	{ "lf_fx_spray", host_fx_spray },
	{ "lf_fx_decals", host_fx_decals },
	{ "lf_fx_clear_decals", host_fx_clear_decals },
	{ NULL, NULL }
};
