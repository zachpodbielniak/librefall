/*
 * lf-script-api-lootfilter.c - lf.lootfilter.*: the loot filter (M21, U21.4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API, bound as the nested table
 * lf.lootfilter and the flat names lf_lootfilter_*.  It acts on the loot
 * filter of the session's loot system:
 *
 *   enabled(), set_enabled(on)             whether the filter acts
 *   name(), preset(nick), load_profile(name), save_profile()
 *   default_action(), set_default_action(nick)
 *   rule_count(), rule_name(i), add_rule(yaml) -> index, remove_rule(i),
 *   move_rule(i, delta), set_rule_enabled(i, on), clear_rules()
 *   to_yaml(), load_yaml(yaml)             profiles as text
 *   show_hidden(), set_show_hidden(on)
 *   evaluate(container_id, uid) -> action nick, kind(container_id, uid)
 *   apply(container_id) -> stacks taken    what opening a container does
 *
 * Rules are YAML mappings (docs/items/loot-filter.org): a mod adds one
 * with lf.lootfilter.add_rule("name: ...\naction: hide\nwhen: ...").  A
 * rule whose "when" lists predicates (predicates: [my-check]) asks the
 * "loot-filter-predicate" hook, whose handlers answer with lf.event_vote
 * ("allow" matches); the "loot-filter-decide" hook lets a mod change the
 * action with lf.event_set("action", "hide").  Container load ids and
 * item uids cross the bridge as decimal strings.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

/* the session's loot system (LF_ERROR_UNSUPPORTED without one) */
static LfLootSystem *
require_loot(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfSession *session;
	LfLootSystem *loot;

	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	loot = lf_session_get_loot(session);
	if (loot == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: the session has no loot system", name);
	return loot;
}

/* the loot filter of the session */
static LfLootFilter *
require_filter(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfLootSystem *loot;

	loot = require_loot(user_data, name, error);
	return loot != NULL ? lf_loot_system_get_filter(loot) : NULL;
}

/* a rule index argument */
static gboolean
require_index(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	guint         *out,
	GError       **error
){
	gint64 value;

	if (!lf_script_value_get_int64(&args[index], &value) || value < 1 || value > (gint64)G_MAXUINT) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s: argument %u must be a rule number from 1", name,
		            index + 1);
		return FALSE;
	}
	*out = (guint)(value - 1);
	return TRUE;
}

/* lf.lootfilter.enabled() -> bool */
static gboolean
host_enabled(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLootFilter *filter;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.lootfilter.enabled", n_args, 0, 0, error))
		return FALSE;
	filter = require_filter(user_data, "lf.lootfilter.enabled", error);
	if (filter == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_loot_filter_get_enabled(filter));
	return TRUE;
}

/* lf.lootfilter.set_enabled(on) */
static gboolean
host_set_enabled(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLootFilter *filter;

	(void)scripting;
	(void)return_value;
	if (!lf_script_check_arity("lf.lootfilter.set_enabled", n_args, 1, 1, error))
		return FALSE;
	filter = require_filter(user_data, "lf.lootfilter.set_enabled", error);
	if (filter == NULL)
		return FALSE;
	lf_loot_filter_set_enabled(filter, lf_script_value_is_truthy(&args[0]));
	return TRUE;
}

/* lf.lootfilter.name() -> the profile's name */
static gboolean
host_name(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLootFilter *filter;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.lootfilter.name", n_args, 0, 0, error))
		return FALSE;
	filter = require_filter(user_data, "lf.lootfilter.name", error);
	if (filter == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_loot_filter_get_name(filter));
	return TRUE;
}

/* lf.lootfilter.preset(nick) -> true when the preset exists */
static gboolean
host_preset(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLootFilter *filter;
	const gchar *nick;

	(void)scripting;
	if (!lf_script_check_arity("lf.lootfilter.preset", n_args, 1, 1, error))
		return FALSE;
	filter = require_filter(user_data, "lf.lootfilter.preset", error);
	nick = filter != NULL ? lf_script_require_string("lf.lootfilter.preset", args, 0, error) : NULL;
	if (nick == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_loot_filter_apply_preset(filter, nick));
	return TRUE;
}

