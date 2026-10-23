/*
 * lf-quest-dfu.c - the Daggerfall Unity front end: quest text to the IR
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity (MIT License):
 *   Copyright (C) 2009-2023 Daggerfall Workshop
 *   Original author: Gavin Clayton (interkarma@dfworkshop.net)
 *   Assets/Scripts/Game/Questing/Parser.cs, Task.cs, Clock.cs, Item.cs,
 *   Person.cs, Place.cs, Foe.cs, QuestResource.cs, Message.cs, the
 *   action templates in Questing/Actions and Utility/Table.cs; (M9)
 *   Parser.ParseLocalized and QuestMachine.ParseLocalizedQuestText.
 *   See docs/licenses.org for the full notice.
 *
 * The port keeps Daggerfall Unity's structure and its regular
 * expressions (compiled as PCRE with duplicate names, which GLib
 * resolves to the first group that matched, as .NET does for the
 * alternatives used here):
 *
 *   1. a first pass splits the header, the QRC section and the QBN
 *      section (QBN comment lines dropped);
 *   2. QRC message blocks ("Message:  1011", "QuestorOffer:  [1000]")
 *      become messages;
 *   3. QBN lines are classified exactly like Parser.ParseQBN: lines
 *      starting with clock/item/person/foe/place declare resources,
 *      "variable" lines and global variable names declare tasks, blocks
 *      with "task:" or "until ... performed:" headers are tasks, and the
 *      first other block is the headless start-up task;
 *   4. after every task is declared (actions may name tasks declared
 *      further down), each action line is matched against the action
 *      templates in Daggerfall Unity's registration order and becomes
 *      an IR action.
 *
 * Where Daggerfall Unity defers a failure to run time (an action naming
 * a symbol the quest does not declare, a table name it cannot resolve
 * in an action) the action is dropped with a warning; where it throws
 * while parsing, so does this.
 */

#include "librefall.h"
#include "quest/lf-quest-dfu.h"

#include <stdlib.h>
#include <string.h>

/* --- tables --- */

G_DEFINE_ENUM_TYPE(LfQuestDfuTable, lf_quest_dfu_table,
	G_DEFINE_ENUM_VALUE(LF_QUEST_DFU_TABLE_PLACES, "places"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_DFU_TABLE_FOES, "foes"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_DFU_TABLE_ITEMS, "items"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_DFU_TABLE_FACTIONS, "factions"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_DFU_TABLE_GLOBAL_VARS, "globalvars"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_DFU_TABLE_STATIC_MESSAGES, "staticmessages"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_DFU_TABLE_DISEASES, "diseases"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_DFU_TABLE_SPELLS, "spells"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_DFU_TABLE_SOUNDS, "sounds"))

#define DFU_TABLE_COUNT (LF_QUEST_DFU_TABLE_SOUNDS + 1)

/* file names, in LfQuestDfuTable order; required tables first */
static const struct {
	const gchar *file;
	gboolean     required;
} table_files[DFU_TABLE_COUNT] = {
	{ "Quests-Places.txt", TRUE },
	{ "Quests-Foes.txt", TRUE },
	{ "Quests-Items.txt", TRUE },
	{ "Quests-Factions.txt", TRUE },
	{ "Quests-GlobalVars.txt", TRUE },
	{ "Quests-StaticMessages.txt", TRUE },
	{ "Quests-Diseases.txt", FALSE },
	{ "Quests-Spells.txt", FALSE },
	{ "Quests-Sounds.txt", FALSE }
};

/* one parsed table: column names and key -> row (strv of values) */
typedef struct {
	gchar      **columns;
	GHashTable  *rows;      /* key -> gchar ** (values in column order) */
	guint        key;       /* the key column */
} DfuTable;

struct _LfQuestDfuTables {
	GObject   parent_instance;
	DfuTable  tables[DFU_TABLE_COUNT];
};

G_DEFINE_FINAL_TYPE(LfQuestDfuTables, lf_quest_dfu_tables, G_TYPE_OBJECT)

static void
dfu_table_clear(DfuTable *table)
{
	g_clear_pointer(&table->columns, g_strfreev);
	g_clear_pointer(&table->rows, g_hash_table_unref);
}

static void
lf_quest_dfu_tables_finalize(GObject *object)
{
	LfQuestDfuTables *self;
	guint i;

	self = LF_QUEST_DFU_TABLES(object);
	for (i = 0; i < DFU_TABLE_COUNT; i++)
		dfu_table_clear(&self->tables[i]);
	G_OBJECT_CLASS(lf_quest_dfu_tables_parent_class)->finalize(object);
}

static void
lf_quest_dfu_tables_class_init(LfQuestDfuTablesClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_quest_dfu_tables_finalize;
}

static void
lf_quest_dfu_tables_init(LfQuestDfuTables *self)
{
	(void)self;
}

LfQuestDfuTables *
lf_quest_dfu_tables_new(void)
{
	return (LfQuestDfuTables *)g_object_new(LF_TYPE_QUEST_DFU_TABLES, NULL);
}

/* splits on ',' and trims every field (Table.LoadRow) */
static gchar **
split_trimmed(
	const gchar *text,
	const gchar *separator
){
	gchar **parts;
	guint i;

	parts = g_strsplit(text, separator, -1);
	for (i = 0; parts[i] != NULL; i++)
		g_strstrip(parts[i]);
	return parts;
}

/*
 * Table.LoadTable: lines starting with '-' are comments, "//" starts an
 * inline comment, "schema:" names the columns with '*' on the key, rows
 * must have exactly one value per column.  A duplicate key keeps the
 * first row (Daggerfall Unity logs and ignores it).
 */
gboolean
lf_quest_dfu_tables_load_text(
	LfQuestDfuTables  *self,
	LfQuestDfuTable    table,
	const gchar       *text,
	GError           **error
){
	g_auto(GStrv) lines = NULL;
	g_auto(GStrv) columns = NULL;
	g_autoptr(GHashTable) rows = NULL;
	gint key;
	guint i;

	g_return_val_if_fail(LF_IS_QUEST_DFU_TABLES(self), FALSE);
	g_return_val_if_fail((guint)table < DFU_TABLE_COUNT, FALSE);
	g_return_val_if_fail(text != NULL, FALSE);

	key = -1;
	rows = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)g_strfreev);
	lines = g_strsplit_set(text, "\r\n", -1);
	for (i = 0; lines[i] != NULL; i++) {
		g_autofree gchar *line = NULL;
		gchar *comment;

		line = g_strstrip(g_strdup(lines[i]));
		if (line[0] == '-' || line[0] == '\0')
			continue;
		comment = strstr(line, "//");
		if (comment != NULL) {
			*comment = '\0';
			g_strstrip(line);
		}
		if (g_ascii_strncasecmp(line, "schema:", 7) == 0) {
			guint c;

			g_clear_pointer(&columns, g_strfreev);
			columns = split_trimmed(line + 7, ",");
			key = -1;
			for (c = 0; columns[c] != NULL; c++) {
				if (columns[c][0] == '*') {
					gchar *bare;

					if (key >= 0) {
						g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
						            "table %s: two key columns",
						            table_files[table].file);
						return FALSE;
					}
					key = (gint)c;
					bare = g_strdup(columns[c] + 1);
					g_free(columns[c]);
					columns[c] = bare;
				}
				if (columns[c][0] == '$')
					memmove(columns[c], columns[c] + 1, strlen(columns[c]));
			}
			if (key < 0) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "table %s: the schema has no key column",
				            table_files[table].file);
				return FALSE;
			}
			continue;
		}
		if (columns == NULL || key < 0)
			continue;
		{
			gchar **values;

			values = split_trimmed(line, ",");
			if (g_strv_length(values) != g_strv_length(columns)) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "table %s: line %u does not match the schema: %s",
				            table_files[table].file, i + 1, line);
				g_strfreev(values);
				return FALSE;
			}
			if (g_hash_table_contains(rows, values[key]))
				g_strfreev(values);
			else
				g_hash_table_insert(rows, g_strdup(values[key]), values);
		}
	}
	if (columns == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "table %s: no schema", table_files[table].file);
		return FALSE;
	}

	dfu_table_clear(&self->tables[table]);
	self->tables[table].columns = g_steal_pointer(&columns);
	self->tables[table].rows = g_steal_pointer(&rows);
	self->tables[table].key = (guint)key;
	return TRUE;
}

LfQuestDfuTables *
lf_quest_dfu_tables_new_from_dir(
	const gchar  *dir,
	GError      **error
){
	g_autoptr(LfQuestDfuTables) self = NULL;
	guint i;

	g_return_val_if_fail(dir != NULL, NULL);

	self = lf_quest_dfu_tables_new();
	for (i = 0; i < DFU_TABLE_COUNT; i++) {
		g_autofree gchar *path = NULL;
		g_autofree gchar *text = NULL;

		path = lf_fs_find_child_ci(dir, table_files[i].file);
		if (path == NULL) {
			if (!table_files[i].required)
				continue;
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
			            "%s: no %s", dir, table_files[i].file);
			return NULL;
		}
		if (!g_file_get_contents(path, &text, NULL, error))
			return NULL;
		if (!lf_quest_dfu_tables_load_text(self, (LfQuestDfuTable)i, text, error))
			return NULL;
	}
	return (LfQuestDfuTables *)g_steal_pointer(&self);
}

static gchar **
table_row(
	LfQuestDfuTables *self,
	LfQuestDfuTable   table,
	const gchar      *name
){
	if (name == NULL || self->tables[table].rows == NULL)
		return NULL;
	return (gchar **)g_hash_table_lookup(self->tables[table].rows, name);
}

gboolean
lf_quest_dfu_tables_has(
	LfQuestDfuTables *self,
	LfQuestDfuTable   table,
	const gchar      *name
){
	g_return_val_if_fail(LF_IS_QUEST_DFU_TABLES(self), FALSE);
	g_return_val_if_fail((guint)table < DFU_TABLE_COUNT, FALSE);

	return table_row(self, table, name) != NULL;
}

/* Place.CustomParseInt: decimal or 0x hexadecimal, optional sign */
static gboolean
parse_table_int(
	const gchar *text,
	gint        *value
){
	gchar *end;
	gint64 v;

	if (text == NULL || text[0] == '\0')
		return FALSE;
	if (g_ascii_strncasecmp(text, "0x", 2) == 0)
		v = (gint64)g_ascii_strtoull(text + 2, &end, 16);
	else
		v = g_ascii_strtoll(text, &end, 10);
	if (*end != '\0')
		return FALSE;
	*value = (gint)v;
	return TRUE;
}

gboolean
lf_quest_dfu_tables_lookup(
	LfQuestDfuTables *self,
	LfQuestDfuTable   table,
	const gchar      *name,
	const gchar      *column,
	gint             *value
){
	gchar **row;
	guint c;

	g_return_val_if_fail(LF_IS_QUEST_DFU_TABLES(self), FALSE);
	g_return_val_if_fail((guint)table < DFU_TABLE_COUNT, FALSE);
	g_return_val_if_fail(column != NULL, FALSE);
	g_return_val_if_fail(value != NULL, FALSE);

	row = table_row(self, table, name);
	if (row == NULL)
		return FALSE;
	for (c = 0; self->tables[table].columns[c] != NULL; c++) {
		if (g_strcmp0(self->tables[table].columns[c], column) == 0)
			return parse_table_int(row[c], value);
	}
	return FALSE;
}

/*
 * Table.AddIntoTable: rows in the loaded schema appended to a table
 * (a mod's own foes, Daggerfall Enemy Expansion's new enemies); comment
 * and empty lines skipped, "//" ends a row, a key already present keeps
 * its row as Table.LoadRow does.  Every row is checked before any is
 * added.
 */
guint
lf_quest_dfu_tables_add_rows(
	LfQuestDfuTables  *self,
	LfQuestDfuTable    table,
	const gchar       *const *rows,
	GError           **error
){
	g_autoptr(GPtrArray) parsed = NULL;
	DfuTable *t;
	guint columns;
	guint key;
	guint added;
	guint i;

	g_return_val_if_fail(LF_IS_QUEST_DFU_TABLES(self), 0);
	g_return_val_if_fail((guint)table < DFU_TABLE_COUNT, 0);
	g_return_val_if_fail(error == NULL || *error == NULL, 0);

	t = &self->tables[table];
	if (t->columns == NULL || t->rows == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "table %s is not loaded",
		            table_files[table].file);
		return 0;
	}
	if (rows == NULL)
		return 0;
	columns = g_strv_length(t->columns);

	/* --- the rows, checked against the schema first --- */
	parsed = g_ptr_array_new_with_free_func((GDestroyNotify)g_strfreev);
	for (i = 0; rows[i] != NULL; i++) {
		g_autofree gchar *line = NULL;
		gchar *comment;
		gchar **values;

		line = g_strstrip(g_strdup(rows[i]));
		if (line[0] == '-' || line[0] == '\0')
			continue;
		comment = strstr(line, "//");
		if (comment != NULL) {
			*comment = '\0';
			g_strstrip(line);
		}
		values = split_trimmed(line, ",");
		if (g_strv_length(values) != columns) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "table %s: \"%s\" does not match the schema", table_files[table].file, line);
			g_strfreev(values);
			return 0;
		}
		g_ptr_array_add(parsed, values);
	}

	/* --- in, under the schema's key column --- */
	key = t->key;
	added = 0;
	for (i = 0; i < parsed->len; i++) {
		gchar **values;

		values = (gchar **)g_ptr_array_index(parsed, i);
		if (g_hash_table_contains(t->rows, values[key]))
			continue;
		g_hash_table_insert(t->rows, g_strdup(values[key]), g_strdupv(values));
		added++;
	}
	return added;
}

guint
lf_quest_dfu_tables_get_row_count(
	LfQuestDfuTables *self,
	LfQuestDfuTable   table
){
	g_return_val_if_fail(LF_IS_QUEST_DFU_TABLES(self), 0);
	g_return_val_if_fail((guint)table < DFU_TABLE_COUNT, 0);

	if (self->tables[table].rows == NULL)
		return 0;
	return g_hash_table_size(self->tables[table].rows);
}

/* --- locating an install --- */

/* @dfu_path, @dfu_path/StreamingAssets, @dfu_path/Assets/StreamingAssets */
static gchar *
find_streaming_dir(const gchar *dfu_path)
{
	static const gchar * const candidates[] = {
		".", "..", "StreamingAssets", "Assets/StreamingAssets",
		"DaggerfallUnity_Data/StreamingAssets", NULL
	};
	guint i;

	for (i = 0; candidates[i] != NULL; i++) {
		g_autofree gchar *dir = NULL;
		g_autofree gchar *tables = NULL;
		g_autofree gchar *quests = NULL;

		dir = g_build_filename(dfu_path, candidates[i], NULL);
		tables = lf_fs_find_child_ci(dir, "Tables");
		quests = lf_fs_find_child_ci(dir, "Quests");
		if (tables != NULL && quests != NULL &&
		    g_file_test(tables, G_FILE_TEST_IS_DIR) &&
		    g_file_test(quests, G_FILE_TEST_IS_DIR))
			return g_steal_pointer(&dir);
	}
	return NULL;
}

gchar *
lf_quest_dfu_find_tables_dir(const gchar *dfu_path)
{
	g_autofree gchar *streaming = NULL;

	g_return_val_if_fail(dfu_path != NULL, NULL);

	streaming = find_streaming_dir(dfu_path);
	if (streaming == NULL)
		return NULL;
	return lf_fs_find_child_ci(streaming, "Tables");
}

gchar *
lf_quest_dfu_find_quests_dir(const gchar *dfu_path)
{
	g_autofree gchar *streaming = NULL;

	g_return_val_if_fail(dfu_path != NULL, NULL);

	streaming = find_streaming_dir(dfu_path);
	if (streaming == NULL)
		return NULL;
	return lf_fs_find_child_ci(streaming, "Quests");
}

/* --- regular expressions --- */

/*
 * Compiled patterns are cached for the life of the process: the action
 * templates are fixed strings and a quest load matches thousands of
 * lines.  The lock makes loads from several threads safe.
 */
