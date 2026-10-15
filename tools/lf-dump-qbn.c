/*
 * lf-dump-qbn.c - lf-dump: decode quest files (QBN logic, QRC text)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Two lf-dump subcommands, registered in tools/lf-dump.h:
 *
 *   qbn FILE          a readable listing of every record of one quest;
 *                     names come from the debug symbol table or, when
 *                     the matching QRC exists, from the symbol macros
 *                     its messages use (their hashes match the QBN
 *                     records).  --text appends the QRC messages.
 *   qbn --stats DIR   decodes every QBN and QRC in DIR and reports
 *                     record counts per section and opcode, message
 *                     reference resolution, and every unknown: opcodes
 *                     outside the table, unexpected argument kinds,
 *                     unparsed bytes and other anomalies.  Exits with
 *                     LF_DUMP_EXIT_ERROR unless everything decodes.
 *   qrc FILE          the messages of one QRC.
 *
 * Message text is the user's own game data and is only ever printed,
 * never stored.
 */

#include "lf-dump.h"

#include <string.h>

/* --- names --- */

/*
 * NameMap:
 * hash -> symbol name for one quest, from the QRC's symbol macros.
 * The debug symbol table, when present, takes precedence per record.
 */
typedef struct {
	LfQbnFile  *qbn;
	GHashTable *by_hash;   /* GUINT_TO_POINTER(hash) -> gchar* */
} NameMap;

static void
name_map_clear(NameMap *map)
{
	g_clear_pointer(&map->by_hash, g_hash_table_unref);
}

/* adds every symbol macro of every QRC message to @map */
static void
name_map_add_qrc(
	NameMap   *map,
	LfQrcFile *qrc
){
	guint i;

	for (i = 0; i < lf_qrc_file_get_record_count(qrc); i++) {
		g_auto(GStrv) names = NULL;
		guint k;

		names = lf_qrc_file_get_variables(qrc, i);
		for (k = 0; names != NULL && names[k] != NULL; k++) {
			gpointer key;

			key = GUINT_TO_POINTER(lf_qbn_hash_symbol(names[k]));
			if (!g_hash_table_contains(map->by_hash, key))
				g_hash_table_insert(map->by_hash, key, g_strdup(names[k]));
		}
	}
}

/* a record's name, or NULL when neither source knows it */
static const gchar *
name_map_lookup(
	const NameMap *map,
	LfQbnSection   section,
	guint          index
){
	const gchar *name;
	guint32 hash;

	name = lf_qbn_file_get_symbol_name(map->qbn, section, index);
	if (name != NULL)
		return name;
	hash = lf_qbn_file_get_record_hash(map->qbn, section, index);
	return (const gchar *)g_hash_table_lookup(map->by_hash, GUINT_TO_POINTER(hash));
}

/* "_name_" or "section#index"; returns a newly allocated string */
static gchar *
record_label(
	const NameMap *map,
	LfQbnSection   section,
	guint          index
){
	const gchar *name;

	name = name_map_lookup(map, section, index);
	if (name != NULL)
		return g_strdup_printf("_%s_", name);
	return g_strdup_printf("%s#%u", lf_enum_to_nick(LF_TYPE_QBN_SECTION, (gint)section),
	                       index);
}

/* the QRC beside @qbn_path (same stem, .QRC in any case), or NULL */
static LfQrcFile *
open_sibling_qrc(const gchar *qbn_path)
{
	g_autofree gchar *dir = NULL;
	g_autofree gchar *base = NULL;
	g_autofree gchar *qrc_name = NULL;
	g_autofree gchar *qrc_path = NULL;
	gchar *dot;

	dir = g_path_get_dirname(qbn_path);
	base = g_path_get_basename(qbn_path);
	dot = strrchr(base, '.');
	if (dot != NULL)
		*dot = '\0';
	qrc_name = g_strconcat(base, ".QRC", NULL);
	qrc_path = lf_fs_find_child_ci(dir, qrc_name);
	if (qrc_path == NULL)
		return NULL;
	return lf_qrc_file_new_from_file(qrc_path, NULL);
}

