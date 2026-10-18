/*
 * lf-feature-list.c - the features pane's model
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.6.  The groups are tables of LfConfig property names (the
 * enhancements group is every boolean "enhancements-*" property); the
 * features come from the feature registry.  Saving loads the user file
 * into a fresh LfConfig, copies only the named settings into it and
 * writes it back, as the options window does.  See
 * docs/frontend/features.org.
 */

#include "librefall.h"

#include <string.h>

/* one group of boolean options */
typedef struct {
	const gchar        *title;
	const gchar *const *keys;
} OptionGroup;

static const gchar *const hud_keys[] = {
	"ui-modern-hud", "ui-quest-tracker", "ui-quest-beacon", "ui-quest-herald", "ui-action-bars",
	"ui-world-tooltips", "ui-quick-loot", "ui-target-frame", "ui-pickup-feed", "ui-hit-numbers",
	"ui-damage-flash", "ui-mode-wheel", "ui-achievement-toasts", NULL
};

static const gchar *const quest_keys[] = {
	"quests-auto-track", "quests-prompts-ask-again", NULL
};

static const gchar *const achievement_keys[] = {
	"achievements-enabled", NULL
};

static const gchar *const front_end_keys[] = {
	"ui-tutorials", "ui-loading-screenshots", "debug-console", NULL
};

/* M10 (U10.3) */
static const gchar *const steeds_keys[] = {
	"steeds-enabled", "steeds-follow", "steeds-care", "steeds-yards", NULL
};

static const OptionGroup groups[] = {
	{ "Modern HUD", hud_keys },
	{ "Quests", quest_keys },
	{ "Achievements", achievement_keys },
	{ "Front end", front_end_keys },
	{ "Steeds", steeds_keys }
};

#define ENHANCEMENTS_PREFIX "enhancements-"

G_DEFINE_BOXED_TYPE(LfFeatureRow, lf_feature_row, lf_feature_row_copy, lf_feature_row_free)

LfFeatureRow *
lf_feature_row_copy(const LfFeatureRow *row)
{
	LfFeatureRow *copy;

	g_return_val_if_fail(row != NULL, NULL);

	copy = g_new0(LfFeatureRow, 1);
	copy->key = g_strdup(row->key);
	copy->group = g_strdup(row->group);
	copy->name = g_strdup(row->name);
	copy->description = g_strdup(row->description);
	copy->enabled = row->enabled;
	return copy;
}

void
lf_feature_row_free(LfFeatureRow *row)
{
	if (row == NULL)
		return;
	g_free(row->key);
	g_free(row->group);
	g_free(row->name);
	g_free(row->description);
	g_free(row);
}

/* "ui-quick-loot" -> "Quick loot" (the section's word dropped) */
static gchar *
humanize(const gchar *key)
{
	const gchar *rest;
	gchar *name;
	gchar *p;

	rest = strchr(key, '-');
	rest = rest != NULL && rest[1] != '\0' ? rest + 1 : key;
	name = g_strdup(rest);
	for (p = name; *p != '\0'; p++)
		if (*p == '-')
			*p = ' ';
	name[0] = g_ascii_toupper(name[0]);
	return name;
}

/* the boolean property @key, or NULL */
static GParamSpec *
bool_pspec(
	LfConfig    *config,
	const gchar *key
){
	GParamSpec *pspec;

	pspec = g_object_class_find_property(G_OBJECT_GET_CLASS(config), key);
	return pspec != NULL && G_PARAM_SPEC_VALUE_TYPE(pspec) == G_TYPE_BOOLEAN ? pspec : NULL;
}

/* the class of the registered feature @id (unref it), or NULL */
static LfFeatureClass *
feature_class(const gchar *id)
{
	g_autoptr(GArray) types = NULL;
	guint i;

	lf_feature_registry_ensure_builtin();
	types = lf_feature_registry_list();
	for (i = 0; i < types->len; i++) {
		LfFeatureClass *klass;

		klass = (LfFeatureClass *)g_type_class_ref(g_array_index(types, GType, i));
		if (g_strcmp0(klass->id, id) == 0)
			return klass;
		g_type_class_unref(klass);
	}
	return NULL;
}

