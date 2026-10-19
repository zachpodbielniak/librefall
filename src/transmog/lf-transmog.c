/*
 * lf-transmog.c - the appearance collection and transmogrification
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M21 unit U21.2 (docs/items/transmog.org).  Nothing ported: the shape of
 * World of Warcraft's transmogrification and appearance collection taken
 * from how that game plays; none of its code, text, art or data is used.
 *
 * Layout of this file:
 *
 *   - appearance ids and kinds: pure functions of an item (or an id and
 *     the item template table), shared by the collection, the rules and
 *     the drawing code (lf_transmog_visual_item());
 *   - the catalogue: every appearance the item builders can make, built
 *     once per session, for the "total" counters and the collections
 *     window;
 *   - LfTransmog: the collection (a LrgCollection of kind APPEARANCE plus
 *     the best tier per appearance), the watch on the player's keeping,
 *     the rules and cost of a change, outfits, the save section and the
 *     profile's account file.
 *
 * The look of an item lives on the item (LfItem's "look", saved in its
 * state), so a transmogrified piece keeps it in a chest, on a horse or
 * across a save; the collection and the outfits live here.
 */

#include "librefall.h"
#include "items/lf-items-private.h"
#include "transmog/lf-transmog-private.h"
#include "save/lf-save-migrations-private.h"

#include <yaml-glib.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <string.h>

#define TRANSMOG_DATA_KEY     "lf-transmog"
#define VISUAL_DATA_KEY       "lf-transmog-visual"
#define TRANSMOG_OWNER        "transmog"
#define ACCOUNT_FILE_VERSION  (1)
#define LOOK_ID_MAX           (128)

/* =========================================================================
 * Enums
 * ========================================================================= */

G_DEFINE_ENUM_TYPE(LfAppearanceState, lf_appearance_state,
	G_DEFINE_ENUM_VALUE(LF_APPEARANCE_STATE_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_APPEARANCE_STATE_COLLECTED, "collected"),
	G_DEFINE_ENUM_VALUE(LF_APPEARANCE_STATE_NOT_COLLECTED, "not-collected"))

G_DEFINE_ENUM_TYPE(LfAppearanceFilter, lf_appearance_filter,
	G_DEFINE_ENUM_VALUE(LF_APPEARANCE_FILTER_ALL, "all"),
	G_DEFINE_ENUM_VALUE(LF_APPEARANCE_FILTER_COLLECTED, "collected"),
	G_DEFINE_ENUM_VALUE(LF_APPEARANCE_FILTER_UNCOLLECTED, "uncollected"))

/* =========================================================================
 * Appearance ids, slots and kinds
 * ========================================================================= */

/* the hidden looks: id, the name shown, the slots it fits (NONE ends) */
typedef struct {
	const gchar *id;
	const gchar *name;
	LfEquipSlot  slots[3];
} HiddenLook;

static const HiddenLook hidden_looks[] = {
	{ LF_TRANSMOG_HIDDEN_HEAD, LF_N("Hidden Helm"),
	  { LF_EQUIP_SLOT_HEAD, LF_EQUIP_SLOT_NONE, LF_EQUIP_SLOT_NONE } },
	{ LF_TRANSMOG_HIDDEN_SHOULDERS, LF_N("Hidden Pauldrons"),
	  { LF_EQUIP_SLOT_RIGHT_ARM, LF_EQUIP_SLOT_LEFT_ARM, LF_EQUIP_SLOT_NONE } },
	{ LF_TRANSMOG_HIDDEN_CLOAK, LF_N("Hidden Cloak"),
	  { LF_EQUIP_SLOT_CLOAK1, LF_EQUIP_SLOT_CLOAK2, LF_EQUIP_SLOT_NONE } },
	{ LF_TRANSMOG_HIDDEN_SHIRT, LF_N("Hidden Shirt"),
	  { LF_EQUIP_SLOT_CHEST_CLOTHES, LF_EQUIP_SLOT_NONE, LF_EQUIP_SLOT_NONE } }
};

static const HiddenLook *
hidden_find(const gchar *id)
{
	guint i;

	if (id == NULL)
		return NULL;
	for (i = 0; i < G_N_ELEMENTS(hidden_looks); i++) {
		if (strcmp(hidden_looks[i].id, id) == 0)
			return &hidden_looks[i];
	}
	return NULL;
}

/* whether a hidden look fits @slot */
static gboolean
hidden_fits(
	const HiddenLook *hidden,
	LfEquipSlot       slot
){
	guint i;

	for (i = 0; i < G_N_ELEMENTS(hidden->slots); i++) {
		if (hidden->slots[i] == slot)
			return TRUE;
	}
	return FALSE;
}

gboolean
lf_transmog_is_hidden_id(const gchar *id)
{
	return hidden_find(id) != NULL;
}

/*
 * slot_is_body:
 * The slots whose items have an appearance: everything worn on the body
 * and carried in the hands.  Jewellery, marks and crystals have none.
 */
static gboolean
slot_is_body(LfEquipSlot slot)
{
	switch (slot) {
	case LF_EQUIP_SLOT_HEAD:
	case LF_EQUIP_SLOT_RIGHT_ARM:
	case LF_EQUIP_SLOT_LEFT_ARM:
	case LF_EQUIP_SLOT_CLOAK1:
	case LF_EQUIP_SLOT_CLOAK2:
	case LF_EQUIP_SLOT_CHEST_CLOTHES:
	case LF_EQUIP_SLOT_CHEST_ARMOR:
	case LF_EQUIP_SLOT_RIGHT_HAND:
	case LF_EQUIP_SLOT_GLOVES:
	case LF_EQUIP_SLOT_LEFT_HAND:
	case LF_EQUIP_SLOT_LEGS_ARMOR:
	case LF_EQUIP_SLOT_LEGS_CLOTHES:
	case LF_EQUIP_SLOT_FEET:
		return TRUE;
	default:
		return FALSE;
	}
}

static gboolean
group_has_look(LfItemGroup group)
{
	return group == LF_ITEM_GROUP_ARMOR || group == LF_ITEM_GROUP_WEAPONS ||
	       group == LF_ITEM_GROUP_MENS_CLOTHING || group == LF_ITEM_GROUP_WOMENS_CLOTHING;
}

/*
 * look_slot_kind:
 * The equip slot and the kind of the look of a template (group, index
 * inside it, template, material): see lf_appearance_get_kind().
 * The kind is what the armour weight, weapon type and hands rules of
 * docs/items/transmog.org compare: leather, chain and plate armour keep
 * to their own weight, shields to shields, clothing to clothing, a
 * weapon to the same weapon type held in the same number of hands.
 * Returns NULL (nothing set) for a template that has no look.
 */
static gchar *
look_slot_kind(
	LfItemTemplateTable *templates,
	LfItemGroup          group,
	gint                 group_index,
	gint                 template_index,
	gint                 material,
	LfEquipSlot         *out_slot
){
	LfEquipSlot slot;
	LfItemHands hands;
	gint armor;
	guint parts;

	if (templates == NULL || !group_has_look(group))
		return NULL;
	if (!lf_item_template_table_get_equip_rule(templates, group, group_index, &slot, NULL, &hands) ||
	    !slot_is_body(slot))
		return NULL;
	if (out_slot != NULL)
		*out_slot = slot;
	switch (group) {
	case LF_ITEM_GROUP_ARMOR:
		if (lf_item_template_table_get_shield(templates, template_index, &armor, &parts))
			return g_strdup("shield");
		if (material == LF_ITEM_ARMOR_LEATHER || material == LF_ITEM_MATERIAL_NONE)
			return g_strdup("armor-leather");
		if (material == LF_ITEM_ARMOR_CHAIN || material == LF_ITEM_ARMOR_CHAIN2)
			return g_strdup("armor-chain");
		return g_strdup("armor-plate");
	case LF_ITEM_GROUP_WEAPONS:
		return g_strdup_printf("weapon-%d-%s",
		                       (gint)lf_item_template_table_get_weapon_type(templates, template_index),
		                       hands == LF_ITEM_HANDS_BOTH ? "2h" : "1h");
	default:
		return g_strdup("clothing");
	}
}

/* the item's own slot and kind; NULL for an item with no look */
static gchar *
item_slot_kind(
	LfItem      *item,
	LfEquipSlot *out_slot
){
	if (item == NULL || lf_item_is_artifact(item))
		return NULL;
	return look_slot_kind(lf_item_get_templates(item), lf_item_get_group(item),
	                      lf_item_get_group_index(item), lf_item_get_template_index(item),
	                      lf_item_get_material(item), out_slot);
}

gchar *
lf_transmog_get_kind(LfItem *item)
{
	g_return_val_if_fail(item == NULL || LF_IS_ITEM(item), NULL);

	return item_slot_kind(item, NULL);
}

gchar *
lf_transmog_get_appearance_id(LfItem *item)
{
	g_autofree gchar *kind = NULL;

	g_return_val_if_fail(LF_IS_ITEM(item), NULL);

	kind = item_slot_kind(item, NULL);
	if (kind == NULL)
		return NULL;
	return g_strdup_printf("g%d.t%d.m%d.v%d", (gint)lf_item_get_group(item),
	                       lf_item_get_template_index(item), lf_item_get_material(item),
	                       lf_item_get_variant(item));
}

/* the parts of an id; FALSE when it is not "gG.tT.mM.vV" */
static gboolean
parse_id(
	const gchar *id,
	gint        *group,
	gint        *template_index,
	gint        *material,
	gint        *variant
){
	gint consumed;

	if (id == NULL || strlen(id) > LOOK_ID_MAX)
		return FALSE;
	consumed = 0;
	if (sscanf(id, "g%d.t%d.m%d.v%d%n", group, template_index, material, variant, &consumed) != 4 ||
	    id[consumed] != '\0')
		return FALSE;
	return TRUE;
}

