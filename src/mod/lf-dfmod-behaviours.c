/*
 * lf-dfmod-behaviours.c - the behaviour components the asset packs ship
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * pack-behaviours.  Daggerfall Unity's mod builder moves a mod's own
 * components out of a prefab into the text asset "<prefab>.imported"
 * (lf-dfmod-prefab.c reads the types).  The RMB Resource Pack and World
 * of Daggerfall scripts on GitHub have no licence.  They were read as a
 * behaviour reference only: nothing was copied (docs/licenses.org).
 * What a component does is re-derived from that behaviour and from the
 * data the player's own bundle carries (docs/mods/models.org,
 * "Behaviours"):
 *
 * - a material swap (RMBRocksMaterials, WODRocksMaterials,
 *   DETCustomRuntimeMaterials, DETCustomRegionMaterials): no fields; the
 *   bundle ships a text asset named exactly like the prefab whose
 *   entries, per world climate or per region, list Daggerfall textures
 *   by material slot for out of winter ("defaultMaterials") and winter
 *   ("winterMaterials");
 * - DisableOutsideWinter: no fields; the object exists in winter only;
 * - RMBCropBillboardBatch: a field of crop billboards (its fields);
 * - DETHarvestableCrop: a harvestable crop flat (its fields).
 */

#include "librefall.h"
#include "mod/lf-dfmod-private.h"

#include <json-glib/json-glib.h>
#include <math.h>
#include <string.h>

/* the most material slots a swap entry may list (the packs: 3) */
#define MAX_SLOTS (16)

/* the climate keys of a swap document, by CLIMATE.PAK value - 223 */
static const gchar *const climate_keys[LF_DFMOD_SWAP_CLIMATES] = {
	"ocean", "desert", "desert2", "mountain", "rainforest", "swamp", "subtropical",
	"mountainWoods", "woodlands", "hauntedWoodlands", "mountainHammerfell",
	"mountainBalfiera"
};

/* Mountain climate only, and only these regions (the packs' own list). */
static const gchar *const HAMMERFELL_REGIONS[] = {
	"Alik'r Desert", "Dragontail Mountains", "Dak'fron", "Lainlyn",
	"Tigonus", "Ephesus", "Santaki"
};

/* ------------------------------------------------------------------ */
/* text assets by name                                                */
/* ------------------------------------------------------------------ */

static GQuark
texts_quark(void)
{
	return g_quark_from_static_string("lf-dfmod-texts");
}

LfDfmodAsset *
lf_dfmod_find_text(
	LfDfmod     *self,
	const gchar *name
){
	g_autofree gchar *key = NULL;
	GHashTable *texts;

	g_return_val_if_fail(LF_IS_DFMOD(self), NULL);
	g_return_val_if_fail(name != NULL, NULL);

	/* one table a bundle, made at the first lookup: a bundle may hold a
	 * prefab and a text asset of one name (the swap documents), which
	 * lf_dfmod_find_asset_by_name() does not tell apart */
	texts = (GHashTable *)g_object_get_qdata(G_OBJECT(self), texts_quark());
	if (texts == NULL) {
		GPtrArray *assets;
		guint i;

		texts = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
		                              (GDestroyNotify)lf_dfmod_asset_unref);
		assets = lf_dfmod_get_assets(self);
		for (i = 0; assets != NULL && i < assets->len; i++) {
			LfDfmodAsset *asset;
			gchar *lower;

			asset = (LfDfmodAsset *)g_ptr_array_index(assets, i);
			if (lf_dfmod_asset_get_kind(asset) != LF_DFMOD_ASSET_TEXT ||
			    lf_dfmod_asset_get_name(asset) == NULL)
				continue;
			lower = g_ascii_strdown(lf_dfmod_asset_get_name(asset), -1);
			if (g_hash_table_contains(texts, lower)) {
				g_free(lower);
				continue;   /* the first of a name wins */
			}
			g_hash_table_insert(texts, lower, lf_dfmod_asset_ref(asset));
		}
		g_object_set_qdata_full(G_OBJECT(self), texts_quark(), texts,
		                        (GDestroyNotify)g_hash_table_unref);
	}
	key = g_ascii_strdown(name, -1);
	return (LfDfmodAsset *)g_hash_table_lookup(texts, key);
}

/* ------------------------------------------------------------------ */
/* lenient JSON                                                       */
/* ------------------------------------------------------------------ */

/*
 * lenient_json:
 * A copy of @data that strict JSON readers take: a comma followed only
 * by blanks and a closing bracket is dropped, and a number's leading
 * zeros ("09") are dropped, outside strings.  Daggerfall Expanded
 * Textures' 45076, 45169 and 45181 carry both; Daggerfall Unity reads
 * them with Newtonsoft's reader, which takes the trailing commas.
 */
