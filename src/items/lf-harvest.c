/*
 * lf-harvest.c - harvestable crops (DET Harvestable Crops)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * pack-behaviours.  Re-derived from DET Harvestable Crops' data (the
 * DETHarvestableCrop fields of its billboard prefabs, its mod settings
 * GrowDays, AlwaysSuccesful and NeedReputation) and the published
 * description of TheLacus's Harvestable Crops; the mods' compiled code
 * carries no licence librefall could confirm and is never read or run
 * (docs/licenses.org).  crops-parity: the messages are the pack's own
 * (its text database: SuccessOnce, SuccessAmount, Failure,
 * LowReputation, TheftDetected), librefall's words when a bundle has
 * none; the roll takes Luck with the Medical skill; a farm's crop the
 * region forbids is refused, or stolen in steal mode at the risk of a
 * theft; the classic crops turn to a small snowy plant in winter; Info
 * mode names a crop's ingredient.  An RMB crop-field quad is scenery
 * (lf_scene_flat_is_scenery()): the same archive and record as a crop,
 * and not harvested.  See docs/items/harvesting.org.
 *
 * A picked crop is hidden until it grows back: neither the pack nor
 * ARENA2's TEXTURE.301 has a picked picture of any crop (TEXTURE.301's
 * 24 records are growing plants, DET's 10035 records frame 0 only).
 */

#include "librefall.h"
#include "mod/lf-dfmod-private.h"
#include "save/lf-save-migrations-private.h"
#include "items/lf-items-private.h"
#include "world/lf-scene-private.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define HARVEST_DATA_KEY "lf-harvest"
#define HARVEST_OWNER    "harvest"
#define SECONDS_A_DAY    (86400u)
#define DRESSED_KEY      "lf-harvest-dressed"

/*
 * crops-parity: the pack's messages (its text database's keys) and
 * librefall's words for a bundle without them.  {0} is the ingredient's
 * name, {1} the amount.
 */
typedef enum {
	TEXT_SUCCESS_ONCE,
	TEXT_SUCCESS_AMOUNT,
	TEXT_FAILURE,
	TEXT_LOW_REPUTATION,
	TEXT_THEFT_DETECTED,
	TEXT_COUNT
} HarvestText;

static const struct {
	const gchar *key;
	const gchar *fallback;
} harvest_texts[TEXT_COUNT] = {
	{ "SuccessOnce", "You pick {0}." },
	{ "SuccessAmount", "You pick {0} ({1})." },
	{ "Failure", "You find nothing of value." },
	{ "LowReputation", "The farmer does not want you here." },
	{ "TheftDetected", "The farmer saw you take the crops!" }
};

G_DEFINE_ENUM_TYPE(LfHarvestOutcome, lf_harvest_outcome,
	G_DEFINE_ENUM_VALUE(LF_HARVEST_OUTCOME_NOT_A_CROP, "not-a-crop"),
	G_DEFINE_ENUM_VALUE(LF_HARVEST_OUTCOME_HARVESTED, "harvested"),
	G_DEFINE_ENUM_VALUE(LF_HARVEST_OUTCOME_NOTHING, "nothing"),
	G_DEFINE_ENUM_VALUE(LF_HARVEST_OUTCOME_OUT_OF_SEASON, "out-of-season"),
	G_DEFINE_ENUM_VALUE(LF_HARVEST_OUTCOME_GROWING, "growing"),
	G_DEFINE_ENUM_VALUE(LF_HARVEST_OUTCOME_FORBIDDEN, "forbidden"),
	G_DEFINE_ENUM_VALUE(LF_HARVEST_OUTCOME_CAUGHT, "caught"),
	G_DEFINE_ENUM_VALUE(LF_HARVEST_OUTCOME_DESCRIBED, "described"))

struct _LfHarvest {
	GObject      parent_instance;
	LfSession   *session;       /* weak */
	LfHookBus   *hooks;
	gchar       *owner;
	/* the crop kinds, read from the mounted bundles at the first use */
	gboolean     loaded;
	GArray      *crops;         /* LfDfmodCrop */
	GHashTable  *by_flat;       /* (archive << 16 | record) -> index + 1 */
	gint         grow_days;
	guint        n_items;       /* pack-close: the packs' items registered */
	gboolean     always;        /* AlwaysSuccesful */
	gboolean     reputation;    /* NeedReputation */
	LfDfmod     *settings_pack; /* dfmod-settings: the bundle the three come from, owned */
	gulong       settings_id;   /* ... its setting-changed handler */
	gchar       *texts[TEXT_COUNT]; /* crops-parity: the pack's messages, NULL: librefall's */
	guint        dress_serial;  /* crops-parity: bumped when the crops are read again */
	guint        dressed_serial; /* the serial the active space's scenes were dressed for */
	/* the crops picked: space -> (flat key -> guint64 game second it grows back) */
	GHashTable  *picked;
	guint        n_picked;
	guint64      next_growth;   /* the earliest growth second, G_MAXUINT64 for none */
	/* the overworld whose pixels stream in, and the scene of the space */
	LfOverworld *overworld;     /* weak */
	gulong       pixel_id;
	LfScene     *space_scene;   /* the non-exterior scene last hidden in (compared only) */
};

G_DEFINE_FINAL_TYPE(LfHarvest, lf_harvest, G_TYPE_OBJECT)

/* ------------------------------------------------------------------ */
/* the crops                                                          */
/* ------------------------------------------------------------------ */

static void
crop_clear(gpointer data)
{
	lf_dfmod_crop_clear((LfDfmodCrop *)data);
}

static guint
flat_code(
	guint archive,
	guint record
){
	return (archive << 16) | (record & 0xffffu);
}

static gint ingredient_index(LfItemTemplateTable *templates, LfItemGroup group, const gchar *name);

/*
 * register_mod_items:
 * pack-close: every ItemTemplates entry of the mounted bundles that is an
 * ingredient becomes a custom template of the session's item templates
 * (lf_item_template_table_add_mod_item()), its base the Daggerfall
 * ingredient a crop naming it as its CustomIngredient gives (that crop's
 * IngredientGroup's), else the first PlantIngredients1 template (Twigs).
 * The pack's own numbers and pictures; an entry that cannot be
 * registered (an index taken, no base) is logged and left out.
 */
