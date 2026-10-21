/*
 * lf-script-api-living.c - lf.living.*: day plans, parties on the roads,
 * raids
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The living area module of the lf.* script API (M13 unit U13.6,
 * docs/living/00_index.org).  Functions that act return true (or an id),
 * or the refusal as a string.
 *
 *   lf.living.enabled([feature]) -> bool  "schedules", "travellers",
 *                                          "caravans", "raids"; none: any
 *   lf.living.activity(role, hour [, seed [, open, close]]) -> string
 *   lf.living.presence(activity, role, building_type) -> string
 *   lf.living.street_share(hour) -> number
 *   lf.living.patrons(hour, seed) -> int
 *   lf.living.towns() -> int
 *   lf.living.add_town(name, x, y [, type]) -> true
 *   lf.living.count([kind]) -> int
 *   lf.living.groups([kind]) -> string   ids, comma separated
 *   lf.living.group(id) -> string        "kind,state,origin,destination,
 *                                         x,y,members,guards,gold,near" or nil
 *   lf.living.travelled(id) -> number    metres along its route
 *   lf.living.length(id) -> number       the route's metres
 *   lf.living.bodies(id) -> int          bodies standing near the player
 *   lf.living.body(id, i) -> string      "x,y,z" of body i (0-based), or nil
 *   lf.living.posed(pose) -> string      G2: "x,y,z;..." of the people of the
 *                                        space lying ("lying") or seated
 *                                        ("seated"), "" for none
 *   lf.living.spawn(kind, from, to) -> id or why not
 *   lf.living.remove(id) -> bool
 *   lf.living.advance(hours) -> true     the abstract simulation
 *   lf.living.update() -> int            near and far now; parties near
 *   lf.living.attack(id) -> true or why not
 *   lf.living.trade(id [, goods]) -> true or why not
 *   lf.living.raid([town]) -> id or why not
 *   lf.living.defend(id, strength) -> bool
 *   lf.living.outcome(id) -> string      "pending", "repelled", "plundered"
 *   lf.living.plundered(town) -> bool
 *   lf.living.damage(town, buildings, casualties) -> int   what a raid does: buildings wrecked
 *   lf.living.wrecked(town) -> string     the wrecked buildings' keys, comma separated
 *   lf.living.casualties(town) -> int     townspeople lost and not yet replaced
 *   lf.living.repair_cost(town) -> int    gold for every wrecked building
 *   lf.living.repair(town) -> int         the player pays; buildings repaired
 *   lf.living.next_raid() -> number      world second of the next raid
 *   lf.living.farm_destroyed(region, x, y) -> bool   a farm a raid shut (M23)
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

#include <string.h>

/* the session's living world after an arity check */
static LfLiving *
living_of(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	GError      **error
){
	LfSession *session;
	LfLiving *living;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	living = lf_living_get_for_session(session);
	if (living == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s: no living world", name);
	return living;
}

static gboolean
int_arg(
	const gchar  *name,
	const GValue *args,
	guint         index,
	gint         *out,
	GError      **error
){
	gdouble v;

	if (!lf_script_require_number(name, args, index, &v, error))
		return FALSE;
	*out = (gint)v;
	return TRUE;
}

/* an enum nick argument */
static gboolean
nick_arg(
	const gchar  *name,
	const GValue *args,
	guint         index,
	GType         type,
	gint         *out,
	GError      **error
){
	const gchar *nick;

	nick = lf_script_require_string(name, args, index, error);
	if (nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(type, nick, out)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: no %s \"%s\"", name, g_type_name(type), nick);
		return FALSE;
	}
	return TRUE;
}

/* the party of an id argument, or a refusal string returned */
static LfLivingGroup *
group_arg(
	LfLiving     *living,
	const gchar  *name,
	const GValue *args,
	guint         index,
	GError      **error
){
	gint id;

	if (!int_arg(name, args, index, &id, error))
		return NULL;
	return id > 0 ? lf_living_find_group(living, (guint)id) : NULL;
}

/* --- day plans --- */

