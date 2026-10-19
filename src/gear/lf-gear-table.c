/*
 * lf-gear-table.c - the gear tiers' data (data/tables/gear.yaml)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M11 unit U11.1.  Parses the `data` node of the gear table into
 * LfGearData (lf-gear-private.h).  The whole table is checked before
 * the object exists: a bad record fails it with LF_ERROR_INVALID_DATA
 * naming the record, and nothing half-parsed is ever used.
 */

#include "librefall.h"
#include "gear/lf-gear-private.h"
#include "items/lf-items-private.h"

#include <string.h>

struct _LfGearTable {
	GObject     parent_instance;

	LfGearData  data;
};

G_DEFINE_FINAL_TYPE(LfGearTable, lf_gear_table, G_TYPE_OBJECT)

/* --- freeing --- */

static void
affix_free(gpointer data)
{
	LfGearAffix *a;
	guint i;

	a = (LfGearAffix *)data;
	g_free(a->id);
	for (i = 0; i < LF_GEAR_BANDS; i++)
		g_free(a->words[i]);
	g_free(a);
}

static void
curse_free(gpointer data)
{
	LfGearCurse *c;

	c = (LfGearCurse *)data;
	g_free(c->id);
	g_free(c->word);
	g_free(c);
}

static void
legendary_free(gpointer data)
{
	LfGearLegendary *l;

	l = (LfGearLegendary *)data;
	g_free(l->id);
	g_free(l->name);
	g_free(l->lore);
	g_array_unref(l->affixes);
	g_array_unref(l->powers);
	g_free(l);
}

static void
gem_free(gpointer data)
{
	LfGearGem *g;

	g = (LfGearGem *)data;
	g_free(g->id);
	g_free(g);
}

static void
set_free(gpointer data)
{
	LfGearSet *s;

	s = (LfGearSet *)data;
	g_free(s->id);
	g_free(s->name);
	g_array_unref(s->bonuses);
	g_free(s);
}

static void
theme_free(gpointer data)
{
	LfGearTheme *t;

	t = (LfGearTheme *)data;
	g_free(t->id);
	g_array_unref(t->mobiles);
	g_array_unref(t->drops);
	g_free(t);
}

static void
lf_gear_table_finalize(GObject *object)
{
	LfGearData *d;
	guint i;

	d = &LF_GEAR_TABLE(object)->data;
	g_clear_pointer(&d->dungeon_levels, g_array_unref);
	g_clear_pointer(&d->poor_words, g_ptr_array_unref);
	g_clear_pointer(&d->affixes, g_ptr_array_unref);
	g_clear_pointer(&d->curses, g_ptr_array_unref);
	g_clear_pointer(&d->legendaries, g_ptr_array_unref);
	g_clear_pointer(&d->gems, g_ptr_array_unref);
	g_clear_pointer(&d->sets, g_ptr_array_unref);
	g_clear_pointer(&d->themes, g_ptr_array_unref);
	for (i = 0; i < G_N_ELEMENTS(d->materials); i++)
		g_free(d->materials[i]);
	G_OBJECT_CLASS(lf_gear_table_parent_class)->finalize(object);
}

static void
lf_gear_table_class_init(LfGearTableClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_gear_table_finalize;
}

static void
lf_gear_table_init(LfGearTable *self)
{
	LfGearData *d;

	d = &self->data;
	d->dungeon_levels = g_array_new(FALSE, TRUE, sizeof(gint));
	d->poor_words = g_ptr_array_new_with_free_func(g_free);
	d->affixes = g_ptr_array_new_with_free_func(affix_free);
	d->curses = g_ptr_array_new_with_free_func(curse_free);
	d->legendaries = g_ptr_array_new_with_free_func(legendary_free);
	d->gems = g_ptr_array_new_with_free_func(gem_free);
	d->sets = g_ptr_array_new_with_free_func(set_free);
	d->themes = g_ptr_array_new_with_free_func(theme_free);
}

/* --- node helpers --- */

/* drops variant boxes around a node (takes and returns a reference) */
static GVariant *
unbox_value(GVariant *node)
{
	GVariant *inner;

	while (node != NULL && g_variant_is_of_type(node, G_VARIANT_TYPE_VARIANT)) {
		inner = g_variant_get_variant(node);
		g_variant_unref(node);
		node = inner;
	}
	return node;
}

/* an integer or double member (TRUE when present and numeric) */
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
		return TRUE;
	}
	if (lf_items_node_int(node, &value)) {
		*out = (gdouble)value;
		return TRUE;
	}
	return FALSE;
}

/* an optional integer member, @fallback when absent; FALSE when not an integer */
static gboolean
member_int_or(
	GVariant     *dict,
	const gchar  *key,
	gint          fallback,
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
	if (!lf_items_node_int(node, &value) || value < G_MININT32 || value > G_MAXINT32) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "gear table: %s: \"%s\" is not an integer",
		            what, key);
		return FALSE;
	}
	*out = (gint)value;
	return TRUE;
}

