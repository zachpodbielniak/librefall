/*
 * lf-quest-qbn.c - the classic front end: QBN/QRC to the quest IR
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Three passes over a decoded QBN (lf-qbn-file.h):
 *
 *   1. names: every hashed record gets a name from the debug symbol
 *      table, else from a QRC macro with the same hash, else a
 *      Template-style default (S.NN for states, I.NN items, P.NN
 *      persons, L.NN places, F.NN foes; a clock takes its state's
 *      name since both share one symbol);
 *   2. declarations: resources in section order (items, persons,
 *      places, clocks, foes), the headless start-up task when any
 *      action's first argument is "none", then one task per state;
 *   3. actions in record order, each mapped to its IR opcode with the
 *      classic arguments reordered into the IR schema
 *      (docs/quests/opcodes.org lists every mapping).
 *
 * Nothing here is ported; the opcode meanings are the ones established
 * in docs/formats/qbn.org.
 */

#include "librefall.h"
#include "quest/lf-quest-qbn.h"

#include <string.h>

/* the classic Person group of an individual at home (see the persons loop) */
#define QBN_PERSON_GROUP_INDIVIDUAL_AT_HOME (-8)

/* conversion state shared by the passes */
typedef struct {
	LfQuest     *quest;
	LfQbnFile   *qbn;
	LfQrcFile   *qrc;
	GHashTable  *qrc_names;     /* hash -> bare name from QRC macros */
	gint        *item_map;      /* QBN record -> IR resource */
	gint        *person_map;
	gint        *place_map;
	gint        *clock_map;
	gint        *foe_map;
	gint        *state_map;     /* QBN state -> IR task */
	gint         headless;      /* IR task of the start-up actions, -1 */

	/* scratch states (see version_state()): the IR task a state stands
	 * for at the record being converted, whether a condition defined it
	 * and whether another record read it since, and its version count */
	gint        *cur_task;
	gboolean    *defined;
	gboolean    *read_since;
	guint       *versions;

	/* records owned by "not state" (see negated_owner_task()): the
	 * persist-until task and the clearing task of each state, -1 none */
	gint        *until_task;
	gint        *clear_task;
} QbnCtx;

/* --- QRC text --- */

/* appends @line (taking it) to @lines with an optional "<ce>" prefix */
static void
flush_line(
	GPtrArray *lines,
	GString   *line,
	gboolean   centred
){
	if (centred)
		g_ptr_array_add(lines, g_strconcat("<ce>", line->str, NULL));
	else
		g_ptr_array_add(lines, g_strdup(line->str));
	g_string_truncate(line, 0);
}

/*
 * TEXT.RSC codes end lines (0x00 new line, 0xfc left, 0xfd centre),
 * separate alternatives (0xff) or break pages (0xf6, treated as a line
 * end); text runs concatenate.  Font and position codes carry no text
 * and are dropped.  A trailing partial line is kept.
 */
gchar **
lf_quest_qrc_message_lines(
	LfQrcFile  *qrc,
	guint       index,
	GError    **error
){
	g_autoptr(GPtrArray) tokens = NULL;
	g_autoptr(GPtrArray) lines = NULL;
	g_autoptr(GString) line = NULL;
	guint i;

	g_return_val_if_fail(LF_IS_QRC_FILE(qrc), NULL);

	tokens = lf_qrc_file_get_tokens(qrc, index, error);
	if (tokens == NULL)
		return NULL;

	lines = g_ptr_array_new_with_free_func(g_free);
	line = g_string_new(NULL);
	for (i = 0; i < tokens->len; i++) {
		const LfTextToken *token;

		token = (const LfTextToken *)g_ptr_array_index(tokens, i);
		switch (token->type) {
		case LF_TEXT_TOKEN_TEXT:
			if (token->text != NULL)
				g_string_append(line, token->text);
			break;
		case LF_TEXT_TOKEN_NEW_LINE:
		case LF_TEXT_TOKEN_JUSTIFY_LEFT:
		case LF_TEXT_TOKEN_END_OF_PAGE:
			flush_line(lines, line, FALSE);
			break;
		case LF_TEXT_TOKEN_JUSTIFY_CENTER:
			flush_line(lines, line, TRUE);
			break;
		case LF_TEXT_TOKEN_SUBRECORD_SEPARATOR:
			if (line->len > 0)
				flush_line(lines, line, FALSE);
			g_ptr_array_add(lines, g_strdup("<--->"));
			break;
		default:
			break;
		}
	}
	if (line->len > 0)
		flush_line(lines, line, FALSE);
	g_ptr_array_add(lines, NULL);
	return (gchar **)g_ptr_array_free(g_steal_pointer(&lines), FALSE);
}

/* --- pass 1: names --- */

/* every "_name_" macro of every QRC message, keyed by its hash */
static GHashTable *
collect_qrc_names(LfQrcFile *qrc)
{
	GHashTable *names;
	guint i;

	names = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
	if (qrc == NULL)
		return names;
	for (i = 0; i < lf_qrc_file_get_record_count(qrc); i++) {
		g_auto(GStrv) variables = NULL;
		guint v;

		variables = lf_qrc_file_get_variables(qrc, i);
		for (v = 0; variables != NULL && variables[v] != NULL; v++) {
			guint32 hash;

			hash = lf_qbn_hash_symbol(variables[v]);
			if (!g_hash_table_contains(names, GUINT_TO_POINTER(hash)))
				g_hash_table_insert(names, GUINT_TO_POINTER(hash),
				                    g_strdup(variables[v]));
		}
	}
	return names;
}

/*
 * The name of record @index of @section: the symbol table, else a QRC
 * macro with the record's hash, else @prefix.NN.
 */
static gchar *
record_name(
	QbnCtx       *c,
	LfQbnSection  section,
	guint         index,
	const gchar  *prefix
){
	const gchar *name;
	guint32 hash;

	name = lf_qbn_file_get_symbol_name(c->qbn, section, index);
	if (name != NULL && name[0] != '\0')
		return g_strdup(name);
	hash = lf_qbn_file_get_record_hash(c->qbn, section, index);
	name = (const gchar *)g_hash_table_lookup(c->qrc_names, GUINT_TO_POINTER(hash));
	if (name != NULL)
		return g_strdup(name);
	return g_strdup_printf("%s.%02u", prefix, index);
}

/* the name of the state sharing a clock's hash, or NULL */
static gchar *
clock_state_name(
	QbnCtx *c,
	guint   clock
){
	gint state;

	state = lf_qbn_file_find_hash(c->qbn, LF_QBN_SECTION_STATE,
	                              lf_qbn_file_get_record_hash(c->qbn, LF_QBN_SECTION_CLOCK, clock));
	if (state < 0)
		return NULL;
	return record_name(c, LF_QBN_SECTION_STATE, (guint)state, "S");
}

/*
 * Adds @resource under @name, falling back to "name#N" when another
 * resource already uses the name (two records may share a hash).
 */
