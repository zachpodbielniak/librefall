/*
 * lf-biog-file.c - Daggerfall BIOG??T0.TXT biography questionnaire reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/API/BiogFile.cs
 * (constructor parsing, ApplyPlayerEffect() and GenerateBackstory()
 * effect syntax)
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License.
 *
 * File layout (DOS text, CRLF):
 *   [#id]                  optional custom backstory TEXT.RSC id
 *   N. question line 1     twelve questions, numbered "1." .. "12."
 *      question line 2     optional second line (no '.' at column 1/2)
 *   a. answer text         answers: a letter then '.' at column 1
 *      effect              indented effect lines until the next answer
 *   blank lines separate questions
 */

#include "librefall.h"
#include "formats/lf-text-lines-private.h"

#include <string.h>

G_DEFINE_ENUM_TYPE(LfBiogEffectKind, lf_biog_effect_kind,
	G_DEFINE_ENUM_VALUE(LF_BIOG_EFFECT_SKILL, "skill"),
	G_DEFINE_ENUM_VALUE(LF_BIOG_EFFECT_GOLD, "gold"),
	G_DEFINE_ENUM_VALUE(LF_BIOG_EFFECT_ITEM, "item"),
	G_DEFINE_ENUM_VALUE(LF_BIOG_EFFECT_REPUTATION, "reputation"),
	G_DEFINE_ENUM_VALUE(LF_BIOG_EFFECT_FACTION_REPUTATION, "faction-reputation"),
	G_DEFINE_ENUM_VALUE(LF_BIOG_EFFECT_RESIST_POISON, "resist-poison"),
	G_DEFINE_ENUM_VALUE(LF_BIOG_EFFECT_FATIGUE, "fatigue"),
	G_DEFINE_ENUM_VALUE(LF_BIOG_EFFECT_REACTION, "reaction"),
	G_DEFINE_ENUM_VALUE(LF_BIOG_EFFECT_RESIST_DISEASE, "resist-disease"),
	G_DEFINE_ENUM_VALUE(LF_BIOG_EFFECT_RESIST_MAGIC, "resist-magic"),
	G_DEFINE_ENUM_VALUE(LF_BIOG_EFFECT_AVOID_HIT, "avoid-hit"),
	G_DEFINE_ENUM_VALUE(LF_BIOG_EFFECT_TEXT, "text"),
	G_DEFINE_ENUM_VALUE(LF_BIOG_EFFECT_UNSUPPORTED, "unsupported"),
	G_DEFINE_ENUM_VALUE(LF_BIOG_EFFECT_UNKNOWN, "unknown"))

G_DEFINE_BOXED_TYPE(LfBiogEffect, lf_biog_effect, lf_biog_effect_copy, lf_biog_effect_free)

LfBiogEffect *
lf_biog_effect_copy(const LfBiogEffect *effect)
{
	LfBiogEffect *copy;

	g_return_val_if_fail(effect != NULL, NULL);

	copy = g_new0(LfBiogEffect, 1);
	*copy = *effect;
	copy->raw = g_strdup(effect->raw);
	return copy;
}

void
lf_biog_effect_free(LfBiogEffect *effect)
{
	if (effect == NULL)
		return;
	g_free(effect->raw);
	g_free(effect);
}

/* --- effect parsing --- */

/* the single-argument stat commands, in DFU's test order */
static const struct {
	const gchar      *code;
	LfBiogEffectKind  kind;
} stat_commands[] = {
	{ "RP", LF_BIOG_EFFECT_RESIST_POISON },
	{ "FT", LF_BIOG_EFFECT_FATIGUE },
	{ "RR", LF_BIOG_EFFECT_REACTION },
	{ "RD", LF_BIOG_EFFECT_RESIST_DISEASE },
	{ "MR", LF_BIOG_EFFECT_RESIST_MAGIC },
	{ "TH", LF_BIOG_EFFECT_AVOID_HIT }
};

/* sets the shared "bad argument" error */
static gboolean
bad_argument(
	const gchar  *effect,
	GError      **error
){
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
	            "biography effect '%s': missing or invalid argument", effect);
	return FALSE;
}

/* parses field @index of @fields into @out; FALSE when absent or bad */
static gboolean
field_int(
	gchar **fields,
	guint   index,
	gint   *out
){
	if (g_strv_length(fields) <= index)
		return FALSE;
	return lf_text_parse_int(fields[index], out);
}

