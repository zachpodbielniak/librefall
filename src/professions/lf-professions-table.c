/*
 * lf-professions-table.c - the professions' data (M13, U13.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Parses the `data` node of data/tables/professions.yaml into LfPtData
 * (lf-professions-private.h) and builds libregnum's definitions from it.
 * The whole table is checked before the object exists: a bad record
 * fails it with LF_ERROR_INVALID_DATA naming the record, and nothing
 * half-parsed is ever used.
 */

#include "librefall.h"
#include "professions/lf-professions-private.h"
#include "items/lf-items-private.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

struct _LfProfessionsTable {
	GObject   parent_instance;

	LfPtData  data;
};

G_DEFINE_FINAL_TYPE(LfProfessionsTable, lf_professions_table, G_TYPE_OBJECT)

/* =========================================================================
 * Freeing
 * ========================================================================= */

static void
yield_free(gpointer data)
{
	LfPtYield *y;

	y = (LfPtYield *)data;
	g_free(y->material);
	g_free(y);
}

static void
spec_free(gpointer data)
{
	LfPtSpec *s;

	s = (LfPtSpec *)data;
	g_free(s->id);
	g_free(s->name);
	g_free(s);
}

static void
profession_free(gpointer data)
{
	LfPtProfession *p;

	p = (LfPtProfession *)data;
	g_free(p->id);
	g_free(p->name);
	g_free(p->description);
	g_clear_object(&p->def);
	g_ptr_array_unref(p->specs);
	g_free(p);
}

static void
material_free(gpointer data)
{
	LfPtMaterial *m;

	m = (LfPtMaterial *)data;
	g_free(m->id);
	g_free(m->name);
	g_free(m->kind);
	g_clear_pointer(&m->food_buffs, g_ptr_array_unref);
	g_free(m);
}

static void
node_free(gpointer data)
{
	LfPtNode *n;

	n = (LfPtNode *)data;
	g_free(n->id);
	g_free(n->profession);
	g_array_unref(n->mobiles);
	g_ptr_array_unref(n->yields);
	g_clear_object(&n->def);
	g_free(n);
}

static void
station_free(gpointer data)
{
	LfPtStation *s;

	s = (LfPtStation *)data;
	g_free(s->id);
	g_free(s->name);
	g_free(s);
}

static void
recipe_free(gpointer data)
{
	LfPtRecipe *r;

	r = (LfPtRecipe *)data;
	g_free(r->id);
	g_free(r->profession);
	g_free(r->name);
	g_free(r->station);
	g_free(r->spec);
	g_ptr_array_unref(r->reagents);
	g_free(r->product_id);
	g_clear_object(&r->def);
	g_free(r);
}

static void
catch_free(gpointer data)
{
	LfPtCatch *c;

	c = (LfPtCatch *)data;
	g_free(c->material);
	g_free(c->bait);
	g_free(c);
}

static void
lf_professions_table_finalize(GObject *object)
{
	LfPtData *d;

	d = &LF_PROFESSIONS_TABLE(object)->data;
	g_clear_pointer(&d->by_profession, g_hash_table_unref);
	g_clear_pointer(&d->by_material, g_hash_table_unref);
	g_clear_pointer(&d->by_node, g_hash_table_unref);
	g_clear_pointer(&d->by_station, g_hash_table_unref);
	g_clear_pointer(&d->by_recipe, g_hash_table_unref);
	g_clear_pointer(&d->profession_defs, g_hash_table_unref);
	g_clear_pointer(&d->recipe_defs, g_hash_table_unref);
	g_clear_pointer(&d->ranks, g_ptr_array_unref);
	g_clear_pointer(&d->professions, g_ptr_array_unref);
	g_clear_pointer(&d->materials, g_ptr_array_unref);
	g_clear_pointer(&d->nodes, g_ptr_array_unref);
	g_clear_pointer(&d->stations, g_ptr_array_unref);
	g_clear_pointer(&d->recipes, g_ptr_array_unref);
	g_clear_pointer(&d->catches, g_ptr_array_unref);
	g_free(d->fish_profession);
	G_OBJECT_CLASS(lf_professions_table_parent_class)->finalize(object);
}

static void
lf_professions_table_class_init(LfProfessionsTableClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_professions_table_finalize;
}

static void
lf_professions_table_init(LfProfessionsTable *self)
{
	LfPtData *d;

	d = &self->data;
	d->ranks = g_ptr_array_new_with_free_func((GDestroyNotify)lrg_profession_tier_free);
	d->professions = g_ptr_array_new_with_free_func(profession_free);
	d->materials = g_ptr_array_new_with_free_func(material_free);
	d->nodes = g_ptr_array_new_with_free_func(node_free);
	d->stations = g_ptr_array_new_with_free_func(station_free);
	d->recipes = g_ptr_array_new_with_free_func(recipe_free);
	d->catches = g_ptr_array_new_with_free_func(catch_free);
	d->by_profession = g_hash_table_new(g_str_hash, g_str_equal);
	d->by_material = g_hash_table_new(g_str_hash, g_str_equal);
	d->by_node = g_hash_table_new(g_str_hash, g_str_equal);
	d->by_station = g_hash_table_new(g_str_hash, g_str_equal);
	d->by_recipe = g_hash_table_new(g_str_hash, g_str_equal);
	d->profession_defs = g_hash_table_new(g_str_hash, g_str_equal);
	d->recipe_defs = g_hash_table_new(g_str_hash, g_str_equal);
}

/* =========================================================================
 * Node helpers
 * ========================================================================= */

static gboolean G_GNUC_PRINTF(3, 4)
fail(
	GError      **error,
	const gchar  *what,
	const gchar  *format,
	...
){
	g_autofree gchar *message = NULL;
	va_list args;

	va_start(args, format);
	message = g_strdup_vprintf(format, args);
	va_end(args);
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "professions table: %s: %s", what, message);
	return FALSE;
}

/* an integer or double member; FALSE when absent or not numeric */
static gboolean
member_number(
	GVariant    *dict,
	const gchar *key,
	gdouble     *out
){
	g_autoptr(GVariant) node = NULL;
	gint64 value;

	node = lf_items_node_member(dict, key);
	if (node == NULL)
		return FALSE;
	if (g_variant_is_of_type(node, G_VARIANT_TYPE_DOUBLE)) {
		*out = g_variant_get_double(node);
		return isfinite(*out);
	}
	if (lf_items_node_int(node, &value)) {
		*out = (gdouble)value;
		return TRUE;
	}
	return FALSE;
}

/* an optional integer member in [lo, hi], @fallback when absent */
static gboolean
member_int(
	GVariant     *dict,
	const gchar  *key,
	gint          fallback,
	gint          lo,
	gint          hi,
	gint         *out,
	const gchar  *what,
	GError      **error
){
	g_autoptr(GVariant) node = NULL;
	gint64 value;

	node = lf_items_node_member(dict, key);
	if (node == NULL) {
		*out = fallback;
		return TRUE;
	}
	if (!lf_items_node_int(node, &value) || value < lo || value > hi)
		return fail(error, what, "\"%s\" is not an integer in %d .. %d", key, lo, hi);
	*out = (gint)value;
	return TRUE;
}

