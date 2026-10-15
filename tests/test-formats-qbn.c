/*
 * test-formats-qbn.c - QBN (quest logic) and QRC (quest text) readers
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: every file is the invented quest of
 * tests/fixtures/lf-test-qbn.h.  The real-data checks (all 232 shipped
 * QBN files decode with zero unknowns) live in tests/arena2/.
 */

#include <librefall.h>
#include "fixtures/lf-test-qbn.h"

#include <string.h>

/* --- helpers --- */

static LfQbnFile *
load_qbn(
	gboolean     symbols,
	LfTqCorrupt  corrupt
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	LfQbnFile *qbn;

	bytes = lf_tq_qbn(symbols, corrupt);
	qbn = lf_qbn_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	g_assert_nonnull(qbn);
	return qbn;
}

static guint
anomaly_count(LfQbnFile *qbn)
{
	return g_strv_length((gchar **)lf_qbn_file_get_anomalies(qbn));
}

/* asserts exactly one anomaly, of @category */
static void
assert_one_anomaly(
	LfQbnFile   *qbn,
	const gchar *category
){
	const gchar * const *anomalies;

	anomalies = lf_qbn_file_get_anomalies(qbn);
	g_assert_nonnull(anomalies[0]);
	g_test_message("anomaly: %s", anomalies[0]);
	g_assert_true(g_str_has_prefix(anomalies[0], category));
	g_assert_cmpint(anomalies[0][strlen(category)], ==, ':');
	g_assert_null(anomalies[1]);
}

/* --- hash and opcode table --- */

static void
test_hash(void)
{
	/* h = h * 2 + c, worked by hand: (('g'*2+'o')*2+'l')*2+'d' */
	g_assert_cmphex(lf_qbn_hash_symbol("gold"), ==, ((0x67u * 2 + 0x6f) * 2 + 0x6c) * 2 + 0x64);
	g_assert_cmphex(lf_qbn_hash_symbol("gold"), ==, 0x630);
	g_assert_cmphex(lf_qbn_hash_symbol("_gold_"), ==, 0x630);
	g_assert_cmphex(lf_qbn_hash_symbol("___gold_"), ==, 0x630);
	g_assert_cmphex(lf_qbn_hash_symbol("=gold_"), ==, 0x630);
	g_assert_cmphex(lf_qbn_hash_symbol(""), ==, 0);
	g_assert_cmphex(lf_qbn_hash_symbol("___"), ==, 0);
	/* wraps at 32 bits instead of overflowing */
	g_assert_cmphex(lf_qbn_hash_symbol("abcdefghijklmnopqrstuvwxyzabcdefghij"), !=, 0);
}

static void
test_opcode_table(void)
{
	g_autoptr(GEnumClass) klass = NULL;
	g_autoptr(LfQbnOpcodeInfo) copy = NULL;
	LfQbnOpcodeInfo info;
	guint i;
	guint known;

	/* every enum value has a row whose name is the nick */
	klass = (GEnumClass *)g_type_class_ref(LF_TYPE_QBN_OPCODE);
	for (i = 0; i < klass->n_values; i++) {
		const GEnumValue *value;
		guint k;

		value = &klass->values[i];
		g_assert_true(lf_qbn_opcode_lookup((guint)value->value, &info));
		g_assert_cmpuint(info.opcode, ==, (guint)value->value);
		g_assert_cmpstr(info.name, ==, value->value_nick);
		g_assert_cmpstr(lf_qbn_opcode_get_name((guint)value->value), ==, value->value_nick);
		g_assert_cmpuint(info.min_args, >=, 1);
		g_assert_cmpuint(info.min_args, <=, info.max_args);
		g_assert_cmpuint(info.max_args, <=, LF_QBN_MAX_ARGS);
		/* the first argument is always the owning state */
		g_assert_cmpint(info.kinds[0], ==, LF_QBN_ARG_STATE);
		g_assert_cmpstr(info.roles[0], ==, "task");
		for (k = 0; k < LF_QBN_MAX_ARGS; k++) {
			if (k < info.max_args) {
				g_assert_cmpint(info.kinds[k], !=, LF_QBN_ARG_INVALID);
				g_assert_nonnull(info.roles[k]);
			} else {
				g_assert_cmpint(info.kinds[k], ==, LF_QBN_ARG_INVALID);
				g_assert_null(info.roles[k]);
			}
		}
		if (info.understood)
			g_assert_true(info.keyword != NULL || value->value == LF_QBN_OP_PLAY_SOUND_ONCE);
	}

	/* and every row is an enum value */
	known = 0;
	for (i = 0; i < 0x10000; i++) {
		if (lf_qbn_opcode_lookup(i, &info)) {
			known++;
			g_assert_nonnull(g_enum_get_value(klass, (gint)i));
		}
	}
	g_assert_cmpuint(known, ==, klass->n_values);
	g_assert_cmpuint(known, ==, 69);

	/* spot checks */
	g_assert_true(lf_qbn_opcode_lookup(LF_QBN_OP_CREATE_FOE, &info));
	g_assert_cmpuint(info.max_args, ==, 5);
	g_assert_cmpint(info.kinds[1], ==, LF_QBN_ARG_FOE);
	g_assert_cmpint(info.kinds[4], ==, LF_QBN_ARG_CONSTANT);
	g_assert_cmpstr(info.dfu_action, ==, "CreateFoe");
	g_assert_true(lf_qbn_opcode_lookup(LF_QBN_OP_CLEAR, &info));
	g_assert_cmpuint(info.min_args, ==, 2);
	g_assert_cmpuint(info.max_args, ==, 5);
	g_assert_true(lf_qbn_opcode_lookup(LF_QBN_OP_PLACE_UNKNOWN, &info));
	g_assert_false(info.understood);
	g_assert_null(info.keyword);

	copy = lf_qbn_opcode_info_copy(&info);
	g_assert_cmpuint(copy->opcode, ==, 0x11);

	g_assert_false(lf_qbn_opcode_lookup(0x10, &info));
	g_assert_null(info.name);
	g_assert_cmpuint(info.max_args, ==, 0);
	g_assert_null(lf_qbn_opcode_get_name(0x10));
	g_assert_null(lf_qbn_opcode_get_name(0xffff));
}