static gboolean
host_enabled(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	static const gchar * const features[] = { "schedules", "travellers", "caravans", "raids", NULL };
	LfSession *session;
	LfConfig *config;
	gboolean any;
	guint i;

	(void)scripting;
	if (!lf_script_check_arity("lf.living.enabled", n_args, 0, 1, error))
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.living.enabled", error);
	if (session == NULL)
		return FALSE;
	config = lf_session_get_config(session);
	any = FALSE;
	for (i = 0; features[i] != NULL; i++) {
		g_autofree gchar *property = NULL;
		gboolean value;

		if (n_args == 1 && g_strcmp0(lf_script_value_get_string(&args[0]), features[i]) != 0)
			continue;
		property = g_strdup_printf("living-%s", features[i]);
		g_object_get(config, property, &value, NULL);
		any = any || value;
		if (n_args == 1) {
			lf_script_return_boolean(return_value, value);
			return TRUE;
		}
	}
	if (n_args == 1) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.living.enabled: no feature \"%s\"",
		            lf_script_value_get_string(&args[0]) != NULL ? lf_script_value_get_string(&args[0]) : "");
		return FALSE;
	}
	lf_script_return_boolean(return_value, any);
	return TRUE;
}

static gboolean
host_activity(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLivingActivity activity;
	gint role;
	gint hour;
	gint seed;
	gint open_hour;
	gint close_hour;

	(void)scripting;
	(void)user_data;
	if (!lf_script_check_arity("lf.living.activity", n_args, 2, 5, error) ||
	    !nick_arg("lf.living.activity", args, 0, LF_TYPE_LIVING_ROLE, &role, error) ||
	    !int_arg("lf.living.activity", args, 1, &hour, error))
		return FALSE;
	seed = 0;
	open_hour = -1;
	close_hour = -1;
	if (n_args >= 3 && !int_arg("lf.living.activity", args, 2, &seed, error))
		return FALSE;
	if (n_args == 4) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		                    "lf.living.activity: give both open and close hours");
		return FALSE;
	}
	if (n_args == 5 && (!int_arg("lf.living.activity", args, 3, &open_hour, error) ||
	                    !int_arg("lf.living.activity", args, 4, &close_hour, error)))
		return FALSE;
	activity = lf_day_plan_get_activity((LfLivingRole)role, hour, open_hour, close_hour, (guint32)seed);
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_LIVING_ACTIVITY, (gint)activity));
	return TRUE;
}

static gboolean
host_presence(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLivingPresence presence;
	gint activity;
	gint role;
	gint type;

	(void)scripting;
	(void)user_data;
	if (!lf_script_check_arity("lf.living.presence", n_args, 3, 3, error) ||
	    !nick_arg("lf.living.presence", args, 0, LF_TYPE_LIVING_ACTIVITY, &activity, error) ||
	    !nick_arg("lf.living.presence", args, 1, LF_TYPE_LIVING_ROLE, &role, error) ||
	    !int_arg("lf.living.presence", args, 2, &type, error))
		return FALSE;
	presence = lf_day_plan_get_presence((LfLivingActivity)activity, (LfLivingRole)role, type);
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_LIVING_PRESENCE, (gint)presence));
	return TRUE;
}

static gboolean
host_street_share(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	gint hour;

	(void)scripting;
	(void)user_data;
	if (!lf_script_check_arity("lf.living.street_share", n_args, 1, 1, error) ||
	    !int_arg("lf.living.street_share", args, 0, &hour, error))
		return FALSE;
	lf_script_return_double(return_value, lf_day_plan_street_share(hour));
	return TRUE;
}

static gboolean
host_patrons(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	gint hour;
	gint seed;

	(void)scripting;
	(void)user_data;
	if (!lf_script_check_arity("lf.living.patrons", n_args, 2, 2, error) ||
	    !int_arg("lf.living.patrons", args, 0, &hour, error) || !int_arg("lf.living.patrons", args, 1, &seed, error))
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_day_plan_tavern_patrons(hour, (guint32)seed));
	return TRUE;
}

