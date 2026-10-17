/*
 * lf-achievements.c - achievements: the catalogue, criteria from hooks,
 * character and account progress
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.5.  The achievements live in a libregnum
 * #LrgAchievementManager of the game's own; this file reads the YAML
 * catalogue into it (staged and validated before anything is
 * registered), keeps one rule per hook criterion and connects one
 * handler per hook point the rules use, splits the progress into the
 * character's (the save section "achievements") and the account's (a
 * YAML file), announces unlocks (%LF_HOOK_ACHIEVEMENT_UNLOCKED, the
 * toasts) and writes the account's file after each change of it.  See
 * docs/achievements/achievements.org.
 */

#include "librefall.h"
#include "save/lf-save-migrations-private.h"

#include <yaml-glib.h>
#include <glib/gstdio.h>
#include <string.h>

#include "lf-achievements-data.h"

#define ACHIEVEMENTS_DATA_KEY   "lf-achievements"
#define ACHIEVEMENTS_HOOK_OWNER "achievements"
#define ACCOUNT_FILE_VERSION    (1)
#define CATALOGUE_VERSION       (1)

/* how a hook criterion moves */
typedef enum {
	RULE_COUNT,       /* +1 per matching event */
	RULE_VALUE,       /* the highest value of a field */
	RULE_DISTINCT     /* the different values of a field */
} RuleMode;

/* one criterion driven by a hook */
typedef struct {
	gchar       *achievement;
	gchar       *criterion;
	LfHookPoint  point;
	gboolean     player;      /* the subject must be the player */
	GPtrArray   *where_keys;  /* gchar * */
	GPtrArray   *where_globs; /* gchar *, lower case */
	RuleMode     mode;
	gchar       *field;       /* RULE_VALUE, RULE_DISTINCT */
} Rule;

typedef struct {
	gchar *id;
	gchar *name;
	gchar *owner;
} Category;

/* an achievement read from YAML, waiting for the whole file to pass */
typedef struct {
	LrgAchievement *achievement;
	GPtrArray      *rules;      /* Rule * */
} Staged;

struct _LfAchievements {
	GObject                parent_instance;

	LfConfig              *config;      /* owned, nullable */
	LfHookBus             *hooks;       /* owned, nullable */
	LrgAchievementManager *manager;
	LrgAchievementToasts  *toasts;
	GPtrArray             *categories;  /* Category * */
	GPtrArray             *rules;       /* Rule * */
	GHashTable            *owners;      /* achievement id -> owner */
	guint                  hook_ids[LF_HOOK_LAST];
	gchar                 *account_file;
	gboolean               loading;     /* restoring: no account writes */
	gboolean               section_seen; /* the save had our section */
	LfSession             *session;     /* weak */
	GArray                *session_hooks; /* guint */
};