/* --- the sample quest --- */

static void
test_qbn_sections(void)
{
	g_autoptr(LfQbnFile) qbn = NULL;

	qbn = load_qbn(FALSE, LF_TQ_CORRUPT_NONE);
	g_assert_cmpuint(anomaly_count(qbn), ==, 0);
	g_assert_cmpuint(lf_qbn_file_get_unparsed_bytes(qbn), ==, 0);

	g_assert_cmpuint(lf_qbn_file_get_section_count(qbn, LF_QBN_SECTION_ITEM), ==, 2);
	g_assert_cmpuint(lf_qbn_file_get_section_count(qbn, LF_QBN_SECTION_UNUSED_1), ==, 0);
	g_assert_cmpuint(lf_qbn_file_get_section_count(qbn, LF_QBN_SECTION_PERSON), ==, 1);
	g_assert_cmpuint(lf_qbn_file_get_section_count(qbn, LF_QBN_SECTION_PLACE), ==, 1);
	g_assert_cmpuint(lf_qbn_file_get_section_count(qbn, LF_QBN_SECTION_CLOCK), ==, 1);
	g_assert_cmpuint(lf_qbn_file_get_section_count(qbn, LF_QBN_SECTION_FOE), ==, 1);
	g_assert_cmpuint(lf_qbn_file_get_section_count(qbn, LF_QBN_SECTION_ACTION), ==,
	                 LF_TQ_ACTION_COUNT);
	g_assert_cmpuint(lf_qbn_file_get_section_count(qbn, LF_QBN_SECTION_STATE), ==, 3);
	g_assert_cmpuint(lf_qbn_file_get_section_count(qbn, LF_QBN_SECTION_SYMBOL), ==, 0);

	g_assert_cmpuint(lf_qbn_file_get_section_offset(qbn, LF_QBN_SECTION_ITEM), ==,
	                 LF_TQ_ITEMS_OFFSET);
	g_assert_cmpuint(lf_qbn_file_get_section_offset(qbn, LF_QBN_SECTION_PLACE), ==,
	                 LF_TQ_PLACES_OFFSET);
	g_assert_cmpuint(lf_qbn_file_get_section_offset(qbn, LF_QBN_SECTION_PERSON), ==,
	                 LF_TQ_PERSONS_OFFSET);
	g_assert_cmpuint(lf_qbn_file_get_section_offset(qbn, LF_QBN_SECTION_CLOCK), ==,
	                 LF_TQ_CLOCKS_OFFSET);
	g_assert_cmpuint(lf_qbn_file_get_section_offset(qbn, LF_QBN_SECTION_STATE), ==,
	                 LF_TQ_STATES_OFFSET);
	g_assert_cmpuint(lf_qbn_file_get_section_offset(qbn, LF_QBN_SECTION_FOE), ==,
	                 LF_TQ_FOES_OFFSET);
	g_assert_cmpuint(lf_qbn_file_get_section_offset(qbn, LF_QBN_SECTION_ACTION), ==,
	                 LF_TQ_ACTIONS_OFFSET);
	g_assert_cmpuint(lf_qbn_file_get_section_offset(qbn, LF_QBN_SECTION_SYMBOL), ==, 0);

	/* no symbol table: no names */
	g_assert_null(lf_qbn_file_get_symbol(qbn, 0));
	g_assert_null(lf_qbn_file_get_symbol_name(qbn, LF_QBN_SECTION_ITEM, 0));
}

