/*
 * lf-script-api-spirit.c - lf.spirit.*: WoW style death (M21, U21.6)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API, bound as the nested table
 * lf.spirit and the flat names lf_spirit_*: the state, the release and
 * the resurrections, the corpse and its direction, the offers, the
 * stones and the spirit healers (docs/combat/death.org).  Refusals that
 * are part of play return false (or nil); a call without a session
 * raises LF_ERROR_UNSUPPORTED.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

/* the session's spirit (LF_ERROR_UNSUPPORTED without it) */
static LfSpirit *
require_spirit(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfSession *session;
	LfSpirit *spirit;

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	spirit = lf_spirit_get_for_session(session);
	if (spirit == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: the session has no spirit", name);
	return spirit;
}

/* the start of every host function: the arity and the spirit */
#define SPIRIT_BEGIN(fname, lo, hi) \
	LfSpirit *spirit; \
	(void)scripting; \
	(void)args; \
	if (!lf_script_check_arity((fname), n_args, (lo), (hi), error)) \
		return FALSE; \
	spirit = require_spirit(user_data, (fname), error); \
	if (spirit == NULL) \
		return FALSE

/* lf.spirit.enabled() -> death.mode spirit and not hardcore */
static gboolean
host_spirit_enabled(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	SPIRIT_BEGIN("lf.spirit.enabled", 0, 0);
	lf_script_return_boolean(return_value, lf_spirit_is_enabled(spirit));
	return TRUE;
}

/* lf.spirit.state() -> "alive", "dead" or "ghost" */
static gboolean
host_spirit_state(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	SPIRIT_BEGIN("lf.spirit.state", 0, 0);
	lf_script_return_string(return_value,
	                        lf_enum_to_nick(LF_TYPE_SPIRIT_STATE, (gint)lf_spirit_get_state(spirit)));
	return TRUE;
}

/* lf.spirit.release() -> true when the spirit was released */
static gboolean
host_spirit_release(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GError) refused = NULL;
	gboolean done;

	SPIRIT_BEGIN("lf.spirit.release", 0, 0);
	done = lf_spirit_release(spirit, &refused);
	if (!done)
		g_debug("lf.spirit.release: %s", refused->message);
	lf_script_return_boolean(return_value, done);
	return TRUE;
}

/* the three resurrections and the one action share their shape */
static gboolean
resurrect_with(
	LfSpirit  *spirit,
	gint       which,
	GValue    *return_value
){
	g_autoptr(GError) refused = NULL;
	gboolean done;

	switch (which) {
	case 1:
		done = lf_spirit_resurrect_at_corpse(spirit, &refused);
		break;
	case 2:
		done = lf_spirit_resurrect_at_healer(spirit, &refused);
		break;
	case 3:
		done = lf_spirit_accept_offer(spirit, &refused);
		break;
	default:
		done = lf_spirit_resurrect(spirit, &refused);
		break;
	}
	if (!done)
		g_debug("lf.spirit.resurrect: %s", refused->message);
	lf_script_return_boolean(return_value, done);
	return TRUE;
}

/* lf.spirit.resurrect() -> true: an offer, else the corpse, else the healer */
static gboolean
host_spirit_resurrect(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	SPIRIT_BEGIN("lf.spirit.resurrect", 0, 0);
	return resurrect_with(spirit, 0, return_value);
}

/* lf.spirit.resurrect_corpse() -> true when the ghost rose at its corpse */
static gboolean
host_spirit_resurrect_corpse(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	SPIRIT_BEGIN("lf.spirit.resurrect_corpse", 0, 0);
	return resurrect_with(spirit, 1, return_value);
}

/* lf.spirit.resurrect_healer() -> true when the ghost rose at its healer */
static gboolean
host_spirit_resurrect_healer(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	SPIRIT_BEGIN("lf.spirit.resurrect_healer", 0, 0);
	return resurrect_with(spirit, 2, return_value);
}

/* lf.spirit.accept() -> true when the offered resurrection was taken */
static gboolean
host_spirit_accept(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	SPIRIT_BEGIN("lf.spirit.accept", 0, 0);
	return resurrect_with(spirit, 3, return_value);
}

/* lf.spirit.can_corpse() -> a ghost within reach of its corpse */
static gboolean
host_spirit_can_corpse(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	SPIRIT_BEGIN("lf.spirit.can_corpse", 0, 0);
	lf_script_return_boolean(return_value, lf_spirit_can_resurrect_at_corpse(spirit));
	return TRUE;
}

/* lf.spirit.can_healer() -> a ghost at its healer or stone */
static gboolean
host_spirit_can_healer(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	SPIRIT_BEGIN("lf.spirit.can_healer", 0, 0);
	lf_script_return_boolean(return_value, lf_spirit_can_resurrect_at_healer(spirit));
	return TRUE;
}