/* --- towns --- */

static gboolean
host_towns(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLiving *living;

	(void)scripting;
	(void)args;
	living = living_of(user_data, "lf.living.towns", n_args, 0, 0, error);
	if (living == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_living_get_town_count(living));
	return TRUE;
}

static gboolean
host_add_town(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLiving *living;
	const gchar *name;
	gint x;
	gint y;
	gint type;

	(void)scripting;
	living = living_of(user_data, "lf.living.add_town", n_args, 3, 4, error);
	if (living == NULL)
		return FALSE;
	name = lf_script_require_string("lf.living.add_town", args, 0, error);
	if (name == NULL || !int_arg("lf.living.add_town", args, 1, &x, error) ||
	    !int_arg("lf.living.add_town", args, 2, &y, error))
		return FALSE;
	type = LF_LOCATION_TYPE_TOWN_CITY;
	if (n_args == 4 && !nick_arg("lf.living.add_town", args, 3, LF_TYPE_LOCATION_TYPE, &type, error))
		return FALSE;
	if (x < 0 || x >= LF_MAP_PIXEL_WIDTH || y < 0 || y >= LF_MAP_PIXEL_HEIGHT) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.living.add_town: (%d, %d) is off the map", x, y);
		return FALSE;
	}
	lf_living_add_town(living, name, x, y, (LfLocationType)type);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* --- parties --- */

/* the kind filter of an optional argument: -1 for all */
static gboolean
kind_filter(
	const gchar  *name,
	guint         n_args,
	const GValue *args,
	gint         *out,
	GError      **error
){
	*out = -1;
	if (n_args == 0)
		return TRUE;
	return nick_arg(name, args, 0, LF_TYPE_LIVING_GROUP_KIND, out, error);
}

static gboolean
host_count(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLiving *living;
	GPtrArray *groups;
	gint kind;
	gint64 n;
	guint i;

	(void)scripting;
	living = living_of(user_data, "lf.living.count", n_args, 0, 1, error);
	if (living == NULL || !kind_filter("lf.living.count", n_args, args, &kind, error))
		return FALSE;
	groups = lf_living_get_groups(living);
	n = 0;
	for (i = 0; i < groups->len; i++) {
		if (kind < 0 || (gint)lf_living_group_get_kind((LfLivingGroup *)g_ptr_array_index(groups, i)) == kind)
			n++;
	}
	lf_script_return_int(return_value, n);
	return TRUE;
}

static gboolean
host_groups(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GString) out = NULL;
	LfLiving *living;
	GPtrArray *groups;
	gint kind;
	guint i;

	(void)scripting;
	living = living_of(user_data, "lf.living.groups", n_args, 0, 1, error);
	if (living == NULL || !kind_filter("lf.living.groups", n_args, args, &kind, error))
		return FALSE;
	groups = lf_living_get_groups(living);
	out = g_string_new(NULL);
	for (i = 0; i < groups->len; i++) {
		LfLivingGroup *group;

		group = (LfLivingGroup *)g_ptr_array_index(groups, i);
		if (kind >= 0 && (gint)lf_living_group_get_kind(group) != kind)
			continue;
		g_string_append_printf(out, "%s%u", out->len > 0 ? "," : "", lf_living_group_get_id(group));
	}
	lf_script_return_string(return_value, out->str);
	return TRUE;
}