G_LOCK_DEFINE_STATIC(regex_cache);
static GHashTable *regex_cache = NULL;

static GRegex *
get_regex(const gchar *pattern)
{
	GRegex *regex;

	G_LOCK(regex_cache);
	if (regex_cache == NULL)
		regex_cache = g_hash_table_new(g_str_hash, g_str_equal);
	regex = (GRegex *)g_hash_table_lookup(regex_cache, pattern);
	if (regex == NULL) {
		g_autoptr(GError) error = NULL;

		regex = g_regex_new(pattern, G_REGEX_DUPNAMES, 0, &error);
		if (regex == NULL)
			g_error("quest DFU pattern does not compile: %s: %s", pattern, error->message);
		g_hash_table_insert(regex_cache, (gpointer)pattern, regex);
	}
	G_UNLOCK(regex_cache);
	return regex;
}

/* the text of a named group that took part in the match, or NULL */
static gchar *
grp(
	GMatchInfo  *match,
	const gchar *name
){
	gint start;
	gint end;

	if (!g_match_info_fetch_named_pos(match, name, &start, &end) || start < 0)
		return NULL;
	return g_match_info_fetch_named(match, name);
}

/* TRUE when the named group took part and is non-empty (.NET Value != "") */
static gboolean
grp_set(
	GMatchInfo  *match,
	const gchar *name
){
	g_autofree gchar *value = NULL;

	value = grp(match, name);
	return value != NULL && value[0] != '\0';
}

/* Parser.ParseInt: 0 for an empty or absent group */
static gint
grp_int(
	GMatchInfo  *match,
	const gchar *name
){
	g_autofree gchar *value = NULL;

	value = grp(match, name);
	if (value == NULL || value[0] == '\0')
		return 0;
	return (gint)g_ascii_strtoll(value, NULL, 10);
}

/* --- parse context --- */

typedef struct {
	LfQuest           *quest;
	LfQuestDfuTables  *tables;
	GPtrArray         *warnings;
} DfuCtx;

static void
warn(
	DfuCtx      *c,
	const gchar *format,
	...
) G_GNUC_PRINTF(2, 3);

static void
warn(
	DfuCtx      *c,
	const gchar *format,
	...
){
	va_list args;

	va_start(args, format);
	g_ptr_array_add(c->warnings, g_strdup_vprintf(format, args));
	va_end(args);
}

/* a fixed message name ("QuestComplete") through the static messages table */
static gint
static_message_id(
	DfuCtx      *c,
	const gchar *name
){
	gint id;

	if (name == NULL ||
	    !lf_quest_dfu_tables_lookup(c->tables, LF_QUEST_DFU_TABLE_STATIC_MESSAGES, name, "id", &id))
		return 0;
	return id;
}

/* "id" group, else "idName" (or @name_group) through the static messages */
static guint
message_from(
	DfuCtx      *c,
	GMatchInfo  *m,
	const gchar *id_group,
	const gchar *name_group
){
	gint id;

	id = grp_int(m, id_group);
	if (id == 0 && name_group != NULL) {
		g_autofree gchar *name = NULL;

		name = grp(m, name_group);
		if (name != NULL && name[0] != '\0')
			id = static_message_id(c, name);
	}
	return id > 0 ? (guint)id : 0;
}

/*
 * Resolves a symbol to a resource argument of @kind.  An absent group
 * fills NONE; a symbol the quest does not declare (or declares as
 * another kind) is a warning and FALSE so the caller drops the action,
 * as Daggerfall Unity's action would find nothing at run time.
 */
static gboolean
res_arg(
	DfuCtx         *c,
	GMatchInfo     *m,
	const gchar    *group,
	LfQuestArgKind  kind,
	LfQuestArg     *out,
	const gchar    *line
){
	g_autofree gchar *symbol = NULL;
	const LfQuestResource *resource;
	gint index;

	lf_quest_arg_none(out);
	symbol = grp(m, group);
	if (symbol == NULL || symbol[0] == '\0')
		return TRUE;
	index = lf_quest_find_resource(c->quest, symbol);
	if (index < 0) {
		warn(c, "'%s': no resource %s", line, symbol);
		return FALSE;
	}
	resource = lf_quest_get_resource(c->quest, (guint)index);
	if (kind != LF_QUEST_ARG_RESOURCE &&
	    lf_quest_arg_kind_for_resource(resource->kind) != kind) {
		warn(c, "'%s': %s is a %s", line, symbol,
		     lf_enum_to_nick(LF_TYPE_QUEST_RESOURCE_KIND, (gint)resource->kind));
		return FALSE;
	}
	lf_quest_arg_resource(out, lf_quest_arg_kind_for_resource(resource->kind), (guint)index);
	return TRUE;
}

/* a task symbol to a task argument; FALSE (warning) when undeclared */
static gboolean
task_arg_named(
	DfuCtx      *c,
	const gchar *symbol,
	guint        flags,
	LfQuestArg  *out,
	const gchar *line
){
	gint index;

	lf_quest_arg_none(out);
	if (symbol == NULL || symbol[0] == '\0')
		return TRUE;
	index = lf_quest_find_task(c->quest, symbol);
	if (index < 0) {
		warn(c, "'%s': no task %s", line, symbol);
		return FALSE;
	}
	lf_quest_arg_task(out, (guint)index, flags);
	return TRUE;
}

static gboolean
task_arg(
	DfuCtx      *c,
	GMatchInfo  *m,
	const gchar *group,
	LfQuestArg  *out,
	const gchar *line
){
	g_autofree gchar *symbol = NULL;

	symbol = grp(m, group);
	return task_arg_named(c, symbol, 0, out, line);
}

/*
 * Appends an action.  The schema check cannot fail for arguments the
 * builders produce; if it does, the line is reported and dropped.
 */
static void
emit(
	DfuCtx           *c,
	guint             task,
	LfQuestOp         op,
	guint             message,
	const LfQuestArg *args,
	guint             n_args,
	const gchar      *line
){
	g_autoptr(GError) error = NULL;
	gint index;

	index = lf_quest_add_action(c->quest, task, op, message, args, n_args, &error);
	if (index < 0) {
		warn(c, "'%s': %s", line, error->message);
		return;
	}
	lf_quest_set_action_origin(c->quest, (guint)index, -1, -1, line);
}

/* "ShortBlade" / "short_blade" / "short-blade": letters and digits, lower case */
static gchar *
normalize_name(const gchar *name)
{
	GString *out;
	const gchar *p;

	out = g_string_new(NULL);
	for (p = name; *p != '\0'; p++) {
		if (g_ascii_isalnum(*p))
			g_string_append_c(out, g_ascii_tolower(*p));
	}
	return g_string_free(out, FALSE);
}

/* an enum value whose nick matches @name ignoring case and separators */
static gint
enum_by_loose_name(
	GType        type,
	const gchar *name
){
	g_autoptr(GEnumClass) klass = NULL;
	g_autofree gchar *want = NULL;
	guint i;

	if (name == NULL)
		return -1;
	klass = (GEnumClass *)g_type_class_ref(type);
	want = normalize_name(name);
	for (i = 0; i < klass->n_values; i++) {
		g_autofree gchar *have = NULL;

		have = normalize_name(klass->values[i].value_nick);
		if (g_strcmp0(have, want) == 0)
			return klass->values[i].value;
	}
	return -1;
}

/* the index of @name in a NULL-terminated list, ignoring case; -1 */
static gint
index_in(
	const gchar * const *list,
	const gchar         *name
){
	guint i;

	for (i = 0; name != NULL && list[i] != NULL; i++) {
		if (g_ascii_strcasecmp(list[i], name) == 0)
			return (gint)i;
	}
	return -1;
}

/* --- action templates --- */

typedef void (*BuildFunc)(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line);

typedef struct {
	const gchar *pattern;
	BuildFunc    build;
} ActionTemplate;

#define ARGS_INIT(args) \
	G_STMT_START { guint _i; for (_i = 0; _i < LF_QUEST_MAX_PARAMS; _i++) lf_quest_arg_none(&(args)[_i]); } G_STMT_END

/* WhenPcEntersExits: the exterior type is a Quests-Places row with p1 = 2 */
static void
build_when_pc_enters_exits(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];
	g_autofree gchar *type = NULL;
	gint p1;
	gint p2;

	ARGS_INIT(args);
	type = grp(m, "exteriorType");
	if (!lf_quest_dfu_tables_lookup(c->tables, LF_QUEST_DFU_TABLE_PLACES, type, "p1", &p1) ||
	    p1 != 2 ||
	    !lf_quest_dfu_tables_lookup(c->tables, LF_QUEST_DFU_TABLE_PLACES, type, "p2", &p2)) {
		warn(c, "'%s': %s is not an exterior type (p1 = 2) in Quests-Places", line, type);
		return;
	}
	lf_quest_arg_int(&args[0], grp_set(m, "enters") ? 1 : 0);
	lf_quest_arg_int(&args[1], p2);
	emit(c, task, LF_QUEST_OP_WHEN_PC_ENTERS_EXITS, 0, args, 2, line);
}

/* an individual NPC name to its faction id (Quests-Factions p3), -1 */
static gint
individual_faction(
	DfuCtx      *c,
	const gchar *name
){
	gint faction;

	if (!lf_quest_dfu_tables_lookup(c->tables, LF_QUEST_DFU_TABLE_FACTIONS, name, "p3", &faction))
		return -1;
	return faction;
}

static void
build_when_npc_is_available(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];
	g_autofree gchar *name = NULL;

	ARGS_INIT(args);
	name = grp(m, "individualNPCName");
	lf_quest_arg_int(&args[0], individual_faction(c, name));
	lf_quest_arg_string(&args[1], name);
	emit(c, task, LF_QUEST_OP_WHEN_NPC_IS_AVAILABLE, 0, args, 2, line);
}

static void
build_when_repute_with(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];
	g_autofree gchar *name = NULL;

	ARGS_INIT(args);
	name = grp(m, "individualNPCName");
	lf_quest_arg_int(&args[0], individual_faction(c, name));
	lf_quest_arg_int(&args[1], grp_int(m, "minRepValue"));
	lf_quest_arg_string(&args[2], name);
	emit(c, task, LF_QUEST_OP_WHEN_REPUTE_WITH, 0, args, 3, line);
}

static void
build_when_skill_level(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];
	g_autofree gchar *name = NULL;
	gint skill;

	ARGS_INIT(args);
	name = grp(m, "skillName");
	skill = enum_by_loose_name(LF_TYPE_SKILL, name);
	if (skill < 0) {
		warn(c, "'%s': %s is not a skill", line, name);
		return;
	}
	lf_quest_arg_int(&args[0], skill);
	lf_quest_arg_int(&args[1], grp_int(m, "minSkillValue"));
	lf_quest_arg_string(&args[2], name);
	emit(c, task, LF_QUEST_OP_WHEN_SKILL_LEVEL, 0, args, 3, line);
}

static void
build_when_attribute_level(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];
	g_autofree gchar *name = NULL;
	gint attribute;

	ARGS_INIT(args);
	name = grp(m, "attributeName");
	attribute = enum_by_loose_name(LF_TYPE_ATTRIBUTE, name);
	if (attribute < 0) {
		warn(c, "'%s': %s is not an attribute", line, name);
		return;
	}
	lf_quest_arg_int(&args[0], attribute);
	lf_quest_arg_int(&args[1], grp_int(m, "minAttributeValue"));
	lf_quest_arg_string(&args[2], name);
	emit(c, task, LF_QUEST_OP_WHEN_ATTRIBUTE_LEVEL, 0, args, 3, line);
}

/*
 * WhenTask: every "when [not] X", "and [not] X", "or [not] X" term in
 * order.  "or" terms carry the OR flag, "not" terms NEGATED; the
 * machine evaluates them like WhenTask.CheckEvals.
 */
static void
build_when_task(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	static const gchar *pattern =
		"when not (?<taskName>[a-zA-Z0-9_.]+)|when (?<taskName>[a-zA-Z0-9_.]+)|"
		"and not (?<taskName>[a-zA-Z0-9_.]+)|and (?<taskName>[a-zA-Z0-9_.]+)|"
		"or not (?<taskName>[a-zA-Z0-9_.]+)|or (?<taskName>[a-zA-Z0-9_.]+)";
	g_autoptr(GMatchInfo) terms = NULL;
	g_autoptr(GArray) args = NULL;

	(void)m;
	args = g_array_new(FALSE, TRUE, sizeof(LfQuestArg));
	g_regex_match(get_regex(pattern), line, 0, &terms);
	while (g_match_info_matches(terms)) {
		g_autofree gchar *whole = NULL;
		g_autofree gchar *name = NULL;
		LfQuestArg arg;
		guint flags;

		whole = g_match_info_fetch(terms, 0);
		name = grp(terms, "taskName");
		flags = 0;
		if (strstr(whole, " not ") != NULL)
			flags |= LF_QUEST_ARG_FLAG_NEGATED;
		if (g_str_has_prefix(whole, "or "))
			flags |= LF_QUEST_ARG_FLAG_OR;
		if (!task_arg_named(c, name, flags, &arg, line))
			return;
		g_array_append_val(args, arg);
		g_match_info_next(terms, NULL);
	}
	if (args->len == 0) {
		warn(c, "'%s': a when condition without terms", line);
		return;
	}
	emit(c, task, LF_QUEST_OP_WHEN_TASK, 0, (const LfQuestArg *)args->data, args->len, line);
}

/* ClickedNpc: "clicked npc X [say N]" or "clicked X and at least N gold otherwise do T" */
static void
build_clicked_npc(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];

	ARGS_INIT(args);
	if (!res_arg(c, m, "anNPC", LF_QUEST_ARG_PERSON, &args[0], line))
		return;
	if (grp_set(m, "goldAmount")) {
		lf_quest_arg_int(&args[1], grp_int(m, "goldAmount"));
		if (!task_arg(c, m, "taskName", &args[2], line))
			return;
	}
	emit(c, task, LF_QUEST_OP_CLICKED_NPC, message_from(c, m, "id", "idName"), args, 3, line);
}

static void
build_clicked_item(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];

	ARGS_INIT(args);
	if (!res_arg(c, m, "anItem", LF_QUEST_ARG_ITEM, &args[0], line))
		return;
	emit(c, task, LF_QUEST_OP_CLICKED_ITEM, message_from(c, m, "id", "idName"), args, 1, line);
}

static void
build_level_completed(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];

	ARGS_INIT(args);
	lf_quest_arg_int(&args[0], grp_int(m, "minLevelValue"));
	emit(c, task, LF_QUEST_OP_LEVEL_COMPLETED, 0, args, 1, line);
}

static void
build_injured_foe(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];

	ARGS_INIT(args);
	if (!res_arg(c, m, "aFoe", LF_QUEST_ARG_FOE, &args[0], line))
		return;
	emit(c, task, LF_QUEST_OP_INJURED_FOE, message_from(c, m, "textID", NULL), args, 1, line);
}

/* KilledFoe: "killed [N] FOE [saying N]", at least one kill */
static void
build_killed_foe(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];

	ARGS_INIT(args);
	if (!res_arg(c, m, "aFoe", LF_QUEST_ARG_FOE, &args[0], line))
		return;
	lf_quest_arg_int(&args[1], MAX(grp_int(m, "kills"), 1));
	emit(c, task, LF_QUEST_OP_KILLED_FOE, message_from(c, m, "sayingID", NULL), args, 2, line);
}

static void
build_toting(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];

	ARGS_INIT(args);
	if (!res_arg(c, m, "anItem", LF_QUEST_ARG_ITEM, &args[0], line) ||
	    !res_arg(c, m, "anNPC", LF_QUEST_ARG_PERSON, &args[1], line))
		return;
	emit(c, task, LF_QUEST_OP_TOTING_ITEM_AND_CLICKED_NPC,
	     message_from(c, m, "id", "idName"), args, 2, line);
}