enum {
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_TYPE(LfAchievements, lf_achievements, G_TYPE_OBJECT)

/* --- small records --- */

static void
rule_free(gpointer data)
{
	Rule *rule;

	rule = (Rule *)data;
	if (rule == NULL)
		return;
	g_free(rule->achievement);
	g_free(rule->criterion);
	g_ptr_array_unref(rule->where_keys);
	g_ptr_array_unref(rule->where_globs);
	g_free(rule->field);
	g_free(rule);
}

static void
category_free(gpointer data)
{
	Category *category;

	category = (Category *)data;
	g_free(category->id);
	g_free(category->name);
	g_free(category->owner);
	g_free(category);
}

static void
staged_free(gpointer data)
{
	Staged *staged;

	staged = (Staged *)data;
	g_clear_object(&staged->achievement);
	g_ptr_array_unref(staged->rules);
	g_free(staged);
}

static Category *
find_category(
	LfAchievements *self,
	const gchar    *id
){
	guint i;

	for (i = 0; i < self->categories->len; i++) {
		Category *category = (Category *)g_ptr_array_index(self->categories, i);

		if (g_strcmp0(category->id, id) == 0)
			return category;
	}
	return NULL;
}

static gboolean
enabled(LfAchievements *self)
{
	gboolean on;

	if (self->config == NULL)
		return TRUE;
	on = TRUE;
	g_object_get(self->config, "achievements-enabled", &on, NULL);
	return on;
}

static void
emit_changed(LfAchievements *self)
{
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

/* --- the account file --- */

/* the YAML of one criterion's state */
static YamlNode *
criterion_yaml(
	const gchar *id,
	gint64       current,
	GVariant    *keys
){
	g_autoptr(YamlMapping) entry = NULL;
	g_autoptr(YamlSequence) list = NULL;
	GVariantIter iter;
	const gchar *key;

	entry = yaml_mapping_new();
	yaml_mapping_set_string_member(entry, "id", id);
	yaml_mapping_set_int_member(entry, "count", current);
	list = yaml_sequence_new();
	g_variant_iter_init(&iter, keys);
	while (g_variant_iter_next(&iter, "&s", &key)) {
		g_autoptr(YamlNode) node = yaml_node_new_string(key);

		yaml_sequence_add_element(list, node);
	}
	yaml_mapping_set_sequence_member(entry, "keys", list);
	return yaml_node_new_mapping(entry);
}

gboolean
lf_achievements_save_account(
	LfAchievements  *self,
	GError         **error
){
	g_autoptr(GVariant) state = NULL;
	g_autoptr(YamlMapping) root = NULL;
	g_autoptr(YamlSequence) list = NULL;
	g_autoptr(YamlNode) root_node = NULL;
	g_autoptr(YamlGenerator) generator = NULL;
	g_autofree gchar *data = NULL;
	g_autofree gchar *dir = NULL;
	GVariantIter iter;
	GVariantIter *criteria;
	const gchar *id;
	gboolean unlocked;
	gint64 when;
	gint64 progress;
	gsize length;

	g_return_val_if_fail(LF_IS_ACHIEVEMENTS(self), FALSE);

	if (self->account_file == NULL)
		return TRUE;
	state = lrg_achievement_manager_save_state(self->manager, LRG_ACHIEVEMENT_SCOPE_ACCOUNT);
	list = yaml_sequence_new();
	g_variant_iter_init(&iter, state);
	while (g_variant_iter_next(&iter, "{&s(bxxa{s(xas)})}", &id, &unlocked, &when, &progress, &criteria)) {
		g_autoptr(YamlMapping) entry = NULL;
		g_autoptr(YamlSequence) parts = NULL;
		g_autoptr(YamlNode) node = NULL;
		const gchar *criterion;
		GVariant *keys;
		gint64 current;

		entry = yaml_mapping_new();
		yaml_mapping_set_string_member(entry, "id", id);
		yaml_mapping_set_boolean_member(entry, "unlocked", unlocked);
		yaml_mapping_set_int_member(entry, "time", when);
		yaml_mapping_set_int_member(entry, "progress", progress);
		parts = yaml_sequence_new();
		while (g_variant_iter_loop(criteria, "{&s(x@as)}", &criterion, &current, &keys)) {
			g_autoptr(YamlNode) part = criterion_yaml(criterion, current, keys);

			yaml_sequence_add_element(parts, part);
		}
		g_variant_iter_free(criteria);
		yaml_mapping_set_sequence_member(entry, "criteria", parts);
		node = yaml_node_new_mapping(entry);
		yaml_sequence_add_element(list, node);
	}
	root = yaml_mapping_new();
	yaml_mapping_set_int_member(root, "version", ACCOUNT_FILE_VERSION);
	yaml_mapping_set_sequence_member(root, "achievements", list);
	root_node = yaml_node_new_mapping(root);
	generator = yaml_generator_new();
	yaml_generator_set_root(generator, root_node);
	data = yaml_generator_to_data(generator, &length, error);
	if (data == NULL)
		return FALSE;
	dir = g_path_get_dirname(self->account_file);
	if (g_mkdir_with_parents(dir, 0700) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "cannot create %s", dir);
		return FALSE;
	}
	return g_file_set_contents(self->account_file, data, (gssize)length, error);
}

/* writes the account's file now, logging a failure (a full disk costs
 * the file, never the game) */
static void
write_account(LfAchievements *self)
{
	g_autoptr(GError) error = NULL;

	if (self->loading || self->account_file == NULL)
		return;
	if (!lf_achievements_save_account(self, &error))
		g_warning("achievements: %s: %s", self->account_file, error->message);
}

/* a YAML integer member, or @fallback */
static gint64
yaml_int(
	YamlMapping *mapping,
	const gchar *key,
	gint64       fallback
){
	return yaml_mapping_has_member(mapping, key) ? yaml_mapping_get_int_member(mapping, key) : fallback;
}

gboolean
lf_achievements_load_account(
	LfAchievements  *self,
	GError         **error
){
	g_autoptr(YamlParser) parser = NULL;
	g_autoptr(GError) local = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autofree gchar *text = NULL;
	GVariantBuilder builder;
	YamlMapping *root;
	YamlSequence *list;
	YamlNode *node;
	gsize length;
	guint i;

	g_return_val_if_fail(LF_IS_ACHIEVEMENTS(self), FALSE);

	g_variant_builder_init(&builder, G_VARIANT_TYPE(LRG_ACHIEVEMENT_STATE_TYPE));
	if (self->account_file == NULL ||
	    !g_file_get_contents(self->account_file, &text, &length, &local)) {
		if (local != NULL && !g_error_matches(local, G_FILE_ERROR, G_FILE_ERROR_NOENT)) {
			g_variant_builder_clear(&builder);
			g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", self->account_file, local->message);
			return FALSE;
		}
		/* no file: an empty account */
		goto apply;
	}

	/* --- parse and build the whole state before applying any of it --- */
	parser = yaml_parser_new();
	if (!yaml_parser_load_from_data(parser, text, (gssize)length, &local)) {
		g_variant_builder_clear(&builder);
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: %s", self->account_file, local->message);
		return FALSE;
	}
	node = yaml_parser_get_root(parser);
	if (node == NULL || yaml_node_get_node_type(node) == YAML_NODE_NULL)
		goto apply;
	if (yaml_node_get_node_type(node) != YAML_NODE_MAPPING) {
		g_variant_builder_clear(&builder);
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: expected a mapping", self->account_file);
		return FALSE;
	}
	root = yaml_node_get_mapping(node);
	if (yaml_int(root, "version", ACCOUNT_FILE_VERSION) != ACCOUNT_FILE_VERSION) {
		g_variant_builder_clear(&builder);
		g_set_error(error, LF_ERROR, LF_ERROR_UNKNOWN_VERSION, "%s: version %" G_GINT64_FORMAT " is not 1",
		            self->account_file, yaml_int(root, "version", 0));
		return FALSE;
	}
	list = yaml_mapping_has_member(root, "achievements") ?
	       yaml_mapping_get_sequence_member(root, "achievements") : NULL;
	for (i = 0; list != NULL && i < yaml_sequence_get_length(list); i++) {
		GVariantBuilder criteria;
		YamlMapping *entry;
		YamlSequence *parts;
		const gchar *id;
		guint k;

		node = yaml_sequence_get_element(list, i);
		entry = node != NULL && yaml_node_get_node_type(node) == YAML_NODE_MAPPING ?
		        yaml_node_get_mapping(node) : NULL;
		id = entry != NULL ? yaml_mapping_get_string_member(entry, "id") : NULL;
		if (id == NULL || *id == '\0') {
			g_variant_builder_clear(&builder);
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: entry %u has no id",
			            self->account_file, i);
			return FALSE;
		}
		g_variant_builder_init(&criteria, G_VARIANT_TYPE("a{s(xas)}"));
		parts = yaml_mapping_has_member(entry, "criteria") ?
		        yaml_mapping_get_sequence_member(entry, "criteria") : NULL;
		for (k = 0; parts != NULL && k < yaml_sequence_get_length(parts); k++) {
			GVariantBuilder keys;
			YamlMapping *part;
			YamlSequence *key_list;
			const gchar *criterion;
			guint n;

			node = yaml_sequence_get_element(parts, k);
			part = node != NULL && yaml_node_get_node_type(node) == YAML_NODE_MAPPING ?
			       yaml_node_get_mapping(node) : NULL;
			criterion = part != NULL ? yaml_mapping_get_string_member(part, "id") : NULL;
			if (criterion == NULL) {
				g_variant_builder_clear(&criteria);
				g_variant_builder_clear(&builder);
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: %s: criterion %u has no id",
				            self->account_file, id, k);
				return FALSE;
			}
			g_variant_builder_init(&keys, G_VARIANT_TYPE("as"));
			key_list = yaml_mapping_has_member(part, "keys") ?
			           yaml_mapping_get_sequence_member(part, "keys") : NULL;
			for (n = 0; key_list != NULL && n < yaml_sequence_get_length(key_list); n++) {
				const gchar *key = yaml_sequence_get_string_element(key_list, n);

				if (key != NULL)
					g_variant_builder_add(&keys, "s", key);
			}
			g_variant_builder_add(&criteria, "{s(xas)}", criterion, yaml_int(part, "count", 0), &keys);
		}
		g_variant_builder_add(&builder, "{s(bxxa{s(xas)})}", id,
		                      yaml_mapping_has_member(entry, "unlocked") &&
		                          yaml_mapping_get_boolean_member(entry, "unlocked"),
		                      yaml_int(entry, "time", 0), yaml_int(entry, "progress", 0), &criteria);
	}

