/*
 * test-arena2-quests.c - the quest front ends and machine on real data
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Opt-in like test-arena2-data: uses $LIBREFALL_ARENA2 or the
 * autodetected install and skips without one.  Daggerfall Unity quest
 * text comes from $LIBREFALL_DFU_QUESTS (a StreamingAssets/Quests
 * directory with Tables beside it, or an install root), defaulting to
 * ~/source/public/games/daggerfall/daggerfall-unity (the developer's
 * checkout) when it exists; the text cases skip
 * without it.  Nothing is written; no game or quest text is copied.
 *
 *   /arena2/quests/qbn-ir        every QBN/QRC pair builds an IR quest
 *   /arena2/quests/dfu-ir        every Daggerfall Unity script parses
 *   /arena2/quests/differential  QBN IR against text IR for every quest
 *                                in both: resources, tasks, opcodes
 *   /arena2/quests/run           every classic quest runs 200 machine
 *                                ticks against a permissive world
 */

#define LIBREFALL_COMPILATION
#include "librefall.h"
#include "quest/lf-quest.h"
#include "quest/lf-quest-qbn.h"
#include "quest/lf-quest-dfu.h"
#include "quest/lf-quest-world.h"
#include "quest/lf-quest-machine.h"

#include <string.h>

/* the developer's Daggerfall Unity checkout, relative to $HOME */
#define DEFAULT_DFU_QUESTS \
	"source/public/games/daggerfall/daggerfall-unity/Assets/StreamingAssets/Quests"

static gchar *arena2 = NULL;
static gchar *dfu_quests = NULL;

static const gchar *
require_arena2(void)
{
	if (arena2 == NULL)
		g_test_skip("no Daggerfall data (set LIBREFALL_ARENA2 or install it)");
	return arena2;
}

static const gchar *
require_dfu(void)
{
	if (dfu_quests == NULL)
		g_test_skip("no Daggerfall Unity quest text (set LIBREFALL_DFU_QUESTS)");
	return dfu_quests;
}

/* upper-case stems of @dir's files ending in @suffix, sorted */
static GPtrArray *
list_stems(
	const gchar *dir,
	const gchar *suffix
){
	g_autoptr(GDir) handle = NULL;
	GPtrArray *names;
	const gchar *entry;
	gsize suffix_len;

	names = g_ptr_array_new_with_free_func(g_free);
	handle = g_dir_open(dir, 0, NULL);
	suffix_len = strlen(suffix);
	while (handle != NULL && (entry = g_dir_read_name(handle)) != NULL) {
		gsize len;

		len = strlen(entry);
		if (len > suffix_len && g_ascii_strcasecmp(entry + len - suffix_len, suffix) == 0)
			g_ptr_array_add(names, g_ascii_strup(entry, (gssize)(len - suffix_len)));
	}
	g_ptr_array_sort_values(names, (GCompareFunc)g_strcmp0);
	return names;
}

static LfQuestDfuTables *
load_tables(void)
{
	g_autofree gchar *dir = NULL;
	g_autoptr(GError) error = NULL;
	LfQuestDfuTables *tables;

	dir = lf_quest_dfu_find_tables_dir(dfu_quests);
	g_assert_nonnull(dir);
	tables = lf_quest_dfu_tables_new_from_dir(dir, &error);
	g_assert_no_error(error);
	return tables;
}

static LfQuest *
load_dfu(
	LfQuestDfuTables *tables,
	const gchar      *name,
	guint            *n_warnings
){
	g_autofree gchar *quests = NULL;
	g_autofree gchar *file = NULL;
	g_autofree gchar *path = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) warnings = NULL;
	LfQuest *quest;

	quests = lf_quest_dfu_find_quests_dir(dfu_quests);
	file = g_strconcat(name, ".txt", NULL);
	path = lf_fs_find_child_ci(quests, file);
	if (path == NULL)
		return NULL;
	quest = lf_quest_new_from_dfu_file(path, tables, 0, &warnings, &error);
	if (quest == NULL)
		g_error("%s: %s", name, error->message);
	if (n_warnings != NULL)
		*n_warnings = warnings != NULL ? g_strv_length(warnings) : 0;
	return quest;
}