/* DailyFrom: times as minutes of the day */
static void
build_daily_from(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];

	ARGS_INIT(args);
	lf_quest_arg_int(&args[0], grp_int(m, "hours1") * 60 + grp_int(m, "minutes1"));
	lf_quest_arg_int(&args[1], grp_int(m, "hours2") * 60 + grp_int(m, "minutes2"));
	emit(c, task, LF_QUEST_OP_DAILY_FROM, 0, args, 2, line);
}

static void
build_dropped_item_at_place(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];

	ARGS_INIT(args);
	if (!res_arg(c, m, "anItem", LF_QUEST_ARG_ITEM, &args[0], line) ||
	    !res_arg(c, m, "aPlace", LF_QUEST_ARG_PLACE, &args[1], line))
		return;
	emit(c, task, LF_QUEST_OP_DROPPED_ITEM_AT_PLACE, message_from(c, m, "id", NULL), args, 2, line);
}

static const gchar * const season_names[] = { "fall", "summer", "spring", "winter", NULL };
static const gchar * const weather_names[] = {
	"sunny", "cloudy", "overcast", "fog", "rain", "thunder", "snow", NULL
};
static const gchar * const climate_names[] = {
	"desert", "desert2", "mountain", "mountainwoods", "rainforest", "ocean",
	"swamp", "subtropical", "woodlands", "hauntedwoodlands", NULL
};
static const gchar * const climate_base_names[] = {
	"desert", "mountain", "temperate", "swamp", NULL
};

static void
build_season(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];
	g_autofree gchar *name = NULL;

	ARGS_INIT(args);
	name = grp(m, "season");
	lf_quest_arg_int(&args[0], index_in(season_names, name));
	lf_quest_arg_string(&args[1], name);
	emit(c, task, LF_QUEST_OP_SEASON, 0, args, 2, line);
}

static void
build_weather(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];
	g_autofree gchar *name = NULL;

	ARGS_INIT(args);
	name = grp(m, "weather");
	lf_quest_arg_int(&args[0], index_in(weather_names, name));
	lf_quest_arg_string(&args[1], name);
	emit(c, task, LF_QUEST_OP_WEATHER, 0, args, 2, line);
}

/* Climate: "climate NAME" (base 0) or "climate base NAME" (base 1) */
static void
build_climate(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];
	g_autofree gchar *name = NULL;
	gboolean base;

	ARGS_INIT(args);
	base = grp_set(m, "base");
	name = base ? grp(m, "climatebase") : grp(m, "climate");
	lf_quest_arg_int(&args[0], index_in(base ? climate_base_names : climate_names, name));
	lf_quest_arg_int(&args[1], base ? 1 : 0);
	lf_quest_arg_string(&args[2], name);
	emit(c, task, LF_QUEST_OP_CLIMATE, 0, args, 3, line);
}

static void
build_end_quest(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	emit(c, task, LF_QUEST_OP_END_QUEST, message_from(c, m, "id", NULL), NULL, 0, line);
}

static void
build_prompt(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];

	ARGS_INIT(args);
	if (!task_arg(c, m, "yesTaskName", &args[0], line) ||
	    !task_arg(c, m, "noTaskName", &args[1], line))
		return;
	emit(c, task, LF_QUEST_OP_PROMPT, message_from(c, m, "id", "idName"), args, 2, line);
}

static void
build_say(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	emit(c, task, LF_QUEST_OP_SAY, message_from(c, m, "id", "idName"), NULL, 0, line);
}

/*
 * PlaySound: "play sound S every N minutes C times" or the classic
 * "play sound S N N" form (interval, unknown).  The sound id comes from
 * Quests-Sounds when it is loaded.
 */
static void
build_play_sound(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];
	g_autofree gchar *name = NULL;
	gint id;

	ARGS_INIT(args);
	name = grp(m, "sound");
	if (!lf_quest_dfu_tables_lookup(c->tables, LF_QUEST_DFU_TABLE_SOUNDS, name, "id", &id))
		id = -1;
	lf_quest_arg_int(&args[0], id);
	lf_quest_arg_int(&args[1], grp_int(m, "n1"));
	lf_quest_arg_int(&args[2], grp_int(m, "count"));
	lf_quest_arg_string(&args[3], name);
	emit(c, task, LF_QUEST_OP_PLAY_SOUND, 0, args, 4, line);
}

static void
build_start_task(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];

	ARGS_INIT(args);
	if (!task_arg(c, m, "taskName", &args[0], line))
		return;
	emit(c, task, LF_QUEST_OP_START_TASK, 0, args, 1, line);
}

/*
 * ClearTask / UnsetTask / PickOneOf: the symbols after the keyword
 * words, split on white space like the C# Split().
 */
static void
build_task_list(
	DfuCtx      *c,
	guint        task,
	const gchar *line,
	guint        skip,
	LfQuestOp    op
){
	g_auto(GStrv) words = NULL;
	g_autoptr(GArray) args = NULL;
	g_autofree gchar *trimmed = NULL;
	guint i;

	args = g_array_new(FALSE, TRUE, sizeof(LfQuestArg));
	trimmed = g_strstrip(g_strdup(line));
	words = g_regex_split_simple("\\s+", trimmed, 0, 0);
	for (i = 0; words[i] != NULL; i++) {
		LfQuestArg arg;

		if (i < skip || words[i][0] == '\0')
			continue;
		if (!task_arg_named(c, words[i], 0, &arg, line))
			return;
		g_array_append_val(args, arg);
	}
	if (args->len == 0) {
		warn(c, "'%s': no tasks", line);
		return;
	}
	emit(c, task, op, 0, (const LfQuestArg *)args->data, args->len, line);
}

/* everything after the first word of the line (the keyword) */
static void
build_clear_task(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	(void)m;
	build_task_list(c, task, line, 1, LF_QUEST_OP_CLEAR_TASK);
}

static void
build_unset_task(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	(void)m;
	build_task_list(c, task, line, 1, LF_QUEST_OP_UNSET_TASK);
}

static void
build_pick_one_of(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	(void)m;
	build_task_list(c, task, line, 3, LF_QUEST_OP_PICK_ONE_OF);
}

static void
build_log_message(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];

	ARGS_INIT(args);
	lf_quest_arg_int(&args[0], grp_int(m, "step"));
	emit(c, task, LF_QUEST_OP_LOG_MESSAGE, (guint)MAX(grp_int(m, "id"), 0), args, 1, line);
}

static void
build_remove_log_message(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];

	ARGS_INIT(args);
	lf_quest_arg_int(&args[0], grp_int(m, "step"));
	emit(c, task, LF_QUEST_OP_REMOVE_LOG_MESSAGE, 0, args, 1, line);
}

static void
build_play_video(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];

	ARGS_INIT(args);
	lf_quest_arg_int(&args[0], grp_int(m, "vidNum"));
	emit(c, task, LF_QUEST_OP_PLAY_VIDEO, 0, args, 1, line);
}

/* PcAt: a place symbol, or "any TYPE" through Quests-Places (p1 0 or 1) */
static void
build_pc_at(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];
	gint p1;
	gint p2;
	gint p3;

	ARGS_INIT(args);
	p1 = p2 = p3 = -1;
	if (grp_set(m, "placeType")) {
		g_autofree gchar *type = NULL;

		type = grp(m, "placeType");
		if (!lf_quest_dfu_tables_lookup(c->tables, LF_QUEST_DFU_TABLE_PLACES, type, "p1", &p1) ||
		    (p1 != 0 && p1 != 1) ||
		    !lf_quest_dfu_tables_lookup(c->tables, LF_QUEST_DFU_TABLE_PLACES, type, "p2", &p2) ||
		    !lf_quest_dfu_tables_lookup(c->tables, LF_QUEST_DFU_TABLE_PLACES, type, "p3", &p3)) {
			warn(c, "'%s': %s is not a building or dungeon type", line, type);
			return;
		}
	} else if (!res_arg(c, m, "aPlace", LF_QUEST_ARG_PLACE, &args[0], line)) {
		return;
	}
	if (!task_arg(c, m, "aTask", &args[1], line))
		return;
	lf_quest_arg_int(&args[2], strstr(line, " do ") != NULL ? 1 : 0);
	lf_quest_arg_int(&args[3], p1);
	lf_quest_arg_int(&args[4], p2);
	lf_quest_arg_int(&args[5], p3);
	emit(c, task, LF_QUEST_OP_PC_AT, message_from(c, m, "id", NULL), args, 6, line);
}

static void
build_create_npc_at(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];

	ARGS_INIT(args);
	if (!res_arg(c, m, "aPlace", LF_QUEST_ARG_PLACE, &args[0], line))
		return;
	emit(c, task, LF_QUEST_OP_CREATE_NPC_AT, 0, args, 1, line);
}

static void
build_create_npc(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];

	ARGS_INIT(args);
	if (!res_arg(c, m, "anNPC", LF_QUEST_ARG_PERSON, &args[0], line))
		return;
	emit(c, task, LF_QUEST_OP_CREATE_NPC, 0, args, 1, line);
}

static void
build_place_npc(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];

	ARGS_INIT(args);
	if (!res_arg(c, m, "anNPC", LF_QUEST_ARG_PERSON, &args[0], line) ||
	    !res_arg(c, m, "aPlace", LF_QUEST_ARG_PLACE, &args[1], line))
		return;
	lf_quest_arg_int(&args[2], grp_set(m, "marker") ? grp_int(m, "marker") : -1);
	emit(c, task, LF_QUEST_OP_PLACE_NPC, 0, args, 3, line);
}

/* PlaceItem: marker preference 0 default, 1 questmarker N, 2 anymarker */
static void
build_place_item(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];
	gint marker;
	gint preference;

	ARGS_INIT(args);
	if (!res_arg(c, m, "anItem", LF_QUEST_ARG_ITEM, &args[0], line) ||
	    !res_arg(c, m, "aPlace", LF_QUEST_ARG_PLACE, &args[1], line))
		return;
	marker = -1;
	preference = 0;
	if (grp_set(m, "marker")) {
		marker = grp_int(m, "marker");
	} else if (grp_set(m, "questmarker")) {
		marker = grp_int(m, "questmarker");
		preference = 1;
	} else if (grp_set(m, "anymarker")) {
		preference = 2;
	}
	lf_quest_arg_int(&args[2], marker);
	lf_quest_arg_int(&args[3], preference);
	emit(c, task, LF_QUEST_OP_PLACE_ITEM, 0, args, 4, line);
}

/* GivePc: "nothing", "ITEM notify N", "ITEM silently", "ITEM" */
static void
build_give_pc(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];
	guint message;
	LfQuestGivePcMode mode;

	ARGS_INIT(args);
	message = message_from(c, m, "id", NULL);
	if (grp_set(m, "nothing")) {
		mode = LF_QUEST_GIVE_PC_NOTHING;
	} else {
		if (!res_arg(c, m, "anItem", LF_QUEST_ARG_ITEM, &args[0], line))
			return;
		if (message != 0)
			mode = LF_QUEST_GIVE_PC_NOTIFY;
		else if (grp_set(m, "silently"))
			mode = LF_QUEST_GIVE_PC_SILENTLY;
		else
			mode = LF_QUEST_GIVE_PC_OFFER;
	}
	lf_quest_arg_int(&args[1], mode);
	emit(c, task, LF_QUEST_OP_GIVE_PC, message, args, 2, line);
}

static void
build_give_item(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];

	ARGS_INIT(args);
	if (!res_arg(c, m, "anItem", LF_QUEST_ARG_ITEM, &args[0], line) ||
	    !res_arg(c, m, "aResource", LF_QUEST_ARG_RESOURCE, &args[1], line))
		return;
	emit(c, task, LF_QUEST_OP_GIVE_ITEM, 0, args, 2, line);
}

static void
build_start_stop_timer(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];

	ARGS_INIT(args);
	if (!res_arg(c, m, "symbol", LF_QUEST_ARG_CLOCK, &args[0], line))
		return;
	emit(c, task, grp_set(m, "start") ? LF_QUEST_OP_START_TIMER : LF_QUEST_OP_STOP_TIMER,
	     0, args, 1, line);
}

/*
 * CreateFoe: "create foe F every M minutes (C times|indefinitely) with
 * P% success" or "send F every M minutes [C times] with P% success";
 * trailing "msg N" options give the message shown on the first spawn.
 * Count -1 is indefinite (send without a count included).
 */
static void
build_create_foe(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];
	g_autoptr(GMatchInfo) options = NULL;
	gint start;
	gint end;
	gint count;
	gboolean send;
	guint message;

	ARGS_INIT(args);
	if (!res_arg(c, m, "symbol", LF_QUEST_ARG_FOE, &args[0], line))
		return;
	send = grp_set(m, "send");
	count = grp_int(m, "count");
	if (grp_set(m, "infinite") || (send && count == 0))
		count = -1;
	message = 0;
	g_match_info_fetch_pos(m, 0, &start, &end);
	if (g_regex_match(get_regex("msg (?<msgId>\\d+)"), line + end, 0, &options))
		message = (guint)grp_int(options, "msgId");
	lf_quest_arg_int(&args[1], grp_int(m, "minutes"));
	lf_quest_arg_int(&args[2], count);
	lf_quest_arg_int(&args[3], grp_int(m, "percent"));
	lf_quest_arg_int(&args[4], send ? 1 : 0);
	emit(c, task, LF_QUEST_OP_CREATE_FOE, message, args, 5, line);
}

static void
build_place_foe(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];

	ARGS_INIT(args);
	if (!res_arg(c, m, "aFoe", LF_QUEST_ARG_FOE, &args[0], line) ||
	    !res_arg(c, m, "aPlace", LF_QUEST_ARG_PLACE, &args[1], line))
		return;
	lf_quest_arg_int(&args[2], grp_set(m, "marker") ? grp_int(m, "marker") : -1);
	emit(c, task, LF_QUEST_OP_PLACE_FOE, 0, args, 3, line);
}

/* one-person actions: hide, restore, destroy, mute, questor add/drop */
static void
build_person_op(
	DfuCtx      *c,
	guint        task,
	GMatchInfo  *m,
	const gchar *line,
	const gchar *group,
	LfQuestOp    op
){
	LfQuestArg args[LF_QUEST_MAX_PARAMS];

	ARGS_INIT(args);
	if (!res_arg(c, m, group, LF_QUEST_ARG_PERSON, &args[0], line))
		return;
	emit(c, task, op, 0, args, 1, line);
}

static void
build_hide_npc(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	build_person_op(c, task, m, line, "anNPC", LF_QUEST_OP_HIDE_NPC);
}

static void
build_restore_npc(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	build_person_op(c, task, m, line, "anNPC", LF_QUEST_OP_RESTORE_NPC);
}

static void
build_destroy_npc(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	build_person_op(c, task, m, line, "anNPC", LF_QUEST_OP_DESTROY_NPC);
}

static void
build_mute_npc(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	build_person_op(c, task, m, line, "anNPC", LF_QUEST_OP_MUTE_NPC);
}

static void
build_add_as_questor(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	build_person_op(c, task, m, line, "target", LF_QUEST_OP_ADD_AS_QUESTOR);
}

static void
build_drop_as_questor(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	build_person_op(c, task, m, line, "target", LF_QUEST_OP_DROP_AS_QUESTOR);
}

/* AddFace / DropFace: a person or a foe */
static void
build_face(
	DfuCtx      *c,
	guint        task,
	GMatchInfo  *m,
	const gchar *line,
	LfQuestOp    op
){
	LfQuestArg args[LF_QUEST_MAX_PARAMS];
	gboolean ok;

	ARGS_INIT(args);
	if (grp_set(m, "aFoe"))
		ok = res_arg(c, m, "aFoe", LF_QUEST_ARG_FOE, &args[0], line);
	else
		ok = res_arg(c, m, "anNPC", LF_QUEST_ARG_PERSON, &args[0], line);
	if (!ok || args[0].kind == LF_QUEST_ARG_NONE)
		return;
	emit(c, task, op, op == LF_QUEST_OP_ADD_FACE ? message_from(c, m, "sayingID", NULL) : 0,
	     args, 1, line);
}

static void
build_add_face(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	build_face(c, task, m, line, LF_QUEST_OP_ADD_FACE);
}