static gchar *
lenient_json(
	const gchar *data,
	gsize        size
){
	GString *out;
	gboolean in_string;
	gsize i;

	out = g_string_sized_new(size + 1);
	in_string = FALSE;
	for (i = 0; i < size; i++) {
		gchar c;

		c = data[i];
		if (in_string) {
			g_string_append_c(out, c);
			if (c == '\\' && i + 1 < size) {
				g_string_append_c(out, data[++i]);
			} else if (c == '"') {
				in_string = FALSE;
			}
			continue;
		}
		if (c == '"') {
			in_string = TRUE;
			g_string_append_c(out, c);
			continue;
		}
		if (c == ',') {
			gsize j;

			for (j = i + 1; j < size && g_ascii_isspace(data[j]); j++)
				;
			if (j < size && (data[j] == ']' || data[j] == '}'))
				continue;
			g_string_append_c(out, c);
			continue;
		}
		/* a number starting with zeros followed by a digit */
		if (c == '0' && i + 1 < size && g_ascii_isdigit(data[i + 1]) &&
		    (i == 0 || !(g_ascii_isdigit(data[i - 1]) || data[i - 1] == '.' ||
		                 data[i - 1] == 'e' || data[i - 1] == 'E'))) {
			while (i + 1 < size && data[i] == '0' && g_ascii_isdigit(data[i + 1]))
				i++;
			g_string_append_c(out, data[i]);
			continue;
		}
		g_string_append_c(out, c);
	}
	return g_string_free(out, FALSE);
}

/* parses @data leniently; the root node is copied out (transfer full) */
static JsonNode *
parse_lenient(
	const gchar  *data,
	gsize         size,
	GError      **error
){
	g_autoptr(JsonParser) parser = NULL;
	g_autofree gchar *text = NULL;

	if (data == NULL || size > (gsize)G_MAXSSIZE) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, "no text");
		return NULL;
	}
	text = lenient_json(data, size);
	parser = json_parser_new();
	if (!json_parser_load_from_data(parser, text, -1, error))
		return NULL;
	if (json_parser_get_root(parser) == NULL) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, "an empty document");
		return NULL;
	}
	return json_node_copy(json_parser_get_root(parser));
}

/* an integer member, FALSE when it is missing or no integer */
static gboolean
member_int(
	JsonObject  *obj,
	const gchar *name,
	gint64      *out
){
	JsonNode *node;

	node = json_object_get_member(obj, name);
	if (node == NULL || !JSON_NODE_HOLDS_VALUE(node))
		return FALSE;
	if (json_node_get_value_type(node) == G_TYPE_INT64) {
		*out = json_node_get_int(node);
		return TRUE;
	}
	if (json_node_get_value_type(node) == G_TYPE_DOUBLE) {
		gdouble d;

		d = json_node_get_double(node);
		if (d != (gdouble)(gint64)d)
			return FALSE;
		*out = (gint64)d;
		return TRUE;
	}
	return FALSE;
}

/* a number member as a float, @fallback when missing */
static gboolean
member_float(
	JsonObject  *obj,
	const gchar *name,
	gfloat       fallback,
	gfloat      *out
){
	JsonNode *node;

	node = json_object_get_member(obj, name);
	if (node == NULL) {
		*out = fallback;
		return TRUE;
	}
	if (!JSON_NODE_HOLDS_VALUE(node) ||
	    (json_node_get_value_type(node) != G_TYPE_INT64 &&
	     json_node_get_value_type(node) != G_TYPE_DOUBLE))
		return FALSE;
	*out = (gfloat)json_node_get_double(node);
	return isfinite(*out);
}

/* ------------------------------------------------------------------ */
/* material swaps                                                     */
/* ------------------------------------------------------------------ */

static void
swap_set_clear(LfDfmodSwapSet *set)
{
	g_clear_pointer(&set->normal, g_array_unref);
	g_clear_pointer(&set->winter, g_array_unref);
	set->present = FALSE;
}

static void
swap_region_free(gpointer data)
{
	LfDfmodSwapRegion *r;

	r = (LfDfmodSwapRegion *)data;
	g_free(r->name);
	swap_set_clear(&r->set);
	g_free(r);
}

LfDfmodMaterialSwap *
lf_dfmod_material_swap_ref(LfDfmodMaterialSwap *swap)
{
	g_return_val_if_fail(swap != NULL, NULL);
	g_atomic_int_inc(&swap->ref_count);
	return swap;
}

void
lf_dfmod_material_swap_unref(LfDfmodMaterialSwap *swap)
{
	guint i;

	if (swap == NULL || !g_atomic_int_dec_and_test(&swap->ref_count))
		return;
	for (i = 0; i < LF_DFMOD_SWAP_CLIMATES; i++)
		swap_set_clear(&swap->climates[i]);
	g_clear_pointer(&swap->regions, g_ptr_array_unref);
	g_free(swap->behaviour);
	g_free(swap);
}