static void
register_mod_items(
	LfHarvest *self,
	GPtrArray *sources
){
	LfItemTemplateTable *templates;
	guint i;

	templates = self->session != NULL ? lf_session_get_item_templates(self->session) : NULL;
	if (templates == NULL || sources == NULL)
		return;
	for (i = 0; i < sources->len; i++) {
		g_autoptr(GArray) items = NULL;
		GObject *source;
		guint k;

		source = (GObject *)g_ptr_array_index(sources, i);
		if (!LF_IS_DFMOD(source))
			continue;
		items = g_array_new(FALSE, TRUE, sizeof(LfDfmodItemTemplate));
		g_array_set_clear_func(items, (GDestroyNotify)lf_dfmod_item_template_clear);
		(void)lf_dfmod_read_item_templates(LF_DFMOD(source), items);
		for (k = 0; k < items->len; k++) {
			const LfDfmodItemTemplate *t = &g_array_index(items, LfDfmodItemTemplate, k);
			g_autoptr(GError) error = NULL;
			g_autofree gchar *id = NULL;
			LfItemTemplate numbers;
			gint base;
			guint c;

			if (!t->ingredient) {
				g_debug("harvest: %s: item %d (%s) is no ingredient; not registered",
				        lf_dfmod_get_name(LF_DFMOD(source)), t->index, t->name);
				continue;
			}
			/* the base: the ingredient of the crop naming it */
			base = -1;
			for (c = 0; c < self->crops->len && base < 0; c++) {
				const LfDfmodCrop *crop = &g_array_index(self->crops, LfDfmodCrop, c);
				gint gi;

				if (crop->custom != t->index)
					continue;
				gi = ingredient_index(templates, (LfItemGroup)crop->group,
				                      crop->ingredient[crop->group == LF_ITEM_GROUP_PLANT_INGREDIENTS1 ? 0 : 1]);
				if (gi >= 0)
					base = lf_item_template_table_lookup(templates, (LfItemGroup)crop->group, gi);
			}
			if (base < 0)
				base = lf_item_template_table_lookup(templates, LF_ITEM_GROUP_PLANT_INGREDIENTS1, 0);
			memset(&numbers, 0, sizeof(numbers));
			numbers.index = t->index;
			numbers.name = t->name;
			numbers.base_weight = t->weight;
			numbers.base_price = t->price;
			numbers.hit_points = t->hit_points;
			numbers.enchantment_points = t->enchantment;
			numbers.rarity = (guint8)t->rarity;
			numbers.is_ingredient = TRUE;
			numbers.world_texture_archive = t->world_archive;
			numbers.world_texture_record = t->world_record;
			numbers.player_texture_archive = t->player_archive;
			numbers.player_texture_record = t->player_record;
			id = g_strdup_printf("%s:%d", lf_dfmod_get_name(LF_DFMOD(source)), t->index);
			if (!lf_item_template_table_add_mod_item(templates, id, base, &numbers, &error))
				g_message("harvest: %s", error->message);
			else
				self->n_items++;
		}
	}
	if (self->n_items > 0)
		g_debug("harvest: %u item(s) of the packs registered", self->n_items);
}

/*
 * read_settings:
 * dfmod-settings: the pack's GrowDays, AlwaysSuccesful and
 * NeedReputation, the player's values first (lf_dfmod_get_setting_*()),
 * else the bundle's defaults; librefall's own defaults without a pack.
 */
static void
read_settings(LfHarvest *self)
{
	LfDfmod *pack;

	pack = self->settings_pack;
	self->grow_days = pack == NULL ? LF_HARVEST_GROW_DAYS
	                  : (gint)CLAMP(lf_dfmod_get_setting_int(pack, "Options", "GrowDays", LF_HARVEST_GROW_DAYS),
	                                1, 365);
	self->always = pack != NULL && lf_dfmod_get_setting_boolean(pack, "Options", "AlwaysSuccesful", FALSE);
	self->reputation = pack == NULL || lf_dfmod_get_setting_boolean(pack, "Options", "NeedReputation", TRUE);
}

/* dfmod-settings: the player changed one of them; it applies at once */
static void
on_pack_setting_changed(
	LfDfmod     *pack,
	const gchar *section,
	const gchar *key,
	gpointer     user_data
){
	LfHarvest *self;

	(void)pack;
	(void)section;
	self = LF_HARVEST(user_data);
	read_settings(self);
	g_debug("harvest: %s changed: grow back in %d day(s)%s%s", key, self->grow_days,
	        self->always ? ", always successful" : "", self->reputation ? ", farm crops need reputation" : "");
}

/* the bundle the settings come from (NULL: none) */
static void
set_settings_pack(
	LfHarvest *self,
	LfDfmod   *pack
){
	if (self->settings_pack == pack)
		return;
	if (self->settings_pack != NULL) {
		g_clear_signal_handler(&self->settings_id, self->settings_pack);
		g_clear_object(&self->settings_pack);
	}
	if (pack != NULL) {
		self->settings_pack = (LfDfmod *)g_object_ref(pack);
		self->settings_id = g_signal_connect(pack, "setting-changed", G_CALLBACK(on_pack_setting_changed), self);
	}
}

/* reads the crop kinds of every mounted bundle, the one that wins first */
static void
ensure_crops(LfHarvest *self)
{
	g_autoptr(GPtrArray) sources = NULL;
	LfAssets *assets;
	gboolean settings_read;
	guint i;

	if (self->loaded)
		return;
	self->loaded = TRUE;
	g_array_set_size(self->crops, 0);
	g_hash_table_remove_all(self->by_flat);
	set_settings_pack(self, NULL);
	read_settings(self);
	self->n_items = 0;
	self->dress_serial++;
	for (i = 0; i < TEXT_COUNT; i++)
		g_clear_pointer(&self->texts[i], g_free);
	assets = self->session != NULL ? lf_session_get_assets(self->session) : NULL;
	if (assets == NULL)
		return;
	sources = lf_vfs_get_sources(lf_assets_get_vfs(assets));
	settings_read = FALSE;
	for (i = 0; sources != NULL && i < sources->len; i++) {
		GObject *source;
		guint before;
		guint k;

		source = (GObject *)g_ptr_array_index(sources, i);
		if (!LF_IS_DFMOD(source))
			continue;
		before = self->crops->len;
		(void)lf_dfmod_read_crops(LF_DFMOD(source), self->crops);
		/* the first bundle naming a crop wins it */
		for (k = before; k < self->crops->len; k++) {
			LfDfmodCrop *crop;
			guint code;

			crop = &g_array_index(self->crops, LfDfmodCrop, k);
			code = flat_code((guint)crop->archive, (guint)crop->record);
			if (!g_hash_table_contains(self->by_flat, GUINT_TO_POINTER(code)))
				g_hash_table_insert(self->by_flat, GUINT_TO_POINTER(code), GUINT_TO_POINTER(k + 1));
		}
		/* the settings of the first bundle with crops */
		if (self->crops->len > before && !settings_read) {
			settings_read = TRUE;
			/* dfmod-settings: the player's values, live */
			set_settings_pack(self, LF_DFMOD(source));
			read_settings(self);
			/* crops-parity: the pack's own messages */
			for (k = 0; k < TEXT_COUNT; k++)
				self->texts[k] = lf_dfmod_read_text(LF_DFMOD(source), harvest_texts[k].key);
		}
	}
	/* pack-close: the bundles' own items (DET Harvestable Crops' custom
	 * ingredients), registered while their pack is installed */
	register_mod_items(self, sources);
	if (self->crops->len > 0)
		g_debug("harvest: %u crop kind(s), grow back in %d day(s)%s%s", g_hash_table_size(self->by_flat),
		        self->grow_days, self->always ? ", always successful" : "",
		        self->reputation ? ", farm crops need reputation" : "");
}

static const LfDfmodCrop *
crop_of(
	LfHarvest *self,
	guint      archive,
	guint      record
){
	gpointer at;

	ensure_crops(self);
	at = g_hash_table_lookup(self->by_flat, GUINT_TO_POINTER(flat_code(archive, record)));
	if (at == NULL)
		return NULL;
	return &g_array_index(self->crops, LfDfmodCrop, GPOINTER_TO_UINT(at) - 1);
}

/* ------------------------------------------------------------------ */
/* keys and scenes                                                    */
/* ------------------------------------------------------------------ */

gchar *
lf_harvest_flat_key(
	LfScene     *scene,
	const gchar *space,
	guint        flat
){
	guint archive;
	guint record;
	gfloat at[3];

	g_return_val_if_fail(LF_IS_SCENE(scene), NULL);
	g_return_val_if_fail(space != NULL, NULL);

	if (!lf_scene_get_flat(scene, flat, &archive, &record, at))
		return NULL;
	/* the scene position (the pixel's or the space's own frame, the same
	 * every game) to the centimetre */
	return g_strdup_printf("%s|%u.%u@%ld,%ld,%ld", space, archive, record, lrintf(at[0] * 100.0f),
	                       lrintf(at[1] * 100.0f), lrintf(at[2] * 100.0f));
}