apply:
	state = g_variant_ref_sink(g_variant_builder_end(&builder));
	self->loading = TRUE;
	lrg_achievement_manager_load_state(self->manager, LRG_ACHIEVEMENT_SCOPE_ACCOUNT, state, NULL);
	self->loading = FALSE;
	emit_changed(self);
	return TRUE;
}

void
lf_achievements_set_account_file(
	LfAchievements *self,
	const gchar    *path
){
	g_return_if_fail(LF_IS_ACHIEVEMENTS(self));

	g_free(self->account_file);
	self->account_file = g_strdup(path);
}

const gchar *
lf_achievements_get_account_file(LfAchievements *self)
{
	g_return_val_if_fail(LF_IS_ACHIEVEMENTS(self), NULL);
	return self->account_file;
}

/* --- the manager's signals --- */

static void
on_unlocked(
	LrgAchievementManager *manager,
	LrgAchievement        *achievement,
	gpointer               user_data
){
	LfAchievements *self;
	g_autoptr(LfHookEvent) event = NULL;

	(void)manager;
	self = LF_ACHIEVEMENTS(user_data);
	if (self->loading)
		return;
	lrg_achievement_toasts_push(self->toasts, achievement);
	if (self->hooks != NULL) {
		event = lf_hook_event_new(LF_HOOK_ACHIEVEMENT_UNLOCKED);
		lf_hook_event_set_string(event, "id", lrg_achievement_get_id(achievement));
		lf_hook_event_set_string(event, "name", lrg_achievement_get_name(achievement));
		lf_hook_event_set_string(event, "category", lrg_achievement_get_category(achievement));
		lf_hook_event_set_int(event, "points", (gint64)lrg_achievement_get_points(achievement));
		lf_hook_event_set_string(event, "scope", lf_enum_to_nick(LRG_TYPE_ACHIEVEMENT_SCOPE,
			(gint)lrg_achievement_get_scope(achievement)));
		lf_hook_event_set_string(event, "owner", lf_achievements_get_owner(self,
			lrg_achievement_get_id(achievement)));
		lf_hook_bus_emit(self->hooks, event);
	}
	if (lrg_achievement_get_scope(achievement) == LRG_ACHIEVEMENT_SCOPE_ACCOUNT)
		write_account(self);
	emit_changed(self);
}

static void
on_criterion_changed(
	LrgAchievementManager *manager,
	LrgAchievement        *achievement,
	const gchar           *criterion,
	gint64                 current,
	gint64                 target,
	gpointer               user_data
){
	LfAchievements *self;

	(void)manager;
	(void)criterion;
	(void)current;
	(void)target;
	self = LF_ACHIEVEMENTS(user_data);
	if (self->loading)
		return;
	/* the unlock that may follow writes the file itself */
	if (lrg_achievement_get_scope(achievement) == LRG_ACHIEVEMENT_SCOPE_ACCOUNT &&
	    !lrg_achievement_check_unlock(achievement))
		write_account(self);
	emit_changed(self);
}

/* --- the hooks --- */

static gboolean on_hook(LfHookEvent *event, gpointer user_data);

/* connects one handler for @point (once) */
static void
listen(
	LfAchievements *self,
	LfHookPoint     point
){
	if (self->hooks == NULL || point >= LF_HOOK_LAST || self->hook_ids[point] != 0)
		return;
	/* late: the achievement counts what the game already did */
	self->hook_ids[point] = lf_hook_bus_connect_full(self->hooks, point, ACHIEVEMENTS_HOOK_OWNER,
	                                                 on_hook, self, NULL, LF_HOOK_PRIORITY_LATE);
}

/* the field's text: strings as they are, numbers in decimal, booleans
 * "true" / "false"; NULL when the event has no such scalar field */
static gchar *
field_text(
	GVariant    *fields,
	const gchar *key
){
	g_autoptr(GVariant) value = NULL;

	value = g_variant_lookup_value(fields, key, NULL);
	if (value == NULL)
		return NULL;
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING))
		return g_variant_dup_string(value, NULL);
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT64))
		return g_strdup_printf("%" G_GINT64_FORMAT, g_variant_get_int64(value));
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT32))
		return g_strdup_printf("%d", g_variant_get_int32(value));
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_UINT64))
		return g_strdup_printf("%" G_GUINT64_FORMAT, g_variant_get_uint64(value));
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_BOOLEAN))
		return g_strdup(g_variant_get_boolean(value) ? "true" : "false");
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_DOUBLE))
		return g_strdup_printf("%g", g_variant_get_double(value));
	return g_variant_print(value, FALSE);
}

static gboolean
rule_matches(
	const Rule  *rule,
	LfHookEvent *event,
	GVariant    *fields
){
	guint i;

	if (rule->player && !LF_IS_PLAYER(lf_hook_event_get_subject(event)))
		return FALSE;
	for (i = 0; i < rule->where_keys->len; i++) {
		g_autofree gchar *text = NULL;
		g_autofree gchar *lower = NULL;

		text = field_text(fields, (const gchar *)g_ptr_array_index(rule->where_keys, i));
		if (text == NULL)
			return FALSE;
		lower = g_ascii_strdown(text, -1);
		if (!g_pattern_match_simple((const gchar *)g_ptr_array_index(rule->where_globs, i), lower))
			return FALSE;
	}
	return TRUE;
}