static gint
add_named_resource(
	QbnCtx           *c,
	LfQuestResource  *resource,
	const gchar      *name,
	GError          **error
){
	g_autofree gchar *unique = NULL;
	guint n;

	unique = g_strdup(name);
	for (n = 2; lf_quest_find_resource(c->quest, unique) >= 0; n++) {
		g_free(unique);
		unique = g_strdup_printf("%s#%u", name, n);
	}
	resource->name = unique;
	return lf_quest_add_resource(c->quest, resource, error);
}

/* --- pass 2: declarations --- */

static gint
qbn_word(guint16 value)
{
	return value == 0xffff ? -1 : (gint)value;
}

static gboolean
declare_resources(
	QbnCtx  *c,
	GError **error
){
	guint n;
	guint i;

	/* items: kind 0 item, 1 commodity, 2 gold (group/subgroup = max/min), 3 once */
	n = lf_qbn_file_get_section_count(c->qbn, LF_QBN_SECTION_ITEM);
	c->item_map = g_new0(gint, n + 1);
	for (i = 0; i < n; i++) {
		const LfQbnItem *item;
		LfQuestResource r;
		g_autofree gchar *name = NULL;

		item = lf_qbn_file_get_item(c->qbn, i);
		lf_quest_resource_init(&r, LF_QUEST_RESOURCE_ITEM, NULL);
		switch (item->kind) {
		case 1:  r.item_kind = LF_QUEST_ITEM_COMMODITY; break;
		case 2:  r.item_kind = LF_QUEST_ITEM_GOLD; break;
		case 3:  r.item_kind = LF_QUEST_ITEM_ONCE; break;
		default: r.item_kind = LF_QUEST_ITEM_ITEM; break;
		}
		if (r.item_kind == LF_QUEST_ITEM_GOLD) {
			r.gold_max = qbn_word(item->group);
			r.gold_min = qbn_word(item->subgroup);
		} else {
			r.item_group = qbn_word(item->group);
			r.item_subgroup = qbn_word(item->subgroup);
		}
		r.info_message = item->info_message;
		r.used_message = item->used_message;
		r.qbn_record = (gint)i;
		name = record_name(c, LF_QBN_SECTION_ITEM, i, "I");
		c->item_map[i] = add_named_resource(c, &r, name, error);
		if (c->item_map[i] < 0)
			return FALSE;
	}

	/* persons: group/faction kept in the classic encoding */
	n = lf_qbn_file_get_section_count(c->qbn, LF_QBN_SECTION_PERSON);
	c->person_map = g_new0(gint, n + 1);
	for (i = 0; i < n; i++) {
		const LfQbnPerson *person;
		LfQuestResource r;
		g_autofree gchar *name = NULL;

		person = lf_qbn_file_get_person(c->qbn, i);
		lf_quest_resource_init(&r, LF_QUEST_RESOURCE_PERSON, NULL);
		r.person_group = person->group;
		r.person_faction = (gint)person->faction;
		/* group -8 carries an individual's FACTION.TXT id (always >= 100
		 * in the classic files): the individual at home, which Daggerfall
		 * Unity's decompiled quests write "named Prince_Lhotun atHome".
		 * Read as a social group it bound a random stranger, and every
		 * ruler of the main quest went missing. */
		if (person->group == QBN_PERSON_GROUP_INDIVIDUAL_AT_HOME) {
			r.person_group = LF_QUEST_PERSON_GROUP_FACTION;
			r.person_at_home = TRUE;
		}
		r.person_face = person->face != 0 ? (gint)person->face : -1;
		switch (person->locality) {
		case 0:  r.person_locality = LF_QUEST_LOCALITY_LOCAL; break;
		case 1:  r.person_locality = LF_QUEST_LOCALITY_REMOTE; break;
		default: r.person_locality = LF_QUEST_LOCALITY_ANY; break;
		}
		r.info_message = person->info_message;
		r.rumors_message = person->rumors_message;
		r.qbn_record = (gint)i;
		name = record_name(c, LF_QBN_SECTION_PERSON, i, "P");
		c->person_map[i] = add_named_resource(c, &r, name, error);
		if (c->person_map[i] < 0)
			return FALSE;
	}

	/* places: scope and the three Quests-Places columns */
	n = lf_qbn_file_get_section_count(c->qbn, LF_QBN_SECTION_PLACE);
	c->place_map = g_new0(gint, n + 1);
	for (i = 0; i < n; i++) {
		const LfQbnPlace *place;
		LfQuestResource r;
		g_autofree gchar *name = NULL;

		place = lf_qbn_file_get_place(c->qbn, i);
		lf_quest_resource_init(&r, LF_QUEST_RESOURCE_PLACE, NULL);
		switch (place->scope) {
		case 0:  r.place_scope = LF_QUEST_PLACE_FIXED; break;
		case 1:  r.place_scope = LF_QUEST_PLACE_LOCAL; break;
		default: r.place_scope = LF_QUEST_PLACE_REMOTE; break;
		}
		r.place_p1 = (gint)place->p1;
		r.place_p2 = place->p2;
		r.place_p3 = place->p3;
		r.info_message = place->info_message;
		r.rumors_message = place->rumors_message;
		r.qbn_record = (gint)i;
		name = record_name(c, LF_QBN_SECTION_PLACE, i, "L");
		c->place_map[i] = add_named_resource(c, &r, name, error);
		if (c->place_map[i] < 0)
			return FALSE;
	}

	/* clocks: durations in seconds; flags and type kept */
	n = lf_qbn_file_get_section_count(c->qbn, LF_QBN_SECTION_CLOCK);
	c->clock_map = g_new0(gint, n + 1);
	for (i = 0; i < n; i++) {
		const LfQbnClock *clock;
		LfQuestResource r;
		g_autofree gchar *name = NULL;

		clock = lf_qbn_file_get_clock(c->qbn, i);
		lf_quest_resource_init(&r, LF_QUEST_RESOURCE_CLOCK, NULL);
		r.clock_flags = clock->flags;
		r.clock_type = clock->type;
		r.clock_n_values = 2;
		r.clock_min_seconds = clock->min_minutes * 60;
		r.clock_max_seconds = clock->max_minutes * 60;
		r.qbn_record = (gint)i;
		name = lf_qbn_file_get_symbol_name(c->qbn, LF_QBN_SECTION_CLOCK, i) != NULL
			? g_strdup(lf_qbn_file_get_symbol_name(c->qbn, LF_QBN_SECTION_CLOCK, i))
			: clock_state_name(c, i);
		if (name == NULL)
			name = record_name(c, LF_QBN_SECTION_CLOCK, i, "S");
		c->clock_map[i] = add_named_resource(c, &r, name, error);
		if (c->clock_map[i] < 0)
			return FALSE;
	}

	/* foes */
	n = lf_qbn_file_get_section_count(c->qbn, LF_QBN_SECTION_FOE);
	c->foe_map = g_new0(gint, n + 1);
	for (i = 0; i < n; i++) {
		const LfQbnFoe *foe;
		LfQuestResource r;
		g_autofree gchar *name = NULL;

		foe = lf_qbn_file_get_foe(c->qbn, i);
		lf_quest_resource_init(&r, LF_QUEST_RESOURCE_FOE, NULL);
		r.foe_type = (gint)foe->foe_type;
		r.foe_count = foe->count > 0 ? (gint)foe->count : 1;
		r.qbn_record = (gint)i;
		name = record_name(c, LF_QBN_SECTION_FOE, i, "F");
		c->foe_map[i] = add_named_resource(c, &r, name, error);
		if (c->foe_map[i] < 0)
			return FALSE;
	}
	return TRUE;
}

