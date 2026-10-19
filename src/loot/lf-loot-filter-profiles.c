/*
 * lf-loot-filter-profiles.c - the loot filter's presets and profile files
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M21 unit U21.4.  The built-in presets are YAML profiles embedded here
 * (they go through the same reader as a hand-written file, so they double
 * as the format's examples), and the saved profiles are YAML files in the
 * "loot-filters" directory beside the user configuration: never in the
 * save game.  See docs/items/loot-filter.org.
 */

#include "librefall.h"
#include "loot/lf-loot-filter.h"

#include <string.h>
#include <glib/gstdio.h>

/* "classic": the Off preset, Daggerfall's looting */
#define PRESET_CLASSIC \
	"version: 1\n" \
	"name: \"classic\"\n" \
	"default: show\n" \
	"rules: []\n"

/* "hoarder": take everything, and say so when something good drops */
#define PRESET_HOARDER \
	"version: 1\n" \
	"name: \"hoarder\"\n" \
	"default: take\n" \
	"rules:\n" \
	"  - name: \"Artifacts\"\n" \
	"    action: take\n" \
	"    color: \"#e6cc80\"\n" \
	"    when:\n" \
	"      kinds: [artifact]\n" \
	"  - name: \"Epic and better\"\n" \
	"    action: take\n" \
	"    color: \"#a335ee\"\n" \
	"    when:\n" \
	"      tier-min: epic\n"

/* "valuables": quest items, gold and what is worth carrying; the rest stays hidden */
#define PRESET_VALUABLES \
	"version: 1\n" \
	"name: \"valuables\"\n" \
	"default: hide\n" \
	"rules:\n" \
	"  - name: \"Quest items\"\n" \
	"    action: take\n" \
	"    when:\n" \
	"      kinds: [quest]\n" \
	"  - name: \"Gold\"\n" \
	"    action: take\n" \
	"    when:\n" \
	"      kinds: [gold, currency]\n" \
	"  - name: \"Artifacts\"\n" \
	"    action: take\n" \
	"    color: \"#e6cc80\"\n" \
	"    when:\n" \
	"      kinds: [artifact]\n" \
	"  - name: \"Rare and better\"\n" \
	"    action: take\n" \
	"    color: \"#0070dd\"\n" \
	"    when:\n" \
	"      tier-min: rare\n" \
	"  - name: \"Worth 100 gold\"\n" \
	"    action: show\n" \
	"    color: \"#ffffff\"\n" \
	"    when:\n" \
	"      value-min: 100\n" \
	"  - name: \"Gems, jewellery and potions\"\n" \
	"    action: show\n" \
	"    when:\n" \
	"      kinds: [gem, jewellery, potion, magic-item]\n"

/* "rare-and-better": only rarity colours blue and up, each in its own colour */
#define PRESET_RARE \
	"version: 1\n" \
	"name: \"rare-and-better\"\n" \
	"default: hide\n" \
	"rules:\n" \
	"  - name: \"Quest items\"\n" \
	"    action: take\n" \
	"    when:\n" \
	"      kinds: [quest]\n" \
	"  - name: \"Gold\"\n" \
	"    action: take\n" \
	"    when:\n" \
	"      kinds: [gold, currency]\n" \
	"  - name: \"Artifacts\"\n" \
	"    action: show\n" \
	"    color: \"#e6cc80\"\n" \
	"    when:\n" \
	"      tier-min: artifact\n" \
	"  - name: \"Legendary\"\n" \
	"    action: show\n" \
	"    color: \"#ff8000\"\n" \
	"    when:\n" \
	"      tier-min: legendary\n" \
	"  - name: \"Epic\"\n" \
	"    action: show\n" \
	"    color: \"#a335ee\"\n" \
	"    when:\n" \
	"      tier-min: epic\n" \
	"  - name: \"Rare\"\n" \
	"    action: show\n" \
	"    color: \"#0070dd\"\n" \
	"    when:\n" \
	"      tier-min: rare\n"