/* --- formatting --- */

static LfQbnSection
arg_section(LfQbnArgKind kind)
{
	switch (kind) {
	case LF_QBN_ARG_ITEM: return LF_QBN_SECTION_ITEM;
	case LF_QBN_ARG_PERSON: return LF_QBN_SECTION_PERSON;
	case LF_QBN_ARG_PLACE: return LF_QBN_SECTION_PLACE;
	case LF_QBN_ARG_CLOCK: return LF_QBN_SECTION_CLOCK;
	case LF_QBN_ARG_FOE: return LF_QBN_SECTION_FOE;
	default: return LF_QBN_SECTION_STATE;
	}
}

/* one argument as "[not ]label", "none", "end" or a constant */
static gchar *
format_arg(
	const NameMap  *map,
	const LfQbnArg *arg
){
	g_autofree gchar *body = NULL;

	if (arg->kind == LF_QBN_ARG_CONSTANT)
		body = g_strdup_printf("%d", arg->value);
	else if (arg->kind == LF_QBN_ARG_INVALID)
		body = g_strdup_printf("?0x%08x", arg->raw_pointer);
	else if (arg->index == LF_QBN_REF_NONE)
		body = g_strdup_printf("%s:none", lf_enum_to_nick(LF_TYPE_QBN_ARG_KIND, (gint)arg->kind));
	else if (arg->index == LF_QBN_REF_END)
		body = g_strdup("end");
	else
		body = record_label(map, arg_section(arg->kind), (guint)arg->index);
	return g_strdup_printf("%s%s", arg->negated ? "not " : "", body);
}

/* renders a token list as plain text */
static void
print_tokens(GPtrArray *tokens)
{
	GString *text;
	guint i;

	text = g_string_new("    ");
	for (i = 0; i < tokens->len; i++) {
		const LfTextToken *token;

		token = (const LfTextToken *)g_ptr_array_index(tokens, i);
		switch (token->type) {
		case LF_TEXT_TOKEN_TEXT:
			g_string_append(text, token->text);
			break;
		case LF_TEXT_TOKEN_NEW_LINE:
		case LF_TEXT_TOKEN_JUSTIFY_LEFT:
		case LF_TEXT_TOKEN_JUSTIFY_CENTER:
			g_string_append(text, "\n    ");
			break;
		case LF_TEXT_TOKEN_SUBRECORD_SEPARATOR:
			g_string_append(text, "\n    --- or ---\n    ");
			break;
		case LF_TEXT_TOKEN_END_OF_PAGE:
			g_string_append(text, "\n    [page]\n    ");
			break;
		default:
			g_string_append_printf(text, "<0x%02x>", token->code);
			break;
		}
	}
	g_print("%s\n", text->str);
	g_string_free(text, TRUE);
}

static void
print_messages(LfQrcFile *qrc)
{
	guint i;

	for (i = 0; i < lf_qrc_file_get_record_count(qrc); i++) {
		g_autoptr(GPtrArray) tokens = NULL;
		g_autoptr(GError) error = NULL;

		g_print("  message %d:\n", lf_qrc_file_get_record_id(qrc, i));
		tokens = lf_qrc_file_get_tokens(qrc, i, &error);
		if (tokens == NULL)
			g_print("    (%s)\n", error->message);
		else
			print_tokens(tokens);
	}
}

/* --- qbn FILE --- */