/* one list of slots ("defaultMaterials" / "winterMaterials") */
static GArray *
read_slots(
	JsonObject   *entry,
	const gchar  *member,
	const gchar  *where,
	GError      **error
){
	g_autoptr(GArray) slots = NULL;
	JsonNode *node;
	JsonArray *list;
	guint i;

	node = json_object_get_member(entry, member);
	slots = g_array_new(FALSE, TRUE, sizeof(LfDfmodSwapTexture));
	if (node == NULL || JSON_NODE_HOLDS_NULL(node))
		return (GArray *)g_steal_pointer(&slots);
	if (!JSON_NODE_HOLDS_ARRAY(node)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: %s is not a list", where, member);
		return NULL;
	}
	list = json_node_get_array(node);
	if (json_array_get_length(list) > MAX_SLOTS) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: %s lists %u slots (at most %d)",
		            where, member, json_array_get_length(list), MAX_SLOTS);
		return NULL;
	}
	for (i = 0; i < json_array_get_length(list); i++) {
		JsonNode *one;
		LfDfmodSwapTexture t;
		gint64 archive;
		gint64 record;
		gint64 frame;

		one = json_array_get_element(list, i);
		if (!JSON_NODE_HOLDS_OBJECT(one) ||
		    !member_int(json_node_get_object(one), "archive", &archive) ||
		    !member_int(json_node_get_object(one), "record", &record) ||
		    archive < 0 || archive > 65535 || record < 0 || record > 4095) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s: %s slot %u is no {archive, record}", where, member, i);
			return NULL;
		}
		if (!member_int(json_node_get_object(one), "frame", &frame))
			frame = 0;
		t.archive = (gint)archive;
		t.record = (gint)record;
		t.frame = (gint)CLAMP(frame, 0, 255);
		g_array_append_val(slots, t);
	}
	return (GArray *)g_steal_pointer(&slots);
}

/* one climate or region entry */
static gboolean
read_set(
	JsonNode        *node,
	const gchar     *where,
	LfDfmodSwapSet  *set,
	GError         **error
){
	JsonObject *entry;

	memset(set, 0, sizeof(*set));
	if (node == NULL || JSON_NODE_HOLDS_NULL(node))
		return TRUE;
	if (!JSON_NODE_HOLDS_OBJECT(node)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s is not an object", where);
		return FALSE;
	}
	entry = json_node_get_object(node);
	/* an empty entry ("ocean": {}) keeps the prefab's own materials */
	if (json_object_get_size(entry) == 0)
		return TRUE;
	set->normal = read_slots(entry, "defaultMaterials", where, error);
	if (set->normal == NULL)
		return FALSE;
	set->winter = read_slots(entry, "winterMaterials", where, error);
	if (set->winter == NULL) {
		swap_set_clear(set);
		return FALSE;
	}
	set->present = set->normal->len > 0 || set->winter->len > 0;
	return TRUE;
}

LfDfmodMaterialSwap *
lf_dfmod_material_swap_parse(
	const gchar  *behaviour,
	const gchar  *data,
	gsize         size,
	GError      **error
){
	g_autoptr(LfDfmodMaterialSwap) swap = NULL;
	g_autoptr(JsonNode) root = NULL;
	JsonObject *obj;
	JsonNode *regions;
	guint i;

	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	root = parse_lenient(data, size, error);
	if (root == NULL)
		return NULL;
	if (!JSON_NODE_HOLDS_OBJECT(root)) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, "the document is not an object");
		return NULL;
	}
	obj = json_node_get_object(root);
	swap = g_new0(LfDfmodMaterialSwap, 1);
	swap->ref_count = 1;
	swap->behaviour = g_strdup(behaviour != NULL ? behaviour : "");

	/* --- by region: { "regions": [ { "regionName": ..., ... } ] } --- */
	regions = json_object_get_member(obj, "regions");
	if (regions != NULL) {
		JsonArray *list;

		if (!JSON_NODE_HOLDS_ARRAY(regions)) {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, "\"regions\" is not a list");
			return NULL;
		}
		swap->kind = LF_DFMOD_SWAP_BY_REGION;
		swap->regions = g_ptr_array_new_with_free_func(swap_region_free);
		list = json_node_get_array(regions);
		for (i = 0; i < json_array_get_length(list); i++) {
			JsonNode *one;
			const gchar *name;
			LfDfmodSwapRegion *r;

			one = json_array_get_element(list, i);
			name = JSON_NODE_HOLDS_OBJECT(one) ?
			       json_object_get_string_member_with_default(json_node_get_object(one), "regionName", NULL) :
			       NULL;
			if (name == NULL) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "region %u has no regionName", i);
				return NULL;
			}
			r = g_new0(LfDfmodSwapRegion, 1);
			r->name = g_strdup(name);
			g_ptr_array_add(swap->regions, r);
			if (!read_set(one, name, &r->set, error))
				return NULL;
		}
		return (LfDfmodMaterialSwap *)g_steal_pointer(&swap);
	}

	/* --- by climate: { "woodlands": { ... }, ... } --- */
	swap->kind = LF_DFMOD_SWAP_BY_CLIMATE;
	for (i = 0; i < LF_DFMOD_SWAP_CLIMATES; i++)
		if (!read_set(json_object_get_member(obj, climate_keys[i]), climate_keys[i],
		              &swap->climates[i], error))
			return NULL;
	return (LfDfmodMaterialSwap *)g_steal_pointer(&swap);
}

static const gchar *
behaviour_class(const gchar *type)
{
	const gchar *dot;

	if (type == NULL)
		return "";
	dot = strrchr(type, '.');
	return dot != NULL ? dot + 1 : type;
}

