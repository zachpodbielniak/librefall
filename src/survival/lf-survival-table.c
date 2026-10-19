/*
 * lf-survival-table.c - survival's tables, parsed and checked (M13, U13.7)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Parses the `data` nodes of data/tables/survival.yaml and
 * data/tables/tavern-menus.yaml (YAML as LfTables makes it: mappings
 * a{sv}, sequences av, integers x, numbers d) into LfSvData.  Every
 * record is checked before the data is used: a missing or out-of-range
 * value fails the whole parse with LF_ERROR_INVALID_DATA naming it, and
 * the half-built data is freed, so nothing half-parsed is ever used.
 */

#include "librefall.h"
#include "survival/lf-survival-private.h"
#include "items/lf-items-private.h"

#include <math.h>
#include <string.h>

static const gchar *const kind_nicks[] = {
	"food", "water", "skin", "camp", "fuel", "tinder", "rest", "meal", "drink"
};

const gchar *
lf_sv_kind_nick(LfSvKind kind)
{
	if ((guint)kind >= G_N_ELEMENTS(kind_nicks))
		return "food";
	return kind_nicks[kind];
}

/* =========================================================================
 * Freeing
 * ========================================================================= */

static void
item_free(gpointer data)
{
	LfSvItem *item;

	item = (LfSvItem *)data;
	g_free(item->id);
	g_free(item->name);
	g_free(item);
}

static void
row_free(gpointer data)
{
	g_free(((LfSvRow *)data)->item);
	g_free(data);
}

static void
menu_free(gpointer data)
{
	LfSvMenu *menu;

	menu = (LfSvMenu *)data;
	g_free(menu->id);
	g_free(menu->name);
	g_clear_pointer(&menu->regions, g_array_unref);
	g_clear_pointer(&menu->climates, g_array_unref);
	g_clear_pointer(&menu->region_climates, g_array_unref);
	g_clear_pointer(&menu->rows, g_ptr_array_unref);
	g_free(menu);
}

void
lf_sv_data_clear(LfSvData *data)
{
	g_clear_pointer(&data->fire_flats, g_array_unref);
	g_clear_pointer(&data->fire_models, g_array_unref);
	g_clear_pointer(&data->water_flats, g_array_unref);
	g_clear_pointer(&data->by_provision, g_hash_table_unref);
	g_clear_pointer(&data->provisions, g_ptr_array_unref);
	g_clear_pointer(&data->starting, g_ptr_array_unref);
	g_clear_pointer(&data->bag_foods, g_hash_table_unref);
	g_clear_pointer(&data->by_dish, g_hash_table_unref);
	g_clear_pointer(&data->dishes, g_ptr_array_unref);
	g_clear_pointer(&data->menus, g_ptr_array_unref);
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
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "survival table: %s: %s", what, message);
	return FALSE;
}