static gboolean
host_group(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	LfLivingGroup *group;
	LfLiving *living;
	gint x;
	gint y;

	(void)scripting;
	living = living_of(user_data, "lf.living.group", n_args, 1, 1, error);
	if (living == NULL)
		return FALSE;
	group = group_arg(living, "lf.living.group", args, 0, error);
	if (group == NULL)
		return error == NULL || *error == NULL;
	lf_living_group_get_map_pixel(group, &x, &y);
	text = g_strdup_printf("%s,%s,%s,%s,%d,%d,%d,%d,%d,%s",
	                       lf_enum_to_nick(LF_TYPE_LIVING_GROUP_KIND, (gint)lf_living_group_get_kind(group)),
	                       lf_enum_to_nick(LF_TYPE_LIVING_GROUP_STATE, (gint)lf_living_group_get_state(group)),
	                       lf_living_group_get_origin(group), lf_living_group_get_destination(group), x, y,
	                       lf_living_group_get_members(group), lf_living_group_get_guards(group),
	                       lf_living_group_get_gold(group), lf_living_group_is_near(group) ? "near" : "far");
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* the metres of a party: travelled (TRUE) or the length */
static gboolean
metres_of(
	const gchar   *name,
	gboolean       travelled,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLivingGroup *group;
	LfLiving *living;

	living = living_of(user_data, name, n_args, 1, 1, error);
	if (living == NULL)
		return FALSE;
	group = group_arg(living, name, args, 0, error);
	if (group == NULL)
		return error == NULL || *error == NULL;
	lf_script_return_double(return_value, travelled ? lf_living_group_get_travelled(group)
	                                                : lf_living_group_get_length(group));
	return TRUE;
}

static gboolean
host_travelled(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return metres_of("lf.living.travelled", TRUE, n_args, args, return_value, user_data, error);
}

static gboolean
host_length(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return metres_of("lf.living.length", FALSE, n_args, args, return_value, user_data, error);
}

static gboolean
host_bodies(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLivingGroup *group;
	LfLiving *living;

	(void)scripting;
	living = living_of(user_data, "lf.living.bodies", n_args, 1, 1, error);
	if (living == NULL)
		return FALSE;
	group = group_arg(living, "lf.living.bodies", args, 0, error);
	if (group == NULL && error != NULL && *error != NULL)
		return FALSE;
	lf_script_return_int(return_value, group != NULL ? (gint64)lf_living_group_get_body_count(group) : 0);
	return TRUE;
}

static gboolean
host_body(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *text = NULL;
	LfLivingGroup *group;
	LfLiving *living;
	gfloat feet[3];
	gint index;

	(void)scripting;
	living = living_of(user_data, "lf.living.body", n_args, 2, 2, error);
	if (living == NULL || !int_arg("lf.living.body", args, 1, &index, error))
		return FALSE;
	group = group_arg(living, "lf.living.body", args, 0, error);
	if (group == NULL)
		return error == NULL || *error == NULL;
	if (index < 0 || !lf_living_group_get_body(group, (guint)index, feet, NULL, NULL, NULL))
		return TRUE;
	text = g_strdup_printf("%.3f,%.3f,%.3f", (gdouble)feet[0], (gdouble)feet[1], (gdouble)feet[2]);
	lf_script_return_string(return_value, text);
	return TRUE;
}

/* G2: the posed people of the active space */
static gboolean
host_posed(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GString) text = NULL;
	LfNpcManager *npcs;
	LfSession *session;
	const gchar *pose;
	gint wanted;
	guint i;

	(void)scripting;
	if (living_of(user_data, "lf.living.posed", n_args, 1, 1, error) == NULL)
		return FALSE;
	pose = lf_script_require_string("lf.living.posed", args, 0, error);
	if (pose == NULL)
		return FALSE;
	if (g_strcmp0(pose, "lying") == 0) {
		wanted = 1;
	} else if (g_strcmp0(pose, "seated") == 0) {
		wanted = 2;
	} else {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.living.posed: \"lying\" or \"seated\"");
		return FALSE;
	}
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.living.posed", error);
	npcs = session != NULL ? lf_session_get_npcs(session) : NULL;
	text = g_string_new(NULL);
	for (i = 0; npcs != NULL && i < lf_npc_manager_get_count(npcs); i++) {
		LfNpc *npc;
		gfloat feet[3];

		npc = lf_npc_manager_get_npc(npcs, i);
		if (lf_npc_manager_get_npc_pose(npcs, npc) != wanted)
			continue;
		lf_npc_get_position(npc, feet);
		g_string_append_printf(text, "%s%.3f,%.3f,%.3f", text->len > 0 ? ";" : "", (gdouble)feet[0],
		                       (gdouble)feet[1], (gdouble)feet[2]);
	}
	lf_script_return_string(return_value, text->str);
	return TRUE;
}