guint
lf_achievements_handle_event(
	LfAchievements *self,
	LfHookEvent    *event
){
	g_autoptr(GVariant) fields = NULL;
	LfHookPoint point;
	guint moved;
	guint i;

	g_return_val_if_fail(LF_IS_ACHIEVEMENTS(self), 0);
	g_return_val_if_fail(LF_IS_HOOK_EVENT(event), 0);

	if (!enabled(self))
		return 0;
	point = lf_hook_event_get_point(event);
	moved = 0;
	for (i = 0; i < self->rules->len; i++) {
		const Rule *rule = (const Rule *)g_ptr_array_index(self->rules, i);
		LrgAchievement *achievement;
		gboolean changed;

		if (rule->point != point)
			continue;
		achievement = lrg_achievement_manager_get(self->manager, rule->achievement);
		if (achievement == NULL || lrg_achievement_is_unlocked(achievement))
			continue;
		if (fields == NULL)
			fields = g_variant_ref_sink(lf_hook_event_to_variant(event));
		if (!rule_matches(rule, event, fields))
			continue;
		changed = FALSE;
		switch (rule->mode) {
		case RULE_VALUE: {
			g_autofree gchar *text = field_text(fields, rule->field);
			LrgAchievementCriterion *c = lrg_achievement_get_criterion(achievement, rule->criterion);
			gint64 value;

			if (text == NULL || c == NULL || !g_ascii_string_to_signed(text, 10, G_MININT64, G_MAXINT64,
			                                                           &value, NULL))
				break;
			/* the highest value seen: a lower level later moves nothing */
			if (value > lrg_achievement_criterion_get_current(c))
				changed = lrg_achievement_set_criterion_progress(achievement, rule->criterion, value);
			break;
		}
		case RULE_DISTINCT: {
			g_autofree gchar *text = field_text(fields, rule->field);

			if (text != NULL && *text != '\0')
				changed = lrg_achievement_add_criterion_key(achievement, rule->criterion, text);
			break;
		}
		case RULE_COUNT:
		default:
			changed = lrg_achievement_increment_criterion(achievement, rule->criterion, 1);
			break;
		}
		if (changed)
			moved++;
	}
	return moved;
}

static gboolean
on_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	lf_achievements_handle_event(LF_ACHIEVEMENTS(user_data), event);
	return FALSE;
}

/* --- the catalogue --- */

/* a YAML scalar member's text, NULL when absent */
static const gchar *
scalar(
	YamlMapping *mapping,
	const gchar *key
){
	YamlNode *node;

	if (!yaml_mapping_has_member(mapping, key))
		return NULL;
	node = yaml_mapping_get_member(mapping, key);
	if (node == NULL || yaml_node_get_node_type(node) != YAML_NODE_SCALAR)
		return NULL;
	return yaml_node_get_scalar(node);
}

/* a positive integer member, @fallback when absent; FALSE when broken */
static gboolean
positive(
	YamlMapping *mapping,
	const gchar *key,
	gint64       fallback,
	gint64      *out
){
	const gchar *text;

	text = scalar(mapping, key);
	if (text == NULL && !yaml_mapping_has_member(mapping, key)) {
		*out = fallback;
		return TRUE;
	}
	return text != NULL && g_ascii_string_to_signed(text, 10, 1, G_MAXINT32, out, NULL);
}

static gboolean
boolean_member(
	YamlMapping *mapping,
	const gchar *key,
	gboolean    *out,
	GError     **error,
	const gchar *where
){
	const gchar *text;

	text = scalar(mapping, key);
	if (text == NULL && !yaml_mapping_has_member(mapping, key)) {
		*out = FALSE;
		return TRUE;
	}
	if (text != NULL && (g_ascii_strcasecmp(text, "true") == 0 || g_ascii_strcasecmp(text, "yes") == 0)) {
		*out = TRUE;
		return TRUE;
	}
	if (text != NULL && (g_ascii_strcasecmp(text, "false") == 0 || g_ascii_strcasecmp(text, "no") == 0)) {
		*out = FALSE;
		return TRUE;
	}
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: '%s' is not true or false", where, key);
	return FALSE;
}

/* one criterion of an achievement: the libregnum criterion, and a rule
 * when it has a hook */
static gboolean
stage_criterion(
	Staged       *staged,
	YamlMapping  *entry,
	const gchar  *achievement,
	guint         index,
	GError      **error
){
	g_autoptr(LrgAchievementCriterion) criterion = NULL;
	g_autofree gchar *where = NULL;
	const gchar *id;
	const gchar *hook;
	const gchar *value;
	const gchar *distinct;
	gint64 count;
	Rule *rule;

	id = scalar(entry, "id");
	where = g_strdup_printf("achievement '%s', criterion %u", achievement, index);
	if (id == NULL || *id == '\0') {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: no id", where);
		return FALSE;
	}
	if (!positive(entry, "count", 1, &count)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: 'count' must be a whole number of 1 or more",
		            where);
		return FALSE;
	}
	criterion = lrg_achievement_criterion_new(id, scalar(entry, "description"), count);
	if (!lrg_achievement_add_criterion(staged->achievement, criterion)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: criterion '%s' twice", where, id);
		return FALSE;
	}
	hook = scalar(entry, "hook");
	value = scalar(entry, "value");
	distinct = scalar(entry, "distinct");
	if (hook == NULL) {
		if (value != NULL || distinct != NULL || yaml_mapping_has_member(entry, "where")) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: 'where', 'value' and 'distinct' need a 'hook'",
			            where);
			return FALSE;
		}
		return TRUE;
	}
	if (value != NULL && distinct != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: 'value' and 'distinct' together", where);
		return FALSE;
	}

	rule = g_new0(Rule, 1);
	rule->achievement = g_strdup(achievement);
	rule->criterion = g_strdup(id);
	rule->where_keys = g_ptr_array_new_with_free_func(g_free);
	rule->where_globs = g_ptr_array_new_with_free_func(g_free);
	g_ptr_array_add(staged->rules, rule);
	{
		gint point;

		if (!lf_enum_from_nick(LF_TYPE_HOOK_POINT, hook, &point) || point >= (gint)LF_HOOK_LAST) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: unknown hook '%s'", where, hook);
			return FALSE;
		}
		rule->point = (LfHookPoint)point;
	}
	if (!boolean_member(entry, "player", &rule->player, error, where))
		return FALSE;
	rule->mode = value != NULL ? RULE_VALUE : distinct != NULL ? RULE_DISTINCT : RULE_COUNT;
	rule->field = g_strdup(value != NULL ? value : distinct);
	if (yaml_mapping_has_member(entry, "where")) {
		YamlMapping *patterns;
		guint i;

		patterns = yaml_mapping_get_mapping_member(entry, "where");
		if (patterns == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: 'where' is not a mapping", where);
			return FALSE;
		}
		for (i = 0; i < yaml_mapping_get_size(patterns); i++) {
			YamlNode *node = yaml_mapping_get_value(patterns, i);

			if (node == NULL || yaml_node_get_node_type(node) != YAML_NODE_SCALAR) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: where '%s' is not a pattern", where,
				            yaml_mapping_get_key(patterns, i));
				return FALSE;
			}
			g_ptr_array_add(rule->where_keys, g_strdup(yaml_mapping_get_key(patterns, i)));
			g_ptr_array_add(rule->where_globs, g_ascii_strdown(yaml_node_get_scalar(node), -1));
		}
	}
	return TRUE;
}