static gboolean
is_class(
	const LfDfmodMaterialSwap *swap,
	const gchar               *name
){
	return g_strcmp0(behaviour_class(swap->behaviour), name) == 0;
}

static gboolean
is_rmb_swap(const LfDfmodMaterialSwap *swap)
{
	return is_class(swap, "RMBRocksMaterials") || is_class(swap, "WODRocksMaterials");
}

/* DETCustomRuntimeMaterials and DETCustomRuntimeMaterialsMod */
static gboolean
is_det_runtime(const LfDfmodMaterialSwap *swap)
{
	return g_str_has_prefix(behaviour_class(swap->behaviour), "DETCustomRuntimeMaterials");
}

static gboolean
region_is(
	const gchar *region_name,
	const gchar *want
){
	return region_name != NULL && g_ascii_strcasecmp(region_name, want) == 0;
}

static gboolean
region_is_hammerfell(const gchar *region_name)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS(HAMMERFELL_REGIONS); i++)
		if (region_is(region_name, HAMMERFELL_REGIONS[i]))
			return TRUE;
	return FALSE;
}

static const LfDfmodSwapSet *
climate_at(
	const LfDfmodMaterialSwap *swap,
	gint                       climate
){
	if (climate < 223 || climate > 232)
		return NULL;
	return &swap->climates[climate - 223];
}

/* an entry the fallback may choose: it has summer slots */
static gboolean
set_has_default(const LfDfmodSwapSet *set)
{
	return set != NULL && set->normal != NULL && set->normal->len > 0;
}

/* mountainBalfiera / mountainHammerfell: either season has a slot */
static gboolean
set_has_any(const LfDfmodSwapSet *set)
{
	return (set->normal != NULL && set->normal->len > 0) ||
	       (set->winter != NULL && set->winter->len > 0);
}

static const GArray *
season_slots(
	const LfDfmodSwapSet *set,
	gboolean              winter
){
	const GArray *slots;

	if (set == NULL)
		return NULL;
	slots = winter ? set->winter : set->normal;
	if (slots == NULL || slots->len == 0)
		return NULL;
	return slots;
}

/*
 * The climate whose defaultMaterials an RMB or WoD document uses.
 * One step of fallback, then stop.  -1 keeps the prefab's materials.
 * The ocean key is never returned.
 */
static gint
rmb_resolve(
	const LfDfmodMaterialSwap *swap,
	gint                       climate
){
	const LfDfmodSwapSet *set;
	gint chosen;

	if (climate < 223 || climate > 232)
		chosen = 231;
	else if (climate == 223) {
		set = climate_at(swap, 232);
		chosen = set_has_default(set) ? 232 : 231;
	} else
		chosen = climate;

	if (set_has_default(climate_at(swap, chosen)))
		return chosen;

	switch (chosen) {
	case 225: chosen = 224; break;   /* desert2 -> desert */
	case 228: chosen = 227; break;   /* swamp -> rainforest */
	case 229: chosen = 224; break;   /* subtropical -> desert */
	case 230: chosen = 226; break;   /* mountainWoods -> mountain */
	case 232: chosen = 231; break;   /* hauntedWoodlands -> woodlands */
	default:
		return -1;
	}
	if (set_has_default(climate_at(swap, chosen)))
		return chosen;
	return -1;
}

/* Mountain climate: Balfiera, then Hammerfell when the biomes bundle is mounted. */
static const LfDfmodSwapSet *
mountain_set(
	const LfDfmodMaterialSwap *swap,
	const LfDfmodSwapSet      *mountain,
	const gchar               *region_name,
	gboolean                   biomes_mounted
){
	const LfDfmodSwapSet *balfiera;
	const LfDfmodSwapSet *hammerfell;

	balfiera = &swap->climates[LF_DFMOD_SWAP_BALFIERA];
	hammerfell = &swap->climates[LF_DFMOD_SWAP_HAMMERFELL];
	if (region_is(region_name, "Isle of Balfiera") && set_has_any(balfiera))
		return balfiera;
	if (biomes_mounted && region_is_hammerfell(region_name) && set_has_any(hammerfell))
		return hammerfell;
	if (!biomes_mounted && region_is_hammerfell(region_name) && set_has_any(balfiera))
		return balfiera;
	return mountain;
}

