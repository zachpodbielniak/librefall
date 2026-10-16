/*
 * lf-script-api-special.c - lf.special.*: curses, artifacts, Daedra
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M9 lane special (U9.3, M11 U11.2).  One area module of the lf.* script
 * API, ready to be listed: until the contract adds X(special) to
 * LF_SCRIPT_API_MODULES and "special" to LF_SCRIPT_API_NESTED_AREAS
 * (docs/design/lane-requests/special.org) the table is not registered.
 * Every function acts on the player of the session the API knows:
 *
 *   curse() -> string               the player's curse nick ("none",
 *                                   "vampire", "werewolf", "wereboar")
 *   stage() -> string               "none", "infected", "dreamed", "cursed"
 *   infect(curse) -> bool           a stage one infection of the curse
 *   make_cursed(curse[, clan]) -> bool
 *                                   the curse at once, with its spells
 *   cure() -> bool                  cures the curse or infection
 *   clan() -> string                the vampire clan nick, "none"
 *   set_clan(clan) -> bool          moves the vampire to another clan
 *   feed() -> true                  sates the thirst or the urge
 *   sated() -> bool                 fed within a day / no urge to kill
 *   transformed() -> bool           a lycanthrope in beast form
 *   shapechange([force]) -> bool    into the beast or back
 *   check_rest() -> string          refusal nick ("none", "not-sated")
 *   check_travel() -> string        refusal nick ("none", "sunlight")
 *   give_artifact(name) -> uid      an artifact (DFU name, nick or item
 *                                   name) into the inventory
 *   has_artifact(name) -> bool      the player carries the artifact
 *   daedra_count() -> int           Daedra in the summoning table
 *   daedra(index) -> string | nil   "faction,quest,day,video,bonus"
 *   summon(faction, type, group, reputation[, day[, weather]]) -> string
 *                                   a paid summoning by a summoner of
 *                                   that faction, faction type, guild
 *                                   group and reputation on day (default
 *                                   today) in weather ("none", "rain",
 *                                   "thunder"): "result,index" (result
 *                                   nick of LfDaedraSummonResult; index
 *                                   -1 without a Daedra)
 *   answer(index, faction, accept) -> int
 *                                   the answer to Daedra index's offer
 *                                   (summoner faction); the foes spawned
 *   set_daedra_reputation(faction, reputation) -> true
 *
 * Bad arguments and a missing session raise script errors.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"
#include "magic/special/lf-special-private.h"

/* the session's player's effect manager, or LF_ERROR_UNSUPPORTED */
static LfEffectManager *
require_manager(
	gpointer      user_data,
	const gchar  *name,
	LfSession   **out_session,
	GError      **error
){
	LfSession *session;
	LfPlayer *player;

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	player = lf_session_get_player(session);
	if (player == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: the session has no player", name);
		return NULL;
	}
	if (out_session != NULL)
		*out_session = session;
	return lf_entity_get_effects(LF_ENTITY(player));
}

/* the nick of @value of @type */
static const gchar *
nick_of(
	GType type,
	gint  value
){
	g_autoptr(GEnumClass) klass = NULL;
	GEnumValue *found;

	klass = (GEnumClass *)g_type_class_ref(type);
	found = g_enum_get_value(klass, value);
	return found != NULL ? found->value_nick : "none";
}

/* a required enum nick argument */
static gboolean
require_nick(
	const gchar   *name,
	GType          type,
	const GValue  *args,
	guint          index,
	gint          *out,
	GError       **error
){
	g_autoptr(GEnumClass) klass = NULL;
	const gchar *nick;
	GEnumValue *found;

	nick = lf_script_require_string(name, args, index, error);
	if (nick == NULL)
		return FALSE;
	klass = (GEnumClass *)g_type_class_ref(type);
	found = g_enum_get_value_by_nick(klass, nick);
	if (found == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: unknown %s \"%s\"", name,
		            g_type_name(type), nick);
		return FALSE;
	}
	*out = found->value;
	return TRUE;
}

/* a required integer argument */
static gboolean
require_int(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	gint          *out,
	GError       **error
){
	gint64 value;

	if (!lf_script_value_get_int64(&args[index], &value)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: argument %u is not a number",
		            name, index + 1);
		return FALSE;
	}
	*out = (gint)value;
	return TRUE;
}

/* --- curses --- */

/* lf.special.curse() -> string */
static gboolean
host_special_curse(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEffectManager *manager;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.special.curse", n_args, 0, 0, error))
		return FALSE;
	manager = require_manager(user_data, "lf.special.curse", NULL, error);
	if (manager == NULL)
		return FALSE;
	lf_script_return_string(return_value, nick_of(LF_TYPE_CURSE, lf_curses_get_curse(manager)));
	return TRUE;
}