/* a required string member (transfer none) */
static const gchar *
member_string(
	GVariant     *dict,
	const gchar  *key,
	GVariant    **keep,
	const gchar  *what,
	GError      **error
){
	const gchar *text;

	*keep = lf_items_node_member(dict, key);
	text = lf_items_node_string(*keep);
	if (text == NULL || text[0] == '\0')
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "gear table: %s: no \"%s\" string",
		            what, key);
	return text;
}

/* a group nick list to a bit set; FALSE on an unknown group */
static gboolean
parse_groups(
	GVariant     *list,
	guint32      *out,
	const gchar  *what,
	GError      **error
){
	gsize i;

	*out = 0;
	for (i = 0; i < lf_items_node_length(list); i++) {
		g_autoptr(GVariant) node = NULL;
		const gchar *nick;
		gint group;

		node = lf_items_node_element(list, i);
		nick = lf_items_node_string(node);
		if (nick == NULL || !lf_enum_from_nick(LF_TYPE_ITEM_GROUP, nick, &group) || group < 0 ||
		    group >= 32) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "gear table: %s: unknown group \"%s\"",
			            what, nick != NULL ? nick : "?");
			return FALSE;
		}
		*out |= 1u << group;
	}
	return TRUE;
}

/* reads "kind" and its "param" (an attribute or skill nick) */
static gboolean
parse_kind(
	GVariant     *dict,
	LfAffixKind  *out_kind,
	gint         *out_param,
	const gchar  *what,
	GError      **error
){
	g_autoptr(GVariant) kind_node = NULL;
	g_autoptr(GVariant) param_node = NULL;
	const gchar *kind_nick;
	const gchar *param_nick;
	gint kind;
	gint param;

	kind_nick = member_string(dict, "kind", &kind_node, what, error);
	if (kind_nick == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_AFFIX_KIND, kind_nick, &kind)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "gear table: %s: unknown kind \"%s\"",
		            what, kind_nick);
		return FALSE;
	}
	param = -1;
	param_node = lf_items_node_member(dict, "param");
	param_nick = lf_items_node_string(param_node);
	if (kind == LF_AFFIX_KIND_ATTRIBUTE || kind == LF_AFFIX_KIND_SKILL || kind == LF_AFFIX_KIND_RESISTANCE) {
		GType type;

		type = kind == LF_AFFIX_KIND_ATTRIBUTE ? LF_TYPE_ATTRIBUTE
		       : kind == LF_AFFIX_KIND_SKILL ? LF_TYPE_SKILL : LF_TYPE_RESIST_ELEMENT;
		if (param_nick == NULL || !lf_enum_from_nick(type, param_nick, &param) || param < 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "gear table: %s: kind %s needs a known \"param\"", what, kind_nick);
			return FALSE;
		}
	}
	*out_kind = (LfAffixKind)kind;
	*out_param = param;
	return TRUE;
}

/* a [lo, hi] pair */
static gboolean
parse_range(
	GVariant     *node,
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
	    va > vb || va < -1000 || vb > 1000) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "gear table: %s: a range is [lo, hi]", what);
		return FALSE;
	}
	*lo = (gint)va;
	*hi = (gint)vb;
	return TRUE;
}

/* a {kind, param, value} bonus */
static gboolean
parse_bonus(
	GVariant     *dict,
	LfGearBonus  *out,
	const gchar  *what,
	GError      **error
){
	gint value;

	if (dict == NULL || !g_variant_is_of_type(dict, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "gear table: %s: a bonus is a mapping", what);
		return FALSE;
	}
	if (!parse_kind(dict, &out->kind, &out->param, what, error) ||
	    !member_int_or(dict, "value", 0, &value, what, error))
		return FALSE;
	if (value == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "gear table: %s: a bonus needs a value", what);
		return FALSE;
	}
	out->value = value;
	return TRUE;
}

/* --- sections --- */