/* lf.spirit.corpse() -> "space\tmap_x\tmap_y\tx\ty\tz\tkiller", nil without one */
static gboolean
host_spirit_corpse(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	const LfSpiritPlace *corpse;

	SPIRIT_BEGIN("lf.spirit.corpse", 0, 0);
	corpse = lf_spirit_get_corpse(spirit);
	if (corpse != NULL)
		text = g_strdup_printf("%s\t%d\t%d\t%.2f\t%.2f\t%.2f\t%s", corpse->space, corpse->map_x,
		                       corpse->map_y, corpse->position[0], corpse->position[1],
		                       corpse->position[2], lf_spirit_get_killer(spirit));
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.spirit.direction() -> "bearing\tdistance\telsewhere", nil without a corpse */
static gboolean
host_spirit_direction(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	gdouble bearing;
	gdouble distance;
	gboolean elsewhere;

	SPIRIT_BEGIN("lf.spirit.direction", 0, 0);
	if (lf_spirit_get_corpse_direction(spirit, &bearing, &distance, &elsewhere))
		text = g_strdup_printf("%.1f\t%.1f\t%s", bearing, distance, elsewhere ? "true" : "false");
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.spirit.home() -> "name\tstone\tmap_x\tmap_y", nil for a player that is no ghost */
static gboolean
host_spirit_home(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	const LfSpiritPlace *home;
	const gchar *name;
	gboolean stone;

	SPIRIT_BEGIN("lf.spirit.home", 0, 0);
	home = lf_spirit_get_home(spirit, &name, &stone);
	if (home != NULL)
		text = g_strdup_printf("%s\t%s\t%d\t%d", name, stone ? "true" : "false", home->map_x, home->map_y);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.spirit.offer(from [, seconds]) -> true when the dead or the ghost is offered one */
static gboolean
host_spirit_offer(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	const gchar *from;
	gdouble seconds;

	SPIRIT_BEGIN("lf.spirit.offer", 1, 2);
	from = lf_script_require_string("lf.spirit.offer", args, 0, error);
	if (from == NULL)
		return FALSE;
	seconds = -1.0;
	if (n_args > 1 && !lf_script_require_number("lf.spirit.offer", args, 1, &seconds, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_spirit_offer_resurrection(spirit, from, seconds));
	return TRUE;
}

/* lf.spirit.offer_state() -> "from\tseconds", nil without an offer */
static gboolean
host_spirit_offer_state(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	const gchar *from;
	gdouble seconds;

	SPIRIT_BEGIN("lf.spirit.offer_state", 0, 0);
	from = lf_spirit_get_offer(spirit, &seconds);
	if (from != NULL)
		text = g_strdup_printf("%s\t%.1f", from, seconds);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.spirit.decline() -> true when an offer stood */
static gboolean
host_spirit_decline(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	SPIRIT_BEGIN("lf.spirit.decline", 0, 0);
	lf_script_return_boolean(return_value, lf_spirit_decline_offer(spirit));
	return TRUE;
}

/* lf.spirit.add_stone([name]) -> true when a stone was lit in the dungeon */
static gboolean
host_spirit_add_stone(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	const gchar *name;

	SPIRIT_BEGIN("lf.spirit.add_stone", 0, 1);
	name = NULL;
	if (n_args > 0) {
		name = lf_script_require_string("lf.spirit.add_stone", args, 0, error);
		if (name == NULL)
			return FALSE;
	}
	lf_script_return_boolean(return_value, lf_spirit_add_stone(spirit, name, NULL));
	return TRUE;
}

/* lf.spirit.stones([space]) -> "space\tx\ty\tz\tname\tentrance" lines */
static gboolean
host_spirit_stones(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) stones = NULL;
	g_autoptr(GString) text = NULL;
	const gchar *space;
	guint i;

	SPIRIT_BEGIN("lf.spirit.stones", 0, 1);
	space = NULL;
	if (n_args > 0) {
		space = lf_script_require_string("lf.spirit.stones", args, 0, error);
		if (space == NULL)
			return FALSE;
	}
	stones = lf_spirit_get_stones(spirit, space);
	text = g_string_new(NULL);
	for (i = 0; i < stones->len; i++) {
		const LfSpiritStone *stone;

		stone = (const LfSpiritStone *)g_ptr_array_index(stones, i);
		g_string_append_printf(text, "%s%s\t%.2f\t%.2f\t%.2f\t%s\t%s", i > 0 ? "\n" : "", stone->space,
		                       stone->position[0], stone->position[1], stone->position[2], stone->name,
		                       stone->entrance ? "true" : "false");
	}
	lf_script_return_string(return_value, text->str);
	return TRUE;
}

/* lf.spirit.healers([region]) -> "region\tlocation\tmap_x\tmap_y\tkind\tname" lines */
static gboolean
host_spirit_healers(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GString) text = NULL;
	GPtrArray *healers;
	gdouble region;
	guint i;

	SPIRIT_BEGIN("lf.spirit.healers", 0, 1);
	region = -1.0;
	if (n_args > 0 && !lf_script_require_number("lf.spirit.healers", args, 0, &region, error))
		return FALSE;
	healers = lf_spirit_get_healers(spirit);
	text = g_string_new(NULL);
	for (i = 0; healers != NULL && i < healers->len; i++) {
		const LfSpiritHealer *healer;

		healer = (const LfSpiritHealer *)g_ptr_array_index(healers, i);
		if (region >= 0.0 && healer->region != (gint)region)
			continue;
		g_string_append_printf(text, "%s%d\t%d\t%d\t%d\t%s\t%s", text->len > 0 ? "\n" : "", healer->region,
		                       healer->location, healer->map_x, healer->map_y,
		                       lf_enum_to_nick(LF_TYPE_SPIRIT_SITE_KIND, (gint)healer->kind), healer->name);
	}
	lf_script_return_string(return_value, text->str);
	return TRUE;
}

/* lf.spirit.describe() -> the HUD's ghost line, nil for a player that is no ghost */
static gboolean
host_spirit_describe(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;

	SPIRIT_BEGIN("lf.spirit.describe", 0, 0);
	text = lf_spirit_describe(spirit);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.spirit.sights() -> "kind\tx\ty\tz\tname\thome" lines of the active space */
static gboolean
host_spirit_sights(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GPtrArray) sights = NULL;
	g_autoptr(GString) text = NULL;
	guint i;

	SPIRIT_BEGIN("lf.spirit.sights", 0, 0);
	sights = lf_spirit_get_sights(spirit);
	text = g_string_new(NULL);
	for (i = 0; i < sights->len; i++) {
		const LfSpiritSight *sight;

		sight = (const LfSpiritSight *)g_ptr_array_index(sights, i);
		g_string_append_printf(text, "%s%s\t%.2f\t%.2f\t%.2f\t%s\t%s", i > 0 ? "\n" : "",
		                       lf_enum_to_nick(LF_TYPE_SPIRIT_SIGHT_KIND, (gint)sight->kind),
		                       sight->position[0], sight->position[1], sight->position[2], sight->name,
		                       sight->home ? "true" : "false");
	}
	lf_script_return_string(return_value, text->str);
	return TRUE;
}

/* lf.spirit.asking() -> the spirit healer's question stands */
static gboolean
host_spirit_asking(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	SPIRIT_BEGIN("lf.spirit.asking", 0, 0);
	lf_script_return_boolean(return_value, lf_spirit_is_healer_asking(spirit));
	return TRUE;
}

/* lf.spirit.enter() -> true when the ghost went into its corpse's space */
static gboolean
host_spirit_enter(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GError) refused = NULL;
	gboolean ok;

	SPIRIT_BEGIN("lf.spirit.enter", 0, 0);
	ok = lf_spirit_enter_corpse_space(spirit, &refused);
	if (!ok)
		g_debug("lf.spirit.enter: %s", refused->message);
	lf_script_return_boolean(return_value, ok);
	return TRUE;
}

const LfHostFunction lf_script_api_spirit_functions[] = {
	{ "lf_spirit_enabled", host_spirit_enabled },
	{ "lf_spirit_state", host_spirit_state },
	{ "lf_spirit_release", host_spirit_release },
	{ "lf_spirit_resurrect", host_spirit_resurrect },
	{ "lf_spirit_resurrect_corpse", host_spirit_resurrect_corpse },
	{ "lf_spirit_resurrect_healer", host_spirit_resurrect_healer },
	{ "lf_spirit_accept", host_spirit_accept },
	{ "lf_spirit_can_corpse", host_spirit_can_corpse },
	{ "lf_spirit_can_healer", host_spirit_can_healer },
	{ "lf_spirit_corpse", host_spirit_corpse },
	{ "lf_spirit_direction", host_spirit_direction },
	{ "lf_spirit_home", host_spirit_home },
	{ "lf_spirit_offer", host_spirit_offer },
	{ "lf_spirit_offer_state", host_spirit_offer_state },
	{ "lf_spirit_decline", host_spirit_decline },
	{ "lf_spirit_add_stone", host_spirit_add_stone },
	{ "lf_spirit_stones", host_spirit_stones },
	{ "lf_spirit_healers", host_spirit_healers },
	{ "lf_spirit_describe", host_spirit_describe },
	{ "lf_spirit_sights", host_spirit_sights },
	{ "lf_spirit_asking", host_spirit_asking },
	{ "lf_spirit_enter", host_spirit_enter },
	{ NULL, NULL }
};
