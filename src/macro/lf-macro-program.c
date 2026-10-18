/*
 * lf-macro-program.c - a macro body read into lines and conditions
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The parser works line by line:
 *
 *   1. while a /run (or /script) line is open, every following line
 *      that does not start with "/" is part of its code;
 *   2. "#name rest" is a directive (the first of each name counts);
 *   3. "/command rest" is a command: rest is split at the ";" outside
 *      brackets into alternatives, each read as condition groups
 *      ("[...]") followed by the argument;
 *   4. blank lines are skipped, anything else is an error.
 *
 * Conditions are checked against the known names when the body is
 * parsed, so a typo is reported in the macro window, not at run time.
 */

#include "librefall.h"

#include <string.h>

/* --- the evaluation state record --- */

LfMacroState *
lf_macro_state_copy(const LfMacroState *state)
{
	g_return_val_if_fail(state != NULL, NULL);
	return (LfMacroState *)g_memdup2(state, sizeof(*state));
}

void
lf_macro_state_free(LfMacroState *state)
{
	g_free(state);
}

G_DEFINE_BOXED_TYPE(LfMacroState, lf_macro_state, lf_macro_state_copy, lf_macro_state_free)

LfMacroUnitState *
lf_macro_unit_state_copy(const LfMacroUnitState *state)
{
	g_return_val_if_fail(state != NULL, NULL);
	return (LfMacroUnitState *)g_memdup2(state, sizeof(*state));
}

void
lf_macro_unit_state_free(LfMacroUnitState *state)
{
	g_free(state);
}

G_DEFINE_BOXED_TYPE(LfMacroUnitState, lf_macro_unit_state, lf_macro_unit_state_copy,
                    lf_macro_unit_state_free)

/* --- the program --- */

typedef enum {
	COND_COMBAT,
	COND_MOD,
	COND_EXISTS,
	COND_DEAD,
	COND_HARM,
	COND_HELP,
	COND_INDOORS,
	COND_OUTDOORS,
	COND_DUNGEON,
	COND_SWIMMING,
	COND_STEALTH,
	COND_MOUNTED,
	COND_CASTING,
	/* M16 (U16.4): the online group */
	COND_PARTY,
	COND_GROUP,
	COND_RAID,
	COND_LEADER,
	COND_FOLLOW,
	COND_MEMBER
} CondKind;

/* group:... values, as bits of Cond.mods */
#define GROUP_PARTY (1u << 0)
#define GROUP_RAID  (1u << 1)

/* the longest unit name ("@Brienne"): a display name */
#define UNIT_NAME_MAX (32)

static const struct {
	const gchar *name;
	CondKind     kind;
} cond_names[] = {
	{ "combat", COND_COMBAT }, { "mod", COND_MOD }, { "modifier", COND_MOD },
	{ "exists", COND_EXISTS }, { "dead", COND_DEAD }, { "harm", COND_HARM },
	{ "help", COND_HELP }, { "indoors", COND_INDOORS }, { "outdoors", COND_OUTDOORS },
	{ "dungeon", COND_DUNGEON }, { "swimming", COND_SWIMMING }, { "stealth", COND_STEALTH },
	{ "mounted", COND_MOUNTED }, { "casting", COND_CASTING },
	{ "party", COND_PARTY }, { "group", COND_GROUP }, { "raid", COND_RAID },
	{ "leader", COND_LEADER }, { "following", COND_FOLLOW }, { "follow", COND_FOLLOW },
	{ "member", COND_MEMBER }
};

typedef enum {
	UNIT_DEFAULT,
	UNIT_TARGET,
	UNIT_PLAYER,
	UNIT_NAMED       /* M16: Group.unit_name, resolved by an LfMacroUnitFunc */
} Unit;

typedef struct {
	CondKind  kind;
	gchar    *name;      /* as written (for describe) */
	gboolean  negated;
	guint     mods;      /* mod:... values as bits, 0 for any */
} Cond;

typedef struct {
	Unit    unit;
	gchar  *unit_name;   /* UNIT_NAMED: as written */
	GArray *conds;       /* Cond */
} Group;

typedef struct {
	GArray *groups;      /* Group; empty: always */
	gchar  *argument;
} Alt;