static void
build_drop_face(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	build_face(c, task, m, line, LF_QUEST_OP_DROP_FACE);
}

static void
build_get_item(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];

	ARGS_INIT(args);
	if (!res_arg(c, m, "anItem", LF_QUEST_ARG_ITEM, &args[0], line))
		return;
	emit(c, task, LF_QUEST_OP_GET_ITEM, message_from(c, m, "id", NULL), args, 2, line);
}

/* StartQuest: "start quest N N" (classic indices) or "start quest NAME" */
static void
build_start_quest(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];
	g_autofree gchar *name = NULL;

	ARGS_INIT(args);
	name = grp(m, "questName");
	lf_quest_arg_int(&args[0], grp_int(m, "questIndex1"));
	lf_quest_arg_int(&args[1], grp_int(m, "questIndex2"));
	if (name != NULL && name[0] != '\0')
		lf_quest_arg_string(&args[2], name);
	emit(c, task, LF_QUEST_OP_START_QUEST, 0, args, 3, line);
}

static void
build_run_quest(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];
	g_autofree gchar *name = NULL;

	ARGS_INIT(args);
	name = grp(m, "questName");
	lf_quest_arg_string(&args[0], name);
	if (!task_arg(c, m, "successTask", &args[1], line) ||
	    !task_arg(c, m, "failureTask", &args[2], line))
		return;
	emit(c, task, LF_QUEST_OP_RUN_QUEST, 0, args, 3, line);
}

static void
build_change_repute_with(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];
	g_autofree gchar *sign = NULL;
	gint amount;

	ARGS_INIT(args);
	if (!res_arg(c, m, "target", LF_QUEST_ARG_PERSON, &args[0], line))
		return;
	sign = grp(m, "sign");
	amount = grp_int(m, "amount");
	if (g_strcmp0(sign, "-") == 0)
		amount = -amount;
	lf_quest_arg_int(&args[1], amount);
	emit(c, task, LF_QUEST_OP_CHANGE_REPUTE_WITH, 0, args, 2, line);
}

static void
build_repute_exceeds_do(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];

	ARGS_INIT(args);
	if (!res_arg(c, m, "npcSymbol", LF_QUEST_ARG_PERSON, &args[0], line) ||
	    !task_arg(c, m, "taskSymbol", &args[2], line))
		return;
	lf_quest_arg_int(&args[1], grp_int(m, "minReputation"));
	emit(c, task, LF_QUEST_OP_REPUTE_EXCEEDS_DO, 0, args, 3, line);
}

/*
 * RevealLocation: Daggerfall Unity reads only the place and "readmap";
 * Template's "in province N at N" suffix is kept as region / location
 * so the classic 0x1b record and the text agree.
 */
static void
build_reveal_location(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];
	g_autoptr(GMatchInfo) where = NULL;
	gint region;
	gint location;

	ARGS_INIT(args);
	if (!res_arg(c, m, "aPlace", LF_QUEST_ARG_PLACE, &args[0], line))
		return;
	region = -1;
	location = -1;
	if (g_regex_match(get_regex("in province (?<region>\\d+) at (?<location>\\d+)"),
	                  line, 0, &where)) {
		region = grp_int(where, "region");
		location = grp_int(where, "location");
	}
	lf_quest_arg_int(&args[1], grp_set(m, "readMap") ? 1 : 0);
	lf_quest_arg_int(&args[2], region);
	lf_quest_arg_int(&args[3], location);
	emit(c, task, LF_QUEST_OP_REVEAL_LOCATION, 0, args, 4, line);
}

/* one-foe actions: restrain, unrestrain, remove, kill */
static void
build_foe_op(
	DfuCtx      *c,
	guint        task,
	GMatchInfo  *m,
	const gchar *line,
	LfQuestOp    op,
	guint        n_args
){
	LfQuestArg args[LF_QUEST_MAX_PARAMS];

	ARGS_INIT(args);
	if (!res_arg(c, m, "aFoe", LF_QUEST_ARG_FOE, &args[0], line))
		return;
	emit(c, task, op, 0, args, n_args, line);
}

static void
build_restrain_foe(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	build_foe_op(c, task, m, line, LF_QUEST_OP_RESTRAIN_FOE, 2);
}

static void
build_unrestrain_foe(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	build_foe_op(c, task, m, line, LF_QUEST_OP_UNRESTRAIN_FOE, 1);
}

static void
build_remove_foe(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	build_foe_op(c, task, m, line, LF_QUEST_OP_REMOVE_FOE, 1);
}

static void
build_kill_foe(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	build_foe_op(c, task, m, line, LF_QUEST_OP_KILL_FOE, 1);
}

static void
build_make_permanent(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];

	ARGS_INIT(args);
	if (!res_arg(c, m, "target", LF_QUEST_ARG_ITEM, &args[0], line))
		return;
	emit(c, task, LF_QUEST_OP_MAKE_PERMANENT, 0, args, 1, line);
}

static void
build_have_item(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];

	ARGS_INIT(args);
	if (!res_arg(c, m, "targetItem", LF_QUEST_ARG_ITEM, &args[0], line) ||
	    !task_arg(c, m, "targetTask", &args[1], line))
		return;
	emit(c, task, LF_QUEST_OP_HAVE_ITEM, 0, args, 2, line);
}

static void
build_item_used_do(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];

	ARGS_INIT(args);
	if (!res_arg(c, m, "anItem", LF_QUEST_ARG_ITEM, &args[0], line) ||
	    !task_arg(c, m, "aTask", &args[1], line))
		return;
	emit(c, task, LF_QUEST_OP_ITEM_USED_DO, message_from(c, m, "textID", NULL), args, 2, line);
}

static void
build_take_item(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];

	ARGS_INIT(args);
	if (!res_arg(c, m, "anItem", LF_QUEST_ARG_ITEM, &args[0], line))
		return;
	emit(c, task, LF_QUEST_OP_TAKE_ITEM, message_from(c, m, "id", NULL), args, 1, line);
}

/* TeleportPc: "teleport pc to P" (marker -1) or "transfer pc inside P marker N" */
static void
build_teleport_pc(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];
	gboolean transfer;

	ARGS_INIT(args);
	if (!res_arg(c, m, "aPlace", LF_QUEST_ARG_PLACE, &args[0], line))
		return;
	transfer = grp_set(m, "marker");
	lf_quest_arg_int(&args[1], transfer ? grp_int(m, "marker") : -1);
	lf_quest_arg_int(&args[2], transfer ? 1 : 0);
	emit(c, task, LF_QUEST_OP_TELEPORT_PC, 0, args, 3, line);
}

/* DialogLink / AddDialog: any of location, person, item */
static void
build_dialog(
	DfuCtx      *c,
	guint        task,
	GMatchInfo  *m,
	const gchar *line,
	const gchar *place_group,
	LfQuestOp    op
){
	LfQuestArg args[LF_QUEST_MAX_PARAMS];

	ARGS_INIT(args);
	if (!res_arg(c, m, place_group, LF_QUEST_ARG_PLACE, &args[0], line) ||
	    !res_arg(c, m, "anNPC", LF_QUEST_ARG_PERSON, &args[1], line) ||
	    !res_arg(c, m, "anItem", LF_QUEST_ARG_ITEM, &args[2], line))
		return;
	emit(c, task, op, 0, args, 3, line);
}

static void
build_dialog_link(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	build_dialog(c, task, m, line, "aSite", LF_QUEST_OP_DIALOG_LINK);
}

static void
build_add_dialog(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	build_dialog(c, task, m, line, "aPlace", LF_QUEST_OP_ADD_DIALOG);
}

static void
build_rumor_mill(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	emit(c, task, LF_QUEST_OP_RUMOR_MILL, message_from(c, m, "id", NULL), NULL, 0, line);
}

/* a disease name through Quests-Diseases, -1 when unknown */
static gint
disease_id(
	DfuCtx      *c,
	const gchar *name,
	const gchar *line
){
	gint id;

	if (lf_quest_dfu_tables_lookup(c->tables, LF_QUEST_DFU_TABLE_DISEASES, name, "id", &id))
		return id;
	warn(c, "'%s': no disease %s in Quests-Diseases", line, name);
	return -1;
}

static void
build_make_pc_diseased(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];
	g_autofree gchar *name = NULL;

	ARGS_INIT(args);
	name = grp(m, "aDisease");
	lf_quest_arg_int(&args[0], disease_id(c, name, line));
	lf_quest_arg_string(&args[1], name);
	emit(c, task, LF_QUEST_OP_MAKE_PC_DISEASED, 0, args, 2, line);
}

/* CurePcDisease: kind 0 a disease, 1 vampirism, 2 lycanthropy */
static void
build_cure_pc_disease(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];
	g_autofree gchar *whole = NULL;
	g_autofree gchar *name = NULL;

	ARGS_INIT(args);
	whole = g_match_info_fetch(m, 0);
	if (g_ascii_strcasecmp(whole, "cure vampirism") == 0) {
		lf_quest_arg_int(&args[0], 1);
		lf_quest_arg_int(&args[1], -1);
	} else if (g_ascii_strcasecmp(whole, "cure lycanthropy") == 0) {
		lf_quest_arg_int(&args[0], 2);
		lf_quest_arg_int(&args[1], -1);
	} else {
		name = grp(m, "aDisease");
		lf_quest_arg_int(&args[0], 0);
		lf_quest_arg_int(&args[1], disease_id(c, name, line));
		lf_quest_arg_string(&args[2], name);
	}
	emit(c, task, LF_QUEST_OP_CURE_PC_DISEASE, 0, args, 3, line);
}

/* a spell name through Quests-Spells, -1 when unknown */
static gint
spell_id(
	DfuCtx      *c,
	const gchar *name
){
	gint id;

	if (lf_quest_dfu_tables_lookup(c->tables, LF_QUEST_DFU_TABLE_SPELLS, name, "id", &id))
		return id;
	return -1;
}

static void
build_cast_spell_do(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];
	g_autofree gchar *name = NULL;

	ARGS_INIT(args);
	name = grp(m, "aSpell");
	if (!task_arg(c, m, "aTask", &args[1], line))
		return;
	lf_quest_arg_int(&args[0], spell_id(c, name));
	lf_quest_arg_string(&args[2], name);
	emit(c, task, LF_QUEST_OP_CAST_SPELL_DO, 0, args, 3, line);
}

static void
build_cast_effect_do(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];
	g_autofree gchar *key = NULL;

	ARGS_INIT(args);
	key = grp(m, "effectKey");
	lf_quest_arg_string(&args[0], key);
	if (!task_arg(c, m, "aTask", &args[1], line))
		return;
	emit(c, task, LF_QUEST_OP_CAST_EFFECT_DO, 0, args, 2, line);
}

/* CastSpellOnFoe: a Quests-Spells name, or "NAME custom spell" (custom = 1) */
static void
build_cast_spell_on_foe(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];
	g_autofree gchar *name = NULL;
	gboolean custom;

	ARGS_INIT(args);
	if (!res_arg(c, m, "aFoe", LF_QUEST_ARG_FOE, &args[0], line))
		return;
	custom = grp_set(m, "aCustomSpell");
	name = custom ? grp(m, "aCustomSpell") : grp(m, "aSpell");
	lf_quest_arg_int(&args[1], custom ? -1 : spell_id(c, name));
	lf_quest_arg_string(&args[2], name);
	lf_quest_arg_int(&args[3], custom ? 1 : 0);
	emit(c, task, LF_QUEST_OP_CAST_SPELL_ON_FOE, 0, args, 4, line);
}

static void
build_legal_repute(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];
	g_autofree gchar *amount = NULL;

	ARGS_INIT(args);
	amount = grp(m, "amount");
	lf_quest_arg_int(&args[0], amount != NULL ? g_ascii_strtoll(amount, NULL, 10) : 0);
	emit(c, task, LF_QUEST_OP_LEGAL_REPUTE, 0, args, 1, line);
}

/* WorldUpdate: kept as text; the world implementation applies it */
static void
build_world_update(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];
	g_autofree gchar *whole = NULL;

	ARGS_INIT(args);
	whole = g_match_info_fetch(m, 0);
	lf_quest_arg_string(&args[0], whole);
	emit(c, task, LF_QUEST_OP_WORLD_UPDATE, 0, args, 1, line);
}

static void
build_enemies(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];
	g_autofree gchar *action = NULL;

	ARGS_INIT(args);
	action = grp(m, "action");
	lf_quest_arg_int(&args[0], g_strcmp0(action, "clear") == 0 ? 1 : 0);
	emit(c, task, LF_QUEST_OP_ENEMIES, 0, args, 1, line);
}

static void
build_clicked_foe(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];

	ARGS_INIT(args);
	if (!res_arg(c, m, "aFoe", LF_QUEST_ARG_FOE, &args[0], line))
		return;
	if (grp_set(m, "goldAmount")) {
		lf_quest_arg_int(&args[1], grp_int(m, "goldAmount"));
		if (!task_arg(c, m, "taskName", &args[2], line))
			return;
	}
	emit(c, task, LF_QUEST_OP_CLICKED_FOE, message_from(c, m, "id", "idName"), args, 3, line);
}

static void
build_pay_money(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];
	g_autofree gchar *type = NULL;

	ARGS_INIT(args);
	type = grp(m, "type");
	lf_quest_arg_int(&args[0], grp_int(m, "amount"));
	lf_quest_arg_int(&args[1], g_strcmp0(type, "gold") == 0 ? 1 : 0);
	if (!task_arg(c, m, "paidTaskName", &args[2], line) ||
	    !task_arg(c, m, "notTaskName", &args[3], line))
		return;
	emit(c, task, LF_QUEST_OP_PAY_MONEY, 0, args, 4, line);
}

static void
build_journal_note(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	emit(c, task, LF_QUEST_OP_JOURNAL_NOTE, message_from(c, m, "id", NULL), NULL, 0, line);
}

static void
build_change_foe_infighting(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];
	g_autofree gchar *value = NULL;

	ARGS_INIT(args);
	if (!res_arg(c, m, "anNPC", LF_QUEST_ARG_FOE, &args[0], line))
		return;
	value = grp(m, "isAttackableByAI");
	lf_quest_arg_int(&args[1], g_ascii_strcasecmp(value != NULL ? value : "", "true") == 0 ? 1 : 0);
	emit(c, task, LF_QUEST_OP_CHANGE_FOE_INFIGHTING, 0, args, 2, line);
}

/* ChangeFoeTeam: a number, or a MobileTeams name kept as text (team -1) */
static void
build_change_foe_team(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];
	g_autofree gchar *name = NULL;

	ARGS_INIT(args);
	if (!res_arg(c, m, "anNPC", LF_QUEST_ARG_FOE, &args[0], line))
		return;
	name = grp(m, "teamName");
	if (grp_set(m, "teamNumber"))
		lf_quest_arg_int(&args[1], grp_int(m, "teamNumber"));
	else
		lf_quest_arg_int(&args[1], -1);
	if (name != NULL && name[0] != '\0')
		lf_quest_arg_string(&args[2], name);
	emit(c, task, LF_QUEST_OP_CHANGE_FOE_TEAM, 0, args, 3, line);
}

static void
build_string_op(
	DfuCtx      *c,
	guint        task,
	GMatchInfo  *m,
	const gchar *line,
	const gchar *group,
	LfQuestOp    op
){
	LfQuestArg args[LF_QUEST_MAX_PARAMS];
	g_autofree gchar *text = NULL;

	ARGS_INIT(args);
	text = grp(m, group);
	lf_quest_arg_string(&args[0], text != NULL ? text : "");
	emit(c, task, op, 0, args, 1, line);
}

static void
build_play_song(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	build_string_op(c, task, m, line, "song", LF_QUEST_OP_PLAY_SONG);
}

static void
build_set_player_crime(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	build_string_op(c, task, m, line, "crime", LF_QUEST_OP_SET_PLAYER_CRIME);
}