static LfQuest *
load_qbn(const gchar *name)
{
	g_autoptr(GError) error = NULL;
	LfQuest *quest;

	quest = lf_quest_new_from_arena2(arena2, name, &error);
	if (quest == NULL)
		g_error("%s: %s", name, error->message);
	return quest;
}

/* --- every classic quest builds --- */

static void
test_qbn_ir(void)
{
	g_autoptr(GPtrArray) names = NULL;
	guint64 counts[LF_QUEST_OP_COUNT];
	guint64 actions;
	guint64 resources;
	guint64 tasks;
	guint i;

	if (require_arena2() == NULL)
		return;
	names = list_stems(arena2, ".QBN");
	g_assert_cmpuint(names->len, >=, 200);
	memset(counts, 0, sizeof(counts));
	actions = resources = tasks = 0;
	for (i = 0; i < names->len; i++) {
		g_autoptr(LfQuest) quest = NULL;
		guint a;

		quest = load_qbn((const gchar *)g_ptr_array_index(names, i));
		actions += lf_quest_get_action_count(quest);
		resources += lf_quest_get_resource_count(quest);
		tasks += lf_quest_get_task_count(quest);
		for (a = 0; a < lf_quest_get_action_count(quest); a++)
			counts[lf_quest_get_action(quest, a)->op]++;
	}
	g_print("QBN IR: %u quests, %" G_GUINT64_FORMAT " resources, %" G_GUINT64_FORMAT
	        " tasks, %" G_GUINT64_FORMAT " IR actions\n", names->len, resources, tasks, actions);
	for (i = 0; i < LF_QUEST_OP_COUNT; i++) {
		if (counts[i] > 0)
			g_print("  %-28s %" G_GUINT64_FORMAT "\n", lf_quest_op_get_name((LfQuestOp)i), counts[i]);
	}
}

/* --- every Daggerfall Unity script parses --- */

static void
test_dfu_ir(void)
{
	g_autoptr(LfQuestDfuTables) tables = NULL;
	g_autoptr(GPtrArray) names = NULL;
	g_autofree gchar *quests = NULL;
	guint warnings;
	guint i;

	if (require_dfu() == NULL)
		return;
	tables = load_tables();
	quests = lf_quest_dfu_find_quests_dir(dfu_quests);
	names = list_stems(quests, ".txt");
	g_assert_cmpuint(names->len, >, 0);
	warnings = 0;
	for (i = 0; i < names->len; i++) {
		g_autoptr(LfQuest) quest = NULL;
		guint n;

		n = 0;
		quest = load_dfu(tables, (const gchar *)g_ptr_array_index(names, i), &n);
		g_assert_nonnull(quest);
		warnings += n;
	}
	g_print("DFU IR: %u scripts parsed, %u warnings (lines Daggerfall Unity ignores)\n",
	        names->len, warnings);
}

/* --- differential --- */

typedef struct {
	guint quests;
	guint resource_counts_equal;
	guint resource_by_hash[LF_QUEST_RESOURCE_CLOCK + 1];
	guint resource_by_position[LF_QUEST_RESOURCE_CLOCK + 1];
	guint resource_unmatched[LF_QUEST_RESOURCE_CLOCK + 1];
	guint resource_equal[LF_QUEST_RESOURCE_CLOCK + 1];
	guint task_counts_equal;
	guint task_kinds_equal;
	guint tasks_total;
	guint tasks_by_hash;
	guint tasks_by_template_name;
	guint tasks_by_position;
	guint task_ops_equal;
	guint op_multiset_equal;
	guint qbn_warnings;
	gint64 op_delta[LF_QUEST_OP_COUNT];   /* text minus classic, summed */
	guint64 op_abs[LF_QUEST_OP_COUNT];    /* |text - classic| summed per quest */
	GPtrArray *examples;
} Report;

static void
example(
	Report      *report,
	const gchar *format,
	...
) G_GNUC_PRINTF(2, 3);

static void
example(
	Report      *report,
	const gchar *format,
	...
){
	va_list args;

	if (report->examples->len >= 60)
		return;
	va_start(args, format);
	g_ptr_array_add(report->examples, g_strdup_vprintf(format, args));
	va_end(args);
}