/* resolves an id against the templates: group index, slot and kind;
 * FALSE for an id that names no look of these templates */
static gboolean
resolve_id(
	LfItemTemplateTable  *templates,
	const gchar          *id,
	LfItemGroup          *out_group,
	gint                 *out_group_index,
	gint                 *out_material,
	gint                 *out_variant,
	LfEquipSlot          *out_slot,
	gchar               **out_kind
){
	g_autofree gchar *kind = NULL;
	LfItemGroup group;
	LfEquipSlot slot;
	gint raw_group;
	gint template_index;
	gint material;
	gint variant;
	gint group_index;

	if (templates == NULL || !parse_id(id, &raw_group, &template_index, &material, &variant))
		return FALSE;
	group = (LfItemGroup)raw_group;
	if (lf_item_template_table_get_template(templates, template_index) == NULL)
		return FALSE;
	if (lf_item_template_table_get_group(templates, template_index, &group_index) != group)
		return FALSE;
	kind = look_slot_kind(templates, group, group_index, template_index, material, &slot);
	if (kind == NULL)
		return FALSE;
	if (out_group != NULL)
		*out_group = group;
	if (out_group_index != NULL)
		*out_group_index = group_index;
	if (out_material != NULL)
		*out_material = material;
	if (out_variant != NULL)
		*out_variant = variant;
	if (out_slot != NULL)
		*out_slot = slot;
	if (out_kind != NULL)
		*out_kind = g_steal_pointer(&kind);
	return TRUE;
}

LfItem *
lf_transmog_new_look_item(
	LfItemTemplateTable  *templates,
	const gchar          *id,
	GError              **error
){
	g_autoptr(GError) local = NULL;
	g_autoptr(LfItem) item = NULL;
	LfItemGroup group;
	gint group_index;
	gint material;
	gint variant;

	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (!resolve_id(templates, id, &group, &group_index, &material, &variant, NULL, NULL)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "transmog: \"%s\" names no known look",
		            id != NULL ? id : "(null)");
		return NULL;
	}
	if (group == LF_ITEM_GROUP_ARMOR)
		item = lf_item_new_armor(templates, group_index, material, &local);
	else if (group == LF_ITEM_GROUP_WEAPONS)
		item = lf_item_new_weapon(templates, group_index, material, &local);
	else
		item = lf_item_new(templates, group, group_index, &local);
	if (item == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "transmog: \"%s\": %s", id, local->message);
		return NULL;
	}
	/* the variant clamps by the material's own rules (leather, chain, plate) */
	lf_item_set_variant(item, variant);
	return (LfItem *)g_steal_pointer(&item);
}

/* =========================================================================
 * What to draw
 * ========================================================================= */

/* cached on the item: the look the stand-in was built for */
typedef struct {
	gchar  *look;       /* the item's look when this was built (owned) */
	LfItem *visual;     /* the stand-in (owned), NULL: show the item's own */
	gboolean hidden;
} VisualCache;

static void
visual_cache_free(gpointer data)
{
	VisualCache *cache;

	cache = (VisualCache *)data;
	g_free(cache->look);
	g_clear_object(&cache->visual);
	g_free(cache);
}

static gboolean
config_enabled(LfConfig *config)
{
	gboolean on;

	if (config == NULL)
		return TRUE;
	on = TRUE;
	g_object_get(config, "transmog-enabled", &on, NULL);
	return on;
}

/*
 * visual_of:
 * The cache of @item for its current look, built when missing or stale.
 * A look that no longer fits (the item's slot or kind differs, a hostile
 * save, a template a mod removed) is cached as "show its own".
 */
static VisualCache *
visual_of(LfItem *item)
{
	g_autofree gchar *kind = NULL;
	g_autofree gchar *look_kind = NULL;
	VisualCache *cache;
	const HiddenLook *hidden;
	const gchar *look;
	LfEquipSlot slot = LF_EQUIP_SLOT_NONE;
	LfEquipSlot look_slot = LF_EQUIP_SLOT_NONE;

	look = lf_item_get_look(item);
	cache = (VisualCache *)g_object_get_data(G_OBJECT(item), VISUAL_DATA_KEY);
	if (cache != NULL && g_strcmp0(cache->look, look) == 0)
		return cache;
	cache = g_new0(VisualCache, 1);
	cache->look = g_strdup(look);
	if (look != NULL) {
		kind = item_slot_kind(item, &slot);
		hidden = hidden_find(look);
		if (kind != NULL && hidden != NULL) {
			cache->hidden = hidden_fits(hidden, slot);
		} else if (kind != NULL &&
		           resolve_id(lf_item_get_templates(item), look, NULL, NULL, NULL, NULL, &look_slot,
		                      &look_kind) &&
		           look_slot == slot && g_strcmp0(look_kind, kind) == 0) {
			cache->visual = lf_transmog_new_look_item(lf_item_get_templates(item), look, NULL);
		}
	}
	g_object_set_data_full(G_OBJECT(item), VISUAL_DATA_KEY, cache, visual_cache_free);
	return cache;
}

/* gaps (G10): the preview of the collections window, one slot at a time */
static LfEquipSlot preview_slot = LF_EQUIP_SLOT_NONE;
static LfItem *preview_item = NULL;

void
lf_transmog_preview_set(
	LfEquipSlot  slot,
	LfItem      *look_item
){
	if (look_item == NULL || slot == LF_EQUIP_SLOT_NONE) {
		preview_slot = LF_EQUIP_SLOT_NONE;
		preview_item = NULL;
		return;
	}
	preview_slot = slot;
	preview_item = look_item;
}

LfItem *
lf_transmog_preview_get(LfEquipSlot slot)
{
	return slot != LF_EQUIP_SLOT_NONE && slot == preview_slot ? preview_item : NULL;
}

LfItem *
lf_transmog_visual_item(
	LfConfig *config,
	LfItem   *item
){
	VisualCache *cache;

	g_return_val_if_fail(LF_IS_ITEM(item), item);

	if (lf_item_get_look(item) == NULL || !config_enabled(config))
		return item;
	cache = visual_of(item);
	return cache->visual != NULL ? cache->visual : item;
}

gboolean
lf_transmog_is_hidden_item(
	LfConfig *config,
	LfItem   *item
){
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);

	if (lf_item_get_look(item) == NULL || !config_enabled(config))
		return FALSE;
	return visual_of(item)->hidden;
}

/* =========================================================================
 * LfAppearance
 * ========================================================================= */

struct _LfAppearance {
	grefcount    refs;
	gchar       *id;
	gchar       *name;
	gchar       *kind;
	LfEquipSlot  slot;
	gboolean     collected;
	gboolean     favorite;
	LfItemTier   tier;
	gboolean     has_icon;
	gint         archive;
	gint         record;
};

G_DEFINE_BOXED_TYPE(LfAppearance, lf_appearance, lf_appearance_ref, lf_appearance_unref)

LfAppearance *
lf_appearance_ref(LfAppearance *self)
{
	g_return_val_if_fail(self != NULL, NULL);

	g_ref_count_inc(&self->refs);
	return self;
}

void
lf_appearance_unref(LfAppearance *self)
{
	g_return_if_fail(self != NULL);

	if (!g_ref_count_dec(&self->refs))
		return;
	g_free(self->id);
	g_free(self->name);
	g_free(self->kind);
	g_free(self);
}

const gchar *
lf_appearance_get_id(LfAppearance *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->id;
}

const gchar *
lf_appearance_get_name(LfAppearance *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->name;
}

LfEquipSlot
lf_appearance_get_slot(LfAppearance *self)
{
	g_return_val_if_fail(self != NULL, LF_EQUIP_SLOT_NONE);
	return self->slot;
}

const gchar *
lf_appearance_get_kind(LfAppearance *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->kind;
}

gboolean
lf_appearance_is_collected(LfAppearance *self)
{
	g_return_val_if_fail(self != NULL, FALSE);
	return self->collected;
}

gboolean
lf_appearance_is_favorite(LfAppearance *self)
{
	g_return_val_if_fail(self != NULL, FALSE);
	return self->favorite;
}

LfItemTier
lf_appearance_get_tier(LfAppearance *self)
{
	g_return_val_if_fail(self != NULL, LF_ITEM_TIER_NONE);
	return self->tier;
}

gboolean
lf_appearance_get_icon(
	LfAppearance *self,
	gint         *out_archive,
	gint         *out_record
){
	g_return_val_if_fail(self != NULL, FALSE);

	if (out_archive != NULL)
		*out_archive = self->archive;
	if (out_record != NULL)
		*out_record = self->record;
	return self->has_icon;
}

/* =========================================================================
 * LfTransmog
 * ========================================================================= */

/* one appearance of the catalogue */
typedef struct {
	gchar       *id;
	gchar       *kind;
	gchar       *name;      /* built on first listing */
	LfEquipSlot  slot;
	gboolean     has_icon;
	gint         archive;
	gint         record;
} CatalogueEntry;

static void
catalogue_entry_free(gpointer data)
{
	CatalogueEntry *entry;

	entry = (CatalogueEntry *)data;
	g_free(entry->id);
	g_free(entry->kind);
	g_free(entry->name);
	g_free(entry);
}

/* the saved outfit: slot -> look id */
typedef struct {
	gchar  *name;
	GArray *slots;      /* gint (LfEquipSlot) */
	GPtrArray *looks;   /* gchar* (owned), parallel to slots */
} Outfit;

static void
outfit_free(gpointer data)
{
	Outfit *outfit;

	outfit = (Outfit *)data;
	g_free(outfit->name);
	g_array_unref(outfit->slots);
	g_ptr_array_unref(outfit->looks);
	g_free(outfit);
}