static gboolean
host_spawn(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GError) refused = NULL;
	LfLivingGroup *group;
	LfLiving *living;
	const gchar *from;
	const gchar *to;
	gint kind;

	(void)scripting;
	living = living_of(user_data, "lf.living.spawn", n_args, 3, 3, error);
	if (living == NULL || !nick_arg("lf.living.spawn", args, 0, LF_TYPE_LIVING_GROUP_KIND, &kind, error))
		return FALSE;
	from = lf_script_require_string("lf.living.spawn", args, 1, error);
	to = from != NULL ? lf_script_require_string("lf.living.spawn", args, 2, error) : NULL;
	if (to == NULL)
		return FALSE;
	group = lf_living_spawn(living, (LfLivingGroupKind)kind, from, to, &refused);
	if (group != NULL)
		lf_script_return_int(return_value, (gint64)lf_living_group_get_id(group));
	else
		lf_script_return_string(return_value, refused->message);
	return TRUE;
}

static gboolean
host_remove(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLivingGroup *group;
	LfLiving *living;

	(void)scripting;
	living = living_of(user_data, "lf.living.remove", n_args, 1, 1, error);
	if (living == NULL)
		return FALSE;
	group = group_arg(living, "lf.living.remove", args, 0, error);
	if (group == NULL && error != NULL && *error != NULL)
		return FALSE;
	lf_script_return_boolean(return_value, group != NULL && lf_living_remove_group(living, group));
	return TRUE;
}

static gboolean
host_advance(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLiving *living;
	gdouble hours;

	(void)scripting;
	living = living_of(user_data, "lf.living.advance", n_args, 1, 1, error);
	if (living == NULL || !lf_script_require_number("lf.living.advance", args, 0, &hours, error))
		return FALSE;
	if (hours < 0.0 || hours > 24.0 * 365.0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.living.advance: %g hours is out of range", hours);
		return FALSE;
	}
	lf_living_advance(living, hours * 3600.0);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

static gboolean
host_update(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLiving *living;
	GPtrArray *groups;
	gint64 near;
	guint i;

	(void)scripting;
	(void)args;
	living = living_of(user_data, "lf.living.update", n_args, 0, 0, error);
	if (living == NULL)
		return FALSE;
	lf_living_update_near(living);
	groups = lf_living_get_groups(living);
	near = 0;
	for (i = 0; i < groups->len; i++) {
		if (lf_living_group_is_near((LfLivingGroup *)g_ptr_array_index(groups, i)))
			near++;
	}
	lf_script_return_int(return_value, near);
	return TRUE;
}

/* attack / trade: true or the refusal */
static gboolean
act_on(
	const gchar   *name,
	gboolean       attack,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GError) refused = NULL;
	LfLivingGroup *group;
	LfLiving *living;
	gboolean ok;

	living = living_of(user_data, name, n_args, 1, attack ? 1 : 2, error);
	if (living == NULL)
		return FALSE;
	group = group_arg(living, name, args, 0, error);
	if (group == NULL) {
		if (error != NULL && *error != NULL)
			return FALSE;
		lf_script_return_string(return_value, "no such party");
		return TRUE;
	}
	ok = attack ? lf_living_attack(living, group, &refused)
	            : lf_living_request_trade(living, group, n_args == 2 && lf_script_value_is_truthy(&args[1]),
	                                      &refused);
	if (ok)
		lf_script_return_boolean(return_value, TRUE);
	else
		lf_script_return_string(return_value, refused != NULL ? refused->message : "refused");
	return TRUE;
}

static gboolean
host_attack(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return act_on("lf.living.attack", TRUE, n_args, args, return_value, user_data, error);
}

static gboolean
host_trade(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return act_on("lf.living.trade", FALSE, n_args, args, return_value, user_data, error);
}