static void
build_spawn_city_guards(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];

	(void)m;
	ARGS_INIT(args);
	lf_quest_arg_int(&args[0], strstr(line, "immediate") != NULL ? 1 : 0);
	emit(c, task, LF_QUEST_OP_SPAWN_CITY_GUARDS, 0, args, 1, line);
}

static void
build_train_pc(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];
	g_autofree gchar *name = NULL;

	ARGS_INIT(args);
	name = grp(m, "skillName");
	lf_quest_arg_int(&args[0], enum_by_loose_name(LF_TYPE_SKILL, name));
	lf_quest_arg_string(&args[1], name);
	emit(c, task, LF_QUEST_OP_TRAIN_PC, 0, args, 2, line);
}

/* PromptMulti: two to four (button, task) options */
static void
build_prompt_multi(DfuCtx *c, guint task, GMatchInfo *m, const gchar *line)
{
	LfQuestArg args[LF_QUEST_MAX_PARAMS];
	guint i;

	ARGS_INIT(args);
	for (i = 0; i < 4; i++) {
		g_autofree gchar *button = NULL;
		g_autofree gchar *task_group = NULL;

		button = g_strdup_printf("opt%u", i + 1);
		task_group = g_strdup_printf("opt%uTaskName", i + 1);
		if (!grp_set(m, task_group))
			continue;
		lf_quest_arg_int(&args[i * 2], grp_int(m, button));
		if (!task_arg(c, m, task_group, &args[i * 2 + 1], line))
			return;
	}
	emit(c, task, LF_QUEST_OP_PROMPT_MULTI, message_from(c, m, "id", NULL), args, 8, line);
}

/*
 * The templates in QuestMachine.RegisterActionTemplates order: the
 * first pattern that matches a line wins, so the order is part of the
 * language ("when pc enters" before "when", "clicked npc" before "say").
 */
static const ActionTemplate action_templates[] = {
	{ "when pc (?<enters>enters) (?<exteriorType>\\w+)|when pc (?<exits>exits) (?<exteriorType>\\w+)",
	  build_when_pc_enters_exits },
	{ "when (?<individualNPCName>[a-zA-Z0-9_.-]+) is available", build_when_npc_is_available },
	{ "when repute with (?<individualNPCName>[a-zA-Z0-9_.-]+) is at least (?<minRepValue>\\d+)",
	  build_when_repute_with },
	{ "when skill (?<skillName>\\w+) is at least (?<minSkillValue>\\d+)", build_when_skill_level },
	{ "when attribute (?<attributeName>\\w+) is at least (?<minAttributeValue>\\d+)",
	  build_when_attribute_level },
	{ "when not (?<taskName>[a-zA-Z0-9_.]+)|when (?<taskName>[a-zA-Z0-9_.]+)", build_when_task },
	{ "clicked (?<anNPC>[a-zA-Z0-9_.-]+) and at least (?<goldAmount>\\d+) gold otherwise do (?<taskName>[a-zA-Z0-9_.]+)|"
	  "clicked npc (?<anNPC>[a-zA-Z0-9_.-]+) say (?<id>\\d+)|"
	  "clicked npc (?<anNPC>[a-zA-Z0-9_.-]+) say (?<idName>\\w+)|"
	  "clicked npc (?<anNPC>[a-zA-Z0-9_.-]+)", build_clicked_npc },
	{ "clicked item (?<anItem>[a-zA-Z0-9_.-]+) say (?<id>\\d+)|"
	  "clicked item (?<anItem>[a-zA-Z0-9_.-]+) say (?<idName>\\w+)|"
	  "clicked item (?<anItem>[a-zA-Z0-9_.-]+)", build_clicked_item },
	{ "level (?<minLevelValue>\\d+) completed", build_level_completed },
	{ "injured (?<aFoe>[a-zA-Z0-9_.-]+) saying (?<textID>\\d+)|injured (?<aFoe>[a-zA-Z0-9_.-]+)",
	  build_injured_foe },
	{ "killed (?<kills>\\d+) (?<aFoe>[a-zA-Z0-9_.-]+) (saying (?<sayingID>\\d+))|"
	  "killed (?<kills>\\d+) (?<aFoe>[a-zA-Z0-9_.-]+)|killed (?<aFoe>[a-zA-Z0-9_.-]+)",
	  build_killed_foe },
	{ "toting (?<anItem>[a-zA-Z0-9_.]+) and (?<anNPC>[a-zA-Z0-9_.-]+) clicked saying (?<id>\\d+)|"
	  "toting (?<anItem>[a-zA-Z0-9_.]+) and (?<anNPC>[a-zA-Z0-9_.-]+) clicked saying (?<idName>\\w+)|"
	  "toting (?<anItem>[a-zA-Z0-9_.]+) and (?<anNPC>[a-zA-Z0-9_.-]+) clicked", build_toting },
	{ "daily from (?<hours1>\\d+):(?<minutes1>\\d+) to (?<hours2>\\d+):(?<minutes2>\\d+)",
	  build_daily_from },
	{ "dropped (?<anItem>[a-zA-Z0-9_.-]+) at (?<aPlace>[a-zA-Z0-9_.-]+) saying (?<id>\\d+)|"
	  "dropped (?<anItem>[a-zA-Z0-9_.-]+) at (?<aPlace>[a-zA-Z0-9_.-]+)", build_dropped_item_at_place },
	{ "season (?<season>fall|summer|spring|winter)", build_season },
	{ "weather (?<weather>sunny|cloudy|overcast|fog|rain|thunder|snow)", build_weather },
	{ "climate (?<climate>desert|desert2|mountain|mountainwoods|rainforest|ocean|swamp|subtropical|woodlands|hauntedwoodlands)"
	  "|climate (?<base>base) (?<climatebase>desert|mountain|temperate|swamp)", build_climate },
	{ "end quest saying (?<id>\\d+)|end quest", build_end_quest },
	{ "prompt (?<id>\\d+) yes (?<yesTaskName>[a-zA-Z0-9_.]+) no (?<noTaskName>[a-zA-Z0-9_.]+)|"
	  "prompt (?<idName>\\w+) yes (?<yesTaskName>[a-zA-Z0-9_.]+) no (?<noTaskName>[a-zA-Z0-9_.]+)",
	  build_prompt },
	{ "say (?<id>\\d+)|say (?<idName>\\w+)", build_say },
	{ "play sound (?<sound>\\w+) every (?<n1>\\d+) minutes (?<count>\\d+) times|"
	  "play sound (?<sound>\\w+) (?<n1>\\d+) (?<n2>\\d+)", build_play_sound },
	{ "start task (?<taskName>[a-zA-Z0-9_.]+)|setvar (?<taskName>[a-zA-Z0-9_.]+)", build_start_task },
	{ "clear [a-zA-Z0-9_.]+", build_clear_task },
	{ "log (?<id>\\d+)( step)? (?<step>\\d+)", build_log_message },
	{ "pick one of [a-zA-Z0-9_.]+", build_pick_one_of },
	{ "remove log step (?<step>\\d+)", build_remove_log_message },
	{ "play video (?<vidNum>\\d+)", build_play_video },
	{ "pc at (?<aPlace>\\w+) set (?<aTask>[a-zA-Z0-9_.]+) saying (?<id>\\d+)|"
	  "pc at (?<aPlace>\\w+) set (?<aTask>[a-zA-Z0-9_.]+)|"
	  "pc at (?<aPlace>\\w+) do (?<aTask>[a-zA-Z0-9_.]+) saying (?<id>\\d+)|"
	  "pc at (?<aPlace>\\w+) do (?<aTask>[a-zA-Z0-9_.]+)|"
	  "pc at any (?<placeType>\\w+) set (?<aTask>[a-zA-Z0-9_.]+) saying (?<id>\\d+)|"
	  "pc at any (?<placeType>\\w+) set (?<aTask>[a-zA-Z0-9_.]+)|"
	  "pc at any (?<placeType>\\w+) do (?<aTask>[a-zA-Z0-9_.]+) saying (?<id>\\d+)|"
	  "pc at any (?<placeType>\\w+) do (?<aTask>[a-zA-Z0-9_.]+)", build_pc_at },
	{ "create npc at (?<aPlace>\\w+)", build_create_npc_at },
	{ "create npc (?<anNPC>[a-zA-Z0-9_.-]+)", build_create_npc },
	{ "place npc (?<anNPC>[a-zA-Z0-9_.-]+) at (?<aPlace>\\w+) marker (?<marker>\\d+)|"
	  "place npc (?<anNPC>[a-zA-Z0-9_.-]+) at (?<aPlace>\\w+)", build_place_npc },
	{ "place item (?<anItem>[a-zA-Z0-9_.-]+) at (?<aPlace>[a-zA-Z0-9_.-]+) marker (?<marker>\\d+)|"
	  "place item (?<anItem>[a-zA-Z0-9_.-]+) at (?<aPlace>[a-zA-Z0-9_.-]+) questmarker (?<questmarker>\\d+)|"
	  "place item (?<anItem>[a-zA-Z0-9_.-]+) at (?<aPlace>[a-zA-Z0-9_.-]+) (?<anymarker>anymarker)|"
	  "place item (?<anItem>[a-zA-Z0-9_.-]+) at (?<aPlace>[a-zA-Z0-9_.-]+)", build_place_item },
	{ "give pc (?<nothing>nothing)|give pc (?<anItem>[a-zA-Z0-9_.]+) notify (?<id>\\d+)|"
	  "give pc (?<anItem>[a-zA-Z0-9_.]+) (?<silently>silently)|give pc (?<anItem>[a-zA-Z0-9_.]+)",
	  build_give_pc },
	{ "give item (?<anItem>[a-zA-Z0-9_.]+) to (?<aResource>[a-zA-Z0-9_.]+)", build_give_item },
	{ "(?<start>start) timer (?<symbol>[a-zA-Z0-9_.-]+)|stop timer (?<symbol>[a-zA-Z0-9_.-]+)",
	  build_start_stop_timer },
	{ "create foe (?<symbol>[a-zA-Z0-9_.-]+) every (?<minutes>\\d+) minutes (?<infinite>indefinitely) with (?<percent>\\d+)% success|"
	  "create foe (?<symbol>[a-zA-Z0-9_.-]+) every (?<minutes>\\d+) minutes (?<count>\\d+) times with (?<percent>\\d+)% success|"
	  "(?<send>send) (?<symbol>[a-zA-Z0-9_.-]+) every (?<minutes>\\d+) minutes (?<count>\\d+) times with (?<percent>\\d+)% success|"
	  "(?<send>send) (?<symbol>[a-zA-Z0-9_.-]+) every (?<minutes>\\d+) minutes with (?<percent>\\d+)% success",
	  build_create_foe },
	{ "place foe (?<aFoe>[a-zA-Z0-9_.-]+) at (?<aPlace>[a-zA-Z0-9_.-]+) marker (?<marker>\\d+)|"
	  "place foe (?<aFoe>[a-zA-Z0-9_.-]+) at (?<aPlace>[a-zA-Z0-9_.-]+)", build_place_foe },
	{ "hide npc (?<anNPC>[a-zA-Z0-9_.-]+)|hide (?<anNPC>[a-zA-Z0-9_.-]+)", build_hide_npc },
	{ "restore npc (?<anNPC>[a-zA-Z0-9_.-]+)|restore (?<anNPC>[a-zA-Z0-9_.-]+)", build_restore_npc },
	{ "add (?<anNPC>[a-zA-Z0-9_.-]+) face saying (?<sayingID>\\d+)|add (?<anNPC>[a-zA-Z0-9_.-]+) face|"
	  "add foe (?<aFoe>[a-zA-Z0-9_.-]+) face saying (?<sayingID>\\d+)|add foe (?<aFoe>[a-zA-Z0-9_.-]+) face",
	  build_add_face },
	{ "drop (?<anNPC>[a-zA-Z0-9_.-]+) face|drop foe (?<aFoe>[a-zA-Z0-9_.-]+) face", build_drop_face },
	{ "get item (?<anItem>[a-zA-Z0-9_.]+) saying (?<id>\\d+)|get item (?<anItem>[a-zA-Z0-9_.]+)",
	  build_get_item },
	{ "start quest (?<questIndex1>\\d+) (?<questIndex2>\\d+)|start quest (?<questName>\\w+)",
	  build_start_quest },
	{ "run quest (?<questName>\\w+) then (?<successTask>[a-zA-Z0-9_.]+) or (?<failureTask>[a-zA-Z0-9_.]+)",
	  build_run_quest },
	{ "unset [a-zA-Z0-9_.]+", build_unset_task },
	{ "change repute with (?<target>[a-zA-Z0-9_.-]+) by (?<sign>[+-])(?<amount>\\d+)",
	  build_change_repute_with },
	{ "repute with (?<npcSymbol>[a-zA-Z0-9_.-]+) exceeds (?<minReputation>\\d+) do (?<taskSymbol>[a-zA-Z0-9_.]+)",
	  build_repute_exceeds_do },
	{ "reveal (?<aPlace>\\w+) (?<readMap>readmap)|reveal (?<aPlace>\\w+)", build_reveal_location },
	{ "restrain foe (?<aFoe>[a-zA-Z0-9_.-]+)", build_restrain_foe },
	{ "make (?<target>[a-zA-Z0-9_.-]+) permanent", build_make_permanent },
	{ "have (?<targetItem>[a-zA-Z0-9_.-]+) set (?<targetTask>[a-zA-Z0-9_.-]+)", build_have_item },
	{ "add (?<target>[a-zA-Z0-9_.-]+) as questor", build_add_as_questor },
	{ "drop (?<target>[a-zA-Z0-9_.-]+) as questor", build_drop_as_questor },
	{ "(?<anItem>[a-zA-Z0-9_.-]+) used do (?<aTask>[a-zA-Z0-9_.-]+)|"
	  "(?<anItem>[a-zA-Z0-9_.-]+) used saying (?<textID>\\d+) do (?<aTask>[a-zA-Z0-9_.-]+)",
	  build_item_used_do },
	{ "take (?<anItem>[a-zA-Z0-9_.]+) from pc saying (?<id>\\d+)|take (?<anItem>[a-zA-Z0-9_.]+) from pc",
	  build_take_item },
	{ "teleport pc to (?<aPlace>[a-zA-Z0-9_.-]+)|"
	  "transfer pc inside (?<aPlace>[a-zA-Z0-9_.-]+) marker (?<marker>\\d+)", build_teleport_pc },
	{ "dialog link for location (?<aSite>\\w+) person (?<anNPC>\\w+) item (?<anItem>\\w+)|"
	  "dialog link for location (?<aSite>\\w+) person (?<anNPC>\\w+)|"
	  "dialog link for location (?<aSite>\\w+) item (?<anItem>\\w+)|"
	  "dialog link for location (?<aSite>\\w+)|"
	  "dialog link for person (?<anNPC>\\w+) item (?<anItem>\\w+)|"
	  "dialog link for person (?<anNPC>\\w+)|"
	  "dialog link for item (?<anItem>\\w+)", build_dialog_link },
	{ "add dialog for location (?<aPlace>\\w+) person (?<anNPC>\\w+) item (?<anItem>\\w+)|"
	  "add dialog for person (?<anNPC>\\w+) item (?<anItem>\\w+)|"
	  "add dialog for location (?<aPlace>\\w+) person (?<anNPC>\\w+)|"
	  "add dialog for location (?<aPlace>\\w+) item (?<anItem>\\w+)|"
	  "add dialog for location (?<aPlace>\\w+)|"
	  "add dialog for person (?<anNPC>\\w+)|"
	  "add dialog for item (?<anItem>\\w+)", build_add_dialog },
	{ "rumor mill (?<id>\\d+)", build_rumor_mill },
	{ "make pc ill with (?<aDisease>[a-zA-Z0-9_.']+)", build_make_pc_diseased },
	{ "cure vampirism|cure lycanthropy|cure (?<aDisease>[a-zA-Z0-9_.']+)", build_cure_pc_disease },
	{ "cast (?<aSpell>[a-zA-Z0-9'_.-]+) spell do (?<aTask>[a-zA-Z0-9_.-]+)", build_cast_spell_do },
	{ "cast (?<effectKey>[a-zA-Z0-9_.-]+) effect do (?<aTask>[a-zA-Z0-9_.-]+)", build_cast_effect_do },
	{ "cast (?<aSpell>[a-zA-Z0-9'_.-]+) spell on (?<aFoe>[a-zA-Z0-9_.-]+)|"
	  "cast (?<aCustomSpell>[a-zA-Z0-9_.-]+) custom spell on (?<aFoe>[a-zA-Z0-9_.-]+)",
	  build_cast_spell_on_foe },
	{ "remove foe (?<aFoe>[a-zA-Z0-9_.-]+)", build_remove_foe },
	{ "legal repute (?<amount>[+-]?\\d+)", build_legal_repute },
	{ "mute npc (?<anNPC>[a-zA-Z0-9_.-]+)", build_mute_npc },
	{ "destroy npc (?<anNPC>[a-zA-Z0-9_.-]+)|destroy (?<anNPC>[a-zA-Z0-9_.-]+)", build_destroy_npc },
	{ "worldupdate (?<type>location) at (?<locationIndex>\\d+) in region (?<regionIndex>\\d+) variant (?<variant>[a-zA-Z0-9_.-]+)|"
	  "worldupdate (?<type>locationnew) named (?<locationName>.+) in region (?<regionIndex>\\d+) variant (?<variant>[a-zA-Z0-9_.-]+)|"
	  "worldupdate (?<type>block) (?<blockName>[a-zA-Z0-9_.-]+) at (?<locationIndex>\\d+) in region (?<regionIndex>\\d+) variant (?<variant>[a-zA-Z0-9_.-]+)|"
	  "worldupdate (?<type>blockAll) (?<blockName>[a-zA-Z0-9_.-]+) variant (?<variant>[a-zA-Z0-9_.-]+)|"
	  "worldupdate (?<type>building) (?<blockName>[a-zA-Z0-9_.-]+) (?<recordIndex>\\d+) at (?<locationIndex>\\d+) in region (?<regionIndex>\\d+) variant (?<variant>[a-zA-Z0-9_.-]+)|"
	  "worldupdate (?<type>buildingAll) (?<blockName>[a-zA-Z0-9_.-]+) (?<recordIndex>\\d+) variant (?<variant>[a-zA-Z0-9_.-]+)",
	  build_world_update },
	{ "enemies (?<action>makehostile|clear)", build_enemies },
	{ "clicked foe (?<aFoe>[a-zA-Z0-9_.-]+) and at least (?<goldAmount>\\d+) gold otherwise do (?<taskName>[a-zA-Z0-9_.]+)|"
	  "clicked foe (?<aFoe>[a-zA-Z0-9_.-]+) say (?<id>\\d+)|"
	  "clicked foe (?<aFoe>[a-zA-Z0-9_.-]+) say (?<idName>\\w+)|"
	  "clicked foe (?<aFoe>[a-zA-Z0-9_.-]+)", build_clicked_foe },
	{ "kill foe (?<aFoe>[a-zA-Z0-9_.-]+)", build_kill_foe },
	{ "pay (?<amount>\\d+) (?<type>money|gold) do (?<paidTaskName>[a-zA-Z0-9_.]+) otherwise do (?<notTaskName>[a-zA-Z0-9_.]+)",
	  build_pay_money },
	{ "journal note (?<id>\\d+)", build_journal_note },
	{ "change foe (?<anNPC>[a-zA-Z0-9_.-]+) infighting (?<isAttackableByAI>[a-zA-Z]+)",
	  build_change_foe_infighting },
	{ "change foe (?<anNPC>[a-zA-Z0-9_.-]+) team (?<teamNumber>\\d+)|"
	  "change foe (?<anNPC>[a-zA-Z0-9_.-]+) team (?<teamName>\\w+)", build_change_foe_team },
	{ "play song (?<song>[a-zA-Z0-9_-]+)", build_play_song },
	{ "setplayercrime (?<crime>[a-zA-Z_]+)", build_set_player_crime },
	{ "spawncityguards (immediate)?", build_spawn_city_guards },
	{ "unrestrain foe (?<aFoe>[a-zA-Z0-9_.-]+)", build_unrestrain_foe },
	{ "train pc (?<skillName>\\w+)", build_train_pc },
	{ "promptmulti (?<id>\\d+) (?<opt1>[0-9]+)(:[a-zA-Z0-9]+)? (?<opt1TaskName>[a-zA-Z0-9_.]+) (?<opt2>[0-9]+)(:[a-zA-Z0-9]+)? (?<opt2TaskName>[a-zA-Z0-9_.]+) (?<opt3>[0-9]+)(:[a-zA-Z0-9]+)? (?<opt3TaskName>[a-zA-Z0-9_.]+) (?<opt4>[0-9]+)(:[a-zA-Z0-9]+)? (?<opt4TaskName>[a-zA-Z0-9_.]+)|"
	  "promptmulti (?<id>\\d+) (?<opt1>[0-9]+)(:[a-zA-Z0-9]+)? (?<opt1TaskName>[a-zA-Z0-9_.]+) (?<opt2>[0-9]+)(:[a-zA-Z0-9]+)? (?<opt2TaskName>[a-zA-Z0-9_.]+) (?<opt3>[0-9]+)(:[a-zA-Z0-9]+)? (?<opt3TaskName>[a-zA-Z0-9_.]+)|"
	  "promptmulti (?<id>\\d+) (?<opt1>[0-9]+)(:[a-zA-Z0-9]+)? (?<opt1TaskName>[a-zA-Z0-9_.]+) (?<opt2>[0-9]+)(:[a-zA-Z0-9]+)? (?<opt2TaskName>[a-zA-Z0-9_.]+)",
	  build_prompt_multi }
};

