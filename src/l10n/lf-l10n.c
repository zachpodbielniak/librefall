/*
 * lf-l10n.c - localization: the engine's string table, the language
 * setting and Daggerfall Unity translation packs
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The pack layout follows Daggerfall Unity (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop): StringTableCSVParser.cs and
 * StringTablePatcher.cs (Text/<collection>.csv patches each string
 * table), LocalizedBook.cs (Text/Books/BOKnnnnn-LOC.txt),
 * QuestMachine.ParseLocalizedQuestText (Text/Quests/NAME-LOC.txt),
 * NameHelper.LoadNameGenData (Text/NameGen.txt) and the readme of
 * StreamingAssets/Text/Master Localization CSV Files (Fonts/FONT000n-SDF
 * faces).  See docs/licenses.org.
 *
 * A load builds a complete new state (PackState) first and swaps it in
 * only when everything parsed, so a broken pack never half-applies.
 * Translations of engine strings are validated against the English
 * printf conversions the first time they are used and cached as
 * interned strings; misses are not cached (drawn text can be dynamic,
 * so caching misses would grow without bound).
 */

#include "librefall.h"
#include "util/lf-fs.h"

#include <libregnum.h>
#include <string.h>

/* the embedded data/l10n/en.csv (lf_l10n_builtin_csv) */
#include "lf-l10n-en.h"

/* characters the system font search asks for without pack text */
#define LF_L10N_GENERIC_NEEDED "\xC3\xA0\xC3\xA9\xC3\xAE\xC3\xB5\xC3\xBC\xC3\x9F\xC3\xA7"

/* at most this many distinct pack characters steer the font search */
#define LF_L10N_NEEDED_MAX (48)

/* everything one load produces */
typedef struct {
	gchar         *language;    /* resolved code */
	gchar         *pack_path;   /* nullable */
	gchar         *text_dir;    /* nullable: the pack's Text folder */
	GHashTable    *tables;      /* lower-case name -> LrgLocale */
	GHashTable    *names;       /* lower-case name -> display name */
	LfNamegenFile *namegen;     /* nullable */
	gchar         *fonts[LF_L10N_FONT_COUNT]; /* nullable each */
	gchar         *needed;      /* non-ASCII characters of the pack */
	guint          from_vfs;    /* G7: mod and bundle tables merged into it */
} PackState;

struct _LfL10n {
	GObject     parent_instance;

	PackState  *state;
	GHashTable *cache;          /* english -> interned translation */
	GHashTable *refused;        /* english -> TRUE (warned once) */
	gchar      *fallback_font;  /* ui.fallback-font, nullable */
	gchar      *system_font;    /* found once, nullable */
	gboolean    system_searched;
	guint       serial;
	LfVfs      *vfs;            /* G7: weak; mods' and bundles' translation packs, nullable */
	gchar      *last_language;  /* G7: what lf_l10n_load() was last asked, for lf_l10n_reload() */
	gchar      *last_pack;
	gboolean    have_last;
};

enum {
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE(LfL10n, lf_l10n, G_TYPE_OBJECT)

static LfL10n *default_l10n = NULL;

/* --- the built-in table --- */

static GHashTable *
builtin_keys(void)
{
	static GHashTable *keys = NULL;

	if (g_once_init_enter(&keys)) {
		g_autoptr(GPtrArray) rows = NULL;
		g_autoptr(GError) error = NULL;
		GHashTable *set;
		guint i;

		set = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
		rows = lrg_csv_parse(lf_l10n_builtin_csv, -1, ',', &error);
		if (rows == NULL)
			g_critical("the built-in string table does not parse: %s", error->message);
		for (i = 1; rows != NULL && i < rows->len; i++) {
			gchar **row;
			gchar *hash;
			gchar *key;

			row = (gchar **)g_ptr_array_index(rows, i);
			if (row[0] == NULL || row[0][0] == '\0')
				continue;
			/* plural rows count as their base key */
			key = g_strdup(row[0]);
			hash = strrchr(key, '#');
			if (hash != NULL && (strcmp(hash, "#one") == 0 || strcmp(hash, "#other") == 0))
				*hash = '\0';
			g_hash_table_add(set, key);
		}
		g_once_init_leave(&keys, set);
	}
	return keys;
}

const gchar *
lf_l10n_get_builtin_csv(void)
{
	return lf_l10n_builtin_csv;
}

gboolean
lf_l10n_is_builtin_key(const gchar *english)
{
	g_return_val_if_fail(english != NULL, FALSE);
	return g_hash_table_contains(builtin_keys(), english);
}

/* --- pack state --- */

static void
pack_state_free(PackState *st)
{
	guint i;

	if (st == NULL)
		return;
	g_free(st->language);
	g_free(st->pack_path);
	g_free(st->text_dir);
	g_clear_pointer(&st->tables, g_hash_table_unref);
	g_clear_pointer(&st->names, g_hash_table_unref);
	g_clear_object(&st->namegen);
	for (i = 0; i < LF_L10N_FONT_COUNT; i++)
		g_free(st->fonts[i]);
	g_free(st->needed);
	g_free(st);
}

G_DEFINE_AUTOPTR_CLEANUP_FUNC(PackState, pack_state_free)

static PackState *
pack_state_new(const gchar *language)
{
	PackState *st;

	st = g_new0(PackState, 1);
	st->language = g_strdup(language);
	st->tables = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_object_unref);
	st->names = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	return st;
}

/* "de_DE.UTF-8@euro" -> "de_DE"; NULL for C / POSIX / empty */
static gchar *
normalize_language(const gchar *code)
{
	gsize n;

	if (code == NULL)
		return NULL;
	n = strcspn(code, ".@");
	if (n == 0 || (n == 1 && code[0] == 'C') || strncmp(code, "POSIX", n) == 0)
		return NULL;
	return g_strndup(code, n);
}