/* the QBN section a resource kind comes from */
static LfQbnSection
section_of(LfQuestResourceKind kind)
{
	switch (kind) {
	case LF_QUEST_RESOURCE_PLACE:  return LF_QBN_SECTION_PLACE;
	case LF_QUEST_RESOURCE_PERSON: return LF_QBN_SECTION_PERSON;
	case LF_QUEST_RESOURCE_ITEM:   return LF_QBN_SECTION_ITEM;
	case LF_QUEST_RESOURCE_FOE:    return LF_QBN_SECTION_FOE;
	default:                       return LF_QBN_SECTION_CLOCK;
	}
}

/* the indices of @quest's resources of @kind, in order */
static GArray *
resources_of(
	LfQuest             *quest,
	LfQuestResourceKind  kind
){
	GArray *out;
	guint i;

	out = g_array_new(FALSE, FALSE, sizeof(guint));
	for (i = 0; i < lf_quest_get_resource_count(quest); i++) {
		if (lf_quest_get_resource(quest, i)->kind == kind)
			g_array_append_val(out, i);
	}
	return out;
}

/* compares the attributes the two encodings share */
static gboolean
same_resource(
	const LfQuestResource *q,
	const LfQuestResource *d
){
	switch (q->kind) {
	case LF_QUEST_RESOURCE_PLACE:
		return q->place_scope == d->place_scope && q->place_p1 == d->place_p1 &&
		       q->place_p2 == d->place_p2;
	case LF_QUEST_RESOURCE_PERSON:
		return q->person_group == d->person_group && q->person_faction == d->person_faction;
	case LF_QUEST_RESOURCE_ITEM:
		if ((q->item_kind == LF_QUEST_ITEM_GOLD) != (d->item_kind == LF_QUEST_ITEM_GOLD))
			return FALSE;
		if (q->item_kind == LF_QUEST_ITEM_GOLD)
			return TRUE;
		return q->item_group == d->item_group && q->item_subgroup == d->item_subgroup;
	case LF_QUEST_RESOURCE_FOE:
		return q->foe_type == d->foe_type && q->foe_count == d->foe_count;
	case LF_QUEST_RESOURCE_CLOCK:
		/* bit 0 ("set the task on expiry") is one Template leaves out */
		return (q->clock_flags & ~1u) == (d->clock_flags & ~1u) && q->clock_type == d->clock_type &&
		       q->clock_min_seconds == d->clock_min_seconds &&
		       q->clock_max_seconds == d->clock_max_seconds;
	default:
		return FALSE;
	}
}

static gchar *
describe_resource(const LfQuestResource *r)
{
	switch (r->kind) {
	case LF_QUEST_RESOURCE_PLACE:
		return g_strdup_printf("%s scope %d p1 0x%x p2 %d", r->name, r->place_scope,
		                       (guint)r->place_p1, r->place_p2);
	case LF_QUEST_RESOURCE_PERSON:
		return g_strdup_printf("%s group %d faction %d", r->name, r->person_group, r->person_faction);
	case LF_QUEST_RESOURCE_ITEM:
		return g_strdup_printf("%s kind %d group %d subgroup %d", r->name, r->item_kind,
		                       r->item_group, r->item_subgroup);
	case LF_QUEST_RESOURCE_FOE:
		return g_strdup_printf("%s type %d count %d", r->name, r->foe_type, r->foe_count);
	default:
		return g_strdup_printf("%s flags 0x%x type %u %d..%ds", r->name, r->clock_flags,
		                       r->clock_type, r->clock_min_seconds, r->clock_max_seconds);
	}
}

/*
 * Pairs each text resource of @kind with a classic one: first by the
 * symbol hash the classic record stores, then by position among the
 * still unpaired ones (Template prints records in file order).
 */