/* one achievement: everything checked, nothing registered */
static Staged *
stage_achievement(
	LfAchievements  *self,
	YamlMapping     *entry,
	GPtrArray       *staged_list,
	GPtrArray       *new_categories,
	guint            index,
	GError         **error
){
	g_autofree gchar *where = NULL;
	const gchar *id;
	const gchar *name;
	const gchar *category;
	const gchar *scope;
	YamlSequence *criteria;
	gboolean hidden;
	gint64 points;
	Staged *staged;
	gint scope_value;
	guint i;

	id = scalar(entry, "id");
	name = scalar(entry, "name");
	where = g_strdup_printf("achievement %u", index);
	if (id == NULL || *id == '\0' || name == NULL || *name == '\0') {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: an id and a name are needed", where);
		return NULL;
	}
	g_free(where);
	where = g_strdup_printf("achievement '%s'", id);
	if (lrg_achievement_manager_get(self->manager, id) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s exists already", where);
		return NULL;
	}
	for (i = 0; i < staged_list->len; i++) {
		if (g_strcmp0(lrg_achievement_get_id(((Staged *)g_ptr_array_index(staged_list, i))->achievement),
		              id) == 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s twice", where);
			return NULL;
		}
	}
	category = scalar(entry, "category");
	if (category != NULL && find_category(self, category) == NULL) {
		gboolean known = FALSE;

		for (i = 0; i < new_categories->len && !known; i++)
			known = g_strcmp0(((Category *)g_ptr_array_index(new_categories, i))->id, category) == 0;
		if (!known) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: unknown category '%s'", where, category);
			return NULL;
		}
	}
	scope = scalar(entry, "scope");
	scope_value = LRG_ACHIEVEMENT_SCOPE_CHARACTER;
	if (scope != NULL && !lf_enum_from_nick(LRG_TYPE_ACHIEVEMENT_SCOPE, scope, &scope_value)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: scope '%s' is not character or account",
		            where, scope);
		return NULL;
	}
	points = 0;
	if (yaml_mapping_has_member(entry, "points")) {
		const gchar *text = scalar(entry, "points");

		if (text == NULL || !g_ascii_string_to_signed(text, 10, 0, 100000, &points, NULL)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: 'points' must be 0 .. 100000", where);
			return NULL;
		}
	}
	if (!boolean_member(entry, "hidden", &hidden, error, where))
		return NULL;

	staged = g_new0(Staged, 1);
	staged->rules = g_ptr_array_new_with_free_func(rule_free);
	staged->achievement = lrg_achievement_new(id, name, scalar(entry, "description"));
	lrg_achievement_set_category(staged->achievement, category);
	lrg_achievement_set_scope(staged->achievement, (LrgAchievementScope)scope_value);
	lrg_achievement_set_points(staged->achievement, (guint)points);
	lrg_achievement_set_hidden(staged->achievement, hidden);
	lrg_achievement_set_icon(staged->achievement, scalar(entry, "icon"));
	criteria = NULL;
	if (yaml_mapping_has_member(entry, "criteria")) {
		YamlNode *node = yaml_mapping_get_member(entry, "criteria");

		if (node != NULL && yaml_node_get_node_type(node) == YAML_NODE_SEQUENCE)
			criteria = yaml_node_get_sequence(node);
		else if (node != NULL && yaml_node_get_node_type(node) != YAML_NODE_NULL) {
			staged_free(staged);
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: 'criteria' is not a list", where);
			return NULL;
		}
	}
	for (i = 0; criteria != NULL && i < yaml_sequence_get_length(criteria); i++) {
		YamlNode *node = yaml_sequence_get_element(criteria, i);

		if (node == NULL || yaml_node_get_node_type(node) != YAML_NODE_MAPPING) {
			staged_free(staged);
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: criterion %u is not a mapping", where, i);
			return NULL;
		}
		if (!stage_criterion(staged, yaml_node_get_mapping(node), id, i, error)) {
			staged_free(staged);
			return NULL;
		}
	}
	return staged;
}