/* an optional number member in [lo, hi], @fallback when absent */
static gboolean
member_double(
	GVariant     *dict,
	const gchar  *key,
	gdouble       fallback,
	gdouble       lo,
	gdouble       hi,
	gdouble      *out,
	const gchar  *what,
	GError      **error
){
	g_autoptr(GVariant) node = NULL;
	gdouble value;

	node = lf_items_node_member(dict, key);
	if (node == NULL) {
		*out = fallback;
		return TRUE;
	}
	if (!member_number(dict, key, &value) || value < lo || value > hi)
		return fail(error, what, "\"%s\" is not a number in %g .. %g", key, lo, hi);
	*out = value;
	return TRUE;
}

/* an optional string member (transfer full), NULL when absent */
static gboolean
member_string(
	GVariant     *dict,
	const gchar  *key,
	gboolean      required,
	gchar       **out,
	const gchar  *what,
	GError      **error
){
	g_autoptr(GVariant) node = NULL;
	const gchar *text;

	*out = NULL;
	node = lf_items_node_member(dict, key);
	if (node == NULL) {
		if (required)
			return fail(error, what, "no \"%s\"", key);
		return TRUE;
	}
	text = lf_items_node_string(node);
	if (text == NULL || text[0] == '\0')
		return fail(error, what, "\"%s\" is not a string", key);
	*out = g_strdup(text);
	return TRUE;
}

/* an optional boolean member */
static gboolean
member_bool(
	GVariant     *dict,
	const gchar  *key,
	gboolean     *out,
	const gchar  *what,
	GError      **error
){
	g_autoptr(GVariant) node = NULL;

	*out = FALSE;
	node = lf_items_node_member(dict, key);
	if (node == NULL)
		return TRUE;
	if (!g_variant_is_of_type(node, G_VARIANT_TYPE_BOOLEAN))
		return fail(error, what, "\"%s\" is not a boolean", key);
	*out = g_variant_get_boolean(node);
	return TRUE;
}

/* a [lo, hi] pair of integers in [min, max] */
static gboolean
pair_int(
	GVariant     *node,
	gint          min,
	gint          max,
	gint         *lo,
	gint         *hi,
	const gchar  *what,
	GError      **error
){
	g_autoptr(GVariant) a = NULL;
	g_autoptr(GVariant) b = NULL;
	gint64 va;
	gint64 vb;

	a = lf_items_node_element(node, 0);
	b = lf_items_node_element(node, 1);
	if (lf_items_node_length(node) != 2 || !lf_items_node_int(a, &va) || !lf_items_node_int(b, &vb) ||
	    va < min || vb > max || va > vb)
		return fail(error, what, "a range is [lo, hi] in %d .. %d", min, max);
	*lo = (gint)va;
	*hi = (gint)vb;
	return TRUE;
}

/* a list of enum nicks as a bit set (values below 64) */
static gboolean
nick_bits(
	GVariant     *list,
	GType         type,
	guint64      *out,
	const gchar  *what,
	GError      **error
){
	gsize i;

	*out = 0;
	if (list == NULL)
		return TRUE;
	if (!g_variant_is_of_type(list, G_VARIANT_TYPE("av")))
		return fail(error, what, "expected a list of %s names", g_type_name(type));
	for (i = 0; i < lf_items_node_length(list); i++) {
		g_autoptr(GVariant) node = NULL;
		const gchar *nick;
		gint value;

		node = lf_items_node_element(list, i);
		nick = lf_items_node_string(node);
		if (nick == NULL || !lf_enum_from_nick(type, nick, &value) || value < 0 || value >= 64)
			return fail(error, what, "unknown %s \"%s\"", g_type_name(type), nick != NULL ? nick : "?");
		*out |= G_GUINT64_CONSTANT(1) << value;
	}
	return TRUE;
}

/* a list member of nicks as bits */
static gboolean
member_bits(
	GVariant     *dict,
	const gchar  *key,
	GType         type,
	guint64      *out,
	const gchar  *what,
	GError      **error
){
	g_autoptr(GVariant) list = NULL;

	list = lf_items_node_member(dict, key);
	return nick_bits(list, type, out, what, error);
}

/* the a{sv} mapping member @key (transfer full), NULL with an error */
static GVariant *
member_map(
	GVariant     *dict,
	const gchar  *key,
	gboolean      required,
	GError      **error
){
	GVariant *node;

	node = lf_items_node_member(dict, key);
	if (node == NULL) {
		if (required)
			fail(error, "data", "no \"%s\" mapping", key);
		return NULL;
	}
	if (!g_variant_is_of_type(node, G_VARIANT_TYPE_VARDICT)) {
		g_variant_unref(node);
		fail(error, key, "is not a mapping");
		return NULL;
	}
	return node;
}

/* a valid id: lower case letters, digits and dashes */
static gboolean
valid_id(const gchar *id)
{
	const gchar *p;

	if (id == NULL || id[0] == '\0' || strlen(id) > 64)
		return FALSE;
	for (p = id; *p != '\0'; p++)
		if (!g_ascii_islower(*p) && !g_ascii_isdigit(*p) && *p != '-')
			return FALSE;
	return TRUE;
}

/* =========================================================================
 * Sections
 * ========================================================================= */

/* one rank list (av of {name, cap, level, cost}) into LrgProfessionTier* */
static gboolean
parse_ranks(
	GVariant     *list,
	GPtrArray    *out,
	const gchar  *what,
	GError      **error
){
	guint last_cap;
	gsize i;

	if (!g_variant_is_of_type(list, G_VARIANT_TYPE("av")) || lf_items_node_length(list) == 0)
		return fail(error, what, "ranks must be a non-empty list");
	last_cap = 0;
	for (i = 0; i < lf_items_node_length(list); i++) {
		g_autoptr(GVariant) rank = NULL;
		g_autofree gchar *name = NULL;
		gint cap;
		gint level;
		gint cost;

		rank = lf_items_node_element(list, i);
		if (rank == NULL || !g_variant_is_of_type(rank, G_VARIANT_TYPE_VARDICT))
			return fail(error, what, "rank %" G_GSIZE_FORMAT " is not a mapping", i);
		if (!member_string(rank, "name", TRUE, &name, what, error) ||
		    !member_int(rank, "cap", -1, 1, LRG_PROFESSION_SKILL_LIMIT, &cap, what, error) ||
		    !member_int(rank, "level", 1, 0, 1000, &level, what, error) ||
		    !member_int(rank, "cost", 0, 0, 10000000, &cost, what, error))
			return FALSE;
		if (cap < 0 || (guint)cap <= last_cap)
			return fail(error, what, "rank \"%s\": caps must rise", name);
		last_cap = (guint)cap;
		g_ptr_array_add(out, lrg_profession_tier_new(name, (guint)cap, (guint)level, (guint)cost));
	}
	return TRUE;
}

