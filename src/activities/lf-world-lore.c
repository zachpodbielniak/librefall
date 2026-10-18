/*
 * lf-world-lore.c - searchables, ambient text and gravestone epitaphs
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.9.  The three tables (searchables, ambient-text,
 * epitaphs) are read once from the built-in LfTables set into plain
 * arrays; a broken table is a build defect (g_critical) and leaves its
 * feature empty.  Every roll is a fresh LfRandom seeded from its
 * arguments, so results never depend on what else the session rolled.
 * See docs/activities/world.org.
 */

#include "librefall.h"
#include "activities/lf-activities-private.h"

#include <math.h>
#include <string.h>

G_DEFINE_ENUM_TYPE(LfSearchableKind, lf_searchable_kind,
	G_DEFINE_ENUM_VALUE(LF_SEARCHABLE_KIND_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_SEARCHABLE_KIND_CHEST, "chest"),
	G_DEFINE_ENUM_VALUE(LF_SEARCHABLE_KIND_CRATE, "crate"),
	G_DEFINE_ENUM_VALUE(LF_SEARCHABLE_KIND_COFFIN, "coffin"),
	G_DEFINE_ENUM_VALUE(LF_SEARCHABLE_KIND_SARCOPHAGUS, "sarcophagus"),
	G_DEFINE_ENUM_VALUE(LF_SEARCHABLE_KIND_SHELF, "shelf"),
	G_DEFINE_ENUM_VALUE(LF_SEARCHABLE_KIND_TOMBSTONE, "tombstone"),
	G_DEFINE_ENUM_VALUE(LF_SEARCHABLE_KIND_SACK, "sack"),
	G_DEFINE_ENUM_VALUE(LF_SEARCHABLE_KIND_BASKET, "basket"),
	G_DEFINE_ENUM_VALUE(LF_SEARCHABLE_KIND_POT, "pot"),
	G_DEFINE_ENUM_VALUE(LF_SEARCHABLE_KIND_REMAINS, "remains"))

#define N_KINDS (LF_SEARCHABLE_KIND_REMAINS + 1)

/* =========================================================================
 * Table access
 * ========================================================================= */

GVariant *
lf_activities_table_member(
	GVariant    *mapping,
	const gchar *key
){
	GVariant *value;

	if (mapping == NULL || !g_variant_is_of_type(mapping, G_VARIANT_TYPE_VARDICT))
		return NULL;
	value = g_variant_lookup_value(mapping, key, NULL);
	/* the table loader boxes members in v; unwrap one level */
	while (value != NULL && g_variant_is_of_type(value, G_VARIANT_TYPE_VARIANT)) {
		GVariant *inner;

		inner = g_variant_get_variant(value);
		g_variant_unref(value);
		value = inner;
	}
	return value;
}

gint64
lf_activities_table_int(
	GVariant    *mapping,
	const gchar *key,
	gint64       fallback
){
	g_autoptr(GVariant) value = lf_activities_table_member(mapping, key);

	if (value != NULL && g_variant_is_of_type(value, G_VARIANT_TYPE_INT64))
		return g_variant_get_int64(value);
	if (value != NULL && g_variant_is_of_type(value, G_VARIANT_TYPE_DOUBLE))
		return (gint64)g_variant_get_double(value);
	return fallback;
}

/* the element @i of a sequence (av), unwrapped; NULL out of range */
GVariant *
lf_activities_table_element(
	GVariant *sequence,
	gsize     i
){
	GVariant *value;

	if (sequence == NULL || !g_variant_is_of_type(sequence, G_VARIANT_TYPE("av")) ||
	    i >= g_variant_n_children(sequence))
		return NULL;
	value = g_variant_get_child_value(sequence, i);
	while (value != NULL && g_variant_is_of_type(value, G_VARIANT_TYPE_VARIANT)) {
		GVariant *inner;

		inner = g_variant_get_variant(value);
		g_variant_unref(value);
		value = inner;
	}
	return value;
}

gsize
lf_activities_table_length(GVariant *sequence)
{
	if (sequence == NULL || !g_variant_is_of_type(sequence, G_VARIANT_TYPE("av")))
		return 0;
	return g_variant_n_children(sequence);
}