/* lf.special.stage() -> string */
static gboolean
host_special_stage(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEffectManager *manager;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.special.stage", n_args, 0, 0, error))
		return FALSE;
	manager = require_manager(user_data, "lf.special.stage", NULL, error);
	if (manager == NULL)
		return FALSE;
	lf_script_return_string(return_value,
	                        nick_of(LF_TYPE_CURSE_STAGE, lf_curses_get_stage(manager)));
	return TRUE;
}

/* lf.special.infect(curse) -> bool */
static gboolean
host_special_infect(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEffectManager *manager;
	gint curse;

	(void)scripting;
	if (!lf_script_check_arity("lf.special.infect", n_args, 1, 1, error) ||
	    !require_nick("lf.special.infect", LF_TYPE_CURSE, args, 0, &curse, error))
		return FALSE;
	manager = require_manager(user_data, "lf.special.infect", NULL, error);
	if (manager == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_curses_infect(manager, (LfCurse)curse));
	return TRUE;
}

/* lf.special.make_cursed(curse[, clan]) -> bool */
static gboolean
host_special_make_cursed(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEffectManager *manager;
	gint curse;
	gint clan;

	(void)scripting;
	if (!lf_script_check_arity("lf.special.make_cursed", n_args, 1, 2, error) ||
	    !require_nick("lf.special.make_cursed", LF_TYPE_CURSE, args, 0, &curse, error) ||
	    !lf_script_optional_nick("lf.special.make_cursed", LF_TYPE_VAMPIRE_CLAN, args, n_args, 1,
	                             LF_VAMPIRE_CLAN_NONE, &clan, error))
		return FALSE;
	manager = require_manager(user_data, "lf.special.make_cursed", NULL, error);
	if (manager == NULL)
		return FALSE;
	lf_script_return_boolean(return_value,
	                         lf_curses_make_cursed(manager, (LfCurse)curse, (LfVampireClan)clan));
	return TRUE;
}

/* lf.special.cure() -> bool */
static gboolean
host_special_cure(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.special.cure", n_args, 0, 0, error))
		return FALSE;
	if (require_manager(user_data, "lf.special.cure", &session, error) == NULL)
		return FALSE;
	lf_script_return_boolean(return_value,
	                         lf_curses_cure_player(lf_curses_get_for_session(session)));
	return TRUE;
}

/* lf.special.clan() -> string */
static gboolean
host_special_clan(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEffectManager *manager;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.special.clan", n_args, 0, 0, error))
		return FALSE;
	manager = require_manager(user_data, "lf.special.clan", NULL, error);
	if (manager == NULL)
		return FALSE;
	lf_script_return_string(return_value,
	                        nick_of(LF_TYPE_VAMPIRE_CLAN, lf_curses_get_vampire_clan(manager)));
	return TRUE;
}

/* lf.special.set_clan(clan) -> bool */
static gboolean
host_special_set_clan(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEffectManager *manager;
	gint clan;

	(void)scripting;
	if (!lf_script_check_arity("lf.special.set_clan", n_args, 1, 1, error) ||
	    !require_nick("lf.special.set_clan", LF_TYPE_VAMPIRE_CLAN, args, 0, &clan, error))
		return FALSE;
	manager = require_manager(user_data, "lf.special.set_clan", NULL, error);
	if (manager == NULL)
		return FALSE;
	lf_script_return_boolean(return_value,
	                         lf_curses_set_vampire_clan(manager, (LfVampireClan)clan));
	return TRUE;
}