/* the scenes of the active space with their engine origins and keys */
typedef struct {
	LfScene *scene;
	gfloat   origin[3];
	gchar   *key;
} SceneRef;

static void
scene_ref_clear(gpointer data)
{
	g_free(((SceneRef *)data)->key);
}

static GArray *
active_scenes(LfHarvest *self)
{
	GArray *out;
	LfWorld *world;

	out = g_array_new(FALSE, TRUE, sizeof(SceneRef));
	g_array_set_clear_func(out, scene_ref_clear);
	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	if (world == NULL)
		return out;
	if (lf_world_get_space(world) == LF_SPACE_EXTERIOR && lf_world_get_overworld(world) != NULL) {
		g_autoptr(GArray) pixels = NULL;
		LfOverworld *overworld;
		guint p;

		overworld = lf_world_get_overworld(world);
		pixels = lf_overworld_list_pixels(overworld);
		for (p = 0; pixels != NULL && p < pixels->len; p++) {
			const LfMapPixel *pixel = &g_array_index(pixels, LfMapPixel, p);
			SceneRef ref;

			ref.scene = lf_overworld_get_pixel_scene(overworld, pixel->x, pixel->y);
			if (ref.scene == NULL ||
			    !lf_overworld_get_pixel_scene_origin(overworld, pixel->x, pixel->y, ref.origin))
				continue;
			ref.key = g_strdup_printf("exterior:%d,%d", pixel->x, pixel->y);
			g_array_append_val(out, ref);
		}
	} else if (lf_world_get_scene(world) != NULL) {
		SceneRef ref;

		ref.scene = lf_world_get_scene(world);
		memset(ref.origin, 0, sizeof(ref.origin));
		ref.key = lf_world_get_space_key(world);
		if (ref.key == NULL)
			ref.key = g_strdup("space");
		g_array_append_val(out, ref);
	}
	return out;
}

/* the game second now (0 without a clock) */
static guint64
now_seconds(LfHarvest *self)
{
	LfWorldTime *clock;

	clock = self->session != NULL ? lf_session_get_world_time(self->session) : NULL;
	return clock != NULL ? lf_world_time_to_seconds(clock) : 0;
}

static LfWorldSeason
season_now(LfHarvest *self)
{
	LfWorldTime *clock;

	clock = self->session != NULL ? lf_session_get_world_time(self->session) : NULL;
	return clock != NULL ? lf_world_time_get_season(clock) : LF_WORLD_SEASON_SUMMER;
}

/* when the crop of @key grows back, 0 when it is not picked */
static guint64
picked_until(
	LfHarvest   *self,
	const gchar *space,
	const gchar *key
){
	GHashTable *in_space;
	gpointer value;

	in_space = (GHashTable *)g_hash_table_lookup(self->picked, space);
	if (in_space == NULL || !g_hash_table_lookup_extended(in_space, key, NULL, &value))
		return 0;
	return *(guint64 *)value;
}

static void
remember_picked(
	LfHarvest   *self,
	const gchar *space,
	const gchar *key,
	guint64      until
){
	GHashTable *in_space;
	guint64 *stored;

	in_space = (GHashTable *)g_hash_table_lookup(self->picked, space);
	if (in_space == NULL) {
		in_space = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
		g_hash_table_insert(self->picked, g_strdup(space), in_space);
	}
	if (!g_hash_table_contains(in_space, key))
		self->n_picked++;
	stored = g_new(guint64, 1);
	*stored = until;
	g_hash_table_replace(in_space, g_strdup(key), stored);
	self->next_growth = MIN(self->next_growth, until);
}

/*
 * hide_picked:
 * Hides the picked crops of @scene (@space); shows those whose time came.
 * Only crop flats are keyed, and only in a space with crops picked.
 */
static void
hide_picked(
	LfHarvest   *self,
	LfScene     *scene,
	const gchar *space
){
	GHashTable *in_space;
	guint64 now;
	guint i;

	in_space = (GHashTable *)g_hash_table_lookup(self->picked, space);
	if (in_space == NULL || g_hash_table_size(in_space) == 0)
		return;
	now = now_seconds(self);
	for (i = 0; i < lf_scene_get_flat_count(scene); i++) {
		g_autofree gchar *key = NULL;
		guint archive;
		guint record;
		gpointer value;

		if (!lf_scene_get_flat(scene, i, &archive, &record, NULL) ||
		    lf_scene_flat_is_scenery(scene, i) || crop_of(self, archive, record) == NULL)
			continue;
		key = lf_harvest_flat_key(scene, space, i);
		if (key == NULL || !g_hash_table_lookup_extended(in_space, key, NULL, &value))
			continue;
		lf_scene_set_flat_visible(scene, i, *(guint64 *)value <= now);
	}
}

/* ------------------------------------------------------------------ */
/* the harvest                                                        */
/* ------------------------------------------------------------------ */

gboolean
lf_harvest_is_crop(
	LfHarvest *self,
	guint      archive,
	guint      record
){
	g_return_val_if_fail(LF_IS_HARVEST(self), FALSE);
	return crop_of(self, archive, record) != NULL;
}

guint
lf_harvest_get_crop_seasons(
	LfHarvest *self,
	guint      archive,
	guint      record
){
	const LfDfmodCrop *crop;

	g_return_val_if_fail(LF_IS_HARVEST(self), 0);
	crop = crop_of(self, archive, record);
	return crop != NULL ? crop->seasons : 0;
}

guint
lf_harvest_get_crop_count(LfHarvest *self)
{
	g_return_val_if_fail(LF_IS_HARVEST(self), 0);
	ensure_crops(self);
	return g_hash_table_size(self->by_flat);
}

guint
lf_harvest_get_item_count(LfHarvest *self)
{
	g_return_val_if_fail(LF_IS_HARVEST(self), 0);
	ensure_crops(self);
	return self->n_items;
}

void
lf_harvest_reload_crops(LfHarvest *self)
{
	g_return_if_fail(LF_IS_HARVEST(self));
	self->loaded = FALSE;
}

gint
lf_harvest_get_grow_days(LfHarvest *self)
{
	g_return_val_if_fail(LF_IS_HARVEST(self), LF_HARVEST_GROW_DAYS);
	ensure_crops(self);
	return self->grow_days;
}

guint
lf_harvest_get_picked_count(LfHarvest *self)
{
	g_return_val_if_fail(LF_IS_HARVEST(self), 0);
	return self->n_picked;
}

guint
lf_harvest_count_crops(
	LfHarvest *self,
	LfScene   *scene
){
	guint n;
	guint i;

	g_return_val_if_fail(LF_IS_HARVEST(self), 0);
	g_return_val_if_fail(LF_IS_SCENE(scene), 0);

	n = 0;
	for (i = 0; i < lf_scene_get_flat_count(scene); i++) {
		guint archive;
		guint record;

		if (lf_scene_get_flat(scene, i, &archive, &record, NULL) &&
		    !lf_scene_flat_is_scenery(scene, i) && crop_of(self, archive, record) != NULL)
			n++;
	}
	return n;
}

/*
 * ingredient_index:
 * The group index of the ingredient Daggerfall Unity's enum names
 * @name ("Green_berries") in @group: the template of that group whose
 * name matches with the underscores as spaces, any case; -1 for none.
 */
