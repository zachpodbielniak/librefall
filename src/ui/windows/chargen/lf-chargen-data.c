/*
 * lf-chargen-data.c - what character creation reads from ARENA2
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The data side of character creation:
 *
 * - the class questionnaire: the 40 questions of TEXT.RSC record 9000
 *   (Daggerfall Unity's CreateCharClassQuestions.GetQuestions splits
 *   them the same way) and the path of every answer, read from the
 *   user's FALL.EXE (a known build's offset, else a structural scan)
 *   with data/tables/class-questions.yaml as the fallback;
 * - the BIOG questionnaires and the effect bookkeeping of BiogFile
 *   (AddEffect, DigestRepChanges, GenerateBackstory);
 * - TEXT.RSC records as lines with the biography macros of
 *   BiogFileMCP (%ra, %bn, %fn, %mn, %imp, %hpn, %hpw, %r1 .. %r5,
 *   %q1 .. %q12 and their a/b forms) expanded.
 *
 * Ported from Daggerfall Unity (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop).  Divergences: %imp takes a first name from the
 * Imperial NAMEGEN bank instead of DFU's fixed list, and the names of
 * a backstory come from one draw of the session's random source.  See
 * docs/ui/chargen.org and docs/licenses.org.
 */

#include "librefall.h"
#include "ui/windows/chargen/lf-chargen-private.h"

#include <string.h>

/* the table of class-questions.yaml */
#define LF_CHARGEN_QUESTIONS_TABLE "class-questions"

/* the size of the answer table in FALL.EXE */
#define ANSWER_TABLE_SIZE (LF_CHARGEN_QUESTION_POOL * LF_CHARGEN_CLASS_ANSWERS)

/* the default backstory of class N is this record plus N */
#define BACKSTORY_BASE (LF_BIOG_DEFAULT_BACKSTORY_BASE)

/* the macro seeds of BiogFileMCP added to the backstory's seed */
#define SEED_FEMALE   (123u)
#define SEED_MALE     (9543u)
#define SEED_IMPERIAL (777u)

/* ------------------------------------------------------------------ */
/* the answer table                                                    */
/* ------------------------------------------------------------------ */

/* 40 rows, each a permutation of 0, 1, 2 */
static gboolean
valid_answer_table(const guint8 *data)
{
	guint row;

	for (row = 0; row < LF_CHARGEN_QUESTION_POOL; row++) {
		const guint8 *r;

		r = data + row * LF_CHARGEN_CLASS_ANSWERS;
		if (r[0] > 2 || r[1] > 2 || r[2] > 2 || r[0] == r[1] || r[0] == r[2] || r[1] == r[2])
			return FALSE;
	}
	return TRUE;
}

/*
 * lf_chargen_data_find_answer_table:
 * A matching size row of the table is trusted only when its offset
 * validates; the scan accepts a single validating offset, never one of
 * several.
 */
gint64
lf_chargen_data_find_answer_table(
	GBytes    *fall_exe,
	LfTables  *tables,
	gchar    **out_source
){
	g_autoptr(GVariant) rows = NULL;
	const guint8 *data;
	gsize size;
	gint64 found;
	gsize offset;
	guint matches;

	g_return_val_if_fail(fall_exe != NULL, -1);

	data = (const guint8 *)g_bytes_get_data(fall_exe, &size);
	if (out_source != NULL)
		*out_source = NULL;
	if (size < ANSWER_TABLE_SIZE)
		return -1;

	/* --- 1. a known build --- */
	rows = tables != NULL ? lf_tables_lookup(tables, LF_CHARGEN_QUESTIONS_TABLE, "fall-exe") : NULL;
	if (rows != NULL && g_variant_is_of_type(rows, G_VARIANT_TYPE("av"))) {
		guint i;

		for (i = 0; i < g_variant_n_children(rows); i++) {
			g_autofree gchar *base = NULL;
			g_autofree gchar *name = NULL;
			gint64 row_size;
			gint64 row_offset;

			base = g_strdup_printf("fall-exe/%u", i);
			{
				g_autofree gchar *path_size = g_strdup_printf("%s/size", base);
				g_autofree gchar *path_offset = g_strdup_printf("%s/offset", base);
				g_autofree gchar *path_name = g_strdup_printf("%s/name", base);

				if (!lf_tables_lookup_int(tables, LF_CHARGEN_QUESTIONS_TABLE, path_size,
				                          &row_size) ||
				    !lf_tables_lookup_int(tables, LF_CHARGEN_QUESTIONS_TABLE, path_offset,
				                          &row_offset))
					continue;
				name = lf_tables_lookup_string(tables, LF_CHARGEN_QUESTIONS_TABLE, path_name);
			}
			if ((gsize)row_size != size || row_offset < 0 ||
			    (gsize)row_offset + ANSWER_TABLE_SIZE > size)
				continue;
			if (!valid_answer_table(data + row_offset))
				continue;
			if (out_source != NULL)
				*out_source = g_strdup_printf("fall-exe %s", name != NULL ? name : "known");
			return row_offset;
		}
	}

	/* --- 2. the structural scan --- */
	found = -1;
	matches = 0;
	for (offset = 0; offset + ANSWER_TABLE_SIZE <= size; offset++) {
		if (data[offset] > 2)
			continue;
		if (valid_answer_table(data + offset)) {
			found = (gint64)offset;
			matches++;
			if (matches > 1)
				break;
		}
	}
	if (matches != 1)
		return -1;
	if (out_source != NULL)
		*out_source = g_strdup("fall-exe scan");
	return found;
}