/* lf.special.feed() -> true */
static gboolean
host_special_feed(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEffectManager *manager;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.special.feed", n_args, 0, 0, error))
		return FALSE;
	manager = require_manager(user_data, "lf.special.feed", NULL, error);
	if (manager == NULL)
		return FALSE;
	lf_curses_feed(manager);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.special.sated() -> bool */
static gboolean
host_special_sated(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEffectManager *manager;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.special.sated", n_args, 0, 0, error))
		return FALSE;
	manager = require_manager(user_data, "lf.special.sated", NULL, error);
	if (manager == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_curses_is_sated(manager));
	return TRUE;
}

/* lf.special.transformed() -> bool */
static gboolean
host_special_transformed(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEffectManager *manager;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.special.transformed", n_args, 0, 0, error))
		return FALSE;
	manager = require_manager(user_data, "lf.special.transformed", NULL, error);
	if (manager == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_curses_is_transformed(manager));
	return TRUE;
}

/* lf.special.shapechange([force]) -> bool */
static gboolean
host_special_shapechange(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEffectManager *manager;
	gboolean force;

	(void)scripting;
	if (!lf_script_check_arity("lf.special.shapechange", n_args, 0, 1, error))
		return FALSE;
	force = n_args > 0 && lf_script_value_is_truthy(&args[0]);
	manager = require_manager(user_data, "lf.special.shapechange", NULL, error);
	if (manager == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_curses_shapechange(manager, force));
	return TRUE;
}

/* lf.special.check_rest() -> string */
static gboolean
host_special_check_rest(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEffectManager *manager;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.special.check_rest", n_args, 0, 0, error))
		return FALSE;
	manager = require_manager(user_data, "lf.special.check_rest", NULL, error);
	if (manager == NULL)
		return FALSE;
	lf_script_return_string(return_value,
	                        nick_of(LF_TYPE_CURSE_REFUSAL, lf_curses_check_rest(manager)));
	return TRUE;
}

/* lf.special.check_travel() -> string */
static gboolean
host_special_check_travel(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfEffectManager *manager;
	LfSession *session;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.special.check_travel", n_args, 0, 0, error))
		return FALSE;
	manager = require_manager(user_data, "lf.special.check_travel", &session, error);
	if (manager == NULL)
		return FALSE;
	lf_script_return_string(return_value,
	                        nick_of(LF_TYPE_CURSE_REFUSAL,
	                                lf_curses_check_fast_travel(manager,
	                                                            lf_session_get_world_time(session))));
	return TRUE;
}

/* --- artifacts --- */

/* lf.special.give_artifact(name) -> uid */
static gboolean
host_special_give_artifact(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfItem) item = NULL;
	LfSession *session;
	LfPlayer *player;
	LfItem *stored;
	const gchar *name;

	(void)scripting;
	if (!lf_script_check_arity("lf.special.give_artifact", n_args, 1, 1, error))
		return FALSE;
	name = lf_script_require_string("lf.special.give_artifact", args, 0, error);
	if (name == NULL || require_manager(user_data, "lf.special.give_artifact", &session,
	                                    error) == NULL)
		return FALSE;
	item = lf_artifacts_create_reward(session, name, error);
	if (item == NULL)
		return FALSE;
	player = lf_session_get_player(session);
	stored = lf_item_collection_add(lf_entity_get_items(LF_ENTITY(player)), item);
	lf_script_return_load_id(return_value, lf_item_get_uid(stored));
	return TRUE;
}

/* lf.special.has_artifact(name) -> bool */
static gboolean
host_special_has_artifact(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	const gchar *name;
	LfArtifact artifact;

	(void)scripting;
	if (!lf_script_check_arity("lf.special.has_artifact", n_args, 1, 1, error))
		return FALSE;
	name = lf_script_require_string("lf.special.has_artifact", args, 0, error);
	if (name == NULL || require_manager(user_data, "lf.special.has_artifact", &session,
	                                    error) == NULL)
		return FALSE;
	artifact = lf_artifact_from_name(name);
	if (artifact == LF_ARTIFACT_NONE) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "lf.special.has_artifact: no artifact named \"%s\"", name);
		return FALSE;
	}
	lf_script_return_boolean(return_value, lf_artifacts_player_has(session, artifact));
	return TRUE;
}

/* --- Daedra --- */

/* lf.special.daedra_count() -> int */
static gboolean
host_special_daedra_count(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	(void)args;
	(void)user_data;
	if (!lf_script_check_arity("lf.special.daedra_count", n_args, 0, 0, error))
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_daedra_get_count());
	return TRUE;
}