typedef struct {
	gchar   *command;
	guint    source_line;
	gboolean script;
	GArray  *alts;       /* Alt; one for a script line */
} Line;

struct _LfMacroProgram {
	gint        ref_count;
	GArray     *lines;       /* Line */
	GHashTable *directives;  /* name -> argument */
};

static void
cond_clear(gpointer data)
{
	g_free(((Cond *)data)->name);
}

static void
group_clear(gpointer data)
{
	g_free(((Group *)data)->unit_name);
	g_array_unref(((Group *)data)->conds);
}

static void
alt_clear(gpointer data)
{
	Alt *alt;

	alt = (Alt *)data;
	g_array_unref(alt->groups);
	g_free(alt->argument);
}

static void
line_clear(gpointer data)
{
	Line *line;

	line = (Line *)data;
	g_free(line->command);
	g_array_unref(line->alts);
}

static GArray *
new_alts(void)
{
	GArray *alts;

	alts = g_array_new(FALSE, TRUE, sizeof(Alt));
	g_array_set_clear_func(alts, alt_clear);
	return alts;
}

static GArray *
new_groups(void)
{
	GArray *groups;

	groups = g_array_new(FALSE, TRUE, sizeof(Group));
	g_array_set_clear_func(groups, group_clear);
	return groups;
}

LfMacroProgram *
lf_macro_program_ref(LfMacroProgram *program)
{
	g_return_val_if_fail(program != NULL, NULL);
	g_atomic_int_inc(&program->ref_count);
	return program;
}

void
lf_macro_program_unref(LfMacroProgram *program)
{
	g_return_if_fail(program != NULL);
	if (!g_atomic_int_dec_and_test(&program->ref_count))
		return;
	g_array_unref(program->lines);
	g_hash_table_unref(program->directives);
	g_free(program);
}

G_DEFINE_BOXED_TYPE(LfMacroProgram, lf_macro_program, lf_macro_program_ref, lf_macro_program_unref)

/* --- parsing --- */

/* one condition token ("nomod:shift", "@target", "target=player") */
static gboolean
parse_condition(
	const gchar  *token,
	Group        *group,
	guint         number,
	GError      **error
){
	g_autofree gchar *word = NULL;
	g_autofree gchar *written = NULL;
	const gchar *name;
	const gchar *colon;
	Cond cond;
	guint i;

	written = g_strstrip(g_strdup(token));
	word = g_ascii_strdown(written, -1);
	if (*word == '\0')
		return TRUE;

	/* --- the unit of the group --- */
	if (word[0] == '@' || g_str_has_prefix(word, "target=")) {
		const gchar *unit;
		const gchar *as_written;
		const gchar *p;

		unit = word[0] == '@' ? word + 1 : word + strlen("target=");
		as_written = written + (unit - word);
		while (g_ascii_isspace(*as_written)) {
			as_written++;
			unit++;
		}
		if (strcmp(unit, "target") == 0) {
			group->unit = UNIT_TARGET;
		} else if (strcmp(unit, "player") == 0 || strcmp(unit, "self") == 0) {
			group->unit = UNIT_PLAYER;
		} else {
			/* M16: a named unit (a member, "party2"): a display name's
			 * characters, checked now so a typo shows in the macro window */
			gboolean ok;

			ok = *as_written != '\0' && strlen(as_written) <= UNIT_NAME_MAX &&
			     g_utf8_validate(as_written, -1, NULL);
			for (p = as_written; ok && *p != '\0'; p++) {
				if ((guchar)*p < 0x20 || strchr("[];,=@/\\\"", *p) != NULL)
					ok = FALSE;
			}
			if (!ok) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "line %u: bad unit '%s' (target, player, or a name of up to %d characters)",
				            number, as_written, UNIT_NAME_MAX);
				return FALSE;
			}
			group->unit = UNIT_NAMED;
			g_free(group->unit_name);
			group->unit_name = g_strdup(as_written);
		}
		return TRUE;
	}

	/* --- [no]name[:values] --- */
	memset(&cond, 0, sizeof(cond));
	colon = strchr(word, ':');
	name = word;
	if (g_str_has_prefix(word, "no") && strncmp(word, "none", 4) != 0) {
		cond.negated = TRUE;
		name = word + 2;
	}
	for (i = 0; i < G_N_ELEMENTS(cond_names); i++) {
		gsize length;

		length = strlen(cond_names[i].name);
		if (strncmp(name, cond_names[i].name, length) == 0 &&
		    (name[length] == '\0' || name[length] == ':'))
			break;
	}
	if (i == G_N_ELEMENTS(cond_names)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "line %u: unknown condition '%s'", number, word);
		return FALSE;
	}
	cond.kind = cond_names[i].kind;
	if (colon != NULL) {
		g_auto(GStrv) values = NULL;
		guint v;

		if (cond.kind != COND_MOD && cond.kind != COND_GROUP) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "line %u: '%s' takes no value", number, cond_names[i].name);
			return FALSE;
		}
		values = g_strsplit(colon + 1, "/", -1);
		for (v = 0; values[v] != NULL; v++) {
			if (cond.kind == COND_GROUP) {
				/* group:party, group:raid, group:party/raid */
				if (strcmp(values[v], "party") == 0)
					cond.mods |= GROUP_PARTY;
				else if (strcmp(values[v], "raid") == 0)
					cond.mods |= GROUP_RAID;
				else {
					g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
					            "line %u: unknown group '%s' (party, raid)", number, values[v]);
					return FALSE;
				}
			} else if (strcmp(values[v], "shift") == 0)
				cond.mods |= LF_MACRO_MOD_SHIFT;
			else if (strcmp(values[v], "ctrl") == 0 || strcmp(values[v], "control") == 0)
				cond.mods |= LF_MACRO_MOD_CTRL;
			else if (strcmp(values[v], "alt") == 0)
				cond.mods |= LF_MACRO_MOD_ALT;
			else {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "line %u: unknown modifier '%s' (shift, ctrl, alt)", number, values[v]);
				return FALSE;
			}
		}
	}
	cond.name = g_strdup(word);
	g_array_append_val(group->conds, cond);
	return TRUE;
}