static gboolean
parse_professions(
	LfPtData     *d,
	GVariant     *data,
	GError      **error
){
	g_autoptr(GVariant) ranks = NULL;
	g_autoptr(GVariant) map = NULL;
	GVariantIter iter;
	const gchar *id;
	GVariant *value;

	ranks = lf_items_node_member(data, "ranks");
	if (ranks == NULL || !parse_ranks(ranks, d->ranks, "ranks", error)) {
		if (ranks == NULL)
			fail(error, "data", "no \"ranks\" list");
		return FALSE;
	}
	map = member_map(data, "professions", TRUE, error);
	if (map == NULL)
		return FALSE;
	g_variant_iter_init(&iter, map);
	while (g_variant_iter_next(&iter, "{&sv}", &id, &value)) {
		g_autoptr(GVariant) entry = NULL;
		g_autoptr(GVariant) own_ranks = NULL;
		g_autoptr(GVariant) specs = NULL;
		g_autoptr(GPtrArray) tiers = NULL;
		g_autofree gchar *category = NULL;
		LfPtProfession *p;
		gint cat;
		guint i;

		entry = value;
		while (g_variant_is_of_type(entry, G_VARIANT_TYPE_VARIANT)) {
			GVariant *inner = g_variant_get_variant(entry);
			g_variant_unref(entry);
			entry = inner;
		}
		if (!valid_id(id) || !g_variant_is_of_type(entry, G_VARIANT_TYPE_VARDICT))
			return fail(error, "professions", "bad profession \"%s\"", id);
		if (g_hash_table_contains(d->by_profession, id))
			return fail(error, id, "listed twice");
		p = g_new0(LfPtProfession, 1);
		p->id = g_strdup(id);
		p->specs = g_ptr_array_new_with_free_func(spec_free);
		g_ptr_array_add(d->professions, p);
		g_hash_table_insert(d->by_profession, p->id, p);
		if (!member_string(entry, "name", TRUE, &p->name, id, error) ||
		    !member_string(entry, "description", FALSE, &p->description, id, error) ||
		    !member_string(entry, "category", TRUE, &category, id, error))
			return FALSE;
		if (!lf_enum_from_nick(LRG_TYPE_PROFESSION_CATEGORY, category, &cat))
			return fail(error, id, "unknown category \"%s\"", category);
		p->category = (LrgProfessionCategory)cat;

		/* its ranks: its own, else the defaults */
		tiers = g_ptr_array_new_with_free_func((GDestroyNotify)lrg_profession_tier_free);
		own_ranks = lf_items_node_member(entry, "ranks");
		if (own_ranks != NULL) {
			if (!parse_ranks(own_ranks, tiers, id, error))
				return FALSE;
		} else {
			for (i = 0; i < d->ranks->len; i++)
				g_ptr_array_add(tiers, lrg_profession_tier_copy(g_ptr_array_index(d->ranks, i)));
		}
		/* single player: every profession may be learned (secondary) */
		p->def = lrg_profession_def_new(p->id, LRG_PROFESSION_KIND_SECONDARY, p->category);
		lrg_profession_def_set_name(p->def, p->name);
		lrg_profession_def_set_description(p->def, p->description);
		for (i = 0; i < tiers->len; i++)
			if (!lrg_profession_def_add_tier(p->def, lrg_profession_tier_copy(g_ptr_array_index(tiers, i)), NULL))
				return fail(error, id, "rank %u was refused", i);
		g_hash_table_insert(d->profession_defs, p->id, p->def);

		/* its specialisations */
		specs = lf_items_node_member(entry, "specialisations");
		if (specs != NULL) {
			GVariantIter spec_iter;
			const gchar *spec_id;
			GVariant *spec_value;

			if (!g_variant_is_of_type(specs, G_VARIANT_TYPE_VARDICT))
				return fail(error, id, "specialisations must be a mapping");
			g_variant_iter_init(&spec_iter, specs);
			while (g_variant_iter_next(&spec_iter, "{&sv}", &spec_id, &spec_value)) {
				g_autoptr(GVariant) spec = NULL;
				LfPtSpec *s;
				gint rank;

				spec = spec_value;
				while (g_variant_is_of_type(spec, G_VARIANT_TYPE_VARIANT)) {
					GVariant *inner = g_variant_get_variant(spec);
					g_variant_unref(spec);
					spec = inner;
				}
				if (!valid_id(spec_id) || !g_variant_is_of_type(spec, G_VARIANT_TYPE_VARDICT))
					return fail(error, id, "bad specialisation \"%s\"", spec_id);
				s = g_new0(LfPtSpec, 1);
				s->id = g_strdup(spec_id);
				g_ptr_array_add(p->specs, s);
				if (!member_string(spec, "name", TRUE, &s->name, spec_id, error) ||
				    !member_int(spec, "rank", 0, 0, (gint)tiers->len - 1, &rank, spec_id, error) ||
				    !member_int(spec, "masterwork", 0, 0, 1000, &s->masterwork, spec_id, error) ||
				    !member_int(spec, "double", 0, 0, 1000, &s->doubled, spec_id, error))
					return FALSE;
				s->rank = (guint)rank;
			}
		}
	}
	if (d->professions->len == 0)
		return fail(error, "professions", "none listed");
	return TRUE;
}

static void
buff_free(gpointer data)
{
	LfPtBuff *b = (LfPtBuff *)data;

	g_free(b->effect);
	g_free(b);
}

/* a meal's "buffs": a list of {effect, magnitude, rounds}; a mistake fails the table */
static gboolean
parse_buffs(
	GVariant      *food,
	LfPtMaterial  *m,
	const gchar   *id,
	GError       **error
){
	g_autoptr(GVariant) list = NULL;
	gsize i;

	list = lf_items_node_member(food, "buffs");
	if (list == NULL)
		return TRUE;
	if (!g_variant_is_of_type(list, G_VARIANT_TYPE("av")) || lf_items_node_length(list) == 0)
		return fail(error, id, "\"buffs\" must be a non-empty list");
	m->food_buffs = g_ptr_array_new_with_free_func(buff_free);
	for (i = 0; i < lf_items_node_length(list); i++) {
		g_autoptr(GVariant) entry = NULL;
		LfPtBuff *b;

		entry = lf_items_node_element(list, i);
		if (entry == NULL || !g_variant_is_of_type(entry, G_VARIANT_TYPE_VARDICT))
			return fail(error, id, "buff %" G_GSIZE_FORMAT " is not a mapping", i);
		b = g_new0(LfPtBuff, 1);
		g_ptr_array_add(m->food_buffs, b);
		if (!member_string(entry, "effect", TRUE, &b->effect, id, error) ||
		    !member_int(entry, "magnitude", 1, 1, 100, &b->magnitude, id, error) ||
		    !member_int(entry, "rounds", 30, 1, 2880, &b->rounds, id, error))
			return FALSE;
	}
	return TRUE;
}