static void
add_option_row(
	GPtrArray   *rows,
	LfConfig    *config,
	const gchar *group,
	GParamSpec  *pspec
){
	LfFeatureRow *row;
	gboolean value;

	g_object_get(config, pspec->name, &value, NULL);
	row = g_new0(LfFeatureRow, 1);
	row->key = g_strdup(pspec->name);
	row->group = g_strdup(group);
	row->name = humanize(pspec->name);
	row->description = g_strdup(g_param_spec_get_blurb(pspec));
	row->enabled = value;
	g_ptr_array_add(rows, row);
}

GPtrArray *
lf_feature_list_collect(LfConfig *config)
{
	g_autoptr(GArray) types = NULL;
	g_autofree GParamSpec **pspecs = NULL;
	GPtrArray *rows;
	guint n;
	guint i;
	guint g;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);

	rows = g_ptr_array_new_with_free_func((GDestroyNotify)lf_feature_row_free);

	/* --- the registered features --- */
	lf_feature_registry_ensure_builtin();
	types = lf_feature_registry_list();
	for (i = 0; i < types->len; i++) {
		g_autoptr(GTypeClass) klass = NULL;
		LfFeatureClass *fc;
		LfFeatureRow *row;

		klass = (GTypeClass *)g_type_class_ref(g_array_index(types, GType, i));
		fc = (LfFeatureClass *)klass;
		row = g_new0(LfFeatureRow, 1);
		row->key = g_strdup_printf("%s%s", LF_FEATURE_LIST_FEATURE_PREFIX, fc->id);
		row->group = g_strdup("Features");
		/* a feature id has no section word to drop: "third-person-body"
		 * -> "Third person body" */
		row->name = g_strdelimit(g_strdup(fc->id), "-", ' ');
		row->name[0] = g_ascii_toupper(row->name[0]);
		row->description = g_strdup(fc->description != NULL ? fc->description : "");
		row->enabled = lf_config_feature_is_enabled(config, fc->id, fc->default_enabled);
		g_ptr_array_add(rows, row);
	}

	/* --- the M8 groups --- */
	for (g = 0; g < G_N_ELEMENTS(groups); g++)
		for (i = 0; groups[g].keys[i] != NULL; i++) {
			GParamSpec *pspec = bool_pspec(config, groups[g].keys[i]);

			if (pspec != NULL)
				add_option_row(rows, config, groups[g].title, pspec);
		}

	/* --- every boolean enhancement --- */
	pspecs = g_object_class_list_properties(G_OBJECT_GET_CLASS(config), &n);
	for (i = 0; i < n; i++)
		if (g_str_has_prefix(pspecs[i]->name, ENHANCEMENTS_PREFIX) &&
		    G_PARAM_SPEC_VALUE_TYPE(pspecs[i]) == G_TYPE_BOOLEAN)
			add_option_row(rows, config, "Enhancements", pspecs[i]);
	return rows;
}

gboolean
lf_feature_list_is_known(const gchar *key)
{
	g_autoptr(LfConfig) config = NULL;
	guint g;
	guint i;

	if (key == NULL)
		return FALSE;
	if (g_str_has_prefix(key, LF_FEATURE_LIST_FEATURE_PREFIX)) {
		LfFeatureClass *klass = feature_class(key + strlen(LF_FEATURE_LIST_FEATURE_PREFIX));

		if (klass == NULL)
			return FALSE;
		g_type_class_unref(klass);
		return TRUE;
	}
	for (g = 0; g < G_N_ELEMENTS(groups); g++)
		for (i = 0; groups[g].keys[i] != NULL; i++)
			if (strcmp(groups[g].keys[i], key) == 0)
				return TRUE;
	config = lf_config_new();
	return g_str_has_prefix(key, ENHANCEMENTS_PREFIX) && bool_pspec(config, key) != NULL;
}