/*
 * fill_effect:
 * ApplyPlayerEffect()'s dispatch, in its order: a leading number is a
 * skill, then GP, IT, r/rf, the stat commands, the text macros and the
 * unimplemented AE/AF/AO.
 */
static gboolean
fill_effect(
	LfBiogEffect  *e,
	GError       **error
){
	g_auto(GStrv) fields = NULL;
	const gchar *s;
	gint number;
	guint i;

	s = e->raw;
	fields = lf_text_split_whitespace(s);

	/* skill modifier: "22 +6" (DFU parses the modifier as a short) */
	if (lf_text_parse_int(fields[0], &number)) {
		e->kind = LF_BIOG_EFFECT_SKILL;
		e->id = number;
		if (!field_int(fields, 1, &e->value) || e->value < G_MINSHORT || e->value > G_MAXSHORT)
			return bad_argument(s, error);
		return TRUE;
	}

	/* gold: "GP + 100" is joined into "GP +100" */
	if (g_str_has_prefix(s, "GP")) {
		g_autofree gchar *amount = NULL;

		e->kind = LF_BIOG_EFFECT_GOLD;
		if (g_strv_length(fields) < 2)
			return bad_argument(s, error);
		if (g_strv_length(fields) > 2)
			amount = g_strconcat(fields[1], fields[2], NULL);
		else
			amount = g_strdup(fields[1]);
		if (!lf_text_parse_int(amount, &e->value))
			return bad_argument(s, error);
		return TRUE;
	}

	/* item: "IT group index material" */
	if (g_str_has_prefix(s, "IT")) {
		e->kind = LF_BIOG_EFFECT_ITEM;
		if (!field_int(fields, 1, &e->id) || !field_int(fields, 2, &e->value) ||
		    !field_int(fields, 3, &e->extra))
			return bad_argument(s, error);
		return TRUE;
	}

	/* reputation: "r4 +10" (social group) or "rf12 -5" (faction) */
	if (s[0] == 'r') {
		const gchar *id_text;

		if (s[1] == 'f') {
			e->kind = LF_BIOG_EFFECT_FACTION_REPUTATION;
			id_text = fields[0] + 2;
		} else {
			e->kind = LF_BIOG_EFFECT_REPUTATION;
			id_text = fields[0] + 1;
		}
		if (!lf_text_parse_int(id_text, &e->id) || !field_int(fields, 1, &e->value))
			return bad_argument(s, error);
		return TRUE;
	}

	for (i = 0; i < G_N_ELEMENTS(stat_commands); i++) {
		if (g_str_has_prefix(s, stat_commands[i].code)) {
			e->kind = stat_commands[i].kind;
			if (!field_int(fields, 1, &e->value))
				return bad_argument(s, error);
			return TRUE;
		}
	}

	/* backstory text macros: "#4150", "!4156", "?4512" */
	if (s[0] == '#' || s[0] == '!' || s[0] == '?') {
		e->kind = LF_BIOG_EFFECT_TEXT;
		e->prefix = s[0];
		if (!lf_text_parse_int(fields[0] + 1, &e->id))
			return bad_argument(s, error);
		return TRUE;
	}

	if (g_str_has_prefix(s, "AE") || g_str_has_prefix(s, "AF") || g_str_has_prefix(s, "AO")) {
		e->kind = LF_BIOG_EFFECT_UNSUPPORTED;
		return TRUE;
	}

	e->kind = LF_BIOG_EFFECT_UNKNOWN;
	return TRUE;
}

LfBiogEffect *
lf_biog_effect_parse(
	const gchar  *effect,
	GError      **error
){
	g_autoptr(LfBiogEffect) e = NULL;

	g_return_val_if_fail(effect != NULL, NULL);

	e = g_new0(LfBiogEffect, 1);
	e->raw = lf_text_trim(effect);
	if (!fill_effect(e, error))
		return NULL;
	return (LfBiogEffect *)g_steal_pointer(&e);
}

/* --- questionnaire --- */

typedef struct {
	gchar  *text;
	GStrv   effects;
} BiogAnswer;

typedef struct {
	gchar  *lines[LF_BIOG_QUESTION_LINES];
	GArray *answers;   /* BiogAnswer */
} BiogQuestion;

struct _LfBiogFile {
	GObject       parent_instance;

	gint          backstory_id;
	BiogQuestion  questions[LF_BIOG_QUESTION_COUNT];
};