static gboolean
parse_materials(
	LfPtData  *d,
	GVariant  *data,
	GError   **error
){
	g_autoptr(GVariant) map = NULL;
	GVariantIter iter;
	const gchar *id;
	GVariant *value;

	map = member_map(data, "materials", TRUE, error);
	if (map == NULL)
		return FALSE;
	g_variant_iter_init(&iter, map);
	while (g_variant_iter_next(&iter, "{&sv}", &id, &value)) {
		g_autoptr(GVariant) entry = NULL;
		g_autoptr(GVariant) food = NULL;
		LfPtMaterial *m;

		entry = value;
		while (g_variant_is_of_type(entry, G_VARIANT_TYPE_VARIANT)) {
			GVariant *inner = g_variant_get_variant(entry);
			g_variant_unref(entry);
			entry = inner;
		}
		if (!valid_id(id) || !g_variant_is_of_type(entry, G_VARIANT_TYPE_VARDICT))
			return fail(error, "materials", "bad material \"%s\"", id);
		if (g_hash_table_contains(d->by_material, id))
			return fail(error, id, "listed twice");
		m = g_new0(LfPtMaterial, 1);
		m->id = g_strdup(id);
		g_ptr_array_add(d->materials, m);
		g_hash_table_insert(d->by_material, m->id, m);
		if (!member_string(entry, "name", TRUE, &m->name, id, error) ||
		    !member_string(entry, "kind", TRUE, &m->kind, id, error) ||
		    !member_double(entry, "weight", 0.0, 0.0, 100.0, &m->weight, id, error) ||
		    !member_int(entry, "value", 0, 0, 1000000, &m->value, id, error) ||
		    !member_bool(entry, "bait", &m->bait, id, error))
			return FALSE;
		food = lf_items_node_member(entry, "food");
		if (food != NULL) {
			if (!g_variant_is_of_type(food, G_VARIANT_TYPE_VARDICT) ||
			    !member_int(food, "health", 0, 0, 1000, &m->food_health, id, error) ||
			    !member_int(food, "fatigue", 0, 0, 1000, &m->food_fatigue, id, error))
				return error != NULL && *error != NULL ? FALSE : fail(error, id, "bad \"food\"");
			m->food = TRUE;
			if (!parse_buffs(food, m, id, error))
				return FALSE;
		}
	}
	return TRUE;
}

/* a list of {material, count: [lo, hi], chance} yields */
static gboolean
parse_yields(
	LfPtData     *d,
	GVariant     *list,
	GPtrArray    *out,
	const gchar  *what,
	GError      **error
){
	gsize i;

	if (list == NULL || !g_variant_is_of_type(list, G_VARIANT_TYPE("av")) || lf_items_node_length(list) == 0)
		return fail(error, what, "\"yields\" must be a non-empty list");
	for (i = 0; i < lf_items_node_length(list); i++) {
		g_autoptr(GVariant) entry = NULL;
		g_autoptr(GVariant) count = NULL;
		LfPtYield *y;

		entry = lf_items_node_element(list, i);
		if (entry == NULL || !g_variant_is_of_type(entry, G_VARIANT_TYPE_VARDICT))
			return fail(error, what, "yield %" G_GSIZE_FORMAT " is not a mapping", i);
		y = g_new0(LfPtYield, 1);
		g_ptr_array_add(out, y);
		if (!member_string(entry, "material", TRUE, &y->material, what, error) ||
		    !member_int(entry, "chance", 1000, 1, 1000, &y->chance, what, error))
			return FALSE;
		if (!g_hash_table_contains(d->by_material, y->material))
			return fail(error, what, "unknown material \"%s\"", y->material);
		count = lf_items_node_member(entry, "count");
		if (count == NULL) {
			y->lo = 1;
			y->hi = 1;
		} else if (!pair_int(count, 1, 1000, &y->lo, &y->hi, what, error)) {
			return FALSE;
		}
	}
	return TRUE;
}

static gboolean
parse_nodes(
	LfPtData  *d,
	GVariant  *data,
	GError   **error
){
	g_autoptr(GVariant) map = NULL;
	GVariantIter iter;
	const gchar *id;
	GVariant *value;

	map = member_map(data, "nodes", TRUE, error);
	if (map == NULL)
		return FALSE;
	g_variant_iter_init(&iter, map);
	while (g_variant_iter_next(&iter, "{&sv}", &id, &value)) {
		g_autoptr(GVariant) entry = NULL;
		g_autoptr(GVariant) flat = NULL;
		g_autoptr(GVariant) mobiles = NULL;
		g_autoptr(GVariant) yields = NULL;
		guint64 places;
		guint64 climates;
		LfPtNode *n;
		guint i;

		entry = value;
		while (g_variant_is_of_type(entry, G_VARIANT_TYPE_VARIANT)) {
			GVariant *inner = g_variant_get_variant(entry);
			g_variant_unref(entry);
			entry = inner;
		}
		if (!valid_id(id) || !g_variant_is_of_type(entry, G_VARIANT_TYPE_VARDICT))
			return fail(error, "nodes", "bad node \"%s\"", id);
		if (g_hash_table_contains(d->by_node, id))
			return fail(error, id, "listed twice");
		n = g_new0(LfPtNode, 1);
		n->id = g_strdup(id);
		n->mobiles = g_array_new(FALSE, FALSE, sizeof(gint));
		n->yields = g_ptr_array_new_with_free_func(yield_free);
		n->archive = -1;
		g_ptr_array_add(d->nodes, n);
		g_hash_table_insert(d->by_node, n->id, n);
		if (!member_string(entry, "profession", TRUE, &n->profession, id, error) ||
		    !member_int(entry, "skill", 1, 0, LRG_PROFESSION_SKILL_LIMIT, &n->skill, id, error) ||
		    !member_double(entry, "respawn", 24.0, 0.0, 24.0 * 365.0, &n->respawn_hours, id, error))
			return FALSE;
		if (!g_hash_table_contains(d->by_profession, n->profession))
			return fail(error, id, "unknown profession \"%s\"", n->profession);

		/* where: dungeon, exterior, corpse */
		{
			g_autoptr(GVariant) list = NULL;
			gsize k;

			places = 0;
			list = lf_items_node_member(entry, "places");
			for (k = 0; list != NULL && k < lf_items_node_length(list); k++) {
				g_autoptr(GVariant) node = NULL;
				const gchar *nick;

				node = lf_items_node_element(list, k);
				nick = lf_items_node_string(node);
				if (g_strcmp0(nick, "dungeon") == 0)
					places |= LF_PT_PLACE_DUNGEON;
				else if (g_strcmp0(nick, "exterior") == 0)
					places |= LF_PT_PLACE_EXTERIOR;
				else if (g_strcmp0(nick, "corpse") == 0)
					places |= LF_PT_PLACE_CORPSE;
				else
					return fail(error, id, "unknown place \"%s\"", nick != NULL ? nick : "?");
			}
			if (places == 0)
				return fail(error, id, "no \"places\"");
			n->places = (guint)places;
		}
		if (!member_bits(entry, "climates", LF_TYPE_WEATHER_CLIMATE, &climates, id, error))
			return FALSE;
		n->climates = (guint32)climates;

		/* its flat: [archive, record] (corpse nodes have none) */
		flat = lf_items_node_member(entry, "flat");
		if (flat != NULL) {
			g_autoptr(GVariant) a = lf_items_node_element(flat, 0);
			g_autoptr(GVariant) b = lf_items_node_element(flat, 1);
			gint64 archive;
			gint64 record;

			/* [archive, record]: not a range, so no order */
			if (lf_items_node_length(flat) != 2 || !lf_items_node_int(a, &archive) ||
			    !lf_items_node_int(b, &record) || archive < 0 || archive > 511 || record < 0 || record > 255)
				return fail(error, id, "a flat is [archive, record]");
			n->archive = (gint)archive;
			n->record = (gint)record;
		} else if ((n->places & (LF_PT_PLACE_DUNGEON | LF_PT_PLACE_EXTERIOR)) != 0) {
			return fail(error, id, "a node in the world needs a \"flat\"");
		}
		mobiles = lf_items_node_member(entry, "mobiles");
		for (i = 0; mobiles != NULL && i < lf_items_node_length(mobiles); i++) {
			g_autoptr(GVariant) node = NULL;
			gint64 mobile;

			node = lf_items_node_element(mobiles, i);
			if (!lf_items_node_int(node, &mobile) || mobile < 0 || mobile > 65535)
				return fail(error, id, "mobiles are mobile ids");
			{
				gint id_value = (gint)mobile;

				g_array_append_val(n->mobiles, id_value);
			}
		}
		if ((n->places & LF_PT_PLACE_CORPSE) != 0 && n->mobiles->len == 0)
			return fail(error, id, "a corpse node needs \"mobiles\"");

		yields = lf_items_node_member(entry, "yields");
		if (!parse_yields(d, yields, n->yields, id, error))
			return FALSE;

		/* the libregnum definition */
		n->def = lrg_gather_node_def_new(n->id, n->profession);
		lrg_gather_node_def_set_required_skill(n->def, (guint)n->skill);
		/* the respawn is world time here (hours of the game's clock,
		 * LfProfessions keeps the timers); libregnum's own respawn is
		 * real seconds up to a day, so it is left at its default */
		for (i = 0; i < n->yields->len; i++) {
			LfPtYield *y = g_ptr_array_index(n->yields, i);

			lrg_gather_node_def_add_yield(n->def, y->material, (guint)y->lo, (gdouble)y->chance / 1000.0);
		}
	}
	return TRUE;
}