/* one alternative: "[a,b] [c] argument" */
static gboolean
parse_alternative(
	const gchar  *text,
	Alt          *alt,
	guint         number,
	GError      **error
){
	const gchar *p;

	alt->groups = new_groups();
	p = text;
	while (g_ascii_isspace(*p))
		p++;
	while (*p == '[') {
		const gchar *close;
		g_autofree gchar *inside = NULL;
		g_auto(GStrv) tokens = NULL;
		Group group;
		guint t;

		close = strchr(p, ']');
		if (close == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "line %u: '[' without ']'", number);
			return FALSE;
		}
		inside = g_strndup(p + 1, (gsize)(close - p - 1));
		group.unit = UNIT_DEFAULT;
		group.unit_name = NULL;
		group.conds = g_array_new(FALSE, TRUE, sizeof(Cond));
		g_array_set_clear_func(group.conds, cond_clear);
		g_array_append_val(alt->groups, group);
		tokens = g_strsplit(inside, ",", -1);
		for (t = 0; tokens[t] != NULL; t++) {
			if (!parse_condition(tokens[t], &g_array_index(alt->groups, Group, alt->groups->len - 1),
			                     number, error))
				return FALSE;
		}
		p = close + 1;
		while (g_ascii_isspace(*p))
			p++;
	}
	alt->argument = g_strstrip(g_strdup(p));
	return TRUE;
}

/* the text of a command line split at the ";" outside brackets */
static GPtrArray *
split_alternatives(const gchar *text)
{
	GPtrArray *parts;
	const gchar *start;
	const gchar *p;
	gint depth;

	parts = g_ptr_array_new_with_free_func(g_free);
	start = text;
	depth = 0;
	for (p = text; ; p++) {
		if (*p == '[')
			depth++;
		else if (*p == ']' && depth > 0)
			depth--;
		if (*p == '\0' || (*p == ';' && depth == 0)) {
			g_ptr_array_add(parts, g_strndup(start, (gsize)(p - start)));
			if (*p == '\0')
				break;
			start = p + 1;
		}
	}
	return parts;
}