static gint
ingredient_index(
	LfItemTemplateTable *templates,
	LfItemGroup          group,
	const gchar         *name
){
	g_autofree gchar *wanted = NULL;
	guint n;
	guint i;

	if (name == NULL)
		return -1;
	wanted = g_strdelimit(g_strdup(name), "_", ' ');
	n = lf_item_template_table_get_group_count(templates, group);
	for (i = 0; i < n; i++) {
		const LfItemTemplate *t;
		gint index;

		index = lf_item_template_table_lookup(templates, group, (gint)i);
		t = index >= 0 ? lf_item_template_table_get_template(templates, index) : NULL;
		if (t != NULL && t->name != NULL && g_ascii_strcasecmp(t->name, wanted) == 0)
			return (gint)i;
	}
	return -1;
}

static void
message(
	LfHarvest   *self,
	const gchar *text
){
	if (self->session != NULL)
		lf_session_post_message(self->session, text);
	g_debug("harvest: %s", text);
}

/*
 * text_format:
 * crops-parity: the pack's message @which (its text database's, else
 * librefall's words) with {0} the ingredient's @name and {1} the
 * @amount; any other placeholder is left as written.
 */
static gchar *
text_format(
	LfHarvest   *self,
	HarvestText  which,
	const gchar *name,
	gint         amount
){
	const gchar *source;
	GString *out;
	const gchar *p;

	source = self->texts[which] != NULL ? self->texts[which] : harvest_texts[which].fallback;
	out = g_string_new(NULL);
	for (p = source; *p != '\0'; p++) {
		if (g_str_has_prefix(p, "{0}")) {
			g_string_append(out, name != NULL ? name : "");
			p += 2;
		} else if (g_str_has_prefix(p, "{1}")) {
			g_string_append_printf(out, "%d", amount);
			p += 2;
		} else {
			g_string_append_c(out, *p);
		}
	}
	return g_string_free(out, FALSE);
}

static void
message_text(
	LfHarvest   *self,
	HarvestText  which,
	const gchar *name,
	gint         amount
){
	g_autofree gchar *text = NULL;

	text = text_format(self, which, name, amount);
	message(self, text);
}

/*
 * crop_region:
 * crops-parity: the region of the location a crop belongs to (a farm's
 * or a town's): the location of the crop's own map pixel in the
 * exterior ("exterior:X,Y"), the world's location inside one; -1 for a
 * crop no location owns (the wilds).
 */
static gint
crop_region(
	LfHarvest   *self,
	const gchar *space
){
	LfWorld *world;
	gint x;
	gint y;

	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	if (world == NULL)
		return -1;
	if (space != NULL && sscanf(space, "exterior:%d,%d", &x, &y) == 2) {
		LfMapsFile *maps;
		guint region;

		maps = lf_world_get_maps(world);
		if (maps == NULL || !lf_maps_file_find_location_at_map_pixel(maps, x, y, &region, NULL, NULL))
			return -1;
		return (gint)region;
	}
	return lf_world_get_location(world) != NULL ? (gint)lf_location_get_region_index(lf_world_get_location(world))
	                                            : -1;
}

/*
 * farm_allows:
 * Whether the crop of @space may be harvested legally: with the pack's
 * NeedReputation a crop a location owns (crop_region()) needs the
 * region's legal reputation at 0 or above; the wilds' crops are anyone's.
 * @out_region (optional) gets the owning region (-1 for none).
 */
static gboolean
farm_allows(
	LfHarvest   *self,
	const gchar *space,
	gint        *out_region
){
	LfCrimeSystem *crime;
	gint region;

	region = crop_region(self, space);
	if (out_region != NULL)
		*out_region = region;
	if (!self->reputation || self->session == NULL || region < 0)
		return TRUE;
	crime = lf_session_get_crime(self->session);
	if (crime == NULL)
		return TRUE;
	return lf_crime_system_get_legal_reputation(crime, region) >= 0;
}

/*
 * ingredient_template:
 * The template index of the ingredient the crop gives: the pack's own
 * (CustomIngredient) when it is registered, else the IngredientGroup's
 * Daggerfall plant ingredient; -1 when neither is found.  @out_group_index
 * gets the group index of the Daggerfall one (-1 for none).
 */
static gint
ingredient_template(
	LfHarvest         *self,
	const LfDfmodCrop *crop,
	gint              *out_group_index
){
	LfItemTemplateTable *templates;
	gint group_index;

	*out_group_index = -1;
	templates = self->session != NULL ? lf_session_get_item_templates(self->session) : NULL;
	if (templates == NULL)
		return -1;
	group_index = ingredient_index(templates, (LfItemGroup)crop->group,
	                               crop->ingredient[crop->group == LF_ITEM_GROUP_PLANT_INGREDIENTS1 ? 0 : 1]);
	*out_group_index = group_index;
	if (crop->custom > 0 && lf_item_template_table_is_custom(templates, crop->custom))
		return crop->custom;
	return group_index >= 0 ? lf_item_template_table_lookup(templates, (LfItemGroup)crop->group, group_index) : -1;
}

/* the name of the ingredient @crop gives, for Info mode */
static gchar *
ingredient_name(
	LfHarvest         *self,
	const LfDfmodCrop *crop
){
	const LfItemTemplate *t;
	gint group_index;
	gint index;

	index = ingredient_template(self, crop, &group_index);
	t = index >= 0 ? lf_item_template_table_get_template(lf_session_get_item_templates(self->session), index)
	               : NULL;
	if (t != NULL && t->name != NULL)
		return g_strdup(t->name);
	/* the pack's name for it, underscores as spaces */
	return g_strdelimit(g_strdup(crop->ingredient[crop->group == LF_ITEM_GROUP_PLANT_INGREDIENTS1 ? 0 : 1]),
	                    "_", ' ');
}

gboolean
lf_harvest_is_winter_plant(
	LfHarvest *self,
	LfScene   *scene,
	guint      flat
){
	guint archive;
	guint record;
	guint shown_archive;
	guint shown_record;

	g_return_val_if_fail(LF_IS_HARVEST(self), FALSE);
	g_return_val_if_fail(LF_IS_SCENE(scene), FALSE);

	if (!lf_scene_get_flat(scene, flat, &archive, &record, NULL) || archive != LF_HARVEST_CLASSIC_ARCHIVE ||
	    !lf_scene_get_flat_look(scene, flat, &shown_archive, &shown_record))
		return FALSE;
	return shown_archive == LF_HARVEST_WINTER_ARCHIVE && shown_record == LF_HARVEST_WINTER_RECORD;
}

gint
lf_harvest_success_chance(
	gint skill,
	gint luck
){
	return CLAMP(50 + skill / 2 + (luck - 50) / 5, 0, 100);
}

gint
lf_harvest_amount(
	gint skill,
	gint luck,
	gint roll
){
	gint amount;

	amount = 1 + CLAMP(skill, 0, 200) / 50;
	if (luck > 50 && roll <= luck - 50)
		amount++;
	else if (luck < 50 && roll <= 50 - luck)
		amount--;
	return MAX(amount, 1);
}