static gboolean
parse_stations(
	LfPtData  *d,
	GVariant  *data,
	GError   **error
){
	g_autoptr(GVariant) map = NULL;
	GVariantIter iter;
	const gchar *id;
	GVariant *value;

	map = member_map(data, "stations", TRUE, error);
	if (map == NULL)
		return FALSE;
	g_variant_iter_init(&iter, map);
	while (g_variant_iter_next(&iter, "{&sv}", &id, &value)) {
		g_autoptr(GVariant) entry = NULL;
		LfPtStation *s;

		entry = value;
		while (g_variant_is_of_type(entry, G_VARIANT_TYPE_VARIANT)) {
			GVariant *inner = g_variant_get_variant(entry);
			g_variant_unref(entry);
			entry = inner;
		}
		if (!valid_id(id) || !g_variant_is_of_type(entry, G_VARIANT_TYPE_VARDICT))
			return fail(error, "stations", "bad station \"%s\"", id);
		if (g_hash_table_contains(d->by_station, id))
			return fail(error, id, "listed twice");
		s = g_new0(LfPtStation, 1);
		s->id = g_strdup(id);
		g_ptr_array_add(d->stations, s);
		g_hash_table_insert(d->by_station, s->id, s);
		if (!member_string(entry, "name", TRUE, &s->name, id, error) ||
		    !member_bits(entry, "buildings", LF_TYPE_BUILDING_TYPE, &s->buildings, id, error))
			return FALSE;
	}
	return TRUE;
}

/* TRUE when the mapping has member @key */
static gboolean
has_member(
	GVariant    *dict,
	const gchar *key
){
	g_autoptr(GVariant) node = NULL;

	node = lf_items_node_member(dict, key);
	return node != NULL;
}

/* a recipe's product mapping */
static gboolean
parse_product(
	LfPtData     *d,
	LfPtRecipe   *r,
	GVariant     *product,
	GError      **error
){
	g_autoptr(GVariant) item = NULL;

	if (product == NULL || !g_variant_is_of_type(product, G_VARIANT_TYPE_VARDICT))
		return fail(error, r->id, "no \"product\" mapping");
	if (!member_int(product, "count", 1, 1, 1000, &r->count, r->id, error))
		return FALSE;
	r->material = -1;
	item = lf_items_node_member(product, "item");
	if (has_member(product, "material")) {
		r->product = LF_PT_PRODUCT_MATERIAL;
		if (!member_string(product, "material", TRUE, &r->product_id, r->id, error))
			return FALSE;
		if (!g_hash_table_contains(d->by_material, r->product_id))
			return fail(error, r->id, "unknown product material \"%s\"", r->product_id);
	} else if (item != NULL) {
		g_autofree gchar *group = NULL;

		r->product = LF_PT_PRODUCT_ITEM;
		if (!g_variant_is_of_type(item, G_VARIANT_TYPE_VARDICT) ||
		    !member_string(item, "group", TRUE, &group, r->id, error) ||
		    !member_int(item, "index", 0, 0, 255, &r->index, r->id, error) ||
		    !member_int(item, "material", -1, -1, 0x0fff, &r->material, r->id, error))
			return error != NULL && *error != NULL ? FALSE : fail(error, r->id, "bad \"item\"");
		if (!lf_enum_from_nick(LF_TYPE_ITEM_GROUP, group, &r->group) || r->group == LF_ITEM_GROUP_NONE)
			return fail(error, r->id, "unknown item group \"%s\"", group);
		r->product_id = g_strdup_printf("%s-%d", group, r->index);
	} else if (has_member(product, "potion")) {
		r->product = LF_PT_PRODUCT_POTION;
		if (!member_string(product, "potion", TRUE, &r->product_id, r->id, error))
			return FALSE;
	} else if (has_member(product, "gem")) {
		r->product = LF_PT_PRODUCT_GEM;
		if (!member_string(product, "gem", TRUE, &r->product_id, r->id, error))
			return FALSE;
	} else {
		return fail(error, r->id, "a product is a material, an item, a potion or a gem");
	}
	return TRUE;
}