static Outfit *
outfit_new(const gchar *name)
{
	Outfit *outfit;

	outfit = g_new0(Outfit, 1);
	outfit->name = g_strdup(name);
	outfit->slots = g_array_new(FALSE, FALSE, sizeof(gint));
	outfit->looks = g_ptr_array_new_with_free_func(g_free);
	return outfit;
}

struct _LfTransmog {
	GObject           parent_instance;

	LfSession        *session;        /* weak (the session owns this) */
	LfConfig         *config;         /* owned */
	LfHookBus        *hooks;          /* owned, nullable */
	GArray           *hook_ids;       /* guint */

	LrgCollection    *collection;     /* APPEARANCE kind: the collected ids */
	GHashTable       *tiers;          /* id (owned) -> GUINT_TO_POINTER(best tier) */
	GPtrArray        *outfits;        /* Outfit, in the order saved */

	GPtrArray        *catalogue;      /* CatalogueEntry, built on demand */
	GHashTable       *by_id;          /* id -> CatalogueEntry (borrowed) */
	LfItemTemplateTable *catalogue_for; /* the table the catalogue was built from (weak) */

	LfItemCollection *watched;        /* the player's keeping we listen to (weak) */
	gulong            added_id;
	GHashTable       *seen;           /* guint64 uids already looked at */
	gboolean          announce;       /* say so when something is collected */
	gboolean          loaded;         /* the save section was restored */

	gchar            *account_file;
	gboolean          loading;        /* restoring: no account writes */
};

G_DEFINE_FINAL_TYPE(LfTransmog, lf_transmog, G_TYPE_OBJECT)

enum {
	SIGNAL_UNLOCKED,
	SIGNAL_APPLIED,
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
lf_transmog_finalize(GObject *object)
{
	LfTransmog *self;
	guint i;

	self = LF_TRANSMOG(object);
	if (self->watched != NULL) {
		if (self->added_id != 0)
			g_signal_handler_disconnect(self->watched, self->added_id);
		g_object_remove_weak_pointer(G_OBJECT(self->watched), (gpointer *)&self->watched);
	}
	if (self->hooks != NULL && self->hook_ids != NULL) {
		for (i = 0; i < self->hook_ids->len; i++)
			lf_hook_bus_disconnect(self->hooks, g_array_index(self->hook_ids, guint, i));
	}
	if (self->catalogue_for != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->catalogue_for), (gpointer *)&self->catalogue_for);
	g_clear_object(&self->hooks);
	g_clear_object(&self->config);
	g_clear_object(&self->collection);
	g_clear_pointer(&self->hook_ids, g_array_unref);
	g_clear_pointer(&self->tiers, g_hash_table_unref);
	g_clear_pointer(&self->outfits, g_ptr_array_unref);
	g_clear_pointer(&self->catalogue, g_ptr_array_unref);
	g_clear_pointer(&self->by_id, g_hash_table_unref);
	g_clear_pointer(&self->seen, g_hash_table_unref);
	g_free(self->account_file);
	G_OBJECT_CLASS(lf_transmog_parent_class)->finalize(object);
}