static void
compare_resources(
	Report              *report,
	const gchar         *name,
	LfQbnFile           *file,
	LfQuest             *qbn,
	LfQuest             *dfu,
	LfQuestResourceKind  kind
){
	g_autoptr(GArray) rq = NULL;
	g_autoptr(GArray) rd = NULL;
	g_autofree gint *pair = NULL;
	g_autofree gboolean *taken = NULL;
	guint next;
	guint i;
	guint j;

	rq = resources_of(qbn, kind);
	rd = resources_of(dfu, kind);
	pair = g_new(gint, rd->len + 1);
	taken = g_new0(gboolean, rq->len + 1);
	for (i = 0; i < rd->len; i++) {
		const LfQuestResource *d;

		d = lf_quest_get_resource(dfu, g_array_index(rd, guint, i));
		pair[i] = -1;
		for (j = 0; j < rq->len; j++) {
			const LfQuestResource *q;

			q = lf_quest_get_resource(qbn, g_array_index(rq, guint, j));
			if (!taken[j] &&
			    lf_qbn_file_get_record_hash(file, section_of(kind), (guint)q->qbn_record) == d->hash) {
				pair[i] = (gint)j;
				taken[j] = TRUE;
				report->resource_by_hash[kind]++;
				break;
			}
		}
	}
	next = 0;
	for (i = 0; i < rd->len; i++) {
		if (pair[i] >= 0)
			continue;
		while (next < rq->len && taken[next])
			next++;
		if (next >= rq->len) {
			report->resource_unmatched[kind]++;
			continue;
		}
		pair[i] = (gint)next;
		taken[next] = TRUE;
		report->resource_by_position[kind]++;
	}
	for (i = 0; i < rd->len; i++) {
		const LfQuestResource *q;
		const LfQuestResource *d;

		if (pair[i] < 0)
			continue;
		q = lf_quest_get_resource(qbn, g_array_index(rq, guint, pair[i]));
		d = lf_quest_get_resource(dfu, g_array_index(rd, guint, i));
		if (same_resource(q, d)) {
			report->resource_equal[kind]++;
		} else {
			g_autofree gchar *dq = NULL;
			g_autofree gchar *dd = NULL;

			dq = describe_resource(q);
			dd = describe_resource(d);
			example(report, "%s: QBN %s / text %s", name, dq, dd);
		}
	}
}

/* sorted op list of one task, as a comparable string */
static gchar *
task_signature(
	LfQuest *quest,
	guint    task
){
	g_autoptr(GPtrArray) ops = NULL;
	guint i;

	ops = g_ptr_array_new();
	for (i = 0; i < lf_quest_get_task_action_count(quest, task); i++)
		g_ptr_array_add(ops, (gpointer)lf_quest_op_get_name(lf_quest_get_task_action(quest, task, i)->op));
	g_ptr_array_sort_values(ops, (GCompareFunc)g_strcmp0);
	g_ptr_array_add(ops, NULL);
	return g_strjoinv(",", (gchar **)ops->pdata);
}

/* "S.05" -> 5, else -1 */
static gint
template_state(const gchar *name)
{
	gchar *end;
	gint64 value;

	if (name[0] != 'S' || name[1] != '.')
		return -1;
	value = g_ascii_strtoll(name + 2, &end, 10);
	return *end == '\0' ? (gint)value : -1;
}

/*
 * Pairs every text task with a classic task: the start-up tasks; then
 * the classic state whose stored hash is the text symbol's; then
 * Template's S.NN naming; then position among the unpaired ones (both
 * list tasks in state order).  Returns per text task the classic task
 * or -1.
 */