static gboolean
parse_recipes(
	LfPtData  *d,
	GVariant  *data,
	GError   **error
){
	g_autoptr(GVariant) map = NULL;
	GVariantIter iter;
	const gchar *id;
	GVariant *value;

	map = member_map(data, "recipes", TRUE, error);
	if (map == NULL)
		return FALSE;
	g_variant_iter_init(&iter, map);
	while (g_variant_iter_next(&iter, "{&sv}", &id, &value)) {
		g_autoptr(GVariant) entry = NULL;
		g_autoptr(GVariant) reagents = NULL;
		g_autoptr(GVariant) product = NULL;
		g_autofree gchar *source = NULL;
		const LfPtProfession *p;
		GVariantIter reagent_iter;
		const gchar *reagent_id;
		GVariant *reagent_value;
		LfPtRecipe *r;
		gint source_value;
		guint i;

		entry = value;
		while (g_variant_is_of_type(entry, G_VARIANT_TYPE_VARIANT)) {
			GVariant *inner = g_variant_get_variant(entry);
			g_variant_unref(entry);
			entry = inner;
		}
		if (!valid_id(id) || !g_variant_is_of_type(entry, G_VARIANT_TYPE_VARDICT))
			return fail(error, "recipes", "bad recipe \"%s\"", id);
		if (g_hash_table_contains(d->by_recipe, id))
			return fail(error, id, "listed twice");
		r = g_new0(LfPtRecipe, 1);
		r->id = g_strdup(id);
		r->reagents = g_ptr_array_new_with_free_func(yield_free);
		g_ptr_array_add(d->recipes, r);
		g_hash_table_insert(d->by_recipe, r->id, r);
		if (!member_string(entry, "profession", TRUE, &r->profession, id, error) ||
		    !member_string(entry, "name", TRUE, &r->name, id, error) ||
		    !member_int(entry, "skill", 1, 0, LRG_PROFESSION_SKILL_LIMIT, &r->skill, id, error) ||
		    !member_string(entry, "station", FALSE, &r->station, id, error) ||
		    !member_double(entry, "time", 2.0, 0.0, 600.0, &r->time, id, error) ||
		    !member_int(entry, "cost", 0, 0, 10000000, &r->cost, id, error) ||
		    !member_string(entry, "specialisation", FALSE, &r->spec, id, error) ||
		    !member_string(entry, "source", FALSE, &source, id, error))
			return FALSE;
		p = (const LfPtProfession *)g_hash_table_lookup(d->by_profession, r->profession);
		if (p == NULL)
			return fail(error, id, "unknown profession \"%s\"", r->profession);
		if (r->station != NULL && !g_hash_table_contains(d->by_station, r->station))
			return fail(error, id, "unknown station \"%s\"", r->station);
		if (r->spec != NULL) {
			gboolean found = FALSE;

			for (i = 0; i < p->specs->len; i++)
				found = found || g_strcmp0(((LfPtSpec *)g_ptr_array_index(p->specs, i))->id, r->spec) == 0;
			if (!found)
				return fail(error, id, "%s has no specialisation \"%s\"", r->profession, r->spec);
		}
		source_value = LRG_RECIPE_SOURCE_TRAINER;
		if (source != NULL && !lf_enum_from_nick(LRG_TYPE_RECIPE_SOURCE, source, &source_value))
			return fail(error, id, "unknown source \"%s\"", source);
		r->source = (LrgRecipeSource)source_value;

		reagents = lf_items_node_member(entry, "reagents");
		if (reagents == NULL || !g_variant_is_of_type(reagents, G_VARIANT_TYPE_VARDICT))
			return fail(error, id, "\"reagents\" must be a mapping");
		g_variant_iter_init(&reagent_iter, reagents);
		while (g_variant_iter_next(&reagent_iter, "{&sv}", &reagent_id, &reagent_value)) {
			g_autoptr(GVariant) count_node = NULL;
			LfPtYield *y;
			gint64 count;

			count_node = reagent_value;
			while (g_variant_is_of_type(count_node, G_VARIANT_TYPE_VARIANT)) {
				GVariant *inner = g_variant_get_variant(count_node);
				g_variant_unref(count_node);
				count_node = inner;
			}
			if (!g_hash_table_contains(d->by_material, reagent_id))
				return fail(error, id, "unknown reagent \"%s\"", reagent_id);
			if (!lf_items_node_int(count_node, &count) || count < 1 || count > 1000)
				return fail(error, id, "reagent \"%s\" needs a count in 1 .. 1000", reagent_id);
			y = g_new0(LfPtYield, 1);
			y->material = g_strdup(reagent_id);
			y->lo = (gint)count;
			y->hi = (gint)count;
			y->chance = 1000;
			g_ptr_array_add(r->reagents, y);
		}
		if (r->reagents->len == 0)
			return fail(error, id, "no reagents");
		product = lf_items_node_member(entry, "product");
		if (!parse_product(d, r, product, error))
			return FALSE;

		/* the libregnum definition: reagents and the product by id */
		r->def = lrg_recipe_def_new(r->id, r->profession);
		lrg_recipe_def_set_name(r->def, r->name);
		lrg_recipe_def_set_required_skill(r->def, (guint)r->skill);
		lrg_recipe_def_set_craft_time(r->def, r->time);
		lrg_recipe_def_set_source(r->def, r->source);
		lrg_recipe_def_set_trainer_cost(r->def, (guint)r->cost);
		lrg_recipe_def_set_station(r->def, r->station);
		for (i = 0; i < r->reagents->len; i++) {
			LfPtYield *y = g_ptr_array_index(r->reagents, i);

			lrg_recipe_def_add_reagent(r->def, y->material, (guint)y->lo);
		}
		lrg_recipe_def_add_product(r->def, r->product_id, (guint)r->count, 1.0);
		g_hash_table_insert(d->recipe_defs, r->id, r->def);
	}
	return TRUE;
}

static gboolean
parse_rolls(
	LfPtData  *d,
	GVariant  *data,
	GError   **error
){
	g_autoptr(GVariant) masterwork = NULL;
	g_autoptr(GVariant) gather = NULL;

	masterwork = member_map(data, "masterwork", TRUE, error);
	if (masterwork == NULL ||
	    !member_int(masterwork, "base", 20, 0, 1000, &d->mw_base, "masterwork", error) ||
	    !member_int(masterwork, "per-skill", 3, 0, 1000, &d->mw_per_skill, "masterwork", error) ||
	    !member_int(masterwork, "perfect", 300, 100, 10000, &d->mw_perfect, "masterwork", error) ||
	    !member_int(masterwork, "cap", 400, 0, 1000, &d->mw_cap, "masterwork", error))
		return FALSE;
	gather = member_map(data, "gather", TRUE, error);
	if (gather == NULL ||
	    !member_int(gather, "per-skill", 8, 0, 1000, &d->gather_per_skill, "gather", error) ||
	    !member_int(gather, "uncommon", 60, 0, 1000, &d->gather_uncommon, "gather", error) ||
	    !member_int(gather, "rare", 8, 0, 1000, &d->gather_rare, "gather", error) ||
	    !member_int(gather, "skill-cap", 600, 0, 1000, &d->gather_skill_cap, "gather", error))
		return FALSE;
	return TRUE;
}