static gboolean
parse_tiers(
	LfGearData  *d,
	GVariant    *data,
	GError     **error
){
	g_autoptr(GVariant) tiers = NULL;
	LfItemTier tier;

	tiers = lf_items_node_member(data, "tiers");
	if (tiers == NULL || !g_variant_is_of_type(tiers, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "gear table: no \"tiers\" mapping");
		return FALSE;
	}
	for (tier = LF_ITEM_TIER_POOR; tier <= LF_ITEM_TIER_LEGENDARY; tier++) {
		g_autoptr(GVariant) t = NULL;
		g_autoptr(GVariant) range = NULL;
		const gchar *nick;
		LfGearTier *gt;
		gboolean rolled;

		nick = lf_enum_to_nick(LF_TYPE_ITEM_TIER, (gint)tier);
		t = lf_items_node_member(tiers, nick);
		if (t == NULL || !g_variant_is_of_type(t, G_VARIANT_TYPE_VARDICT)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "gear table: no tier \"%s\"", nick);
			return FALSE;
		}
		gt = &d->tiers[tier];
		rolled = tier >= LF_ITEM_TIER_UNCOMMON;
		if (rolled && (!member_number(t, "base", &gt->base) ||
		               !member_number(t, "per-level", &gt->per_level) ||
		               !member_number(t, "cap", &gt->cap) || gt->base < 0.0 || gt->cap < gt->base ||
		               gt->cap > 1000.0)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "gear table: tier %s needs base <= cap <= 1000 and per-level", nick);
			return FALSE;
		}
		range = lf_items_node_member(t, "affixes");
		gt->affixes_min = gt->affixes_max = 0;
		if (range != NULL && !parse_range(range, &gt->affixes_min, &gt->affixes_max, nick, error))
			return FALSE;
		g_clear_pointer(&range, g_variant_unref);
		range = lf_items_node_member(t, "sockets");
		gt->sockets_min = gt->sockets_max = 0;
		if (range != NULL && !parse_range(range, &gt->sockets_min, &gt->sockets_max, nick, error))
			return FALSE;
		if (!member_int_or(t, "worth", 0, &gt->worth, nick, error) ||
		    !member_int_or(t, "durability", 0, &gt->durability, nick, error) ||
		    !member_int_or(t, "socket-chance", 0, &gt->socket_chance, nick, error) ||
		    !member_int_or(t, "hones", 0, &gt->hones, nick, error) ||
		    !member_int_or(t, "level-offset", 0, &gt->level_offset, nick, error))
			return FALSE;
		if (gt->affixes_min < 0 || gt->affixes_max > 6 || gt->sockets_min < 0 || gt->sockets_max > 3 ||
		    gt->hones < 0 || gt->hones > 10) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "gear table: tier %s: affixes 0 .. 6, sockets 0 .. 3, hones 0 .. 10", nick);
			return FALSE;
		}
	}
	return TRUE;
}

static gboolean
parse_scalars(
	LfGearData  *d,
	GVariant    *data,
	GError     **error
){
	g_autoptr(GVariant) sources = NULL;
	g_autoptr(GVariant) levels = NULL;
	g_autoptr(GVariant) drought = NULL;
	g_autoptr(GVariant) eligible = NULL;
	g_autoptr(GVariant) words = NULL;
	guint i;
	gsize n;

	if (!member_int_or(data, "poor-chance", 0, &d->poor_chance, "poor", error) ||
	    !member_int_or(data, "poor-per-level", 0, &d->poor_per_level, "poor", error) ||
	    !member_int_or(data, "poor-floor", 0, &d->poor_floor, "poor", error) ||
	    !member_int_or(data, "level-scale", 0, &d->level_scale, "level-scale", error) ||
	    !member_int_or(data, "boss-level", 18, &d->boss_level, "boss-level", error) ||
	    !member_int_or(data, "curse-chance", 0, &d->curse_chance, "curse-chance", error) ||
	    !member_int_or(data, "set-chance", 0, &d->set_chance, "set-chance", error))
		return FALSE;
	sources = lf_items_node_member(data, "sources");
	for (i = 0; i < G_N_ELEMENTS(d->source_multiplier); i++) {
		if (!member_int_or(sources, lf_enum_to_nick(LF_TYPE_GEAR_SOURCE, (gint)i), 100,
		                   &d->source_multiplier[i], "sources", error))
			return FALSE;
	}
	levels = lf_items_node_member(data, "dungeon-levels");
	for (n = 0; n < lf_items_node_length(levels); n++) {
		g_autoptr(GVariant) node = NULL;
		gint64 value;
		gint level;

		node = lf_items_node_element(levels, n);
		if (!lf_items_node_int(node, &value) || value < 0 || value > 100) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "gear table: dungeon-levels holds levels 0 .. 100");
			return FALSE;
		}
		level = (gint)value;
		g_array_append_val(d->dungeon_levels, level);
	}
	drought = lf_items_node_member(data, "drought");
	if (!member_int_or(drought, "after", 0, &d->drought_after, "drought", error) ||
	    !member_int_or(drought, "step", 0, &d->drought_step, "drought", error) ||
	    !member_int_or(drought, "max", 0, &d->drought_max, "drought", error))
		return FALSE;
	if (d->drought_after < 0 || d->drought_step < 0 || d->drought_max < 0 || d->drought_max > 1000) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "gear table: drought values out of range");
		return FALSE;
	}
	eligible = lf_items_node_member(data, "eligible");
	if (!parse_groups(eligible, &d->eligible, "eligible", error))
		return FALSE;
	words = lf_items_node_member(data, "poor-words");
	for (n = 0; n < lf_items_node_length(words); n++) {
		g_autoptr(GVariant) node = NULL;
		const gchar *word;

		node = lf_items_node_element(words, n);
		word = lf_items_node_string(node);
		if (word == NULL || word[0] == '\0') {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "gear table: poor-words are strings");
			return FALSE;
		}
		g_ptr_array_add(d->poor_words, g_strdup(word));
	}
	return TRUE;
}