static void
print_records(const NameMap *map)
{
	LfQbnFile *qbn;
	guint i;

	qbn = map->qbn;
	g_print("items:\n");
	for (i = 0; i < lf_qbn_file_get_section_count(qbn, LF_QBN_SECTION_ITEM); i++) {
		const LfQbnItem *it;
		g_autofree gchar *label = NULL;

		it = lf_qbn_file_get_item(qbn, i);
		label = record_label(map, LF_QBN_SECTION_ITEM, i);
		g_print("  [%u] %-20s kind=%u group=%u subgroup=%u info=%u used=%u\n", i, label,
		        it->kind, it->group, it->subgroup, it->info_message, it->used_message);
	}
	g_print("persons:\n");
	for (i = 0; i < lf_qbn_file_get_section_count(qbn, LF_QBN_SECTION_PERSON); i++) {
		const LfQbnPerson *p;
		g_autofree gchar *label = NULL;

		p = lf_qbn_file_get_person(qbn, i);
		label = record_label(map, LF_QBN_SECTION_PERSON, i);
		g_print("  [%u] %-20s locality=%u face=%u group=%d faction=%u info=%u rumors=%u\n",
		        i, label, p->locality, p->face, p->group, p->faction, p->info_message,
		        p->rumors_message);
	}
	g_print("places:\n");
	for (i = 0; i < lf_qbn_file_get_section_count(qbn, LF_QBN_SECTION_PLACE); i++) {
		const LfQbnPlace *p;
		g_autofree gchar *label = NULL;

		p = lf_qbn_file_get_place(qbn, i);
		label = record_label(map, LF_QBN_SECTION_PLACE, i);
		g_print("  [%u] %-20s scope=%u p1=0x%04x p2=%d p3=%d unknown=0x%04x info=%u rumors=%u\n",
		        i, label, p->scope, p->p1, p->p2, p->p3, p->unknown, p->info_message,
		        p->rumors_message);
	}
	g_print("clocks:\n");
	for (i = 0; i < lf_qbn_file_get_section_count(qbn, LF_QBN_SECTION_CLOCK); i++) {
		const LfQbnClock *c;
		g_autofree gchar *label = NULL;

		c = lf_qbn_file_get_clock(qbn, i);
		label = record_label(map, LF_QBN_SECTION_CLOCK, i);
		g_print("  [%u] %-20s flags=0x%04x type=%u min=%d max=%d link1=0x%08x link2=0x%08x\n",
		        i, label, c->flags, c->type, c->min_minutes, c->max_minutes,
		        (guint32)c->link1, (guint32)c->link2);
	}
	g_print("foes:\n");
	for (i = 0; i < lf_qbn_file_get_section_count(qbn, LF_QBN_SECTION_FOE); i++) {
		const LfQbnFoe *f;
		g_autofree gchar *label = NULL;

		f = lf_qbn_file_get_foe(qbn, i);
		label = record_label(map, LF_QBN_SECTION_FOE, i);
		g_print("  [%u] %-20s type=%u count=%u\n", i, label, f->foe_type, f->count);
	}
	g_print("states:\n");
	for (i = 0; i < lf_qbn_file_get_section_count(qbn, LF_QBN_SECTION_STATE); i++) {
		const LfQbnState *s;
		g_autofree gchar *label = NULL;

		s = lf_qbn_file_get_state(qbn, i);
		label = record_label(map, LF_QBN_SECTION_STATE, i);
		if (s->global)
			g_print("  [%u] %-20s global %u\n", i, label, s->global_index);
		else
			g_print("  [%u] %s\n", i, label);
	}
}

static void
print_actions(const NameMap *map)
{
	guint i;

	g_print("actions:\n");
	for (i = 0; i < lf_qbn_file_get_section_count(map->qbn, LF_QBN_SECTION_ACTION); i++) {
		const LfQbnAction *a;
		LfQbnOpcodeInfo info;
		GString *line;
		gboolean known;
		guint k;

		a = lf_qbn_file_get_action(map->qbn, i);
		known = lf_qbn_opcode_lookup(a->opcode, &info);
		line = g_string_new(NULL);
		g_string_append_printf(line, "  [%u] 0x%02x %-22s", i, a->opcode,
		                       known ? info.name : "UNKNOWN");
		for (k = 0; k < a->n_args; k++) {
			g_autofree gchar *arg = NULL;

			arg = format_arg(map, &a->args[k]);
			if (known && k < LF_QBN_MAX_ARGS && info.roles[k] != NULL)
				g_string_append_printf(line, " %s=%s", info.roles[k], arg);
			else
				g_string_append_printf(line, " %s", arg);
		}
		if (a->message != LF_QBN_NO_MESSAGE)
			g_string_append_printf(line, " message=%u", a->message);
		g_print("%s\n", line->str);
		g_string_free(line, TRUE);
	}
}