/* a sequence of integers into @out (at most @max); returns the count */
static guint
int_list(
	GVariant *sequence,
	gint64   *out,
	guint     max
){
	guint n;
	gsize i;

	n = 0;
	for (i = 0; i < lf_activities_table_length(sequence) && n < max; i++) {
		g_autoptr(GVariant) e = lf_activities_table_element(sequence, i);

		if (e != NULL && g_variant_is_of_type(e, G_VARIANT_TYPE_INT64))
			out[n++] = g_variant_get_int64(e);
	}
	return n;
}

/* a sequence of strings as a NULL-terminated vector */
gchar **
lf_activities_table_strv(GVariant *sequence)
{
	GPtrArray *out;
	gsize i;

	out = g_ptr_array_new();
	for (i = 0; i < lf_activities_table_length(sequence); i++) {
		g_autoptr(GVariant) e = lf_activities_table_element(sequence, i);

		if (e != NULL && g_variant_is_of_type(e, G_VARIANT_TYPE_STRING))
			g_ptr_array_add(out, g_variant_dup_string(e, NULL));
	}
	g_ptr_array_add(out, NULL);
	return (gchar **)g_ptr_array_free(out, FALSE);
}

GVariant *
lf_activities_table_data(const gchar *name)
{
	return lf_tables_get_data(lf_tables_get_default(), name);
}

/* =========================================================================
 * Searchables
 * ========================================================================= */

typedef struct {
	guint first;
	guint last;
} ModelRange;

typedef struct {
	guint archive;
	guint first;
	guint last;
} FlatRange;

typedef struct {
	gint    chance;
	gint    gold;
	GArray *models;   /* ModelRange */
	GArray *flats;    /* FlatRange */
	GArray *items;    /* gint pairs: group, index */
} KindRow;

typedef struct {
	gint    luck_divisor;
	gint    min_chance;
	gint    max_chance;
	gint    item_chance;
	KindRow kinds[N_KINDS];
} SearchTable;

static SearchTable *
search_table(void)
{
	static gsize once = 0;
	static SearchTable *table = NULL;

	if (g_once_init_enter(&once)) {
		GVariant *data;
		g_autoptr(GVariant) kinds = NULL;
		SearchTable *t;
		guint k;

		t = g_new0(SearchTable, 1);
		data = lf_activities_table_data("searchables");
		if (data == NULL)
			g_critical("activities: the searchables table is missing");
		t->luck_divisor = (gint)MAX(1, lf_activities_table_int(data, "luck-divisor", 2));
		t->min_chance = (gint)lf_activities_table_int(data, "min-chance", 5);
		t->max_chance = (gint)lf_activities_table_int(data, "max-chance", 95);
		t->item_chance = (gint)lf_activities_table_int(data, "item-chance", 40);
		kinds = lf_activities_table_member(data, "kinds");
		for (k = 0; k < N_KINDS; k++) {
			g_autoptr(GVariant) row = NULL;
			g_autoptr(GVariant) models = NULL;
			g_autoptr(GVariant) flats = NULL;
			g_autoptr(GVariant) items = NULL;
			KindRow *r;
			gsize i;

			r = &t->kinds[k];
			r->models = g_array_new(FALSE, FALSE, sizeof(ModelRange));
			r->flats = g_array_new(FALSE, FALSE, sizeof(FlatRange));
			r->items = g_array_new(FALSE, FALSE, sizeof(gint));
			if (k == LF_SEARCHABLE_KIND_NONE)
				continue;
			row = lf_activities_table_member(kinds, lf_enum_to_nick(LF_TYPE_SEARCHABLE_KIND, (gint)k));
			if (row == NULL)
				continue;
			r->chance = (gint)lf_activities_table_int(row, "chance", 0);
			r->gold = (gint)lf_activities_table_int(row, "gold", 0);
			models = lf_activities_table_member(row, "models");
			flats = lf_activities_table_member(row, "flats");
			items = lf_activities_table_member(row, "items");
			for (i = 0; i < lf_activities_table_length(models); i++) {
				g_autoptr(GVariant) e = lf_activities_table_element(models, i);
				gint64 v[2];

				if (int_list(e, v, 2) == 2) {
					ModelRange m = { (guint)v[0], (guint)v[1] };

					g_array_append_val(r->models, m);
				}
			}
			for (i = 0; i < lf_activities_table_length(flats); i++) {
				g_autoptr(GVariant) e = lf_activities_table_element(flats, i);
				gint64 v[3];

				if (int_list(e, v, 3) == 3) {
					FlatRange f = { (guint)v[0], (guint)v[1], (guint)v[2] };

					g_array_append_val(r->flats, f);
				}
			}
			for (i = 0; i < lf_activities_table_length(items); i++) {
				g_autoptr(GVariant) e = lf_activities_table_element(items, i);
				gint64 v[2];

				if (int_list(e, v, 2) == 2) {
					gint pair[2] = { (gint)v[0], (gint)v[1] };

					g_array_append_vals(r->items, pair, 2);
				}
			}
		}
		table = t;
		g_once_init_leave(&once, 1);
	}
	return table;
}