static gboolean
host_raid(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(GError) refused = NULL;
	LfLivingGroup *group;
	LfLiving *living;
	const gchar *town;

	(void)scripting;
	living = living_of(user_data, "lf.living.raid", n_args, 0, 1, error);
	if (living == NULL)
		return FALSE;
	town = NULL;
	if (n_args == 1 && (town = lf_script_require_string("lf.living.raid", args, 0, error)) == NULL)
		return FALSE;
	group = lf_living_schedule_raid(living, town, &refused);
	if (group != NULL)
		lf_script_return_int(return_value, (gint64)lf_living_group_get_id(group));
	else
		lf_script_return_string(return_value, refused->message);
	return TRUE;
}

static gboolean
host_defend(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLivingGroup *group;
	LfLiving *living;
	gint strength;

	(void)scripting;
	living = living_of(user_data, "lf.living.defend", n_args, 2, 2, error);
	if (living == NULL || !int_arg("lf.living.defend", args, 1, &strength, error))
		return FALSE;
	group = group_arg(living, "lf.living.defend", args, 0, error);
	if (group == NULL && error != NULL && *error != NULL)
		return FALSE;
	lf_script_return_boolean(return_value, group != NULL && lf_living_raid_add_defenders(living, group, strength));
	return TRUE;
}

static gboolean
host_outcome(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLivingGroup *group;
	LfLiving *living;

	(void)scripting;
	living = living_of(user_data, "lf.living.outcome", n_args, 1, 1, error);
	if (living == NULL)
		return FALSE;
	group = group_arg(living, "lf.living.outcome", args, 0, error);
	if (group == NULL)
		return error == NULL || *error == NULL;
	lf_script_return_string(return_value,
	                        lf_enum_to_nick(LF_TYPE_RAID_OUTCOME, (gint)lf_living_group_get_raid_outcome(group)));
	return TRUE;
}

static gboolean
host_plundered(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLiving *living;
	const gchar *town;

	(void)scripting;
	living = living_of(user_data, "lf.living.plundered", n_args, 1, 1, error);
	if (living == NULL)
		return FALSE;
	town = lf_script_require_string("lf.living.plundered", args, 0, error);
	if (town == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_living_is_town_plundered(living, town));
	return TRUE;
}

static gboolean
host_next_raid(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLiving *living;

	(void)scripting;
	(void)args;
	living = living_of(user_data, "lf.living.next_raid", n_args, 0, 0, error);
	if (living == NULL)
		return FALSE;
	lf_script_return_double(return_value, (gdouble)lf_living_get_next_raid(living));
	return TRUE;
}

/* lf.living.damage(town, buildings, casualties) -> buildings wrecked */
static gboolean
host_damage(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLiving *living;
	const gchar *town;
	gint buildings;
	gint casualties;

	(void)scripting;
	living = living_of(user_data, "lf.living.damage", n_args, 3, 3, error);
	if (living == NULL || (town = lf_script_require_string("lf.living.damage", args, 0, error)) == NULL ||
	    !int_arg("lf.living.damage", args, 1, &buildings, error) ||
	    !int_arg("lf.living.damage", args, 2, &casualties, error))
		return FALSE;
	lf_script_return_int(return_value, (gint)lf_living_damage_town(living, town, (guint)MAX(buildings, 0),
	                                                               (guint)MAX(casualties, 0)));
	return TRUE;
}

/* lf.living.wrecked(town) -> "key,key" */
static gboolean
host_wrecked(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gint *keys = NULL;
	g_autoptr(GString) text = NULL;
	LfLiving *living;
	const gchar *town;
	guint n;
	guint i;

	(void)scripting;
	living = living_of(user_data, "lf.living.wrecked", n_args, 1, 1, error);
	if (living == NULL || (town = lf_script_require_string("lf.living.wrecked", args, 0, error)) == NULL)
		return FALSE;
	keys = lf_living_get_wrecked_buildings(living, town, &n);
	text = g_string_new(NULL);
	for (i = 0; i < n; i++)
		g_string_append_printf(text, "%s%d", i > 0 ? "," : "", keys[i]);
	lf_script_return_string(return_value, text->str);
	return TRUE;
}