/* TRUE when some action's first argument is "none" (start-up records) */
static gboolean
has_startup_actions(LfQbnFile *qbn)
{
	guint n;
	guint i;

	n = lf_qbn_file_get_section_count(qbn, LF_QBN_SECTION_ACTION);
	for (i = 0; i < n; i++) {
		const LfQbnAction *action;

		action = lf_qbn_file_get_action(qbn, i);
		if (action->args[0].kind != LF_QBN_ARG_STATE || action->args[0].index < 0)
			return TRUE;
	}
	return FALSE;
}

/* TRUE when an action record hangs off @state */
static gboolean
state_has_actions(
	LfQbnFile *qbn,
	guint      state
){
	guint n;
	guint i;

	n = lf_qbn_file_get_section_count(qbn, LF_QBN_SECTION_ACTION);
	for (i = 0; i < n; i++) {
		const LfQbnAction *action;

		action = lf_qbn_file_get_action(qbn, i);
		if (action->args[0].kind == LF_QBN_ARG_STATE && action->args[0].index == (gint)state)
			return TRUE;
	}
	return FALSE;
}

static gboolean
declare_tasks(
	QbnCtx  *c,
	GError **error
){
	guint n;
	guint i;

	c->headless = -1;
	if (has_startup_actions(c->qbn)) {
		g_autofree gchar *name = NULL;
		guint k;

		/* the start-up task has no classic symbol; avoid state names */
		name = g_strdup("startup");
		for (k = 2; lf_qbn_file_find_hash(c->qbn, LF_QBN_SECTION_STATE,
		                                  lf_qbn_hash_symbol(name)) >= 0; k++) {
			g_free(name);
			name = g_strdup_printf("startup%u", k);
		}
		c->headless = lf_quest_add_task(c->quest, name, LF_QUEST_TASK_HEADLESS, -1, error);
		if (c->headless < 0)
			return FALSE;
	}

	n = lf_qbn_file_get_section_count(c->qbn, LF_QBN_SECTION_STATE);
	c->state_map = g_new0(gint, n + 1);
	for (i = 0; i < n; i++) {
		const LfQbnState *state;
		g_autofree gchar *name = NULL;
		LfQuestTaskKind kind;
		gint global;

		state = lf_qbn_file_get_state(c->qbn, i);
		name = record_name(c, LF_QBN_SECTION_STATE, i, "S");
		if (state->global && state->global_index < LF_QUEST_GLOBAL_VAR_COUNT) {
			kind = LF_QUEST_TASK_GLOBAL_VAR;
			global = (gint)state->global_index;
		} else {
			kind = state_has_actions(c->qbn, i) ? LF_QUEST_TASK_STANDARD
			                                    : LF_QUEST_TASK_VARIABLE;
			global = -1;
		}
		/* duplicate hashes are possible in principle: keep names unique */
		if (lf_quest_find_task(c->quest, name) >= 0) {
			gchar *unique;

			unique = g_strdup_printf("%s#%u", name, i);
			g_free(name);
			name = unique;
		}
		c->state_map[i] = lf_quest_add_task(c->quest, name, kind, global, error);
		if (c->state_map[i] < 0)
			return FALSE;
		lf_quest_set_task_qbn_state(c->quest, (guint)c->state_map[i], (gint)i);
	}
	return TRUE;
}

/* --- pass 3: actions --- */

/*
 * Maps a classic reference to an IR argument.  "None" / "end" records
 * and references of another section become absent arguments; callers
 * only pass slots the opcode table types.
 */
static void
ref_arg(
	QbnCtx         *c,
	const LfQbnArg *a,
	LfQuestArg     *out
){
	lf_quest_arg_none(out);
	if (a->index < 0)
		return;
	switch (a->kind) {
	case LF_QBN_ARG_ITEM:
		lf_quest_arg_resource(out, LF_QUEST_ARG_ITEM, (guint)c->item_map[a->index]);
		break;
	case LF_QBN_ARG_PERSON:
		lf_quest_arg_resource(out, LF_QUEST_ARG_PERSON, (guint)c->person_map[a->index]);
		break;
	case LF_QBN_ARG_PLACE:
		lf_quest_arg_resource(out, LF_QUEST_ARG_PLACE, (guint)c->place_map[a->index]);
		break;
	case LF_QBN_ARG_CLOCK:
		lf_quest_arg_resource(out, LF_QUEST_ARG_CLOCK, (guint)c->clock_map[a->index]);
		break;
	case LF_QBN_ARG_FOE:
		lf_quest_arg_resource(out, LF_QUEST_ARG_FOE, (guint)c->foe_map[a->index]);
		break;
	case LF_QBN_ARG_STATE:
		lf_quest_arg_task(out, (guint)c->cur_task[a->index], a->negated ? LF_QUEST_ARG_FLAG_NEGATED : 0);
		break;
	default:
		break;
	}
}

/* a constant argument as an IR integer */
static void
const_arg(
	const LfQbnArg *a,
	LfQuestArg     *out
){
	lf_quest_arg_int(out, a->kind == LF_QBN_ARG_CONSTANT ? (gint64)a->value : -1);
}

/* TRUE when slot @i of @action is a live reference (not none / end) */
static gboolean
live_ref(
	const LfQbnAction *action,
	guint              i
){
	return i < action->n_args &&
	       action->args[i].kind != LF_QBN_ARG_CONSTANT &&
	       action->args[i].kind != LF_QBN_ARG_INVALID &&
	       action->args[i].index >= 0;
}

/*
 * Appends one IR action and records its classic origin.  A record the
 * IR cannot hold (a required reference that is "none" in the shipped
 * data, such as a place-npc without a person) is dropped with a quest
 * warning, as Daggerfall Unity's scripts drop such lines.
 */
static gboolean
emit(
	QbnCtx            *c,
	guint              task,
	LfQuestOp          op,
	guint              message,
	const LfQuestArg  *args,
	guint              n_args,
	const LfQbnAction *action,
	guint              record,
	GError           **error
){
	g_autoptr(GError) local = NULL;
	g_autofree gchar *warning = NULL;
	gint index;

	(void)error;
	index = lf_quest_add_action(c->quest, task, op, message, args, n_args, &local);
	if (index < 0) {
		warning = g_strdup_printf("record %u (opcode 0x%02x) dropped: %s",
		                          record, action->opcode, local->message);
		lf_quest_add_warning(c->quest, warning);
		return TRUE;
	}
	lf_quest_set_action_origin(c->quest, (guint)index, (gint)action->opcode, (gint)record, NULL);
	return TRUE;
}