static gint
dump_file(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autoptr(LfQbnFile) qbn = NULL;
	g_autoptr(LfQrcFile) qrc = NULL;
	g_autoptr(GError) error = NULL;
	NameMap map;
	const gchar * const *anomalies;
	guint s;

	qbn = lf_qbn_file_new_from_file(path, &error);
	if (qbn == NULL) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}
	qrc = open_sibling_qrc(path);

	map.qbn = qbn;
	map.by_hash = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
	if (qrc != NULL)
		name_map_add_qrc(&map, qrc);

	g_print("%s: %s, %" G_GSIZE_FORMAT " unparsed bytes\n", path,
	        qrc != NULL ? "with QRC" : "no QRC", lf_qbn_file_get_unparsed_bytes(qbn));
	g_print("sections:");
	for (s = 0; s <= LF_QBN_SECTION_SYMBOL; s++) {
		guint count;

		count = lf_qbn_file_get_section_count(qbn, (LfQbnSection)s);
		if (count > 0)
			g_print(" %s=%u@%u", lf_enum_to_nick(LF_TYPE_QBN_SECTION, (gint)s), count,
			        lf_qbn_file_get_section_offset(qbn, (LfQbnSection)s));
	}
	g_print("\n");

	print_records(&map);
	print_actions(&map);

	anomalies = lf_qbn_file_get_anomalies(qbn);
	for (s = 0; anomalies[s] != NULL; s++)
		g_print("anomaly: %s\n", anomalies[s]);

	if (opts->text && qrc != NULL) {
		g_print("messages:\n");
		print_messages(qrc);
	}
	name_map_clear(&map);
	return LF_DUMP_EXIT_OK;
}

/* --- qbn --stats DIR --- */

#define STATS_MAX_DETAILS (25)

typedef struct {
	guint        qbn_files;
	guint        qbn_failed;
	guint        qrc_files;
	guint        qrc_failed;
	guint64      sections[LF_QBN_SECTION_SYMBOL + 1];
	guint64      symbol_files;
	GHashTable  *opcodes;       /* opcode -> count */
	guint64      arg_kinds[LF_QBN_ARG_CONSTANT + 1];
	GHashTable  *anomalies;     /* category -> count */
	GPtrArray   *details;       /* first anomaly / failure lines */
	guint64      anomaly_total;
	guint64      unparsed;
	guint64      unknown_opcodes;
	guint64      unknown_kinds;
	guint64      named;
	guint64      unnamed;
	guint64      message_refs;
	guint64      message_missing;
	guint64      quests_without_qrc;
	guint64      qrc_messages;
	guint64      qrc_duplicates;
	guint64      qrc_slack;
	guint64      qrc_tokens[LF_TEXT_TOKEN_OTHER + 1];
	guint64      qrc_token_failures;
} Stats;

static void
stats_detail(
	Stats       *st,
	const gchar *file,
	const gchar *text
){
	if (st->details->len < STATS_MAX_DETAILS)
		g_ptr_array_add(st->details, g_strdup_printf("%s: %s", file, text));
}

static void
stats_count(
	GHashTable  *table,
	gpointer     key,
	guint64      n
){
	guint64 *slot;

	slot = (guint64 *)g_hash_table_lookup(table, key);
	if (slot == NULL) {
		slot = g_new0(guint64, 1);
		g_hash_table_insert(table, key, slot);
	}
	*slot += n;
}