static void
lf_transmog_class_init(LfTransmogClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_transmog_finalize;

	/**
	 * LfTransmog::unlocked:
	 * @transmog: the transmog state
	 * @id: the appearance id
	 * @name: its name
	 *
	 * An appearance entered the collection.
	 */
	signals[SIGNAL_UNLOCKED] = g_signal_new("unlocked", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_STRING, G_TYPE_STRING);

	/**
	 * LfTransmog::applied:
	 * @transmog: the transmog state
	 * @item: the item whose look changed
	 * @look: (nullable): its new look, %NULL when it shows its own
	 *
	 * An item's look was changed by lf_transmog_apply().
	 */
	signals[SIGNAL_APPLIED] = g_signal_new("applied", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2, LF_TYPE_ITEM, G_TYPE_STRING);

	/**
	 * LfTransmog::changed:
	 * @transmog: the transmog state
	 *
	 * The collection, the outfits or an item's look changed (the windows
	 * refresh).
	 */
	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lf_transmog_init(LfTransmog *self)
{
	self->collection = lrg_collection_new();
	self->tiers = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->outfits = g_ptr_array_new_with_free_func(outfit_free);
	self->seen = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	self->hook_ids = g_array_new(FALSE, FALSE, sizeof(guint));
}

/* the option transmog.enabled */
gboolean
lf_transmog_is_enabled(LfTransmog *self)
{
	g_return_val_if_fail(LF_IS_TRANSMOG(self), FALSE);

	return config_enabled(self->config);
}

/* the session's item templates, NULL without a session */
static LfItemTemplateTable *
templates_of(LfTransmog *self)
{
	return self->session != NULL ? lf_session_get_item_templates(self->session) : NULL;
}

static LfEntity *
player_of(LfTransmog *self)
{
	LfPlayer *player;

	player = self->session != NULL ? lf_session_get_player(self->session) : NULL;
	return player != NULL ? LF_ENTITY(player) : NULL;
}

static void
emit_changed(LfTransmog *self)
{
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

/* =========================================================================
 * The catalogue
 * ========================================================================= */

/* adds the entry of the look @id when it resolves and is not there yet */
static void
catalogue_add(
	LfTransmog          *self,
	LfItemTemplateTable *templates,
	LfItem              *item
){
	g_autofree gchar *id = NULL;
	g_autofree gchar *kind = NULL;
	CatalogueEntry *entry;
	LfEquipSlot slot;

	id = lf_transmog_get_appearance_id(item);
	if (id == NULL || g_hash_table_contains(self->by_id, id))
		return;
	kind = item_slot_kind(item, &slot);
	if (kind == NULL)
		return;
	entry = g_new0(CatalogueEntry, 1);
	entry->id = g_steal_pointer(&id);
	entry->kind = g_steal_pointer(&kind);
	entry->slot = slot;
	entry->has_icon = TRUE;
	lf_item_get_inventory_texture(item, &entry->archive, &entry->record);
	g_ptr_array_add(self->catalogue, entry);
	g_hash_table_insert(self->by_id, entry->id, entry);
	(void)templates;
}

/*
 * build_catalogue:
 * Every appearance the builders can make: each armour piece in leather,
 * chain and the plate materials (shields in plate only), each weapon in
 * its ten materials, each garment, every one with the shape variants the
 * builder's own clamping lets it reach.  Made by building the items and
 * reading their ids, so the catalogue can never disagree with the ids
 * real items carry.  Rebuilt when the session's template table changes.
 */
static void
build_catalogue(LfTransmog *self)
{
	LfItemTemplateTable *templates;
	guint count;
	guint i;
	gint m;
	gint v;

	templates = templates_of(self);
	if (self->catalogue != NULL && templates == self->catalogue_for)
		return;
	if (self->catalogue_for != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->catalogue_for), (gpointer *)&self->catalogue_for);
	self->catalogue_for = templates;
	if (templates != NULL)
		g_object_add_weak_pointer(G_OBJECT(templates), (gpointer *)&self->catalogue_for);
	g_clear_pointer(&self->catalogue, g_ptr_array_unref);
	g_clear_pointer(&self->by_id, g_hash_table_unref);
	self->catalogue = g_ptr_array_new_with_free_func(catalogue_entry_free);
	self->by_id = g_hash_table_new(g_str_hash, g_str_equal);
	if (templates == NULL)
		return;

	/* --- armour: leather, chain and plate, the variants each reaches --- */
	count = lf_item_template_table_get_group_count(templates, LF_ITEM_GROUP_ARMOR);
	for (i = 0; i < count; i++) {
		gint template_index;
		gboolean shield;
		gint armor;
		guint parts;

		template_index = lf_item_template_table_lookup(templates, LF_ITEM_GROUP_ARMOR, (gint)i);
		shield = lf_item_template_table_get_shield(templates, template_index, &armor, &parts);
		for (m = 0; m < 12; m++) {
			gint material;
			const LfItemTemplate *template;

			material = m == 0 ? LF_ITEM_ARMOR_LEATHER : m == 1 ? LF_ITEM_ARMOR_CHAIN :
			           LF_ITEM_ARMOR_PLATE_BASE + (m - 2);
			if (shield && m < 2)
				continue;
			template = lf_item_template_table_get_template(templates, template_index);
			for (v = 0; v < (gint)MAX(template != NULL ? template->variants : 1, 1); v++) {
				g_autoptr(LfItem) item = NULL;

				item = lf_item_new_armor(templates, (gint)i, material, NULL);
				if (item == NULL)
					break;
				lf_item_set_variant(item, v);
				catalogue_add(self, templates, item);
			}
		}
	}

	/* --- weapons: ten materials each --- */
	count = lf_item_template_table_get_group_count(templates, LF_ITEM_GROUP_WEAPONS);
	for (i = 0; i < count; i++) {
		for (m = 0; m < LF_ITEM_MATERIAL_COUNT; m++) {
			g_autoptr(LfItem) item = NULL;

			item = lf_item_new_weapon(templates, (gint)i, m, NULL);
			if (item != NULL)
				catalogue_add(self, templates, item);
		}
	}

	/* --- clothing: every garment and shape --- */
	{
		static const LfItemGroup clothing[] = { LF_ITEM_GROUP_MENS_CLOTHING, LF_ITEM_GROUP_WOMENS_CLOTHING };
		guint g;

		for (g = 0; g < G_N_ELEMENTS(clothing); g++) {
			count = lf_item_template_table_get_group_count(templates, clothing[g]);
			for (i = 0; i < count; i++) {
				const LfItemTemplate *template;
				gint template_index;

				template_index = lf_item_template_table_lookup(templates, clothing[g], (gint)i);
				template = lf_item_template_table_get_template(templates, template_index);
				for (v = 0; v < (gint)MAX(template != NULL ? template->variants : 1, 1); v++) {
					g_autoptr(LfItem) item = NULL;

					item = lf_item_new(templates, clothing[g], (gint)i, NULL);
					if (item == NULL)
						break;
					lf_item_set_variant(item, v);
					catalogue_add(self, templates, item);
				}
			}
		}
	}
}

/* the name of a catalogue entry (built once from its stand-in item) */
static const gchar *
entry_name(
	LfTransmog     *self,
	CatalogueEntry *entry
){
	g_autoptr(LfItem) item = NULL;

	if (entry->name == NULL) {
		item = lf_transmog_new_look_item(templates_of(self), entry->id, NULL);
		entry->name = item != NULL ? lf_item_get_name(item) : g_strdup(entry->id);
	}
	return entry->name;
}

/* the best tier an appearance was held at (NONE when never) */
static LfItemTier
tier_of(
	LfTransmog  *self,
	const gchar *id
){
	return (LfItemTier)GPOINTER_TO_UINT(g_hash_table_lookup(self->tiers, id));
}

/* =========================================================================
 * The collection
 * ========================================================================= */

gboolean
lf_transmog_is_collected(
	LfTransmog  *self,
	const gchar *id
){
	g_return_val_if_fail(LF_IS_TRANSMOG(self), FALSE);

	if (id == NULL)
		return FALSE;
	if (hidden_find(id) != NULL)
		return TRUE;
	return lrg_collection_has(self->collection, id);
}

guint
lf_transmog_get_count(LfTransmog *self)
{
	g_return_val_if_fail(LF_IS_TRANSMOG(self), 0);

	return lrg_collection_get_count(self->collection, LRG_COLLECTIBLE_KIND_APPEARANCE);
}

guint
lf_transmog_get_total(LfTransmog *self)
{
	g_return_val_if_fail(LF_IS_TRANSMOG(self), 0);

	build_catalogue(self);
	return self->catalogue->len;
}

/* the slot of a collected id: the catalogue's, else resolved */
static LfEquipSlot
slot_of_id(
	LfTransmog  *self,
	const gchar *id
){
	CatalogueEntry *entry;
	LfEquipSlot slot;

	build_catalogue(self);
	entry = (CatalogueEntry *)g_hash_table_lookup(self->by_id, id);
	if (entry != NULL)
		return entry->slot;
	if (resolve_id(templates_of(self), id, NULL, NULL, NULL, NULL, &slot, NULL))
		return slot;
	return LF_EQUIP_SLOT_NONE;
}

guint
lf_transmog_get_slot_count(
	LfTransmog  *self,
	LfEquipSlot  slot,
	guint       *out_total
){
	g_autoptr(GPtrArray) ids = NULL;
	guint have;
	guint i;

	g_return_val_if_fail(LF_IS_TRANSMOG(self), 0);

	build_catalogue(self);
	if (out_total != NULL) {
		*out_total = 0;
		for (i = 0; i < self->catalogue->len; i++) {
			if (((CatalogueEntry *)g_ptr_array_index(self->catalogue, i))->slot == slot)
				(*out_total)++;
		}
	}
	have = 0;
	ids = lrg_collection_get_ids(self->collection, LRG_COLLECTIBLE_KIND_APPEARANCE);
	for (i = 0; i < ids->len; i++) {
		if (slot_of_id(self, (const gchar *)g_ptr_array_index(ids, i)) == slot)
			have++;
	}
	return have;
}

guint
lf_transmog_get_tier_count(
	LfTransmog  *self,
	LfItemTier   tier
){
	g_autoptr(GPtrArray) ids = NULL;
	guint have;
	guint i;

	g_return_val_if_fail(LF_IS_TRANSMOG(self), 0);

	have = 0;
	ids = lrg_collection_get_ids(self->collection, LRG_COLLECTIBLE_KIND_APPEARANCE);
	for (i = 0; i < ids->len; i++) {
		if (tier_of(self, (const gchar *)g_ptr_array_index(ids, i)) == tier)
			have++;
	}
	return have;
}

/* a listing row */
static LfAppearance *
appearance_new(
	LfTransmog     *self,
	const gchar    *id,
	CatalogueEntry *entry
){
	LfAppearance *row;
	const HiddenLook *hidden;

	row = g_new0(LfAppearance, 1);
	g_ref_count_init(&row->refs);
	row->id = g_strdup(id);
	hidden = hidden_find(id);
	if (hidden != NULL) {
		row->name = g_strdup(lf_tr(hidden->name));
		row->kind = g_strdup("hidden");
		row->slot = hidden->slots[0];
		row->collected = TRUE;
	} else if (entry != NULL) {
		row->name = g_strdup(entry_name(self, entry));
		row->kind = g_strdup(entry->kind);
		row->slot = entry->slot;
		row->has_icon = entry->has_icon;
		row->archive = entry->archive;
		row->record = entry->record;
		row->collected = lrg_collection_has(self->collection, id);
	} else {
		row->name = g_strdup(id);
		row->kind = g_strdup("");
		row->slot = LF_EQUIP_SLOT_NONE;
		row->collected = lrg_collection_has(self->collection, id);
	}
	row->favorite = row->collected && lrg_collection_is_favorite(self->collection, id);
	row->tier = row->collected ? tier_of(self, id) : LF_ITEM_TIER_NONE;
	return row;
}

static gint
compare_rows(
	gconstpointer a,
	gconstpointer b
){
	const LfAppearance *ra;
	const LfAppearance *rb;
	gint order;

	ra = *(LfAppearance *const *)a;
	rb = *(LfAppearance *const *)b;
	order = g_utf8_collate(ra->name, rb->name);
	return order != 0 ? order : strcmp(ra->id, rb->id);
}

GPtrArray *
lf_transmog_list(
	LfTransmog         *self,
	LfEquipSlot         slot,
	LfAppearanceFilter  filter
){
	g_autoptr(GPtrArray) ids = NULL;
	GPtrArray *rows;
	guint i;

	g_return_val_if_fail(LF_IS_TRANSMOG(self), NULL);

	build_catalogue(self);
	rows = g_ptr_array_new_with_free_func((GDestroyNotify)lf_appearance_unref);
	for (i = 0; i < self->catalogue->len; i++) {
		CatalogueEntry *entry;
		gboolean have;

		entry = (CatalogueEntry *)g_ptr_array_index(self->catalogue, i);
		if (slot != LF_EQUIP_SLOT_NONE && entry->slot != slot)
			continue;
		have = lrg_collection_has(self->collection, entry->id);
		if ((filter == LF_APPEARANCE_FILTER_COLLECTED && !have) ||
		    (filter == LF_APPEARANCE_FILTER_UNCOLLECTED && have))
			continue;
		g_ptr_array_add(rows, appearance_new(self, entry->id, entry));
	}
	/* collected ids the catalogue does not know (a mod's templates) */
	if (filter != LF_APPEARANCE_FILTER_UNCOLLECTED) {
		ids = lrg_collection_get_ids(self->collection, LRG_COLLECTIBLE_KIND_APPEARANCE);
		for (i = 0; i < ids->len; i++) {
			const gchar *id;

			id = (const gchar *)g_ptr_array_index(ids, i);
			if (g_hash_table_contains(self->by_id, id))
				continue;
			if (slot != LF_EQUIP_SLOT_NONE && slot_of_id(self, id) != slot)
				continue;
			g_ptr_array_add(rows, appearance_new(self, id, NULL));
		}
	}
	g_ptr_array_sort(rows, compare_rows);
	return rows;
}

LfAppearance *
lf_transmog_get_appearance(
	LfTransmog  *self,
	const gchar *id
){
	CatalogueEntry *entry;

	g_return_val_if_fail(LF_IS_TRANSMOG(self), NULL);

	if (id == NULL)
		return NULL;
	build_catalogue(self);
	entry = (CatalogueEntry *)g_hash_table_lookup(self->by_id, id);
	if (entry == NULL && hidden_find(id) == NULL && !lrg_collection_has(self->collection, id))
		return NULL;
	return appearance_new(self, id, entry);
}

gboolean
lf_transmog_set_favorite(
	LfTransmog  *self,
	const gchar *id,
	gboolean     favorite
){
	g_return_val_if_fail(LF_IS_TRANSMOG(self), FALSE);

	if (id == NULL || !lrg_collection_has(self->collection, id))
		return FALSE;
	if (!lrg_collection_set_favorite(self->collection, id, favorite, NULL))
		return FALSE;
	emit_changed(self);
	return TRUE;
}

/* =========================================================================
 * The account file
 * ========================================================================= */

void
lf_transmog_set_account_file(
	LfTransmog  *self,
	const gchar *path
){
	g_return_if_fail(LF_IS_TRANSMOG(self));

	g_free(self->account_file);
	self->account_file = g_strdup(path);
}

const gchar *
lf_transmog_get_account_file(LfTransmog *self)
{
	g_return_val_if_fail(LF_IS_TRANSMOG(self), NULL);

	return self->account_file;
}

gboolean
lf_transmog_save_account(
	LfTransmog  *self,
	GError     **error
){
	g_autoptr(YamlMapping) root = NULL;
	g_autoptr(YamlSequence) list = NULL;
	g_autoptr(YamlNode) root_node = NULL;
	g_autoptr(YamlGenerator) generator = NULL;
	g_autoptr(GPtrArray) ids = NULL;
	g_autofree gchar *data = NULL;
	g_autofree gchar *dir = NULL;
	gsize length;
	guint i;

	g_return_val_if_fail(LF_IS_TRANSMOG(self), FALSE);

	if (self->account_file == NULL)
		return TRUE;
	list = yaml_sequence_new();
	ids = lrg_collection_get_ids(self->collection, LRG_COLLECTIBLE_KIND_APPEARANCE);
	for (i = 0; i < ids->len; i++) {
		g_autoptr(YamlMapping) entry = NULL;
		g_autoptr(YamlNode) node = NULL;
		const gchar *id;

		id = (const gchar *)g_ptr_array_index(ids, i);
		entry = yaml_mapping_new();
		yaml_mapping_set_string_member(entry, "id", id);
		yaml_mapping_set_int_member(entry, "tier", (gint64)tier_of(self, id));
		node = yaml_node_new_mapping(entry);
		yaml_sequence_add_element(list, node);
	}
	root = yaml_mapping_new();
	yaml_mapping_set_int_member(root, "version", ACCOUNT_FILE_VERSION);
	yaml_mapping_set_sequence_member(root, "appearances", list);
	root_node = yaml_node_new_mapping(root);
	generator = yaml_generator_new();
	yaml_generator_set_root(generator, root_node);
	data = yaml_generator_to_data(generator, &length, error);
	if (data == NULL)
		return FALSE;
	dir = g_path_get_dirname(self->account_file);
	if (g_mkdir_with_parents(dir, 0700) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "cannot create %s", dir);
		return FALSE;
	}
	return g_file_set_contents(self->account_file, data, (gssize)length, error);
}