const GArray *
lf_dfmod_material_swap_pick(
	const LfDfmodMaterialSwap *swap,
	gint                       world_climate,
	const gchar               *region_name,
	gboolean                   biomes_mounted,
	gboolean                   winter
){
	const LfDfmodSwapSet *set;
	gint resolved;
	guint i;

	g_return_val_if_fail(swap != NULL, NULL);

	if (swap->kind == LF_DFMOD_SWAP_BY_REGION) {
		set = NULL;
		for (i = 0; region_name != NULL && swap->regions != NULL && i < swap->regions->len; i++) {
			const LfDfmodSwapRegion *r;

			r = (const LfDfmodSwapRegion *)g_ptr_array_index(swap->regions, i);
			if (g_ascii_strcasecmp(r->name, region_name) == 0) {
				set = &r->set;
				break;
			}
		}
		return season_slots(set, winter);
	}

	if (is_rmb_swap(swap)) {
		gboolean snows;

		resolved = rmb_resolve(swap, world_climate);
		set = resolved >= 0 ? climate_at(swap, resolved) : NULL;
		/*
		 * Hammerfell and Balfiera apply to the Mountain climate even
		 * when that climate's own defaultMaterials is empty.  They do
		 * not apply to a mountainWoods that fell back onto mountain.
		 */
		if (world_climate == 226)
			set = mountain_set(swap, set, region_name, biomes_mounted);
		else if (set == NULL)
			return NULL;
		snows = world_climate != 224 && world_climate != 225 && world_climate != 229;
		return season_slots(set, winter && snows);
	}

	if (is_det_runtime(swap) && world_climate == 223) {
		/* DET in an ocean climate uses haunted woodlands, not the ocean key */
		if (set_has_default(climate_at(swap, 232)))
			world_climate = 232;
		else
			world_climate = 231;
	}
	set = climate_at(swap, world_climate);
	if (set == NULL || !set->present)
		return NULL;
	return season_slots(set, winter);
}

gboolean
lf_dfmod_rmb_climate_snows(gint world_climate)
{
	/* unset follows the calendar; the three hot climates never snow */
	if (world_climate < 0)
		return TRUE;
	return world_climate != 224 && world_climate != 225 && world_climate != 229;
}

gboolean
lf_dfmod_is_swap_behaviour(const gchar *type)
{
	static const gchar *const names[] = {
		"RMBRocksMaterials", "WODRocksMaterials", "DETCustomRuntimeMaterials",
		"DETCustomRegionMaterials", "DETCustomRuntimeMaterialsMod"
	};
	const gchar *dot;
	guint i;

	if (type == NULL)
		return FALSE;
	/* "Namespace.Class" or "Class" */
	dot = strrchr(type, '.');
	for (i = 0; i < G_N_ELEMENTS(names); i++)
		if (g_strcmp0(dot != NULL ? dot + 1 : type, names[i]) == 0)
			return TRUE;
	return FALSE;
}

/* the class name of a "$type" (the part after the last dot) */
static const gchar *
class_of(const gchar *type)
{
	const gchar *dot;

	dot = strrchr(type, '.');
	return dot != NULL ? dot + 1 : type;
}

gboolean
lf_dfmod_has_material_swap(
	LfDfmod     *self,
	const gchar *prefab_name
){
	g_autofree gchar *imported = NULL;

	g_return_val_if_fail(LF_IS_DFMOD(self), FALSE);
	if (prefab_name == NULL)
		return FALSE;
	imported = g_strdup_printf("%s.imported", prefab_name);
	return lf_dfmod_find_text(self, imported) != NULL && lf_dfmod_find_text(self, prefab_name) != NULL;
}

/* the root components of an .imported document (transfer full), or NULL */
static JsonNode *
read_root_components(
	LfDfmod     *self,
	const gchar *name
){
	g_autofree gchar *imported = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(JsonNode) root = NULL;
	LfDfmodAsset *asset;
	JsonNode *components;
	const gchar *data;
	gsize size;

	imported = g_strdup_printf("%s.imported", name);
	asset = lf_dfmod_find_text(self, imported);
	if (asset == NULL)
		return NULL;
	bytes = lf_dfmod_load_bytes(self, asset, &error);
	if (bytes == NULL)
		return NULL;
	data = (const gchar *)g_bytes_get_data(bytes, &size);
	root = parse_lenient(data, size, &error);
	if (root == NULL || !JSON_NODE_HOLDS_OBJECT(root))
		return NULL;
	components = json_object_get_member(json_node_get_object(root), "Components");
	if (components == NULL || !JSON_NODE_HOLDS_ARRAY(components))
		return NULL;
	return json_node_copy(components);
}

/* the swap document "<name>" of @self for @behaviour, or NULL (logged) */
static LfDfmodMaterialSwap *
load_swap(
	LfDfmod       *self,
	LfDfmodPrefab *prefab,
	const gchar   *behaviour
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	LfDfmodMaterialSwap *swap;
	LfDfmodAsset *asset;
	const gchar *data;
	gsize size;

	asset = lf_dfmod_find_text(self, prefab->name);
	if (asset == NULL) {
		prefab->unresolved++;
		g_debug("prefab %s: %s names no material document (no text asset \"%s\"); its own "
		        "materials drawn", prefab->name, behaviour, prefab->name);
		return NULL;
	}
	bytes = lf_dfmod_load_bytes(self, asset, &error);
	data = bytes != NULL ? (const gchar *)g_bytes_get_data(bytes, &size) : NULL;
	swap = data != NULL ? lf_dfmod_material_swap_parse(behaviour, data, size, &error) : NULL;
	if (swap == NULL) {
		prefab->unresolved++;
		g_message("prefab %s: the %s document does not read (%s); its own materials drawn",
		          prefab->name, behaviour, error != NULL ? error->message : "no bytes");
	}
	return swap;
}