/* lf.living.casualties(town) -> int; lf.living.repair_cost(town) -> int */
static gboolean
town_number(
	const gchar   *name,
	gboolean       cost,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLiving *living;
	const gchar *town;

	living = living_of(user_data, name, n_args, 1, 1, error);
	if (living == NULL || (town = lf_script_require_string(name, args, 0, error)) == NULL)
		return FALSE;
	lf_script_return_int(return_value, cost ? lf_living_get_repair_cost(living, town)
	                                        : (gint)lf_living_get_casualties(living, town));
	return TRUE;
}

static gboolean
host_casualties(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return town_number("lf.living.casualties", FALSE, n_args, args, return_value, user_data, error);
}

static gboolean
host_repair_cost(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	(void)scripting;
	return town_number("lf.living.repair_cost", TRUE, n_args, args, return_value, user_data, error);
}

/* lf.living.repair(town) -> buildings repaired (raises when nothing is wrecked or the gold is short) */
static gboolean
host_repair(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLiving *living;
	const gchar *town;
	guint repaired;

	(void)scripting;
	living = living_of(user_data, "lf.living.repair", n_args, 1, 1, error);
	if (living == NULL || (town = lf_script_require_string("lf.living.repair", args, 0, error)) == NULL)
		return FALSE;
	repaired = lf_living_repair_town(living, town, error);
	if (repaired == 0)
		return FALSE;
	lf_script_return_int(return_value, (gint)repaired);
	return TRUE;
}

/* lf.living.farm_destroyed(region, x, y) -> bool; no farm-raid object is not destroyed */
static gboolean
host_farm_destroyed(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfSession *session;
	LfFarmRaids *raids;
	const gchar *region;
	gint x;
	gint y;

	(void)scripting;
	if (!lf_script_check_arity("lf.living.farm_destroyed", n_args, 3, 3, error))
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.living.farm_destroyed", error);
	if (session == NULL)
		return FALSE;
	region = lf_script_require_string("lf.living.farm_destroyed", args, 0, error);
	if (region == NULL || !int_arg("lf.living.farm_destroyed", args, 1, &x, error) ||
	    !int_arg("lf.living.farm_destroyed", args, 2, &y, error))
		return FALSE;
	raids = lf_farm_raids_get_for_session(session);
	lf_script_return_boolean(return_value, raids != NULL && lf_farm_raids_is_destroyed(raids, region, x, y));
	return TRUE;
}

const LfHostFunction lf_script_api_living_functions[] = {
	{ "lf_living_enabled", host_enabled },
	{ "lf_living_activity", host_activity },
	{ "lf_living_presence", host_presence },
	{ "lf_living_street_share", host_street_share },
	{ "lf_living_patrons", host_patrons },
	{ "lf_living_towns", host_towns },
	{ "lf_living_add_town", host_add_town },
	{ "lf_living_count", host_count },
	{ "lf_living_groups", host_groups },
	{ "lf_living_group", host_group },
	{ "lf_living_travelled", host_travelled },
	{ "lf_living_length", host_length },
	{ "lf_living_bodies", host_bodies },
	{ "lf_living_body", host_body },
	{ "lf_living_spawn", host_spawn },
	{ "lf_living_remove", host_remove },
	{ "lf_living_advance", host_advance },
	{ "lf_living_update", host_update },
	{ "lf_living_attack", host_attack },
	{ "lf_living_trade", host_trade },
	{ "lf_living_raid", host_raid },
	{ "lf_living_defend", host_defend },
	{ "lf_living_outcome", host_outcome },
	{ "lf_living_plundered", host_plundered },
	{ "lf_living_damage", host_damage },
	{ "lf_living_wrecked", host_wrecked },
	{ "lf_living_casualties", host_casualties },
	{ "lf_living_repair_cost", host_repair_cost },
	{ "lf_living_repair", host_repair },
	{ "lf_living_next_raid", host_next_raid },
	{ "lf_living_posed", host_posed },
	{ "lf_living_farm_destroyed", host_farm_destroyed },
	{ NULL, NULL }
};