static gboolean
parse_affixes(
	LfGearData  *d,
	GVariant    *data,
	GError     **error
){
	g_autoptr(GVariant) affixes = NULL;
	GVariantIter iter;
	const gchar *id;
	GVariant *boxed;

	affixes = lf_items_node_member(data, "affixes");
	if (affixes == NULL || !g_variant_is_of_type(affixes, G_VARIANT_TYPE_VARDICT) ||
	    g_variant_n_children(affixes) == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "gear table: no \"affixes\" mapping");
		return FALSE;
	}
	g_variant_iter_init(&iter, affixes);
	while (g_variant_iter_next(&iter, "{&sv}", &id, &boxed)) {
		g_autoptr(GVariant) entry = NULL;
		g_autoptr(GVariant) slot_node = NULL;
		g_autoptr(GVariant) groups = NULL;
		g_autoptr(GVariant) words = NULL;
		g_autoptr(GVariant) ranges = NULL;
		LfGearAffix *a;
		const gchar *slot;
		guint b;

		entry = unbox_value(boxed);
		a = g_new0(LfGearAffix, 1);
		a->id = g_strdup(id);
		g_ptr_array_add(d->affixes, a);
		if (!g_variant_is_of_type(entry, G_VARIANT_TYPE_VARDICT) ||
		    !parse_kind(entry, &a->kind, &a->param, id, error))
			return FALSE;
		slot = member_string(entry, "slot", &slot_node, id, error);
		if (slot == NULL)
			return FALSE;
		if (strcmp(slot, "prefix") != 0 && strcmp(slot, "suffix") != 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "gear table: affix %s: slot is prefix or suffix", id);
			return FALSE;
		}
		a->prefix = strcmp(slot, "prefix") == 0;
		groups = lf_items_node_member(entry, "groups");
		if (!parse_groups(groups, &a->groups, id, error))
			return FALSE;
		words = lf_items_node_member(entry, "words");
		ranges = lf_items_node_member(entry, "ranges");
		if (a->groups == 0 || lf_items_node_length(words) != LF_GEAR_BANDS ||
		    lf_items_node_length(ranges) != LF_GEAR_BANDS) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "gear table: affix %s needs groups, %d words and %d ranges", id,
			            LF_GEAR_BANDS, LF_GEAR_BANDS);
			return FALSE;
		}
		for (b = 0; b < LF_GEAR_BANDS; b++) {
			g_autoptr(GVariant) word = NULL;
			g_autoptr(GVariant) range = NULL;

			word = lf_items_node_element(words, b);
			range = lf_items_node_element(ranges, b);
			if (lf_items_node_string(word) == NULL ||
			    !parse_range(range, &a->lo[b], &a->hi[b], id, error)) {
				if (error != NULL && *error == NULL)
					g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
					            "gear table: affix %s: words are strings", id);
				return FALSE;
			}
			a->words[b] = g_strdup(lf_items_node_string(word));
			if (a->lo[b] <= 0) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "gear table: affix %s: values are positive (curses are negative)", id);
				return FALSE;
			}
		}
	}
	return TRUE;
}

static gboolean
parse_curses(
	LfGearData  *d,
	GVariant    *data,
	GError     **error
){
	g_autoptr(GVariant) curses = NULL;
	GVariantIter iter;
	const gchar *id;
	GVariant *boxed;

	curses = lf_items_node_member(data, "curses");
	if (curses == NULL)
		return TRUE;
	g_variant_iter_init(&iter, curses);
	while (g_variant_iter_next(&iter, "{&sv}", &id, &boxed)) {
		g_autoptr(GVariant) entry = NULL;
		g_autoptr(GVariant) range = NULL;
		g_autoptr(GVariant) word_node = NULL;
		g_autoptr(GVariant) groups = NULL;
		LfGearCurse *c;
		const gchar *word;

		entry = unbox_value(boxed);
		c = g_new0(LfGearCurse, 1);
		c->id = g_strdup(id);
		g_ptr_array_add(d->curses, c);
		range = lf_items_node_member(entry, "range");
		if (!parse_kind(entry, &c->kind, &c->param, id, error) ||
		    !parse_range(range, &c->lo, &c->hi, id, error))
			return FALSE;
		word = member_string(entry, "word", &word_node, id, error);
		if (word == NULL)
			return FALSE;
		if (c->hi >= 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "gear table: curse %s: values are negative", id);
			return FALSE;
		}
		c->word = g_strdup(word);
		groups = lf_items_node_member(entry, "groups");
		if (groups != NULL && !parse_groups(groups, &c->groups, id, error))
			return FALSE;
	}
	return TRUE;
}