static void
test_qbn_records(void)
{
	g_autoptr(LfQbnFile) qbn = NULL;
	g_autoptr(LfQbnItem) item_copy = NULL;
	const LfQbnItem *item;
	const LfQbnPerson *person;
	const LfQbnPlace *place;
	const LfQbnClock *clock;
	const LfQbnFoe *foe;
	const LfQbnState *state;

	qbn = load_qbn(FALSE, LF_TQ_CORRUPT_NONE);

	item = lf_qbn_file_get_item(qbn, 0);
	g_assert_cmpuint(item->index, ==, 0);
	g_assert_cmpuint(item->kind, ==, LF_QBN_ITEM_KIND_ITEM);
	g_assert_cmpuint(item->group, ==, 9);
	g_assert_cmpuint(item->subgroup, ==, 5);
	g_assert_cmphex(item->hash, ==, lf_qbn_hash_symbol("letter"));
	g_assert_cmpuint(item->info_message, ==, 0);
	g_assert_cmpuint(item->used_message, ==, 1001);
	item = lf_qbn_file_get_item(qbn, 1);
	g_assert_cmpuint(item->index, ==, 1);
	g_assert_cmpuint(item->kind, ==, LF_QBN_ITEM_KIND_GOLD);
	g_assert_cmpuint(item->group, ==, 75);
	g_assert_cmpuint(item->subgroup, ==, 30);
	g_assert_null(lf_qbn_file_get_item(qbn, 2));
	item_copy = lf_qbn_item_copy(item);
	g_assert_cmpmem(item_copy, sizeof(LfQbnItem), item, sizeof(LfQbnItem));

	person = lf_qbn_file_get_person(qbn, 0);
	g_assert_cmpuint(person->locality, ==, 1);
	g_assert_cmpuint(person->face, ==, 4);
	g_assert_cmpint(person->group, ==, -3);
	g_assert_cmpuint(person->faction, ==, 1);
	g_assert_cmphex(person->hash, ==, lf_qbn_hash_symbol("_contact_"));
	g_assert_cmpuint(person->info_message, ==, 1002);
	g_assert_cmpuint(person->rumors_message, ==, 1003);
	g_assert_null(lf_qbn_file_get_person(qbn, 1));

	place = lf_qbn_file_get_place(qbn, 0);
	g_assert_cmpuint(place->flags, ==, 0);
	g_assert_cmpuint(place->scope, ==, 2);
	g_assert_cmpuint(place->p1, ==, 1);
	g_assert_cmpint(place->p2, ==, -1);
	g_assert_cmpint(place->p3, ==, 0);
	g_assert_cmphex(place->unknown, ==, 0x1234);
	g_assert_cmphex(place->hash, ==, lf_qbn_hash_symbol("cave"));

	clock = lf_qbn_file_get_clock(qbn, 0);
	g_assert_cmphex(clock->flags, ==, 0x11);
	g_assert_cmpuint(clock->type, ==, 2);
	g_assert_cmpint(clock->min_minutes, ==, 60);
	g_assert_cmpint(clock->max_minutes, ==, 120);
	g_assert_cmpint(clock->link1, ==, 3);
	g_assert_cmpint(clock->link2, ==, 4);
	g_assert_cmphex(clock->hash, ==, lf_qbn_hash_symbol("timer"));

	foe = lf_qbn_file_get_foe(qbn, 0);
	g_assert_cmpuint(foe->foe_type, ==, 129);
	g_assert_cmpuint(foe->count, ==, 2);
	g_assert_cmphex(foe->hash, ==, lf_qbn_hash_symbol("bandit"));

	state = lf_qbn_file_get_state(qbn, 1);
	g_assert_true(state->global);
	g_assert_cmpuint(state->global_index, ==, 7);
	g_assert_cmphex(state->hash, ==, lf_qbn_hash_symbol("done"));
	state = lf_qbn_file_get_state(qbn, 2);
	g_assert_false(state->global);
	g_assert_null(lf_qbn_file_get_state(qbn, 3));

	/* hashes: the clock and its state share one */
	g_assert_cmphex(lf_qbn_file_get_record_hash(qbn, LF_QBN_SECTION_STATE, 0), ==,
	                lf_qbn_file_get_record_hash(qbn, LF_QBN_SECTION_CLOCK, 0));
	g_assert_cmphex(lf_qbn_file_get_record_hash(qbn, LF_QBN_SECTION_STATE, 5), ==, 0);
	g_assert_cmphex(lf_qbn_file_get_record_hash(qbn, LF_QBN_SECTION_ACTION, 0), ==, 0);
	g_assert_cmpint(lf_qbn_file_find_hash(qbn, LF_QBN_SECTION_STATE,
	                                      lf_qbn_hash_symbol("met")), ==, 2);
	g_assert_cmpint(lf_qbn_file_find_hash(qbn, LF_QBN_SECTION_FOE,
	                                      lf_qbn_hash_symbol("met")), ==, -1);
	g_assert_cmpint(lf_qbn_file_find_hash(qbn, LF_QBN_SECTION_ACTION, 0), ==, -1);
}