/* writes the account's file, logging a failure (a full disk costs the
 * account's copy, never the character's) */
static void
write_account(LfTransmog *self)
{
	g_autoptr(GError) error = NULL;

	if (self->loading || self->account_file == NULL)
		return;
	if (!lf_transmog_save_account(self, &error))
		g_warning("transmog: %s: %s", self->account_file, error->message);
}

/* adds @id at @tier to the collection and the tiers; TRUE when new */
static gboolean
collect_id(
	LfTransmog  *self,
	const gchar *id,
	LfItemTier   tier
){
	g_autoptr(GError) error = NULL;
	LfItemTier before;

	if (!lrg_collection_has(self->collection, id)) {
		if (!lrg_collection_add(self->collection, LRG_COLLECTIBLE_KIND_APPEARANCE, id, &error)) {
			g_warning("transmog: cannot collect \"%s\": %s", id, error->message);
			return FALSE;
		}
		g_hash_table_replace(self->tiers, g_strdup(id), GUINT_TO_POINTER((guint)tier));
		return TRUE;
	}
	before = tier_of(self, id);
	if (tier > before)
		g_hash_table_replace(self->tiers, g_strdup(id), GUINT_TO_POINTER((guint)tier));
	return FALSE;
}

gboolean
lf_transmog_load_account(
	LfTransmog  *self,
	GError     **error
){
	g_autoptr(YamlParser) parser = NULL;
	g_autoptr(GError) local = NULL;
	g_autoptr(GPtrArray) found = NULL;
	g_autofree gchar *text = NULL;
	GArray *tiers;
	YamlMapping *root;
	YamlSequence *list;
	YamlNode *node;
	gsize length;
	gboolean changed;
	guint i;

	g_return_val_if_fail(LF_IS_TRANSMOG(self), FALSE);

	if (self->account_file == NULL)
		return TRUE;
	if (!g_file_get_contents(self->account_file, &text, &length, &local)) {
		if (g_error_matches(local, G_FILE_ERROR, G_FILE_ERROR_NOENT))
			return TRUE;
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", self->account_file, local->message);
		return FALSE;
	}

	/* --- parse everything before folding any of it in --- */
	parser = yaml_parser_new();
	if (!yaml_parser_load_from_data(parser, text, (gssize)length, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: %s", self->account_file, local->message);
		return FALSE;
	}
	node = yaml_parser_get_root(parser);
	if (node == NULL || yaml_node_get_node_type(node) == YAML_NODE_NULL)
		return TRUE;
	if (yaml_node_get_node_type(node) != YAML_NODE_MAPPING) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: expected a mapping", self->account_file);
		return FALSE;
	}
	root = yaml_node_get_mapping(node);
	if (yaml_mapping_has_member(root, "version") &&
	    yaml_mapping_get_int_member(root, "version") != ACCOUNT_FILE_VERSION) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNKNOWN_VERSION, "%s: version %" G_GINT64_FORMAT " is not %d",
		            self->account_file, yaml_mapping_get_int_member(root, "version"), ACCOUNT_FILE_VERSION);
		return FALSE;
	}
	list = yaml_mapping_has_member(root, "appearances") ?
	       yaml_mapping_get_sequence_member(root, "appearances") : NULL;
	found = g_ptr_array_new_with_free_func(g_free);
	tiers = g_array_new(FALSE, FALSE, sizeof(guint));
	for (i = 0; list != NULL && i < yaml_sequence_get_length(list); i++) {
		YamlMapping *entry;
		const gchar *id;
		guint tier;

		node = yaml_sequence_get_element(list, i);
		entry = node != NULL && yaml_node_get_node_type(node) == YAML_NODE_MAPPING ?
		        yaml_node_get_mapping(node) : NULL;
		id = entry != NULL ? yaml_mapping_get_string_member(entry, "id") : NULL;
		if (id == NULL || id[0] == '\0' || strlen(id) > LOOK_ID_MAX) {
			g_array_unref(tiers);
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: entry %u has no usable id",
			            self->account_file, i);
			return FALSE;
		}
		tier = yaml_mapping_has_member(entry, "tier") ?
		       (guint)CLAMP(yaml_mapping_get_int_member(entry, "tier"), 0, (gint64)LF_ITEM_TIER_COUNT - 1) : 0;
		g_ptr_array_add(found, g_strdup(id));
		g_array_append_val(tiers, tier);
	}

	/* --- fold in (the account only ever adds) --- */
	changed = FALSE;
	for (i = 0; i < found->len; i++) {
		if (collect_id(self, (const gchar *)g_ptr_array_index(found, i),
		               (LfItemTier)g_array_index(tiers, guint, i)))
			changed = TRUE;
	}
	g_array_unref(tiers);
	if (changed)
		emit_changed(self);
	return TRUE;
}

/* =========================================================================
 * Collecting
 * ========================================================================= */

/* the hook event of an appearance collected */
static void
fire_unlocked(
	LfTransmog  *self,
	LfItem      *item,
	const gchar *id,
	const gchar *name
){
	g_autoptr(LfHookEvent) event = NULL;
	LfEquipSlot slot = LF_EQUIP_SLOT_NONE;
	g_autofree gchar *kind = NULL;

	if (self->hooks == NULL)
		return;
	kind = item_slot_kind(item, &slot);
	event = lf_hook_event_new(LF_HOOK_APPEARANCE_UNLOCKED);
	lf_hook_event_set_subject(event, G_OBJECT(item));
	lf_hook_event_set_string(event, "appearance", id);
	lf_hook_event_set_string(event, "name", name);
	lf_hook_event_set_string(event, "slot", kind != NULL ? lf_enum_to_nick(LF_TYPE_EQUIP_SLOT, (gint)slot) : "");
	lf_hook_event_set_string(event, "kind", kind != NULL ? kind : "");
	lf_hook_event_set_string(event, "tier", lf_enum_to_nick(LF_TYPE_ITEM_TIER, (gint)lf_item_get_tier(item)));
	lf_hook_event_set_int(event, "collected", (gint64)lf_transmog_get_count(self));
	lf_hook_bus_emit(self->hooks, event);
}

gboolean
lf_transmog_note_item(
	LfTransmog *self,
	LfItem     *item
){
	g_autofree gchar *id = NULL;
	g_autofree gchar *name = NULL;
	gboolean fresh;

	g_return_val_if_fail(LF_IS_TRANSMOG(self), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);

	if (!lf_transmog_is_enabled(self))
		return FALSE;
	id = lf_transmog_get_appearance_id(item);
	if (id == NULL)
		return FALSE;
	fresh = collect_id(self, id, lf_item_get_tier(item));
	if (!fresh) {
		/* a better tier may have been recorded: the account's copy follows */
		return FALSE;
	}
	name = lf_item_get_name(item);
	write_account(self);
	g_signal_emit(self, signals[SIGNAL_UNLOCKED], 0, id, name);
	fire_unlocked(self, item, id, name);
	if (self->announce && self->session != NULL) {
		g_autofree gchar *text = g_strdup_printf(LF_TR("Appearance collected: %s."), name);

		lf_session_post_message(self->session, text);
	}
	emit_changed(self);
	return TRUE;
}

/* a signal of the player's keeping: an item came in */
static void
on_item_added(
	LfItemCollection *items,
	LfItem           *item,
	gpointer          user_data
){
	(void)items;
	lf_transmog_note_item(LF_TRANSMOG(user_data), item);
}

/* collects everything already in the keeping, quietly */
static void
scan_keeping(LfTransmog *self)
{
	LfEntity *player;
	LfItemCollection *items;
	gboolean announce;
	guint i;

	player = player_of(self);
	items = player != NULL ? lf_entity_get_items(player) : NULL;
	if (items == NULL)
		return;
	announce = self->announce;
	self->announce = FALSE;
	for (i = 0; i < lf_item_collection_get_count(items); i++) {
		LfItem *item;
		guint64 uid;

		item = lf_item_collection_get_item(items, i);
		uid = lf_item_get_uid(item);
		if (g_hash_table_contains(self->seen, &uid))
			continue;
		lf_transmog_note_item(self, item);
		g_hash_table_add(self->seen, g_memdup2(&uid, sizeof uid));
	}
	self->announce = announce;
}