gchar *
lf_harvest_describe_flat(
	LfHarvest   *self,
	LfScene     *scene,
	const gchar *space,
	guint        flat
){
	g_autofree gchar *key = NULL;
	g_autofree gchar *name = NULL;
	const LfDfmodCrop *crop;
	guint archive;
	guint record;
	guint64 now;
	guint64 until;

	g_return_val_if_fail(LF_IS_HARVEST(self), NULL);
	g_return_val_if_fail(LF_IS_SCENE(scene), NULL);
	g_return_val_if_fail(space != NULL, NULL);

	if (!lf_scene_get_flat(scene, flat, &archive, &record, NULL))
		return NULL;
	/* an RMB crop field is a picture, not a crop */
	if (lf_scene_flat_is_scenery(scene, flat))
		return NULL;
	crop = crop_of(self, archive, record);
	if (crop == NULL || self->session == NULL)
		return NULL;
	name = ingredient_name(self, crop);
	if (lf_harvest_is_winter_plant(self, scene, flat))
		return g_strdup_printf("%s: nothing to harvest in winter.", name);
	key = lf_harvest_flat_key(scene, space, flat);
	now = now_seconds(self);
	until = picked_until(self, space, key);
	if (until > now) {
		guint64 days;

		days = (until - now + SECONDS_A_DAY - 1) / SECONDS_A_DAY;
		return g_strdup_printf("%s: picked; grows back in %" G_GUINT64_FORMAT " day%s.", name, days,
		                       days == 1 ? "" : "s");
	}
	if ((crop->seasons & (1u << season_now(self))) == 0)
		return g_strdup_printf("%s: out of season.", name);
	if (!farm_allows(self, space, NULL))
		return g_strdup_printf("%s: ready to harvest, but the farmer does not want you here.", name);
	return g_strdup_printf("%s: ready to harvest.", name);
}

/*
 * caught_stealing:
 * crops-parity: a farm's crop taken in steal mode against the region's
 * will (docs/items/harvesting.org, "Theft"): the Pickpocket skill is
 * tallied and Daggerfall Unity's shoplifting chance rolled (a farm's
 * quality 1, the amount taken as the weight and count); seen, the
 * pack's TheftDetected is shown and a witnessed theft committed in the
 * crop's region.  TRUE when seen.
 */
static gboolean
caught_stealing(
	LfHarvest *self,
	gint       amount
){
	LfCrimeSystem *crime;
	LfRandom *random;
	LfPlayer *player;
	gint chance;

	crime = lf_session_get_crime(self->session);
	random = lf_session_get_random(self->session);
	player = lf_session_get_player(self->session);
	if (crime == NULL || random == NULL || player == NULL)
		return FALSE;
	lf_player_tally_skill(player, LF_SKILL_PICKPOCKET, 1);
	chance = lf_crime_shoplifting_chance(lf_entity_get_skill(LF_ENTITY(player), LF_SKILL_PICKPOCKET), 1,
	                                     MAX(amount, 1));
	if (!lf_random_success_roll(random, chance))
		return FALSE;
	message_text(self, TEXT_THEFT_DETECTED, NULL, amount);
	lf_crime_system_commit(crime, self->session, LF_CRIME_THEFT, TRUE);
	return TRUE;
}

LfHarvestOutcome
lf_harvest_flat(
	LfHarvest   *self,
	LfScene     *scene,
	const gchar *space,
	guint        flat,
	gint        *out_amount
){
	return lf_harvest_flat_full(self, scene, space, flat, LF_ACTIVATION_MODE_GRAB, out_amount);
}

LfHarvestOutcome
lf_harvest_flat_full(
	LfHarvest        *self,
	LfScene          *scene,
	const gchar      *space,
	guint             flat,
	LfActivationMode  mode,
	gint             *out_amount
){
	g_autofree gchar *key = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *name = NULL;
	const LfDfmodCrop *crop;
	LfItemTemplateTable *templates;
	LfPlayer *player;
	LfRandom *random;
	guint archive;
	guint record;
	guint64 now;
	guint64 until;
	gint group_index;
	gint amount;
	gint skill;
	gint luck;
	gboolean success;
	gboolean stealing;

	g_return_val_if_fail(LF_IS_HARVEST(self), LF_HARVEST_OUTCOME_NOT_A_CROP);
	g_return_val_if_fail(LF_IS_SCENE(scene), LF_HARVEST_OUTCOME_NOT_A_CROP);
	g_return_val_if_fail(space != NULL, LF_HARVEST_OUTCOME_NOT_A_CROP);

	if (out_amount != NULL)
		*out_amount = 0;
	if (!lf_scene_get_flat(scene, flat, &archive, &record, NULL) ||
	    lf_scene_flat_is_scenery(scene, flat))
		return LF_HARVEST_OUTCOME_NOT_A_CROP;
	crop = crop_of(self, archive, record);
	if (crop == NULL)
		return LF_HARVEST_OUTCOME_NOT_A_CROP;

	/* --- Info mode: the ingredient's name, nothing taken --- */
	if (mode == LF_ACTIVATION_MODE_INFO) {
		text = lf_harvest_describe_flat(self, scene, space, flat);
		if (text != NULL)
			message(self, text);
		return LF_HARVEST_OUTCOME_DESCRIBED;
	}
	/* --- a classic crop under snow is a winter plant, nothing to pick --- */
	if (lf_harvest_is_winter_plant(self, scene, flat))
		return LF_HARVEST_OUTCOME_NOT_A_CROP;

	key = lf_harvest_flat_key(scene, space, flat);
	now = now_seconds(self);

	/* --- picked and not grown back --- */
	until = picked_until(self, space, key);
	if (until > now) {
		guint64 days;

		days = (until - now + SECONDS_A_DAY - 1) / SECONDS_A_DAY;
		text = g_strdup_printf("This has been picked; it grows back in %" G_GUINT64_FORMAT " day%s.", days,
		                       days == 1 ? "" : "s");
		message(self, text);
		return LF_HARVEST_OUTCOME_GROWING;
	}
	/* --- out of season --- */
	if ((crop->seasons & (1u << season_now(self))) == 0) {
		message(self, "Nothing is ready to pick at this time of year.");
		return LF_HARVEST_OUTCOME_OUT_OF_SEASON;
	}
	/* --- a farm's crop needs the region's goodwill: refused, or stolen
	 * in steal mode (crops-parity) --- */
	stealing = FALSE;
	if (!farm_allows(self, space, NULL)) {
		if (mode != LF_ACTIVATION_MODE_STEAL) {
			message_text(self, TEXT_LOW_REPUTATION, NULL, 0);
			return LF_HARVEST_OUTCOME_FORBIDDEN;
		}
		stealing = TRUE;
	}

	/* --- the roll: the Medical skill (plants and their uses) and Luck
	 * (crops-parity; docs/items/harvesting.org "The roll") --- */
	player = self->session != NULL ? lf_session_get_player(self->session) : NULL;
	random = self->session != NULL ? lf_session_get_random(self->session) : NULL;
	skill = player != NULL ? lf_entity_get_skill(LF_ENTITY(player), LF_SKILL_MEDICAL) : 0;
	luck = player != NULL ? lf_entity_get_attribute(LF_ENTITY(player), LF_ATTRIBUTE_LUCK) : 50;
	success = self->always || random == NULL ||
	          lf_random_success_roll(random, lf_harvest_success_chance(skill, luck));
	amount = lf_harvest_amount(skill, luck, random != NULL ? lf_random_range_inclusive(random, 1, 100) : 100);

	/* picked either way: hidden until it grows back */
	remember_picked(self, space, key, now + (guint64)self->grow_days * SECONDS_A_DAY);
	lf_scene_set_flat_visible(scene, flat, FALSE);

	if (!success) {
		message_text(self, TEXT_FAILURE, NULL, 0);
		if (stealing && caught_stealing(self, 1))
			return LF_HARVEST_OUTCOME_CAUGHT;
		return LF_HARVEST_OUTCOME_NOTHING;
	}

	/* --- the ingredient: the pack's own (CustomIngredient) when it is
	 * registered, else the IngredientGroup's Daggerfall plant ingredient
	 * (docs/items/harvesting.org) --- */
	templates = self->session != NULL ? lf_session_get_item_templates(self->session) : NULL;
	(void)ingredient_template(self, crop, &group_index);
	if (player == NULL || templates == NULL || group_index < 0) {
		g_message("harvest: %u.%u: no %s ingredient \"%s\" among the item templates; nothing given",
		          archive, record, crop->group == LF_ITEM_GROUP_PLANT_INGREDIENTS1 ? "PlantIngredients1" :
		          "PlantIngredients2", crop->ingredient[crop->group == LF_ITEM_GROUP_PLANT_INGREDIENTS1 ? 0 : 1]);
		message_text(self, TEXT_FAILURE, NULL, 0);
		return LF_HARVEST_OUTCOME_NOTHING;
	}
	{
		g_autoptr(LfItem) item = NULL;
		g_autoptr(GError) error = NULL;

		/* pack-close: the pack's own ingredient when it names one and it is
		 * registered (lf_item_template_table_add_mod_item()) */
		if (crop->custom > 0 && lf_item_template_table_is_custom(templates, crop->custom))
			item = lf_item_new_custom(templates, crop->custom, 0, FALSE, &error);
		else
			item = lf_item_new(templates, (LfItemGroup)crop->group, group_index, &error);
		if (item == NULL) {
			g_message("harvest: %u.%u: %s", archive, record, error->message);
			message_text(self, TEXT_FAILURE, NULL, 0);
			return LF_HARVEST_OUTCOME_NOTHING;
		}
		lf_item_set_stack_count(item, amount);
		name = lf_item_get_name(item);
		lf_item_collection_add(lf_entity_get_items(LF_ENTITY(player)), item);
	}
	message_text(self, amount > 1 ? TEXT_SUCCESS_AMOUNT : TEXT_SUCCESS_ONCE, name, amount);
	if (out_amount != NULL)
		*out_amount = amount;
	/* crops-parity: taken against the region's will: seen, a theft */
	if (stealing && caught_stealing(self, amount))
		return LF_HARVEST_OUTCOME_CAUGHT;
	return LF_HARVEST_OUTCOME_HARVESTED;
}