/* the int value of constant slot @i, -1 when absent */
static gint64
const_value(
	const LfQbnAction *action,
	guint              i
){
	if (i >= action->n_args || action->args[i].kind != LF_QBN_ARG_CONSTANT)
		return -1;
	return (gint64)action->args[i].value;
}

/* the message handling of convert_action(), below */
static gboolean
convert_action_message(
	QbnCtx             *c,
	guint               record,
	const LfQbnAction  *a,
	guint               task,
	guint               message,
	GError            **error
);

/* the per-opcode switch, below */
static gboolean
convert_record(
	QbnCtx             *c,
	guint               record,
	const LfQbnAction  *a,
	guint               task,
	guint               message,
	GError            **error
);

/*
 * The classic opcodes whose message word belongs to the action itself
 * ("saying N", "notify N", "say N", "msg N"); every other opcode's
 * message is a separate "say".
 */
static gboolean
opcode_takes_message(guint opcode)
{
	switch (opcode) {
	case LF_QBN_OP_TOTING_ITEM_AND_CLICKED_NPC:
	case LF_QBN_OP_KILLED_FOE:
	case LF_QBN_OP_CLICKED_ITEM:
	case LF_QBN_OP_DROPPED_ITEM_AT_PLACE:
	case LF_QBN_OP_END_QUEST:
	case LF_QBN_OP_CREATE_FOE:
	case LF_QBN_OP_SEND_FOE:
	case LF_QBN_OP_INJURED_FOE:
	case LF_QBN_OP_GET_ITEM:
	case LF_QBN_OP_CLICKED_NPC:
	case LF_QBN_OP_CLICKED_NPC_GOLD:
	case LF_QBN_OP_TAKE_ITEM:
	case LF_QBN_OP_PC_AT:
	case LF_QBN_OP_SAY:
	case LF_QBN_OP_ADD_FACE:
	case LF_QBN_OP_ADD_FOE_FACE:
	case LF_QBN_OP_ITEM_USED_DO:
	case LF_QBN_OP_GIVE_PC_NOTIFY:
		return TRUE;
	default:
		return FALSE;
	}
}

/*
 * Errata: classic records that Daggerfall Unity's hand-checked scripts
 * moved out of a global variable's state.  S0000015 hangs "when the
 * curse is lifted, Mynisera and the King of Worms are satisfied: start
 * S0000008 and end" on global 1 ("Gothryd got the Totem"), so finishing
 * Lysandus' revenge also told S0000008 and S0000016 that Gothryd had
 * the Totem: every later ending also played Gothryd's.  Daggerfall Unity
 * gives those records a task of their own (_S.13_), and so does this.
 */
static const struct {
	const gchar *quest;
	guint        global;    /* the global variable of the owning state */
	const gchar *task;      /* the task the records move to */
} qbn_errata[] = {
	{ "S0000015", 1, "S.13" },
};

/* the IR task an erratum moves @state's records to, -1 when none */
static gint
errata_task(
	QbnCtx   *c,
	gint      state,
	GError  **error
){
	const LfQbnState *record;
	guint i;
	gint task;

	record = lf_qbn_file_get_state(c->qbn, (guint)state);
	if (record == NULL || !record->global)
		return -1;
	for (i = 0; i < G_N_ELEMENTS(qbn_errata); i++) {
		if (g_ascii_strcasecmp(lf_quest_get_name(c->quest), qbn_errata[i].quest) != 0 ||
		    record->global_index != qbn_errata[i].global)
			continue;
		task = lf_quest_find_task(c->quest, qbn_errata[i].task);
		if (task < 0)
			task = lf_quest_add_task(c->quest, qbn_errata[i].task, LF_QUEST_TASK_STANDARD, -1,
			                         error);
		return task;
	}
	return -1;
}

/*
 * Errata, S0000008: record 104 clears "delivered" (S.41) and "Nulfaga
 * available" (S.40) every tick the Totem is delivered.  Classic runs it
 * after record 101 has read both, so "Nulfaga available" is a one-tick
 * event; tasks run in task order here, the clear came first and S0000016
 * never started.  Daggerfall Unity's script replaces it with
 * _clearnulfaga_ ("when clicked Nulfaga and not delivered: clear"), and
 * so does this: the record is skipped and that task added.
 */
#define S0000008_CLEAR_RECORD (104u)
#define S0000008_NULFAGA_STATE (40)
#define S0000008_DELIVERED_STATE (41)

static gboolean
is_s0000008(QbnCtx *c)
{
	return g_ascii_strcasecmp(lf_quest_get_name(c->quest), "S0000008") == 0 &&
	       lf_qbn_file_get_section_count(c->qbn, LF_QBN_SECTION_STATE) >
	           (guint)S0000008_DELIVERED_STATE &&
	       lf_qbn_file_get_section_count(c->qbn, LF_QBN_SECTION_ACTION) > S0000008_CLEAR_RECORD &&
	       lf_qbn_file_get_action(c->qbn, S0000008_CLEAR_RECORD)->opcode == LF_QBN_OP_CLEAR;
}

/* adds S0000008's "S.41c": when S.40 and not S.41, clear S.40 and itself */
static gboolean
add_s0000008_clear(
	QbnCtx  *c,
	GError **error
){
	LfQuestArg when[2];
	LfQuestArg clear[2];
	gint task;

	task = lf_quest_add_task(c->quest, "S.41c", LF_QUEST_TASK_STANDARD, -1, error);
	if (task < 0)
		return FALSE;
	lf_quest_arg_task(&when[0], (guint)c->cur_task[S0000008_NULFAGA_STATE], 0);
	lf_quest_arg_task(&when[1], (guint)c->cur_task[S0000008_DELIVERED_STATE],
	                  LF_QUEST_ARG_FLAG_NEGATED);
	lf_quest_arg_task(&clear[0], (guint)c->cur_task[S0000008_NULFAGA_STATE], 0);
	lf_quest_arg_task(&clear[1], (guint)task, 0);
	return lf_quest_add_action(c->quest, (guint)task, LF_QUEST_OP_WHEN_TASK, 0, when, 2, error) >= 0 &&
	       lf_quest_add_action(c->quest, (guint)task, LF_QUEST_OP_CLEAR_TASK, 0, clear, 2, error) >= 0;
}

/* the classic opcodes that are conditions of their owning state */
static gboolean
opcode_is_condition(guint opcode)
{
	switch (opcode) {
	case LF_QBN_OP_TOTING_ITEM_AND_CLICKED_NPC:
	case LF_QBN_OP_KILLED_FOE:
	case LF_QBN_OP_CLICKED_ITEM:
	case LF_QBN_OP_DROPPED_ITEM_AT_PLACE:
	case LF_QBN_OP_INJURED_FOE:
	case LF_QBN_OP_CLICKED_NPC:
	case LF_QBN_OP_DAILY_FROM:
	case LF_QBN_OP_WHEN_AND:
	case LF_QBN_OP_WHEN_OR:
	case LF_QBN_OP_CLICKED_NPC_GOLD:
	case LF_QBN_OP_LEVEL_COMPLETED:
	case LF_QBN_OP_WHEN_NPC_AVAILABLE:
	case LF_QBN_OP_WHEN_REPUTE_WITH:
		return TRUE;
	default:
		return FALSE;
	}
}