/* $XDG_DATA_HOME/librefall/translations/CODE (or its base language) */
static gchar *
installed_pack(const gchar *code)
{
	g_autofree gchar *base = NULL;
	gchar *dir;
	gsize n;

	dir = g_build_filename(g_get_user_data_dir(), "librefall", "translations", code, NULL);
	if (g_file_test(dir, G_FILE_TEST_IS_DIR))
		return dir;
	g_free(dir);

	n = strcspn(code, "_-");
	if (code[n] == '\0')
		return NULL;
	base = g_strndup(code, n);
	dir = g_build_filename(g_get_user_data_dir(), "librefall", "translations", base, NULL);
	if (g_file_test(dir, G_FILE_TEST_IS_DIR))
		return dir;
	g_free(dir);
	return NULL;
}

/* the Text folder of a pack directory, or NULL */
static gchar *
find_text_dir(const gchar *dir)
{
	g_autofree gchar *streaming = NULL;
	g_autofree gchar *base = NULL;
	gchar *text;

	text = lf_fs_find_child_ci(dir, "Text");
	if (text != NULL && g_file_test(text, G_FILE_TEST_IS_DIR))
		return text;
	g_free(text);

	base = g_path_get_basename(dir);
	if (g_ascii_strcasecmp(base, "Text") == 0)
		return g_strdup(dir);

	streaming = lf_fs_find_child_ci(dir, "StreamingAssets");
	if (streaming != NULL) {
		text = lf_fs_find_child_ci(streaming, "Text");
		if (text != NULL && g_file_test(text, G_FILE_TEST_IS_DIR))
			return text;
		g_free(text);
	}
	return NULL;
}

/* the pack's Fonts folder: next to Text, or in the pack directory */
static gchar *
find_fonts_dir(
	const gchar *pack,
	const gchar *text_dir
){
	g_autofree gchar *parent = NULL;
	gchar *fonts;

	parent = g_path_get_dirname(text_dir);
	fonts = lf_fs_find_child_ci(parent, "Fonts");
	if (fonts != NULL && g_file_test(fonts, G_FILE_TEST_IS_DIR))
		return fonts;
	g_free(fonts);
	fonts = lf_fs_find_child_ci(pack, "Fonts");
	if (fonts != NULL && g_file_test(fonts, G_FILE_TEST_IS_DIR))
		return fonts;
	g_free(fonts);
	return NULL;
}

/* adds the non-ASCII characters of @text to @needed (bounded) */
static void
collect_needed(
	GString     *needed,
	const gchar *text
){
	const gchar *p;

	for (p = text; *p != '\0' && g_utf8_strlen(needed->str, -1) < LF_L10N_NEEDED_MAX;
	     p = g_utf8_next_char(p)) {
		gunichar c;
		gchar buf[8];
		gint n;

		c = g_utf8_get_char(p);
		if (c < 128 || g_unichar_isspace(c) || g_unichar_iscntrl(c))
			continue;
		n = g_unichar_to_utf8(c, buf);
		buf[n] = '\0';
		if (strstr(needed->str, buf) == NULL)
			g_string_append(needed, buf);
	}
}

/* reads every Text/<name>.csv, NameGen.txt and the fonts into @st */
static gboolean
load_pack_dir(
	PackState    *st,
	const gchar  *pack,
	GError      **error
){
	g_autoptr(GDir) dir = NULL;
	g_autoptr(GString) needed = NULL;
	g_autofree gchar *books = NULL;
	g_autofree gchar *quests = NULL;
	g_autofree gchar *namegen = NULL;
	g_autofree gchar *fonts = NULL;
	GError *local = NULL;
	const gchar *name;
	guint found;
	guint i;

	if (!g_file_test(pack, G_FILE_TEST_IS_DIR)) {
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
		            "translation pack %s is not a directory", pack);
		return FALSE;
	}
	st->text_dir = find_text_dir(pack);
	if (st->text_dir == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
		            "translation pack %s has no Text folder", pack);
		return FALSE;
	}
	st->pack_path = g_strdup(pack);

	needed = g_string_new(NULL);
	found = 0;
	dir = g_dir_open(st->text_dir, 0, &local);
	if (dir == NULL) {
		g_propagate_error(error, local);
		return FALSE;
	}
	while ((name = g_dir_read_name(dir)) != NULL) {
		g_autofree gchar *path = NULL;
		g_autoptr(LrgLocale) table = NULL;
		g_autoptr(GPtrArray) keys = NULL;
		gsize len;

		len = strlen(name);
		if (len <= 4 || g_ascii_strcasecmp(name + len - 4, ".csv") != 0)
			continue;
		path = g_build_filename(st->text_dir, name, NULL);
		/* G7: over a table the mods' strings began, not instead of it */
		{
			g_autofree gchar *lower = g_ascii_strdown(name, (gssize)(len - 4));
			LrgLocale *existing = (LrgLocale *)g_hash_table_lookup(st->tables, lower);

			table = existing != NULL ? (LrgLocale *)g_object_ref(existing) : lrg_locale_new(st->language, name);
		}
		if (lrg_locale_merge_csv_file(table, path, &local) < 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "translation pack table %s: %s", path, local->message);
			g_error_free(local);
			return FALSE;
		}
		/* the characters the fallback font must cover */
		keys = lrg_locale_get_keys(table);
		for (i = 0; i < keys->len; i++) {
			const gchar *value;

			/* plural keys have no plain string */
			value = lrg_locale_get_string(table, (const gchar *)g_ptr_array_index(keys, i));
			if (value != NULL)
				collect_needed(needed, value);
		}
		g_hash_table_insert(st->names, g_ascii_strdown(name, (gssize)(len - 4)),
		                    g_strndup(name, len - 4));
		g_hash_table_insert(st->tables, g_ascii_strdown(name, (gssize)(len - 4)),
		                    g_steal_pointer(&table));
		found++;
	}

	books = lf_fs_find_child_ci(st->text_dir, "Books");
	quests = lf_fs_find_child_ci(st->text_dir, "Quests");
	if (books != NULL)
		found++;
	if (quests != NULL)
		found++;

	namegen = lf_fs_find_child_ci(st->text_dir, "NameGen.txt");
	if (namegen != NULL) {
		g_autoptr(GBytes) bytes = NULL;
		g_autofree gchar *contents = NULL;
		gsize length;

		if (!g_file_get_contents(namegen, &contents, &length, error))
			return FALSE;
		bytes = g_bytes_new_take(g_steal_pointer(&contents), length);
		st->namegen = lf_namegen_file_new_from_dfu_json(bytes, &local);
		if (st->namegen == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "translation pack name banks %s: %s", namegen, local->message);
			g_error_free(local);
			return FALSE;
		}
		found++;
	}

	fonts = find_fonts_dir(pack, st->text_dir);
	for (i = 0; fonts != NULL && i < LF_L10N_FONT_COUNT; i++) {
		static const gchar * const exts[] = { "ttf", "otf" };
		guint e;

		for (e = 0; e < G_N_ELEMENTS(exts) && st->fonts[i] == NULL; e++) {
			g_autofree gchar *file = NULL;

			file = g_strdup_printf("FONT%04u-SDF.%s", i, exts[e]);
			st->fonts[i] = lf_fs_find_child_ci(fonts, file);
		}
		if (st->fonts[i] != NULL)
			found++;
	}

	if (found == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
		            "translation pack %s holds no string tables, books, quests, "
		            "name banks or fonts", pack);
		return FALSE;
	}
	st->needed = g_string_free(g_steal_pointer(&needed), FALSE);
	return TRUE;
}