LfSearchableKind
lf_searchable_kind_for_model(guint model_id)
{
	SearchTable *t;
	guint k;

	t = search_table();
	for (k = 1; k < N_KINDS; k++) {
		guint i;

		for (i = 0; i < t->kinds[k].models->len; i++) {
			const ModelRange *m = &g_array_index(t->kinds[k].models, ModelRange, i);

			if (model_id >= m->first && model_id <= m->last)
				return (LfSearchableKind)k;
		}
	}
	return LF_SEARCHABLE_KIND_NONE;
}

LfSearchableKind
lf_searchable_kind_for_flat(
	guint archive,
	guint record
){
	SearchTable *t;
	guint k;

	t = search_table();
	for (k = 1; k < N_KINDS; k++) {
		guint i;

		for (i = 0; i < t->kinds[k].flats->len; i++) {
			const FlatRange *f = &g_array_index(t->kinds[k].flats, FlatRange, i);

			if (archive == f->archive && record >= f->first && record <= f->last)
				return (LfSearchableKind)k;
		}
	}
	return LF_SEARCHABLE_KIND_NONE;
}

gint
lf_searchable_chance(
	LfSearchableKind kind,
	gint             luck
){
	SearchTable *t;
	gint chance;

	if (kind <= LF_SEARCHABLE_KIND_NONE || kind >= N_KINDS)
		return 0;
	t = search_table();
	chance = t->kinds[kind].chance + (luck - 50) / t->luck_divisor;
	return CLAMP(chance, t->min_chance, t->max_chance);
}

/* a 64-bit mix of the roll's inputs (splitmix64's finaliser) */
static guint64
mix(guint64 x)
{
	x ^= x >> 30;
	x *= G_GUINT64_CONSTANT(0xbf58476d1ce4e5b9);
	x ^= x >> 27;
	x *= G_GUINT64_CONSTANT(0x94d049bb133111eb);
	x ^= x >> 31;
	return x;
}

guint64
lf_activities_mix(
	guint64 a,
	guint64 b,
	guint64 c
){
	return mix(mix(mix(a) ^ b) ^ c);
}

gboolean
lf_searchable_roll(
	LfSearchableKind  kind,
	guint64           seed,
	guint64           key,
	guint             day,
	gint              luck,
	gint              level,
	LfSearchFind     *out_find
){
	g_autoptr(LfRandom) random = NULL;
	SearchTable *t;
	KindRow *row;

	g_return_val_if_fail(out_find != NULL, FALSE);

	memset(out_find, 0, sizeof(*out_find));
	out_find->group = LF_ITEM_GROUP_NONE;
	if (kind <= LF_SEARCHABLE_KIND_NONE || kind >= N_KINDS)
		return FALSE;
	t = search_table();
	row = &t->kinds[kind];
	out_find->chance = lf_searchable_chance(kind, luck);
	random = lf_random_new(lf_activities_mix(seed, key, (guint64)day));

	/* --- the Luck roll --- */
	if (lf_random_range(random, 0, 100) >= out_find->chance)
		return FALSE;
	out_find->found = TRUE;

	/* --- an item, or gold --- */
	if (row->items->len >= 2 && lf_random_range(random, 0, 100) < t->item_chance) {
		guint pick;

		pick = (guint)lf_random_range(random, 0, (gint)(row->items->len / 2));
		out_find->group = (LfItemGroup)g_array_index(row->items, gint, pick * 2);
		out_find->group_index = g_array_index(row->items, gint, pick * 2 + 1);
		return TRUE;
	}
	out_find->gold = 1 + lf_random_range(random, 0, MAX(1, row->gold + 2 * MAX(level, 1)));
	return TRUE;
}