void
lf_transmog_sync(LfTransmog *self)
{
	LfEntity *player;
	LfItemCollection *items;

	g_return_if_fail(LF_IS_TRANSMOG(self));

	player = player_of(self);
	items = player != NULL ? lf_entity_get_items(player) : NULL;
	if (items != self->watched) {
		if (self->watched != NULL) {
			if (self->added_id != 0)
				g_signal_handler_disconnect(self->watched, self->added_id);
			g_object_remove_weak_pointer(G_OBJECT(self->watched), (gpointer *)&self->watched);
			self->watched = NULL;
			self->added_id = 0;
		}
		if (items != NULL) {
			self->watched = items;
			g_object_add_weak_pointer(G_OBJECT(items), (gpointer *)&self->watched);
			self->added_id = g_signal_connect(items, "item-added", G_CALLBACK(on_item_added), self);
		}
		g_hash_table_remove_all(self->seen);
	}
	scan_keeping(self);
}

/* =========================================================================
 * The service and the rules
 * ========================================================================= */

gboolean
lf_transmog_service_available(LfTransmog *self)
{
	LfWorld *world;
	gboolean anywhere;
	gint type;

	g_return_val_if_fail(LF_IS_TRANSMOG(self), FALSE);

	if (!lf_transmog_is_enabled(self))
		return FALSE;
	anywhere = FALSE;
	g_object_get(self->config, "transmog-anywhere", &anywhere, NULL);
	if (anywhere)
		return TRUE;
	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	if (world == NULL || !lf_world_get_interior(world, NULL, &type))
		return FALSE;
	return type == LF_BUILDING_TYPE_CLOTHING_STORE || type == LF_BUILDING_TYPE_ARMORER ||
	       type == LF_BUILDING_TYPE_WEAPON_SMITH;
}

LfAppearanceState
lf_transmog_get_item_state(
	LfTransmog *self,
	LfItem     *item
){
	g_autofree gchar *id = NULL;

	g_return_val_if_fail(LF_IS_TRANSMOG(self), LF_APPEARANCE_STATE_NONE);
	g_return_val_if_fail(LF_IS_ITEM(item), LF_APPEARANCE_STATE_NONE);

	if (!lf_transmog_is_enabled(self))
		return LF_APPEARANCE_STATE_NONE;
	id = lf_transmog_get_appearance_id(item);
	if (id == NULL)
		return LF_APPEARANCE_STATE_NONE;
	return lf_transmog_is_collected(self, id) ? LF_APPEARANCE_STATE_COLLECTED
	                                          : LF_APPEARANCE_STATE_NOT_COLLECTED;
}

gchar *
lf_transmog_describe_item(
	LfTransmog *self,
	LfItem     *item
){
	switch (lf_transmog_get_item_state(self, item)) {
	case LF_APPEARANCE_STATE_COLLECTED:
		return g_strdup(LF_TR("Appearance collected"));
	case LF_APPEARANCE_STATE_NOT_COLLECTED:
		return g_strdup(LF_TR("Appearance not collected"));
	default:
		return NULL;
	}
}

gint
lf_transmog_get_cost(
	LfTransmog  *self,
	LfItem      *item,
	const gchar *look
){
	g_autofree gchar *own = NULL;
	gint percent;
	gint64 cost;

	g_return_val_if_fail(LF_IS_TRANSMOG(self), 0);
	g_return_val_if_fail(LF_IS_ITEM(item), 0);

	own = lf_transmog_get_appearance_id(item);
	if (look == NULL || look[0] == '\0' || g_strcmp0(look, own) == 0)
		return 0;
	percent = 10;
	g_object_get(self->config, "transmog-cost-percent", &percent, NULL);
	if (percent <= 0)
		return 0;
	cost = (gint64)lf_item_get_base_value(item) * percent / 100;
	return (gint)CLAMP(cost, (gint64)LF_TRANSMOG_MIN_COST, (gint64)G_MAXINT / 2);
}

gboolean
lf_transmog_can_apply(
	LfTransmog   *self,
	LfItem       *item,
	const gchar  *look,
	GError      **error
){
	g_autofree gchar *own = NULL;
	g_autofree gchar *kind = NULL;
	g_autofree gchar *look_kind = NULL;
	const HiddenLook *hidden;
	LfEquipSlot slot = LF_EQUIP_SLOT_NONE;
	LfEquipSlot look_slot = LF_EQUIP_SLOT_NONE;
	const gchar *shown;

	g_return_val_if_fail(LF_IS_TRANSMOG(self), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!lf_transmog_is_enabled(self)) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, LF_N("Transmogrification is switched off."));
		return FALSE;
	}
	kind = item_slot_kind(item, &slot);
	own = lf_transmog_get_appearance_id(item);
	if (kind == NULL || own == NULL) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, LF_N("This cannot change its look."));
		return FALSE;
	}
	shown = lf_item_get_look(item);

	/* --- the item's own look back --- */
	if (look == NULL || look[0] == '\0' || g_strcmp0(look, own) == 0) {
		if (shown == NULL) {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, LF_N("It already shows its own look."));
			return FALSE;
		}
		return TRUE;
	}
	if (g_strcmp0(look, shown) == 0) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, LF_N("It already shows that look."));
		return FALSE;
	}

	/* --- a hidden look fits the slots it names, whatever the kind --- */
	hidden = hidden_find(look);
	if (hidden != NULL) {
		if (!hidden_fits(hidden, slot)) {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, LF_N("That does not go in this slot."));
			return FALSE;
		}
		return TRUE;
	}

	/* --- a collected look of the same slot and kind --- */
	if (!resolve_id(lf_item_get_templates(item), look, NULL, NULL, NULL, NULL, &look_slot, &look_kind)) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, LF_N("That look is not known."));
		return FALSE;
	}
	if (!lrg_collection_has(self->collection, look)) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, LF_N("You have not collected that look."));
		return FALSE;
	}
	if (look_slot != slot) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, LF_N("That look is for another slot."));
		return FALSE;
	}
	if (g_strcmp0(look_kind, kind) != 0) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		                    LF_N("That look is of another kind (armour weight, weapon type or hands)."));
		return FALSE;
	}
	return TRUE;
}

/* the hook event of a change */
static void
fire_applied(
	LfTransmog  *self,
	LfItem      *item,
	const gchar *previous,
	const gchar *look,
	gint         cost
){
	g_autoptr(LfHookEvent) event = NULL;

	if (self->hooks == NULL)
		return;
	event = lf_hook_event_new(LF_HOOK_TRANSMOG_APPLIED);
	lf_hook_event_set_subject(event, G_OBJECT(item));
	lf_hook_event_set_int(event, "uid", (gint64)lf_item_get_uid(item));
	lf_hook_event_set_string(event, "look", look != NULL ? look : "");
	lf_hook_event_set_string(event, "previous", previous != NULL ? previous : "");
	lf_hook_event_set_int(event, "cost", cost);
	lf_hook_event_set_boolean(event, "hidden", lf_transmog_is_hidden_id(look));
	lf_hook_bus_emit(self->hooks, event);
}

/* sets the look (no checks, no gold) and tells everyone */
static void
set_look(
	LfTransmog  *self,
	LfItem      *item,
	const gchar *look,
	gint         cost
){
	g_autofree gchar *previous = NULL;
	g_autofree gchar *own = NULL;

	previous = g_strdup(lf_item_get_look(item));
	own = lf_transmog_get_appearance_id(item);
	if (look != NULL && (look[0] == '\0' || g_strcmp0(look, own) == 0))
		look = NULL;
	lf_item_set_look(item, look);
	fire_applied(self, item, previous, look, cost);
	g_signal_emit(self, signals[SIGNAL_APPLIED], 0, item, look);
	emit_changed(self);
}

/* whether @item is in the player's keeping (no player: any item) */
static gboolean
is_kept(
	LfTransmog *self,
	LfItem     *item
){
	LfEntity *player;

	player = player_of(self);
	return player == NULL || lf_item_collection_contains(lf_entity_get_items(player), item);
}

gboolean
lf_transmog_apply(
	LfTransmog   *self,
	LfItem       *item,
	const gchar  *look,
	GError      **error
){
	LfEntity *player;
	gint cost;

	g_return_val_if_fail(LF_IS_TRANSMOG(self), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!lf_transmog_can_apply(self, item, look, error))
		return FALSE;
	if (!is_kept(self, item)) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, LF_N("Only what you carry can change its look."));
		return FALSE;
	}
	cost = lf_transmog_get_cost(self, item, look);
	player = player_of(self);
	if (cost > 0) {
		if (player == NULL || lf_entity_get_gold(player) < cost) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, LF_TR("The change costs %d gold."), cost);
			return FALSE;
		}
		lf_entity_set_gold(player, lf_entity_get_gold(player) - cost);
	}
	set_look(self, item, look, cost);
	return TRUE;
}

GPtrArray *
lf_transmog_list_for_item(
	LfTransmog *self,
	LfItem     *item
){
	g_autoptr(GPtrArray) all = NULL;
	g_autofree gchar *kind = NULL;
	g_autofree gchar *own = NULL;
	GPtrArray *rows;
	LfEquipSlot slot = LF_EQUIP_SLOT_NONE;
	guint i;

	g_return_val_if_fail(LF_IS_TRANSMOG(self), NULL);
	g_return_val_if_fail(LF_IS_ITEM(item), NULL);

	rows = g_ptr_array_new_with_free_func((GDestroyNotify)lf_appearance_unref);
	kind = item_slot_kind(item, &slot);
	if (kind == NULL || !lf_transmog_is_enabled(self))
		return rows;
	own = lf_transmog_get_appearance_id(item);
	all = lf_transmog_list(self, slot, LF_APPEARANCE_FILTER_COLLECTED);
	for (i = 0; i < all->len; i++) {
		LfAppearance *row;

		row = (LfAppearance *)g_ptr_array_index(all, i);
		if (g_strcmp0(row->kind, kind) != 0 || g_strcmp0(row->id, own) == 0 ||
		    g_strcmp0(row->id, lf_item_get_look(item)) == 0)
			continue;
		g_ptr_array_add(rows, lf_appearance_ref(row));
	}
	for (i = 0; i < G_N_ELEMENTS(hidden_looks); i++) {
		if (hidden_fits(&hidden_looks[i], slot) && g_strcmp0(hidden_looks[i].id, lf_item_get_look(item)) != 0)
			g_ptr_array_add(rows, appearance_new(self, hidden_looks[i].id, NULL));
	}
	return rows;
}