static gboolean
parse_legendaries(
	LfGearTable  *self,
	GVariant     *data,
	GError      **error
){
	g_autoptr(GVariant) records = NULL;
	LfGearData *d;
	GVariantIter iter;
	const gchar *id;
	GVariant *boxed;

	d = &self->data;
	records = lf_items_node_member(data, "legendaries");
	if (records == NULL)
		return TRUE;
	g_variant_iter_init(&iter, records);
	while (g_variant_iter_next(&iter, "{&sv}", &id, &boxed)) {
		g_autoptr(GVariant) entry = NULL;
		g_autoptr(GVariant) name_node = NULL;
		g_autoptr(GVariant) groups = NULL;
		g_autoptr(GVariant) base = NULL;
		g_autoptr(GVariant) base_group = NULL;
		g_autoptr(GVariant) affixes = NULL;
		g_autoptr(GVariant) powers = NULL;
		LfGearLegendary *l;
		const gchar *name;
		const gchar *group_nick;
		gsize n;

		entry = unbox_value(boxed);
		l = g_new0(LfGearLegendary, 1);
		l->id = g_strdup(id);
		l->affixes = g_array_new(FALSE, TRUE, sizeof(LfGearFixedAffix));
		l->powers = g_array_new(FALSE, TRUE, sizeof(gint));
		g_ptr_array_add(d->legendaries, l);
		name = member_string(entry, "name", &name_node, id, error);
		if (name == NULL)
			return FALSE;
		l->name = g_strdup(name);
		groups = lf_items_node_member(entry, "groups");
		if (!parse_groups(groups, &l->groups, id, error))
			return FALSE;
		base = lf_items_node_member(entry, "base");
		base_group = lf_items_node_member(base, "group");
		group_nick = lf_items_node_string(base_group);
		if (group_nick == NULL || !lf_enum_from_nick(LF_TYPE_ITEM_GROUP, group_nick, &l->base_group) ||
		    !member_int_or(base, "index", -1, &l->base_index, id, error) ||
		    !member_int_or(base, "material", -1, &l->base_material, id, error) || l->base_index < 0 ||
		    l->groups == 0) {
			if (error != NULL && *error == NULL)
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "gear table: legendary %s needs groups and a base {group, index}", id);
			return FALSE;
		}
		affixes = lf_items_node_member(entry, "affixes");
		for (n = 0; n < lf_items_node_length(affixes); n++) {
			g_autoptr(GVariant) a = NULL;
			g_autoptr(GVariant) ref = NULL;
			LfGearFixedAffix fixed;
			const gchar *ref_id;
			guint i;

			a = lf_items_node_element(affixes, n);
			ref = lf_items_node_member(a, "affix");
			ref_id = lf_items_node_string(ref);
			fixed.affix = NULL;
			for (i = 0; ref_id != NULL && i < d->affixes->len; i++) {
				if (strcmp(((LfGearAffix *)g_ptr_array_index(d->affixes, i))->id, ref_id) == 0)
					fixed.affix = (const LfGearAffix *)g_ptr_array_index(d->affixes, i);
			}
			if (fixed.affix == NULL || !member_int_or(a, "value", 0, &fixed.value, id, error) ||
			    fixed.value == 0) {
				if (error != NULL && *error == NULL)
					g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
					            "gear table: legendary %s: affix \"%s\" is not in the pool or has no value",
					            id, ref_id != NULL ? ref_id : "?");
				return FALSE;
			}
			g_array_append_val(l->affixes, fixed);
		}
		powers = lf_items_node_member(entry, "powers");
		for (n = 0; n < lf_items_node_length(powers); n++) {
			g_autoptr(GVariant) p = NULL;
			gint type;
			gint param;

			p = lf_items_node_element(powers, n);
			if (!member_int_or(p, "type", -1, &type, id, error) ||
			    !member_int_or(p, "param", -1, &param, id, error))
				return FALSE;
			if (type < LF_ENCHANTMENT_TYPE_CAST_WHEN_USED || type > LF_ENCHANTMENT_TYPE_SPECIAL_ARTIFACT_EFFECT) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "gear table: legendary %s: power type %d is not an enchantment", id, type);
				return FALSE;
			}
			g_array_append_val(l->powers, type);
			g_array_append_val(l->powers, param);
		}
	}
	return TRUE;
}

static gboolean
parse_gems(
	LfGearData  *d,
	GVariant    *data,
	GError     **error
){
	g_autoptr(GVariant) gems = NULL;
	GVariantIter iter;
	const gchar *id;
	GVariant *boxed;

	gems = lf_items_node_member(data, "gems");
	if (gems == NULL)
		return TRUE;
	g_variant_iter_init(&iter, gems);
	while (g_variant_iter_next(&iter, "{&sv}", &id, &boxed)) {
		g_autoptr(GVariant) entry = NULL;
		g_autoptr(GVariant) weapon = NULL;
		g_autoptr(GVariant) other = NULL;
		LfGearGem *g;

		entry = unbox_value(boxed);
		g = g_new0(LfGearGem, 1);
		g->id = g_strdup(id);
		g_ptr_array_add(d->gems, g);
		weapon = lf_items_node_member(entry, "weapon");
		other = lf_items_node_member(entry, "other");
		if (!member_int_or(entry, "index", -1, &g->index, id, error) ||
		    !parse_bonus(weapon, &g->weapon, id, error) || !parse_bonus(other, &g->other, id, error))
			return FALSE;
		if (g->index < 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "gear table: gem %s needs an index", id);
			return FALSE;
		}
	}
	return TRUE;
}