/* Task.ReadTaskLines: the first matching template builds the action */
static void
parse_action_line(
	DfuCtx      *c,
	guint        task,
	const gchar *line
){
	guint i;

	for (i = 0; i < G_N_ELEMENTS(action_templates); i++) {
		g_autoptr(GMatchInfo) match = NULL;

		if (g_regex_match(get_regex(action_templates[i].pattern), line, 0, &match)) {
			action_templates[i].build(c, task, match, line);
			return;
		}
	}
	warn(c, "action not found, ignored: '%s'", line);
}

/* --- resources --- */

/* QuestResource.ParseMessageTags: anyInfo / used / rumors, number or name */
static void
parse_message_tags(
	DfuCtx          *c,
	const gchar     *line,
	LfQuestResource *r
){
	static const gchar *pattern =
		"anyInfo (?<info>\\d+)|used (?<used>\\d+)|rumors (?<rumors>\\d+)|"
		"anyInfo (?<infoName>\\w+)|used (?<usedName>\\w+)|rumors (?<rumorsName>\\w+)";
	g_autoptr(GMatchInfo) m = NULL;

	g_regex_match(get_regex(pattern), line, 0, &m);
	while (g_match_info_matches(m)) {
		g_autofree gchar *info_name = NULL;
		g_autofree gchar *used_name = NULL;
		g_autofree gchar *rumors_name = NULL;

		if (grp_set(m, "info"))
			r->info_message = (guint)grp_int(m, "info");
		if (grp_set(m, "used"))
			r->used_message = (guint)grp_int(m, "used");
		if (grp_set(m, "rumors"))
			r->rumors_message = (guint)grp_int(m, "rumors");
		info_name = grp(m, "infoName");
		used_name = grp(m, "usedName");
		rumors_name = grp(m, "rumorsName");
		if (r->info_message == 0 && info_name != NULL && info_name[0] != '\0')
			r->info_message = (guint)static_message_id(c, info_name);
		if (r->used_message == 0 && used_name != NULL && used_name[0] != '\0')
			r->used_message = (guint)static_message_id(c, used_name);
		if (r->rumors_message == 0 && rumors_name != NULL && rumors_name[0] != '\0')
			r->rumors_message = (guint)static_message_id(c, rumors_name);
		g_match_info_next(m, NULL);
	}
}

/* Clock.MatchTimeValue: "d.hh:mm", "hh:mm" or "mm" to seconds */
static gint
time_value(const gchar *text)
{
	g_autoptr(GMatchInfo) m = NULL;

	if (!g_regex_match(get_regex("(?<days>\\d+).(?<hours>\\d+):(?<minutes>\\d+)|"
	                             "(?<hours>\\d+):(?<minutes>\\d+)|(?<minutes>\\d+)"),
	                   text, 0, &m))
		return 0;
	return grp_int(m, "days") * 86400 + grp_int(m, "hours") * 3600 + grp_int(m, "minutes") * 60;
}

/*
 * Clock.SetResource: up to two time values, "flag N" and "range A B".
 * Template prints the flag word's high byte as range A and the timer
 * type as range B, so the IR stores flags = flag | A << 8, type = B,
 * the classic layout.  The duration rules (random, fixed, travel time)
 * are applied when the quest starts, not here.
 */
static gboolean
parse_clock(
	DfuCtx       *c,
	const gchar  *line,
	GError      **error
){
	static const gchar *options_pattern =
		"(?<ddhhmm>)\\d+.\\d+:\\d+|(?<hhmm>)\\d+:\\d+|(?<mm>)\\d+|flag (?<flag>\\d+)|"
		"range (?<minRange>\\d+) (?<maxRange>\\d+)";
	g_autoptr(GMatchInfo) decl = NULL;
	g_autoptr(GMatchInfo) options = NULL;
	g_autofree gchar *symbol = NULL;
	LfQuestResource r;
	gint start;
	gint end;
	gint values[2];
	guint n_values;
	gint flag;
	gint range_min;
	gint range_max;

	if (!g_regex_match(get_regex("(Clock|clock) (?<symbol>[a-zA-Z0-9_.-]+)"), line, 0, &decl)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "bad clock declaration '%s'", line);
		return FALSE;
	}
	symbol = grp(decl, "symbol");
	g_match_info_fetch_pos(decl, 0, &start, &end);

	n_values = 0;
	values[0] = values[1] = 0;
	flag = range_min = range_max = 0;
	g_regex_match(get_regex(options_pattern), line + end, 0, &options);
	while (g_match_info_matches(options)) {
		gint s;
		gint e;

		/* the empty marker groups tell a time value from the others */
		if ((g_match_info_fetch_named_pos(options, "ddhhmm", &s, &e) && s >= 0) ||
		    (g_match_info_fetch_named_pos(options, "hhmm", &s, &e) && s >= 0) ||
		    (g_match_info_fetch_named_pos(options, "mm", &s, &e) && s >= 0)) {
			g_autofree gchar *whole = NULL;

			whole = g_match_info_fetch(options, 0);
			if (n_values >= 2) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "clock '%s' gives more than two time values", line);
				return FALSE;
			}
			values[n_values++] = time_value(whole);
		}
		if (grp_set(options, "flag"))
			flag = grp_int(options, "flag");
		if (grp_set(options, "minRange"))
			range_min = grp_int(options, "minRange");
		if (grp_set(options, "maxRange"))
			range_max = grp_int(options, "maxRange");
		g_match_info_next(options, NULL);
	}

	lf_quest_resource_init(&r, LF_QUEST_RESOURCE_CLOCK, symbol);
	r.clock_flags = ((guint)flag & 0xffu) | (((guint)range_min & 0xffu) << 8);
	r.clock_type = (guint)range_max;
	r.clock_n_values = n_values;
	r.clock_min_seconds = values[0];
	r.clock_max_seconds = values[1];
	parse_message_tags(c, line, &r);
	return lf_quest_add_resource(c->quest, &r, error) >= 0;
}

/*
 * Item.SetResource: "item class C subclass S", "item class C template
 * T", "artifact NAME", "NAME key K", "NAME"; "gold" with an optional
 * "range LOW to HIGH".  Names go through Quests-Items (p1 group, p2
 * index); an unknown name is an error, as in Daggerfall Unity.
 */
static gboolean
parse_item(
	DfuCtx       *c,
	const gchar  *line,
	GError      **error
){
	static const gchar *decl_pattern =
		"(Item|item) (?<symbol>[a-zA-Z0-9_.-]+) item class (?<itemClass>\\d+) subclass (?<itemSubClass>\\d+)|"
		"(Item|item) (?<symbol>[a-zA-Z0-9_.-]+) item class (?<itemClass>\\d+) template (?<itemTemplate>\\d+)|"
		"(Item|item) (?<symbol>[a-zA-Z0-9_.-]+) (?<artifact>artifact) (?<itemName>[a-zA-Z0-9_.-]+)|"
		"(Item|item) (?<symbol>[a-zA-Z0-9_.-]+) (?<itemName>[a-zA-Z0-9_.-]+) key (?<itemKey>\\d+)|"
		"(Item|item) (?<symbol>[a-zA-Z0-9_.-]+) (?<itemName>[a-zA-Z0-9_.-]+)";
	g_autoptr(GMatchInfo) decl = NULL;
	g_autoptr(GMatchInfo) options = NULL;
	g_autofree gchar *symbol = NULL;
	g_autofree gchar *name = NULL;
	LfQuestResource r;
	gint start;
	gint end;

	if (!g_regex_match(get_regex(decl_pattern), line, 0, &decl)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "bad item declaration '%s'", line);
		return FALSE;
	}
	symbol = grp(decl, "symbol");
	name = grp(decl, "itemName");
	g_match_info_fetch_pos(decl, 0, &start, &end);

	lf_quest_resource_init(&r, LF_QUEST_RESOURCE_ITEM, symbol);
	r.item_artifact = grp_set(decl, "artifact");
	if (grp_set(decl, "itemKey"))
		r.item_key = grp_int(decl, "itemKey");
	if (g_strcmp0(name, "gold") == 0) {
		r.item_kind = LF_QUEST_ITEM_GOLD;
		r.item_name = name;
		if (g_regex_match(get_regex("range (?<rangeLow>\\d+) to (?<rangeHigh>\\d+)"),
		                  line + end, 0, &options)) {
			r.gold_min = grp_int(options, "rangeLow");
			r.gold_max = grp_int(options, "rangeHigh");
		}
	} else if (grp_set(decl, "itemClass")) {
		r.item_group = grp_int(decl, "itemClass");
		if (grp_set(decl, "itemSubClass"))
			r.item_subgroup = grp_int(decl, "itemSubClass");
		if (grp_set(decl, "itemTemplate"))
			r.item_template = grp_int(decl, "itemTemplate");
	} else if (name != NULL && name[0] != '\0') {
		if (!lf_quest_dfu_tables_lookup(c->tables, LF_QUEST_DFU_TABLE_ITEMS, name, "p1", &r.item_group) ||
		    !lf_quest_dfu_tables_lookup(c->tables, LF_QUEST_DFU_TABLE_ITEMS, name, "p2", &r.item_subgroup)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "could not find item name %s in the items table ('%s')", name, line);
			return FALSE;
		}
		r.item_name = name;
	} else {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "could not create an item from '%s'", line);
		return FALSE;
	}
	parse_message_tags(c, line, &r);
	return lf_quest_add_resource(c->quest, &r, error) >= 0;
}

/* Foe.SetResource: "foe F is [N] NAME", NAME through Quests-Foes, count 1-8 */
static gboolean
parse_foe(
	DfuCtx       *c,
	const gchar  *line,
	GError      **error
){
	g_autoptr(GMatchInfo) decl = NULL;
	g_autofree gchar *symbol = NULL;
	g_autofree gchar *name = NULL;
	LfQuestResource r;
	gint type;

	if (!g_regex_match(get_regex("(Foe|foe) (?<symbol>[a-zA-Z0-9_.-]+) is (?<count>\\d+) (?<aFoe>\\w+)|"
	                             "(Foe|foe) (?<symbol>[a-zA-Z0-9_.-]+) is (?<aFoe>\\w+)"),
	                   line, 0, &decl)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "bad foe declaration '%s'", line);
		return FALSE;
	}
	symbol = grp(decl, "symbol");
	name = grp(decl, "aFoe");
	if (!lf_quest_dfu_tables_lookup(c->tables, LF_QUEST_DFU_TABLE_FOES, name, "id", &type)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "the foes table has no entry for %s ('%s')", name, line);
		return FALSE;
	}
	lf_quest_resource_init(&r, LF_QUEST_RESOURCE_FOE, symbol);
	r.foe_type = type;
	r.foe_count = CLAMP(grp_int(decl, "count"), 1, 8);
	parse_message_tags(c, line, &r);
	return lf_quest_add_resource(c->quest, &r, error) >= 0;
}