/* =========================================================================
 * Outfits
 * ========================================================================= */

static Outfit *
find_outfit(
	LfTransmog  *self,
	const gchar *name
){
	guint i;

	for (i = 0; name != NULL && i < self->outfits->len; i++) {
		Outfit *outfit;

		outfit = (Outfit *)g_ptr_array_index(self->outfits, i);
		if (strcmp(outfit->name, name) == 0)
			return outfit;
	}
	return NULL;
}

gboolean
lf_transmog_save_outfit(
	LfTransmog   *self,
	const gchar  *name,
	GError      **error
){
	LfEntity *player;
	LfEquipTable *equipment;
	Outfit *outfit;
	Outfit *old;
	guint slot;

	g_return_val_if_fail(LF_IS_TRANSMOG(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (name == NULL || name[0] == '\0' || strlen(name) > LF_TRANSMOG_OUTFIT_NAME_MAX ||
	    !g_utf8_validate(name, -1, NULL)) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, LF_N("An outfit needs a name of up to 32 letters."));
		return FALSE;
	}
	old = find_outfit(self, name);
	if (old == NULL && self->outfits->len >= LF_TRANSMOG_MAX_OUTFITS) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, LF_N("There are too many outfits saved."));
		return FALSE;
	}
	player = player_of(self);
	equipment = player != NULL ? lf_entity_get_equipment(player) : NULL;
	outfit = outfit_new(name);
	for (slot = 0; equipment != NULL && slot < LF_EQUIP_SLOT_COUNT; slot++) {
		g_autofree gchar *own = NULL;
		LfItem *item;
		gint slot_value;

		item = lf_equip_table_get_item(equipment, (LfEquipSlot)slot);
		own = item != NULL ? lf_transmog_get_appearance_id(item) : NULL;
		if (own == NULL)
			continue;
		slot_value = (gint)slot;
		g_array_append_val(outfit->slots, slot_value);
		g_ptr_array_add(outfit->looks, g_strdup(lf_item_get_look(item) != NULL ? lf_item_get_look(item) : own));
	}
	if (outfit->slots->len == 0) {
		outfit_free(outfit);
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, LF_N("Nothing you wear can be saved in an outfit."));
		return FALSE;
	}
	if (old != NULL)
		g_ptr_array_remove(self->outfits, old);
	g_ptr_array_add(self->outfits, outfit);
	emit_changed(self);
	return TRUE;
}

gboolean
lf_transmog_apply_outfit(
	LfTransmog   *self,
	const gchar  *name,
	guint        *out_applied,
	guint        *out_skipped,
	GError      **error
){
	g_autoptr(GPtrArray) items = NULL;
	g_autoptr(GPtrArray) looks = NULL;
	LfEntity *player;
	LfEquipTable *equipment;
	Outfit *outfit;
	gint64 total;
	guint skipped;
	guint i;

	g_return_val_if_fail(LF_IS_TRANSMOG(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (out_applied != NULL)
		*out_applied = 0;
	if (out_skipped != NULL)
		*out_skipped = 0;
	outfit = find_outfit(self, name);
	if (outfit == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, LF_TR("No outfit is called \"%s\"."),
		            name != NULL ? name : "");
		return FALSE;
	}
	player = player_of(self);
	equipment = player != NULL ? lf_entity_get_equipment(player) : NULL;

	/* --- which items can take their slot's look, and what that costs --- */
	items = g_ptr_array_new();
	looks = g_ptr_array_new();
	total = 0;
	skipped = 0;
	for (i = 0; i < outfit->slots->len; i++) {
		g_autofree gchar *own = NULL;
		const gchar *look;
		LfItem *item;

		item = equipment != NULL ?
		       lf_equip_table_get_item(equipment, (LfEquipSlot)g_array_index(outfit->slots, gint, i)) : NULL;
		look = (const gchar *)g_ptr_array_index(outfit->looks, i);
		own = item != NULL ? lf_transmog_get_appearance_id(item) : NULL;
		if (own == NULL) {
			skipped++;
			continue;
		}
		/* already showing it: neither a cost nor a skip */
		if ((g_strcmp0(look, own) == 0 && lf_item_get_look(item) == NULL) ||
		    g_strcmp0(look, lf_item_get_look(item)) == 0)
			continue;
		if (!lf_transmog_can_apply(self, item, look, NULL)) {
			skipped++;
			continue;
		}
		g_ptr_array_add(items, item);
		g_ptr_array_add(looks, (gpointer)look);
		total += lf_transmog_get_cost(self, item, look);
	}
	if (total > 0 && (player == NULL || (gint64)lf_entity_get_gold(player) < total)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, LF_TR("The outfit costs %d gold."),
		            (gint)MIN(total, (gint64)G_MAXINT));
		return FALSE;
	}

	/* --- pay once, then change them --- */
	if (total > 0)
		lf_entity_set_gold(player, lf_entity_get_gold(player) - (gint)total);
	for (i = 0; i < items->len; i++) {
		LfItem *item;
		const gchar *look;

		item = (LfItem *)g_ptr_array_index(items, i);
		look = (const gchar *)g_ptr_array_index(looks, i);
		set_look(self, item, look, lf_transmog_get_cost(self, item, look));
	}
	if (out_applied != NULL)
		*out_applied = items->len;
	if (out_skipped != NULL)
		*out_skipped = skipped;
	return TRUE;
}

gboolean
lf_transmog_remove_outfit(
	LfTransmog  *self,
	const gchar *name
){
	Outfit *outfit;

	g_return_val_if_fail(LF_IS_TRANSMOG(self), FALSE);

	outfit = find_outfit(self, name);
	if (outfit == NULL)
		return FALSE;
	g_ptr_array_remove(self->outfits, outfit);
	emit_changed(self);
	return TRUE;
}

GStrv
lf_transmog_list_outfits(LfTransmog *self)
{
	GPtrArray *names;
	guint i;

	g_return_val_if_fail(LF_IS_TRANSMOG(self), NULL);

	names = g_ptr_array_new();
	for (i = 0; i < self->outfits->len; i++)
		g_ptr_array_add(names, g_strdup(((Outfit *)g_ptr_array_index(self->outfits, i))->name));
	g_ptr_array_add(names, NULL);
	return (GStrv)g_ptr_array_free(names, FALSE);
}

/* =========================================================================
 * Saving
 * ========================================================================= */