/* lf.lootfilter.load_profile(name) -> true; raises when there is no such profile */
static gboolean
host_load_profile(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLootFilter *filter;
	const gchar *name;

	(void)scripting;
	if (!lf_script_check_arity("lf.lootfilter.load_profile", n_args, 1, 1, error))
		return FALSE;
	filter = require_filter(user_data, "lf.lootfilter.load_profile", error);
	name = filter != NULL ? lf_script_require_string("lf.lootfilter.load_profile", args, 0, error) : NULL;
	if (name == NULL || !lf_loot_filter_load_profile(filter, NULL, name, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.lootfilter.save_profile() -> true */
static gboolean
host_save_profile(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLootFilter *filter;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.lootfilter.save_profile", n_args, 0, 0, error))
		return FALSE;
	filter = require_filter(user_data, "lf.lootfilter.save_profile", error);
	if (filter == NULL || !lf_loot_filter_save_profile(filter, NULL, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.lootfilter.default_action() -> nick */
static gboolean
host_default_action(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLootFilter *filter;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.lootfilter.default_action", n_args, 0, 0, error))
		return FALSE;
	filter = require_filter(user_data, "lf.lootfilter.default_action", error);
	if (filter == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_LOOT_ACTION,
	                                                       (gint)lf_loot_filter_get_default_action(filter)));
	return TRUE;
}

/* lf.lootfilter.set_default_action(nick) */
static gboolean
host_set_default_action(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLootFilter *filter;
	const gchar *nick;
	gint value;

	(void)scripting;
	(void)return_value;
	if (!lf_script_check_arity("lf.lootfilter.set_default_action", n_args, 1, 1, error))
		return FALSE;
	filter = require_filter(user_data, "lf.lootfilter.set_default_action", error);
	nick = filter != NULL ? lf_script_require_string("lf.lootfilter.set_default_action", args, 0, error) : NULL;
	if (nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_LOOT_ACTION, nick, &value)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "lf.lootfilter.set_default_action: \"%s\" is not an action (take, show, hide, leave)", nick);
		return FALSE;
	}
	lf_loot_filter_set_default_action(filter, (LfLootAction)value);
	return TRUE;
}

/* lf.lootfilter.rule_count() -> int */
static gboolean
host_rule_count(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLootFilter *filter;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.lootfilter.rule_count", n_args, 0, 0, error))
		return FALSE;
	filter = require_filter(user_data, "lf.lootfilter.rule_count", error);
	if (filter == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_loot_filter_get_rule_count(filter));
	return TRUE;
}

/* lf.lootfilter.rule_name(i) -> the name of rule i (from 1), nil past the end */
static gboolean
host_rule_name(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLootFilter *filter;
	LfLootRule *rule;
	guint index;

	(void)scripting;
	if (!lf_script_check_arity("lf.lootfilter.rule_name", n_args, 1, 1, error))
		return FALSE;
	filter = require_filter(user_data, "lf.lootfilter.rule_name", error);
	if (filter == NULL || !require_index("lf.lootfilter.rule_name", args, 0, &index, error))
		return FALSE;
	rule = lf_loot_filter_get_rule(filter, index);
	if (rule != NULL)
		lf_script_return_string(return_value, rule->name);
	return TRUE;
}

/* lf.lootfilter.add_rule(yaml) -> the rule's number (from 1); a rule of the same name is replaced */
static gboolean
host_add_rule(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLootFilter *filter;
	const gchar *yaml;
	gint index;

	(void)scripting;
	if (!lf_script_check_arity("lf.lootfilter.add_rule", n_args, 1, 1, error))
		return FALSE;
	filter = require_filter(user_data, "lf.lootfilter.add_rule", error);
	yaml = filter != NULL ? lf_script_require_string("lf.lootfilter.add_rule", args, 0, error) : NULL;
	if (yaml == NULL)
		return FALSE;
	index = lf_loot_filter_add_rule_from_yaml(filter, yaml, error);
	if (index < 0) {
		g_prefix_error(error, "lf.lootfilter.add_rule: ");
		return FALSE;
	}
	lf_script_return_int(return_value, index + 1);
	return TRUE;
}

/* lf.lootfilter.remove_rule(i) -> true when it existed */
static gboolean
host_remove_rule(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLootFilter *filter;
	guint index;

	(void)scripting;
	if (!lf_script_check_arity("lf.lootfilter.remove_rule", n_args, 1, 1, error))
		return FALSE;
	filter = require_filter(user_data, "lf.lootfilter.remove_rule", error);
	if (filter == NULL || !require_index("lf.lootfilter.remove_rule", args, 0, &index, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_loot_filter_remove_rule(filter, index));
	return TRUE;
}

/* lf.lootfilter.move_rule(i, delta) -> true when it moved */
static gboolean
host_move_rule(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLootFilter *filter;
	guint index;
	gint64 delta;

	(void)scripting;
	if (!lf_script_check_arity("lf.lootfilter.move_rule", n_args, 2, 2, error))
		return FALSE;
	filter = require_filter(user_data, "lf.lootfilter.move_rule", error);
	if (filter == NULL || !require_index("lf.lootfilter.move_rule", args, 0, &index, error))
		return FALSE;
	if (!lf_script_value_get_int64(&args[1], &delta)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf.lootfilter.move_rule: argument 2 must be an integer");
		return FALSE;
	}
	lf_script_return_boolean(return_value, lf_loot_filter_move_rule(filter, index,
	                                                                (gint)CLAMP(delta, -1000, 1000)));
	return TRUE;
}

/* lf.lootfilter.set_rule_enabled(i, on) -> true when rule i exists */
static gboolean
host_set_rule_enabled(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLootFilter *filter;
	guint index;

	(void)scripting;
	if (!lf_script_check_arity("lf.lootfilter.set_rule_enabled", n_args, 2, 2, error))
		return FALSE;
	filter = require_filter(user_data, "lf.lootfilter.set_rule_enabled", error);
	if (filter == NULL || !require_index("lf.lootfilter.set_rule_enabled", args, 0, &index, error))
		return FALSE;
	lf_script_return_boolean(return_value,
	                         lf_loot_filter_set_rule_enabled(filter, index, lf_script_value_is_truthy(&args[1])));
	return TRUE;
}

/* lf.lootfilter.clear_rules() */
static gboolean
host_clear_rules(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLootFilter *filter;

	(void)scripting;
	(void)args;
	(void)return_value;
	if (!lf_script_check_arity("lf.lootfilter.clear_rules", n_args, 0, 0, error))
		return FALSE;
	filter = require_filter(user_data, "lf.lootfilter.clear_rules", error);
	if (filter == NULL)
		return FALSE;
	lf_loot_filter_clear_rules(filter);
	return TRUE;
}

/* lf.lootfilter.to_yaml() -> the profile as YAML */
static gboolean
host_to_yaml(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autofree gchar *yaml = NULL;
	LfLootFilter *filter;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.lootfilter.to_yaml", n_args, 0, 0, error))
		return FALSE;
	filter = require_filter(user_data, "lf.lootfilter.to_yaml", error);
	if (filter == NULL)
		return FALSE;
	yaml = lf_loot_filter_to_yaml(filter);
	lf_script_return_string(return_value, yaml);
	return TRUE;
}

/* lf.lootfilter.load_yaml(yaml) -> true; raises (naming the rule and key) on bad YAML */
static gboolean
host_load_yaml(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLootFilter *filter;
	const gchar *yaml;

	(void)scripting;
	if (!lf_script_check_arity("lf.lootfilter.load_yaml", n_args, 1, 1, error))
		return FALSE;
	filter = require_filter(user_data, "lf.lootfilter.load_yaml", error);
	yaml = filter != NULL ? lf_script_require_string("lf.lootfilter.load_yaml", args, 0, error) : NULL;
	if (yaml == NULL || !lf_loot_filter_load_yaml(filter, yaml, -1, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* lf.lootfilter.show_hidden() -> bool */
static gboolean
host_show_hidden(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLootFilter *filter;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.lootfilter.show_hidden", n_args, 0, 0, error))
		return FALSE;
	filter = require_filter(user_data, "lf.lootfilter.show_hidden", error);
	if (filter == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_loot_filter_get_show_hidden(filter));
	return TRUE;
}

/* lf.lootfilter.set_show_hidden(on) */
static gboolean
host_set_show_hidden(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLootFilter *filter;

	(void)scripting;
	(void)return_value;
	if (!lf_script_check_arity("lf.lootfilter.set_show_hidden", n_args, 1, 1, error))
		return FALSE;
	filter = require_filter(user_data, "lf.lootfilter.set_show_hidden", error);
	if (filter == NULL)
		return FALSE;
	lf_loot_filter_set_show_hidden(filter, lf_script_value_is_truthy(&args[0]));
	return TRUE;
}

/* the item of a container named by the two arguments */
static LfItem *
require_container_item(
	gpointer       user_data,
	const gchar   *name,
	const GValue  *args,
	LfContainer  **out_container,
	GError       **error
){
	LfLootSystem *loot;
	LfItem *item;
	guint64 load_id;
	guint64 uid;

	loot = require_loot(user_data, name, error);
	if (loot == NULL || !lf_script_require_load_id(name, args, 0, &load_id, error) ||
	    !lf_script_require_load_id(name, args, 1, &uid, error))
		return NULL;
	*out_container = lf_loot_system_find(loot, load_id);
	if (*out_container == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: no container %" G_GUINT64_FORMAT, name, load_id);
		return NULL;
	}
	item = lf_item_collection_find(lf_container_get_items(*out_container), uid);
	if (item == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: the container holds no item %" G_GUINT64_FORMAT,
		            name, uid);
	return item;
}

/* lf.lootfilter.evaluate(container_id, uid) -> "take" | "show" | "hide" | "leave" */
static gboolean
host_evaluate(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LfLootDecision) decision = NULL;
	LfContainer *container;
	LfItem *item;

	(void)scripting;
	if (!lf_script_check_arity("lf.lootfilter.evaluate", n_args, 2, 2, error))
		return FALSE;
	item = require_container_item(user_data, "lf.lootfilter.evaluate", args, &container, error);
	if (item == NULL)
		return FALSE;
	decision = lf_loot_system_get_decision(require_loot(user_data, "lf.lootfilter.evaluate", error),
	                                       container, item);
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_LOOT_ACTION, (gint)decision->action));
	return TRUE;
}

/* lf.lootfilter.kind(container_id, uid) -> the item's kind nick */
static gboolean
host_kind(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfContainer *container;
	LfItem *item;

	(void)scripting;
	if (!lf_script_check_arity("lf.lootfilter.kind", n_args, 2, 2, error))
		return FALSE;
	item = require_container_item(user_data, "lf.lootfilter.kind", args, &container, error);
	if (item == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_LOOT_KIND, (gint)lf_loot_classify_item(item)));
	return TRUE;
}

/* lf.lootfilter.apply(container_id) -> stacks taken (what opening the container does) */
static gboolean
host_apply(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfLootSystem *loot;
	LfContainer *container;
	guint64 load_id;

	(void)scripting;
	if (!lf_script_check_arity("lf.lootfilter.apply", n_args, 1, 1, error))
		return FALSE;
	loot = require_loot(user_data, "lf.lootfilter.apply", error);
	if (loot == NULL || !lf_script_require_load_id("lf.lootfilter.apply", args, 0, &load_id, error))
		return FALSE;
	container = lf_loot_system_find(loot, load_id);
	if (container == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.lootfilter.apply: no container %" G_GUINT64_FORMAT,
		            load_id);
		return FALSE;
	}
	lf_script_return_int(return_value, lf_loot_system_apply_open(loot, container, NULL));
	return TRUE;
}

const LfHostFunction lf_script_api_lootfilter_functions[] = {
	{ "lf_lootfilter_enabled", host_enabled },
	{ "lf_lootfilter_set_enabled", host_set_enabled },
	{ "lf_lootfilter_name", host_name },
	{ "lf_lootfilter_preset", host_preset },
	{ "lf_lootfilter_load_profile", host_load_profile },
	{ "lf_lootfilter_save_profile", host_save_profile },
	{ "lf_lootfilter_default_action", host_default_action },
	{ "lf_lootfilter_set_default_action", host_set_default_action },
	{ "lf_lootfilter_rule_count", host_rule_count },
	{ "lf_lootfilter_rule_name", host_rule_name },
	{ "lf_lootfilter_add_rule", host_add_rule },
	{ "lf_lootfilter_remove_rule", host_remove_rule },
	{ "lf_lootfilter_move_rule", host_move_rule },
	{ "lf_lootfilter_set_rule_enabled", host_set_rule_enabled },
	{ "lf_lootfilter_clear_rules", host_clear_rules },
	{ "lf_lootfilter_to_yaml", host_to_yaml },
	{ "lf_lootfilter_load_yaml", host_load_yaml },
	{ "lf_lootfilter_show_hidden", host_show_hidden },
	{ "lf_lootfilter_set_show_hidden", host_set_show_hidden },
	{ "lf_lootfilter_evaluate", host_evaluate },
	{ "lf_lootfilter_kind", host_kind },
	{ "lf_lootfilter_apply", host_apply },
	{ NULL, NULL }
};