/* swaps in a new state, clears the caches, emits "changed" */
static void
install_state(
	LfL10n    *self,
	PackState *st
){
	pack_state_free(self->state);
	self->state = st;
	g_hash_table_remove_all(self->cache);
	g_hash_table_remove_all(self->refused);
	/* the system font search depends on the pack's characters */
	g_clear_pointer(&self->system_font, g_free);
	self->system_searched = FALSE;
	self->serial++;
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

/*
 * merge_vfs_packs:
 * G7: translation packs that mods and bundles carry.  Every overlay of the
 * VFS (mods bottom first, .dfmod bundles) may hold
 * Translations/CODE/Text/Librefall_Strings.csv for the language (its base
 * language too); their rows are merged into the engine table, later mods
 * over earlier ones.  The player's own pack is merged after them, so it
 * wins.  A file that does not parse is skipped with a warning.
 */
static void
merge_vfs_packs(
	LfL10n    *self,
	PackState *st
){
	g_autoptr(GPtrArray) paths = NULL;
	g_autofree gchar *base = NULL;
	const gchar *codes[2];
	guint n_codes;
	guint c;

	if (self->vfs == NULL)
		return;
	codes[0] = st->language;
	n_codes = 1;
	base = g_strndup(st->language, strcspn(st->language, "_-"));
	if (strcmp(base, st->language) != 0) {
		/* the base language first, the regional code over it */
		codes[1] = codes[0];
		codes[0] = base;
		n_codes = 2;
	}
	for (c = 0; c < n_codes; c++) {
		g_autofree gchar *relative = NULL;
		guint i;

		relative = g_strdup_printf("Translations/%s/Text/%s.csv", codes[c], LF_L10N_ENGINE_TABLE);
		paths = lf_vfs_find_override_all(self->vfs, relative, NULL);
		for (i = 0; i < paths->len; i++) {
			g_autoptr(GError) error = NULL;
			const gchar *path;
			LrgLocale *table;
			gchar *key;

			path = (const gchar *)g_ptr_array_index(paths, i);
			key = g_ascii_strdown(LF_L10N_ENGINE_TABLE, -1);
			table = (LrgLocale *)g_hash_table_lookup(st->tables, key);
			if (table == NULL) {
				table = lrg_locale_new(st->language, LF_L10N_ENGINE_TABLE ".csv");
				g_hash_table_insert(st->tables, key, table);
				g_hash_table_insert(st->names, g_ascii_strdown(LF_L10N_ENGINE_TABLE, -1),
				                    g_strdup(LF_L10N_ENGINE_TABLE));
			} else {
				g_free(key);
			}
			if (lrg_locale_merge_csv_file(table, path, &error) < 0)
				g_warning("localization: %s: %s (skipped)", path, error->message);
			else
				st->from_vfs++;
		}
		g_clear_pointer(&paths, g_ptr_array_unref);
	}
}

gboolean
lf_l10n_load(
	LfL10n       *self,
	const gchar  *language,
	const gchar  *pack_dir,
	GError      **error
){
	g_autoptr(PackState) st = NULL;
	g_autofree gchar *code = NULL;
	g_autofree gchar *pack = NULL;

	g_return_val_if_fail(LF_IS_L10N(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* the language: explicit, or the environment's */
	if (language != NULL && language[0] != '\0' &&
	    g_ascii_strcasecmp(language, LF_L10N_AUTO_LANGUAGE) != 0) {
		code = normalize_language(language);
		if (code == NULL || strcspn(code, "/\\") != strlen(code)) {
			g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
			            "ui.language '%s' is not a language code", language);
			return FALSE;
		}
		if (pack_dir == NULL)
			pack = installed_pack(code);
	} else {
		const gchar * const *names;
		guint i;

		names = g_get_language_names();
		for (i = 0; names[i] != NULL; i++) {
			g_autofree gchar *candidate = NULL;

			candidate = normalize_language(names[i]);
			if (candidate == NULL || strchr(names[i], '.') != NULL ||
			    strchr(names[i], '@') != NULL)
				continue;
			if (code == NULL)
				code = g_strdup(candidate);
			if (pack_dir == NULL && pack == NULL) {
				pack = installed_pack(candidate);
				if (pack != NULL) {
					g_free(code);
					code = g_steal_pointer(&candidate);
					break;
				}
			}
		}
		if (code == NULL)
			code = g_strdup(LF_L10N_DEFAULT_LANGUAGE);
	}
	if (pack_dir != NULL) {
		g_free(pack);
		pack = lf_fs_expand_home(pack_dir, g_get_home_dir());
	}

	st = pack_state_new(code);
	/* G7: the mods' and bundles' strings, under the player's pack */
	merge_vfs_packs(self, st);
	if (pack != NULL && !load_pack_dir(st, pack, error))
		return FALSE;
	if (pack == NULL && st->from_vfs == 0 && g_ascii_strncasecmp(code, "en", 2) != 0)
		g_message("no translation pack for language '%s'; using English", code);
	install_state(self, g_steal_pointer(&st));

	/* what lf_l10n_reload() repeats */
	g_free(self->last_language);
	g_free(self->last_pack);
	self->last_language = g_strdup(language);
	self->last_pack = g_strdup(pack_dir);
	self->have_last = TRUE;
	return TRUE;
}

void
lf_l10n_attach_vfs(
	LfL10n *self,
	LfVfs  *vfs
){
	g_return_if_fail(LF_IS_L10N(self));
	g_return_if_fail(vfs == NULL || LF_IS_VFS(vfs));

	if (self->vfs == vfs)
		return;
	if (self->vfs != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->vfs), (gpointer *)&self->vfs);
	self->vfs = vfs;
	if (self->vfs != NULL)
		g_object_add_weak_pointer(G_OBJECT(self->vfs), (gpointer *)&self->vfs);
}

gboolean
lf_l10n_reload(
	LfL10n  *self,
	GError **error
){
	g_autofree gchar *language = NULL;
	g_autofree gchar *pack = NULL;

	g_return_val_if_fail(LF_IS_L10N(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* nothing loaded yet: nothing to repeat */
	if (!self->have_last)
		return TRUE;
	language = g_strdup(self->last_language);
	pack = g_strdup(self->last_pack);
	return lf_l10n_load(self, language, pack, error);
}

void
lf_l10n_reset(LfL10n *self)
{
	g_return_if_fail(LF_IS_L10N(self));
	install_state(self, pack_state_new(LF_L10N_DEFAULT_LANGUAGE));
}

gboolean
lf_l10n_apply_config(
	LfL10n    *self,
	LfConfig  *config,
	GError   **error
){
	g_autofree gchar *language = NULL;
	g_autofree gchar *pack = NULL;
	g_autofree gchar *font = NULL;

	g_return_val_if_fail(LF_IS_L10N(self), FALSE);
	g_return_val_if_fail(LF_IS_CONFIG(config), FALSE);

	g_object_get(config,
	             "ui-language", &language,
	             "ui-translation-pack", &pack,
	             "ui-fallback-font", &font,
	             NULL);
	if (font != NULL && font[0] != '\0') {
		g_autofree gchar *path = lf_fs_expand_home(font, g_get_home_dir());

		/* an explicit font that is not there is an error, not a silent fallback */
		if (!g_file_test(path, G_FILE_TEST_IS_REGULAR)) {
			g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
			            "ui.fallback-font %s does not exist", path);
			return FALSE;
		}
		lf_l10n_set_fallback_font(self, path);
	} else {
		lf_l10n_set_fallback_font(self, NULL);
	}
	return lf_l10n_load(self, language,
	                    pack != NULL && pack[0] != '\0' ? pack : NULL, error);
}

static void
on_config_notify(
	GObject    *config,
	GParamSpec *pspec,
	gpointer    user_data
){
	g_autoptr(GError) error = NULL;

	(void)pspec;
	if (!lf_l10n_apply_config(LF_L10N(user_data), LF_CONFIG(config), &error))
		g_warning("localization: %s; keeping the current language", error->message);
}

void
lf_l10n_bind_config(
	LfL10n   *self,
	LfConfig *config
){
	g_return_if_fail(LF_IS_L10N(self));
	g_return_if_fail(LF_IS_CONFIG(config));

	g_signal_connect_object(config, "notify::ui-language",
	                        G_CALLBACK(on_config_notify), self, 0);
	g_signal_connect_object(config, "notify::ui-translation-pack",
	                        G_CALLBACK(on_config_notify), self, 0);
	g_signal_connect_object(config, "notify::ui-fallback-font",
	                        G_CALLBACK(on_config_notify), self, 0);
}

/* --- queries --- */

const gchar *
lf_l10n_get_language(LfL10n *self)
{
	g_return_val_if_fail(LF_IS_L10N(self), LF_L10N_DEFAULT_LANGUAGE);
	return self->state->language;
}

const gchar *
lf_l10n_get_pack_path(LfL10n *self)
{
	g_return_val_if_fail(LF_IS_L10N(self), NULL);
	return self->state->pack_path;
}

gboolean
lf_l10n_has_pack(LfL10n *self)
{
	g_return_val_if_fail(LF_IS_L10N(self), FALSE);
	return self->state->pack_path != NULL;
}

guint
lf_l10n_get_serial(LfL10n *self)
{
	g_return_val_if_fail(LF_IS_L10N(self), 0);
	return self->serial;
}

static gint
compare_strings(
	gconstpointer a,
	gconstpointer b
){
	return g_strcmp0(*(const gchar * const *)a, *(const gchar * const *)b);
}

GStrv
lf_l10n_list_collections(LfL10n *self)
{
	g_autoptr(GPtrArray) out = NULL;
	GHashTableIter iter;
	gpointer value;

	g_return_val_if_fail(LF_IS_L10N(self), NULL);

	out = g_ptr_array_new();
	g_hash_table_iter_init(&iter, self->state->names);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		g_ptr_array_add(out, g_strdup((const gchar *)value));
	g_ptr_array_sort(out, compare_strings);
	g_ptr_array_add(out, NULL);
	return (GStrv)g_ptr_array_free(g_steal_pointer(&out), FALSE);
}

static LrgLocale *
find_table(
	LfL10n      *self,
	const gchar *collection
){
	g_autofree gchar *lower = NULL;

	if (g_hash_table_size(self->state->tables) == 0)
		return NULL;
	lower = g_ascii_strdown(collection, -1);
	return (LrgLocale *)g_hash_table_lookup(self->state->tables, lower);
}

const gchar *
lf_l10n_lookup(
	LfL10n      *self,
	const gchar *collection,
	const gchar *key
){
	LrgLocale *table;

	g_return_val_if_fail(LF_IS_L10N(self), NULL);
	g_return_val_if_fail(collection != NULL, NULL);
	g_return_val_if_fail(key != NULL, NULL);

	table = find_table(self, collection);
	if (table == NULL)
		return NULL;
	return lrg_locale_get_string(table, key);
}

/* --- printf conversions --- */

/*
 * the next conversion of @p (after a '%'): its length modifier and
 * conversion character as a short string in @out; FALSE for "%%"
 * (no argument) and sets *bad for '*', '$' and 'n'
 */
static gboolean
next_conversion(
	const gchar **p,
	gchar        *out,
	gboolean     *bad
){
	const gchar *s;
	gsize n;

	s = *p;
	if (*s == '%') {
		*p = s + 1;
		return FALSE;
	}
	/* flags, width, precision */
	while (*s != '\0' && strchr("-+ #0'", *s) != NULL)
		s++;
	while (g_ascii_isdigit(*s) || *s == '.' || *s == '*' || *s == '$') {
		if (*s == '*' || *s == '$')
			*bad = TRUE;
		s++;
	}
	/* length modifier and conversion */
	n = 0;
	while (*s != '\0' && strchr("hlLqjzt", *s) != NULL && n < 3)
		out[n++] = *s++;
	if (*s == '\0') {
		*bad = TRUE;
		out[n] = '\0';
		*p = s;
		return TRUE;
	}
	if (*s == 'n' || strchr("diouxXeEfFgGaAcspCS", *s) == NULL)
		*bad = TRUE;
	out[n++] = *s++;
	out[n] = '\0';
	*p = s;
	return TRUE;
}

/* the conversions of @format joined, or NULL when one is not allowed */
static gchar *
conversions(const gchar *format)
{
	g_autoptr(GString) out = NULL;
	const gchar *p;

	out = g_string_new(NULL);
	p = format;
	while ((p = strchr(p, '%')) != NULL) {
		gchar conv[8];
		gboolean bad;

		p++;
		bad = FALSE;
		if (!next_conversion(&p, conv, &bad))
			continue;
		if (bad)
			return NULL;
		g_string_append(out, conv);
		g_string_append_c(out, ',');
	}
	return g_string_free(g_steal_pointer(&out), FALSE);
}

gboolean
lf_l10n_format_compatible(
	const gchar *english,
	const gchar *translated
){
	g_autofree gchar *a = NULL;
	g_autofree gchar *b = NULL;

	g_return_val_if_fail(english != NULL, FALSE);
	g_return_val_if_fail(translated != NULL, FALSE);

	a = conversions(english);
	b = conversions(translated);
	return a != NULL && b != NULL && strcmp(a, b) == 0;
}

/* --- engine strings --- */

/* a validated translation of @value for @english, or NULL (warned once) */
static const gchar *
accept(
	LfL10n      *self,
	const gchar *english,
	const gchar *alternative,
	const gchar *cache_key,
	const gchar *value
){
	const gchar *result;

	if (!lf_l10n_format_compatible(english, value) &&
	    (alternative == NULL || !lf_l10n_format_compatible(alternative, value))) {
		if (!g_hash_table_contains(self->refused, cache_key)) {
			g_warning("translation of \"%s\" refused: its printf conversions differ "
			          "from the English text", english);
			g_hash_table_add(self->refused, g_strdup(cache_key));
		}
		return NULL;
	}
	/* string tables lose a value's trailing line breaks (Daggerfall Unity
	 * trims them); an engine string that ends in some gets them back */
	{
		gsize elen;
		gsize vlen;
		gsize breaks;

		elen = strlen(english);
		vlen = strlen(value);
		for (breaks = 0; breaks < elen && english[elen - 1 - breaks] == '\n'; breaks++)
			;
		if (breaks > 0 && (vlen == 0 || value[vlen - 1] != '\n')) {
			g_autofree gchar *restored = NULL;

			restored = g_strconcat(value, english + elen - breaks, NULL);
			result = g_intern_string(restored);
		} else {
			result = g_intern_string(value);
		}
	}
	g_hash_table_insert(self->cache, g_strdup(cache_key), (gpointer)result);
	return result;
}

const gchar *
lf_l10n_translate(
	LfL10n      *self,
	const gchar *english
){
	LrgLocale *table;
	const gchar *value;
	const gchar *cached;

	g_return_val_if_fail(LF_IS_L10N(self), english);
	g_return_val_if_fail(english != NULL, NULL);

	table = find_table(self, LF_L10N_ENGINE_TABLE);
	if (table == NULL)
		return english;
	cached = (const gchar *)g_hash_table_lookup(self->cache, english);
	if (cached != NULL)
		return cached;
	if (g_hash_table_contains(self->refused, english))
		return english;
	value = lrg_locale_get_string(table, english);
	if (value == NULL)
		return english;
	value = accept(self, english, NULL, english, value);
	return value != NULL ? value : english;
}

const gchar *
lf_l10n_translate_plural(
	LfL10n      *self,
	const gchar *singular,
	const gchar *plural,
	gulong       n
){
	g_autofree gchar *cache_key = NULL;
	const gchar *english;
	const gchar *value;
	const gchar *cached;
	LrgLocale *table;
	gint count;

	g_return_val_if_fail(LF_IS_L10N(self), singular);
	g_return_val_if_fail(singular != NULL, NULL);
	g_return_val_if_fail(plural != NULL, NULL);

	english = n == 1 ? singular : plural;
	table = find_table(self, LF_L10N_ENGINE_TABLE);
	if (table == NULL)
		return english;

	/* the form depends on the count's class, not the count */
	count = (gint)MIN(n, (gulong)G_MAXINT);
	cache_key = g_strdup_printf("%s#%d", singular,
	                            (gint)lrg_locale_get_plural_form(table, count));
	cached = (const gchar *)g_hash_table_lookup(self->cache, cache_key);
	if (cached != NULL)
		return cached;
	if (g_hash_table_contains(self->refused, cache_key))
		return english;
	value = lrg_locale_get_plural(table, singular, count);
	if (value == NULL)
		return english;
	value = accept(self, singular, plural, cache_key, value);
	return value != NULL ? value : english;
}

const gchar *
lf_tr(const gchar *english)
{
	return lf_l10n_translate(lf_l10n_get_default(), english);
}

const gchar *
lf_tr_plural(
	const gchar *singular,
	const gchar *plural,
	gulong       n
){
	return lf_l10n_translate_plural(lf_l10n_get_default(), singular, plural, n);
}

/* --- game text --- */

GPtrArray *
lf_l10n_get_rsc_tokens(
	LfL10n *self,
	guint   id
){
	gchar key[16];
	const gchar *markup;

	g_return_val_if_fail(LF_IS_L10N(self), NULL);

	g_snprintf(key, sizeof(key), "%u", id);
	markup = lf_l10n_lookup(self, LF_L10N_RSC_TABLE, key);
	if (markup == NULL)
		return NULL;
	return lf_text_rsc_tokens_from_markup(markup);
}

/* a file below the pack's Text/@folder, matched without case */
static gchar *
pack_file(
	LfL10n      *self,
	const gchar *folder,
	const gchar *name
){
	g_autofree gchar *dir = NULL;

	if (self->state->text_dir == NULL)
		return NULL;
	dir = lf_fs_find_child_ci(self->state->text_dir, folder);
	if (dir == NULL)
		return NULL;
	return lf_fs_find_child_ci(dir, name);
}

LfBookFile *
lf_l10n_open_book(
	LfL10n  *self,
	gint     id,
	GError **error
){
	g_autofree gchar *name = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *contents = NULL;
	gsize length;

	g_return_val_if_fail(LF_IS_L10N(self), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (id < 0)
		return NULL;
	name = g_strdup_printf("BOK%05d-LOC.txt", id);
	path = pack_file(self, "Books", name);
	if (path == NULL)
		return NULL;
	if (!g_file_get_contents(path, &contents, &length, error))
		return NULL;
	return lf_book_file_new_from_localized(contents, (gssize)length, error);
}

gchar *
lf_l10n_get_quest_text(
	LfL10n      *self,
	const gchar *quest
){
	g_autofree gchar *name = NULL;
	g_autofree gchar *path = NULL;
	gchar *contents = NULL;
	gsize n;

	g_return_val_if_fail(LF_IS_L10N(self), NULL);
	g_return_val_if_fail(quest != NULL, NULL);

	/* "S0000011.txt" and "S0000011-LOC.txt" name the same quest */
	n = strcspn(quest, ".");
	if (n > 4 && g_ascii_strncasecmp(quest + n - 4, "-LOC", 4) == 0)
		n -= 4;
	name = g_strdup_printf("%.*s-LOC.txt", (gint)n, quest);
	path = pack_file(self, "Quests", name);
	if (path == NULL)
		return NULL;
	if (!g_file_get_contents(path, &contents, NULL, NULL))
		return NULL;
	if (!g_utf8_validate(contents, -1, NULL)) {
		g_warning("localized quest %s is not UTF-8; ignored", path);
		g_free(contents);
		return NULL;
	}
	return contents;
}

LfNamegenFile *
lf_l10n_get_namegen(LfL10n *self)
{
	g_return_val_if_fail(LF_IS_L10N(self), NULL);
	return self->state->namegen;
}

LfNamegenFile *
lf_l10n_localize_namegen(
	LfL10n        *self,
	LfNamegenFile *classic
){
	g_return_val_if_fail(LF_IS_L10N(self), NULL);
	g_return_val_if_fail(classic == NULL || LF_IS_NAMEGEN_FILE(classic), NULL);

	if (self->state->namegen == NULL)
		return classic != NULL ? (LfNamegenFile *)g_object_ref(classic) : NULL;
	if (classic == NULL)
		return (LfNamegenFile *)g_object_ref(self->state->namegen);
	return lf_namegen_file_new_overlay(classic, self->state->namegen);
}

/* --- fonts --- */

/*
 * a system face for @needed: bold faces first (the glyphs are baked a
 * few pixels tall and thresholded, where thin strokes vanish; static
 * DejaVu Sans Bold renders best), then fontconfig's default sans
 */
static gchar *
find_system_face(const gchar *needed)
{
	static const gchar * const families[] = {
		"DejaVu Sans:style=Bold", "Liberation Sans:style=Bold", NULL
	};
	guint i;

	for (i = 0; families[i] != NULL; i++) {
		gchar *path;

		path = lrg_font_atlas_find_system_font(families[i], needed);
		/* fontconfig answers with its best match: a variable face (thin
		 * at its default instance) only when nothing else is left */
		if (path != NULL && strchr(path, '[') == NULL)
			return path;
		g_free(path);
	}
	return lrg_font_atlas_find_system_font(NULL, needed);
}

void
lf_l10n_set_fallback_font(
	LfL10n      *self,
	const gchar *path
){
	g_return_if_fail(LF_IS_L10N(self));

	if (g_strcmp0(self->fallback_font, path) == 0)
		return;
	g_free(self->fallback_font);
	self->fallback_font = g_strdup(path);
	self->serial++;
}

const gchar *
lf_l10n_get_fallback_font(
	LfL10n *self,
	guint   font_index
){
	g_return_val_if_fail(LF_IS_L10N(self), NULL);

	if (font_index < LF_L10N_FONT_COUNT && self->state->fonts[font_index] != NULL)
		return self->state->fonts[font_index];
	if (self->fallback_font != NULL)
		return self->fallback_font;
	/* a plain English run keeps the classic fonts alone (Daggerfall's
	 * text is ASCII): a system face only serves a translation */
	if (self->state->pack_path == NULL)
		return NULL;
	if (!self->system_searched) {
		gboolean from_pack;

		self->system_searched = TRUE;
		from_pack = self->state->needed != NULL && self->state->needed[0] != '\0';
		self->system_font = find_system_face(from_pack ? self->state->needed
		                                               : LF_L10N_GENERIC_NEEDED);
		/* a pack with rare characters: at least the Latin ones */
		if (self->system_font == NULL && from_pack)
			self->system_font = find_system_face(LF_L10N_GENERIC_NEEDED);
		if (self->system_font == NULL)
			g_message("no installed font covers the characters the classic fonts lack; "
			          "set ui.fallback-font");
	}
	return self->system_font;
}

/* --- source scanning --- */

/* one C string literal at @p (on its opening quote) appended to @out */
static gboolean
read_literal(
	const gchar **p,
	GString      *out,
	guint         line,
	GError      **error
){
	const gchar *s;

	s = *p + 1;
	while (*s != '"') {
		if (*s == '\0' || *s == '\n') {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "line %u: unterminated string literal", line);
			return FALSE;
		}
		if (*s != '\\') {
			g_string_append_c(out, *s++);
			continue;
		}
		s++;
		switch (*s) {
		case 'n': g_string_append_c(out, '\n'); s++; break;
		case 't': g_string_append_c(out, '\t'); s++; break;
		case 'r': g_string_append_c(out, '\r'); s++; break;
		case 'a': g_string_append_c(out, '\a'); s++; break;
		case 'b': g_string_append_c(out, '\b'); s++; break;
		case 'f': g_string_append_c(out, '\f'); s++; break;
		case 'v': g_string_append_c(out, '\v'); s++; break;
		case '\\': case '"': case '\'': case '?':
			g_string_append_c(out, *s++);
			break;
		case 'x': {
			guint v;
			gint digits;

			s++;
			v = 0;
			for (digits = 0; digits < 2 && g_ascii_isxdigit(*s); digits++)
				v = v * 16 + (guint)g_ascii_xdigit_value(*s++);
			if (digits == 0) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "line %u: \\x without hex digits", line);
				return FALSE;
			}
			g_string_append_c(out, (gchar)v);
			break;
		}
		default:
			if (*s >= '0' && *s <= '7') {
				guint v;
				gint digits;

				v = 0;
				for (digits = 0; digits < 3 && *s >= '0' && *s <= '7'; digits++)
					v = v * 8 + (guint)(*s++ - '0');
				g_string_append_c(out, (gchar)v);
			} else {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "line %u: unknown escape \\%c", line, *s);
				return FALSE;
			}
		}
	}
	*p = s + 1;
	return TRUE;
}