/* one message reference: counted, and checked against the QRC */
static void
stats_message(
	Stats       *st,
	LfQrcFile   *qrc,
	const gchar *file,
	guint        id,
	const gchar *what
){
	st->message_refs++;
	if (qrc != NULL && lf_qrc_file_find_record(qrc, id) < 0) {
		g_autofree gchar *text = NULL;

		st->message_missing++;
		text = g_strdup_printf("%s refers to missing message %u", what, id);
		stats_detail(st, file, text);
	}
}

/* every QRC message a quest names */
static void
stats_messages(
	Stats       *st,
	LfQbnFile   *qbn,
	LfQrcFile   *qrc,
	const gchar *file
){
	guint i;

	for (i = 0; i < lf_qbn_file_get_section_count(qbn, LF_QBN_SECTION_ITEM); i++) {
		const LfQbnItem *it;

		it = lf_qbn_file_get_item(qbn, i);
		if (it->info_message != 0)
			stats_message(st, qrc, file, it->info_message, "item");
		if (it->used_message != 0)
			stats_message(st, qrc, file, it->used_message, "item");
	}
	for (i = 0; i < lf_qbn_file_get_section_count(qbn, LF_QBN_SECTION_PERSON); i++) {
		const LfQbnPerson *p;

		p = lf_qbn_file_get_person(qbn, i);
		if (p->info_message != 0)
			stats_message(st, qrc, file, p->info_message, "person");
		if (p->rumors_message != 0)
			stats_message(st, qrc, file, p->rumors_message, "person");
	}
	for (i = 0; i < lf_qbn_file_get_section_count(qbn, LF_QBN_SECTION_PLACE); i++) {
		const LfQbnPlace *p;

		p = lf_qbn_file_get_place(qbn, i);
		if (p->info_message != 0)
			stats_message(st, qrc, file, p->info_message, "place");
		if (p->rumors_message != 0)
			stats_message(st, qrc, file, p->rumors_message, "place");
	}
	for (i = 0; i < lf_qbn_file_get_section_count(qbn, LF_QBN_SECTION_ACTION); i++) {
		const LfQbnAction *a;
		LfQbnOpcodeInfo info;
		guint k;

		a = lf_qbn_file_get_action(qbn, i);
		if (a->message != LF_QBN_NO_MESSAGE)
			stats_message(st, qrc, file, a->message, "action");
		if (!lf_qbn_opcode_lookup(a->opcode, &info))
			continue;
		for (k = 0; k < a->n_args; k++) {
			if (info.roles[k] != NULL && g_strcmp0(info.roles[k], "message") == 0 &&
			    a->args[k].kind == LF_QBN_ARG_CONSTANT)
				stats_message(st, qrc, file, (guint)a->args[k].value, info.name);
		}
	}
}