guint64
lf_searchable_key(
	const gchar  *space,
	const gfloat *position
){
	guint64 hash;
	gint32 cells[3];
	const guchar *p;
	guint i;

	/* FNV-1a over the space key and the quarter-metre cell */
	hash = G_GUINT64_CONSTANT(14695981039346656037);
	for (p = (const guchar *)(space != NULL ? space : ""); *p != '\0'; p++) {
		hash ^= *p;
		hash *= G_GUINT64_CONSTANT(1099511628211);
	}
	for (i = 0; i < 3; i++)
		cells[i] = position != NULL ? (gint32)floorf(position[i] * 4.0f + 0.5f) : 0;
	for (p = (const guchar *)cells; p < (const guchar *)cells + sizeof(cells); p++) {
		hash ^= *p;
		hash *= G_GUINT64_CONSTANT(1099511628211);
	}
	return hash;
}

/* =========================================================================
 * Ambient text
 * ========================================================================= */

typedef struct {
	gchar  *text;
	gchar **places;
	gchar **times;
	gchar **weathers;
	gchar **climates;
	guint   filters;
} AmbientLine;

typedef struct {
	gint    chance;
	GArray *lines;    /* AmbientLine */
} AmbientTable;

static AmbientTable *
ambient_table(void)
{
	static gsize once = 0;
	static AmbientTable *table = NULL;

	if (g_once_init_enter(&once)) {
		g_autoptr(GVariant) lines = NULL;
		GVariant *data;
		AmbientTable *t;
		gsize i;

		t = g_new0(AmbientTable, 1);
		t->lines = g_array_new(FALSE, TRUE, sizeof(AmbientLine));
		data = lf_activities_table_data("ambient-text");
		if (data == NULL)
			g_critical("activities: the ambient-text table is missing");
		t->chance = (gint)lf_activities_table_int(data, "chance", 35);
		lines = lf_activities_table_member(data, "lines");
		for (i = 0; i < lf_activities_table_length(lines); i++) {
			g_autoptr(GVariant) row = lf_activities_table_element(lines, i);
			g_autoptr(GVariant) text = lf_activities_table_member(row, "text");
			g_autoptr(GVariant) places = lf_activities_table_member(row, "places");
			g_autoptr(GVariant) times = lf_activities_table_member(row, "times");
			g_autoptr(GVariant) weathers = lf_activities_table_member(row, "weathers");
			g_autoptr(GVariant) climates = lf_activities_table_member(row, "climates");
			AmbientLine line;

			if (text == NULL || !g_variant_is_of_type(text, G_VARIANT_TYPE_STRING))
				continue;
			line.text = g_variant_dup_string(text, NULL);
			line.places = lf_activities_table_strv(places);
			line.times = lf_activities_table_strv(times);
			line.weathers = lf_activities_table_strv(weathers);
			line.climates = lf_activities_table_strv(climates);
			line.filters = (line.places[0] != NULL) + (line.times[0] != NULL) +
			               (line.weathers[0] != NULL) + (line.climates[0] != NULL);
			g_array_append_val(t->lines, line);
		}
		table = t;
		g_once_init_leave(&once, 1);
	}
	return table;
}

const gchar *
lf_ambient_text_time_of_day(gint hour)
{
	if (hour == 5 || hour == 6)
		return "dawn";
	if (hour >= 7 && hour <= 17)
		return "day";
	if (hour == 18 || hour == 19)
		return "dusk";
	return "night";
}

const gchar *
lf_ambient_text_climate_name(gint climate_index)
{
	switch (climate_index) {
	case 223:
		return "ocean";
	case 224:
	case 225:
		return "desert";
	case 226:
	case 230:
		return "mountain";
	case 227:
		return "rainforest";
	case 228:
		return "swamp";
	case 229:
		return "subtropical";
	case 231:
		return "woodland";
	case 232:
		return "haunted";
	default:
		return NULL;
	}
}

guint
lf_ambient_text_get_count(void)
{
	return ambient_table()->lines->len;
}

const gchar *
lf_ambient_text_get_line(guint index)
{
	AmbientTable *t;

	t = ambient_table();
	if (index >= t->lines->len)
		return NULL;
	return g_array_index(t->lines, AmbientLine, index).text;
}