/* a numeric node (integer or finite double) */
static gboolean
node_number(
	GVariant *node,
	gdouble  *out
){
	gint64 value;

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

/* a required number member of @dict in [lo, hi] */
static gboolean
need_number(
	GVariant     *dict,
	const gchar  *key,
	gdouble       lo,
	gdouble       hi,
	gdouble      *out,
	GError      **error
){
	g_autoptr(GVariant) node = NULL;

	node = lf_items_node_member(dict, key);
	if (!node_number(node, out))
		return fail(error, key, "missing or not a number");
	if (*out < lo || *out > hi)
		return fail(error, key, "%g is outside %g .. %g", *out, lo, hi);
	return TRUE;
}

/* an optional number member, @fallback when absent */
static gboolean
opt_number(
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

	node = lf_items_node_member(dict, key);
	if (node == NULL) {
		*out = fallback;
		return TRUE;
	}
	if (!node_number(node, out))
		return fail(error, what, "%s is not a number", key);
	if (*out < lo || *out > hi)
		return fail(error, what, "%s %g is outside %g .. %g", key, *out, lo, hi);
	return TRUE;
}

/* a required list member of exactly @count numbers in [lo, hi] */
static gboolean
need_numbers(
	GVariant     *dict,
	const gchar  *key,
	guint         count,
	gdouble       lo,
	gdouble       hi,
	gdouble      *out,
	GError      **error
){
	g_autoptr(GVariant) list = NULL;
	guint i;

	list = lf_items_node_member(dict, key);
	if (list == NULL || !g_variant_is_of_type(list, G_VARIANT_TYPE("av")))
		return fail(error, key, "missing or not a list");
	if (lf_items_node_length(list) != count)
		return fail(error, key, "has %" G_GSIZE_FORMAT " values, not %u", lf_items_node_length(list), count);
	for (i = 0; i < count; i++) {
		g_autoptr(GVariant) node = NULL;

		node = lf_items_node_element(list, i);
		if (!node_number(node, &out[i]))
			return fail(error, key, "value %u is not a number", i);
		if (out[i] < lo || out[i] > hi)
			return fail(error, key, "value %u (%g) is outside %g .. %g", i, out[i], lo, hi);
		if (i > 0 && count <= 4 && out[i] <= out[i - 1] && lo >= 0.0)
			return fail(error, key, "the stages must rise");
	}
	return TRUE;
}

/* an integer node in [lo, hi] */
static gboolean
node_int_range(
	GVariant *node,
	gint      lo,
	gint      hi,
	gint     *out
){
	gint64 value;

	if (node == NULL || !lf_items_node_int(node, &value) || value < lo || value > hi)
		return FALSE;
	*out = (gint)value;
	return TRUE;
}

/* a list of [archive, record] pairs */
static gboolean
parse_flats(
	GVariant     *dict,
	const gchar  *key,
	GArray      **out,
	GError      **error
){
	g_autoptr(GVariant) list = NULL;
	gsize i;

	list = lf_items_node_member(dict, key);
	if (list == NULL || !g_variant_is_of_type(list, G_VARIANT_TYPE("av")))
		return fail(error, key, "missing or not a list");
	*out = g_array_new(FALSE, FALSE, sizeof(LfSvFlat));
	for (i = 0; i < lf_items_node_length(list); i++) {
		g_autoptr(GVariant) pair = NULL;
		g_autoptr(GVariant) a = NULL;
		g_autoptr(GVariant) r = NULL;
		LfSvFlat flat;

		pair = lf_items_node_element(list, i);
		if (pair == NULL || lf_items_node_length(pair) != 2)
			return fail(error, key, "flat %" G_GSIZE_FORMAT " is not [archive, record]", i);
		a = lf_items_node_element(pair, 0);
		r = lf_items_node_element(pair, 1);
		if (!node_int_range(a, 0, 511, &flat.archive) || !node_int_range(r, 0, 255, &flat.record))
			return fail(error, key, "flat %" G_GSIZE_FORMAT " is out of range", i);
		g_array_append_val(*out, flat);
	}
	return TRUE;
}

/*
 * parse_models:
 * Gaps (G10): an optional list of ARCH3D model ids (fire-models: the
 * fireplaces whose fire is a texture on the model, not a flat); absent
 * is an empty list.
 */
static gboolean
parse_models(
	GVariant     *dict,
	const gchar  *key,
	GArray      **out,
	GError      **error
){
	g_autoptr(GVariant) list = NULL;
	gsize i;

	*out = g_array_new(FALSE, FALSE, sizeof(guint32));
	list = lf_items_node_member(dict, key);
	if (list == NULL)
		return TRUE;
	if (!g_variant_is_of_type(list, G_VARIANT_TYPE("av")))
		return fail(error, key, "not a list");
	for (i = 0; i < lf_items_node_length(list); i++) {
		g_autoptr(GVariant) v = lf_items_node_element(list, i);
		gint id;
		guint32 model;

		if (v == NULL || !node_int_range(v, 0, 0xffffff, &id))
			return fail(error, key, "model %" G_GSIZE_FORMAT " is not an ARCH3D id", i);
		model = (guint32)id;
		g_array_append_val(*out, model);
	}
	return TRUE;
}

/* =========================================================================
 * Items (provisions, dishes)
 * ========================================================================= */

static gboolean
kind_from_nick(
	const gchar *nick,
	gboolean     dish,
	LfSvKind    *out
){
	guint i;

	if (nick == NULL)
		return FALSE;
	for (i = 0; i < G_N_ELEMENTS(kind_nicks); i++) {
		if (strcmp(kind_nicks[i], nick) != 0)
			continue;
		/* dishes are meals and drinks; provisions everything else */
		if (dish != (i == LF_SV_KIND_MEAL || i == LF_SV_KIND_DRINK))
			return FALSE;
		*out = (LfSvKind)i;
		return TRUE;
	}
	return FALSE;
}

static LfSvItem *
parse_item(
	const gchar  *id,
	GVariant     *dict,
	gboolean      dish,
	GError      **error
){
	g_autoptr(GVariant) name = NULL;
	g_autoptr(GVariant) kind = NULL;
	g_autoptr(GVariant) shelter = NULL;
	LfSvItem *item;
	gdouble number;

	if (!g_variant_is_of_type(dict, G_VARIANT_TYPE_VARDICT)) {
		fail(error, id, "not a mapping");
		return NULL;
	}
	item = g_new0(LfSvItem, 1);
	item->id = g_strdup(id);
	name = lf_items_node_member(dict, "name");
	kind = lf_items_node_member(dict, "kind");
	if (lf_items_node_string(name) == NULL || *lf_items_node_string(name) == '\0') {
		fail(error, id, "no name");
		goto failed;
	}
	item->name = g_strdup(lf_items_node_string(name));
	if (!kind_from_nick(lf_items_node_string(kind), dish, &item->kind)) {
		fail(error, id, "kind \"%s\" is not a %s kind", lf_items_node_string(kind) != NULL
		     ? lf_items_node_string(kind) : "", dish ? "dish" : "provision");
		goto failed;
	}
	if (!opt_number(dict, "hunger", 0.0, 0.0, 2880.0, &item->hunger, id, error) ||
	    !opt_number(dict, "thirst", 0.0, -150.0, 150.0, &item->thirst, id, error) ||
	    !opt_number(dict, "warmth", 0.0, 0.0, 30.0, &item->warmth, id, error) ||
	    !opt_number(dict, "weight", 0.0, 0.0, 100.0, &item->weight, id, error))
		goto failed;
	if (!opt_number(dict, "value", 0.0, 0.0, 100000.0, &number, id, error))
		goto failed;
	item->value = (gint)number;
	if (!opt_number(dict, "capacity", 0.0, 0.0, 64.0, &number, id, error))
		goto failed;
	item->capacity = (gint)number;
	if (!opt_number(dict, "sleep", 0.0, 0.0, 200.0, &number, id, error))
		goto failed;
	item->sleep = (gint)number;
	if (!opt_number(dict, "ward", 0.0, 0.0, 100.0, &number, id, error))
		goto failed;
	item->ward = (gint)number;
	shelter = lf_items_node_member(dict, "shelter");
	if (shelter != NULL) {
		if (!g_variant_is_of_type(shelter, G_VARIANT_TYPE_BOOLEAN)) {
			fail(error, id, "shelter is not true or false");
			goto failed;
		}
		item->shelter = g_variant_get_boolean(shelter);
	}

	/* what each kind must have */
	if ((item->kind == LF_SV_KIND_FOOD || item->kind == LF_SV_KIND_MEAL) && item->hunger <= 0.0) {
		fail(error, id, "food answers no hunger");
		goto failed;
	}
	if ((item->kind == LF_SV_KIND_WATER || item->kind == LF_SV_KIND_DRINK) && item->thirst <= 0.0) {
		fail(error, id, "a drink answers no thirst");
		goto failed;
	}
	if (item->kind == LF_SV_KIND_SKIN && item->capacity <= 0) {
		fail(error, id, "a waterskin holds nothing");
		goto failed;
	}
	if ((item->kind == LF_SV_KIND_CAMP || item->kind == LF_SV_KIND_REST) && item->sleep <= 0) {
		fail(error, id, "camp gear and draughts need a sleep share");
		goto failed;
	}
	return item;

failed:
	item_free(item);
	return NULL;
}

/* a mapping of id -> item into @list and @index */
static gboolean
parse_items(
	GVariant      *dict,
	const gchar   *key,
	gboolean       dish,
	GPtrArray    **list,
	GHashTable   **index,
	GError       **error
){
	g_autoptr(GVariant) map = NULL;
	GVariantIter iter;
	const gchar *id;
	GVariant *value;

	map = lf_items_node_member(dict, key);
	if (map == NULL || !g_variant_is_of_type(map, G_VARIANT_TYPE_VARDICT))
		return fail(error, key, "missing or not a mapping");
	*list = g_ptr_array_new_with_free_func(item_free);
	*index = g_hash_table_new(g_str_hash, g_str_equal);
	g_variant_iter_init(&iter, map);
	while (g_variant_iter_next(&iter, "{&sv}", &id, &value)) {
		LfSvItem *item;

		item = parse_item(id, value, dish, error);
		g_variant_unref(value);
		if (item == NULL)
			return FALSE;
		g_ptr_array_add(*list, item);
		g_hash_table_insert(*index, item->id, item);
	}
	if ((*list)->len == 0)
		return fail(error, key, "is empty");
	return TRUE;
}

/* =========================================================================
 * The survival table
 * ========================================================================= */

static gboolean
parse_warmth(
	LfSvData  *d,
	GVariant  *dict,
	GError   **error
){
	g_autoptr(GVariant) map = NULL;
	GVariantIter iter;
	const gchar *slot;
	GVariant *value;

	map = lf_items_node_member(dict, "warmth");
	if (map == NULL || !g_variant_is_of_type(map, G_VARIANT_TYPE_VARDICT))
		return fail(error, "warmth", "missing or not a mapping");
	g_variant_iter_init(&iter, map);
	while (g_variant_iter_next(&iter, "{&sv}", &slot, &value)) {
		g_autoptr(GVariant) inner = NULL;
		gint index;
		gdouble warmth;

		inner = g_variant_ref(value);
		g_variant_unref(value);
		if (!lf_enum_from_nick(LF_TYPE_EQUIP_SLOT, slot, &index) || index < 0 || index >= LF_EQUIP_SLOT_COUNT)
			return fail(error, "warmth", "\"%s\" is not an equipment slot", slot);
		if (!node_number(inner, &warmth) || warmth < 0.0 || warmth > 30.0)
			return fail(error, "warmth", "%s is not 0 .. 30", slot);
		d->warmth[index] = warmth;
	}
	return TRUE;
}

static gboolean
parse_survival(
	LfSvData  *d,
	GVariant  *s,
	GError   **error
){
	g_autoptr(GVariant) pack = NULL;
	g_autoptr(GVariant) bag = NULL;
	g_autoptr(GVariant) campfire = NULL;
	g_autoptr(GVariant) ca = NULL;
	g_autoptr(GVariant) cr = NULL;
	GVariantIter iter;
	const gchar *id;
	GVariant *value;
	gdouble number;

	if (s == NULL || !g_variant_is_of_type(s, G_VARIANT_TYPE_VARDICT))
		return fail(error, "data", "not a mapping");

	/* --- the felt temperature --- */
	if (!need_numbers(s, "climate-base", LF_SV_CLIMATES, -80.0, 80.0, d->climate_base, error) ||
	    !need_numbers(s, "hour-scale", LF_SV_CLIMATES, 0.0, 10.0, d->hour_scale, error) ||
	    !need_numbers(s, "month", LF_SV_MONTHS, -60.0, 60.0, d->month, error) ||
	    !need_numbers(s, "hour", LF_SV_HOURS, -60.0, 60.0, d->hour, error) ||
	    !need_numbers(s, "weather", LF_SV_WEATHERS, -60.0, 60.0, d->weather, error) ||
	    !need_number(s, "interior-scale", 0.0, 1.0, &d->interior_scale, error) ||
	    !need_number(s, "interior-offset", -30.0, 30.0, &d->interior_offset, error) ||
	    !need_number(s, "dungeon-scale", 0.0, 1.0, &d->dungeon_scale, error) ||
	    !need_number(s, "dungeon-offset", -60.0, 60.0, &d->dungeon_offset, error) ||
	    !need_number(s, "altitude-start", -10000.0, 10000.0, &d->altitude_start, error) ||
	    !need_number(s, "altitude-per-degree", 1.0, 10000.0, &d->altitude_per_degree, error) ||
	    !parse_warmth(d, s, error) ||
	    !need_number(s, "breathe-above", -60.0, 60.0, &d->breathe_above, error) ||
	    !need_number(s, "wet-per-warmth", 1.0, 1000.0, &d->wet_per_warmth, error) ||
	    !need_number(s, "wet-per-degree", 1.0, 1000.0, &d->wet_per_degree, error) ||
	    !need_numbers(s, "bands", 3, 1.0, 200.0, d->bands, error))
		return FALSE;

	/* --- fires and water --- */
	if (!need_number(s, "fire-warmth", 0.0, 100.0, &d->fire_warmth, error) ||
	    !need_number(s, "fire-radius", 0.5, 50.0, &d->fire_radius, error) ||
	    !need_number(s, "fire-hours", 0.5, 240.0, &d->fire_hours, error) ||
	    !parse_flats(s, "fire-flats", &d->fire_flats, error) ||
	    !parse_models(s, "fire-models", &d->fire_models, error) ||
	    !parse_flats(s, "water-flats", &d->water_flats, error) ||
	    !need_number(s, "water-radius", 0.5, 50.0, &d->water_radius, error))
		return FALSE;
	campfire = lf_items_node_member(s, "campfire-flat");
	if (campfire == NULL || lf_items_node_length(campfire) != 2)
		return fail(error, "campfire-flat", "not [archive, record]");
	ca = lf_items_node_element(campfire, 0);
	cr = lf_items_node_element(campfire, 1);
	if (!node_int_range(ca, 0, 511, &d->campfire_flat.archive) || !node_int_range(cr, 0, 255, &d->campfire_flat.record))
		return fail(error, "campfire-flat", "out of range");

	/* --- the needs --- */
	if (!need_numbers(s, "hunger-stages", 3, 1.0, 100000.0, d->hunger_stages, error) ||
	    !need_numbers(s, "thirst-stages", 3, 1.0, 1000.0, d->thirst_stages, error) ||
	    !need_numbers(s, "sleep-stages", 3, 0.5, 200.0, d->sleep_stages, error) ||
	    !need_numbers(s, "wetness-stages", 4, 1.0, 10000.0, d->wetness_stages, error) ||
	    !need_number(s, "thirst-per-hour", 0.0, 100.0, &d->thirst_per_hour, error) ||
	    !need_number(s, "thirst-heat-per-ten", 0.0, 10.0, &d->thirst_heat_per_ten, error) ||
	    !need_number(s, "thirst-max", 1.0, 1000.0, &d->thirst_max, error) ||
	    !need_number(s, "awake-free-hours", 0.0, 100.0, &d->awake_free_hours, error) ||
	    !need_number(s, "sleep-debt-per-hour", 0.0, 10.0, &d->sleep_debt_per_hour, error) ||
	    !need_number(s, "sleep-debt-max", 1.0, 1000.0, &d->sleep_debt_max, error) ||
	    !need_number(s, "rest-bed", 0.0, 24.0, &d->rest_bed, error) ||
	    !need_number(s, "rest-fire", 0.0, 24.0, &d->rest_fire, error) ||
	    !need_number(s, "rest-rough", 0.0, 24.0, &d->rest_rough, error) ||
	    !need_number(s, "rough-floor", 0.0, 1000.0, &d->rough_floor, error) ||
	    !need_number(s, "asleep-rate", 0.0, 1.0, &d->asleep_rate, error) ||
	    !need_number(s, "wet-rain", 0.0, 100.0, &d->wet_rain, error) ||
	    !need_number(s, "wet-thunder", 0.0, 100.0, &d->wet_thunder, error) ||
	    !need_number(s, "wet-snow", 0.0, 100.0, &d->wet_snow, error) ||
	    !need_number(s, "wet-wading", 0.0, 100.0, &d->wet_wading, error) ||
	    !need_number(s, "wet-swim-floor", 0.0, 10000.0, &d->wet_swim_floor, error) ||
	    !need_number(s, "wet-max", 1.0, 10000.0, &d->wet_max, error) ||
	    !need_number(s, "dry-base", 0.0, 100.0, &d->dry_base, error) ||
	    !need_number(s, "dry-interior", 0.0, 100.0, &d->dry_interior, error) ||
	    !need_number(s, "dry-fire", 0.0, 100.0, &d->dry_fire, error) ||
	    !need_number(s, "dry-warm", 0.0, 100.0, &d->dry_warm, error) ||
	    !need_number(s, "exposure-fatigue", 0.0, 100.0, &d->exposure_fatigue, error) ||
	    !need_number(s, "hurt-minutes", 1.0, 10000.0, &d->hurt_minutes, error))
		return FALSE;
	if (d->thirst_stages[2] >= d->thirst_max || d->wetness_stages[3] >= d->wet_max ||
	    d->wet_swim_floor > d->wet_max || d->sleep_stages[2] >= d->sleep_debt_max)
		return fail(error, "stages", "a last stage must lie under its need's maximum");

	/* --- provisions --- */
	if (!parse_items(s, "provisions", FALSE, &d->provisions, &d->by_provision, error))
		return FALSE;

	/* --- the starting pack: provision -> count --- */
	pack = lf_items_node_member(s, "starting-pack");
	if (pack == NULL || !g_variant_is_of_type(pack, G_VARIANT_TYPE_VARDICT))
		return fail(error, "starting-pack", "missing or not a mapping");
	d->starting = g_ptr_array_new_with_free_func(row_free);
	g_variant_iter_init(&iter, pack);
	while (g_variant_iter_next(&iter, "{&sv}", &id, &value)) {
		g_autoptr(GVariant) inner = NULL;
		LfSvRow *row;
		gint count;

		inner = g_variant_ref(value);
		g_variant_unref(value);
		if (g_hash_table_lookup(d->by_provision, id) == NULL)
			return fail(error, "starting-pack", "\"%s\" is not a provision", id);
		if (!node_int_range(inner, 1, 999, &count))
			return fail(error, "starting-pack", "%s: not a count 1 .. 999", id);
		row = g_new0(LfSvRow, 1);
		row->item = g_strdup(id);
		row->price = count;
		g_ptr_array_add(d->starting, row);
	}

	/* --- the professions' bag foods --- */
	bag = lf_items_node_member(s, "bag-foods");
	if (bag == NULL || !g_variant_is_of_type(bag, G_VARIANT_TYPE_VARDICT))
		return fail(error, "bag-foods", "missing or not a mapping");
	d->bag_foods = g_hash_table_new_full(g_str_hash, g_str_equal, NULL, item_free);
	g_variant_iter_init(&iter, bag);
	while (g_variant_iter_next(&iter, "{&sv}", &id, &value)) {
		g_autoptr(GVariant) inner = NULL;
		LfSvItem *food;

		inner = g_variant_ref(value);
		g_variant_unref(value);
		if (!g_variant_is_of_type(inner, G_VARIANT_TYPE_VARDICT))
			return fail(error, "bag-foods", "%s: not a mapping", id);
		food = g_new0(LfSvItem, 1);
		food->id = g_strdup(id);
		food->name = g_strdup(id);
		food->kind = LF_SV_KIND_FOOD;
		g_hash_table_insert(d->bag_foods, food->id, food);
		if (!opt_number(inner, "hunger", 0.0, 0.0, 2880.0, &food->hunger, id, error) ||
		    !opt_number(inner, "thirst", 0.0, -150.0, 150.0, &food->thirst, id, error))
			return FALSE;
		if (food->hunger <= 0.0 && food->thirst <= 0.0)
			return fail(error, "bag-foods", "%s answers nothing", id);
	}
	(void)number;
	return TRUE;
}

/* =========================================================================
 * The tavern menus
 * ========================================================================= */

static gboolean
parse_int_list(
	GVariant     *dict,
	const gchar  *key,
	gint          lo,
	gint          hi,
	GArray      **out,
	const gchar  *what,
	GError      **error
){
	g_autoptr(GVariant) list = NULL;
	gsize i;

	*out = g_array_new(FALSE, FALSE, sizeof(gint));
	list = lf_items_node_member(dict, key);
	if (list == NULL)
		return TRUE;
	if (!g_variant_is_of_type(list, G_VARIANT_TYPE("av")))
		return fail(error, what, "%s is not a list", key);
	for (i = 0; i < lf_items_node_length(list); i++) {
		g_autoptr(GVariant) node = NULL;
		gint value;

		node = lf_items_node_element(list, i);
		if (!node_int_range(node, lo, hi, &value))
			return fail(error, what, "%s: value %" G_GSIZE_FORMAT " is not %d .. %d", key, i, lo, hi);
		g_array_append_val(*out, value);
	}
	return TRUE;
}

static gboolean
parse_menus(
	LfSvData  *d,
	GVariant  *m,
	GError   **error
){
	g_autoptr(GVariant) list = NULL;
	gboolean have_default;
	gsize i;

	if (m == NULL || !g_variant_is_of_type(m, G_VARIANT_TYPE_VARDICT))
		return fail(error, "menus data", "not a mapping");
	if (!parse_items(m, "dishes", TRUE, &d->dishes, &d->by_dish, error))
		return FALSE;
	list = lf_items_node_member(m, "menus");
	if (list == NULL || !g_variant_is_of_type(list, G_VARIANT_TYPE("av")) || lf_items_node_length(list) == 0)
		return fail(error, "menus", "missing, empty or not a list");
	d->menus = g_ptr_array_new_with_free_func(menu_free);
	have_default = FALSE;
	for (i = 0; i < lf_items_node_length(list); i++) {
		g_autoptr(GVariant) dict = NULL;
		g_autoptr(GVariant) id = NULL;
		g_autoptr(GVariant) name = NULL;
		g_autoptr(GVariant) items = NULL;
		LfSvMenu *menu;
		gsize r;
		guint j;

		dict = lf_items_node_element(list, i);
		if (dict == NULL || !g_variant_is_of_type(dict, G_VARIANT_TYPE_VARDICT))
			return fail(error, "menus", "menu %" G_GSIZE_FORMAT " is not a mapping", i);
		id = lf_items_node_member(dict, "id");
		name = lf_items_node_member(dict, "name");
		if (lf_items_node_string(id) == NULL || *lf_items_node_string(id) == '\0' ||
		    lf_items_node_string(name) == NULL)
			return fail(error, "menus", "menu %" G_GSIZE_FORMAT " has no id or name", i);
		for (j = 0; j < d->menus->len; j++)
			if (strcmp(((LfSvMenu *)g_ptr_array_index(d->menus, j))->id, lf_items_node_string(id)) == 0)
				return fail(error, "menus", "\"%s\" twice", lf_items_node_string(id));
		menu = g_new0(LfSvMenu, 1);
		menu->id = g_strdup(lf_items_node_string(id));
		menu->name = g_strdup(lf_items_node_string(name));
		menu->rows = g_ptr_array_new_with_free_func(row_free);
		g_ptr_array_add(d->menus, menu);
		if (!parse_int_list(dict, "regions", 0, 61, &menu->regions, menu->id, error) ||
		    !parse_int_list(dict, "climates", LF_SV_CLIMATE_FIRST, LF_SV_CLIMATE_FIRST + LF_SV_CLIMATES - 1,
		                    &menu->climates, menu->id, error) ||
		    !parse_int_list(dict, "region-climates", LF_SV_CLIMATE_FIRST,
		                    LF_SV_CLIMATE_FIRST + LF_SV_CLIMATES - 1, &menu->region_climates, menu->id, error))
			return FALSE;
		/* gaps (G10): the map rows the region's centre lies in, all by default */
		{
			g_autoptr(GArray) rows = NULL;

			if (!parse_int_list(dict, "map-rows", 0, LF_PAK_HEIGHT - 1, &rows, menu->id, error))
				return FALSE;
			if (rows->len != 0 && (rows->len != 2 || g_array_index(rows, gint, 0) > g_array_index(rows, gint, 1)))
				return fail(error, menu->id, "map-rows is not [first, last]");
			menu->map_rows[0] = rows->len == 2 ? g_array_index(rows, gint, 0) : 0;
			menu->map_rows[1] = rows->len == 2 ? g_array_index(rows, gint, 1) : LF_PAK_HEIGHT - 1;
		}
		if (strcmp(menu->id, "default") == 0)
			have_default = TRUE;
		items = lf_items_node_member(dict, "items");
		if (items == NULL || !g_variant_is_of_type(items, G_VARIANT_TYPE("av")) || lf_items_node_length(items) == 0)
			return fail(error, menu->id, "no items");
		for (r = 0; r < lf_items_node_length(items); r++) {
			g_autoptr(GVariant) pair = NULL;
			g_autoptr(GVariant) item = NULL;
			g_autoptr(GVariant) price = NULL;
			LfSvRow *row;
			const gchar *item_id;

			pair = lf_items_node_element(items, r);
			if (pair == NULL || lf_items_node_length(pair) != 2)
				return fail(error, menu->id, "row %" G_GSIZE_FORMAT " is not [item, price]", r);
			item = lf_items_node_element(pair, 0);
			price = lf_items_node_element(pair, 1);
			item_id = lf_items_node_string(item);
			if (item_id == NULL || (g_hash_table_lookup(d->by_dish, item_id) == NULL &&
			                        g_hash_table_lookup(d->by_provision, item_id) == NULL))
				return fail(error, menu->id, "row %" G_GSIZE_FORMAT ": \"%s\" is no dish or provision", r,
				            item_id != NULL ? item_id : "");
			row = g_new0(LfSvRow, 1);
			row->item = g_strdup(item_id);
			g_ptr_array_add(menu->rows, row);
			if (!node_int_range(price, 0, 100000, &row->price))
				return fail(error, menu->id, "row %" G_GSIZE_FORMAT ": the price is not 0 .. 100000", r);
		}
	}
	if (!have_default)
		return fail(error, "menus", "no \"default\" menu");
	return TRUE;
}

/* =========================================================================
 * Entry points
 * ========================================================================= */

gboolean
lf_sv_data_parse(
	LfSvData  *out,
	GVariant  *survival,
	GVariant  *menus,
	GError   **error
){
	memset(out, 0, sizeof(*out));
	if (!parse_survival(out, survival, error) || !parse_menus(out, menus, error)) {
		lf_sv_data_clear(out);
		return FALSE;
	}
	return TRUE;
}

const LfSvItem *
lf_sv_data_find_item(
	const LfSvData *data,
	const gchar    *id
){
	const LfSvItem *item;

	if (id == NULL)
		return NULL;
	item = data->by_dish != NULL ? (const LfSvItem *)g_hash_table_lookup(data->by_dish, id) : NULL;
	if (item == NULL && data->by_provision != NULL)
		item = (const LfSvItem *)g_hash_table_lookup(data->by_provision, id);
	return item;
}