static gint *
pair_tasks(
	Report    *report,
	LfQbnFile *file,
	LfQuest   *qbn,
	LfQuest   *dfu
){
	g_autofree gboolean *taken = NULL;
	gint *pair;
	guint n_q;
	guint n_d;
	guint next;
	guint i;
	guint j;

	n_q = lf_quest_get_task_count(qbn);
	n_d = lf_quest_get_task_count(dfu);
	pair = g_new(gint, n_d + 1);
	taken = g_new0(gboolean, n_q + 1);
	for (i = 0; i < n_d; i++) {
		const LfQuestTask *d;

		d = lf_quest_get_task(dfu, i);
		pair[i] = -1;
		if (d->kind == LF_QUEST_TASK_HEADLESS || d->kind == LF_QUEST_TASK_PERSIST_UNTIL) {
			gint h;

			h = lf_quest_get_headless_task(qbn);
			if (d->kind == LF_QUEST_TASK_HEADLESS && h >= 0 && !taken[h]) {
				pair[i] = h;
				taken[h] = TRUE;
				report->tasks_by_hash++;
			}
			continue;
		}
		for (j = 0; j < n_q; j++) {
			const LfQuestTask *q;

			q = lf_quest_get_task(qbn, j);
			if (!taken[j] && q->qbn_state >= 0 &&
			    lf_qbn_file_get_record_hash(file, LF_QBN_SECTION_STATE, (guint)q->qbn_state) == d->hash) {
				pair[i] = (gint)j;
				taken[j] = TRUE;
				report->tasks_by_hash++;
				break;
			}
		}
		if (pair[i] >= 0)
			continue;
		for (j = 0; j < n_q && template_state(d->name) >= 0; j++) {
			if (!taken[j] && lf_quest_get_task(qbn, j)->qbn_state == template_state(d->name)) {
				pair[i] = (gint)j;
				taken[j] = TRUE;
				report->tasks_by_template_name++;
				break;
			}
		}
	}
	next = 0;
	for (i = 0; i < n_d; i++) {
		LfQuestTaskKind kind;

		kind = lf_quest_get_task(dfu, i)->kind;
		if (pair[i] >= 0 || kind == LF_QUEST_TASK_HEADLESS || kind == LF_QUEST_TASK_PERSIST_UNTIL)
			continue;
		while (next < n_q && taken[next])
			next++;
		if (next >= n_q)
			break;
		pair[i] = (gint)next;
		taken[next] = TRUE;
		report->tasks_by_position++;
	}
	return pair;
}

static void
compare_quest(
	Report      *report,
	const gchar *name,
	LfQbnFile   *file,
	LfQuest     *qbn,
	LfQuest     *dfu
){
	g_autofree gint *pair = NULL;
	guint counts_q[LF_QUEST_OP_COUNT];
	guint counts_d[LF_QUEST_OP_COUNT];
	guint kinds_q[LF_QUEST_TASK_GLOBAL_VAR + 1];
	guint kinds_d[LF_QUEST_TASK_GLOBAL_VAR + 1];
	gboolean resources_equal;
	gboolean ops_equal;
	guint kind;
	guint i;

	report->quests++;
	report->qbn_warnings += g_strv_length((gchar **)lf_quest_get_warnings(qbn));

	/* resources: counts per kind, then attributes of paired records */
	resources_equal = TRUE;
	for (kind = 0; kind <= LF_QUEST_RESOURCE_CLOCK; kind++) {
		if (lf_quest_count_resources(qbn, (LfQuestResourceKind)kind) !=
		    lf_quest_count_resources(dfu, (LfQuestResourceKind)kind))
			resources_equal = FALSE;
		compare_resources(report, name, file, qbn, dfu, (LfQuestResourceKind)kind);
	}
	if (resources_equal)
		report->resource_counts_equal++;

	/* tasks: count, kinds, per-task opcode multisets of paired tasks */
	if (lf_quest_get_task_count(qbn) == lf_quest_get_task_count(dfu))
		report->task_counts_equal++;
	memset(kinds_q, 0, sizeof(kinds_q));
	memset(kinds_d, 0, sizeof(kinds_d));
	for (i = 0; i < lf_quest_get_task_count(qbn); i++)
		kinds_q[lf_quest_get_task(qbn, i)->kind]++;
	for (i = 0; i < lf_quest_get_task_count(dfu); i++)
		kinds_d[lf_quest_get_task(dfu, i)->kind]++;
	if (memcmp(kinds_q, kinds_d, sizeof(kinds_q)) == 0)
		report->task_kinds_equal++;
	pair = pair_tasks(report, file, qbn, dfu);
	for (i = 0; i < lf_quest_get_task_count(dfu); i++) {
		g_autofree gchar *sig_q = NULL;
		g_autofree gchar *sig_d = NULL;

		report->tasks_total++;
		if (pair[i] < 0)
			continue;
		sig_q = task_signature(qbn, (guint)pair[i]);
		sig_d = task_signature(dfu, i);
		if (g_strcmp0(sig_q, sig_d) == 0)
			report->task_ops_equal++;
		else
			example(report, "%s: task %s / %s: QBN [%s] text [%s]", name,
			        lf_quest_get_task(qbn, (guint)pair[i])->name,
			        lf_quest_get_task(dfu, i)->name, sig_q, sig_d);
	}

	/* whole-quest opcode multisets */
	memset(counts_q, 0, sizeof(counts_q));
	memset(counts_d, 0, sizeof(counts_d));
	for (i = 0; i < lf_quest_get_action_count(qbn); i++)
		counts_q[lf_quest_get_action(qbn, i)->op]++;
	for (i = 0; i < lf_quest_get_action_count(dfu); i++)
		counts_d[lf_quest_get_action(dfu, i)->op]++;
	ops_equal = TRUE;
	for (i = 0; i < LF_QUEST_OP_COUNT; i++) {
		gint delta;

		delta = (gint)counts_d[i] - (gint)counts_q[i];
		report->op_delta[i] += delta;
		report->op_abs[i] += (guint64)ABS(delta);
		if (delta != 0)
			ops_equal = FALSE;
	}
	if (ops_equal)
		report->op_multiset_equal++;
}