/*
 * ray_crop:
 * Where along the ray (@eye, @dir) it passes through the upright
 * billboard standing at @base (width @w, height @h): the ray's closest
 * approach to the flat's vertical axis, within half its width (at least
 * 0.3 m) and between its foot and its top.  -1 for a miss.
 */
static gfloat
ray_crop(
	const gfloat *eye,
	const gfloat *dir,
	const gfloat *base,
	gfloat        w,
	gfloat        h
){
	gfloat dx;
	gfloat dz;
	gfloat len2;
	gfloat t;
	gfloat px;
	gfloat pz;
	gfloat y;
	gfloat radius;

	dx = base[0] - eye[0];
	dz = base[2] - eye[2];
	len2 = dir[0] * dir[0] + dir[2] * dir[2];
	if (len2 < 1e-6f) {
		/* looking straight down or up: the axis under the eye */
		t = 0.0f;
	} else {
		t = (dx * dir[0] + dz * dir[2]) / len2;
	}
	if (t < 0.0f)
		return -1.0f;
	px = eye[0] + dir[0] * t - base[0];
	pz = eye[2] + dir[2] * t - base[2];
	y = eye[1] + dir[1] * t;
	radius = MAX(0.5f * w, 0.3f);
	if (px * px + pz * pz > radius * radius || y < base[1] - 0.2f || y > base[1] + h + 0.2f)
		return -1.0f;
	return t * sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
}

gboolean
lf_harvest_activate(
	LfHarvest        *self,
	const gfloat     *eye,
	const gfloat     *direction,
	LfHarvestOutcome *out_outcome
){
	return lf_harvest_activate_full(self, eye, direction, LF_ACTIVATION_MODE_GRAB, out_outcome);
}

gboolean
lf_harvest_activate_full(
	LfHarvest        *self,
	const gfloat     *eye,
	const gfloat     *direction,
	LfActivationMode  mode,
	LfHarvestOutcome *out_outcome
){
	g_autoptr(GArray) scenes = NULL;
	LfScene *best_scene;
	const gchar *best_space;
	gfloat best;
	gfloat reach;
	guint best_flat;
	LfWorld *world;
	LfAssets *assets;
	gboolean info;
	guint s;

	g_return_val_if_fail(LF_IS_HARVEST(self), FALSE);
	g_return_val_if_fail(eye != NULL && direction != NULL, FALSE);

	if (out_outcome != NULL)
		*out_outcome = LF_HARVEST_OUTCOME_NOT_A_CROP;
	ensure_crops(self);
	if (g_hash_table_size(self->by_flat) == 0 || self->session == NULL)
		return FALSE;
	/* Info mode looks as far as the activation ray; picking stays at
	 * arm's length (classic's reach) */
	info = mode == LF_ACTIVATION_MODE_INFO;
	reach = info ? LF_ACTIVATION_RAY_DISTANCE : LF_HARVEST_REACH;
	assets = lf_session_get_assets(self->session);
	scenes = active_scenes(self);
	best = reach;
	best_scene = NULL;
	best_space = NULL;
	best_flat = 0;
	for (s = 0; s < scenes->len; s++) {
		const SceneRef *ref = &g_array_index(scenes, SceneRef, s);
		guint i;

		for (i = 0; i < lf_scene_get_flat_count(ref->scene); i++) {
			guint archive;
			guint record;
			guint shown_archive;
			guint shown_record;
			gfloat at[3];
			gfloat w;
			gfloat h;
			gfloat d;
			guint k;

			if (!lf_scene_get_flat(ref->scene, i, &archive, &record, at) ||
			    lf_scene_flat_is_scenery(ref->scene, i) ||
			    crop_of(self, archive, record) == NULL)
				continue;
			for (k = 0; k < 3; k++)
				at[k] += ref->origin[k];
			/* cheap reject: out of reach of the eye */
			if ((at[0] - eye[0]) * (at[0] - eye[0]) + (at[2] - eye[2]) * (at[2] - eye[2]) >
			    (reach + 2.0f) * (reach + 2.0f))
				continue;
			/* a classic crop under snow is scenery but to Info mode */
			if (!info && lf_harvest_is_winter_plant(self, ref->scene, i))
				continue;
			/* the size drawn (a seasonal look may differ from the flat's own) */
			if (!lf_scene_get_flat_look(ref->scene, i, &shown_archive, &shown_record)) {
				shown_archive = archive;
				shown_record = record;
			}
			w = 1.0f;
			h = 1.0f;
			if (assets != NULL)
				(void)lf_assets_get_billboard_size(assets, shown_archive, shown_record, &w, &h, NULL);
			d = ray_crop(eye, direction, at, w, h);
			if (d < 0.0f || d >= best)
				continue;
			best = d;
			best_scene = ref->scene;
			best_space = ref->key;
			best_flat = i;
		}
	}
	if (best_scene == NULL)
		return FALSE;

	/* a wall between the eye and the crop keeps it out of reach */
	world = lf_session_get_world(self->session);
	if (world != NULL && lf_world_get_collision(world) != NULL) {
		LfCollisionHit hit;

		if (lf_collision_world_raycast(lf_world_get_collision(world), eye, direction, best, &hit) &&
		    !hit.terrain && hit.distance < best - 0.5f)
			return FALSE;
	}
	{
		LfHarvestOutcome outcome;

		/* a hidden (picked) flat still answers: it says when it grows back */
		outcome = lf_harvest_flat_full(self, best_scene, best_space, best_flat, mode, NULL);
		if (out_outcome != NULL)
			*out_outcome = outcome;
	}
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* crops-parity: the classic crops in winter                          */
/* ------------------------------------------------------------------ */

/*
 * space_snows:
 * Whether the map pixel of @space ("exterior:X,Y") has winters with
 * snow: its CLIMATE.PAK climate is not one of Daggerfall Unity's
 * snow-free ones (deserts, rainforest, subtropical); a pixel whose
 * climate is unknown counts as snowy.  Interiors and dungeons never.
 */
static gboolean
space_snows(
	LfHarvest   *self,
	const gchar *space
){
	LfWorld *world;
	LfMapsFile *maps;
	gint x;
	gint y;
	gint climate;

	if (space == NULL || sscanf(space, "exterior:%d,%d", &x, &y) != 2)
		return FALSE;
	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	maps = world != NULL ? lf_world_get_maps(world) : NULL;
	climate = maps != NULL ? lf_maps_file_get_climate_index(maps, x, y) : -1;
	return climate < 0 || !lf_weather_is_snow_free_climate(climate);
}

/*
 * dress_scene:
 * Gives the classic crops (TEXTURE.301) of @scene their winter look, the
 * small snowy plant (lf_scene_set_flat_seasonal_look(): the scene draws
 * it while its season is winter, at once when the calendar turns), in a
 * pixel whose climate snows; nothing elsewhere.  Once per scene and
 * reading of the crops (the scene remembers the serial).
 */
static void
dress_scene(
	LfHarvest   *self,
	LfScene     *scene,
	const gchar *space
){
	gboolean snows;
	guint n;
	guint i;

	ensure_crops(self);
	if (GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(scene), DRESSED_KEY)) == self->dress_serial)
		return;
	g_object_set_data(G_OBJECT(scene), DRESSED_KEY, GUINT_TO_POINTER(self->dress_serial));
	if (g_hash_table_size(self->by_flat) == 0)
		return;
	snows = space_snows(self, space);
	n = 0;
	for (i = 0; i < lf_scene_get_flat_count(scene); i++) {
		guint archive;
		guint record;

		/* scenery quads keep the winter picture the field laid (511/22) */
		if (!lf_scene_get_flat(scene, i, &archive, &record, NULL) ||
		    lf_scene_flat_is_scenery(scene, i) || archive != LF_HARVEST_CLASSIC_ARCHIVE ||
		    crop_of(self, archive, record) == NULL)
			continue;
		if (snows) {
			lf_scene_set_flat_seasonal_look(scene, i, LF_WORLD_SEASON_WINTER, LF_HARVEST_WINTER_ARCHIVE,
			                                LF_HARVEST_WINTER_RECORD);
			n++;
		} else {
			lf_scene_clear_flat_seasonal_look(scene, i);
		}
	}
	if (n > 0)
		g_debug("harvest: %s: %u classic crop(s) turn to snowy plants in winter", space, n);
}