/* skips spaces, newlines (counted) and comments */
static void
skip_space(
	const gchar **p,
	guint        *line
){
	const gchar *s;

	s = *p;
	for (;;) {
		if (*s == '\n') {
			(*line)++;
			s++;
		} else if (g_ascii_isspace(*s)) {
			s++;
		} else if (s[0] == '/' && s[1] == '*') {
			s += 2;
			while (*s != '\0' && !(s[0] == '*' && s[1] == '/')) {
				if (*s == '\n')
					(*line)++;
				s++;
			}
			if (*s != '\0')
				s += 2;
		} else {
			break;
		}
	}
	*p = s;
}

/* one or more adjacent literals as one string */
static gchar *
read_literals(
	const gchar **p,
	guint        *line,
	GError      **error
){
	g_autoptr(GString) out = NULL;

	skip_space(p, line);
	if (**p != '"') {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "line %u: a translation marker needs a string literal", *line);
		return NULL;
	}
	out = g_string_new(NULL);
	while (**p == '"') {
		if (!read_literal(p, out, *line, error))
			return NULL;
		skip_space(p, line);
	}
	if (!g_utf8_validate(out->str, (gssize)out->len, NULL)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "line %u: a marked string is not UTF-8", *line);
		return NULL;
	}
	return g_string_free(g_steal_pointer(&out), FALSE);
}