GVariant *
lf_transmog_save_state(LfTransmog *self)
{
	g_autoptr(GPtrArray) ids = NULL;
	GVariantBuilder builder;
	GVariantBuilder tiers;
	GVariantBuilder outfits;
	guint i;
	guint k;

	g_return_val_if_fail(LF_IS_TRANSMOG(self), NULL);

	g_variant_builder_init(&tiers, G_VARIANT_TYPE("a(su)"));
	ids = lrg_collection_get_ids(self->collection, LRG_COLLECTIBLE_KIND_APPEARANCE);
	for (i = 0; i < ids->len; i++) {
		const gchar *id;

		id = (const gchar *)g_ptr_array_index(ids, i);
		g_variant_builder_add(&tiers, "(su)", id, (guint32)tier_of(self, id));
	}
	g_variant_builder_init(&outfits, G_VARIANT_TYPE("a(sa(ss))"));
	for (i = 0; i < self->outfits->len; i++) {
		Outfit *outfit;
		GVariantBuilder looks;

		outfit = (Outfit *)g_ptr_array_index(self->outfits, i);
		g_variant_builder_init(&looks, G_VARIANT_TYPE("a(ss)"));
		for (k = 0; k < outfit->slots->len; k++)
			g_variant_builder_add(&looks, "(ss)",
			                      lf_enum_to_nick(LF_TYPE_EQUIP_SLOT, g_array_index(outfit->slots, gint, k)),
			                      (const gchar *)g_ptr_array_index(outfit->looks, k));
		g_variant_builder_add(&outfits, "(sa(ss))", outfit->name, &looks);
	}
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version", g_variant_new_uint32(LF_TRANSMOG_STATE_VERSION));
	{
		/* (transfer full, not floating): the builder takes its own reference */
		g_autoptr(GVariant) collection = lrg_collection_to_variant(self->collection);

		g_variant_builder_add(&builder, "{sv}", "collection", collection);
	}
	g_variant_builder_add(&builder, "{sv}", "tiers", g_variant_builder_end(&tiers));
	g_variant_builder_add(&builder, "{sv}", "outfits", g_variant_builder_end(&outfits));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* empties the character's part (the account is folded in afterwards) */
static void
clear_collection(LfTransmog *self)
{
	g_clear_object(&self->collection);
	self->collection = lrg_collection_new();
	g_hash_table_remove_all(self->tiers);
	g_ptr_array_set_size(self->outfits, 0);
	g_hash_table_remove_all(self->seen);
}

gboolean
lf_transmog_restore_state(
	LfTransmog  *self,
	GVariant    *state,
	GError     **error
){
	g_autoptr(GVariant) collection_state = NULL;
	g_autoptr(GVariant) tiers_state = NULL;
	g_autoptr(GVariant) outfits_state = NULL;
	g_autoptr(LrgCollection) collection = NULL;
	g_autoptr(GHashTable) tiers = NULL;
	g_autoptr(GPtrArray) outfits = NULL;
	g_autoptr(GError) local = NULL;
	GVariantIter iter;
	GVariantIter *looks;
	const gchar *name;
	const gchar *id;
	const gchar *slot_nick;
	guint32 version;
	guint32 tier;

	g_return_val_if_fail(LF_IS_TRANSMOG(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "transmog state: expected a{sv}, got %s",
		            g_variant_get_type_string(state));
		return FALSE;
	}
	if (!g_variant_lookup(state, "version", "u", &version) || version == 0) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, "transmog state: no version");
		return FALSE;
	}
	if (version > LF_TRANSMOG_STATE_VERSION) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNKNOWN_VERSION, "transmog state: version %u is newer than %u",
		            version, LF_TRANSMOG_STATE_VERSION);
		return FALSE;
	}

	/* --- stage everything before touching the live state --- */
	collection_state = g_variant_lookup_value(state, "collection", G_VARIANT_TYPE(LRG_COLLECTION_VARIANT_TYPE));
	tiers_state = g_variant_lookup_value(state, "tiers", G_VARIANT_TYPE("a(su)"));
	outfits_state = g_variant_lookup_value(state, "outfits", G_VARIANT_TYPE("a(sa(ss))"));
	if (collection_state == NULL || tiers_state == NULL || outfits_state == NULL) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		                    "transmog state: collection, tiers or outfits missing or of the wrong type");
		return FALSE;
	}
	collection = lrg_collection_new_from_variant(collection_state, &local);
	if (collection == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "transmog state: %s", local->message);
		return FALSE;
	}
	tiers = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	g_variant_iter_init(&iter, tiers_state);
	while (g_variant_iter_next(&iter, "(&su)", &id, &tier)) {
		if (lrg_collection_has(collection, id))
			g_hash_table_replace(tiers, g_strdup(id), GUINT_TO_POINTER(MIN(tier, (guint32)LF_ITEM_TIER_COUNT - 1)));
	}
	outfits = g_ptr_array_new_with_free_func(outfit_free);
	g_variant_iter_init(&iter, outfits_state);
	while (g_variant_iter_next(&iter, "(&sa(ss))", &name, &looks)) {
		Outfit *outfit;

		if (name[0] == '\0' || strlen(name) > LF_TRANSMOG_OUTFIT_NAME_MAX || outfits->len >= LF_TRANSMOG_MAX_OUTFITS) {
			g_variant_iter_free(looks);
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "transmog state: bad outfit \"%s\"", name);
			return FALSE;
		}
		outfit = outfit_new(name);
		while (g_variant_iter_next(looks, "(&s&s)", &slot_nick, &id)) {
			gint slot;

			if (!lf_enum_from_nick(LF_TYPE_EQUIP_SLOT, slot_nick, &slot) || slot < 0 || strlen(id) > LOOK_ID_MAX)
				continue;
			g_array_append_val(outfit->slots, slot);
			g_ptr_array_add(outfit->looks, g_strdup(id));
		}
		g_variant_iter_free(looks);
		g_ptr_array_add(outfits, outfit);
	}

	/* --- apply, then fold in the account's file --- */
	g_clear_object(&self->collection);
	self->collection = (LrgCollection *)g_steal_pointer(&collection);
	g_hash_table_unref(self->tiers);
	self->tiers = (GHashTable *)g_steal_pointer(&tiers);
	g_ptr_array_unref(self->outfits);
	self->outfits = (GPtrArray *)g_steal_pointer(&outfits);
	g_hash_table_remove_all(self->seen);
	self->loading = TRUE;
	if (!lf_transmog_load_account(self, &local))
		g_message("transmog: %s", local->message);
	self->loading = FALSE;
	emit_changed(self);
	return TRUE;
}

void
lf_transmog_reset_character(LfTransmog *self)
{
	g_autoptr(GError) error = NULL;

	g_return_if_fail(LF_IS_TRANSMOG(self));

	clear_collection(self);
	self->loading = TRUE;
	if (!lf_transmog_load_account(self, &error))
		g_message("transmog: %s", error->message);
	self->loading = FALSE;
	emit_changed(self);
}

/* =========================================================================
 * The session
 * ========================================================================= */

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	LfTransmog *self;

	(void)event;
	self = LF_TRANSMOG(user_data);
	lf_transmog_reset_character(self);
	self->loaded = FALSE;
	self->announce = FALSE;
	lf_transmog_sync(self);
	self->announce = TRUE;
	return FALSE;
}

/* after every section: a save without the section belongs to a
 * character that never collected anything, not to the one played before */
static gboolean
on_load(
	LfHookEvent *event,
	gpointer     user_data
){
	LfTransmog *self;

	(void)event;
	self = LF_TRANSMOG(user_data);
	if (!self->loaded)
		lf_transmog_reset_character(self);
	self->loaded = FALSE;
	self->announce = FALSE;
	lf_transmog_sync(self);
	self->announce = TRUE;
	return FALSE;
}

static gboolean
on_follow(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_transmog_sync(LF_TRANSMOG(user_data));
	return FALSE;
}

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_transmog_save_state(LF_TRANSMOG(user_data));
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GError) local = NULL;

	(void)error;
	LF_TRANSMOG(user_data)->loaded = TRUE;
	/* a broken section costs the collection, never the character */
	if (!lf_transmog_restore_state(LF_TRANSMOG(user_data), state, &local))
		g_message("transmog: save section skipped: %s", local->message);
	return TRUE;
}

static void
connect_hook(
	LfTransmog  *self,
	LfHookPoint  point,
	LfHookFunc   func,
	gint         priority
){
	guint id;

	id = lf_hook_bus_connect_full(self->hooks, point, TRANSMOG_OWNER, func, self, NULL, priority);
	g_array_append_val(self->hook_ids, id);
}

/*
 * M21 integration (U21.2 -> U21.4): the loot filter's "new appearance"
 * condition asks the session's collection.  The filter belongs to the
 * loot system, which may outlive this object, so it holds a weak
 * pointer box: once the transmog state is gone no appearance is new.
 */
static gboolean
loot_appearance_is_new(
	LfItem   *item,
	gpointer  user_data
){
	LfTransmog *self;

	self = *(LfTransmog **)user_data;
	return self != NULL &&
	       lf_transmog_get_item_state(self, item) == LF_APPEARANCE_STATE_NOT_COLLECTED;
}

static void
loot_appearance_box_free(gpointer data)
{
	LfTransmog **box;

	box = (LfTransmog **)data;
	if (*box != NULL)
		g_object_remove_weak_pointer(G_OBJECT(*box), (gpointer *)box);
	g_free(box);
}

LfTransmog *
lf_transmog_attach(LfSession *session)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	LfTransmog *self;
	LfSaveGame *save;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_transmog_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfTransmog *)g_object_new(LF_TYPE_TRANSMOG, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	self->config = (LfConfig *)g_object_ref(lf_session_get_config(session));
	g_object_set_data_full(G_OBJECT(session), TRANSMOG_DATA_KEY, self, g_object_unref);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		connect_hook(self, LF_HOOK_NEW_GAME, on_new_game, -94);
		connect_hook(self, LF_HOOK_LOAD, on_load, LF_HOOK_PRIORITY_LATE);
		connect_hook(self, LF_HOOK_POST_UPDATE, on_follow, 0);
		/* the ways an item comes into the keeping that announce themselves:
		 * a belt and braces on top of LfItemCollection::item-added */
		connect_hook(self, LF_HOOK_ITEM_BOUGHT, on_follow, LF_HOOK_PRIORITY_EARLY);
		connect_hook(self, LF_HOOK_ITEM_PICKED_UP, on_follow, LF_HOOK_PRIORITY_EARLY);
		connect_hook(self, LF_HOOK_INVENTORY_CHANGED, on_follow, LF_HOOK_PRIORITY_EARLY);
	}
	save = lf_session_get_save_game(session);
	if (save != NULL)
		lf_save_game_register_section(save, LF_TRANSMOG_SAVE_SECTION, LF_SAVE_VERSION_TRANSMOG,
		                              section_save, section_load, g_object_ref(self), g_object_unref);

	/* the account's collection: the active profile's file */
	path = lf_profile_build_data_path(lf_profile_get_active(), LF_TRANSMOG_ACCOUNT_FILE);
	lf_transmog_set_account_file(self, path);
	if (!lf_transmog_load_account(self, &error)) {
		g_autofree gchar *aside = g_strdup_printf("%s.broken", path);

		/* never overwrite what could not be read: it is kept aside */
		g_warning("transmog: %s (kept as %s)", error->message, aside);
		if (g_rename(path, aside) != 0)
			lf_transmog_set_account_file(self, NULL);
	}
	/* the loot filter's new-appearance condition (U21.4) */
	if (lf_session_get_loot(session) != NULL) {
		LfTransmog **box;

		box = g_new0(LfTransmog *, 1);
		*box = self;
		g_object_add_weak_pointer(G_OBJECT(self), (gpointer *)box);
		lf_loot_filter_set_appearance_func(lf_loot_system_get_filter(lf_session_get_loot(session)),
		                                   loot_appearance_is_new, box, loot_appearance_box_free);
	}
	self->announce = TRUE;
	return self;
}

LfTransmog *
lf_transmog_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	return (LfTransmog *)g_object_get_data(G_OBJECT(session), TRANSMOG_DATA_KEY);
}