/* every scene of the active space dressed */
static void
dress_everywhere(LfHarvest *self)
{
	g_autoptr(GArray) scenes = NULL;
	guint s;

	scenes = active_scenes(self);
	for (s = 0; s < scenes->len; s++) {
		const SceneRef *ref = &g_array_index(scenes, SceneRef, s);

		dress_scene(self, ref->scene, ref->key);
	}
}

/* ------------------------------------------------------------------ */
/* growth and streaming                                               */
/* ------------------------------------------------------------------ */

static void
on_pixel_loaded(
	LfOverworld *overworld,
	gint         x,
	gint         y,
	gpointer     user_data
){
	LfHarvest *self;
	g_autofree gchar *space = NULL;
	LfScene *scene;

	self = LF_HARVEST(user_data);
	scene = lf_overworld_get_pixel_scene(overworld, x, y);
	if (scene == NULL)
		return;
	space = g_strdup_printf("exterior:%d,%d", x, y);
	/* crops-parity: the classic crops' winter look, before anything is drawn */
	dress_scene(self, scene, space);
	if (self->n_picked > 0)
		hide_picked(self, scene, space);
}

/* follows the world's overworld (made and dropped as the space changes);
 * TRUE when it changed */
static gboolean
track_overworld(LfHarvest *self)
{
	LfWorld *world;
	LfOverworld *overworld;

	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	overworld = world != NULL ? lf_world_get_overworld(world) : NULL;
	if (overworld == self->overworld)
		return FALSE;
	if (self->overworld != NULL) {
		g_signal_handler_disconnect(self->overworld, self->pixel_id);
		g_object_remove_weak_pointer(G_OBJECT(self->overworld), (gpointer *)&self->overworld);
	}
	self->overworld = overworld;
	self->pixel_id = 0;
	if (overworld != NULL) {
		g_object_add_weak_pointer(G_OBJECT(overworld), (gpointer *)&self->overworld);
		self->pixel_id = g_signal_connect(overworld, "pixel-loaded", G_CALLBACK(on_pixel_loaded), self);
	}
	return TRUE;
}

/* hides the picked crops in every scene of the active space */
static void
hide_everywhere(LfHarvest *self)
{
	g_autoptr(GArray) scenes = NULL;
	guint s;

	scenes = active_scenes(self);
	for (s = 0; s < scenes->len; s++) {
		const SceneRef *ref = &g_array_index(scenes, SceneRef, s);

		hide_picked(self, ref->scene, ref->key);
	}
}

void
lf_harvest_update(LfHarvest *self)
{
	GHashTableIter spaces;
	gpointer space_key;
	gpointer value;
	guint64 now;
	LfWorld *world;
	LfScene *scene;
	gboolean grew;

	g_return_if_fail(LF_IS_HARVEST(self));

	/* crops-parity: the scenes standing when the overworld (or the
	 * crops read) changed get the classic crops' winter look; the pixels
	 * streaming in get it as they load (on_pixel_loaded()) */
	ensure_crops(self);
	if (track_overworld(self) || self->dressed_serial != self->dress_serial) {
		self->dressed_serial = self->dress_serial;
		dress_everywhere(self);
	}
	if (self->n_picked == 0)
		return;

	/* --- a dungeon or interior scene entered: its picked crops --- */
	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	scene = world != NULL && lf_world_get_space(world) != LF_SPACE_EXTERIOR ? lf_world_get_scene(world) : NULL;
	if (scene != self->space_scene) {
		self->space_scene = scene;
		if (scene != NULL)
			hide_everywhere(self);
	}

	/* --- growth: the crops whose time came are forgotten and shown --- */
	now = now_seconds(self);
	if (now < self->next_growth)
		return;
	grew = FALSE;
	self->next_growth = G_MAXUINT64;
	g_hash_table_iter_init(&spaces, self->picked);
	while (g_hash_table_iter_next(&spaces, &space_key, &value)) {
		GHashTableIter iter;
		gpointer until;

		g_hash_table_iter_init(&iter, (GHashTable *)value);
		while (g_hash_table_iter_next(&iter, NULL, &until)) {
			if (*(guint64 *)until <= now) {
				grew = TRUE;
				continue;
			}
			self->next_growth = MIN(self->next_growth, *(guint64 *)until);
		}
	}
	if (!grew)
		return;
	/* shown first (hide_picked shows what is due), then forgotten */
	hide_everywhere(self);
	g_hash_table_iter_init(&spaces, self->picked);
	while (g_hash_table_iter_next(&spaces, &space_key, &value)) {
		GHashTableIter iter;
		gpointer until;

		g_hash_table_iter_init(&iter, (GHashTable *)value);
		while (g_hash_table_iter_next(&iter, NULL, &until)) {
			if (*(guint64 *)until <= now) {
				g_hash_table_iter_remove(&iter);
				self->n_picked--;
			}
		}
		if (g_hash_table_size((GHashTable *)value) == 0)
			g_hash_table_iter_remove(&spaces);
	}
}