typedef struct {
	const gchar *nick;
	const gchar *label;
	const gchar *yaml;
} Preset;

static const Preset presets[] = {
	{ "classic", "Off (show everything)", PRESET_CLASSIC },
	{ "hoarder", "Hoarder", PRESET_HOARDER },
	{ "valuables", "Only valuables", PRESET_VALUABLES },
	{ "rare-and-better", "Rare and better", PRESET_RARE }
};

static const gchar *const preset_nicks[] = {
	"classic", "hoarder", "valuables", "rare-and-better", NULL
};

const gchar *const *
lf_loot_filter_preset_names(void)
{
	return preset_nicks;
}

/* the preset of @nick, NULL when unknown */
static const Preset *
preset_find(const gchar *nick)
{
	guint i;

	if (nick == NULL)
		return NULL;
	for (i = 0; i < G_N_ELEMENTS(presets); i++)
		if (g_strcmp0(presets[i].nick, nick) == 0)
			return &presets[i];
	return NULL;
}

const gchar *
lf_loot_filter_preset_label(const gchar *preset)
{
	const Preset *found;

	found = preset_find(preset);
	return found != NULL ? found->label : NULL;
}

gboolean
lf_loot_filter_apply_preset(
	LfLootFilter *self,
	const gchar  *preset
){
	g_autoptr(GError) error = NULL;
	const Preset *found;

	g_return_val_if_fail(LF_IS_LOOT_FILTER(self), FALSE);
	g_return_val_if_fail(preset != NULL, FALSE);

	found = preset_find(preset);
	if (found == NULL)
		return FALSE;

	/* the embedded text is ours: a failure here is a bug, not bad input */
	if (!lf_loot_filter_load_yaml(self, found->yaml, -1, &error)) {
		g_warning("loot filter: the preset %s does not load: %s", preset, error->message);
		return FALSE;
	}
	lf_loot_filter_set_enabled(self, g_strcmp0(found->nick, "classic") != 0);
	return TRUE;
}

gchar *
lf_loot_filter_profile_dir(void)
{
	g_autofree gchar *yaml = NULL;
	g_autofree gchar *base = NULL;

	yaml = lf_config_get_user_yaml_path();
	base = g_path_get_dirname(yaml);
	return g_build_filename(base, "loot-filters", NULL);
}

gchar *
lf_loot_filter_profile_path(
	const gchar *dir,
	const gchar *name
){
	g_autofree gchar *default_dir = NULL;
	g_autofree gchar *file = NULL;
	g_autofree gchar *base = NULL;
	gchar *safe;
	gchar *c;

	g_return_val_if_fail(name != NULL, NULL);

	if (dir == NULL) {
		default_dir = lf_loot_filter_profile_dir();
		dir = default_dir;
	}

	/* only letters, digits, "_" and "-": no path tricks from a profile name */
	safe = g_ascii_strdown(name, -1);
	for (c = safe; *c != '\0'; c++)
		if (!g_ascii_isalnum(*c) && *c != '_' && *c != '-')
			*c = '-';
	if (safe[0] == '\0') {
		g_free(safe);
		safe = g_strdup("profile");
	}
	file = g_strconcat(safe, ".yaml", NULL);
	g_free(safe);
	base = g_build_filename(dir, file, NULL);
	return (gchar *)g_steal_pointer(&base);
}

static gint
compare_names(
	gconstpointer a,
	gconstpointer b
){
	return g_strcmp0(*(const gchar *const *)a, *(const gchar *const *)b);
}