static void
test_qbn_actions(void)
{
	g_autoptr(LfQbnFile) qbn = NULL;
	g_autoptr(LfQbnAction) copy = NULL;
	const LfQbnAction *a;

	qbn = load_qbn(FALSE, LF_TQ_CORRUPT_NONE);

	/* 0 start-timer: none, clock 0; residue slots are still decoded */
	a = lf_qbn_file_get_action(qbn, 0);
	g_assert_cmpuint(a->opcode, ==, LF_QBN_OP_START_TIMER);
	g_assert_cmpuint(a->n_args, ==, 2);
	g_assert_cmpuint(a->flags, ==, 0);
	g_assert_cmpuint(a->message, ==, LF_QBN_NO_MESSAGE);
	g_assert_cmphex(a->last_update, ==, 6);
	g_assert_cmpint(a->args[0].kind, ==, LF_QBN_ARG_STATE);
	g_assert_cmpint(a->args[0].index, ==, LF_QBN_REF_NONE);
	g_assert_cmpint(a->args[0].value, ==, -1);
	g_assert_cmphex(a->args[0].raw_pointer, ==, 0x9ff);
	g_assert_cmpuint(a->args[0].raw_section, ==, 9);
	g_assert_cmphex(a->args[0].raw_object, ==, 0xdeadbeef);
	g_assert_cmpint(a->args[1].kind, ==, LF_QBN_ARG_CLOCK);
	g_assert_cmpint(a->args[1].index, ==, 0);
	g_assert_cmpint(a->args[2].kind, ==, LF_QBN_ARG_STATE);
	g_assert_cmpint(a->args[2].index, ==, 0x42);

	/* 1 place-foe */
	a = lf_qbn_file_get_action(qbn, 1);
	g_assert_cmpuint(a->opcode, ==, LF_QBN_OP_PLACE_FOE);
	g_assert_cmpint(a->args[1].kind, ==, LF_QBN_ARG_FOE);
	g_assert_cmpint(a->args[2].kind, ==, LF_QBN_ARG_PLACE);

	/* 2 clicked-npc with a message */
	a = lf_qbn_file_get_action(qbn, 2);
	g_assert_cmpuint(a->opcode, ==, LF_QBN_OP_CLICKED_NPC);
	g_assert_cmpint(a->args[0].index, ==, 2);
	g_assert_cmpint(a->args[1].kind, ==, LF_QBN_ARG_PERSON);
	g_assert_cmpuint(a->message, ==, 1001);

	/* 3 when-and: negation and the 0xfe list terminator */
	a = lf_qbn_file_get_action(qbn, 3);
	g_assert_cmpuint(a->opcode, ==, LF_QBN_OP_WHEN_AND);
	g_assert_cmpuint(a->n_args, ==, 5);
	g_assert_false(a->args[1].negated);
	g_assert_true(a->args[2].negated);
	g_assert_cmpint(a->args[2].index, ==, 0);
	g_assert_cmpint(a->args[3].index, ==, LF_QBN_REF_END);
	g_assert_cmpint(a->args[3].value, ==, -2);

	/* 4 give-pc: an item and three "none" items */
	a = lf_qbn_file_get_action(qbn, 4);
	g_assert_cmpint(a->args[1].kind, ==, LF_QBN_ARG_ITEM);
	g_assert_cmpint(a->args[1].index, ==, 1);
	g_assert_cmpint(a->args[4].kind, ==, LF_QBN_ARG_ITEM);
	g_assert_cmpint(a->args[4].index, ==, LF_QBN_REF_NONE);

	/* 5 log: constants */
	a = lf_qbn_file_get_action(qbn, 5);
	g_assert_cmpuint(a->opcode, ==, LF_QBN_OP_LOG);
	g_assert_cmpint(a->args[1].kind, ==, LF_QBN_ARG_CONSTANT);
	g_assert_cmpint(a->args[1].value, ==, 1000);
	g_assert_cmpint(a->args[1].index, ==, 0);
	g_assert_cmphex(a->args[1].raw_pointer, ==, LF_QBN_CONSTANT_POINTER);
	g_assert_cmpint(a->args[2].value, ==, 0);

	/* 6 clear with two arguments, 7 end-quest */
	a = lf_qbn_file_get_action(qbn, 6);
	g_assert_cmpuint(a->opcode, ==, LF_QBN_OP_CLEAR);
	g_assert_cmpuint(a->n_args, ==, 2);
	a = lf_qbn_file_get_action(qbn, 7);
	g_assert_cmpuint(a->opcode, ==, LF_QBN_OP_END_QUEST);
	g_assert_null(lf_qbn_file_get_action(qbn, 8));

	copy = lf_qbn_action_copy(a);
	g_assert_cmpuint(copy->opcode, ==, LF_QBN_OP_END_QUEST);
	g_assert_cmpint(copy->args[0].index, ==, 1);
}