static void
add_row(
	GPtrArray   *rows,
	const gchar *key,
	const gchar *value
){
	gchar **row;

	row = g_new0(gchar *, 3);
	row[0] = g_strdup(key);
	row[1] = g_strdup(value);
	g_ptr_array_add(rows, row);
}

GPtrArray *
lf_l10n_scan_source(
	const gchar  *source,
	GError      **error
){
	g_autoptr(GPtrArray) rows = NULL;
	const gchar *p;
	gboolean line_start;
	guint line;

	g_return_val_if_fail(source != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	rows = g_ptr_array_new_with_free_func((GDestroyNotify)g_strfreev);
	p = source;
	line = 1;
	line_start = TRUE;
	while (*p != '\0') {
		gsize marker;

		/* preprocessor lines (with continuations) */
		if (line_start && *p == '#') {
			while (*p != '\0' && !(*p == '\n' && p[-1] != '\\'))
				p++;
			continue;
		}
		if (*p == '\n') {
			line++;
			line_start = TRUE;
			p++;
			continue;
		}
		if (g_ascii_isspace(*p)) {
			p++;
			continue;
		}
		/* comments */
		if (p[0] == '/' && p[1] == '*') {
			p += 2;
			while (*p != '\0' && !(p[0] == '*' && p[1] == '/')) {
				if (*p == '\n')
					line++;
				p++;
			}
			if (*p != '\0')
				p += 2;
			continue;
		}
		if (p[0] == '/' && p[1] == '/') {
			while (*p != '\0' && *p != '\n')
				p++;
			continue;
		}
		line_start = FALSE;
		/* unmarked literals and character constants */
		if (*p == '"' || *p == '\'') {
			gchar quote;

			quote = *p++;
			while (*p != '\0' && *p != quote && *p != '\n') {
				if (*p == '\\' && p[1] != '\0')
					p++;
				p++;
			}
			if (*p == quote)
				p++;
			continue;
		}
		/* identifiers: is it a marker? */
		if (g_ascii_isalpha(*p) || *p == '_') {
			const gchar *start;

			start = p;
			while (g_ascii_isalnum(*p) || *p == '_')
				p++;
			marker = (gsize)(p - start);
			if ((marker == 5 && strncmp(start, "LF_TR", 5) == 0) ||
			    (marker == 4 && strncmp(start, "LF_N", 4) == 0) ||
			    (marker == 6 && strncmp(start, "LF_TRN", 6) == 0)) {
				const gchar *q;
				guint l;

				q = p;
				l = line;
				skip_space(&q, &l);
				if (*q != '(')
					continue;
				q++;
				if (marker == 6) {
					g_autofree gchar *one = NULL;
					g_autofree gchar *other = NULL;
					g_autofree gchar *key = NULL;

					one = read_literals(&q, &l, error);
					if (one == NULL)
						return NULL;
					if (*q != ',') {
						g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
						            "line %u: LF_TRN needs two string literals", l);
						return NULL;
					}
					q++;
					other = read_literals(&q, &l, error);
					if (other == NULL)
						return NULL;
					key = g_strconcat(one, "#one", NULL);
					add_row(rows, key, one);
					g_free(key);
					key = g_strconcat(one, "#other", NULL);
					add_row(rows, key, other);
				} else {
					g_autofree gchar *text = NULL;

					text = read_literals(&q, &l, error);
					if (text == NULL)
						return NULL;
					if (*q != ')') {
						g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
						            "line %u: %.*s takes one string literal", l,
						            (gint)marker, start);
						return NULL;
					}
					q++;
					add_row(rows, text, text);
				}
				p = q;
				line = l;
			}
			continue;
		}
		p++;
	}
	return (GPtrArray *)g_steal_pointer(&rows);
}