static void
stats_qbn(
	Stats       *st,
	const gchar *dir,
	const gchar *name
){
	g_autofree gchar *path = NULL;
	g_autoptr(LfQbnFile) qbn = NULL;
	g_autoptr(LfQrcFile) qrc = NULL;
	g_autoptr(GError) error = NULL;
	const gchar * const *anomalies;
	NameMap map;
	guint s;
	guint i;

	path = g_build_filename(dir, name, NULL);
	st->qbn_files++;
	qbn = lf_qbn_file_new_from_file(path, &error);
	if (qbn == NULL) {
		st->qbn_failed++;
		stats_detail(st, name, error->message);
		return;
	}
	qrc = open_sibling_qrc(path);
	if (qrc == NULL)
		st->quests_without_qrc++;

	for (s = 0; s <= LF_QBN_SECTION_SYMBOL; s++)
		st->sections[s] += lf_qbn_file_get_section_count(qbn, (LfQbnSection)s);
	if (lf_qbn_file_get_section_count(qbn, LF_QBN_SECTION_SYMBOL) > 0)
		st->symbol_files++;
	st->unparsed += lf_qbn_file_get_unparsed_bytes(qbn);

	/* opcodes and argument kinds */
	for (i = 0; i < lf_qbn_file_get_section_count(qbn, LF_QBN_SECTION_ACTION); i++) {
		const LfQbnAction *a;
		guint k;

		a = lf_qbn_file_get_action(qbn, i);
		stats_count(st->opcodes, GUINT_TO_POINTER(a->opcode), 1);
		if (lf_qbn_opcode_get_name(a->opcode) == NULL)
			st->unknown_opcodes++;
		for (k = 0; k < a->n_args; k++)
			st->arg_kinds[a->args[k].kind]++;
	}

	/* anomalies, by category */
	anomalies = lf_qbn_file_get_anomalies(qbn);
	for (i = 0; anomalies[i] != NULL; i++) {
		const gchar *colon;
		gchar *category;

		colon = strchr(anomalies[i], ':');
		category = colon != NULL ? g_strndup(anomalies[i], (gsize)(colon - anomalies[i]))
		                         : g_strdup(anomalies[i]);
		if (g_strcmp0(category, "argument-kind") == 0)
			st->unknown_kinds++;
		if (g_hash_table_contains(st->anomalies, category)) {
			stats_count(st->anomalies, category, 1);
			g_free(category);
		} else {
			stats_count(st->anomalies, category, 1);
		}
		st->anomaly_total++;
		stats_detail(st, name, anomalies[i]);
	}

	/* names recovered for hashed records */
	map.qbn = qbn;
	map.by_hash = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
	if (qrc != NULL)
		name_map_add_qrc(&map, qrc);
	for (s = 0; s < LF_QBN_SECTION_SYMBOL; s++) {
		if (s == LF_QBN_SECTION_ACTION)
			continue;
		for (i = 0; i < lf_qbn_file_get_section_count(qbn, (LfQbnSection)s); i++) {
			if (name_map_lookup(&map, (LfQbnSection)s, i) != NULL)
				st->named++;
			else
				st->unnamed++;
		}
	}
	name_map_clear(&map);

	stats_messages(st, qbn, qrc, name);
}

static void
stats_qrc(
	Stats       *st,
	const gchar *dir,
	const gchar *name
){
	g_autofree gchar *path = NULL;
	g_autoptr(LfQrcFile) qrc = NULL;
	g_autoptr(GError) error = NULL;
	guint i;

	path = g_build_filename(dir, name, NULL);
	st->qrc_files++;
	qrc = lf_qrc_file_new_from_file(path, &error);
	if (qrc == NULL) {
		st->qrc_failed++;
		stats_detail(st, name, error->message);
		return;
	}
	st->qrc_messages += lf_qrc_file_get_record_count(qrc);
	st->qrc_duplicates += lf_qrc_file_get_duplicate_count(qrc);
	st->qrc_slack += lf_qrc_file_get_slack_bytes(qrc);
	for (i = 0; i < lf_qrc_file_get_record_count(qrc); i++) {
		g_autoptr(GPtrArray) tokens = NULL;
		g_autoptr(GError) local = NULL;
		guint k;

		tokens = lf_qrc_file_get_tokens(qrc, i, &local);
		if (tokens == NULL) {
			st->qrc_token_failures++;
			stats_detail(st, name, local->message);
			continue;
		}
		for (k = 0; k < tokens->len; k++)
			st->qrc_tokens[((const LfTextToken *)g_ptr_array_index(tokens, k))->type]++;
	}
}