G_DEFINE_FINAL_TYPE(LfBiogFile, lf_biog_file, G_TYPE_OBJECT)

static void
clear_answer(gpointer data)
{
	BiogAnswer *answer;

	answer = (BiogAnswer *)data;
	g_free(answer->text);
	g_strfreev(answer->effects);
}

static void
lf_biog_file_finalize(GObject *object)
{
	LfBiogFile *self;
	guint q;
	guint l;

	self = LF_BIOG_FILE(object);
	for (q = 0; q < LF_BIOG_QUESTION_COUNT; q++) {
		for (l = 0; l < LF_BIOG_QUESTION_LINES; l++)
			g_free(self->questions[q].lines[l]);
		g_clear_pointer(&self->questions[q].answers, g_array_unref);
	}

	G_OBJECT_CLASS(lf_biog_file_parent_class)->finalize(object);
}

static void
lf_biog_file_class_init(LfBiogFileClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_biog_file_finalize;
}

static void
lf_biog_file_init(LfBiogFile *self)
{
	guint q;

	self->backstory_id = -1;
	for (q = 0; q < LF_BIOG_QUESTION_COUNT; q++) {
		self->questions[q].answers = g_array_new(FALSE, TRUE, sizeof(BiogAnswer));
		g_array_set_clear_func(self->questions[q].answers, clear_answer);
	}
}

/* a line cursor; next() returns NULL at the end (DFU's ReadLine()) */
typedef struct {
	GPtrArray *lines;
	guint      pos;
} LineCursor;

static const gchar *
next_line(LineCursor *c)
{
	if (c->pos >= c->lines->len)
		return NULL;
	return (const gchar *)g_ptr_array_index(c->lines, c->pos++);
}

/* byte index of the first '.', -1 when none (String.IndexOf(".")) */
static gint
dot_index(const gchar *line)
{
	const gchar *dot;

	dot = strchr(line, '.');
	return dot != NULL ? (gint)(dot - line) : -1;
}

/* skips blank lines (length <= 1, as in DFU); NULL at the end */
static const gchar *
skip_blank(
	LineCursor  *c,
	const gchar *line
){
	while (line != NULL && strlen(line) <= 1)
		line = next_line(c);
	return line;
}

/*
 * answer_text:
 * DFU takes curLine.Split('.')[1]: the text between the first and the
 * second '.', trimmed.
 */
static gchar *
answer_text(const gchar *line)
{
	const gchar *start;
	const gchar *end;
	g_autofree gchar *field = NULL;

	start = strchr(line, '.') + 1;
	end = strchr(start, '.');
	field = end != NULL ? g_strndup(start, (gsize)(end - start)) : g_strdup(start);
	return lf_text_trim(field);
}

static gboolean
is_answer_line(const gchar *line)
{
	return line != NULL && dot_index(line) == 1 && g_ascii_isalpha(line[0]);
}

/*
 * parse:
 * The constructor loop of BiogFile.  DFU dereferences a null line when
 * the file ends early or a question line lacks its '.'; both are
 * errors here.
 */
static gboolean
parse(
	LfBiogFile  *self,
	GBytes      *bytes,
	GError     **error
){
	g_autoptr(GPtrArray) lines = NULL;
	LineCursor c;
	const gchar *cur;
	guint i;

	lines = lf_text_lines_split(bytes);
	c.lines = lines;
	c.pos = 0;

	cur = next_line(&c);
	for (i = 0; i < LF_BIOG_QUESTION_COUNT; i++) {
		BiogQuestion *q;
		const gchar *dot;

		q = &self->questions[i];
		cur = skip_blank(&c, cur);
		if (cur == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "BIOG: expected %d questions, found %u", LF_BIOG_QUESTION_COUNT, i);
			return FALSE;
		}

		/* an optional "#id" line before question 1 names the backstory */
		if (i == 0 && cur[0] == '#') {
			if (!lf_text_parse_int(cur + 1, &self->backstory_id) || self->backstory_id < 0) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "BIOG: invalid backstory id line '%s'", cur);
				return FALSE;
			}
			cur = skip_blank(&c, next_line(&c));
			if (cur == NULL) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "BIOG: no questions after the backstory id");
				return FALSE;
			}
		}

		/* question text: "N. first line", then an optional second line */
		dot = strchr(cur, '.');
		if (dot == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "BIOG: question %u line '%s' has no number", i + 1, cur);
			return FALSE;
		}
		q->lines[0] = lf_text_trim(dot + 1);
		cur = next_line(&c);
		if (cur != NULL && dot_index(cur) != 1 && dot_index(cur) != 2) {
			q->lines[1] = lf_text_trim(cur);
			cur = next_line(&c);
		} else {
			q->lines[1] = g_strdup("");
		}

		/* answers and their effect lines */
		while (is_answer_line(cur)) {
			BiogAnswer answer;
			GPtrArray *effects;

			answer.text = answer_text(cur);
			effects = g_ptr_array_new();
			cur = next_line(&c);
			while (cur != NULL && dot_index(cur) != 1 && strlen(cur) > 1) {
				g_ptr_array_add(effects, lf_text_trim(cur));
				cur = next_line(&c);
			}
			g_ptr_array_add(effects, NULL);
			answer.effects = (GStrv)g_ptr_array_free(effects, FALSE);
			g_array_append_val(q->answers, answer);
		}
	}
	return TRUE;
}