/*
 * version_state:
 * Classic runs a quest's records in order, so a state can be a scratch
 * value: S0000999 sets state 16 from "level 3 completed", reads it in
 * the next "when" (Queen Aubk-i's quest), then sets it again from
 * "level 5 completed" for Cyndassa's, and so on for all seven royal
 * families.  Read as one task, the seven level conditions became one
 * "any of them", and every story quest opened at level 3.  Template
 * (whose decompiled scripts Daggerfall Unity runs) gives each such
 * definition its own task; so does this: a condition record of a state
 * that another record read since the state's last definition starts a
 * new task ("S.16v2", "S.16v3", ...), and later records refer to the
 * newest one.  Conditions of one state in a row (S0000001's three
 * "toting ... clicked" of S.05, any of which ends it) stay one task.
 */
static gboolean
version_state(
	QbnCtx             *c,
	const LfQbnAction  *a,
	GError            **error
){
	g_autofree gchar *name = NULL;
	gint target;
	gint task;

	if (a->args[0].kind != LF_QBN_ARG_STATE || a->args[0].index < 0 ||
	    !opcode_is_condition(a->opcode))
		return TRUE;
	target = a->args[0].index;
	if (lf_quest_get_task(c->quest, (guint)c->state_map[target])->kind == LF_QUEST_TASK_GLOBAL_VAR)
		return TRUE;
	if (c->defined[target] && c->read_since[target]) {
		c->versions[target]++;
		name = g_strdup_printf("%s%s%u", lf_quest_get_task(c->quest, (guint)c->state_map[target])->name,
		                       "v", c->versions[target]);
		task = lf_quest_add_task(c->quest, name, LF_QUEST_TASK_STANDARD, -1, error);
		if (task < 0)
			return FALSE;
		c->cur_task[target] = task;
	}
	c->defined[target] = TRUE;
	c->read_since[target] = FALSE;
	return TRUE;
}

/* the states @a refers to besides its owner were read (version_state()) */
static void
mark_reads(
	QbnCtx            *c,
	const LfQbnAction *a
){
	gint owner;
	guint i;

	owner = a->args[0].kind == LF_QBN_ARG_STATE ? a->args[0].index : -1;
	for (i = 1; i < a->n_args; i++) {
		if (a->args[i].kind == LF_QBN_ARG_STATE && a->args[i].index >= 0 &&
		    a->args[i].index != owner)
			c->read_since[a->args[i].index] = TRUE;
	}
}

/*
 * negated_owner_task:
 * A record owned by "not state N" (the owner reference's negation bit)
 * runs while N is not set.  An action is the body of a persist-until
 * task, Template's and Daggerfall Unity's "until N performed:" (the
 * _BRISIEN start-up that starts the main quest before the player leaves
 * Privateer's Hold; S0000021's King of Worms muted until the zombies
 * come).  A condition clears N when it holds (Daggerfall Unity's
 * A0C00Y00 _S.15_: "clicked item ...; clear _S.03_"): it goes into a
 * task of its own that clears N, added to after the last record.
 * Returns the IR task, or -1 with @error set.
 */
static gint
negated_owner_task(
	QbnCtx             *c,
	const LfQbnAction  *a,
	GError            **error
){
	g_autofree gchar *name = NULL;
	const gchar *base;
	gint state;
	gint task;

	state = a->args[0].index;
	base = lf_quest_get_task(c->quest, (guint)c->cur_task[state])->name;
	if (opcode_is_condition(a->opcode)) {
		if (c->clear_task[state] >= 0)
			return c->clear_task[state];
		name = g_strdup_printf("%s.clear", base);
		task = lf_quest_add_task(c->quest, name, LF_QUEST_TASK_STANDARD, -1, error);
		c->clear_task[state] = task;
		return task;
	}
	if (c->until_task[state] >= 0)
		return c->until_task[state];
	name = g_strdup_printf("until.%s", base);
	task = lf_quest_add_task(c->quest, name, LF_QUEST_TASK_PERSIST_UNTIL, -1, error);
	if (task >= 0)
		lf_quest_set_task_target(c->quest, (guint)task, (guint)c->cur_task[state]);
	c->until_task[state] = task;
	return task;
}

/* the clearing tasks of negated owners clear their state (after the last record) */
static gboolean
finish_negated_owners(
	QbnCtx  *c,
	GError **error
){
	guint n;
	guint i;

	n = lf_qbn_file_get_section_count(c->qbn, LF_QBN_SECTION_STATE);
	for (i = 0; i < n; i++) {
		LfQuestArg arg;

		if (c->clear_task[i] < 0)
			continue;
		lf_quest_arg_task(&arg, (guint)c->cur_task[i], 0);
		if (lf_quest_add_action(c->quest, (guint)c->clear_task[i], LF_QUEST_OP_CLEAR_TASK, 0,
		                        &arg, 1, error) < 0)
			return FALSE;
	}
	return TRUE;
}

/*
 * Converts one action record.  The first argument names the owning
 * state (or "none": the start-up task; or "not N", see
 * negated_owner_task()); convert_record() reorders the rest into the IR
 * schema.  Opcode semantics: docs/formats/qbn.org.
 */
static gboolean
convert_action(
	QbnCtx   *c,
	guint     record,
	GError  **error
){
	const LfQbnAction *a;
	guint task;
	guint message;
	gboolean ok;

	a = lf_qbn_file_get_action(c->qbn, record);
	if (a->args[0].kind == LF_QBN_ARG_STATE && a->args[0].index >= 0 && a->args[0].negated) {
		gint owner;

		owner = negated_owner_task(c, a, error);
		if (owner < 0)
			return FALSE;
		message = a->message != LF_QBN_NO_MESSAGE ? a->message : 0;
		ok = convert_action_message(c, record, a, (guint)owner, message, error);
		mark_reads(c, a);
		/* the negated owner itself was read */
		c->read_since[a->args[0].index] = TRUE;
		return ok;
	}
	if (!version_state(c, a, error))
		return FALSE;
	if (a->args[0].kind == LF_QBN_ARG_STATE && a->args[0].index >= 0) {
		g_autoptr(GError) local = NULL;
		gint moved;

		task = (guint)c->cur_task[a->args[0].index];
		moved = errata_task(c, a->args[0].index, &local);
		if (local != NULL) {
			g_propagate_error(error, g_steal_pointer(&local));
			return FALSE;
		}
		if (moved >= 0)
			task = (guint)moved;
	} else {
		task = (guint)c->headless;
	}
	message = a->message != LF_QBN_NO_MESSAGE ? a->message : 0;
	ok = convert_action_message(c, record, a, task, message, error);
	mark_reads(c, a);
	return ok;
}