/*
 * QBN IR against text IR for every quest in both sources.  The result
 * is a report: Daggerfall Unity edited a number of its scripts (added
 * tasks, removed broken actions, renamed symbols), so differences are
 * expected and listed rather than failed.  The test fails only when a
 * quest fails to build in either front end.
 */
static void
test_differential(void)
{
	g_autoptr(LfQuestDfuTables) tables = NULL;
	g_autoptr(GPtrArray) qbn_names = NULL;
	g_autofree gchar *quests = NULL;
	Report report;
	guint i;

	if (require_arena2() == NULL || require_dfu() == NULL)
		return;
	tables = load_tables();
	quests = lf_quest_dfu_find_quests_dir(dfu_quests);
	qbn_names = list_stems(arena2, ".QBN");
	memset(&report, 0, sizeof(report));
	report.examples = g_ptr_array_new_with_free_func(g_free);

	for (i = 0; i < qbn_names->len; i++) {
		const gchar *name;
		g_autoptr(LfQuest) qbn = NULL;
		g_autoptr(LfQuest) dfu = NULL;
		g_autoptr(LfQbnFile) file = NULL;
		g_autofree gchar *file_name = NULL;
		g_autofree gchar *path = NULL;
		g_autoptr(GError) error = NULL;

		name = (const gchar *)g_ptr_array_index(qbn_names, i);
		dfu = load_dfu(tables, name, NULL);
		if (dfu == NULL)
			continue;
		qbn = load_qbn(name);
		file_name = g_strconcat(name, ".QBN", NULL);
		path = lf_fs_find_child_ci(arena2, file_name);
		file = lf_qbn_file_new_from_file(path, &error);
		g_assert_no_error(error);
		compare_quest(&report, name, file, qbn, dfu);
	}
	g_assert_cmpuint(report.quests, >, 0);

	g_print("differential: %u quests in both sources; %u classic records dropped (none references)\n",
	        report.quests, report.qbn_warnings);
	g_print("  resource counts per kind equal: %u quests\n", report.resource_counts_equal);
	for (i = 0; i <= LF_QUEST_RESOURCE_CLOCK; i++)
		g_print("  %-7s paired by hash %u, by position %u, unpaired %u; attributes equal %u of %u\n",
		        lf_enum_to_nick(LF_TYPE_QUEST_RESOURCE_KIND, (gint)i),
		        report.resource_by_hash[i], report.resource_by_position[i],
		        report.resource_unmatched[i], report.resource_equal[i],
		        report.resource_by_hash[i] + report.resource_by_position[i]);
	g_print("  task counts equal: %u quests; task kind histograms equal: %u quests\n",
	        report.task_counts_equal, report.task_kinds_equal);
	g_print("  text tasks: %u; paired by hash %u, by S.NN %u, by position %u; same opcode multiset %u\n",
	        report.tasks_total, report.tasks_by_hash, report.tasks_by_template_name,
	        report.tasks_by_position, report.task_ops_equal);
	g_print("  whole-quest opcode multisets equal: %u quests\n", report.op_multiset_equal);
	g_print("  per opcode: text minus classic (summed), and summed |difference|:\n");
	for (i = 0; i < LF_QUEST_OP_COUNT; i++) {
		if (report.op_abs[i] != 0)
			g_print("    %-28s %+5" G_GINT64_FORMAT " %5" G_GUINT64_FORMAT "\n",
			        lf_quest_op_get_name((LfQuestOp)i), report.op_delta[i], report.op_abs[i]);
	}
	g_print("  first differences:\n");
	for (i = 0; i < report.examples->len; i++)
		g_print("    %s\n", (const gchar *)g_ptr_array_index(report.examples, i));
	g_ptr_array_unref(report.examples);
}