static gboolean
command_is_script(const gchar *command)
{
	return strcmp(command, "run") == 0 || strcmp(command, "script") == 0;
}

LfMacroProgram *
lf_macro_program_parse(
	const gchar  *body,
	GError      **error
){
	g_autoptr(LfMacroProgram) program = NULL;
	g_auto(GStrv) rows = NULL;
	GString *script;
	guint script_line;
	guint i;

	g_return_val_if_fail(body != NULL, NULL);

	program = g_new0(LfMacroProgram, 1);
	program->ref_count = 1;
	program->lines = g_array_new(FALSE, TRUE, sizeof(Line));
	g_array_set_clear_func(program->lines, line_clear);
	program->directives = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);

	rows = g_strsplit(body, "\n", -1);
	script = NULL;
	script_line = 0;
	for (i = 0; rows[i] != NULL; i++) {
		g_autofree gchar *row = NULL;
		const gchar *text;
		gsize length;
		guint number;

		number = i + 1;
		row = g_strdup(rows[i]);
		length = strlen(row);
		if (length > 0 && row[length - 1] == '\r')
			row[length - 1] = '\0';
		text = row;
		while (g_ascii_isspace(*text))
			text++;

		/* --- 1. the open script takes every line not starting with "/" --- */
		if (script != NULL && *text != '/') {
			g_string_append_c(script, '\n');
			g_string_append(script, row);
			continue;
		}
		if (script != NULL) {
			Line *last;

			last = &g_array_index(program->lines, Line, program->lines->len - 1);
			g_free(g_array_index(last->alts, Alt, 0).argument);
			g_array_index(last->alts, Alt, 0).argument = g_strchomp(g_string_free(script, FALSE));
			script = NULL;
		}

		/* --- 4. blank --- */
		if (*text == '\0')
			continue;

		/* --- 2. a directive --- */
		if (*text == '#') {
			g_autofree gchar *name = NULL;
			const gchar *rest;

			rest = text + 1;
			while (*rest != '\0' && !g_ascii_isspace(*rest))
				rest++;
			name = g_ascii_strdown(text + 1, (gssize)(rest - text - 1));
			if (*name != '\0' && !g_hash_table_contains(program->directives, name))
				g_hash_table_insert(program->directives, g_steal_pointer(&name),
				                    g_strstrip(g_strdup(rest)));
			continue;
		}

		/* --- 3. a command --- */
		if (*text == '/') {
			g_autoptr(GPtrArray) parts = NULL;
			const gchar *rest;
			Line line;
			guint k;

			rest = text + 1;
			while (*rest != '\0' && !g_ascii_isspace(*rest))
				rest++;
			memset(&line, 0, sizeof(line));
			line.command = g_ascii_strdown(text + 1, (gssize)(rest - text - 1));
			line.source_line = number;
			line.alts = new_alts();
			if (*line.command == '\0') {
				line_clear(&line);
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "line %u: a '/' without a command", number);
				return NULL;
			}
			while (g_ascii_isspace(*rest))
				rest++;
			if (command_is_script(line.command)) {
				Alt alt;

				line.script = TRUE;
				alt.groups = new_groups();
				alt.argument = g_strdup(rest);
				g_array_append_val(line.alts, alt);
				g_array_append_val(program->lines, line);
				script = g_string_new(rest);
				script_line = number;
				continue;
			}
			parts = split_alternatives(rest);
			for (k = 0; k < parts->len; k++) {
				Alt alt;

				memset(&alt, 0, sizeof(alt));
				if (!parse_alternative((const gchar *)g_ptr_array_index(parts, k), &alt, number, error)) {
					alt_clear(&alt);
					line_clear(&line);
					return NULL;
				}
				g_array_append_val(line.alts, alt);
			}
			g_array_append_val(program->lines, line);
			continue;
		}

		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "line %u: expected a /command or a #directive", number);
		return NULL;
	}
	if (script != NULL) {
		Line *last;

		(void)script_line;
		last = &g_array_index(program->lines, Line, program->lines->len - 1);
		g_free(g_array_index(last->alts, Alt, 0).argument);
		g_array_index(last->alts, Alt, 0).argument = g_strchomp(g_string_free(script, FALSE));
	}
	return g_steal_pointer(&program);
}