/* convert_action(), once the owning task is decided */
static gboolean
convert_action_message(
	QbnCtx             *c,
	guint               record,
	const LfQbnAction  *a,
	guint               task,
	guint               message,
	GError            **error
){
	/*
	 * A message word on an opcode with no "saying" form is shown when
	 * the record runs: Template decompiles it as a "say N" line after
	 * the action, and so does the IR.
	 */
	if (message != 0 && !opcode_takes_message(a->opcode)) {
		gboolean ok;

		ok = convert_record(c, record, a, task, 0, error);
		if (ok)
			ok = emit(c, task, LF_QUEST_OP_SAY, message, NULL, 0, a, record, error);
		return ok;
	}
	return convert_record(c, record, a, task, message, error);
}

/* the switch proper: one classic record, its message already decided */
static gboolean
convert_record(
	QbnCtx             *c,
	guint               record,
	const LfQbnAction  *a,
	guint               task,
	guint               message,
	GError            **error
){
	LfQuestArg args[LF_QUEST_MAX_PARAMS];
	guint i;
	guint n;

	for (i = 0; i < LF_QUEST_MAX_PARAMS; i++)
		lf_quest_arg_none(&args[i]);

#define REF(slot, dst) ref_arg(c, &a->args[slot], &args[dst])
#define CONST(slot, dst) const_arg(&a->args[slot], &args[dst])
#define INT(dst, v) lf_quest_arg_int(&args[dst], (gint64)(v))
#define EMIT(op, nargs) emit(c, task, (op), message, args, (nargs), a, record, error)

	switch (a->opcode) {
	case LF_QBN_OP_PLACE_ITEM:
		REF(1, 0); REF(2, 1); INT(2, -1); INT(3, 0);
		return EMIT(LF_QUEST_OP_PLACE_ITEM, 4);
	case LF_QBN_OP_TOTING_ITEM_AND_CLICKED_NPC:
		REF(1, 0); REF(2, 1);
		return EMIT(LF_QUEST_OP_TOTING_ITEM_AND_CLICKED_NPC, 2);
	case LF_QBN_OP_KILLED_FOE:
		REF(1, 0); CONST(2, 1);
		return EMIT(LF_QUEST_OP_KILLED_FOE, 2);
	case LF_QBN_OP_CLICKED_ITEM:
		REF(1, 0);
		return EMIT(LF_QUEST_OP_CLICKED_ITEM, 1);
	case LF_QBN_OP_GIVE_PC:
		/* up to four reward slots: one give-pc per item */
		n = 0;
		for (i = 1; i < a->n_args; i++) {
			if (!live_ref(a, i))
				continue;
			REF(i, 0); INT(1, LF_QUEST_GIVE_PC_OFFER);
			if (!EMIT(LF_QUEST_OP_GIVE_PC, 2))
				return FALSE;
			n++;
		}
		if (n == 0) {
			lf_quest_arg_none(&args[0]); INT(1, LF_QUEST_GIVE_PC_NOTHING);
			return EMIT(LF_QUEST_OP_GIVE_PC, 2);
		}
		return TRUE;
	case LF_QBN_OP_DROPPED_ITEM_AT_PLACE:
		REF(1, 0); REF(2, 1);
		return EMIT(LF_QUEST_OP_DROPPED_ITEM_AT_PLACE, 2);
	case LF_QBN_OP_END_QUEST:
		return EMIT(LF_QUEST_OP_END_QUEST, 0);
	case LF_QBN_OP_CLEAR:
	case LF_QBN_OP_PICK_ONE_OF: {
		LfQuestArg list[LF_QBN_MAX_ARGS];

		n = 0;
		for (i = 1; i < a->n_args; i++) {
			if (!live_ref(a, i))
				continue;
			ref_arg(c, &a->args[i], &list[n]);
			list[n].flags = 0;
			n++;
		}
		if (n == 0)
			return TRUE;    /* an empty list does nothing */
		return emit(c, task, a->opcode == LF_QBN_OP_CLEAR ? LF_QUEST_OP_CLEAR_TASK
		                                                : LF_QUEST_OP_PICK_ONE_OF,
		            message, list, n, a, record, error);
	}
	case LF_QBN_OP_START_QUEST:
		CONST(1, 0); CONST(2, 1);
		return EMIT(LF_QUEST_OP_START_QUEST, 3);
	case LF_QBN_OP_CREATE_FOE:
	case LF_QBN_OP_SEND_FOE:
		/* file order: foe, minutes, percent, count */
		REF(1, 0); CONST(2, 1); CONST(4, 2); CONST(3, 3);
		INT(4, a->opcode == LF_QBN_OP_SEND_FOE ? 1 : 0);
		return EMIT(LF_QUEST_OP_CREATE_FOE, 5);
	case LF_QBN_OP_ADD_DIALOG:
	case LF_QBN_OP_DIALOG_LINK:
		REF(1, 0); REF(2, 1); REF(3, 2);
		return EMIT(a->opcode == LF_QBN_OP_ADD_DIALOG ? LF_QUEST_OP_ADD_DIALOG
		                                              : LF_QUEST_OP_DIALOG_LINK, 3);
	case LF_QBN_OP_START_TIMER:
		REF(1, 0);
		return EMIT(LF_QUEST_OP_START_TIMER, 1);
	case LF_QBN_OP_STOP_TIMER:
		REF(1, 0);
		return EMIT(LF_QUEST_OP_STOP_TIMER, 1);
	case LF_QBN_OP_PLACE_UNKNOWN:
		REF(1, 0); CONST(2, 1); CONST(3, 2);
		return EMIT(LF_QUEST_OP_PLACE_UNKNOWN, 3);
	case LF_QBN_OP_REVEAL:
		REF(1, 0); INT(1, 0); INT(2, -1); INT(3, -1);
		return EMIT(LF_QUEST_OP_REVEAL_LOCATION, 4);
	case LF_QBN_OP_REVEAL_LOCATION:
		REF(1, 0); INT(1, 0); CONST(2, 2); CONST(3, 3);
		return EMIT(LF_QUEST_OP_REVEAL_LOCATION, 4);
	case LF_QBN_OP_INJURED_FOE:
		REF(1, 0);
		return EMIT(LF_QUEST_OP_INJURED_FOE, 1);
	case LF_QBN_OP_PLACE_FOE:
		REF(1, 0); REF(2, 1); INT(2, -1);
		return EMIT(LF_QUEST_OP_PLACE_FOE, 3);
	case LF_QBN_OP_LOG:
		/* "log N step N": the message is a constant, not the record word */
		message = (guint)MAX(const_value(a, 1), 0);
		CONST(2, 0);
		return EMIT(LF_QUEST_OP_LOG_MESSAGE, 1);
	case LF_QBN_OP_REMOVE_LOG_STEP:
		CONST(1, 0);
		return EMIT(LF_QUEST_OP_REMOVE_LOG_MESSAGE, 1);
	case LF_QBN_OP_GET_ITEM:
		REF(1, 0); REF(2, 1);
		return EMIT(LF_QUEST_OP_GET_ITEM, 2);
	case LF_QBN_OP_CLICKED_NPC:
		REF(1, 0);
		return EMIT(LF_QUEST_OP_CLICKED_NPC, 3);
	case LF_QBN_OP_CLICKED_NPC_GOLD:
		/* task, otherwise, gold, person */
		REF(3, 0); CONST(2, 1); REF(1, 2);
		return EMIT(LF_QUEST_OP_CLICKED_NPC, 3);
	case LF_QBN_OP_PROMPT:
		message = (guint)MAX(const_value(a, 3), 0);
		REF(1, 0); REF(2, 1);
		return EMIT(LF_QUEST_OP_PROMPT, 2);
	case LF_QBN_OP_PLACE_NPC:
		REF(1, 0); REF(2, 1); INT(2, -1);
		return EMIT(LF_QUEST_OP_PLACE_NPC, 3);
	case LF_QBN_OP_DAILY_FROM:
		CONST(1, 0); CONST(2, 1);
		return EMIT(LF_QUEST_OP_DAILY_FROM, 2);
	case LF_QBN_OP_START_TASK:
		/* one start-task per listed state */
		for (i = 1; i < a->n_args; i++) {
			if (!live_ref(a, i))
				continue;
			REF(i, 0);
			args[0].flags = 0;
			if (!EMIT(LF_QUEST_OP_START_TASK, 1))
				return FALSE;
		}
		return TRUE;
	case LF_QBN_OP_TAKE_ITEM:
		REF(1, 0);
		return EMIT(LF_QUEST_OP_TAKE_ITEM, 1);
	case LF_QBN_OP_REPUTE_EXCEEDS:
		/* task, do, person, amount */
		REF(2, 0); CONST(3, 1); REF(1, 2);
		return EMIT(LF_QUEST_OP_REPUTE_EXCEEDS_DO, 3);
	case LF_QBN_OP_RUMOR_MILL:
		message = (guint)MAX(const_value(a, 1), 0);
		return EMIT(LF_QUEST_OP_RUMOR_MILL, 0);
	case LF_QBN_OP_GIVE_ITEM_TO_FOE:
		REF(1, 0); REF(2, 1);
		return EMIT(LF_QUEST_OP_GIVE_ITEM, 2);
	case LF_QBN_OP_PC_AT:
		/* task, set, place */
		REF(2, 0); REF(1, 1); args[1].flags = 0;
		INT(2, 0); INT(3, -1); INT(4, -1); INT(5, -1);
		return EMIT(LF_QUEST_OP_PC_AT, 6);
	case LF_QBN_OP_DESTROY_NPC:
		REF(1, 0);
		return EMIT(LF_QUEST_OP_DESTROY_NPC, 1);
	case LF_QBN_OP_HIDE_NPC:
		REF(1, 0);
		return EMIT(LF_QUEST_OP_HIDE_NPC, 1);
	case LF_QBN_OP_RESTORE_NPC:
		REF(1, 0);
		return EMIT(LF_QUEST_OP_RESTORE_NPC, 1);
	case LF_QBN_OP_CURE_DISEASE:
		INT(0, 0); CONST(1, 1);
		return EMIT(LF_QUEST_OP_CURE_PC_DISEASE, 3);
	case LF_QBN_OP_CURE_VAMPIRISM:
		INT(0, 1); INT(1, -1);
		return EMIT(LF_QUEST_OP_CURE_PC_DISEASE, 3);
	case LF_QBN_OP_CURE_LYCANTHROPY:
		INT(0, 2); INT(1, -1);
		return EMIT(LF_QUEST_OP_CURE_PC_DISEASE, 3);
	case LF_QBN_OP_PLAY_VIDEO:
		CONST(1, 0);
		return EMIT(LF_QUEST_OP_PLAY_VIDEO, 1);
	case LF_QBN_OP_SAY:
		return EMIT(LF_QUEST_OP_SAY, 0);
	case LF_QBN_OP_WHEN_AND:
	case LF_QBN_OP_WHEN_OR: {
		LfQuestArg list[LF_QBN_MAX_ARGS];

		/* the first term is "when", the others joined by and / or */
		n = 0;
		for (i = 1; i < a->n_args; i++) {
			if (!live_ref(a, i))
				continue;
			ref_arg(c, &a->args[i], &list[n]);
			if (n > 0 && a->opcode == LF_QBN_OP_WHEN_OR)
				list[n].flags |= LF_QUEST_ARG_FLAG_OR;
			n++;
		}
		if (n == 0)
			return TRUE;
		return emit(c, task, LF_QUEST_OP_WHEN_TASK, message, list, n, a, record, error);
	}
	case LF_QBN_OP_MAKE_PERMANENT:
		REF(1, 0);
		return EMIT(LF_QUEST_OP_MAKE_PERMANENT, 1);
	case LF_QBN_OP_ADD_FACE:
	case LF_QBN_OP_ADD_FOE_FACE:
		REF(1, 0);
		return EMIT(LF_QUEST_OP_ADD_FACE, 1);
	case LF_QBN_OP_DROP_FACE:
	case LF_QBN_OP_DROP_FOE_FACE:
		REF(1, 0);
		return EMIT(LF_QUEST_OP_DROP_FACE, 1);
	case LF_QBN_OP_ITEM_USED_DO:
		/* task, do, item */
		REF(2, 0); REF(1, 1); args[1].flags = 0;
		return EMIT(LF_QUEST_OP_ITEM_USED_DO, 2);
	case LF_QBN_OP_PLAY_SOUND_ONCE:
		CONST(1, 0);
		return EMIT(LF_QUEST_OP_PLAY_SOUND_ONCE, 1);
	case LF_QBN_OP_CHANGE_REPUTE:
		REF(1, 0); CONST(2, 1);
		return EMIT(LF_QUEST_OP_CHANGE_REPUTE_WITH, 2);
	case LF_QBN_OP_LEGAL_REPUTE:
		CONST(1, 0);
		return EMIT(LF_QUEST_OP_LEGAL_REPUTE, 1);
	case LF_QBN_OP_RESTRAIN_FOE:
		REF(1, 0); REF(2, 1); args[1].flags = 0;
		return EMIT(LF_QUEST_OP_RESTRAIN_FOE, 2);
	case LF_QBN_OP_CAST_SPELL_ON_FOE:
		REF(1, 0); CONST(2, 1); INT(3, 0);
		return EMIT(LF_QUEST_OP_CAST_SPELL_ON_FOE, 4);
	case LF_QBN_OP_HAVE_ITEM:
		/* task, set, items...: one have-item per item */
		for (i = 2; i < a->n_args; i++) {
			if (!live_ref(a, i))
				continue;
			REF(i, 0); REF(1, 1); args[1].flags = 0;
			if (!EMIT(LF_QUEST_OP_HAVE_ITEM, 2))
				return FALSE;
		}
		return TRUE;
	case LF_QBN_OP_MAKE_PC_ILL:
		CONST(1, 0);
		return EMIT(LF_QUEST_OP_MAKE_PC_DISEASED, 2);
	case LF_QBN_OP_CAST_SPELL_DO:
		/* task, do, spell */
		CONST(2, 0); REF(1, 1); args[1].flags = 0;
		return EMIT(LF_QUEST_OP_CAST_SPELL_DO, 3);
	case LF_QBN_OP_GIVE_PC_NOTIFY:
		REF(1, 0); INT(1, LF_QUEST_GIVE_PC_NOTIFY);
		return EMIT(LF_QUEST_OP_GIVE_PC, 2);
	case LF_QBN_OP_LEVEL_COMPLETED:
		CONST(1, 0);
		return EMIT(LF_QUEST_OP_LEVEL_COMPLETED, 1);
	case LF_QBN_OP_WHEN_NPC_AVAILABLE:
		CONST(1, 0);
		return EMIT(LF_QUEST_OP_WHEN_NPC_IS_AVAILABLE, 2);
	case LF_QBN_OP_WHEN_REPUTE_WITH:
		CONST(1, 0); CONST(2, 1);
		return EMIT(LF_QUEST_OP_WHEN_REPUTE_WITH, 3);
	case LF_QBN_OP_CREATE_NPC:
		/* place, person: "create npc PERSON", or "create npc at PLACE" */
		if (live_ref(a, 2)) {
			REF(2, 0);
			return EMIT(LF_QUEST_OP_CREATE_NPC, 1);
		}
		REF(1, 0);
		return EMIT(LF_QUEST_OP_CREATE_NPC_AT, 1);
	case LF_QBN_OP_MUTE_NPC:
		REF(1, 0);
		return EMIT(LF_QUEST_OP_MUTE_NPC, 1);
	case LF_QBN_OP_TRANSFER_PC:
		/* place, two constants Template prints as the marker */
		REF(1, 0); INT(1, MAX(const_value(a, 3), 0)); INT(2, 1);
		return EMIT(LF_QUEST_OP_TELEPORT_PC, 3);
	case LF_QBN_OP_PLAY_SOUND:
		CONST(1, 0); CONST(2, 1); CONST(3, 2);
		return EMIT(LF_QUEST_OP_PLAY_SOUND, 4);
	case LF_QBN_OP_ADD_AS_QUESTOR:
		REF(1, 0);
		return EMIT(LF_QUEST_OP_ADD_AS_QUESTOR, 1);
	case LF_QBN_OP_DROP_AS_QUESTOR:
		REF(1, 0);
		return EMIT(LF_QUEST_OP_DROP_AS_QUESTOR, 1);
	default:
		break;
	}

#undef REF
#undef CONST
#undef INT
#undef EMIT

	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
	            "record %u: unknown opcode 0x%02x", record, a->opcode);
	return FALSE;
}