void
lf_dfmod_read_behaviours(
	LfDfmod       *self,
	LfDfmodPrefab *prefab
){
	g_autoptr(JsonNode) components = NULL;
	JsonArray *list;
	guint i;

	g_return_if_fail(LF_IS_DFMOD(self));
	g_return_if_fail(prefab != NULL);

	components = read_root_components(self, prefab->name);
	if (components == NULL)
		return;
	list = json_node_get_array(components);
	for (i = 0; i < json_array_get_length(list); i++) {
		JsonNode *node;
		JsonObject *c;
		const gchar *type;
		const gchar *cls;

		node = json_array_get_element(list, i);
		if (!JSON_NODE_HOLDS_OBJECT(node))
			continue;
		c = json_node_get_object(node);
		type = json_object_get_string_member_with_default(c, "$type", NULL);
		if (type == NULL)
			continue;
		cls = class_of(type);

		/* --- material swaps: the document beside the prefab --- */
		if (lf_dfmod_is_swap_behaviour(type)) {
			if (prefab->swap == NULL) {
				prefab->swap = load_swap(self, prefab, cls);
				if (prefab->swap != NULL)
					prefab->n_behaviours++;
			}
			continue;
		}

		/* --- DisableOutsideWinter: there in winter only --- */
		if (g_strcmp0(cls, "DisableOutsideWinterMod") == 0 || g_strcmp0(cls, "DisableOutsideWinter") == 0) {
			prefab->winter_only = TRUE;
			prefab->n_behaviours++;
			continue;
		}

		/* --- RMBCropBillboardBatch: a field of crop billboards --- */
		if (g_strcmp0(cls, "RMBCropBillboardBatch") == 0) {
			LfDfmodCropBatch batch;
			gint64 archive;
			gint64 record;

			memset(&batch, 0, sizeof(batch));
			if (!member_int(c, "textureArchive", &archive) || archive < 0 || archive > 511 ||
			    !member_int(c, "initialTextureRecord", &record) || record < 0 || record > 255 ||
			    !member_float(c, "gridDensity", 0.25f, &batch.density) ||
			    !member_float(c, "noiseAmount", 0.0f, &batch.noise) ||
			    !member_float(c, "rangeX", 0.0f, &batch.range[0]) ||
			    !member_float(c, "rangeY", 0.0f, &batch.range[1]) ||
			    !member_float(c, "overlapCheckRadius", 0.0f, &batch.overlap) ||
			    batch.density <= 0.0f || batch.density > 16.0f || batch.range[0] < 0.0f ||
			    batch.range[1] < 0.0f || batch.range[0] > 1024.0f || batch.range[1] > 1024.0f) {
				prefab->unresolved++;
				g_message("prefab %s: RMBCropBillboardBatch fields do not read; no field laid",
				          prefab->name);
				continue;
			}
			batch.archive = (gint)archive;
			batch.record = (gint)record;
			batch.noise = CLAMP(batch.noise, 0.0f, 1.0f);
			batch.overlap = MAX(batch.overlap, 0.0f);
			g_free(prefab->crop_batch);
			prefab->crop_batch = (LfDfmodCropBatch *)g_memdup2(&batch, sizeof(batch));
			prefab->n_behaviours++;
			continue;
		}
	}
}

/* ------------------------------------------------------------------ */
/* harvestable crops                                                  */
/* ------------------------------------------------------------------ */

void
lf_dfmod_crop_clear(LfDfmodCrop *crop)
{
	if (crop == NULL)
		return;
	g_clear_pointer(&crop->ingredient[0], g_free);
	g_clear_pointer(&crop->ingredient[1], g_free);
}

/* "Spring,Summer,Fall" as a bit per LfWorldSeason, 0 when none reads */
static guint
season_mask(const gchar *text)
{
	g_auto(GStrv) parts = NULL;
	guint mask;
	guint i;

	if (text == NULL)
		return 0;
	parts = g_strsplit(text, ",", -1);
	mask = 0;
	for (i = 0; parts[i] != NULL; i++) {
		g_strstrip(parts[i]);
		if (g_ascii_strcasecmp(parts[i], "Fall") == 0 || g_ascii_strcasecmp(parts[i], "Autumn") == 0)
			mask |= 1u << LF_WORLD_SEASON_FALL;
		else if (g_ascii_strcasecmp(parts[i], "Spring") == 0)
			mask |= 1u << LF_WORLD_SEASON_SPRING;
		else if (g_ascii_strcasecmp(parts[i], "Summer") == 0)
			mask |= 1u << LF_WORLD_SEASON_SUMMER;
		else if (g_ascii_strcasecmp(parts[i], "Winter") == 0)
			mask |= 1u << LF_WORLD_SEASON_WINTER;
		else if (parts[i][0] != '\0')
			return 0;
	}
	return mask;
}