/*
 * Person.SetResource: options anywhere on the line.  An individual
 * ("named"), a career ("group", Questor included), a faction type
 * ("factiontype") or a faction ("faction") picks the NPC, in that
 * order of precedence; each name maps through Quests-Factions to the
 * classic group code (p2) and faction value (p3).
 */
static gboolean
parse_person(
	DfuCtx       *c,
	const gchar  *line,
	GError      **error
){
	static const gchar *options_pattern =
		"named (?<individualNPCName>[a-zA-Z0-9'_.-]+)|face (?<faceIndex>\\d+)|"
		"(factionType|factiontype) (?<factionType>[a-zA-Z0-9'_.-]+)|"
		"faction (?<factionAlliance>[a-zA-Z0-9'_.-]+)|group (?<careerAlliance>[a-zA-Z0-9'_.-]+)|"
		"(?<gender>female|male)|(?<locationScope>local|remote)|(?<atHome>(atHome|athome))";
	g_autoptr(GMatchInfo) decl = NULL;
	g_autoptr(GMatchInfo) options = NULL;
	g_autofree gchar *symbol = NULL;
	g_autofree gchar *individual = NULL;
	g_autofree gchar *career = NULL;
	g_autofree gchar *faction_type = NULL;
	g_autofree gchar *faction = NULL;
	const gchar *key;
	LfQuestResource r;
	gint group;
	gint value;

	if (!g_regex_match(get_regex("(Person|person) (?<symbol>[a-zA-Z0-9'_.-]+)"), line, 0, &decl)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "bad person declaration '%s'", line);
		return FALSE;
	}
	symbol = grp(decl, "symbol");
	lf_quest_resource_init(&r, LF_QUEST_RESOURCE_PERSON, symbol);

	g_regex_match(get_regex(options_pattern), line, 0, &options);
	while (g_match_info_matches(options)) {
		g_autofree gchar *gender = NULL;
		g_autofree gchar *scope = NULL;

		if (grp_set(options, "individualNPCName")) {
			g_free(individual);
			individual = grp(options, "individualNPCName");
		}
		if (grp_set(options, "faceIndex"))
			r.person_face = grp_int(options, "faceIndex");
		if (grp_set(options, "factionType")) {
			g_free(faction_type);
			faction_type = grp(options, "factionType");
		}
		if (grp_set(options, "factionAlliance")) {
			g_free(faction);
			faction = grp(options, "factionAlliance");
		}
		if (grp_set(options, "careerAlliance")) {
			g_free(career);
			career = grp(options, "careerAlliance");
		}
		gender = grp(options, "gender");
		if (g_strcmp0(gender, "male") == 0)
			r.person_gender = LF_QUEST_GENDER_MALE;
		else if (g_strcmp0(gender, "female") == 0)
			r.person_gender = LF_QUEST_GENDER_FEMALE;
		scope = grp(options, "locationScope");
		if (g_strcmp0(scope, "local") == 0)
			r.person_locality = LF_QUEST_LOCALITY_LOCAL;
		else if (g_strcmp0(scope, "remote") == 0)
			r.person_locality = LF_QUEST_LOCALITY_REMOTE;
		/* Daggerfall Unity overwrites atHome with every option match */
		r.person_at_home = grp_set(options, "atHome");
		g_match_info_next(options, NULL);
	}

	key = individual != NULL ? individual
	    : career != NULL ? career
	    : faction_type != NULL ? faction_type
	    : faction;
	if (key == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "person resource could not identify an NPC from '%s'", line);
		return FALSE;
	}
	if (lf_quest_dfu_tables_lookup(c->tables, LF_QUEST_DFU_TABLE_FACTIONS, key, "p2", &group) &&
	    lf_quest_dfu_tables_lookup(c->tables, LF_QUEST_DFU_TABLE_FACTIONS, key, "p3", &value)) {
		r.person_group = group;
		r.person_faction = value;
	} else {
		/* Daggerfall Unity logs and carries on with a default NPC */
		warn(c, "'%s': %s is not in Quests-Factions", line, key);
	}
	if (individual != NULL) {
		r.person_individual = individual;
		r.person_group = LF_QUEST_PERSON_GROUP_FACTION;
	}
	parse_message_tags(c, line, &r);
	return lf_quest_add_resource(c->quest, &r, error) >= 0;
}

/*
 * Place.SetResource: "place P local|remote|permanent SITE" or
 * "place P randompermanent A,B,C".  The site goes through Quests-Places
 * (p1, p2, p3).  A random permanent list keeps the whole list as the
 * site and the first entry's numbers; the world picks the site when
 * the quest starts.
 */
static gboolean
parse_place(
	DfuCtx       *c,
	const gchar  *line,
	GError      **error
){
	g_autoptr(GMatchInfo) decl = NULL;
	g_autofree gchar *symbol = NULL;
	g_autofree gchar *type = NULL;
	g_autofree gchar *site = NULL;
	g_autofree gchar *list = NULL;
	const gchar *lookup;
	g_auto(GStrv) names = NULL;
	LfQuestResource r;

	if (!g_regex_match(get_regex("(Place|place) (?<symbol>[a-zA-Z0-9_.-]+) (?<siteType>local|remote|permanent) (?<siteName>\\w+)|"
	                             "(Place|place) (?<symbol>[a-zA-Z0-9_.-]+) (?<siteType>randompermanent) (?<siteList>[a-zA-Z0-9_.,]+)"),
	                   line, 0, &decl)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "place '%s' has no site type (local|remote|permanent)", line);
		return FALSE;
	}
	symbol = grp(decl, "symbol");
	type = grp(decl, "siteType");
	site = grp(decl, "siteName");
	list = grp(decl, "siteList");

	lf_quest_resource_init(&r, LF_QUEST_RESOURCE_PLACE, symbol);
	if (g_ascii_strcasecmp(type, "local") == 0)
		r.place_scope = LF_QUEST_PLACE_LOCAL;
	else if (g_ascii_strcasecmp(type, "remote") == 0)
		r.place_scope = LF_QUEST_PLACE_REMOTE;
	else
		r.place_scope = LF_QUEST_PLACE_FIXED;

	lookup = site;
	if (list != NULL && list[0] != '\0') {
		names = g_strsplit(list, ",", -1);
		lookup = names[0];
		r.place_site = list;
	} else {
		r.place_site = site;
	}
	if (lookup == NULL || lookup[0] == '\0' ||
	    !lf_quest_dfu_tables_lookup(c->tables, LF_QUEST_DFU_TABLE_PLACES, lookup, "p1", &r.place_p1) ||
	    !lf_quest_dfu_tables_lookup(c->tables, LF_QUEST_DFU_TABLE_PLACES, lookup, "p2", &r.place_p2) ||
	    !lf_quest_dfu_tables_lookup(c->tables, LF_QUEST_DFU_TABLE_PLACES, lookup, "p3", &r.place_p3)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "could not find place name %s in the places table ('%s')",
		            lookup != NULL ? lookup : "", line);
		return FALSE;
	}
	if (r.place_scope == LF_QUEST_PLACE_FIXED && r.place_p1 <= 0x300) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "invalid place type in '%s'", line);
		return FALSE;
	}
	parse_message_tags(c, line, &r);
	return lf_quest_add_resource(c->quest, &r, error) >= 0;
}

/* --- structure --- */

/* the first white-space separated word of @line */
static gchar *
first_word(const gchar *line)
{
	g_auto(GStrv) words = NULL;
	g_autofree gchar *trimmed = NULL;

	trimmed = g_strstrip(g_strdup(line));
	words = g_regex_split_simple("\\s+", trimmed, 0, 0);
	if (words == NULL || words[0] == NULL)
		return g_strdup("");
	return g_strdup(words[0]);
}

/* Parser.IsGlobalReference: the first word names a global variable */
static gint
global_reference(
	DfuCtx      *c,
	const gchar *line
){
	g_autofree gchar *word = NULL;
	gint id;

	word = first_word(line);
	if (word[0] == '\0' ||
	    !lf_quest_dfu_tables_lookup(c->tables, LF_QUEST_DFU_TABLE_GLOBAL_VARS, word, "id", &id))
		return -1;
	return id;
}

static gboolean
starts_with_ci(
	const gchar *line,
	const gchar *prefix
){
	return g_ascii_strncasecmp(line, prefix, strlen(prefix)) == 0;
}

static gboolean
is_task_header(const gchar *line)
{
	return strstr(line, "task:") != NULL ||
	       (starts_with_ci(line, "until") && strstr(line, "performed:") != NULL);
}

/* Parser.IsNewTaskOrLineBreak */
static gboolean
is_new_task_or_break(
	DfuCtx      *c,
	const gchar *line
){
	g_autofree gchar *trimmed = NULL;

	trimmed = g_strstrip(g_strdup(line));
	return starts_with_ci(line, "variable") || is_task_header(line) ||
	       global_reference(c, line) >= 0 || trimmed[0] == '\0';
}

/* one task block: its header, kind and action lines */
typedef struct {
	LfQuestTaskKind  kind;
	gchar           *symbol;    /* declared name; NULL for headless / until */
	gchar           *target;    /* until ... performed: the target */
	gint             global;
	GPtrArray       *lines;     /* action lines */
	gint             task;      /* IR task index once declared */
} TaskBlock;

static void
task_block_free(TaskBlock *block)
{
	g_free(block->symbol);
	g_free(block->target);
	if (block->lines != NULL)
		g_ptr_array_unref(block->lines);
	g_free(block);
}

/* Parser.ReadBlock: lines (tabs trimmed) up to a blank line */
static GPtrArray *
read_block(
	GPtrArray *lines,
	guint     *index
){
	GPtrArray *out;

	out = g_ptr_array_new_with_free_func(g_free);
	while (TRUE) {
		g_autofree gchar *trimmed = NULL;
		const gchar *line;

		line = (const gchar *)g_ptr_array_index(lines, *index);
		{
			gchar *copy;
			gsize len;

			/* Trim('\t') */
			while (*line == '\t')
				line++;
			copy = g_strdup(line);
			len = strlen(copy);
			while (len > 0 && copy[len - 1] == '\t')
				copy[--len] = '\0';
			g_ptr_array_add(out, copy);
		}
		if (*index + 1 >= lines->len)
			break;
		(*index)++;
		trimmed = g_strstrip(g_strdup((const gchar *)g_ptr_array_index(lines, *index)));
		if (trimmed[0] == '\0')
			break;
	}
	return out;
}

/*
 * Task.ReadTaskHeader: "S task:", "until S performed:", "variable S".
 * Returns FALSE (a headless block) when the first line is none of them.
 */
static gboolean
read_task_header(
	const gchar *line,
	TaskBlock   *block
){
	g_autoptr(GMatchInfo) m = NULL;

	if (!g_regex_match(get_regex("(?<symbol>[a-zA-Z0-9_.]+) (?<task>task):|"
	                             "until (?<symbol>[a-zA-Z0-9_.]+) (?<persist>performed:)|"
	                             "(?<variable>variable) (?<symbol>[a-zA-Z0-9_.]+)"),
	                   line, 0, &m))
		return FALSE;
	if (grp_set(m, "task")) {
		block->kind = LF_QUEST_TASK_STANDARD;
		block->symbol = grp(m, "symbol");
	} else if (grp_set(m, "persist")) {
		block->kind = LF_QUEST_TASK_PERSIST_UNTIL;
		block->target = grp(m, "symbol");
	} else {
		block->kind = LF_QUEST_TASK_VARIABLE;
		block->symbol = grp(m, "symbol");
	}
	return TRUE;
}

/* Task.SetTask: header (if any) then action lines */
static TaskBlock *
make_task_block(
	GPtrArray *lines,
	gint       global
){
	TaskBlock *block;
	guint first;
	guint i;

	block = g_new0(TaskBlock, 1);
	block->global = global;
	block->task = -1;
	block->lines = g_ptr_array_new_with_free_func(g_free);
	first = 0;
	if (global >= 0) {
		g_autoptr(GMatchInfo) m = NULL;

		block->kind = LF_QUEST_TASK_GLOBAL_VAR;
		if (g_regex_match(get_regex("(?<globalVarName>[a-zA-Z0-9_.]+) (?<symbol>[a-zA-Z0-9_.]+)"),
		                  (const gchar *)g_ptr_array_index(lines, 0), 0, &m))
			block->symbol = grp(m, "symbol");
		first = 1;
	} else if (read_task_header((const gchar *)g_ptr_array_index(lines, 0), block)) {
		first = 1;
	} else {
		block->kind = LF_QUEST_TASK_HEADLESS;
	}
	for (i = first; i < lines->len; i++)
		g_ptr_array_add(block->lines, g_strdup((const gchar *)g_ptr_array_index(lines, i)));
	return block;
}

/*
 * Parser.ParseQBN: resource declarations and task blocks.  Resources
 * are added at once (actions never precede them in practice, and
 * Daggerfall Unity resolves them at run time anyway); task blocks are
 * collected for the second pass.
 */
static gboolean
parse_qbn(
	DfuCtx     *c,
	GPtrArray  *lines,
	GPtrArray  *blocks,
	GError    **error
){
	gboolean found_headless;
	guint i;

	found_headless = FALSE;
	for (i = 0; i < lines->len; i++) {
		const gchar *line;
		g_autofree gchar *trimmed = NULL;
		gint global;

		line = (const gchar *)g_ptr_array_index(lines, i);
		trimmed = g_strstrip(g_strdup(line));
		if (trimmed[0] == '\0')
			continue;

		if (starts_with_ci(line, "clock")) {
			if (!parse_clock(c, line, error))
				return FALSE;
		} else if (starts_with_ci(line, "item")) {
			if (!parse_item(c, line, error))
				return FALSE;
		} else if (starts_with_ci(line, "person")) {
			if (!parse_person(c, line, error))
				return FALSE;
		} else if (starts_with_ci(line, "foe")) {
			if (!parse_foe(c, line, error))
				return FALSE;
		} else if (starts_with_ci(line, "place")) {
			if (!parse_place(c, line, error))
				return FALSE;
		} else if (starts_with_ci(line, "variable")) {
			g_autoptr(GPtrArray) one = NULL;

			one = g_ptr_array_new_with_free_func(g_free);
			g_ptr_array_add(one, g_strdup(line));
			g_ptr_array_add(blocks, make_task_block(one, -1));
		} else if (is_task_header(line)) {
			g_autoptr(GPtrArray) block = NULL;

			block = read_block(lines, &i);
			g_ptr_array_add(blocks, make_task_block(block, -1));
		} else if ((global = global_reference(c, line)) >= 0) {
			g_autoptr(GPtrArray) block = NULL;
			gboolean has_body;

			has_body = i + 1 < lines->len &&
			           !is_new_task_or_break(c, (const gchar *)g_ptr_array_index(lines, i + 1));
			if (has_body) {
				block = read_block(lines, &i);
			} else {
				block = g_ptr_array_new_with_free_func(g_free);
				g_ptr_array_add(block, g_strdup(line));
			}
			g_ptr_array_add(blocks, make_task_block(block, global));
		} else if (!found_headless) {
			g_autoptr(GPtrArray) block = NULL;

			block = read_block(lines, &i);
			g_ptr_array_add(blocks, make_task_block(block, -1));
			found_headless = TRUE;
		} else {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "unknown line signature '%s'", line);
			return FALSE;
		}
	}
	return TRUE;
}