static gboolean
parse_sets(
	LfGearData  *d,
	GVariant    *data,
	GError     **error
){
	g_autoptr(GVariant) sets = NULL;
	GVariantIter iter;
	const gchar *id;
	GVariant *boxed;

	sets = lf_items_node_member(data, "sets");
	if (sets == NULL)
		return TRUE;
	g_variant_iter_init(&iter, sets);
	while (g_variant_iter_next(&iter, "{&sv}", &id, &boxed)) {
		g_autoptr(GVariant) entry = NULL;
		g_autoptr(GVariant) name_node = NULL;
		g_autoptr(GVariant) groups = NULL;
		g_autoptr(GVariant) bonuses = NULL;
		LfGearSet *s;
		const gchar *name;
		gsize n;

		entry = unbox_value(boxed);
		s = g_new0(LfGearSet, 1);
		s->id = g_strdup(id);
		s->bonuses = g_array_new(FALSE, TRUE, sizeof(LfGearSetBonus));
		g_ptr_array_add(d->sets, s);
		name = member_string(entry, "name", &name_node, id, error);
		if (name == NULL)
			return FALSE;
		s->name = g_strdup(name);
		groups = lf_items_node_member(entry, "groups");
		if (!parse_groups(groups, &s->groups, id, error))
			return FALSE;
		bonuses = lf_items_node_member(entry, "bonuses");
		for (n = 0; n < lf_items_node_length(bonuses); n++) {
			g_autoptr(GVariant) b = NULL;
			LfGearSetBonus bonus;

			b = lf_items_node_element(bonuses, n);
			if (!member_int_or(b, "pieces", 0, &bonus.pieces, id, error) ||
			    !parse_bonus(b, &bonus.bonus, id, error))
				return FALSE;
			if (bonus.pieces < 2) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "gear table: set %s: a bonus needs 2 pieces or more", id);
				return FALSE;
			}
			g_array_append_val(s->bonuses, bonus);
		}
		if (s->groups == 0 || s->bonuses->len == 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "gear table: set %s needs groups and bonuses", id);
			return FALSE;
		}
	}
	return TRUE;
}

static gboolean
parse_themes(
	LfGearTable  *self,
	GVariant     *data,
	GError      **error
){
	g_autoptr(GVariant) themes = NULL;
	LfGearData *d;
	GVariantIter iter;
	const gchar *id;
	GVariant *boxed;

	d = &self->data;
	themes = lf_items_node_member(data, "themes");
	if (themes == NULL)
		return TRUE;
	g_variant_iter_init(&iter, themes);
	while (g_variant_iter_next(&iter, "{&sv}", &id, &boxed)) {
		g_autoptr(GVariant) entry = NULL;
		g_autoptr(GVariant) mobiles = NULL;
		g_autoptr(GVariant) tiers = NULL;
		g_autoptr(GVariant) boss = NULL;
		g_autoptr(GVariant) drops = NULL;
		g_autoptr(GVariant) signature = NULL;
		LfGearTheme *t;
		gsize n;

		entry = unbox_value(boxed);
		t = g_new0(LfGearTheme, 1);
		t->id = g_strdup(id);
		t->mobiles = g_array_new(FALSE, TRUE, sizeof(gint));
		t->drops = g_array_new(FALSE, TRUE, sizeof(LfGearDrop));
		g_ptr_array_add(d->themes, t);
		mobiles = lf_items_node_member(entry, "mobiles");
		for (n = 0; n < lf_items_node_length(mobiles); n++) {
			g_autoptr(GVariant) node = NULL;
			gint64 value;
			gint mobile;

			node = lf_items_node_element(mobiles, n);
			if (!lf_items_node_int(node, &value) || value < 0 || value > 1000) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "gear table: theme %s: mobiles are ids", id);
				return FALSE;
			}
			mobile = (gint)value;
			g_array_append_val(t->mobiles, mobile);
		}
		tiers = lf_items_node_member(entry, "tiers");
		t->tiers = tiers == NULL || !g_variant_is_of_type(tiers, G_VARIANT_TYPE_BOOLEAN) ||
		           g_variant_get_boolean(tiers);
		boss = lf_items_node_member(entry, "boss");
		t->boss = boss != NULL && g_variant_is_of_type(boss, G_VARIANT_TYPE_BOOLEAN) &&
		          g_variant_get_boolean(boss);
		if (!member_int_or(entry, "multiplier", 100, &t->multiplier, id, error))
			return FALSE;
		drops = lf_items_node_member(entry, "drops");
		for (n = 0; n < lf_items_node_length(drops); n++) {
			g_autoptr(GVariant) drop_node = NULL;
			g_autoptr(GVariant) group_node = NULL;
			LfGearDrop drop;
			const gchar *group_nick;

			drop_node = lf_items_node_element(drops, n);
			group_node = lf_items_node_member(drop_node, "group");
			group_nick = lf_items_node_string(group_node);
			if (group_nick == NULL || !lf_enum_from_nick(LF_TYPE_ITEM_GROUP, group_nick, &drop.group) ||
			    !member_int_or(drop_node, "index", -1, &drop.index, id, error) ||
			    !member_int_or(drop_node, "material", -1, &drop.material, id, error) ||
			    !member_int_or(drop_node, "chance", 0, &drop.chance, id, error) || drop.index < 0 ||
			    drop.chance < 0 || drop.chance > 1000) {
				if (error != NULL && *error == NULL)
					g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
					            "gear table: theme %s: a drop is {group, index, material, chance}", id);
				return FALSE;
			}
			g_array_append_val(t->drops, drop);
		}
		signature = lf_items_node_member(entry, "signature");
		if (signature != NULL) {
			g_autoptr(GVariant) ref = NULL;

			ref = lf_items_node_member(signature, "legendary");
			t->signature = lf_gear_table_find_legendary(self, lf_items_node_string(ref));
			if (t->signature == NULL ||
			    !member_int_or(signature, "chance", 0, &t->signature_chance, id, error)) {
				if (error != NULL && *error == NULL)
					g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
					            "gear table: theme %s: the signature names no legendary", id);
				return FALSE;
			}
		}
	}
	return TRUE;
}