guint
lf_dfmod_read_crops(
	LfDfmod *self,
	GArray  *out
){
	GPtrArray *assets;
	guint skipped;
	guint i;

	g_return_val_if_fail(LF_IS_DFMOD(self), 0);
	g_return_val_if_fail(out != NULL, 0);

	skipped = 0;
	assets = lf_dfmod_get_assets(self);
	for (i = 0; assets != NULL && i < assets->len; i++) {
		g_autoptr(JsonNode) components = NULL;
		g_autofree gchar *base = NULL;
		LfDfmodAsset *asset;
		const gchar *name;
		JsonArray *list;
		gint archive;
		gint record;
		gchar *end;
		guint k;

		asset = (LfDfmodAsset *)g_ptr_array_index(assets, i);
		name = lf_dfmod_asset_get_name(asset);
		if (lf_dfmod_asset_get_kind(asset) != LF_DFMOD_ASSET_TEXT || name == NULL ||
		    !g_str_has_suffix(name, ".imported"))
			continue;
		/* only the billboard prefabs "<archive>_<record>" */
		base = g_strndup(name, strlen(name) - strlen(".imported"));
		archive = (gint)g_ascii_strtoll(base, &end, 10);
		if (end == base || *end != '_')
			continue;
		record = (gint)g_ascii_strtoll(end + 1, &end, 10);
		if (*end != '\0')
			continue;
		components = read_root_components(self, base);
		if (components == NULL)
			continue;
		list = json_node_get_array(components);
		for (k = 0; k < json_array_get_length(list); k++) {
			JsonNode *node;
			JsonObject *c;
			const gchar *type;
			const gchar *group;
			LfDfmodCrop crop;
			gint64 a;
			gint64 r;
			gint64 custom;

			node = json_array_get_element(list, k);
			if (!JSON_NODE_HOLDS_OBJECT(node))
				continue;
			c = json_node_get_object(node);
			type = json_object_get_string_member_with_default(c, "$type", NULL);
			if (type == NULL || g_strcmp0(class_of(type), "DETHarvestableCrop") != 0)
				continue;
			memset(&crop, 0, sizeof(crop));
			/* the component's own Archive / Record name the flat; the
			 * prefab's name says the same in every installed one */
			crop.archive = member_int(c, "Archive", &a) ? (gint)a : archive;
			crop.record = member_int(c, "Record", &r) ? (gint)r : record;
			crop.seasons = season_mask(json_object_get_string_member_with_default(c, "validSeasons", NULL));
			group = json_object_get_string_member_with_default(c, "IngredientGroup", NULL);
			crop.group = g_strcmp0(group, "PlantIngredients1") == 0 ? LF_ITEM_GROUP_PLANT_INGREDIENTS1 :
			             g_strcmp0(group, "PlantIngredients2") == 0 ? LF_ITEM_GROUP_PLANT_INGREDIENTS2 : -1;
			crop.ingredient[0] = g_strdup(json_object_get_string_member_with_default(c, "PlantIngredients1",
			                                                                         NULL));
			crop.ingredient[1] = g_strdup(json_object_get_string_member_with_default(c, "PlantIngredients2",
			                                                                         NULL));
			crop.custom = member_int(c, "CustomIngredient", &custom) ? (gint)CLAMP(custom, 0, 65535) : 0;
			if (crop.seasons == 0 || crop.group < 0 || crop.archive < 0 || crop.record < 0 ||
			    crop.ingredient[crop.group == LF_ITEM_GROUP_PLANT_INGREDIENTS1 ? 0 : 1] == NULL) {
				g_message("%s: %s: a DETHarvestableCrop whose seasons or ingredient do not read; "
				          "skipped", lf_dfmod_get_name(self), name);
				lf_dfmod_crop_clear(&crop);
				skipped++;
				continue;
			}
			g_array_append_val(out, crop);
		}
	}
	return skipped;
}

/* ------------------------------------------------------------------ */
/* item templates (pack-close)                                        */
/* ------------------------------------------------------------------ */

void
lf_dfmod_item_template_clear(LfDfmodItemTemplate *t)
{
	if (t != NULL)
		g_clear_pointer(&t->name, g_free);
}