guint
lf_achievements_load_catalogue(
	LfAchievements  *self,
	const gchar     *text,
	gssize           length,
	const gchar     *owner,
	GError         **error
){
	g_autoptr(YamlParser) parser = NULL;
	g_autoptr(GPtrArray) staged = NULL;
	g_autoptr(GPtrArray) categories = NULL;
	g_autoptr(GError) local = NULL;
	YamlMapping *root;
	YamlNode *node;
	YamlSequence *list;
	guint i;

	g_return_val_if_fail(LF_IS_ACHIEVEMENTS(self), 0);
	g_return_val_if_fail(text != NULL, 0);
	g_return_val_if_fail(owner != NULL, 0);
	g_return_val_if_fail(error == NULL || *error == NULL, 0);

	parser = yaml_parser_new();
	if (!yaml_parser_load_from_data(parser, text, length, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "achievements: %s", local->message);
		return 0;
	}
	node = yaml_parser_get_root(parser);
	if (node == NULL || yaml_node_get_node_type(node) != YAML_NODE_MAPPING) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "achievements: expected a mapping");
		return 0;
	}
	root = yaml_node_get_mapping(node);
	if (yaml_int(root, "version", CATALOGUE_VERSION) != CATALOGUE_VERSION) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNKNOWN_VERSION, "achievements: version %" G_GINT64_FORMAT
		            " is not 1", yaml_int(root, "version", 0));
		return 0;
	}

	/* --- the categories --- */
	categories = g_ptr_array_new_with_free_func(category_free);
	if (yaml_mapping_has_member(root, "categories")) {
		list = yaml_mapping_get_sequence_member(root, "categories");
		if (list == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "achievements: 'categories' is not a list");
			return 0;
		}
		for (i = 0; i < yaml_sequence_get_length(list); i++) {
			YamlMapping *entry = yaml_sequence_get_mapping_element(list, i);
			const gchar *id = entry != NULL ? scalar(entry, "id") : NULL;
			Category *category;
			guint k;

			if (id == NULL || *id == '\0') {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "achievements: category %u has no id", i);
				return 0;
			}
			for (k = 0; k < categories->len; k++)
				if (g_strcmp0(((Category *)g_ptr_array_index(categories, k))->id, id) == 0)
					break;
			if (find_category(self, id) != NULL || k < categories->len) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "achievements: category '%s' exists already", id);
				return 0;
			}
			category = g_new0(Category, 1);
			category->id = g_strdup(id);
			category->name = g_strdup(scalar(entry, "name") != NULL ? scalar(entry, "name") : id);
			category->owner = g_strdup(owner);
			g_ptr_array_add(categories, category);
		}
	}

	/* --- the achievements, staged --- */
	staged = g_ptr_array_new_with_free_func(staged_free);
	if (yaml_mapping_has_member(root, "achievements")) {
		list = yaml_mapping_get_sequence_member(root, "achievements");
		if (list == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "achievements: 'achievements' is not a list");
			return 0;
		}
		for (i = 0; i < yaml_sequence_get_length(list); i++) {
			YamlMapping *entry = yaml_sequence_get_mapping_element(list, i);
			Staged *one;

			if (entry == NULL) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "achievements: entry %u is not a mapping", i);
				return 0;
			}
			one = stage_achievement(self, entry, staged, categories, i, error);
			if (one == NULL)
				return 0;
			g_ptr_array_add(staged, one);
		}
	}

	/* --- everything passed: apply --- */
	while (categories->len > 0)
		g_ptr_array_add(self->categories, g_ptr_array_steal_index(categories, 0));
	for (i = 0; i < staged->len; i++) {
		Staged *one = (Staged *)g_ptr_array_index(staged, i);
		const gchar *id = lrg_achievement_get_id(one->achievement);

		g_hash_table_replace(self->owners, g_strdup(id), g_strdup(owner));
		while (one->rules->len > 0) {
			Rule *rule = (Rule *)g_ptr_array_steal_index(one->rules, 0);

			listen(self, rule->point);
			g_ptr_array_add(self->rules, rule);
		}
		/* the manager takes the reference; waiting state applies now */
		self->loading = TRUE;
		lrg_achievement_manager_register(self->manager, (LrgAchievement *)g_steal_pointer(&one->achievement));
		self->loading = FALSE;
	}
	emit_changed(self);
	return staged->len;
}

gboolean
lf_achievements_add(
	LfAchievements  *self,
	gpointer         achievement,
	const gchar     *owner,
	GError         **error
){
	const gchar *id;
	const gchar *category;

	g_return_val_if_fail(LF_IS_ACHIEVEMENTS(self), FALSE);
	g_return_val_if_fail(LRG_IS_ACHIEVEMENT(achievement), FALSE);
	g_return_val_if_fail(owner != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	id = lrg_achievement_get_id(achievement);
	category = lrg_achievement_get_category(achievement);
	if (id == NULL || *id == '\0' || lrg_achievement_manager_get(self->manager, id) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "achievement '%s' exists already or has no id",
		            id != NULL ? id : "");
		return FALSE;
	}
	if (category != NULL && find_category(self, category) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "achievement '%s': unknown category '%s'", id, category);
		return FALSE;
	}
	g_hash_table_replace(self->owners, g_strdup(id), g_strdup(owner));
	self->loading = TRUE;
	lrg_achievement_manager_register(self->manager, (LrgAchievement *)g_object_ref(achievement));
	self->loading = FALSE;
	emit_changed(self);
	return TRUE;
}

guint
lf_achievements_remove_owner(
	LfAchievements *self,
	const gchar    *owner
){
	g_autoptr(GPtrArray) ids = NULL;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	guint i;

	g_return_val_if_fail(LF_IS_ACHIEVEMENTS(self), 0);
	g_return_val_if_fail(owner != NULL, 0);

	ids = g_ptr_array_new_with_free_func(g_free);
	g_hash_table_iter_init(&iter, self->owners);
	while (g_hash_table_iter_next(&iter, &key, &value))
		if (g_strcmp0((const gchar *)value, owner) == 0)
			g_ptr_array_add(ids, g_strdup((const gchar *)key));
	for (i = 0; i < ids->len; i++) {
		const gchar *id = (const gchar *)g_ptr_array_index(ids, i);
		guint k;

		lrg_achievement_manager_unregister(self->manager, id);
		g_hash_table_remove(self->owners, id);
		for (k = self->rules->len; k > 0; k--)
			if (g_strcmp0(((Rule *)g_ptr_array_index(self->rules, k - 1))->achievement, id) == 0)
				g_ptr_array_remove_index(self->rules, k - 1);
	}
	for (i = self->categories->len; i > 0; i--)
		if (g_strcmp0(((Category *)g_ptr_array_index(self->categories, i - 1))->owner, owner) == 0)
			g_ptr_array_remove_index(self->categories, i - 1);
	if (ids->len > 0)
		emit_changed(self);
	return ids->len;
}

gboolean
lf_achievements_add_category(
	LfAchievements *self,
	const gchar    *id,
	const gchar    *name,
	const gchar    *owner
){
	Category *category;

	g_return_val_if_fail(LF_IS_ACHIEVEMENTS(self), FALSE);
	g_return_val_if_fail(id != NULL && name != NULL, FALSE);

	if (*id == '\0' || find_category(self, id) != NULL)
		return FALSE;
	category = g_new0(Category, 1);
	category->id = g_strdup(id);
	category->name = g_strdup(name);
	category->owner = g_strdup(owner);
	g_ptr_array_add(self->categories, category);
	emit_changed(self);
	return TRUE;
}

gchar **
lf_achievements_get_categories(LfAchievements *self)
{
	gchar **ids;
	guint i;

	g_return_val_if_fail(LF_IS_ACHIEVEMENTS(self), NULL);

	ids = g_new0(gchar *, self->categories->len + 1);
	for (i = 0; i < self->categories->len; i++)
		ids[i] = g_strdup(((Category *)g_ptr_array_index(self->categories, i))->id);
	return ids;
}

const gchar *
lf_achievements_get_category_name(
	LfAchievements *self,
	const gchar    *id
){
	Category *category;

	g_return_val_if_fail(LF_IS_ACHIEVEMENTS(self), NULL);

	category = id != NULL ? find_category(self, id) : NULL;
	return category != NULL ? category->name : NULL;
}