/* --- running --- */

/*
 * A permissive world for the smoke run: every place binds to its own
 * site, the player is everywhere, carries every item and every spawn
 * succeeds, so as many tasks as possible are reached.
 */
#define SMOKE_TYPE_WORLD (smoke_world_get_type())
G_DECLARE_FINAL_TYPE(SmokeWorld, smoke_world, SMOKE, WORLD, GObject)

struct _SmokeWorld {
	GObject  parent_instance;
	guint64  time;
	guint    messages;
	guint    spawns;
};

static void smoke_world_iface_init(LfQuestWorldInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(SmokeWorld, smoke_world, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_QUEST_WORLD, smoke_world_iface_init))

static void
smoke_world_class_init(SmokeWorldClass *klass)
{
	(void)klass;
}

static void
smoke_world_init(SmokeWorld *self)
{
	self->time = 100 * 86400 + 12 * 3600;
}

static guint64
smoke_time(LfQuestWorld *world)
{
	return SMOKE_WORLD(world)->time;
}

static gboolean
smoke_bind(
	LfQuestWorld    *world,
	LfQuest         *quest,
	guint64          uid,
	guint            resource,
	LfQuestBinding  *binding,
	GError         **error
){
	(void)world;
	(void)uid;
	(void)error;
	if (lf_quest_get_resource(quest, resource)->kind == LF_QUEST_RESOURCE_PLACE) {
		binding->site_kind = LF_QUEST_SITE_BUILDING;
		binding->map_x = (gint)resource;
		binding->map_y = 0;
	}
	return TRUE;
}

static gboolean
smoke_at(
	LfQuestWorld         *world,
	const LfQuestBinding *site
){
	(void)world;
	(void)site;
	return TRUE;
}

static gboolean
smoke_has(
	LfQuestWorld *world,
	LfQuest      *quest,
	guint64       uid,
	guint         item
){
	(void)world;
	(void)quest;
	(void)uid;
	(void)item;
	return TRUE;
}

static gint
smoke_spawn(
	LfQuestWorld *world,
	LfQuest      *quest,
	guint64       uid,
	guint         foe,
	gint          count,
	gboolean      send
){
	(void)quest;
	(void)uid;
	(void)foe;
	(void)send;
	SMOKE_WORLD(world)->spawns++;
	return count;
}

static void
smoke_message(
	LfQuestWorld        *world,
	LfQuest             *quest,
	guint64              uid,
	LfQuestMessageKind   kind,
	guint                message,
	const gchar * const *lines
){
	(void)quest;
	(void)uid;
	(void)kind;
	(void)message;
	(void)lines;
	SMOKE_WORLD(world)->messages++;
}

static void
smoke_world_iface_init(LfQuestWorldInterface *iface)
{
	iface->get_time = smoke_time;
	iface->bind_resource = smoke_bind;
	iface->is_player_at = smoke_at;
	iface->player_has_item = smoke_has;
	iface->spawn_foe = smoke_spawn;
	iface->show_message = smoke_message;
}

static LfQuest *
smoke_loader(
	LfQuestMachine  *machine,
	const gchar     *name,
	gpointer         user_data,
	GError         **error
){
	(void)machine;
	(void)user_data;
	return lf_quest_new_from_arena2(arena2, name, error);
}

/*
 * Every classic quest for 200 ticks, an hour of game time each, with
 * every person, item and foe clicked, killed and injured each tick and
 * every prompt answered "yes": nothing may crash or warn, and the
 * report shows how far the quests get.
 */