/* --- reading --- */

static const Line *
get_line(
	const LfMacroProgram *program,
	guint                 line
){
	return line < program->lines->len ? &g_array_index(program->lines, Line, line) : NULL;
}

guint
lf_macro_program_get_line_count(const LfMacroProgram *program)
{
	g_return_val_if_fail(program != NULL, 0);
	return program->lines->len;
}

const gchar *
lf_macro_program_get_command(
	const LfMacroProgram *program,
	guint                 line
){
	const Line *l;

	g_return_val_if_fail(program != NULL, NULL);
	l = get_line(program, line);
	return l != NULL ? l->command : NULL;
}

guint
lf_macro_program_get_source_line(
	const LfMacroProgram *program,
	guint                 line
){
	const Line *l;

	g_return_val_if_fail(program != NULL, 0);
	l = get_line(program, line);
	return l != NULL ? l->source_line : 0;
}

gboolean
lf_macro_program_is_script(
	const LfMacroProgram *program,
	guint                 line
){
	const Line *l;

	g_return_val_if_fail(program != NULL, FALSE);
	l = get_line(program, line);
	return l != NULL && l->script;
}

guint
lf_macro_program_get_alternative_count(
	const LfMacroProgram *program,
	guint                 line
){
	const Line *l;

	g_return_val_if_fail(program != NULL, 0);
	l = get_line(program, line);
	return l != NULL ? l->alts->len : 0;
}

/* --- evaluation --- */

/*
 * cond_holds:
 * @named: what a named unit is (UNIT_NAMED only; all FALSE when the
 *   resolver does not know it)
 */
static gboolean
cond_holds(
	const Cond             *cond,
	Unit                    unit,
	const LfMacroState     *state,
	const LfMacroUnitState *named
){
	gboolean target;
	gboolean value;

	target = unit != UNIT_PLAYER;
	switch (cond->kind) {
	case COND_COMBAT:   value = state->combat; break;
	case COND_MOD:
		value = cond->mods == 0 ? state->modifiers != 0 : (state->modifiers & cond->mods) != 0;
		break;
	case COND_EXISTS:
		value = unit == UNIT_NAMED ? named->exists : target ? state->target_exists : TRUE;
		break;
	case COND_DEAD:
		value = unit == UNIT_NAMED ? named->exists && named->dead
		        : target ? state->target_exists && state->target_dead : state->player_dead;
		break;
	case COND_HARM:
		value = unit == UNIT_NAMED ? named->exists && named->hostile
		        : target ? state->target_exists && state->target_hostile : FALSE;
		break;
	case COND_HELP:
		value = unit == UNIT_NAMED ? named->exists && !named->hostile
		        : target ? state->target_exists && !state->target_hostile : TRUE;
		break;
	case COND_INDOORS:  value = state->indoors; break;
	case COND_OUTDOORS: value = !state->indoors; break;
	case COND_DUNGEON:  value = state->dungeon; break;
	case COND_SWIMMING: value = state->swimming; break;
	case COND_STEALTH:  value = state->stealth; break;
	case COND_MOUNTED:  value = state->mounted; break;
	case COND_CASTING:  value = state->casting; break;
	case COND_PARTY:    value = state->in_group; break;
	case COND_GROUP:
		value = state->in_group &&
		        (cond->mods == 0 || ((cond->mods & GROUP_RAID) != 0 && state->in_raid) ||
		         ((cond->mods & GROUP_PARTY) != 0 && !state->in_raid));
		break;
	case COND_RAID:     value = state->in_group && state->in_raid; break;
	case COND_LEADER:   value = state->in_group && state->group_leader; break;
	case COND_FOLLOW:   value = state->following; break;
	case COND_MEMBER:
		value = unit == UNIT_NAMED ? named->member
		        : target ? state->target_exists && state->target_member : state->in_group;
		break;
	default:            value = FALSE; break;
	}
	return cond->negated ? !value : value;
}

/* an alternative holds when it has no groups or one of them holds;
 * *out_unit is the unit of the group that held */