static void
test_qbn_symbols(void)
{
	g_autoptr(LfQbnFile) qbn = NULL;
	g_autoptr(LfQbnSymbol) copy = NULL;
	const LfQbnSymbol *symbol;

	qbn = load_qbn(TRUE, LF_TQ_CORRUPT_NONE);
	g_assert_cmpuint(anomaly_count(qbn), ==, 0);
	g_assert_cmpuint(lf_qbn_file_get_unparsed_bytes(qbn), ==, 0);
	g_assert_cmpuint(lf_qbn_file_get_section_count(qbn, LF_QBN_SECTION_SYMBOL), ==,
	                 LF_TQ_SYMBOL_COUNT);
	g_assert_cmpuint(lf_qbn_file_get_section_offset(qbn, LF_QBN_SECTION_SYMBOL), ==,
	                 LF_TQ_SYMBOLS_OFFSET);

	symbol = lf_qbn_file_get_symbol(qbn, 2);
	g_assert_cmpstr(symbol->name, ==, "contact");
	g_assert_cmpint(symbol->section, ==, LF_QBN_SECTION_PERSON);
	g_assert_cmpuint(symbol->record, ==, 0);
	g_assert_null(lf_qbn_file_get_symbol(qbn, LF_TQ_SYMBOL_COUNT));

	g_assert_cmpstr(lf_qbn_file_get_symbol_name(qbn, LF_QBN_SECTION_ITEM, 1), ==, "gold");
	g_assert_cmpstr(lf_qbn_file_get_symbol_name(qbn, LF_QBN_SECTION_CLOCK, 0), ==, "timer");
	g_assert_cmpstr(lf_qbn_file_get_symbol_name(qbn, LF_QBN_SECTION_STATE, 2), ==, "met");
	g_assert_null(lf_qbn_file_get_symbol_name(qbn, LF_QBN_SECTION_STATE, 3));
	g_assert_null(lf_qbn_file_get_symbol_name(qbn, LF_QBN_SECTION_ACTION, 0));

	copy = lf_qbn_symbol_copy(symbol);
	g_assert_cmpstr(copy->name, ==, "contact");
	g_assert_true(copy->name != symbol->name);
}

/* --- anomalies: the file loads, the deviation is reported --- */

static void
test_qbn_anomalies(void)
{
	static const struct {
		LfTqCorrupt  corrupt;
		gboolean     symbols;
		const gchar *category;
	} cases[] = {
		{ LF_TQ_CORRUPT_UNKNOWN_OPCODE, FALSE, "unknown-opcode" },
		{ LF_TQ_CORRUPT_ARG_KIND, FALSE, "argument-kind" },
		{ LF_TQ_CORRUPT_ARG_INVALID, FALSE, "argument-kind" },
		{ LF_TQ_CORRUPT_ARG_COUNT, FALSE, "argument-count" },
		{ LF_TQ_CORRUPT_DANGLING, FALSE, "dangling-reference" },
		{ LF_TQ_CORRUPT_INCONSISTENT, FALSE, "inconsistent-reference" },
		{ LF_TQ_CORRUPT_RESERVED, FALSE, "reserved-nonzero" },
		{ LF_TQ_CORRUPT_RECORD_INDEX, FALSE, "record-index" },
		{ LF_TQ_CORRUPT_TRAILING, FALSE, "unparsed-bytes" },
		{ LF_TQ_CORRUPT_TRAILING, TRUE, "unparsed-bytes" },
		{ LF_TQ_CORRUPT_SYMBOL_HASH, TRUE, "symbol-hash" }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(cases); i++) {
		g_autoptr(LfQbnFile) qbn = NULL;

		qbn = load_qbn(cases[i].symbols, cases[i].corrupt);
		assert_one_anomaly(qbn, cases[i].category);
	}

	{
		g_autoptr(LfQbnFile) qbn = NULL;
		const LfQbnAction *a;

		/* an unknown opcode still decodes */
		qbn = load_qbn(FALSE, LF_TQ_CORRUPT_UNKNOWN_OPCODE);
		a = lf_qbn_file_get_action(qbn, 7);
		g_assert_cmpuint(a->opcode, ==, 0x10);
		g_assert_cmpint(a->args[0].kind, ==, LF_QBN_ARG_STATE);
	}
	{
		g_autoptr(LfQbnFile) qbn = NULL;

		qbn = load_qbn(FALSE, LF_TQ_CORRUPT_ARG_INVALID);
		g_assert_cmpint(lf_qbn_file_get_action(qbn, 0)->args[1].kind, ==, LF_QBN_ARG_INVALID);
	}
	{
		g_autoptr(LfQbnFile) qbn = NULL;

		qbn = load_qbn(FALSE, LF_TQ_CORRUPT_TRAILING);
		g_assert_cmpuint(lf_qbn_file_get_unparsed_bytes(qbn), ==, 2);
	}
}