static void
test_run(void)
{
	g_autoptr(GPtrArray) names = NULL;
	guint ended;
	guint succeeded;
	guint messages;
	guint i;

	if (require_arena2() == NULL)
		return;
	names = list_stems(arena2, ".QBN");
	ended = succeeded = messages = 0;
	for (i = 0; i < names->len; i++) {
		g_autoptr(SmokeWorld) world = NULL;
		g_autoptr(LfQuestMachine) machine = NULL;
		g_autoptr(LfQuest) quest = NULL;
		g_autoptr(GError) error = NULL;
		g_autoptr(GVariant) state = NULL;
		const gchar *name;
		guint64 uid;
		guint tick;

		name = (const gchar *)g_ptr_array_index(names, i);
		world = (SmokeWorld *)g_object_new(SMOKE_TYPE_WORLD, NULL);
		machine = lf_quest_machine_new(LF_QUEST_WORLD(world));
		lf_quest_machine_set_seed(machine, i);
		lf_quest_machine_set_loader(machine, smoke_loader, NULL, NULL);
		quest = load_qbn(name);
		uid = lf_quest_machine_start_quest(machine, quest, &error);
		g_assert_no_error(error);
		for (tick = 0; tick < 200; tick++) {
			guint *prompts;
			guint n_prompts;
			guint p;
			guint r;

			world->time += 3600;
			for (r = 0; r < lf_quest_get_resource_count(quest); r++) {
				LfQuestResourceKind kind;

				kind = lf_quest_get_resource(quest, r)->kind;
				if (tick % 5 == 4 && kind == LF_QUEST_RESOURCE_PERSON)
					lf_quest_machine_click(machine, uid, r);
				if (tick % 7 == 6 && kind == LF_QUEST_RESOURCE_FOE) {
					lf_quest_machine_foe_injured(machine, uid, r);
					lf_quest_machine_foe_killed(machine, uid, r);
				}
				if (tick % 11 == 10 && kind == LF_QUEST_RESOURCE_ITEM) {
					lf_quest_machine_click(machine, uid, r);
					lf_quest_machine_item_used(machine, uid, r);
				}
			}
			prompts = lf_quest_machine_get_pending_prompts(machine, &n_prompts);
			for (p = 0; p < n_prompts; p++)
				lf_quest_machine_answer_prompt(machine, prompts[p], 0);
			g_free(prompts);
			lf_quest_machine_tick(machine);
		}
		/* the state saves and restores whatever the quest did */
		state = lf_quest_machine_save_state(machine);
		g_assert_true(lf_quest_machine_restore_state(machine, state, &error));
		g_assert_no_error(error);
		if (lf_quest_machine_get_status(machine, uid) != LF_QUEST_STATUS_ACTIVE)
			ended++;
		if (lf_quest_machine_get_success(machine, uid))
			succeeded++;
		messages += world->messages;
	}
	g_print("run: %u quests, %u ended within 200 ticks (%u successfully), %u messages shown\n",
	        names->len, ended, succeeded, messages);
}

int
main(
	gint    argc,
	gchar **argv
){
	g_autoptr(LfInstallLocator) locator = NULL;
	g_autoptr(LfInstall) install = NULL;
	g_autofree gchar *fallback = NULL;
	const gchar *env;

	g_test_init(&argc, &argv, NULL);

	locator = lf_install_locator_new();
	install = lf_install_locator_resolve(locator, NULL);
	if (install != NULL)
		arena2 = g_strdup(lf_install_get_arena2_path(install));
	else
		g_printerr("# no Daggerfall data found; the classic cases are skipped\n");

	/* $LIBREFALL_DFU_QUESTS, else the developer checkout when present */
	env = g_getenv("LIBREFALL_DFU_QUESTS");
	fallback = g_build_filename(g_get_home_dir(), DEFAULT_DFU_QUESTS, NULL);
	if (env != NULL && env[0] != '\0')
		dfu_quests = g_strdup(env);
	else if (g_file_test(fallback, G_FILE_TEST_IS_DIR))
		dfu_quests = g_strdup(fallback);
	if (dfu_quests != NULL) {
		g_autofree gchar *tables = NULL;

		tables = lf_quest_dfu_find_tables_dir(dfu_quests);
		if (tables == NULL) {
			g_printerr("# %s has no Tables beside its Quests; the text cases are skipped\n",
			           dfu_quests);
			g_clear_pointer(&dfu_quests, g_free);
		}
	}

	g_test_add_func("/arena2/quests/qbn-ir", test_qbn_ir);
	g_test_add_func("/arena2/quests/dfu-ir", test_dfu_ir);
	g_test_add_func("/arena2/quests/differential", test_differential);
	g_test_add_func("/arena2/quests/run", test_run);
	return g_test_run();
}