guint
lf_dfmod_read_item_templates(
	LfDfmod *self,
	GArray  *out
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(JsonNode) root = NULL;
	LfDfmodAsset *asset;
	const gchar *data;
	JsonArray *list;
	gsize size;
	guint skipped;
	guint i;

	g_return_val_if_fail(LF_IS_DFMOD(self), 0);
	g_return_val_if_fail(out != NULL, 0);

	asset = lf_dfmod_find_text(self, "ItemTemplates");
	if (asset == NULL)
		return 0;
	bytes = lf_dfmod_load_bytes(self, asset, &error);
	data = bytes != NULL ? (const gchar *)g_bytes_get_data(bytes, &size) : NULL;
	root = data != NULL ? parse_lenient(data, size, &error) : NULL;
	if (root == NULL || !JSON_NODE_HOLDS_ARRAY(root)) {
		g_message("%s: ItemTemplates does not read (%s); its items are not registered", lf_dfmod_get_name(self),
		          error != NULL ? error->message : "not a list");
		return 1;
	}
	skipped = 0;
	list = json_node_get_array(root);
	for (i = 0; i < json_array_get_length(list); i++) {
		JsonNode *node;
		JsonObject *o;
		LfDfmodItemTemplate t;
		gint64 v;
		gfloat w;
		const gchar *name;

		node = json_array_get_element(list, i);
		o = JSON_NODE_HOLDS_OBJECT(node) ? json_node_get_object(node) : NULL;
		name = o != NULL ? json_object_get_string_member_with_default(o, "name", NULL) : NULL;
		memset(&t, 0, sizeof(t));
		if (o == NULL || name == NULL || name[0] == '\0' || !member_int(o, "index", &v) || v < 0 || v > 4095 ||
		    !member_float(o, "baseWeight", -1.0f, &w) || w < 0.0f) {
			g_message("%s: ItemTemplates entry %u has no index, name or weight; skipped",
			          lf_dfmod_get_name(self), i);
			skipped++;
			continue;
		}
		t.index = (gint)v;
		t.name = g_strdup(name);
		t.weight = (gdouble)w;
		t.hit_points = member_int(o, "hitPoints", &v) ? (gint)CLAMP(v, 1, 1000000) : 1;
		t.price = member_int(o, "basePrice", &v) ? (gint)CLAMP(v, 0, 1000000) : 0;
		t.enchantment = member_int(o, "enchantmentPoints", &v) ? (gint)CLAMP(v, 0, 1000000) : 0;
		t.rarity = member_int(o, "rarity", &v) ? (gint)CLAMP(v, 0, 255) : 1;
		t.ingredient = json_object_get_boolean_member_with_default(o, "isIngredient", FALSE);
		t.world_archive = member_int(o, "worldTextureArchive", &v) ? (gint)CLAMP(v, 0, 65535) : 0;
		t.world_record = member_int(o, "worldTextureRecord", &v) ? (gint)CLAMP(v, 0, 4095) : 0;
		t.player_archive = member_int(o, "playerTextureArchive", &v) ? (gint)CLAMP(v, 0, 65535) : t.world_archive;
		t.player_record = member_int(o, "playerTextureRecord", &v) ? (gint)CLAMP(v, 0, 4095) : t.world_record;
		g_array_append_val(out, t);
	}
	return skipped;
}

/* ------------------------------------------------------------------ */
/* shared with lf-dfmod-settings.c                                    */
/* ------------------------------------------------------------------ */

JsonNode *
lf_dfmod_parse_json_lenient(
	const gchar  *data,
	gsize         size,
	GError      **error
){
	return parse_lenient(data, size, error);
}

/* ------------------------------------------------------------------ */
/* crops-parity: the text database                                     */
/* ------------------------------------------------------------------ */

/*
 * unquote:
 * One value of a text table row, trimmed: a quoted value is taken to
 * its closing quote (a doubled quote inside is one quote), an unquoted
 * one to the end of the line less any trailing commas.
 */
static gchar *
unquote(const gchar *value)
{
	GString *out;
	const gchar *p;

	while (*value == ' ' || *value == '\t')
		value++;
	if (*value != '"') {
		gchar *plain;

		plain = g_strstrip(g_strdup(value));
		while (plain[0] != '\0' && plain[strlen(plain) - 1] == ',')
			plain[strlen(plain) - 1] = '\0';
		return g_strstrip(plain);
	}
	out = g_string_new(NULL);
	for (p = value + 1; *p != '\0'; p++) {
		if (*p == '"') {
			if (p[1] == '"') {
				g_string_append_c(out, '"');
				p++;
				continue;
			}
			break;
		}
		g_string_append_c(out, *p);
	}
	return g_string_free(out, FALSE);
}

/*
 * lf_dfmod_read_text:
 * Daggerfall Unity's mod text table ("textdatabase", a "schema: *key,
 * $text" header and one "Key, \"text\"" row a line; blank lines and
 * lines starting with '#' or "//" skipped): the text of @key, matched
 * exactly.
 */
gchar *
lf_dfmod_read_text(
	LfDfmod     *self,
	const gchar *key
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) lines = NULL;
	g_autofree gchar *text = NULL;
	LfDfmodAsset *asset;
	const gchar *data;
	gsize size;
	guint i;

	g_return_val_if_fail(LF_IS_DFMOD(self), NULL);
	g_return_val_if_fail(key != NULL, NULL);

	asset = lf_dfmod_find_text(self, "textdatabase");
	if (asset == NULL)
		return NULL;
	bytes = lf_dfmod_load_bytes(self, asset, &error);
	if (bytes == NULL) {
		g_message("dfmod: %s: textdatabase: %s", lf_dfmod_get_name(self), error->message);
		return NULL;
	}
	data = (const gchar *)g_bytes_get_data(bytes, &size);
	text = g_strndup(data, size);
	lines = g_strsplit_set(text, "\r\n", -1);
	for (i = 0; lines[i] != NULL; i++) {
		g_autofree gchar *name = NULL;
		gchar *line;
		gchar *comma;

		line = g_strstrip(lines[i]);
		/* a UTF-8 byte order mark before the first line */
		if (g_str_has_prefix(line, "\xEF\xBB\xBF"))
			line += 3;
		if (line[0] == '\0' || line[0] == '#' || g_str_has_prefix(line, "//") ||
		    g_ascii_strncasecmp(line, "schema:", 7) == 0)
			continue;
		comma = strchr(line, ',');
		if (comma == NULL)
			continue;
		name = g_strstrip(g_strndup(line, (gsize)(comma - line)));
		if (strcmp(name, key) == 0)
			return unquote(comma + 1);
	}
	return NULL;
}