/* --- errors: the file does not load --- */

static void
assert_qbn_fails(
	GBytes      *bytes,
	const gchar *what
){
	g_autoptr(LfQbnFile) qbn = NULL;
	g_autoptr(GError) error = NULL;

	qbn = lf_qbn_file_new_from_bytes(bytes, &error);
	g_assert_null(qbn);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_test_message("%s: %s", what, error->message);
}

static void
test_qbn_malformed(void)
{
	static const struct {
		LfTqCorrupt  corrupt;
		gboolean     symbols;
	} cases[] = {
		{ LF_TQ_CORRUPT_UNUSED_SECTION, FALSE },
		{ LF_TQ_CORRUPT_PAST_END, FALSE },
		{ LF_TQ_CORRUPT_PAST_END, TRUE },
		{ LF_TQ_CORRUPT_ARGS_ZERO, FALSE },
		{ LF_TQ_CORRUPT_ARGS_SIX, FALSE },
		{ LF_TQ_CORRUPT_OVERLAP, FALSE },
		{ LF_TQ_CORRUPT_SYMBOLS_UNTERMINATED, TRUE },
		{ LF_TQ_CORRUPT_SYMBOLS_OFFSET, TRUE }
	};
	g_autoptr(GBytes) good = NULL;
	gsize length;
	gsize n;
	guint i;

	for (i = 0; i < G_N_ELEMENTS(cases); i++) {
		g_autoptr(GBytes) bytes = NULL;

		bytes = lf_tq_qbn(cases[i].symbols, cases[i].corrupt);
		assert_qbn_fails(bytes, "corrupt");
	}

	/* every truncation of both variants fails cleanly */
	for (i = 0; i < 2; i++) {
		g_clear_pointer(&good, g_bytes_unref);
		good = lf_tq_qbn(i == 1, LF_TQ_CORRUPT_NONE);
		length = g_bytes_get_size(good);
		for (n = 0; n < length; n++) {
			g_autoptr(GBytes) part = NULL;
			g_autoptr(LfQbnFile) qbn = NULL;
			g_autoptr(GError) error = NULL;

			part = g_bytes_new_from_bytes(good, 0, n);
			qbn = lf_qbn_file_new_from_bytes(part, &error);
			g_assert_null(qbn);
			g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		}
	}

	/* a missing file is an I/O error naming nothing in our domain */
	{
		g_autoptr(LfQbnFile) qbn = NULL;
		g_autoptr(GError) error = NULL;

		qbn = lf_qbn_file_new_from_file("/nonexistent/QUEST.QBN", &error);
		g_assert_null(qbn);
		g_assert_nonnull(error);
	}
}

static void
test_qbn_from_file(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfQbnFile) qbn = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;

	/* the isolated per-test data directory, never the real home */
	bytes = lf_tq_qbn(TRUE, LF_TQ_CORRUPT_NONE);
	g_assert_cmpint(g_mkdir_with_parents(g_get_user_data_dir(), 0700), ==, 0);
	path = g_build_filename(g_get_user_data_dir(), "TEST0000.QBN", NULL);
	g_assert_true(g_file_set_contents(path, g_bytes_get_data(bytes, NULL),
	                                  (gssize)g_bytes_get_size(bytes), &error));
	qbn = lf_qbn_file_new_from_file(path, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_qbn_file_get_section_count(qbn, LF_QBN_SECTION_ACTION), ==,
	                 LF_TQ_ACTION_COUNT);
	g_clear_object(&qbn);

	/* a broken file's error names the path */
	g_clear_pointer(&bytes, g_bytes_unref);
	bytes = lf_tq_qbn(FALSE, LF_TQ_CORRUPT_ARGS_ZERO);
	g_assert_true(g_file_set_contents(path, g_bytes_get_data(bytes, NULL),
	                                  (gssize)g_bytes_get_size(bytes), &error));
	qbn = lf_qbn_file_new_from_file(path, &error);
	g_assert_null(qbn);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_nonnull(strstr(error->message, "TEST0000.QBN"));
}