/* --- messages --- */

static gboolean
convert_messages(
	QbnCtx  *c,
	GError **error
){
	guint i;

	if (c->qrc == NULL)
		return TRUE;
	for (i = 0; i < lf_qrc_file_get_record_count(c->qrc); i++) {
		g_auto(GStrv) lines = NULL;
		gint id;

		id = lf_qrc_file_get_record_id(c->qrc, i);
		lines = lf_quest_qrc_message_lines(c->qrc, i, error);
		if (lines == NULL)
			return FALSE;
		/* a duplicate id keeps the first message, as the classic lookup */
		lf_quest_add_message(c->quest, (guint)id, (const gchar * const *)lines);
	}
	return TRUE;
}

/* --- entry points --- */

LfQuest *
lf_quest_new_from_qbn(
	const gchar  *name,
	LfQbnFile    *qbn,
	LfQrcFile    *qrc,
	GError      **error
){
	g_autoptr(LfQuest) quest = NULL;
	QbnCtx c;
	gboolean ok;
	guint n;
	guint i;

	g_return_val_if_fail(name != NULL, NULL);
	g_return_val_if_fail(LF_IS_QBN_FILE(qbn), NULL);
	g_return_val_if_fail(qrc == NULL || LF_IS_QRC_FILE(qrc), NULL);

	quest = lf_quest_new(name, LF_QUEST_SOURCE_QBN);
	memset(&c, 0, sizeof(c));
	c.quest = quest;
	c.qbn = qbn;
	c.qrc = qrc;
	c.qrc_names = collect_qrc_names(qrc);

	ok = convert_messages(&c, error) &&
	     declare_resources(&c, error) &&
	     declare_tasks(&c, error);
	n = lf_qbn_file_get_section_count(qbn, LF_QBN_SECTION_STATE);
	c.cur_task = g_new0(gint, n + 1);
	c.defined = g_new0(gboolean, n + 1);
	c.read_since = g_new0(gboolean, n + 1);
	c.versions = g_new0(guint, n + 1);
	c.until_task = g_new0(gint, n + 1);
	c.clear_task = g_new0(gint, n + 1);
	for (i = 0; i <= n; i++) {
		c.until_task[i] = -1;
		c.clear_task[i] = -1;
	}
	for (i = 0; ok && i < n; i++) {
		c.cur_task[i] = c.state_map[i];
		c.versions[i] = 1;
	}
	n = lf_qbn_file_get_section_count(qbn, LF_QBN_SECTION_ACTION);
	for (i = 0; ok && i < n; i++) {
		if (i == S0000008_CLEAR_RECORD && is_s0000008(&c))
			continue;
		ok = convert_action(&c, i, error);
	}
	if (ok && is_s0000008(&c))
		ok = add_s0000008_clear(&c, error);
	if (ok)
		ok = finish_negated_owners(&c, error);

	g_hash_table_unref(c.qrc_names);
	g_free(c.item_map);
	g_free(c.person_map);
	g_free(c.place_map);
	g_free(c.clock_map);
	g_free(c.foe_map);
	g_free(c.state_map);
	g_free(c.cur_task);
	g_free(c.defined);
	g_free(c.read_since);
	g_free(c.versions);
	g_free(c.until_task);
	g_free(c.clear_task);
	if (!ok) {
		g_prefix_error(error, "%s: ", name);
		return NULL;
	}
	return (LfQuest *)g_steal_pointer(&quest);
}