static gboolean
parse_services(
	LfGearData  *d,
	GVariant    *data,
	GError     **error
){
	g_autoptr(GVariant) services = NULL;
	g_autoptr(GVariant) salvage = NULL;
	g_autoptr(GVariant) essence = NULL;
	g_autoptr(GVariant) materials = NULL;
	GVariantIter iter;
	const gchar *nick;
	GVariant *boxed;
	guint i;

	services = lf_items_node_member(data, "services");
	if (!member_int_or(services, "hone-gold", 40, &d->hone_gold, "services", error) ||
	    !member_int_or(services, "scry-gold", 30, &d->scry_gold, "services", error) ||
	    !member_int_or(services, "lift-curse-gold", 150, &d->lift_curse_gold, "services", error) ||
	    !member_int_or(services, "lift-curse-per-level", 15, &d->lift_curse_per_level, "services", error) ||
	    !member_int_or(services, "reforge-gold", 60, &d->reforge_gold, "services", error) ||
	    !member_int_or(services, "reforge-scrap", 2, &d->reforge_scrap, "services", error) ||
	    !member_int_or(services, "socket-gold", 25, &d->socket_gold, "services", error))
		return FALSE;
	salvage = lf_items_node_member(services, "salvage");
	essence = lf_items_node_member(services, "essence");
	if (lf_items_node_length(salvage) != G_N_ELEMENTS(d->salvage) ||
	    lf_items_node_length(essence) != G_N_ELEMENTS(d->essence)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "gear table: services need salvage and essence for poor .. legendary (%u each)",
		            (guint)G_N_ELEMENTS(d->salvage));
		return FALSE;
	}
	for (i = 0; i < G_N_ELEMENTS(d->salvage); i++) {
		g_autoptr(GVariant) s = NULL;
		g_autoptr(GVariant) e = NULL;
		gint64 sv;
		gint64 ev;

		s = lf_items_node_element(salvage, i);
		e = lf_items_node_element(essence, i);
		if (!lf_items_node_int(s, &sv) || !lf_items_node_int(e, &ev) || sv < 0 || ev < 0 ||
		    sv > 1000 || ev > 1000) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "gear table: salvage and essence are counts 0 .. 1000");
			return FALSE;
		}
		d->salvage[i] = (gint)sv;
		d->essence[i] = (gint)ev;
	}
	materials = lf_items_node_member(services, "materials");
	if (materials != NULL && g_variant_is_of_type(materials, G_VARIANT_TYPE_VARDICT)) {
		g_variant_iter_init(&iter, materials);
		while (g_variant_iter_next(&iter, "{&sv}", &nick, &boxed)) {
			g_autoptr(GVariant) value = NULL;
			const gchar *material;
			gint group;

			value = unbox_value(boxed);
			material = lf_items_node_string(value);
			if (!lf_enum_from_nick(LF_TYPE_ITEM_GROUP, nick, &group) || group < 0 || group >= 32 ||
			    material == NULL) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "gear table: services.materials maps groups to material names");
				return FALSE;
			}
			g_free(d->materials[group]);
			d->materials[group] = g_strdup(material);
		}
	}
	return TRUE;
}

/* --- construction --- */