/* --- QRC --- */

/* the plain text of message @index (text tokens only) */
static gchar *
message_text(
	LfQrcFile *qrc,
	guint      index
){
	g_autoptr(GPtrArray) tokens = NULL;
	g_autoptr(GError) error = NULL;
	GString *text;
	guint i;

	tokens = lf_qrc_file_get_tokens(qrc, index, &error);
	g_assert_no_error(error);
	text = g_string_new(NULL);
	for (i = 0; i < tokens->len; i++) {
		const LfTextToken *token;

		token = (const LfTextToken *)g_ptr_array_index(tokens, i);
		if (token->type == LF_TEXT_TOKEN_TEXT)
			g_string_append(text, token->text);
		else
			g_string_append_printf(text, "<%s>",
			                       lf_enum_to_nick(LF_TYPE_TEXT_TOKEN_TYPE, (gint)token->type));
	}
	return g_string_free(text, FALSE);
}

static void
test_qrc(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfQrcFile) qrc = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) record = NULL;
	g_autoptr(GPtrArray) tokens = NULL;
	g_autofree gchar *text = NULL;

	bytes = lf_tq_qrc();
	qrc = lf_qrc_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);

	g_assert_cmpuint(lf_qrc_file_get_record_count(qrc), ==, 5);
	g_assert_cmpuint(lf_qrc_file_get_duplicate_count(qrc), ==, 1);
	g_assert_cmpuint(lf_qrc_file_get_slack_bytes(qrc), ==, 1);
	g_assert_cmpint(lf_qrc_file_get_record_id(qrc, 0), ==, 1000);
	g_assert_cmpint(lf_qrc_file_get_record_id(qrc, 2), ==, 1001);
	g_assert_cmpint(lf_qrc_file_get_record_id(qrc, 5), ==, -1);
	g_assert_cmpint(lf_qrc_file_find_record(qrc, 1001), ==, 1);
	g_assert_cmpint(lf_qrc_file_find_record(qrc, 1003), ==, 4);
	g_assert_cmpint(lf_qrc_file_find_record(qrc, 999), ==, -1);

	text = message_text(qrc, 0);
	g_assert_cmpstr(text, ==, "Find the letter.<justify-center>");
	g_clear_pointer(&text, g_free);
	text = message_text(qrc, 1);
	g_assert_cmpstr(text, ==, "Thank you.<justify-left>Go now.");
	g_clear_pointer(&text, g_free);
	text = message_text(qrc, 2);
	g_assert_cmpstr(text, ==, "A second copy.");
	g_clear_pointer(&text, g_free);
	text = message_text(qrc, 3);
	g_assert_cmpstr(text, ==, "Ask _contact_ in __cave_ for =timer_ days, %pcn."
	                "<subrecord-separator>Or _contact_ again.");
	g_clear_pointer(&text, g_free);
	text = message_text(qrc, 4);
	g_assert_cmpstr(text, ==, "");

	/* by id: the first of a duplicated id */
	tokens = lf_qrc_file_get_tokens_by_id(qrc, 1001, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(((const LfTextToken *)g_ptr_array_index(tokens, 0))->text, ==, "Thank you.");
	g_assert_null(lf_qrc_file_get_tokens_by_id(qrc, 999, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_null(lf_qrc_file_get_tokens(qrc, 5, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* raw bytes include the terminator */
	record = lf_qrc_file_get_record_bytes(qrc, 2);
	g_assert_cmpuint(g_bytes_get_size(record), ==, strlen("A second copy.") + 1);
	g_assert_cmpuint(((const guint8 *)g_bytes_get_data(record, NULL))[14], ==, 0xfe);
	g_assert_null(lf_qrc_file_get_record_bytes(qrc, 5));
}

static void
test_qrc_variables(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfQrcFile) qrc = NULL;
	g_autoptr(LfQbnFile) qbn = NULL;
	g_auto(GStrv) names = NULL;
	g_auto(GStrv) none = NULL;
	guint i;

	bytes = lf_tq_qrc();
	qrc = lf_qrc_file_new_from_bytes(bytes, NULL);
	g_assert_nonnull(qrc);

	names = lf_qrc_file_get_variables(qrc, 3);
	g_assert_cmpuint(g_strv_length(names), ==, 3);
	g_assert_cmpstr(names[0], ==, "contact");
	g_assert_cmpstr(names[1], ==, "cave");
	g_assert_cmpstr(names[2], ==, "timer");
	none = lf_qrc_file_get_variables(qrc, 0);
	g_assert_cmpuint(g_strv_length(none), ==, 0);
	g_assert_null(lf_qrc_file_get_variables(qrc, 5));

	/* the macro names hash to the QBN records they stand for */
	qbn = load_qbn(FALSE, LF_TQ_CORRUPT_NONE);
	g_assert_cmpint(lf_qbn_file_find_hash(qbn, LF_QBN_SECTION_PERSON,
	                                      lf_qbn_hash_symbol(names[0])), ==, 0);
	g_assert_cmpint(lf_qbn_file_find_hash(qbn, LF_QBN_SECTION_PLACE,
	                                      lf_qbn_hash_symbol(names[1])), ==, 0);
	g_assert_cmpint(lf_qbn_file_find_hash(qbn, LF_QBN_SECTION_CLOCK,
	                                      lf_qbn_hash_symbol(names[2])), ==, 0);

	/* every message the QBN names exists */
	for (i = 0; i < lf_qbn_file_get_section_count(qbn, LF_QBN_SECTION_ACTION); i++) {
		const LfQbnAction *a;

		a = lf_qbn_file_get_action(qbn, i);
		if (a->message != LF_QBN_NO_MESSAGE)
			g_assert_cmpint(lf_qrc_file_find_record(qrc, a->message), >=, 0);
	}
}

static GBytes *
patched(
	GBytes *good,
	gsize   offset,
	guint8  value
){
	GByteArray *copy;

	copy = g_byte_array_new();
	g_byte_array_append(copy, g_bytes_get_data(good, NULL), (guint)g_bytes_get_size(good));
	copy->data[offset] = value;
	return g_byte_array_free_to_bytes(copy);
}

static void
test_qrc_malformed(void)
{
	g_autoptr(GBytes) good = NULL;
	gsize length;
	gsize n;
	guint i;

	good = lf_tq_qrc();
	length = g_bytes_get_size(good);

	/* prefixes: every one either fails or yields readable messages */
	for (n = 0; n < length; n++) {
		g_autoptr(GBytes) part = NULL;
		g_autoptr(LfQrcFile) qrc = NULL;
		g_autoptr(GError) error = NULL;

		part = g_bytes_new_from_bytes(good, 0, n);
		qrc = lf_qrc_file_new_from_bytes(part, &error);
		if (qrc == NULL) {
			g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
			continue;
		}
		for (i = 0; i < lf_qrc_file_get_record_count(qrc); i++) {
			g_autoptr(GPtrArray) tokens = NULL;

			tokens = lf_qrc_file_get_tokens(qrc, i, NULL);
			g_assert_nonnull(tokens);
		}
	}

	{
		/* index length not a multiple of 6 */
		g_autoptr(GBytes) bad = NULL;
		g_autoptr(LfQrcFile) qrc = NULL;
		g_autoptr(GError) error = NULL;

		bad = patched(good, 0, 37);
		qrc = lf_qrc_file_new_from_bytes(bad, &error);
		g_assert_null(qrc);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
	{
		/* the terminator entry turned into a message id */
		g_autoptr(GBytes) bad = NULL;
		g_autoptr(LfQrcFile) qrc = NULL;
		g_autoptr(GError) error = NULL;

		bad = patched(good, 2 + 6 * 5 + 1, 0x03);
		qrc = lf_qrc_file_new_from_bytes(bad, &error);
		g_assert_null(qrc);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
	{
		/* an offset inside the index */
		g_autoptr(GBytes) bad = NULL;
		g_autoptr(LfQrcFile) qrc = NULL;
		g_autoptr(GError) error = NULL;

		bad = patched(good, 2 + 2, 4);
		qrc = lf_qrc_file_new_from_bytes(bad, &error);
		g_assert_null(qrc);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
	{
		/* the last message loses its terminator */
		g_autoptr(GBytes) bad = NULL;
		g_autoptr(LfQrcFile) qrc = NULL;
		g_autoptr(GError) error = NULL;

		bad = patched(good, length - 1, 'x');
		qrc = lf_qrc_file_new_from_bytes(bad, &error);
		g_assert_null(qrc);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/formats/qbn/hash", test_hash);
	g_test_add_func("/formats/qbn/opcode-table", test_opcode_table);
	g_test_add_func("/formats/qbn/sections", test_qbn_sections);
	g_test_add_func("/formats/qbn/records", test_qbn_records);
	g_test_add_func("/formats/qbn/actions", test_qbn_actions);
	g_test_add_func("/formats/qbn/symbols", test_qbn_symbols);
	g_test_add_func("/formats/qbn/anomalies", test_qbn_anomalies);
	g_test_add_func("/formats/qbn/malformed", test_qbn_malformed);
	g_test_add_func("/formats/qbn/from-file", test_qbn_from_file);
	g_test_add_func("/formats/qrc/messages", test_qrc);
	g_test_add_func("/formats/qrc/variables", test_qrc_variables);
	g_test_add_func("/formats/qrc/malformed", test_qrc_malformed);
	return g_test_run();
}