LfQuest *
lf_quest_new_from_arena2(
	const gchar  *arena2,
	const gchar  *name,
	GError      **error
){
	g_autofree gchar *qbn_name = NULL;
	g_autofree gchar *qrc_name = NULL;
	g_autofree gchar *qbn_path = NULL;
	g_autofree gchar *qrc_path = NULL;
	g_autoptr(LfQbnFile) qbn = NULL;
	g_autoptr(LfQrcFile) qrc = NULL;

	g_return_val_if_fail(arena2 != NULL, NULL);
	g_return_val_if_fail(name != NULL, NULL);

	qbn_name = g_strconcat(name, ".QBN", NULL);
	qrc_name = g_strconcat(name, ".QRC", NULL);
	qbn_path = lf_fs_find_child_ci(arena2, qbn_name);
	if (qbn_path == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "no quest %s in %s", qbn_name, arena2);
		return NULL;
	}
	qbn = lf_qbn_file_new_from_file(qbn_path, error);
	if (qbn == NULL)
		return NULL;
	qrc_path = lf_fs_find_child_ci(arena2, qrc_name);
	if (qrc_path != NULL) {
		qrc = lf_qrc_file_new_from_file(qrc_path, error);
		if (qrc == NULL)
			return NULL;
	}
	return lf_quest_new_from_qbn(name, qbn, qrc, error);
}