/* lf.special.daedra(index) -> string | nil */
static gboolean
host_special_daedra(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	const LfDaedra *daedra;
	gint index;

	(void)scripting;
	(void)user_data;
	if (!lf_script_check_arity("lf.special.daedra", n_args, 1, 1, error) ||
	    !require_int("lf.special.daedra", args, 0, &index, error))
		return FALSE;
	daedra = index >= 0 ? lf_daedra_get((guint)index) : NULL;
	if (daedra == NULL) {
		lf_script_return_string(return_value, NULL);
		return TRUE;
	}
	text = g_strdup_printf("%d,%s,%d,%s,%s", daedra->faction_id, daedra->quest,
	                       daedra->day_of_year, daedra->video,
	                       nick_of(LF_TYPE_DAEDRA_WEATHER, daedra->bonus));
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.special.summon(faction, type, group, reputation[, day[, weather]]) -> string */
static gboolean
host_special_summon(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	LfDaedraSummoner summoner;
	const LfDaedra *daedra;
	LfDaedraSummonResult result;
	LfSession *session;
	LfWorldTime *clock;
	gint weather;
	gint day;

	(void)scripting;
	if (!lf_script_check_arity("lf.special.summon", n_args, 4, 6, error) ||
	    !require_int("lf.special.summon", args, 0, &summoner.faction_id, error) ||
	    !require_int("lf.special.summon", args, 1, &summoner.faction_type, error) ||
	    !require_int("lf.special.summon", args, 2, &summoner.guild_group, error) ||
	    !require_int("lf.special.summon", args, 3, &summoner.reputation, error))
		return FALSE;
	if (require_manager(user_data, "lf.special.summon", &session, error) == NULL)
		return FALSE;
	clock = lf_session_get_world_time(session);
	day = clock != NULL ? lf_world_time_get_day_of_year(clock) : 1;
	if (n_args > 4 && !require_int("lf.special.summon", args, 4, &day, error))
		return FALSE;
	if (!lf_script_optional_nick("lf.special.summon", LF_TYPE_DAEDRA_WEATHER, args, n_args, 5,
	                             LF_DAEDRA_WEATHER_NONE, &weather, error))
		return FALSE;
	result = lf_daedra_summoning_summon(lf_daedra_summoning_get_for_session(session), &summoner,
	                                    day, (LfDaedraWeather)weather, &daedra, NULL);
	text = g_strdup_printf("%s,%d", nick_of(LF_TYPE_DAEDRA_SUMMON_RESULT, result),
	                       daedra != NULL ? (gint)daedra->index : -1);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* lf.special.answer(index, faction, accept) -> int */
static gboolean
host_special_answer(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	const LfDaedra *daedra;
	LfSession *session;
	gint index;
	gint faction;

	(void)scripting;
	if (!lf_script_check_arity("lf.special.answer", n_args, 3, 3, error) ||
	    !require_int("lf.special.answer", args, 0, &index, error) ||
	    !require_int("lf.special.answer", args, 1, &faction, error))
		return FALSE;
	if (require_manager(user_data, "lf.special.answer", &session, error) == NULL)
		return FALSE;
	daedra = index >= 0 ? lf_daedra_get((guint)index) : NULL;
	if (daedra == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.special.answer: no Daedra %d",
		            index);
		return FALSE;
	}
	lf_script_return_int(return_value,
	                     (gint64)lf_daedra_summoning_answer(
	                             lf_daedra_summoning_get_for_session(session), daedra, faction,
	                             lf_script_value_is_truthy(&args[2])));
	return TRUE;
}

/* lf.special.set_daedra_reputation(faction, reputation) -> true */
static gboolean
host_special_set_daedra_reputation(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	gint faction;
	gint reputation;

	(void)scripting;
	if (!lf_script_check_arity("lf.special.set_daedra_reputation", n_args, 2, 2, error) ||
	    !require_int("lf.special.set_daedra_reputation", args, 0, &faction, error) ||
	    !require_int("lf.special.set_daedra_reputation", args, 1, &reputation, error))
		return FALSE;
	if (require_manager(user_data, "lf.special.set_daedra_reputation", &session, error) == NULL)
		return FALSE;
	lf_daedra_summoning_set_reputation(lf_daedra_summoning_get_for_session(session), faction,
	                                   reputation);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* declared by LF_SCRIPT_API_MODULES once the area is listed */
G_GNUC_INTERNAL extern const LfHostFunction lf_script_api_special_functions[];

const LfHostFunction lf_script_api_special_functions[] = {
	{ "lf_special_curse", host_special_curse },
	{ "lf_special_stage", host_special_stage },
	{ "lf_special_infect", host_special_infect },
	{ "lf_special_make_cursed", host_special_make_cursed },
	{ "lf_special_cure", host_special_cure },
	{ "lf_special_clan", host_special_clan },
	{ "lf_special_set_clan", host_special_set_clan },
	{ "lf_special_feed", host_special_feed },
	{ "lf_special_sated", host_special_sated },
	{ "lf_special_transformed", host_special_transformed },
	{ "lf_special_shapechange", host_special_shapechange },
	{ "lf_special_check_rest", host_special_check_rest },
	{ "lf_special_check_travel", host_special_check_travel },
	{ "lf_special_give_artifact", host_special_give_artifact },
	{ "lf_special_has_artifact", host_special_has_artifact },
	{ "lf_special_daedra_count", host_special_daedra_count },
	{ "lf_special_daedra", host_special_daedra },
	{ "lf_special_summon", host_special_summon },
	{ "lf_special_answer", host_special_answer },
	{ "lf_special_set_daedra_reputation", host_special_set_daedra_reputation },
	{ NULL, NULL }
};