/* --- queries and changes --- */

gpointer
lf_achievements_get_manager(LfAchievements *self)
{
	g_return_val_if_fail(LF_IS_ACHIEVEMENTS(self), NULL);
	return self->manager;
}

gpointer
lf_achievements_get_toasts(LfAchievements *self)
{
	g_return_val_if_fail(LF_IS_ACHIEVEMENTS(self), NULL);
	return self->toasts;
}

gpointer
lf_achievements_get(
	LfAchievements *self,
	const gchar    *id
){
	g_return_val_if_fail(LF_IS_ACHIEVEMENTS(self), NULL);
	g_return_val_if_fail(id != NULL, NULL);
	return lrg_achievement_manager_get(self->manager, id);
}

const gchar *
lf_achievements_get_owner(
	LfAchievements *self,
	const gchar    *id
){
	g_return_val_if_fail(LF_IS_ACHIEVEMENTS(self), NULL);
	g_return_val_if_fail(id != NULL, NULL);
	return (const gchar *)g_hash_table_lookup(self->owners, id);
}

gchar *
lf_achievements_describe(
	LfAchievements *self,
	const gchar    *id
){
	LrgAchievement *achievement;
	GPtrArray *criteria;
	GString *text;
	guint i;

	g_return_val_if_fail(LF_IS_ACHIEVEMENTS(self), NULL);
	g_return_val_if_fail(id != NULL, NULL);

	achievement = lrg_achievement_manager_get(self->manager, id);
	if (achievement == NULL)
		return NULL;
	if (lrg_achievement_is_hidden(achievement) && !lrg_achievement_is_unlocked(achievement))
		return g_strdup("Hidden");
	text = g_string_new(NULL);
	criteria = lrg_achievement_get_criteria(achievement);
	for (i = 0; i < criteria->len; i++) {
		LrgAchievementCriterion *c = (LrgAchievementCriterion *)g_ptr_array_index(criteria, i);
		const gchar *what = lrg_achievement_criterion_get_description(c);

		if (text->len > 0)
			g_string_append_c(text, '\n');
		/* an achievement earned by hand shows its criteria done */
		g_string_append_printf(text, "%s: %" G_GINT64_FORMAT "/%" G_GINT64_FORMAT,
		                       what != NULL ? what : lrg_achievement_criterion_get_id(c),
		                       lrg_achievement_is_unlocked(achievement) ? lrg_achievement_criterion_get_target(c)
		                                                                : lrg_achievement_criterion_get_current(c),
		                       lrg_achievement_criterion_get_target(c));
	}
	if (lrg_achievement_is_unlocked(achievement)) {
		GDateTime *when = lrg_achievement_get_unlock_time(achievement);
		g_autoptr(GDateTime) local = when != NULL ? g_date_time_to_local(when) : NULL;
		g_autofree gchar *date = local != NULL ? g_date_time_format(local, "%Y-%m-%d") : NULL;

		if (text->len > 0)
			g_string_append_c(text, '\n');
		g_string_append_printf(text, "Earned %s", date != NULL ? date : "");
	}
	return g_string_free(text, FALSE);
}

gboolean
lf_achievements_unlock(
	LfAchievements *self,
	const gchar    *id
){
	g_return_val_if_fail(LF_IS_ACHIEVEMENTS(self), FALSE);
	g_return_val_if_fail(id != NULL, FALSE);
	return lrg_achievement_manager_unlock(self->manager, id);
}

gboolean
lf_achievements_progress(
	LfAchievements *self,
	const gchar    *id,
	const gchar    *criterion,
	gint64          amount
){
	LrgAchievement *achievement;

	g_return_val_if_fail(LF_IS_ACHIEVEMENTS(self), FALSE);
	g_return_val_if_fail(id != NULL && criterion != NULL, FALSE);

	achievement = lrg_achievement_manager_get(self->manager, id);
	return achievement != NULL && lrg_achievement_increment_criterion(achievement, criterion, amount);
}

guint
lf_achievements_count(
	LfAchievements *self,
	const gchar    *category,
	guint          *unlocked,
	guint          *points,
	guint          *total_points
){
	g_autoptr(GPtrArray) list = NULL;
	guint got;

	g_return_val_if_fail(LF_IS_ACHIEVEMENTS(self), 0);

	got = lrg_achievement_manager_count_points(self->manager, category, points, total_points);
	if (unlocked != NULL)
		*unlocked = got;
	list = lrg_achievement_manager_list(self->manager, category);
	return list->len;
}

/* --- the character's state --- */

GVariant *
lf_achievements_save_state(LfAchievements *self)
{
	g_return_val_if_fail(LF_IS_ACHIEVEMENTS(self), NULL);
	return lrg_achievement_manager_save_state(self->manager, LRG_ACHIEVEMENT_SCOPE_CHARACTER);
}

gboolean
lf_achievements_restore_state(
	LfAchievements  *self,
	GVariant        *state,
	GError         **error
){
	g_autoptr(GError) local = NULL;
	gboolean ok;

	g_return_val_if_fail(LF_IS_ACHIEVEMENTS(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	self->loading = TRUE;
	ok = lrg_achievement_manager_load_state(self->manager, LRG_ACHIEVEMENT_SCOPE_CHARACTER, state, &local);
	self->loading = FALSE;
	if (!ok) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "achievements: %s", local->message);
		return FALSE;
	}
	emit_changed(self);
	return TRUE;
}

void
lf_achievements_reset_character(LfAchievements *self)
{
	g_return_if_fail(LF_IS_ACHIEVEMENTS(self));

	lrg_achievement_manager_reset_scope(self->manager, LRG_ACHIEVEMENT_SCOPE_CHARACTER);
	lrg_achievement_toasts_clear(self->toasts);
	emit_changed(self);
}

/* --- GObject --- */