/* the fallback rows of class-questions.yaml */
static gboolean
table_from_yaml(
	LfTables  *tables,
	guint8    *table,
	GError   **error
){
	guint row;
	guint column;

	for (row = 0; row < LF_CHARGEN_QUESTION_POOL; row++) {
		for (column = 0; column < LF_CHARGEN_CLASS_ANSWERS; column++) {
			g_autofree gchar *path = NULL;
			gint64 value;

			path = g_strdup_printf("answers/%u/%u", row, column);
			if (!lf_tables_lookup_int(tables, LF_CHARGEN_QUESTIONS_TABLE, path, &value) ||
			    value < 0 || value > 2) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "class-questions.yaml: answers/%u/%u is missing or not 0 .. 2",
				            row, column);
				return FALSE;
			}
			table[row * LF_CHARGEN_CLASS_ANSWERS + column] = (guint8)value;
		}
	}
	if (!valid_answer_table(table)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "class-questions.yaml: a row of answers is not a permutation of 0, 1, 2");
		return FALSE;
	}
	return TRUE;
}

gboolean
lf_chargen_data_load_answer_table(
	LfVfs     *vfs,
	LfTables  *tables,
	guint8    *table,
	gchar    **out_source,
	GError   **error
){
	g_autofree gchar *path = NULL;

	g_return_val_if_fail(table != NULL, FALSE);

	if (out_source != NULL)
		*out_source = NULL;

	/* --- the user's FALL.EXE --- */
	path = vfs != NULL ? lf_items_file_find(vfs) : NULL;
	if (path != NULL) {
		g_autoptr(GMappedFile) mapped = NULL;
		g_autoptr(GBytes) bytes = NULL;
		g_autoptr(GError) local = NULL;
		gint64 offset;

		mapped = g_mapped_file_new(path, FALSE, &local);
		if (mapped != NULL) {
			bytes = g_mapped_file_get_bytes(mapped);
			offset = lf_chargen_data_find_answer_table(bytes, tables, out_source);
			if (offset >= 0) {
				memcpy(table, (const guint8 *)g_bytes_get_data(bytes, NULL) + offset,
				       ANSWER_TABLE_SIZE);
				return TRUE;
			}
			g_debug("chargen: no class questionnaire table in %s; using the fallback", path);
		} else {
			g_debug("chargen: %s: %s", path, local->message);
		}
	}

	/* --- the fallback table --- */
	if (tables == NULL || !table_from_yaml(tables, table, error))
		return FALSE;
	if (out_source != NULL) {
		g_free(*out_source);
		*out_source = g_strdup("table");
	}
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* TEXT.RSC records                                                    */
/* ------------------------------------------------------------------ */

/*
 * record_raw_lines:
 * The text of a record's first alternative as lines: text tokens join,
 * line breaks (justify, new line, end of page) end a line, and a second
 * break in a row gives an empty line (GenerateBackstory's rule).
 */
static GPtrArray *
record_raw_lines(
	LfTextRsc *text,
	gint       record
){
	g_autoptr(GPtrArray) tokens = NULL;
	g_autoptr(GString) line = NULL;
	GPtrArray *lines;
	gboolean last_break;
	guint i;

	if (text == NULL || record < 0)
		return NULL;
	tokens = lf_text_rsc_get_tokens(text, (guint)record, NULL);
	if (tokens == NULL)
		return NULL;

	lines = g_ptr_array_new_with_free_func(g_free);
	line = g_string_new(NULL);
	last_break = FALSE;
	for (i = 0; i < tokens->len; i++) {
		const LfTextToken *token;

		token = (const LfTextToken *)g_ptr_array_index(tokens, i);
		if (token->type == LF_TEXT_TOKEN_SUBRECORD_SEPARATOR)
			break;
		switch (token->type) {
		case LF_TEXT_TOKEN_TEXT:
			if (token->text != NULL)
				g_string_append(line, token->text);
			last_break = FALSE;
			break;
		case LF_TEXT_TOKEN_NEW_LINE:
		case LF_TEXT_TOKEN_JUSTIFY_LEFT:
		case LF_TEXT_TOKEN_JUSTIFY_CENTER:
		case LF_TEXT_TOKEN_END_OF_PAGE:
			if (line->len > 0) {
				g_ptr_array_add(lines, g_strdup(line->str));
				g_string_truncate(line, 0);
			} else if (last_break) {
				g_ptr_array_add(lines, g_strdup(""));
			}
			last_break = TRUE;
			break;
		default:
			break;
		}
	}
	if (line->len > 0)
		g_ptr_array_add(lines, g_strdup(line->str));
	return lines;
}

/* the first text of a record (BiogFileMCP's GetRSCTokens(id)[0].text) */
static gchar *
record_first_text(
	LfTextRsc *text,
	gint       record
){
	g_autoptr(GPtrArray) tokens = NULL;
	guint i;

	if (text == NULL || record < 0)
		return NULL;
	tokens = lf_text_rsc_get_tokens(text, (guint)record, NULL);
	if (tokens == NULL)
		return NULL;
	for (i = 0; i < tokens->len; i++) {
		const LfTextToken *token;

		token = (const LfTextToken *)g_ptr_array_index(tokens, i);
		if (token->type == LF_TEXT_TOKEN_TEXT && token->text != NULL)
			return g_strdup(token->text);
	}
	return NULL;
}

/* "N." (optionally after "{" and spaces) starts question N; 0 otherwise */
static guint
question_number(
	const gchar  *line,
	const gchar **out_rest
){
	const gchar *p;
	guint number;

	p = line;
	while (*p == ' ' || *p == '{')
		p++;
	if (!g_ascii_isdigit(*p))
		return 0;
	number = 0;
	while (g_ascii_isdigit(*p)) {
		number = number * 10 + (guint)(*p - '0');
		if (number > 1000)
			return 0;
		p++;
	}
	if (*p != '.')
		return 0;
	if (out_rest != NULL)
		*out_rest = p + 1;
	return number;
}

/* a copy of @line without trailing spaces and stray '{' braces */
static gchar *
clean_line(const gchar *line)
{
	gchar *copy;
	gsize length;

	copy = g_strdup(line);
	g_strdelimit(copy, "{}", ' ');
	length = strlen(copy);
	while (length > 0 && g_ascii_isspace(copy[length - 1]))
		copy[--length] = '\0';
	return copy;
}

/*
 * lf_chargen_data_class_question_lines:
 * GetQuestions: question N starts at the line beginning with "N." and
 * runs to the next question; the number is removed and the leading
 * spaces of the first line trimmed.
 */
gchar **
lf_chargen_data_class_question_lines(
	LfTextRsc *text,
	guint      index
){
	g_autoptr(GPtrArray) lines = NULL;
	g_autoptr(GPtrArray) out = NULL;
	gboolean inside;
	guint i;

	if (index >= LF_CHARGEN_QUESTION_POOL)
		return NULL;
	lines = record_raw_lines(text, LF_CHARGEN_QUESTION_RECORD);
	if (lines == NULL)
		return NULL;

	out = g_ptr_array_new_with_free_func(g_free);
	inside = FALSE;
	for (i = 0; i < lines->len; i++) {
		const gchar *line;
		const gchar *rest;
		guint number;

		line = (const gchar *)g_ptr_array_index(lines, i);
		rest = NULL;
		number = question_number(line, &rest);
		if (number != 0) {
			if (inside)
				break;
			if (number == index + 1) {
				inside = TRUE;
				g_ptr_array_add(out, g_strstrip(clean_line(rest)));
			}
			continue;
		}
		if (inside) {
			gchar *cleaned;
			const gchar *q;

			/* blank lines (the closing "{" included) are dropped */
			cleaned = clean_line(line);
			for (q = cleaned; *q == ' '; q++)
				;
			if (*q == '\0') {
				g_free(cleaned);
				continue;
			}
			g_ptr_array_add(out, cleaned);
		}
	}
	if (!inside)
		return NULL;
	g_ptr_array_add(out, NULL);
	return (gchar **)g_ptr_array_free(g_steal_pointer(&out), FALSE);
}

/* ------------------------------------------------------------------ */
/* macros                                                              */
/* ------------------------------------------------------------------ */

/* the names of one expansion pass, drawn once (DFU seeds per macro) */
typedef struct {
	gboolean drawn;
	gchar   *bn;
	gchar   *fn;
	gchar   *mn;
	gchar   *imp;
} MacroNames;

static void
macro_names_clear(MacroNames *names)
{
	g_free(names->bn);
	g_free(names->fn);
	g_free(names->mn);
	g_free(names->imp);
	memset(names, 0, sizeof(MacroNames));
}

/* a name with the classic generator seeded at @seed; "" without NAMEGEN */
static gchar *
seeded_name(
	LfChargen      *self,
	LfNameBank      bank,
	LfMobileGender  gender,
	guint32         seed,
	gboolean        first_only
){
	LfRandom *random;
	gchar *name;

	if (self->names == NULL)
		return g_strdup("");
	random = lf_chargen_get_random(self);
	lf_random_classic_seed(random, seed);
	if (first_only)
		name = lf_name_generator_first_name(self->names, bank, gender, random);
	else
		name = lf_name_generator_full_name(self->names, bank, gender, random);
	return name != NULL ? name : g_strdup("");
}

static void
draw_names(
	LfChargen  *self,
	MacroNames *names
){
	LfNameBank bank;
	guint32 seed;

	if (names->drawn)
		return;
	names->drawn = TRUE;
	bank = lf_name_generator_bank_for_race(self->document->race);
	seed = lf_random_next_u32(lf_chargen_get_random(self));
	names->bn = seeded_name(self, bank, LF_MOBILE_GENDER_MALE, seed, FALSE);
	names->fn = seeded_name(self, bank, LF_MOBILE_GENDER_FEMALE, seed + SEED_FEMALE, FALSE);
	names->mn = seeded_name(self, bank, LF_MOBILE_GENDER_MALE, seed + SEED_MALE, FALSE);
	names->imp = seeded_name(self, LF_NAME_BANK_IMPERIAL, LF_MOBILE_GENDER_MALE,
	                         seed + SEED_IMPERIAL, TRUE);
}

/* BiogFileMCP.GetChangeStr */
static const gchar *
change_word(gint value)
{
	if (value == 0)
		return "unchanged";
	return value < 0 ? "lower" : "higher";
}

/*
 * the text records the answers named for question @question (the n-th
 * tagged "#", "!" or "?" effect of that question)
 */
static gchar *
question_macro(
	LfChargen *self,
	guint      question,
	guint      nth
){
	guint seen;
	guint i;

	if (self->effects == NULL)
		return NULL;
	seen = 0;
	for (i = 0; i < self->effects->len; i++) {
		const gchar *effect;
		g_auto(GStrv) fields = NULL;
		gint64 tagged;
		gint64 record;

		effect = (const gchar *)g_ptr_array_index(self->effects, i);
		if (effect[0] != '#' && effect[0] != '!' && effect[0] != '?')
			continue;
		fields = g_strsplit(effect, " ", 3);
		if (fields[0] == NULL || fields[1] == NULL ||
		    !g_ascii_string_to_signed(fields[1], 10, 0, LF_BIOG_QUESTION_COUNT - 1, &tagged, NULL) ||
		    !g_ascii_string_to_signed(fields[0] + 1, 10, 0, G_MAXUINT16, &record, NULL))
			continue;
		if ((guint)tagged != question)
			continue;
		if (seen == nth)
			return record_first_text(self->text, (gint)record);
		seen++;
	}
	return NULL;
}

/* the expansion of one macro name (without '%'); NULL when unknown */
static gchar *
macro_value(
	LfChargen   *self,
	MacroNames  *names,
	const gchar *macro
){
	LfRaceTemplate *race;
	guint number;
	gchar suffix;

	race = lf_chargen_get_race_template(self, self->document->race);
	if (strcmp(macro, "ra") == 0)
		return g_strdup(race != NULL && race->name != NULL ? race->name : "");
	if (strcmp(macro, "hpn") == 0)
		return g_strdup(race != NULL && race->home_province != NULL ? race->home_province : "");
	if (strcmp(macro, "hpw") == 0)
		return g_strdup(race != NULL && race->home_feature != NULL ? race->home_feature : "");
	if (strcmp(macro, "bn") == 0 || strcmp(macro, "fn") == 0 || strcmp(macro, "mn") == 0 ||
	    strcmp(macro, "imp") == 0) {
		draw_names(self, names);
		if (macro[0] == 'b')
			return g_strdup(names->bn);
		if (macro[0] == 'f')
			return g_strdup(names->fn);
		if (macro[0] == 'm')
			return g_strdup(names->mn);
		return g_strdup(names->imp);
	}
	if (macro[0] == 'r' && macro[1] >= '1' && macro[1] <= '5' && macro[2] == '\0')
		return g_strdup(change_word(self->rep_changes[macro[1] - '1']));
	if (macro[0] == 'q' && g_ascii_isdigit(macro[1])) {
		number = (guint)(macro[1] - '0');
		suffix = macro[2];
		if (g_ascii_isdigit(macro[2])) {
			number = number * 10 + (guint)(macro[2] - '0');
			suffix = macro[3];
			if (suffix != '\0' && macro[4] != '\0')
				return NULL;
		} else if (suffix != '\0' && macro[3] != '\0') {
			return NULL;
		}
		if (number < 1 || number > LF_BIOG_QUESTION_COUNT ||
		    (suffix != '\0' && suffix != 'a' && suffix != 'b'))
			return NULL;
		{
			gchar *value;

			value = question_macro(self, number - 1,
			                       suffix == '\0' ? 0 : (suffix == 'a' ? 1 : 2));
			return value != NULL ? value : g_strdup("");
		}
	}
	return NULL;
}

/*
 * expand:
 * Replaces every %macro of @line.  A macro is the longest run of
 * lowercase letters and digits after '%' that names a known macro (so
 * "%q1." and "%q12" both work); unknown ones stay as written.
 */
static gchar *
expand(
	LfChargen   *self,
	MacroNames  *names,
	const gchar *line
){
	GString *out;
	const gchar *p;

	out = g_string_new(NULL);
	p = line;
	while (*p != '\0') {
		const gchar *start;
		gsize run;
		gboolean done;

		if (*p != '%') {
			g_string_append_c(out, *p++);
			continue;
		}
		start = p + 1;
		run = 0;
		while (g_ascii_islower(start[run]) || g_ascii_isdigit(start[run]))
			run++;
		done = FALSE;
		while (run > 0 && !done) {
			g_autofree gchar *macro = NULL;
			g_autofree gchar *value = NULL;

			macro = g_strndup(start, run);
			value = macro_value(self, names, macro);
			if (value != NULL) {
				g_string_append(out, value);
				p = start + run;
				done = TRUE;
			} else {
				run--;
			}
		}
		if (!done)
			g_string_append_c(out, *p++);
	}
	return g_string_free(out, FALSE);
}

gchar **
lf_chargen_data_record_lines(
	LfChargen *self,
	gint       record
){
	g_autoptr(GPtrArray) lines = NULL;
	GPtrArray *out;
	MacroNames names;
	guint i;

	g_return_val_if_fail(LF_IS_CHARGEN(self), NULL);

	lines = record_raw_lines(self->text, record);
	if (lines == NULL)
		return NULL;
	memset(&names, 0, sizeof(names));
	out = g_ptr_array_new();
	for (i = 0; i < lines->len; i++)
		g_ptr_array_add(out, expand(self, &names, (const gchar *)g_ptr_array_index(lines, i)));
	g_ptr_array_add(out, NULL);
	macro_names_clear(&names);
	return (gchar **)g_ptr_array_free(out, FALSE);
}

gchar *
lf_chargen_data_record_text(
	LfChargen *self,
	gint       record
){
	g_auto(GStrv) lines = NULL;

	lines = lf_chargen_data_record_lines(self, record);
	if (lines == NULL)
		return NULL;
	return g_strjoinv("\n", lines);
}

/* ------------------------------------------------------------------ */
/* biography                                                           */
/* ------------------------------------------------------------------ */

LfBiogFile *
lf_chargen_data_load_biog(
	LfChargen  *self,
	gint        class_index,
	gint        variant,
	GError    **error
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autofree gchar *name = NULL;

	g_return_val_if_fail(LF_IS_CHARGEN(self), NULL);

	session = (LfSession *)g_weak_ref_get(&self->session);
	if (session == NULL || lf_session_get_vfs(session) == NULL || class_index < 0 || variant < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no biography questionnaire");
		return NULL;
	}
	name = lf_biog_file_get_filename((guint)class_index, (guint)variant);
	bytes = lf_vfs_map_arena2(lf_session_get_vfs(session), name, error);
	if (bytes == NULL)
		return NULL;
	return lf_biog_file_new_from_bytes(bytes, error);
}

GArray *
lf_chargen_data_biography_variants(
	LfChargen *self,
	gint       class_index
){
	g_autoptr(LfSession) session = NULL;
	GArray *variants;
	gint variant;

	g_return_val_if_fail(LF_IS_CHARGEN(self), NULL);

	variants = g_array_new(FALSE, FALSE, sizeof(gint));
	session = (LfSession *)g_weak_ref_get(&self->session);
	if (session == NULL || lf_session_get_vfs(session) == NULL || class_index < 0)
		return variants;
	for (variant = 0; variant < LF_CHARGEN_BIOGRAPHY_VARIANTS; variant++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *path = NULL;

		name = lf_biog_file_get_filename((guint)class_index, (guint)variant);
		path = lf_vfs_find_arena2(lf_session_get_vfs(session), name);
		if (path != NULL)
			g_array_append_val(variants, variant);
	}
	return variants;
}

/* BiogFile.AddEffect */
void
lf_chargen_data_add_effect(
	LfChargen   *self,
	const gchar *effect,
	guint        question
){
	g_return_if_fail(LF_IS_CHARGEN(self));
	g_return_if_fail(effect != NULL);

	if (self->effects == NULL)
		self->effects = g_ptr_array_new_with_free_func(g_free);
	if (effect[0] == '#' || effect[0] == '!' || effect[0] == '?')
		g_ptr_array_add(self->effects, g_strdup_printf("%s %u", effect, question));
	else
		g_ptr_array_add(self->effects, g_strdup(effect));
}

/* BiogFile.DigestRepChanges: social group effects only */
void
lf_chargen_data_digest_reputation(LfChargen *self)
{
	guint i;

	g_return_if_fail(LF_IS_CHARGEN(self));

	memset(self->rep_changes, 0, sizeof(self->rep_changes));
	if (self->effects == NULL)
		return;
	for (i = 0; i < self->effects->len; i++) {
		g_autoptr(LfBiogEffect) parsed = NULL;
		const gchar *effect;

		effect = (const gchar *)g_ptr_array_index(self->effects, i);
		if (effect[0] != 'r' || effect[1] == 'f')
			continue;
		parsed = lf_biog_effect_parse(effect, NULL);
		if (parsed == NULL || parsed->kind != LF_BIOG_EFFECT_REPUTATION || parsed->id < 0 ||
		    parsed->id >= LF_SOCIAL_GROUP_COUNT)
			continue;
		self->rep_changes[parsed->id] += parsed->value;
	}
}

/*
 * lf_chargen_data_generate_backstory:
 * The record is the BIOG file's "#id" or 4116 + the class index; its
 * macros see the tagged text effects of self->effects.
 */
gchar **
lf_chargen_data_generate_backstory(LfChargen *self)
{
	gchar **lines;
	gint record;

	g_return_val_if_fail(LF_IS_CHARGEN(self), NULL);

	record = -1;
	if (self->biog != NULL)
		record = lf_biog_file_get_backstory_id(self->biog);
	if (record < 0 && self->document->class_index >= 0)
		record = BACKSTORY_BASE + self->document->class_index;
	lines = lf_chargen_data_record_lines(self, record);
	if (lines == NULL)
		lines = g_new0(gchar *, 1);
	return lines;
}

/* the reputation note: record 35 with %r1 .. %r5, or librefall's summary */
gchar *
lf_chargen_data_reputation_message(LfChargen *self)
{
	static const gchar * const groups[LF_SOCIAL_GROUP_COUNT] = {
		"commoners", "merchants", "scholars", "nobility", "underworld"
	};
	GString *text;
	gchar *record;
	guint i;

	g_return_val_if_fail(LF_IS_CHARGEN(self), NULL);

	record = lf_chargen_data_record_text(self, LF_CHARGEN_TEXT_REPUTATION_CHANGE);
	if (record != NULL)
		return record;
	text = g_string_new("Your reputation:");
	for (i = 0; i < LF_SOCIAL_GROUP_COUNT; i++)
		g_string_append_printf(text, "%s %s %s", i == 0 ? "" : ",", groups[i],
		                       change_word(self->rep_changes[i]));
	return g_string_free(text, FALSE);
}