LfGearTable *
lf_gear_table_new_from_data(
	GVariant  *data,
	GError   **error
){
	g_autoptr(LfGearTable) self = NULL;

	g_return_val_if_fail(data != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (!g_variant_is_of_type(data, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "gear table: data is not a mapping");
		return NULL;
	}
	self = (LfGearTable *)g_object_new(LF_TYPE_GEAR_TABLE, NULL);
	if (!parse_tiers(&self->data, data, error) || !parse_scalars(&self->data, data, error) ||
	    !parse_affixes(&self->data, data, error) || !parse_curses(&self->data, data, error) ||
	    !parse_legendaries(self, data, error) || !parse_gems(&self->data, data, error) ||
	    !parse_sets(&self->data, data, error) || !parse_themes(self, data, error) ||
	    !parse_services(&self->data, data, error))
		return NULL;
	return g_steal_pointer(&self);
}

LfGearTable *
lf_gear_table_get_default(void)
{
	static LfGearTable *table = NULL;
	static gboolean tried = FALSE;

	if (!tried) {
		g_autoptr(GError) error = NULL;
		GVariant *data;   /* (transfer none): the shared tables keep it */

		tried = TRUE;
		data = lf_tables_get_data(lf_tables_get_default(), "gear");
		if (data == NULL)
			g_warning("gear: the built-in tables have no \"gear\" table");
		else if ((table = lf_gear_table_new_from_data(data, &error)) == NULL)
			g_warning("gear: the built-in gear table: %s", error->message);
	}
	return table;
}

/* --- lookups --- */

const LfGearData *
lf_gear_table_get_data(LfGearTable *table)
{
	return &table->data;
}

#define FIND_BY_ID(array, type, id_value)                                    \
	G_STMT_START {                                                           \
		guint i_;                                                            \
		if ((id_value) == NULL)                                              \
			return NULL;                                                     \
		for (i_ = 0; i_ < (array)->len; i_++) {                              \
			type *r_ = (type *)g_ptr_array_index((array), i_);               \
			if (strcmp(r_->id, (id_value)) == 0)                             \
				return r_;                                                   \
		}                                                                    \
		return NULL;                                                         \
	} G_STMT_END

const LfGearAffix *
lf_gear_table_find_affix(
	LfGearTable *table,
	const gchar *id
){
	FIND_BY_ID(table->data.affixes, LfGearAffix, id);
}

const LfGearLegendary *
lf_gear_table_find_legendary(
	LfGearTable *table,
	const gchar *id
){
	FIND_BY_ID(table->data.legendaries, LfGearLegendary, id);
}

const LfGearGem *
lf_gear_table_find_gem(
	LfGearTable *table,
	const gchar *id
){
	FIND_BY_ID(table->data.gems, LfGearGem, id);
}

const LfGearSet *
lf_gear_table_find_set(
	LfGearTable *table,
	const gchar *id
){
	FIND_BY_ID(table->data.sets, LfGearSet, id);
}

const LfGearTheme *
lf_gear_table_find_theme(
	LfGearTable *table,
	const gchar *id
){
	FIND_BY_ID(table->data.themes, LfGearTheme, id);
}

const LfGearTheme *
lf_gear_table_find_theme_for_mobile(
	LfGearTable *table,
	gint         mobile_id
){
	guint i;
	guint m;

	for (i = 0; i < table->data.themes->len; i++) {
		const LfGearTheme *t;

		t = (const LfGearTheme *)g_ptr_array_index(table->data.themes, i);
		for (m = 0; m < t->mobiles->len; m++) {
			if (g_array_index(t->mobiles, gint, m) == mobile_id)
				return t;
		}
	}
	return NULL;
}

/* the ids of a record array as a GStrv */
static gchar **
ids_of(GPtrArray *array)
{
	GStrvBuilder *builder;
	gchar **result;
	guint i;

	builder = g_strv_builder_new();
	for (i = 0; i < array->len; i++)
		g_strv_builder_add(builder, *(const gchar * const *)g_ptr_array_index(array, i));
	result = g_strv_builder_end(builder);
	g_strv_builder_unref(builder);
	return result;
}

gchar **
lf_gear_table_get_affix_ids(LfGearTable *self)
{
	g_return_val_if_fail(LF_IS_GEAR_TABLE(self), NULL);
	return ids_of(self->data.affixes);
}

gchar **
lf_gear_table_get_legendary_ids(LfGearTable *self)
{
	g_return_val_if_fail(LF_IS_GEAR_TABLE(self), NULL);
	return ids_of(self->data.legendaries);
}

const gchar *
lf_gear_table_get_legendary_name(
	LfGearTable *self,
	const gchar *id
){
	const LfGearLegendary *l;

	g_return_val_if_fail(LF_IS_GEAR_TABLE(self), NULL);

	l = lf_gear_table_find_legendary(self, id);
	return l != NULL ? l->name : NULL;
}

const gchar *
lf_gear_table_get_gem_id(
	LfGearTable *self,
	gint         group_index
){
	guint i;

	g_return_val_if_fail(LF_IS_GEAR_TABLE(self), NULL);

	for (i = 0; i < self->data.gems->len; i++) {
		const LfGearGem *g;

		g = (const LfGearGem *)g_ptr_array_index(self->data.gems, i);
		if (g->index == group_index)
			return g->id;
	}
	return NULL;
}

gchar **
lf_gear_table_get_set_ids(LfGearTable *self)
{
	g_return_val_if_fail(LF_IS_GEAR_TABLE(self), NULL);
	return ids_of(self->data.sets);
}

const gchar *
lf_gear_table_get_set_name(
	LfGearTable *self,
	const gchar *id
){
	const LfGearSet *s;

	g_return_val_if_fail(LF_IS_GEAR_TABLE(self), NULL);

	s = lf_gear_table_find_set(self, id);
	return s != NULL ? s->name : NULL;
}

const gchar *
lf_gear_table_get_theme_id(
	LfGearTable *self,
	gint         mobile_id
){
	const LfGearTheme *t;

	g_return_val_if_fail(LF_IS_GEAR_TABLE(self), NULL);

	t = lf_gear_table_find_theme_for_mobile(self, mobile_id);
	return t != NULL ? t->id : NULL;
}