static gboolean
parse_fishing(
	LfPtData  *d,
	GVariant  *data,
	GError   **error
){
	g_autoptr(GVariant) fishing = NULL;
	g_autoptr(GVariant) bite = NULL;
	g_autoptr(GVariant) catches = NULL;
	gsize i;

	fishing = member_map(data, "fishing", TRUE, error);
	if (fishing == NULL ||
	    !member_string(fishing, "profession", TRUE, &d->fish_profession, "fishing", error) ||
	    !member_double(fishing, "cast", 1.0, 0.0, 60.0, &d->fish_cast, "fishing", error) ||
	    !member_double(fishing, "window", 1.5, 0.1, 60.0, &d->fish_window, "fishing", error) ||
	    !member_int(fishing, "catch-base", 450, 0, 1000, &d->fish_catch_base, "fishing", error) ||
	    !member_int(fishing, "catch-per-skill", 4, 0, 1000, &d->fish_catch_per_skill, "fishing", error) ||
	    !member_int(fishing, "catch-cap", 900, 0, 1000, &d->fish_catch_cap, "fishing", error) ||
	    !member_int(fishing, "bait-bite", 60, 1, 100, &d->fish_bait_bite, "fishing", error))
		return FALSE;
	if (!g_hash_table_contains(d->by_profession, d->fish_profession))
		return fail(error, "fishing", "unknown profession \"%s\"", d->fish_profession);
	bite = lf_items_node_member(fishing, "bite");
	if (bite == NULL || lf_items_node_length(bite) != 2)
		return fail(error, "fishing", "\"bite\" is [min, max] seconds");
	{
		g_autoptr(GVariant) a = lf_items_node_element(bite, 0);
		g_autoptr(GVariant) b = lf_items_node_element(bite, 1);
		gint64 ia;
		gint64 ib;

		d->fish_bite_lo = a != NULL && g_variant_is_of_type(a, G_VARIANT_TYPE_DOUBLE)
		                  ? g_variant_get_double(a) : (lf_items_node_int(a, &ia) ? (gdouble)ia : -1.0);
		d->fish_bite_hi = b != NULL && g_variant_is_of_type(b, G_VARIANT_TYPE_DOUBLE)
		                  ? g_variant_get_double(b) : (lf_items_node_int(b, &ib) ? (gdouble)ib : -1.0);
		if (!isfinite(d->fish_bite_lo) || !isfinite(d->fish_bite_hi) || d->fish_bite_lo <= 0.0 ||
		    d->fish_bite_hi < d->fish_bite_lo || d->fish_bite_hi > 600.0)
			return fail(error, "fishing", "\"bite\" is [min, max] seconds");
	}

	catches = lf_items_node_member(fishing, "catches");
	if (catches == NULL || lf_items_node_length(catches) == 0)
		return fail(error, "fishing", "no \"catches\"");
	for (i = 0; i < lf_items_node_length(catches); i++) {
		g_autoptr(GVariant) entry = NULL;
		g_autoptr(GVariant) hours = NULL;
		guint64 waters;
		guint64 climates;
		LfPtCatch *c;

		entry = lf_items_node_element(catches, i);
		if (entry == NULL || !g_variant_is_of_type(entry, G_VARIANT_TYPE_VARDICT))
			return fail(error, "fishing", "catch %" G_GSIZE_FORMAT " is not a mapping", i);
		c = g_new0(LfPtCatch, 1);
		g_ptr_array_add(d->catches, c);
		if (!member_string(entry, "material", TRUE, &c->material, "catch", error) ||
		    !member_string(entry, "bait", FALSE, &c->bait, c->material, error) ||
		    !member_int(entry, "skill", 1, 0, LRG_PROFESSION_SKILL_LIMIT, &c->skill, c->material, error) ||
		    !member_int(entry, "weight", 10, 1, 100000, &c->weight, c->material, error) ||
		    !member_bits(entry, "waters", LF_TYPE_FISHING_WATER, &waters, c->material, error) ||
		    !member_bits(entry, "climates", LF_TYPE_WEATHER_CLIMATE, &climates, c->material, error))
			return FALSE;
		if (!g_hash_table_contains(d->by_material, c->material))
			return fail(error, "fishing", "unknown catch \"%s\"", c->material);
		if (c->bait != NULL && !g_hash_table_contains(d->by_material, c->bait))
			return fail(error, c->material, "unknown bait \"%s\"", c->bait);
		if ((waters & (G_GUINT64_CONSTANT(1) << LF_FISHING_WATER_NONE)) != 0 || waters == 0)
			return fail(error, c->material, "a catch needs \"waters\"");
		c->waters = (guint)waters;
		c->climates = (guint32)climates;
		hours = lf_items_node_member(entry, "hours");
		c->from = 0;
		c->to = 24;
		if (hours != NULL) {
			g_autoptr(GVariant) a = lf_items_node_element(hours, 0);
			g_autoptr(GVariant) b = lf_items_node_element(hours, 1);
			gint64 from;
			gint64 to;

			/* [from, to): to may be below from (past midnight) */
			if (lf_items_node_length(hours) != 2 || !lf_items_node_int(a, &from) ||
			    !lf_items_node_int(b, &to) || from < 0 || from > 24 || to < 0 || to > 24 || from == to)
				return fail(error, c->material, "\"hours\" is [from, to) in 0 .. 24");
			c->from = (gint)from;
			c->to = (gint)to;
		}
	}
	return TRUE;
}

/* =========================================================================
 * Construction
 * ========================================================================= */