/* --- GObject --- */

static void
lf_l10n_finalize(GObject *object)
{
	LfL10n *self;

	self = LF_L10N(object);
	pack_state_free(self->state);
	g_hash_table_unref(self->cache);
	g_hash_table_unref(self->refused);
	g_free(self->fallback_font);
	g_free(self->system_font);
	g_free(self->last_language);
	g_free(self->last_pack);
	if (self->vfs != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->vfs), (gpointer *)&self->vfs);
	if (default_l10n == self)
		default_l10n = NULL;

	G_OBJECT_CLASS(lf_l10n_parent_class)->finalize(object);
}

static void
lf_l10n_class_init(LfL10nClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->finalize = lf_l10n_finalize;

	/**
	 * LfL10n::changed:
	 * @self: the #LfL10n
	 *
	 * Emitted after every load or reset: the language, the pack or
	 * the translations changed.
	 */
	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lf_l10n_init(LfL10n *self)
{
	self->state = pack_state_new(LF_L10N_DEFAULT_LANGUAGE);
	self->cache = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->refused = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
}

LfL10n *
lf_l10n_new(void)
{
	return (LfL10n *)g_object_new(LF_TYPE_L10N, NULL);
}

LfL10n *
lf_l10n_get_default(void)
{
	if (default_l10n == NULL)
		default_l10n = lf_l10n_new();
	return default_l10n;
}

LfL10n *
lf_l10n_peek_default(void)
{
	return default_l10n;
}