gint
lf_ambient_text_get_chance(void)
{
	return ambient_table()->chance;
}

/* an empty filter passes; otherwise @value must be one of it */
static gboolean
filter_ok(
	gchar       **filter,
	const gchar  *value
){
	if (filter == NULL || filter[0] == NULL)
		return TRUE;
	return value != NULL && g_strv_contains((const gchar * const *)filter, value);
}

gboolean
lf_ambient_text_matches(
	guint                   index,
	const LfAmbientContext *context
){
	AmbientTable *t;
	const AmbientLine *line;

	g_return_val_if_fail(context != NULL, FALSE);

	t = ambient_table();
	if (index >= t->lines->len)
		return FALSE;
	line = &g_array_index(t->lines, AmbientLine, index);
	return filter_ok(line->places, context->place) && filter_ok(line->times, context->time) &&
	       filter_ok(line->weathers, context->weather) && filter_ok(line->climates, context->climate);
}

gint
lf_ambient_text_select(
	const LfAmbientContext *context,
	LfRandom               *random,
	gint                    avoid
){
	g_autoptr(GArray) candidates = NULL;
	AmbientTable *t;
	guint total;
	guint i;
	gint roll;

	g_return_val_if_fail(context != NULL, -1);
	g_return_val_if_fail(random != NULL, -1);

	t = ambient_table();
	candidates = g_array_new(FALSE, FALSE, sizeof(guint));
	for (i = 0; i < t->lines->len; i++)
		if (lf_ambient_text_matches(i, context))
			g_array_append_val(candidates, i);
	/* the last line shown is skipped while another one matches */
	if (candidates->len > 1 && avoid >= 0)
		for (i = 0; i < candidates->len; i++)
			if (g_array_index(candidates, guint, i) == (guint)avoid) {
				g_array_remove_index(candidates, i);
				break;
			}
	if (candidates->len == 0)
		return -1;

	/* a weighted pick: one plus the line's filters */
	total = 0;
	for (i = 0; i < candidates->len; i++)
		total += 1 + g_array_index(t->lines, AmbientLine, g_array_index(candidates, guint, i)).filters;
	roll = lf_random_range(random, 0, (gint)total);
	for (i = 0; i < candidates->len; i++) {
		guint index;

		index = g_array_index(candidates, guint, i);
		roll -= (gint)(1 + g_array_index(t->lines, AmbientLine, index).filters);
		if (roll < 0)
			return (gint)index;
	}
	return (gint)g_array_index(candidates, guint, candidates->len - 1);
}

/* =========================================================================
 * Epitaphs
 * ========================================================================= */

typedef struct {
	gint    first_year;
	gint    last_year;
	gint    min_age;
	gint    max_age;
	gchar **first_parts;
	gchar **last_parts;
	gchar **surname_parts;
	gchar **surname_ends;
	gchar **trades;
	gchar **kin;
	gchar **templates;
} EpitaphTable;

static EpitaphTable *
epitaph_table(void)
{
	static gsize once = 0;
	static EpitaphTable *table = NULL;

	if (g_once_init_enter(&once)) {
		GVariant *data;
		EpitaphTable *t;

		t = g_new0(EpitaphTable, 1);
		data = lf_activities_table_data("epitaphs");
		if (data == NULL)
			g_critical("activities: the epitaphs table is missing");
		t->first_year = (gint)lf_activities_table_int(data, "first-year", 300);
		t->last_year = (gint)lf_activities_table_int(data, "last-year", 405);
		t->min_age = (gint)lf_activities_table_int(data, "min-age", 6);
		t->max_age = (gint)lf_activities_table_int(data, "max-age", 96);
		{
			g_autoptr(GVariant) a = lf_activities_table_member(data, "first-parts");
			g_autoptr(GVariant) b = lf_activities_table_member(data, "last-parts");
			g_autoptr(GVariant) c = lf_activities_table_member(data, "surname-parts");
			g_autoptr(GVariant) d = lf_activities_table_member(data, "surname-ends");
			g_autoptr(GVariant) e = lf_activities_table_member(data, "trades");
			g_autoptr(GVariant) f = lf_activities_table_member(data, "kin");
			g_autoptr(GVariant) g = lf_activities_table_member(data, "templates");

			t->first_parts = lf_activities_table_strv(a);
			t->last_parts = lf_activities_table_strv(b);
			t->surname_parts = lf_activities_table_strv(c);
			t->surname_ends = lf_activities_table_strv(d);
			t->trades = lf_activities_table_strv(e);
			t->kin = lf_activities_table_strv(f);
			t->templates = lf_activities_table_strv(g);
		}
		table = t;
		g_once_init_leave(&once, 1);
	}
	return table;
}