gboolean
lf_feature_list_get(
	LfConfig    *config,
	const gchar *key
){
	gboolean value;

	g_return_val_if_fail(LF_IS_CONFIG(config), FALSE);

	if (!lf_feature_list_is_known(key))
		return FALSE;
	if (g_str_has_prefix(key, LF_FEATURE_LIST_FEATURE_PREFIX)) {
		LfFeatureClass *klass = feature_class(key + strlen(LF_FEATURE_LIST_FEATURE_PREFIX));

		value = lf_config_feature_is_enabled(config, klass->id, klass->default_enabled);
		g_type_class_unref(klass);
		return value;
	}
	g_object_get(config, key, &value, NULL);
	return value;
}

gboolean
lf_feature_list_set(
	LfConfig    *config,
	const gchar *key,
	gboolean     enabled
){
	g_return_val_if_fail(LF_IS_CONFIG(config), FALSE);

	if (!lf_feature_list_is_known(key))
		return FALSE;
	if (g_str_has_prefix(key, LF_FEATURE_LIST_FEATURE_PREFIX))
		lf_config_set_feature_enabled(config, key + strlen(LF_FEATURE_LIST_FEATURE_PREFIX), enabled);
	else
		g_object_set(config, key, enabled, NULL);
	return TRUE;
}

gboolean
lf_feature_list_save(
	LfConfig            *config,
	const gchar * const *keys,
	const gchar         *path,
	GError             **error
){
	g_autoptr(LfConfig) base = NULL;
	g_autofree gchar *user = NULL;
	g_autofree gchar *found = NULL;
	guint i;

	g_return_val_if_fail(LF_IS_CONFIG(config), FALSE);
	g_return_val_if_fail(keys != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* --- every key is checked before anything is read or written --- */
	for (i = 0; keys[i] != NULL; i++) {
		if (g_str_has_prefix(keys[i], LF_FEATURE_LIST_FEATURE_PREFIX) ||
		    g_object_class_find_property(G_OBJECT_GET_CLASS(config), keys[i]) != NULL)
			continue;
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "unknown setting '%s'", keys[i]);
		return FALSE;
	}

	/* --- the user file as it is, else what the search finds --- */
	user = path != NULL ? g_strdup(path) : lf_config_get_user_yaml_path();
	base = lf_config_new();
	found = g_file_test(user, G_FILE_TEST_EXISTS) ? g_strdup(user) : lf_config_find_yaml(NULL);
	if (found != NULL && !lf_config_load_yaml_file(base, found, error)) {
		g_prefix_error(error, "%s is not saved over: ", found);
		return FALSE;
	}

	/* --- only the named settings change --- */
	for (i = 0; keys[i] != NULL; i++) {
		if (g_str_has_prefix(keys[i], LF_FEATURE_LIST_FEATURE_PREFIX)) {
			const gchar *id = keys[i] + strlen(LF_FEATURE_LIST_FEATURE_PREFIX);
			LfFeatureClass *klass = feature_class(id);
			gboolean fallback = klass != NULL ? klass->default_enabled : FALSE;

			if (klass != NULL)
				g_type_class_unref(klass);
			lf_config_set_feature_enabled(base, id, lf_config_feature_is_enabled(config, id, fallback));
		} else {
			GValue value = G_VALUE_INIT;
			GParamSpec *pspec = g_object_class_find_property(G_OBJECT_GET_CLASS(config), keys[i]);

			g_value_init(&value, pspec->value_type);
			g_object_get_property(G_OBJECT(config), pspec->name, &value);
			g_object_set_property(G_OBJECT(base), pspec->name, &value);
			g_value_unset(&value);
		}
	}
	return lf_config_save_yaml_file(base, user, error);
}