static void
lf_achievements_dispose(GObject *object)
{
	LfAchievements *self;
	guint i;

	self = LF_ACHIEVEMENTS(object);
	if (self->hooks != NULL) {
		for (i = 0; i < LF_HOOK_LAST; i++) {
			if (self->hook_ids[i] != 0)
				lf_hook_bus_disconnect(self->hooks, self->hook_ids[i]);
			self->hook_ids[i] = 0;
		}
		for (i = 0; i < self->session_hooks->len; i++)
			lf_hook_bus_disconnect(self->hooks, g_array_index(self->session_hooks, guint, i));
		g_array_set_size(self->session_hooks, 0);
	}
	if (self->manager != NULL)
		g_signal_handlers_disconnect_by_data(self->manager, self);
	if (self->toasts != NULL)
		lrg_achievement_toasts_follow(self->toasts, NULL);
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	g_clear_object(&self->hooks);
	g_clear_object(&self->config);
	g_clear_object(&self->toasts);
	g_clear_object(&self->manager);
	G_OBJECT_CLASS(lf_achievements_parent_class)->dispose(object);
}

static void
lf_achievements_finalize(GObject *object)
{
	LfAchievements *self;

	self = LF_ACHIEVEMENTS(object);
	g_ptr_array_unref(self->categories);
	g_ptr_array_unref(self->rules);
	g_hash_table_unref(self->owners);
	g_array_unref(self->session_hooks);
	g_free(self->account_file);
	G_OBJECT_CLASS(lf_achievements_parent_class)->finalize(object);
}

static void
lf_achievements_class_init(LfAchievementsClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_achievements_dispose;
	object_class->finalize = lf_achievements_finalize;

	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
	                                       0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lf_achievements_init(LfAchievements *self)
{
	self->manager = lrg_achievement_manager_new();
	self->toasts = lrg_achievement_toasts_new();
	self->categories = g_ptr_array_new_with_free_func(category_free);
	self->rules = g_ptr_array_new_with_free_func(rule_free);
	self->owners = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	self->session_hooks = g_array_new(FALSE, FALSE, sizeof(guint));
	g_signal_connect(self->manager, "achievement-unlocked", G_CALLBACK(on_unlocked), self);
	g_signal_connect(self->manager, "criterion-changed", G_CALLBACK(on_criterion_changed), self);
}

LfAchievements *
lf_achievements_new(
	LfConfig   *config,
	LfHookBus  *hooks,
	GError    **error
){
	g_autoptr(LfAchievements) self = NULL;

	g_return_val_if_fail(config == NULL || LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(hooks == NULL || LF_IS_HOOK_BUS(hooks), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	self = (LfAchievements *)g_object_new(LF_TYPE_ACHIEVEMENTS, NULL);
	self->config = config != NULL ? (LfConfig *)g_object_ref(config) : NULL;
	self->hooks = hooks != NULL ? (LfHookBus *)g_object_ref(hooks) : NULL;
	if (config != NULL) {
		gdouble seconds = 5.0;

		g_object_get(config, "ui-achievement-toast-seconds", &seconds, NULL);
		g_object_set(self->toasts, "duration", seconds, NULL);
	}
	if (lf_achievements_load_catalogue(self, lf_achievements_catalogue, -1, LF_ACHIEVEMENTS_BUILTIN_OWNER,
	                                   error) == 0)
		return NULL;
	return (LfAchievements *)g_steal_pointer(&self);
}

/* --- attached to a session --- */

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_achievements_save_state(LF_ACHIEVEMENTS(user_data));
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GError) local = NULL;
	LfAchievements *self;

	(void)error;
	self = LF_ACHIEVEMENTS(user_data);
	self->section_seen = TRUE;
	/* a broken section costs the achievements, never the character */
	if (!lf_achievements_restore_state(self, state, &local))
		g_message("achievements: save section skipped: %s", local->message);
	return TRUE;
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_achievements_reset_character(LF_ACHIEVEMENTS(user_data));
	return FALSE;
}

/* after every section: a save without ours is a character without any */
static gboolean
on_load(
	LfHookEvent *event,
	gpointer     user_data
){
	LfAchievements *self;

	(void)event;
	self = LF_ACHIEVEMENTS(user_data);
	if (!self->section_seen)
		lf_achievements_reset_character(self);
	lrg_achievement_toasts_clear(self->toasts);
	self->section_seen = FALSE;
	return FALSE;
}

static gboolean
on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	lrg_achievement_toasts_update(LF_ACHIEVEMENTS(user_data)->toasts,
	                              lf_hook_event_get_double(event, "delta", 0.0));
	return FALSE;
}

static void
connect_session_hook(
	LfAchievements *self,
	LfHookPoint     point,
	LfHookFunc      func,
	gint            priority
){
	guint id;

	id = lf_hook_bus_connect_full(self->hooks, point, ACHIEVEMENTS_HOOK_OWNER, func, self, NULL, priority);
	g_array_append_val(self->session_hooks, id);
}

LfAchievements *
lf_achievements_attach(LfSession *session)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	LfAchievements *self;
	LfSaveGame *save;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_achievements_get_for_session(session);
	if (self != NULL)
		return self;
	self = lf_achievements_new(lf_session_get_config(session), lf_session_get_hooks(session), &error);
	if (self == NULL) {
		g_warning("achievements: the built-in catalogue: %s", error->message);
		return NULL;
	}
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), ACHIEVEMENTS_DATA_KEY, self, g_object_unref);
	if (self->hooks != NULL) {
		connect_session_hook(self, LF_HOOK_NEW_GAME, on_new_game, -95);
		connect_session_hook(self, LF_HOOK_LOAD, on_load, LF_HOOK_PRIORITY_LATE);
		connect_session_hook(self, LF_HOOK_POST_UPDATE, on_post_update, 0);
	}
	save = lf_session_get_save_game(session);
	if (save != NULL)
		lf_save_game_register_section(save, LF_ACHIEVEMENTS_SAVE_SECTION, LF_SAVE_VERSION_ACHIEVEMENTS,
		                              section_save, section_load, g_object_ref(self), g_object_unref);
	/* the account's progress (profiles choose the file in U8.6) */
	path = g_build_filename(g_get_user_data_dir(), "librefall", LF_ACHIEVEMENTS_FILE_NAME, NULL);
	lf_achievements_set_account_file(self, path);
	if (!lf_achievements_load_account(self, &error)) {
		g_autofree gchar *aside = g_strdup_printf("%s.broken", path);

		/* never overwrite what could not be read: it is kept aside */
		g_warning("achievements: %s (kept as %s)", error->message, aside);
		if (g_rename(path, aside) != 0)
			lf_achievements_set_account_file(self, NULL);
	}
	return self;
}

LfAchievements *
lf_achievements_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfAchievements *)g_object_get_data(G_OBJECT(session), ACHIEVEMENTS_DATA_KEY);
}