/* declares every block's task, then parses their actions */
static gboolean
build_tasks(
	DfuCtx     *c,
	GPtrArray  *blocks,
	GError    **error
){
	guint persist;
	guint i;

	persist = 0;
	for (i = 0; i < blocks->len; i++) {
		TaskBlock *block;
		g_autofree gchar *name = NULL;

		block = (TaskBlock *)g_ptr_array_index(blocks, i);
		if (block->kind == LF_QUEST_TASK_HEADLESS) {
			name = g_strdup("startup");
		} else if (block->kind == LF_QUEST_TASK_PERSIST_UNTIL) {
			g_autofree gchar *bare = NULL;

			bare = lf_quest_symbol_strip(block->target);
			name = g_strdup_printf("until.%s.%u", bare, persist++);
		} else if (block->symbol == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "a global variable link without a symbol");
			return FALSE;
		} else {
			name = g_strdup(block->symbol);
		}
		block->task = lf_quest_add_task(c->quest, name, block->kind, block->global, error);
		if (block->task < 0)
			return FALSE;
	}

	for (i = 0; i < blocks->len; i++) {
		TaskBlock *block;
		guint l;

		block = (TaskBlock *)g_ptr_array_index(blocks, i);
		if (block->kind == LF_QUEST_TASK_PERSIST_UNTIL) {
			gint target;

			target = lf_quest_find_task(c->quest, block->target);
			if (target < 0)
				warn(c, "until %s performed: no such task", block->target);
			else
				lf_quest_set_task_target(c->quest, (guint)block->task, (guint)target);
		}
		for (l = 0; l < block->lines->len; l++)
			parse_action_line(c, (guint)block->task,
			                  (const gchar *)g_ptr_array_index(block->lines, l));
	}
	return TRUE;
}

/* Parser.SplitField: exactly two ':'-separated, trimmed parts */
static gchar **
split_field(const gchar *line)
{
	gchar **parts;

	parts = split_trimmed(line, ":");
	if (g_strv_length(parts) != 2) {
		g_strfreev(parts);
		return NULL;
	}
	return parts;
}

/* Parser.PeekMessageEnd */
static gboolean
peek_message_end(
	GPtrArray *lines,
	guint      index
){
	const gchar *next;
	g_autofree gchar *trimmed = NULL;

	if (index + 1 >= lines->len)
		return TRUE;
	next = (const gchar *)g_ptr_array_index(lines, index + 1);
	trimmed = g_strstrip(g_strdup(next));
	return strchr(next, ':') != NULL || next[0] == '-' || trimmed[0] == '\0';
}

/*
 * Parser.ParseQRC: "Name:  id" headers ("[id]" takes the static
 * message's id), then text lines to the next blank line; a blank line
 * not followed by a new header, a comment or another blank line is a
 * paragraph break (one space).
 */
static gboolean
parse_qrc(
	DfuCtx     *c,
	GPtrArray  *lines,
	GError    **error
){
	guint i;

	for (i = 0; i < lines->len; i++) {
		const gchar *line;
		g_autofree gchar *trimmed = NULL;
		g_auto(GStrv) parts = NULL;
		g_autoptr(GPtrArray) text = NULL;
		gint id;

		line = (const gchar *)g_ptr_array_index(lines, i);
		trimmed = g_strstrip(g_strdup(line));
		if (line[0] == '-' || trimmed[0] == '\0')
			continue;

		parts = split_field(line);
		if (parts == NULL ||
		    !lf_quest_dfu_tables_has(c->tables, LF_QUEST_DFU_TABLE_STATIC_MESSAGES, parts[0])) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "could not parse the message block near '%s'", line);
			return FALSE;
		}
		if (g_str_has_prefix(parts[1], "[") && g_str_has_suffix(parts[1], "]")) {
			id = static_message_id(c, parts[0]);
		} else {
			gchar *end;

			id = (gint)g_ascii_strtoll(parts[1], &end, 10);
			if (parts[1][0] == '\0' || *end != '\0') {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "could not parse '%s' as a message id", parts[1]);
				return FALSE;
			}
		}
		if (id <= 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "message header '%s' has no id", line);
			return FALSE;
		}

		text = g_ptr_array_new_with_free_func(g_free);
		while (i + 1 < lines->len) {
			gchar *next;
			gsize len;

			i++;
			next = g_strdup((const gchar *)g_ptr_array_index(lines, i));
			len = strlen(next);
			while (len > 0 && next[len - 1] == '\r')
				next[--len] = '\0';
			if (next[0] == '\0') {
				g_free(next);
				if (!peek_message_end(lines, i)) {
					g_ptr_array_add(text, g_strdup(" "));
					continue;
				}
				break;
			}
			g_ptr_array_add(text, next);
		}
		g_ptr_array_add(text, NULL);
		/* Daggerfall Unity's AddMessage throws on a duplicate; keep the first */
		if (!lf_quest_add_message(c->quest, (guint)id, (const gchar * const *)text->pdata))
			warn(c, "duplicate message %d ignored", id);
	}
	return TRUE;
}

/* Parser.GetFieldStringValue */
static gchar *
field_value(const gchar *line)
{
	g_auto(GStrv) parts = NULL;

	parts = split_field(line);
	if (parts == NULL)
		return NULL;
	return g_strdup(parts[1]);
}

LfQuest *
lf_quest_new_from_dfu_text(
	const gchar        *text,
	LfQuestDfuTables   *tables,
	gint                faction_id,
	gchar            ***warnings,
	GError            **error
){
	g_auto(GStrv) source = NULL;
	g_autoptr(GPtrArray) qrc = NULL;
	g_autoptr(GPtrArray) qbn = NULL;
	g_autoptr(GPtrArray) blocks = NULL;
	g_autoptr(GPtrArray) warns = NULL;
	g_autoptr(LfQuest) quest = NULL;
	g_autofree gchar *name = NULL;
	g_autofree gchar *display = NULL;
	gboolean in_qrc;
	gboolean in_qbn;
	DfuCtx c;
	guint i;

	g_return_val_if_fail(text != NULL, NULL);
	g_return_val_if_fail(LF_IS_QUEST_DFU_TABLES(tables), NULL);

	if (warnings != NULL)
		*warnings = NULL;

	/* first pass: header fields and the two sections (File.ReadAllLines) */
	source = g_strsplit(text, "\n", -1);
	qrc = g_ptr_array_new_with_free_func(g_free);
	qbn = g_ptr_array_new_with_free_func(g_free);
	in_qrc = in_qbn = FALSE;
	for (i = 0; source[i] != NULL; i++) {
		g_autofree gchar *trimmed = NULL;
		gchar *line;
		gsize len;

		line = source[i];
		len = strlen(line);
		if (len > 0 && line[len - 1] == '\r')
			line[len - 1] = '\0';
		/* a trailing newline does not make an extra line */
		if (source[i + 1] == NULL && line[0] == '\0')
			break;
		trimmed = g_strstrip(g_strdup(line));
		if (starts_with_ci(trimmed, "quest:")) {
			g_free(name);
			name = field_value(trimmed);
		} else if (starts_with_ci(trimmed, "displayname:")) {
			g_free(display);
			display = field_value(trimmed);
		} else if (starts_with_ci(trimmed, "qrc:")) {
			in_qrc = TRUE;
			in_qbn = FALSE;
			continue;
		} else if (starts_with_ci(trimmed, "qbn:")) {
			in_qrc = FALSE;
			in_qbn = TRUE;
			continue;
		}
		if (in_qrc) {
			g_ptr_array_add(qrc, g_strdup(line));
		} else if (in_qbn) {
			if (trimmed[0] == '-')
				continue;
			g_ptr_array_add(qbn, g_strdup(line));
		}
	}
	if (name == NULL || name[0] == '\0') {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "the quest has no name");
		return NULL;
	}
	if (qrc->len == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "quest %s has no QRC section", name);
		return NULL;
	}
	if (qbn->len == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "quest %s has no QBN section", name);
		return NULL;
	}

	quest = lf_quest_new(name, LF_QUEST_SOURCE_DFU);
	lf_quest_set_display_name(quest, display);
	lf_quest_set_faction_id(quest, faction_id);
	warns = g_ptr_array_new_with_free_func(g_free);
	blocks = g_ptr_array_new_with_free_func((GDestroyNotify)task_block_free);
	c.quest = quest;
	c.tables = tables;
	c.warnings = warns;

	if (!parse_qrc(&c, qrc, error) ||
	    !parse_qbn(&c, qbn, blocks, error) ||
	    !build_tasks(&c, blocks, error)) {
		g_prefix_error(error, "%s: ", name);
		return NULL;
	}

	for (i = 0; i < warns->len; i++)
		lf_quest_add_warning(quest, (const gchar *)g_ptr_array_index(warns, i));
	if (warnings != NULL) {
		g_ptr_array_add(warns, NULL);
		*warnings = (gchar **)g_ptr_array_free(g_steal_pointer(&warns), FALSE);
	}
	return (LfQuest *)g_steal_pointer(&quest);
}

LfQuest *
lf_quest_new_from_dfu_file(
	const gchar        *path,
	LfQuestDfuTables   *tables,
	gint                faction_id,
	gchar            ***warnings,
	GError            **error
){
	g_autofree gchar *text = NULL;

	g_return_val_if_fail(path != NULL, NULL);

	if (warnings != NULL)
		*warnings = NULL;
	if (!g_file_get_contents(path, &text, NULL, error))
		return NULL;
	return lf_quest_new_from_dfu_text(text, tables, faction_id, warnings, error);
}

/* --- localized quest text (M9, Parser.ParseLocalized) --- */

/* Quests-StaticMessages.txt's ids, for packs read without DFU tables */
static const struct {
	const gchar *name;
	gint         id;
} loc_static_messages[] = {
	{ "QuestorOffer", 1000 },
	{ "RefuseQuest", 1001 },
	{ "AcceptQuest", 1002 },
	{ "QuestFail", 1003 },
	{ "QuestComplete", 1004 },
	{ "RumorsDuringQuest", 1005 },
	{ "RumorsPostfailure", 1006 },
	{ "RumorsPostsuccess", 1007 },
	{ "QuestorPostsuccess", 1008 },
	{ "QuestorPostfailure", 1009 },
	{ "QuestLogEntry", 1010 },
	{ "QuestTimeLapse", 1045 }
};

/*
 * a message block header "Name:  value": the name's id (0 for
 * "Message", which takes its id from the value) through the tables or
 * the built-in names; FALSE when @line is not a header
 */
static gboolean
loc_header(
	const gchar       *line,
	LfQuestDfuTables  *tables,
	gint              *out_fixed,
	gchar            **out_value
){
	g_autofree gchar *name = NULL;
	const gchar *colon;
	gint id;
	guint i;

	colon = strchr(line, ':');
	if (colon == NULL || colon == line)
		return FALSE;
	name = g_strstrip(g_strndup(line, (gsize)(colon - line)));
	if (g_ascii_strcasecmp(name, "Message") == 0) {
		*out_fixed = 0;
		*out_value = g_strstrip(g_strdup(colon + 1));
		return TRUE;
	}
	if (tables != NULL &&
	    lf_quest_dfu_tables_lookup(tables, LF_QUEST_DFU_TABLE_STATIC_MESSAGES, name, "id", &id)) {
		*out_fixed = id;
		*out_value = g_strstrip(g_strdup(colon + 1));
		return TRUE;
	}
	for (i = 0; i < G_N_ELEMENTS(loc_static_messages); i++) {
		if (g_ascii_strcasecmp(loc_static_messages[i].name, name) == 0) {
			*out_fixed = loc_static_messages[i].id;
			*out_value = g_strstrip(g_strdup(colon + 1));
			return TRUE;
		}
	}
	return FALSE;
}

/* the next non-empty line from @i is a block header (or there is none) */
static gboolean
loc_peek_end(
	gchar            **lines,
	guint              i,
	LfQuestDfuTables  *tables
){
	for (; lines[i] != NULL; i++) {
		g_autofree gchar *value = NULL;
		gint fixed;

		/* lines are chomped: a blank line is empty */
		if (lines[i][0] == '\0')
			continue;
		if (g_ascii_strncasecmp(lines[i], "qbn:", 4) == 0)
			return TRUE;
		return loc_header(lines[i], tables, &fixed, &value);
	}
	return TRUE;
}

gint
lf_quest_apply_localized(
	LfQuest           *quest,
	const gchar       *text,
	LfQuestDfuTables  *tables,
	GError           **error
){
	g_auto(GStrv) lines = NULL;
	g_autoptr(GArray) ids = NULL;
	g_autoptr(GPtrArray) texts = NULL;
	g_autofree gchar *display = NULL;
	gboolean in_qrc;
	guint i;

	g_return_val_if_fail(LF_IS_QUEST(quest), -1);
	g_return_val_if_fail(text != NULL, -1);
	g_return_val_if_fail(error == NULL || *error == NULL, -1);

	lines = g_strsplit(g_str_has_prefix(text, "\xEF\xBB\xBF") ? text + 3 : text, "\n", -1);
	for (i = 0; lines[i] != NULL; i++)
		g_strchomp(lines[i]);   /* the "\r" of CRLF and trailing blanks */

	ids = g_array_new(FALSE, FALSE, sizeof(guint));
	texts = g_ptr_array_new_with_free_func((GDestroyNotify)g_strfreev);
	in_qrc = FALSE;
	for (i = 0; lines[i] != NULL; i++) {
		g_autofree gchar *trimmed = NULL;
		g_autofree gchar *value = NULL;
		g_autoptr(GPtrArray) body = NULL;
		gint fixed;
		guint id;

		trimmed = g_strstrip(g_strdup(lines[i]));
		if (trimmed[0] == '\0' || trimmed[0] == '-')
			continue;
		if (g_ascii_strncasecmp(trimmed, "quest:", 6) == 0)
			continue;
		if (g_ascii_strncasecmp(trimmed, "displayname:", 12) == 0) {
			g_free(display);
			display = g_strstrip(g_strdup(trimmed + 12));
			continue;
		}
		if (g_ascii_strncasecmp(trimmed, "qrc:", 4) == 0) {
			in_qrc = TRUE;
			continue;
		}
		/* nothing after QBN: belongs to a translation */
		if (g_ascii_strncasecmp(trimmed, "qbn:", 4) == 0)
			break;
		if (!in_qrc || !loc_header(lines[i], tables, &fixed, &value))
			continue;

		if (value[0] == '[') {
			/* "[1000]": fixed message types take the table id */
			id = (guint)fixed;
		} else {
			gchar *end;
			gint64 v;

			v = g_ascii_strtoll(value, &end, 10);
			if (value[0] == '\0' || *end != '\0' || v <= 0 || v > G_MAXINT) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "localized quest line %u: message id '%s' is not a number",
				            i + 1, value);
				return -1;
			}
			id = (guint)v;
		}

		/* the block: up to an empty line that ends it */
		body = g_ptr_array_new_with_free_func(g_free);
		while (lines[i + 1] != NULL) {
			const gchar *line;

			line = lines[++i];
			/* the QBN section ends everything (the outer loop stops there) */
			if (g_ascii_strncasecmp(line, "qbn:", 4) == 0) {
				i--;
				break;
			}
			if (line[0] == '\0') {
				if (loc_peek_end(lines, i + 1, tables))
					break;
				/* a blank line inside the message */
				g_ptr_array_add(body, g_strdup(" "));
				continue;
			}
			g_ptr_array_add(body, g_strdup(line));
		}
		/* trailing blank lines are not part of the message */
		while (body->len > 0 &&
		       strcmp((const gchar *)g_ptr_array_index(body, body->len - 1), " ") == 0)
			g_ptr_array_remove_index(body, body->len - 1);
		g_ptr_array_add(body, NULL);
		g_array_append_val(ids, id);
		g_ptr_array_add(texts, g_ptr_array_free(g_steal_pointer(&body), FALSE));
	}

	if (display == NULL || display[0] == '\0') {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "localized quest has no DisplayName: line");
		return -1;
	}
	if (ids->len == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "localized quest has no messages");
		return -1;
	}

	/* everything parsed: apply */
	lf_quest_set_display_name(quest, display);
	for (i = 0; i < ids->len; i++)
		lf_quest_set_message(quest, g_array_index(ids, guint, i),
		                     (const gchar * const *)g_ptr_array_index(texts, i));
	return (gint)ids->len;
}