gchar **
lf_loot_filter_list_profiles(const gchar *dir)
{
	g_autofree gchar *default_dir = NULL;
	g_autoptr(GDir) handle = NULL;
	g_autoptr(GPtrArray) names = NULL;
	const gchar *entry;

	if (dir == NULL) {
		default_dir = lf_loot_filter_profile_dir();
		dir = default_dir;
	}
	names = g_ptr_array_new_with_free_func(g_free);
	handle = g_dir_open(dir, 0, NULL);
	while (handle != NULL && (entry = g_dir_read_name(handle)) != NULL)
		if (g_str_has_suffix(entry, ".yaml") && strlen(entry) > 5)
			g_ptr_array_add(names, g_strndup(entry, strlen(entry) - 5));
	g_ptr_array_sort(names, compare_names);
	g_ptr_array_add(names, NULL);
	return (gchar **)g_ptr_array_free((GPtrArray *)g_steal_pointer(&names), FALSE);
}

gboolean
lf_loot_filter_load_profile(
	LfLootFilter  *self,
	const gchar   *dir,
	const gchar   *name,
	GError       **error
){
	g_autofree gchar *path = NULL;

	g_return_val_if_fail(LF_IS_LOOT_FILTER(self), FALSE);
	g_return_val_if_fail(name != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* a saved profile wins over a preset of the same name */
	path = lf_loot_filter_profile_path(dir, name);
	if (g_file_test(path, G_FILE_TEST_IS_REGULAR)) {
		if (!lf_loot_filter_load_file(self, path, error))
			return FALSE;
		lf_loot_filter_set_enabled(self, TRUE);
		return TRUE;
	}
	if (lf_loot_filter_apply_preset(self, name))
		return TRUE;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "there is no loot filter profile or preset \"%s\"",
	            name);
	return FALSE;
}

gboolean
lf_loot_filter_save_profile(
	LfLootFilter  *self,
	const gchar   *dir,
	GError       **error
){
	g_autofree gchar *path = NULL;

	g_return_val_if_fail(LF_IS_LOOT_FILTER(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	path = lf_loot_filter_profile_path(dir, lf_loot_filter_get_name(self));
	return lf_loot_filter_save_file(self, path, error);
}

gboolean
lf_loot_filter_delete_profile(
	const gchar  *dir,
	const gchar  *name,
	GError      **error
){
	g_autofree gchar *path = NULL;
	g_autofree gchar *backup = NULL;
	g_autoptr(GFile) file = NULL;
	g_autoptr(GError) local = NULL;

	g_return_val_if_fail(name != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	path = lf_loot_filter_profile_path(dir, name);
	if (!g_file_test(path, G_FILE_TEST_IS_REGULAR)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "there is no saved profile \"%s\"", name);
		return FALSE;
	}

	/* reversible: the desktop trash, else a .bak beside it */
	file = g_file_new_for_path(path);
	if (g_file_trash(file, NULL, &local))
		return TRUE;
	backup = g_strconcat(path, ".bak", NULL);
	if (g_rename(path, backup) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "cannot set %s aside: %s", path, local->message);
		return FALSE;
	}
	return TRUE;
}

gboolean
lf_loot_filter_save_options(
	const gchar  *path,
	gboolean      enabled,
	const gchar  *profile,
	GError      **error
){
	g_autoptr(LfConfig) base = NULL;
	g_autofree gchar *target = NULL;
	g_autofree gchar *found = NULL;

	g_return_val_if_fail(profile != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* the file as it is, so command line overrides are never written */
	target = path != NULL ? g_strdup(path) : lf_config_get_user_yaml_path();
	base = lf_config_new();
	found = g_file_test(target, G_FILE_TEST_EXISTS) ? g_strdup(target)
	                                                : (path == NULL ? lf_config_find_yaml(NULL) : NULL);
	if (found != NULL && !lf_config_load_yaml_file(base, found, error)) {
		g_prefix_error(error, "%s is not saved over: ", found);
		return FALSE;
	}
	g_object_set(base, "loot-filter-enabled", enabled, "loot-filter-profile", profile, NULL);
	return lf_config_save_yaml_file(base, target, error);
}