const gchar *
lf_activities_pick(
	gchar    **list,
	LfRandom  *random
){
	guint n;

	n = list != NULL ? g_strv_length(list) : 0;
	if (n == 0)
		return "";
	return list[lf_random_range(random, 0, (gint)n)];
}

gchar *
lf_activities_invented_name(
	LfRandom *random,
	gboolean  surname
){
	EpitaphTable *t;
	g_autofree gchar *first = NULL;

	t = epitaph_table();
	first = g_strconcat(lf_activities_pick(t->first_parts, random), lf_activities_pick(t->last_parts, random),
	                    NULL);
	if (!surname)
		return g_steal_pointer(&first);
	return g_strdup_printf("%s %s%s", first, lf_activities_pick(t->surname_parts, random),
	                       lf_activities_pick(t->surname_ends, random));
}

guint
lf_epitaph_get_template_count(void)
{
	EpitaphTable *t;

	t = epitaph_table();
	return t->templates != NULL ? g_strv_length(t->templates) : 0;
}

/* @template with its {words} filled */
static gchar *
fill(
	const gchar *template_text,
	const gchar *name,
	const gchar *first,
	gint         age,
	const gchar *trade,
	const gchar *kin
){
	GString *out;
	const gchar *p;

	out = g_string_new(NULL);
	for (p = template_text; *p != '\0'; p++) {
		if (*p == '{') {
			const gchar *end;

			end = strchr(p, '}');
			if (end != NULL) {
				g_autofree gchar *word = g_strndup(p + 1, (gsize)(end - p - 1));

				if (strcmp(word, "name") == 0)
					g_string_append(out, name);
				else if (strcmp(word, "first") == 0)
					g_string_append(out, first);
				else if (strcmp(word, "age") == 0)
					g_string_append_printf(out, "%d", age);
				else if (strcmp(word, "trade") == 0)
					g_string_append(out, trade);
				else if (strcmp(word, "kin") == 0)
					g_string_append(out, kin);
				else
					g_string_append_len(out, p, end - p + 1);
				p = end;
				continue;
			}
		}
		g_string_append_c(out, *p);
	}
	return g_string_free(out, FALSE);
}

gchar *
lf_epitaph_generate(
	guint64          seed,
	guint64          stone,
	LfNameGenerator *names,
	LfNameBank       bank
){
	g_autoptr(LfRandom) random = NULL;
	g_autofree gchar *name = NULL;
	g_autofree gchar *first = NULL;
	g_autofree gchar *body = NULL;
	EpitaphTable *t;
	LfMobileGender gender;
	gint died;
	gint age;
	gchar *space;

	t = epitaph_table();
	random = lf_random_new(lf_activities_mix(seed, stone, G_GUINT64_CONSTANT(0x6772617665)));

	/* --- the name: the install's NAMEGEN.DAT, else our parts --- */
	gender = lf_random_range(random, 0, 2) == 0 ? LF_MOBILE_GENDER_FEMALE : LF_MOBILE_GENDER_MALE;
	if (names != NULL)
		name = lf_name_generator_full_name(names, bank, gender, random);
	if (name == NULL || name[0] == '\0') {
		g_free(name);
		name = lf_activities_invented_name(random, TRUE);
	}
	first = g_strdup(name);
	space = strchr(first, ' ');
	if (space != NULL)
		*space = '\0';

	/* --- the years --- */
	died = t->first_year + lf_random_range(random, 0, MAX(1, t->last_year - t->first_year + 1));
	age = t->min_age + lf_random_range(random, 0, MAX(1, t->max_age - t->min_age + 1));

	/* --- the words --- */
	body = fill(lf_activities_pick(t->templates, random), name, first, age,
	            lf_activities_pick(t->trades, random), lf_activities_pick(t->kin, random));
	return g_strdup_printf("%s\n3E %d - 3E %d\n%s", name, died - age, died, body);
}