LfProfessionsTable *
lf_professions_table_new_from_data(
	GVariant  *data,
	GError   **error
){
	g_autoptr(LfProfessionsTable) self = NULL;

	g_return_val_if_fail(data != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (!g_variant_is_of_type(data, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "professions table: data is not a mapping");
		return NULL;
	}
	self = (LfProfessionsTable *)g_object_new(LF_TYPE_PROFESSIONS_TABLE, NULL);
	if (!parse_professions(&self->data, data, error) || !parse_materials(&self->data, data, error) ||
	    !parse_nodes(&self->data, data, error) || !parse_stations(&self->data, data, error) ||
	    !parse_recipes(&self->data, data, error) || !parse_rolls(&self->data, data, error) ||
	    !parse_fishing(&self->data, data, error))
		return NULL;
	return g_steal_pointer(&self);
}

LfProfessionsTable *
lf_professions_table_get_default(void)
{
	static LfProfessionsTable *table = NULL;
	static gboolean tried = FALSE;

	if (!tried) {
		g_autoptr(GVariant) data = NULL;
		g_autoptr(GError) error = NULL;

		tried = TRUE;
		data = lf_tables_get_data(lf_tables_get_default(), "professions");
		if (data == NULL)
			g_warning("professions: the built-in tables have no \"professions\" table");
		else if ((table = lf_professions_table_new_from_data(data, &error)) == NULL)
			g_warning("professions: the built-in table: %s", error->message);
	}
	return table;
}

/* =========================================================================
 * Lookups
 * ========================================================================= */

const LfPtData *
lf_professions_table_get_data(LfProfessionsTable *self)
{
	return &self->data;
}

const LfPtProfession *
lf_professions_table_find_profession(
	LfProfessionsTable *self,
	const gchar        *id
){
	return id != NULL ? (const LfPtProfession *)g_hash_table_lookup(self->data.by_profession, id) : NULL;
}

const LfPtMaterial *
lf_professions_table_find_material(
	LfProfessionsTable *self,
	const gchar        *id
){
	return id != NULL ? (const LfPtMaterial *)g_hash_table_lookup(self->data.by_material, id) : NULL;
}

const LfPtNode *
lf_professions_table_find_node(
	LfProfessionsTable *self,
	const gchar        *id
){
	return id != NULL ? (const LfPtNode *)g_hash_table_lookup(self->data.by_node, id) : NULL;
}

const LfPtStation *
lf_professions_table_find_station(
	LfProfessionsTable *self,
	const gchar        *id
){
	return id != NULL ? (const LfPtStation *)g_hash_table_lookup(self->data.by_station, id) : NULL;
}

const LfPtRecipe *
lf_professions_table_find_recipe(
	LfProfessionsTable *self,
	const gchar        *id
){
	return id != NULL ? (const LfPtRecipe *)g_hash_table_lookup(self->data.by_recipe, id) : NULL;
}

const LfPtSpec *
lf_professions_table_find_spec(
	LfProfessionsTable *self,
	const gchar        *profession,
	const gchar        *spec
){
	const LfPtProfession *p;
	guint i;

	p = lf_professions_table_find_profession(self, profession);
	for (i = 0; p != NULL && spec != NULL && i < p->specs->len; i++)
		if (g_strcmp0(((const LfPtSpec *)g_ptr_array_index(p->specs, i))->id, spec) == 0)
			return (const LfPtSpec *)g_ptr_array_index(p->specs, i);
	return NULL;
}

/* the ids of a record array (each record starts with its gchar *id) */
static gchar **
ids_of(GPtrArray *records)
{
	gchar **ids;
	guint i;

	ids = g_new0(gchar *, records->len + 1);
	for (i = 0; i < records->len; i++)
		ids[i] = g_strdup(*(gchar **)g_ptr_array_index(records, i));
	return ids;
}

gchar **
lf_professions_table_get_profession_ids(LfProfessionsTable *self)
{
	g_return_val_if_fail(LF_IS_PROFESSIONS_TABLE(self), NULL);
	return ids_of(self->data.professions);
}

/* recipes by required skill, then id */
static gint
compare_recipes(
	gconstpointer a,
	gconstpointer b
){
	const LfPtRecipe *ra;
	const LfPtRecipe *rb;

	ra = *(const LfPtRecipe * const *)a;
	rb = *(const LfPtRecipe * const *)b;
	if (ra->skill != rb->skill)
		return ra->skill < rb->skill ? -1 : 1;
	return g_strcmp0(ra->id, rb->id);
}

gchar **
lf_professions_table_get_recipe_ids(
	LfProfessionsTable *self,
	const gchar        *profession
){
	g_autoptr(GPtrArray) chosen = NULL;
	gchar **ids;
	guint i;

	g_return_val_if_fail(LF_IS_PROFESSIONS_TABLE(self), NULL);

	chosen = g_ptr_array_new();
	for (i = 0; i < self->data.recipes->len; i++) {
		LfPtRecipe *r = g_ptr_array_index(self->data.recipes, i);

		if (profession == NULL || g_strcmp0(r->profession, profession) == 0)
			g_ptr_array_add(chosen, r);
	}
	g_ptr_array_sort(chosen, compare_recipes);
	ids = g_new0(gchar *, chosen->len + 1);
	for (i = 0; i < chosen->len; i++)
		ids[i] = g_strdup(((LfPtRecipe *)g_ptr_array_index(chosen, i))->id);
	return ids;
}

/* qsort over gchar* elements */
static int
compare_strings(
	const void *a,
	const void *b
){
	return g_strcmp0(*(const gchar * const *)a, *(const gchar * const *)b);
}

gchar **
lf_professions_table_get_material_ids(LfProfessionsTable *self)
{
	gchar **ids;

	g_return_val_if_fail(LF_IS_PROFESSIONS_TABLE(self), NULL);

	ids = ids_of(self->data.materials);
	qsort(ids, g_strv_length(ids), sizeof(gchar *), compare_strings);
	return ids;
}

gchar **
lf_professions_table_get_node_ids(LfProfessionsTable *self)
{
	g_return_val_if_fail(LF_IS_PROFESSIONS_TABLE(self), NULL);
	return ids_of(self->data.nodes);
}

gchar **
lf_professions_table_get_station_ids(LfProfessionsTable *self)
{
	g_return_val_if_fail(LF_IS_PROFESSIONS_TABLE(self), NULL);
	return ids_of(self->data.stations);
}

const gchar *
lf_professions_table_get_name(
	LfProfessionsTable *self,
	const gchar        *id
){
	const LfPtProfession *p;
	const LfPtMaterial *m;
	const LfPtRecipe *r;
	const LfPtStation *s;
	const LfPtNode *n;
	const gchar *slash;

	g_return_val_if_fail(LF_IS_PROFESSIONS_TABLE(self), NULL);

	if (id == NULL)
		return NULL;
	/* "profession/specialisation" */
	slash = strchr(id, '/');
	if (slash != NULL) {
		g_autofree gchar *profession = g_strndup(id, (gsize)(slash - id));
		const LfPtSpec *spec = lf_professions_table_find_spec(self, profession, slash + 1);

		return spec != NULL ? spec->name : NULL;
	}
	if ((p = lf_professions_table_find_profession(self, id)) != NULL)
		return p->name;
	if ((m = lf_professions_table_find_material(self, id)) != NULL)
		return m->name;
	if ((r = lf_professions_table_find_recipe(self, id)) != NULL)
		return r->name;
	if ((s = lf_professions_table_find_station(self, id)) != NULL)
		return s->name;
	if ((n = lf_professions_table_find_node(self, id)) != NULL)
		return lf_professions_table_get_name(self, n->profession);
	return NULL;
}

gdouble
lf_professions_table_get_material_weight(
	LfProfessionsTable *self,
	const gchar        *material
){
	const LfPtMaterial *m;

	g_return_val_if_fail(LF_IS_PROFESSIONS_TABLE(self), 0.0);

	m = lf_professions_table_find_material(self, material);
	return m != NULL ? m->weight : 0.0;
}