gchar *
lf_biog_file_get_filename(
	guint class_index,
	guint variant
){
	return g_strdup_printf("BIOG%02uT%u.TXT", class_index, variant);
}

LfBiogFile *
lf_biog_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
){
	g_autoptr(LfBiogFile) self = NULL;

	g_return_val_if_fail(bytes != NULL, NULL);

	self = (LfBiogFile *)g_object_new(LF_TYPE_BIOG_FILE, NULL);
	if (!parse(self, bytes, error))
		return NULL;
	return (LfBiogFile *)g_steal_pointer(&self);
}

LfBiogFile *
lf_biog_file_new_from_file(
	const gchar  *path,
	GError      **error
){
	g_autofree gchar *contents = NULL;
	g_autoptr(GBytes) bytes = NULL;
	gsize length;

	g_return_val_if_fail(path != NULL, NULL);

	if (!g_file_get_contents(path, &contents, &length, error))
		return NULL;
	bytes = g_bytes_new_take(g_steal_pointer(&contents), length);
	return lf_biog_file_new_from_bytes(bytes, error);
}

gint
lf_biog_file_get_backstory_id(LfBiogFile *self)
{
	g_return_val_if_fail(LF_IS_BIOG_FILE(self), -1);
	return self->backstory_id;
}

guint
lf_biog_file_get_question_count(LfBiogFile *self)
{
	g_return_val_if_fail(LF_IS_BIOG_FILE(self), 0);
	return LF_BIOG_QUESTION_COUNT;
}

const gchar *
lf_biog_file_get_question_line(
	LfBiogFile *self,
	guint       question,
	guint       line
){
	g_return_val_if_fail(LF_IS_BIOG_FILE(self), NULL);
	if (question >= LF_BIOG_QUESTION_COUNT || line >= LF_BIOG_QUESTION_LINES)
		return NULL;
	return self->questions[question].lines[line];
}

guint
lf_biog_file_get_answer_count(
	LfBiogFile *self,
	guint       question
){
	g_return_val_if_fail(LF_IS_BIOG_FILE(self), 0);
	if (question >= LF_BIOG_QUESTION_COUNT)
		return 0;
	return self->questions[question].answers->len;
}

/* the answer, or NULL when either index is out of range */
static BiogAnswer *
get_answer(
	LfBiogFile *self,
	guint       question,
	guint       answer
){
	GArray *answers;

	if (question >= LF_BIOG_QUESTION_COUNT)
		return NULL;
	answers = self->questions[question].answers;
	if (answer >= answers->len)
		return NULL;
	return &g_array_index(answers, BiogAnswer, answer);
}

const gchar *
lf_biog_file_get_answer_text(
	LfBiogFile *self,
	guint       question,
	guint       answer
){
	BiogAnswer *a;

	g_return_val_if_fail(LF_IS_BIOG_FILE(self), NULL);
	a = get_answer(self, question, answer);
	return a != NULL ? a->text : NULL;
}

const gchar * const *
lf_biog_file_get_answer_effects(
	LfBiogFile *self,
	guint       question,
	guint       answer
){
	BiogAnswer *a;

	g_return_val_if_fail(LF_IS_BIOG_FILE(self), NULL);
	a = get_answer(self, question, answer);
	return a != NULL ? (const gchar * const *)a->effects : NULL;
}