/* ------------------------------------------------------------------ */
/* hooks                                                              */
/* ------------------------------------------------------------------ */

static gboolean
on_activate(
	LfHookEvent *event,
	gpointer     user_data
){
	LfHarvest *self;
	gfloat eye[3];
	gfloat direction[3];
	const gchar *nick;
	gint mode;

	self = LF_HARVEST(user_data);
	if (self->session == NULL || !lf_session_get_player_ray(self->session, eye, direction))
		return FALSE;
	/* crops-parity: the activation's mode (Info names the crop, Steal
	 * takes a farm's crop the region forbids); grab when it says none */
	nick = lf_hook_event_get_string(event, "mode");
	if (nick == NULL || !lf_enum_from_nick(LF_TYPE_ACTIVATION_MODE, nick, &mode))
		mode = LF_ACTIVATION_MODE_GRAB;
	return lf_harvest_activate_full(self, eye, direction, (LfActivationMode)mode, NULL);
}

static gboolean
on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_harvest_update(LF_HARVEST(user_data));
	return FALSE;
}

static void
forget_all(LfHarvest *self)
{
	g_hash_table_remove_all(self->picked);
	self->n_picked = 0;
	self->next_growth = G_MAXUINT64;
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	forget_all(LF_HARVEST(user_data));
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* save                                                               */
/* ------------------------------------------------------------------ */

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	LfHarvest *self;
	GVariantBuilder picked;
	GVariantBuilder root;
	GHashTableIter spaces;
	gpointer value;

	(void)error;
	self = LF_HARVEST(user_data);
	g_variant_builder_init(&picked, G_VARIANT_TYPE("a(st)"));
	g_hash_table_iter_init(&spaces, self->picked);
	while (g_hash_table_iter_next(&spaces, NULL, &value)) {
		GHashTableIter iter;
		gpointer key;
		gpointer until;

		g_hash_table_iter_init(&iter, (GHashTable *)value);
		while (g_hash_table_iter_next(&iter, &key, &until))
			g_variant_builder_add(&picked, "(st)", (const gchar *)key, *(guint64 *)until);
	}
	g_variant_builder_init(&root, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&root, "{sv}", "picked", g_variant_builder_end(&picked));
	return g_variant_ref_sink(g_variant_builder_end(&root));
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	LfHarvest *self;
	g_autoptr(GVariant) picked = NULL;
	GVariantIter iter;
	const gchar *key;
	guint64 until;
	GPtrArray *keys;
	GArray *times;
	guint i;

	self = LF_HARVEST(user_data);
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, "harvest: state is not a mapping");
		return FALSE;
	}
	picked = g_variant_lookup_value(state, "picked", NULL);
	if (picked != NULL && !g_variant_is_of_type(picked, G_VARIANT_TYPE("a(st)"))) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		                    "harvest: \"picked\" is not a list of (key, second)");
		return FALSE;
	}
	/* validated whole before anything changes: every key "<space>|..." */
	keys = g_ptr_array_new_with_free_func(g_free);
	times = g_array_new(FALSE, FALSE, sizeof(guint64));
	if (picked != NULL) {
		g_variant_iter_init(&iter, picked);
		while (g_variant_iter_next(&iter, "(&st)", &key, &until)) {
			if (strchr(key, '|') == NULL || key[0] == '|') {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "harvest: bad crop key \"%s\"", key);
				g_ptr_array_unref(keys);
				g_array_unref(times);
				return FALSE;
			}
			g_ptr_array_add(keys, g_strdup(key));
			g_array_append_val(times, until);
		}
	}
	forget_all(self);
	for (i = 0; i < keys->len; i++) {
		const gchar *k;
		g_autofree gchar *space = NULL;

		k = (const gchar *)g_ptr_array_index(keys, i);
		space = g_strndup(k, (gsize)(strchr(k, '|') - k));
		remember_picked(self, space, k, g_array_index(times, guint64, i));
	}
	g_ptr_array_unref(keys);
	g_array_unref(times);
	/* the scenes already standing hide them (the load's own space is
	 * built after this, through pixel-loaded) */
	self->space_scene = NULL;
	hide_everywhere(self);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* type                                                               */
/* ------------------------------------------------------------------ */

static void
lf_harvest_dispose(GObject *object)
{
	LfHarvest *self;

	self = LF_HARVEST(object);
	if (self->hooks != NULL && self->owner != NULL)
		lf_hook_bus_disconnect_owner(self->hooks, self->owner);
	g_clear_object(&self->hooks);
	set_settings_pack(self, NULL);
	if (self->overworld != NULL) {
		g_signal_handler_disconnect(self->overworld, self->pixel_id);
		g_object_remove_weak_pointer(G_OBJECT(self->overworld), (gpointer *)&self->overworld);
		self->overworld = NULL;
	}
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	G_OBJECT_CLASS(lf_harvest_parent_class)->dispose(object);
}

static void
lf_harvest_finalize(GObject *object)
{
	LfHarvest *self;
	guint i;

	self = LF_HARVEST(object);
	g_free(self->owner);
	for (i = 0; i < TEXT_COUNT; i++)
		g_free(self->texts[i]);
	g_array_unref(self->crops);
	g_hash_table_unref(self->by_flat);
	g_hash_table_unref(self->picked);
	G_OBJECT_CLASS(lf_harvest_parent_class)->finalize(object);
}

static void
lf_harvest_class_init(LfHarvestClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_harvest_dispose;
	object_class->finalize = lf_harvest_finalize;
}

static void
lf_harvest_init(LfHarvest *self)
{
	self->crops = g_array_new(FALSE, TRUE, sizeof(LfDfmodCrop));
	g_array_set_clear_func(self->crops, crop_clear);
	self->by_flat = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->picked = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)g_hash_table_unref);
	self->grow_days = LF_HARVEST_GROW_DAYS;
	self->reputation = TRUE;
	self->next_growth = G_MAXUINT64;
}

LfHarvest *
lf_harvest_attach(LfSession *session)
{
	LfHarvest *self;
	LfSaveGame *save;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_harvest_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfHarvest *)g_object_new(LF_TYPE_HARVEST, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), HARVEST_DATA_KEY, self, g_object_unref);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->owner = g_strdup_printf("%s:%p", HARVEST_OWNER, (gpointer)self);
		/* before the activities' searchables (-5): a crop is no search */
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_ACTIVATE, self->owner, on_activate, self, NULL, -6);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_POST_UPDATE, self->owner, on_post_update, self, NULL, 0);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_NEW_GAME, self->owner, on_new_game, self, NULL, 0);
	}
	/* pack-close: the crops and the packs' items now, so a save holding
	 * one of their items loads it as itself */
	ensure_crops(self);
	save = lf_session_get_save_game(session);
	if (save != NULL)
		lf_save_game_register_section(save, LF_HARVEST_SAVE_SECTION, LF_SAVE_VERSION_HARVEST,
		                              section_save, section_load, g_object_ref(self), g_object_unref);
	return self;
}

LfHarvest *
lf_harvest_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfHarvest *)g_object_get_data(G_OBJECT(session), HARVEST_DATA_KEY);
}