/* sorted names in @dir whose upper-cased name ends in @suffix */
static GPtrArray *
list_suffix(
	const gchar *dir,
	const gchar *suffix
){
	g_autoptr(GDir) d = NULL;
	GPtrArray *names;
	const gchar *entry;

	names = g_ptr_array_new_with_free_func(g_free);
	d = g_dir_open(dir, 0, NULL);
	while (d != NULL && (entry = g_dir_read_name(d)) != NULL) {
		g_autofree gchar *upper = NULL;

		upper = g_ascii_strup(entry, -1);
		if (g_str_has_suffix(upper, suffix))
			g_ptr_array_add(names, g_strdup(entry));
	}
	g_ptr_array_sort_values(names, (GCompareFunc)g_strcmp0);
	return names;
}

static gint
compare_uint_keys(
	gconstpointer a,
	gconstpointer b
){
	guint ua;
	guint ub;

	ua = GPOINTER_TO_UINT(*(gconstpointer const *)a);
	ub = GPOINTER_TO_UINT(*(gconstpointer const *)b);
	return ua < ub ? -1 : (ua > ub ? 1 : 0);
}

static void
print_stats(const Stats *st)
{
	g_autoptr(GPtrArray) keys = NULL;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	guint i;

	g_print("QBN files: %u decoded, %u failed (%" G_GUINT64_FORMAT " with debug symbols, %"
	        G_GUINT64_FORMAT " without a QRC)\n",
	        st->qbn_files - st->qbn_failed, st->qbn_failed, st->symbol_files,
	        st->quests_without_qrc);
	g_print("records per section:\n");
	for (i = 0; i <= LF_QBN_SECTION_SYMBOL; i++)
		g_print("  %-9s %8" G_GUINT64_FORMAT "\n",
		        lf_enum_to_nick(LF_TYPE_QBN_SECTION, (gint)i), st->sections[i]);

	g_print("actions per opcode:\n");
	keys = g_ptr_array_new();
	g_hash_table_iter_init(&iter, st->opcodes);
	while (g_hash_table_iter_next(&iter, &key, &value))
		g_ptr_array_add(keys, key);
	g_ptr_array_sort(keys, compare_uint_keys);
	for (i = 0; i < keys->len; i++) {
		LfQbnOpcodeInfo info;
		guint opcode;
		const guint64 *count;

		opcode = GPOINTER_TO_UINT(g_ptr_array_index(keys, i));
		count = (const guint64 *)g_hash_table_lookup(st->opcodes, g_ptr_array_index(keys, i));
		if (lf_qbn_opcode_lookup(opcode, &info))
			g_print("  0x%02x %-28s %6" G_GUINT64_FORMAT "  %s%s\n", opcode, info.name, *count,
			        info.keyword != NULL ? info.keyword : "(no script keyword)",
			        info.understood ? "" : " [effect undetermined]");
		else
			g_print("  0x%02x %-28s %6" G_GUINT64_FORMAT "\n", opcode, "UNKNOWN", *count);
	}

	g_print("arguments per kind:\n");
	for (i = 0; i <= LF_QBN_ARG_CONSTANT; i++)
		g_print("  %-9s %8" G_GUINT64_FORMAT "\n",
		        lf_enum_to_nick(LF_TYPE_QBN_ARG_KIND, (gint)i), st->arg_kinds[i]);

	g_print("names recovered (symbol table or QRC macros): %" G_GUINT64_FORMAT " of %"
	        G_GUINT64_FORMAT " hashed records\n", st->named, st->named + st->unnamed);
	g_print("message references: %" G_GUINT64_FORMAT ", missing from the QRC: %"
	        G_GUINT64_FORMAT "\n", st->message_refs, st->message_missing);

	g_print("QRC files: %u decoded, %u failed; %" G_GUINT64_FORMAT " messages, %"
	        G_GUINT64_FORMAT " duplicate ids, %" G_GUINT64_FORMAT " slack bytes, %"
	        G_GUINT64_FORMAT " untokenizable messages\n",
	        st->qrc_files - st->qrc_failed, st->qrc_failed, st->qrc_messages,
	        st->qrc_duplicates, st->qrc_slack, st->qrc_token_failures);
	g_print("QRC tokens:\n");
	for (i = 0; i <= LF_TEXT_TOKEN_OTHER; i++)
		g_print("  %-20s %8" G_GUINT64_FORMAT "\n",
		        lf_enum_to_nick(LF_TYPE_TEXT_TOKEN_TYPE, (gint)i), st->qrc_tokens[i]);

	g_print("anomalies by category:\n");
	g_hash_table_iter_init(&iter, st->anomalies);
	while (g_hash_table_iter_next(&iter, &key, &value))
		g_print("  %-24s %8" G_GUINT64_FORMAT "\n", (const gchar *)key, *(const guint64 *)value);
	for (i = 0; i < st->details->len; i++)
		g_print("  %s\n", (const gchar *)g_ptr_array_index(st->details, i));

	g_print("UNKNOWN: opcodes %" G_GUINT64_FORMAT ", argument kinds %" G_GUINT64_FORMAT
	        ", unparsed bytes %" G_GUINT64_FORMAT ", other anomalies %" G_GUINT64_FORMAT
	        ", QRC other tokens %" G_GUINT64_FORMAT "\n",
	        st->unknown_opcodes, st->unknown_kinds,
	        st->unparsed, st->anomaly_total - st->unknown_kinds,
	        st->qrc_tokens[LF_TEXT_TOKEN_OTHER]);
}