static gboolean
alt_holds(
	const Alt           *alt,
	const LfMacroState  *state,
	LfMacroUnitFunc      func,
	gpointer             user_data,
	const gchar        **out_unit
){
	guint g;

	*out_unit = NULL;
	if (alt->groups->len == 0)
		return TRUE;
	for (g = 0; g < alt->groups->len; g++) {
		const Group *group;
		LfMacroUnitState named;
		guint c;

		group = &g_array_index(alt->groups, Group, g);
		/* a named unit is asked about once per group */
		memset(&named, 0, sizeof(named));
		if (group->unit == UNIT_NAMED && func != NULL &&
		    !func(group->unit_name, FALSE, &named, user_data))
			memset(&named, 0, sizeof(named));
		for (c = 0; c < group->conds->len; c++) {
			if (!cond_holds(&g_array_index(group->conds, Cond, c), group->unit, state, &named))
				break;
		}
		if (c == group->conds->len) {
			switch (group->unit) {
			case UNIT_TARGET: *out_unit = "target"; break;
			case UNIT_PLAYER: *out_unit = "player"; break;
			case UNIT_NAMED:  *out_unit = group->unit_name; break;
			case UNIT_DEFAULT:
			default:          *out_unit = NULL; break;
			}
			return TRUE;
		}
	}
	return FALSE;
}

const gchar *
lf_macro_program_select(
	const LfMacroProgram *program,
	guint                 line,
	const LfMacroState   *state
){
	return lf_macro_program_select_unit(program, line, state, NULL, NULL, NULL);
}

const gchar *
lf_macro_program_select_unit(
	const LfMacroProgram  *program,
	guint                  line,
	const LfMacroState    *state,
	LfMacroUnitFunc        func,
	gpointer               user_data,
	const gchar          **out_unit
){
	const Line *l;
	guint a;

	if (out_unit != NULL)
		*out_unit = NULL;
	g_return_val_if_fail(program != NULL, NULL);
	g_return_val_if_fail(state != NULL, NULL);

	l = get_line(program, line);
	if (l == NULL)
		return NULL;
	for (a = 0; a < l->alts->len; a++) {
		const Alt *alt;
		const gchar *unit;

		alt = &g_array_index(l->alts, Alt, a);
		if (alt_holds(alt, state, func, user_data, &unit)) {
			if (out_unit != NULL)
				*out_unit = unit;
			return alt->argument;
		}
	}
	return NULL;
}

const gchar *
lf_macro_program_get_directive(
	const LfMacroProgram *program,
	const gchar          *name
){
	g_return_val_if_fail(program != NULL, NULL);
	g_return_val_if_fail(name != NULL, NULL);
	return (const gchar *)g_hash_table_lookup(program->directives, name);
}

gchar *
lf_macro_program_describe(const LfMacroProgram *program)
{
	GString *out;
	guint i;

	g_return_val_if_fail(program != NULL, NULL);

	out = g_string_new(NULL);
	for (i = 0; i < program->lines->len; i++) {
		const Line *line;
		guint a;

		line = &g_array_index(program->lines, Line, i);
		if (i > 0)
			g_string_append_c(out, '\n');
		g_string_append(out, line->command);
		for (a = 0; a < line->alts->len; a++) {
			const Alt *alt;
			guint g;

			alt = &g_array_index(line->alts, Alt, a);
			g_string_append(out, a == 0 ? " " : "; ");
			for (g = 0; g < alt->groups->len; g++) {
				const Group *group;
				guint c;

				group = &g_array_index(alt->groups, Group, g);
				g_string_append_c(out, '[');
				if (group->unit == UNIT_NAMED)
					g_string_append_printf(out, "@%s", group->unit_name);
				else if (group->unit != UNIT_DEFAULT)
					g_string_append(out, group->unit == UNIT_PLAYER ? "@player" : "@target");
				for (c = 0; c < group->conds->len; c++) {
					if (c > 0 || group->unit != UNIT_DEFAULT)
						g_string_append_c(out, ',');
					g_string_append(out, g_array_index(group->conds, Cond, c).name);
				}
				g_string_append(out, "] ");
			}
			g_string_append(out, alt->argument);
		}
	}
	return g_string_free(out, FALSE);
}