static gint
dump_stats(const gchar *dir)
{
	g_autoptr(GPtrArray) qbns = NULL;
	g_autoptr(GPtrArray) qrcs = NULL;
	Stats st;
	gboolean clean;
	guint i;

	if (!g_file_test(dir, G_FILE_TEST_IS_DIR)) {
		g_printerr("lf-dump: --stats needs a directory, not '%s'\n", dir);
		return LF_DUMP_EXIT_USAGE;
	}

	memset(&st, 0, sizeof(st));
	st.opcodes = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
	st.anomalies = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	st.details = g_ptr_array_new_with_free_func(g_free);

	qbns = list_suffix(dir, ".QBN");
	qrcs = list_suffix(dir, ".QRC");
	for (i = 0; i < qbns->len; i++)
		stats_qbn(&st, dir, (const gchar *)g_ptr_array_index(qbns, i));
	for (i = 0; i < qrcs->len; i++)
		stats_qrc(&st, dir, (const gchar *)g_ptr_array_index(qrcs, i));

	print_stats(&st);
	clean = st.qbn_failed == 0 && st.qrc_failed == 0 && st.anomaly_total == 0 &&
	        st.unknown_opcodes == 0 && st.arg_kinds[LF_QBN_ARG_INVALID] == 0 &&
	        st.message_missing == 0 && st.qrc_token_failures == 0 && st.qbn_files > 0;

	g_hash_table_unref(st.opcodes);
	g_hash_table_unref(st.anomalies);
	g_ptr_array_unref(st.details);
	return clean ? LF_DUMP_EXIT_OK : LF_DUMP_EXIT_ERROR;
}

gint
lf_dump_cmd_qbn(
	const LfDumpOptions *opts,
	const gchar         *path
){
	if (opts->stats)
		return dump_stats(path);
	return dump_file(opts, path);
}

/* --- qrc FILE --- */

gint
lf_dump_cmd_qrc(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autoptr(LfQrcFile) qrc = NULL;
	g_autoptr(GError) error = NULL;

	(void)opts;
	qrc = lf_qrc_file_new_from_file(path, &error);
	if (qrc == NULL) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}
	g_print("%s: %u messages, %u duplicate ids, %" G_GSIZE_FORMAT " slack bytes\n", path,
	        lf_qrc_file_get_record_count(qrc), lf_qrc_file_get_duplicate_count(qrc),
	        lf_qrc_file_get_slack_bytes(qrc));
	print_messages(qrc);
	return LF_DUMP_EXIT_OK;
}
