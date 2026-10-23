/*
 * lf-item.c - one item instance
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U3.4 (items).  Ports the M3 parts of Daggerfall Unity's
 * DaggerfallUnityItem (SetItem, EffectiveUnitWeightInKg,
 * GetMaterialArmorValue, GetInventoryTextureRecord, UseWorldTexture),
 * ItemBuilder (CreateItem, CreateWeapon, CreateArmor, CreateGoldPieces,
 * ApplyWeaponMaterial, ApplyArmorMaterial, SetItemPropertiesByMaterial,
 * SetVariant, RandomizeArmorVariant) and ItemHelper.ResolveItemLongName
 * (MIT, Copyright (c) 2009-2023 Daggerfall Workshop).  The numbers come
 * from data/tables/item-groups.yaml through the template table; names,
 * weights, prices and condition from the user's FALL.EXE.  See
 * docs/items/items.org.
 */

#include "librefall.h"
#include "items/lf-items-private.h"

#include <math.h>
#include <string.h>

/* one recorded classic enchantment (DFU DaggerfallEnchantment) */
typedef struct {
	gint type;
	gint param;
} Enchantment;

/* one custom enchantment (DFU CustomEnchantment) */
typedef struct {
	gchar *key;
	gchar *param;   /* nullable */
} CustomEnchantment;

struct _LfItem {
	GObject              parent_instance;

	LfItemTemplateTable *templates;      /* owned */
	guint64              uid;
	gint                 template_index;
	LfItemGroup          group;
	gint                 group_index;
	gint                 material;       /* DFU native material, -1 none */
	gint                 condition;
	gint                 max_condition;
	gint                 stack;
	gint                 dye;            /* DFU DyeColors */
	gint                 variant;
	gint                 message;        /* book id, painting seed */
	gint                 value;          /* gold of one item */
	gdouble              weight;         /* kilograms of one item */
	gint                 archive;        /* player (inventory) texture */
	gint                 record;
	GArray              *enchantments;   /* Enchantment */

	/* M5: magic (DFU DaggerfallUnityItem's customMagic, shortName,
	 * enchantmentPoints, poisonType, potionRecipeKey, artifact flag and
	 * index, trappedSoulType, identification, timeEffectsLastRerolled,
	 * timeHealthLeechLastUsed) */
	GArray              *custom;         /* CustomEnchantment */
	gchar               *custom_name;    /* nullable */
	guint64              quest_uid;      /* M7: the quest run it belongs to, 0 none */
	gint                 enchantment_points;
	gint                 poison;         /* LfPoison */
	gint                 potion_recipe;  /* 0 none */
	gint                 artifact;       /* MAGIC.DEF index, -1 none */
	gint                 trapped_soul;   /* mobile id, -1 none */
	gboolean             identified;
	guint32              time_rerolled;
	guint32              time_leech;

	/* M11 (U11.1): tier, affixes, sockets, marks; NULL until the first
	 * gear change (lf-item-gear.c) */
	LfItemGear          *gear;

	/* M21 (U21.2): the appearance id this item is drawn as (transmog),
	 * NULL when it shows its own; stats never follow it */
	gchar               *look;
};

G_DEFINE_FINAL_TYPE(LfItem, lf_item, G_TYPE_OBJECT)

/*
 * The uid counter: unique within the process.  Restored uids push it
 * past themselves so items made after a load never collide with them.
 * Single-threaded like every M3 type; the lock only keeps the counter
 * sane if a tool creates items from a worker.
 */
G_LOCK_DEFINE_STATIC(uid_lock);
static guint64 next_uid = 1;

/* a fresh uid */
static guint64
take_uid(void)
{
	guint64 uid;

	G_LOCK(uid_lock);
	uid = next_uid++;
	G_UNLOCK(uid_lock);
	return uid;
}

/* keeps the counter above @uid */
static void
note_uid(guint64 uid)
{
	G_LOCK(uid_lock);
	if (uid >= next_uid)
		next_uid = uid + 1;
	G_UNLOCK(uid_lock);
}

/* English material names (DFU TextProvider.GetWeapon/ArmorMaterialName) */
static const gchar *const material_names[LF_ITEM_MATERIAL_COUNT] = {
	"Iron", "Steel", "Silver", "Elven", "Dwarven",
	"Mithril", "Adamantium", "Ebony", "Orcish", "Daedric"
};

static void
lf_item_dispose(GObject *object)
{
	g_clear_object(&LF_ITEM(object)->templates);
	G_OBJECT_CLASS(lf_item_parent_class)->dispose(object);
}

static void
custom_enchantment_clear(gpointer data)
{
	CustomEnchantment *e;

	e = (CustomEnchantment *)data;
	g_free(e->key);
	g_free(e->param);
}

static void
lf_item_finalize(GObject *object)
{
	g_array_unref(LF_ITEM(object)->enchantments);
	g_array_unref(LF_ITEM(object)->custom);
	g_free(LF_ITEM(object)->custom_name);
	g_clear_pointer(&LF_ITEM(object)->gear, lf_item_gear_free);
	g_free(LF_ITEM(object)->look);
	G_OBJECT_CLASS(lf_item_parent_class)->finalize(object);
}

static void
lf_item_class_init(LfItemClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_item_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_item_finalize;
}

static void
lf_item_init(LfItem *self)
{
	self->template_index = -1;
	self->group = LF_ITEM_GROUP_NONE;
	self->group_index = -1;
	self->material = LF_ITEM_MATERIAL_NONE;
	self->stack = 1;
	self->dye = LF_ITEM_DYE_UNCHANGED;
	self->enchantments = g_array_new(FALSE, FALSE, sizeof(Enchantment));
	self->custom = g_array_new(FALSE, FALSE, sizeof(CustomEnchantment));
	g_array_set_clear_func(self->custom, custom_enchantment_clear);
	self->poison = LF_POISON_NONE;
	self->artifact = -1;
	self->trapped_soul = -1;
	self->identified = TRUE;
}

guint64
lf_item_get_uid(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), 0);

	return self->uid;
}

/* a restored uid also moves the process counter past it */
void
lf_item_set_uid(
	LfItem  *self,
	guint64  uid
){
	g_return_if_fail(LF_IS_ITEM(self));

	self->uid = uid;
	note_uid(uid);
}

void
lf_item_renew_uid(LfItem *self)
{
	g_return_if_fail(LF_IS_ITEM(self));

	self->uid = take_uid();
}

/* =========================================================================
 * Construction (DFU ItemBuilder)
 * ========================================================================= */

/* the template behind @self (always valid for constructed items) */
static const LfItemTemplate *
template_of(LfItem *self)
{
	return lf_item_template_table_get_template(self->templates, self->template_index);
}

/*
 * create_plain:
 * DFU DaggerfallUnityItem.SetItem: the template's values, full
 * condition, one item, no material, a new uid.
 */
/* M11 (U11.3): a custom template to build instead of the group's, -1 none */
static gint custom_template = -1;

static LfItem *
create_plain(
	LfItemTemplateTable  *templates,
	LfItemGroup           group,
	gint                  group_index,
	GError              **error
){
	const LfItemTemplate *template;
	LfItem *self;
	gint template_index;

	template_index = lf_item_template_table_lookup(templates, group, group_index);
	/* a custom template shares its base's group index (lf_item_new_custom()) */
	if (custom_template >= 0)
		template_index = custom_template;
	template = lf_item_template_table_get_template(templates, template_index);
	if (template == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "no item template for group %s index %d",
		            lf_enum_to_nick(LF_TYPE_ITEM_GROUP, (gint)group) != NULL ?
		            lf_enum_to_nick(LF_TYPE_ITEM_GROUP, (gint)group) : "?", group_index);
		return NULL;
	}

	self = (LfItem *)g_object_new(LF_TYPE_ITEM, NULL);
	self->templates = (LfItemTemplateTable *)g_object_ref(templates);
	self->uid = take_uid();
	self->template_index = template_index;
	self->group = group;
	self->group_index = group_index;
	self->condition = template->hit_points;
	self->max_condition = template->hit_points;
	self->value = template->base_price;
	self->weight = template->base_weight;
	self->archive = template->player_texture_archive;
	self->record = template->player_texture_record;
	return self;
}

/* DFU ItemBuilder.SetItemPropertiesByMaterial for weapon material @material */
static void
apply_material_properties(
	LfItem *self,
	gint    material
){
	LfItemMaterialRules rules;
	gint quarter_kgs;
	gfloat material_quarter_kgs;

	if (!lf_item_template_table_get_material_rules(self->templates, material, &rules))
		return;
	self->value *= 3 * rules.value;
	quarter_kgs = (gint)(self->weight * 4.0);
	material_quarter_kgs = (gfloat)(quarter_kgs * rules.weight) / 4.0f;
	/* Unity's Mathf.Round rounds halves to even, as rint() does */
	self->weight = (gdouble)rintf(material_quarter_kgs) / 4.0;
	self->max_condition = self->max_condition * rules.condition / 4;
	self->condition = self->max_condition;
}

/* DFU ItemHelper.GetWeaponDyeColor / GetArmorDyeColor for a 0 .. 9 material */
static gint
metal_dye(gint material)
{
	if (material == 0)
		return 15;
	if (material == 1)
		return 16;
	return 16 + material;
}

/* DFU ItemBuilder.ApplyWeaponMaterial; FALSE for an unknown material */
static gboolean
apply_weapon_material(
	LfItem   *self,
	gint      material,
	gboolean  female
){
	if (material < 0 || material >= LF_ITEM_MATERIAL_COUNT)
		return FALSE;
	self->material = material;
	apply_material_properties(self, material);
	self->dye = metal_dye(material);
	if (female)
		self->archive += lf_item_template_table_get_weapon_female_offset(self->templates);
	return TRUE;
}

/* DFU ItemBuilder.ApplyArmorMaterial; FALSE for an unknown material */
static gboolean
apply_armor_material(
	LfItem *self,
	gint    material
){
	gint plate;

	if (material == LF_ITEM_ARMOR_LEATHER) {
		/* Erisceres' formula; the halving is an integer division in DFU */
		self->weight = (gdouble)(((gint)(self->weight * 4.0)) / 2) / 4.0;
		self->dye = LF_ITEM_DYE_UNCHANGED;
	} else if (material == LF_ITEM_ARMOR_CHAIN || material == LF_ITEM_ARMOR_CHAIN2) {
		/* only plain chain doubles its price, as in DFU */
		if (material == LF_ITEM_ARMOR_CHAIN)
			self->value *= 2;
		self->dye = LF_ITEM_DYE_UNCHANGED;
	} else {
		plate = material - LF_ITEM_ARMOR_PLATE_BASE;
		if (plate < 0 || plate >= LF_ITEM_MATERIAL_COUNT)
			return FALSE;
		apply_material_properties(self, plate);
		self->dye = metal_dye(plate);
	}
	self->material = material;
	return TRUE;
}

/*
 * lf_item_new_with_gender:
 * Weapons get their material (arrows none), armor its material, the
 * gender's archive and the body morphology, clothing the body
 * morphology; everything else is a plain item.
 */
LfItem *
lf_item_new_with_gender(
	LfItemTemplateTable  *templates,
	LfItemGroup           group,
	gint                  group_index,
	gint                  material,
	gboolean              female,
	GError              **error
){
	g_autoptr(LfItem) self = NULL;

	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	self = create_plain(templates, group, group_index, error);
	if (self == NULL)
		return NULL;

	switch (group) {
	case LF_ITEM_GROUP_WEAPONS:
		if (self->template_index == LF_ITEM_TEMPLATE_ARROW) {
			/* arrows: no material, no condition (classic does the same) */
			self->condition = 0;
			break;
		}
		if (!apply_weapon_material(self, material, female)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "unknown weapon material %d", material);
			return NULL;
		}
		break;
	case LF_ITEM_GROUP_ARMOR:
		self->archive = lf_item_template_table_get_armor_archive(templates, female) +
		                lf_item_template_table_get_body_morphology(templates);
		if (!apply_armor_material(self, material)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "unknown armor material %d", material);
			return NULL;
		}
		lf_item_set_variant(self, 0);
		break;
	case LF_ITEM_GROUP_MENS_CLOTHING:
	case LF_ITEM_GROUP_WOMENS_CLOTHING:
		/* ItemBuilder.CreateMensClothing: body morphology, blue dye */
		self->archive += lf_item_template_table_get_body_morphology(templates);
		self->dye = 0;
		break;
	default:
		break;
	}
	return (LfItem *)g_steal_pointer(&self);
}

/*
 * lf_item_new_custom:
 * M11 (U11.3): the item of a custom template is built as its base would
 * be (the same group, group index, material rules), from the custom
 * template's own name, weight, price and hit points.
 */
LfItem *
lf_item_new_custom(
	LfItemTemplateTable  *templates,
	gint                  template_index,
	gint                  material,
	gboolean              female,
	GError              **error
){
	LfItem *item;
	LfItemGroup group;
	gint group_index;

	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (!lf_item_template_table_is_custom(templates, template_index)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "template %d is not a custom template", template_index);
		return NULL;
	}
	group = lf_item_template_table_get_group(templates, template_index, &group_index);
	custom_template = template_index;
	item = lf_item_new_with_gender(templates, group, group_index, material, female, error);
	custom_template = -1;
	return item;
}

LfItem *
lf_item_new(
	LfItemTemplateTable  *templates,
	LfItemGroup           group,
	gint                  group_index,
	GError              **error
){
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	return create_plain(templates, group, group_index, error);
}

/* DFU ItemBuilder.CreateGoldPieces: one stack, worth one gold per piece */
LfItem *
lf_item_new_gold(
	LfItemTemplateTable *templates,
	gint                 amount
){
	LfItem *self;

	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	g_return_val_if_fail(amount > 0, NULL);

	self = create_plain(templates, LF_ITEM_GROUP_CURRENCY, 0, NULL);
	if (self == NULL)
		return NULL;
	self->stack = amount;
	self->value = 1;
	return self;
}

LfItem *
lf_item_new_weapon(
	LfItemTemplateTable  *templates,
	gint                  group_index,
	gint                  material,
	GError              **error
){
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	return lf_item_new_with_gender(templates, LF_ITEM_GROUP_WEAPONS, group_index, material,
	                               FALSE, error);
}

LfItem *
lf_item_new_armor(
	LfItemTemplateTable  *templates,
	gint                  group_index,
	gint                  material,
	GError              **error
){
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	return lf_item_new_with_gender(templates, LF_ITEM_GROUP_ARMOR, group_index, material,
	                               FALSE, error);
}

/* =========================================================================
 * Variants (DFU ItemBuilder.SetVariant / RandomizeArmorVariant)
 * ========================================================================= */

gint
lf_item_get_variant(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), 0);

	return self->variant;
}

/* armor shapes depend on the material family; out of range is ignored */
void
lf_item_set_variant(
	LfItem *self,
	gint    variant
){
	const LfItemTemplate *template;
	gboolean leather;
	gboolean chain;

	g_return_if_fail(LF_IS_ITEM(self));

	template = template_of(self);
	if (template == NULL || variant < 0 || variant >= (gint)template->variants)
		return;

	leather = self->material == LF_ITEM_ARMOR_LEATHER;
	chain = self->material == LF_ITEM_ARMOR_CHAIN || self->material == LF_ITEM_ARMOR_CHAIN2;
	if (self->group == LF_ITEM_GROUP_ARMOR) {
		switch (self->template_index) {
		case LF_ITEM_TEMPLATE_CUIRASS:
		case LF_ITEM_TEMPLATE_LEFT_PAULDRON:
		case LF_ITEM_TEMPLATE_RIGHT_PAULDRON:
			variant = leather ? 0 : chain ? 4 : CLAMP(variant, 1, 3);
			break;
		case LF_ITEM_TEMPLATE_GREAVES:
			variant = leather ? CLAMP(variant, 0, 1) : chain ? 6 : CLAMP(variant, 2, 5);
			break;
		case LF_ITEM_TEMPLATE_GAUNTLETS:
			variant = leather ? 0 : 1;
			break;
		case LF_ITEM_TEMPLATE_BOOTS:
			variant = leather ? 0 : CLAMP(variant, 1, 2);
			break;
		default:
			break;
		}
	}

	/* DFU CurrentVariant setter: clamp to the template's variants */
	self->variant = CLAMP(variant, 0, MAX((gint)template->variants - 1, 0));
}

void
lf_item_randomize_armor_variant(
	LfItem   *self,
	LfRandom *random
){
	const LfItemTemplate *template;
	gboolean plate;
	gint variant;

	g_return_if_fail(LF_IS_ITEM(self));
	g_return_if_fail(LF_IS_RANDOM(random));

	template = template_of(self);
	if (template == NULL || self->group != LF_ITEM_GROUP_ARMOR)
		return;

	plate = self->material >= LF_ITEM_ARMOR_PLATE_BASE;
	variant = 0;
	switch (self->template_index) {
	case LF_ITEM_TEMPLATE_CUIRASS:
		if (plate)
			variant = lf_random_range(random, 1, 4);
		break;
	case LF_ITEM_TEMPLATE_GREAVES:
		if (self->material == LF_ITEM_ARMOR_LEATHER)
			variant = lf_random_range(random, 0, 2);
		else if (plate)
			variant = lf_random_range(random, 2, 6);
		break;
	case LF_ITEM_TEMPLATE_LEFT_PAULDRON:
	case LF_ITEM_TEMPLATE_RIGHT_PAULDRON:
		if (plate)
			variant = lf_random_range(random, 1, 4);
		break;
	case LF_ITEM_TEMPLATE_BOOTS:
		if (plate)
			variant = lf_random_range(random, 1, 3);
		break;
	case LF_ITEM_TEMPLATE_HELM:
		variant = lf_random_range(random, 0, (gint)template->variants);
		break;
	default:
		break;
	}
	lf_item_set_variant(self, variant);
}

gint
lf_item_get_dye(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), LF_ITEM_DYE_UNCHANGED);

	return self->dye;
}

void
lf_item_set_dye(
	LfItem *self,
	gint    dye
){
	g_return_if_fail(LF_IS_ITEM(self));

	self->dye = dye;
}

gint
lf_item_get_message(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), 0);

	return self->message;
}

void
lf_item_set_message(
	LfItem *self,
	gint    message
){
	g_return_if_fail(LF_IS_ITEM(self));

	self->message = message;
}

void
lf_item_set_value(
	LfItem *self,
	gint    value
){
	g_return_if_fail(LF_IS_ITEM(self));

	self->value = MAX(value, 0);
}

/* =========================================================================
 * Getters
 * ========================================================================= */

LfItemTemplateTable *
lf_item_get_templates(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), NULL);

	return self->templates;
}

gint
lf_item_get_template_index(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), -1);

	return self->template_index;
}

LfItemGroup
lf_item_get_group(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), LF_ITEM_GROUP_NONE);

	return self->group;
}

gint
lf_item_get_group_index(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), -1);

	return self->group_index;
}

/* helms and shields hide their material, as classic does */
static gboolean
armor_shows_material(LfItem *self)
{
	if (self->material < 0)
		return FALSE;
	if (self->template_index == LF_ITEM_TEMPLATE_HELM || lf_item_is_shield(self))
		return FALSE;
	return TRUE;
}

/* the material name of an armor material, NULL for none */
static const gchar *
armor_material_name(gint material)
{
	if (material == LF_ITEM_ARMOR_LEATHER)
		return "Leather";
	if (material == LF_ITEM_ARMOR_CHAIN || material == LF_ITEM_ARMOR_CHAIN2)
		return "Chain";
	material -= LF_ITEM_ARMOR_PLATE_BASE;
	if (material < 0 || material >= LF_ITEM_MATERIAL_COUNT)
		return NULL;
	return material_names[material];
}

/*
 * lf_item_get_name:
 * DFU ItemHelper.ResolveItemLongName for the parts M3 has: the template
 * name from FALL.EXE, the weapon or armor material in front, northern
 * and southern plant variants, the piece count in front of gold.  M5:
 * an unidentified magic item shows only its template name (DFU
 * ResolveItemName); identified ones and artifacts their own name.
 */
gchar *
lf_item_get_name(LfItem *self)
{
	const LfItemTemplate *template;
	const gchar *base;
	const gchar *material;

	g_return_val_if_fail(LF_IS_ITEM(self), NULL);

	template = template_of(self);
	base = template != NULL && template->name != NULL ? template->name : "";

	/* M5: unidentified magic items hide their name and material */
	if (!self->identified && self->artifact < 0)
		return g_strdup(base);
	/* M5: magic items and enchanted items carry their own name */
	if (self->custom_name != NULL && self->custom_name[0] != '\0')
		return g_strdup(self->custom_name);

	if (self->group == LF_ITEM_GROUP_CURRENCY)
		return g_strdup_printf("%d %s", self->stack, base);
	if (self->group == LF_ITEM_GROUP_PLANT_INGREDIENTS1 && self->template_index < 18)
		return g_strdup_printf("%s (northern)", base);
	if (self->group == LF_ITEM_GROUP_PLANT_INGREDIENTS2 && self->template_index < 18)
		return g_strdup_printf("%s (southern)", base);
	if (self->group == LF_ITEM_GROUP_WEAPONS && self->template_index != LF_ITEM_TEMPLATE_ARROW &&
	    self->material >= 0 && self->material < LF_ITEM_MATERIAL_COUNT)
		return g_strdup_printf("%s %s", material_names[self->material], base);
	if (self->group == LF_ITEM_GROUP_ARMOR && armor_shows_material(self)) {
		material = armor_material_name(self->material);
		if (material != NULL)
			return g_strdup_printf("%s %s", material, base);
	}
	return g_strdup(base);
}

gint
lf_item_get_material(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), -1);

	return self->material;
}

/* DFU EffectiveUnitWeightInKg: carts, horses, arrows and maps weigh nothing */
gdouble
lf_item_get_unit_weight(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), 0.0);

	if (lf_item_template_table_has_no_encumbrance(self->templates, self->template_index))
		return 0.0;
	return self->weight;
}

/* M5 (U5.2c): the weight enchantments set the raw weight of one item */
void
lf_item_set_unit_weight(
	LfItem  *self,
	gdouble  weight
){
	g_return_if_fail(LF_IS_ITEM(self));
	g_return_if_fail(isfinite(weight) && weight >= 0.0);

	self->weight = weight;
}

gdouble
lf_item_get_weight(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), 0.0);

	return lf_item_get_unit_weight(self) * (gdouble)self->stack;
}

gint
lf_item_get_value(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), 0);

	return self->value;
}

gint
lf_item_get_condition(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), 0);

	return self->condition;
}

gint
lf_item_get_max_condition(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), 0);

	return self->max_condition;
}

void
lf_item_set_condition(
	LfItem *self,
	gint    condition
){
	g_return_if_fail(LF_IS_ITEM(self));

	self->condition = CLAMP(condition, 0, MAX(self->max_condition, 0));
}

gint
lf_item_get_stack_count(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), 1);

	return self->stack;
}

void
lf_item_set_stack_count(
	LfItem *self,
	gint    count
){
	g_return_if_fail(LF_IS_ITEM(self));

	self->stack = MAX(count, 1);
}

LfEquipSlot
lf_item_get_equip_slot(LfItem *self)
{
	LfEquipSlot slot;

	g_return_val_if_fail(LF_IS_ITEM(self), LF_EQUIP_SLOT_NONE);

	if (!lf_item_template_table_get_equip_rule(self->templates, self->group, self->group_index,
	                                           &slot, NULL, NULL))
		return LF_EQUIP_SLOT_NONE;
	return slot;
}

/* the animation set; enchanted weapons use the magic variant (the next value) */
LfWeaponType
lf_item_get_weapon_type(LfItem *self)
{
	LfWeaponType type;

	g_return_val_if_fail(LF_IS_ITEM(self), LF_WEAPON_TYPE_NONE);

	if (self->group != LF_ITEM_GROUP_WEAPONS)
		return LF_WEAPON_TYPE_NONE;
	type = lf_item_template_table_get_weapon_type(self->templates, self->template_index);
	if (!lf_item_is_enchanted(self))
		return type;
	switch (type) {
	case LF_WEAPON_TYPE_LONG_BLADE:
	case LF_WEAPON_TYPE_STAFF:
	case LF_WEAPON_TYPE_DAGGER:
	case LF_WEAPON_TYPE_MACE:
	case LF_WEAPON_TYPE_FLAIL:
	case LF_WEAPON_TYPE_WARHAMMER:
	case LF_WEAPON_TYPE_BATTLEAXE:
		return (LfWeaponType)(type + 1);
	default:
		return type;
	}
}

gboolean
lf_item_is_weapon(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), FALSE);

	return self->group == LF_ITEM_GROUP_WEAPONS;
}

gboolean
lf_item_is_two_handed(LfItem *self)
{
	LfItemHands hands;

	g_return_val_if_fail(LF_IS_ITEM(self), FALSE);

	if (self->group != LF_ITEM_GROUP_WEAPONS ||
	    !lf_item_template_table_get_equip_rule(self->templates, self->group, self->group_index,
	                                           NULL, NULL, &hands))
		return FALSE;
	return hands == LF_ITEM_HANDS_BOTH;
}

gboolean
lf_item_is_shield(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), FALSE);

	return self->group == LF_ITEM_GROUP_ARMOR &&
	       lf_item_template_table_get_shield(self->templates, self->template_index, NULL, NULL);
}

/*
 * lf_item_get_armor_value:
 * DFU GetMaterialArmorValue: shields their fixed bonus, armor by
 * material (leather 3, chain 6, plate by metal); shoes and boots are
 * leather.
 */
static gint base_armor_value(LfItem *self);

gint
lf_item_get_armor_value(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), 0);

	if (!lf_item_template_table_is_armor_piece(self->templates, self->group, self->template_index))
		return 0;
	/* M11: armour affixes add to the piece's own armour */
	if (self->gear != NULL && self->gear->affixes->len > 0)
		return MAX(0, base_armor_value(self) + lf_item_get_affix_total(self, LF_AFFIX_KIND_ARMOR, -1));
	return base_armor_value(self);
}

/* the piece's armour from its material or shield (DFU) */
static gint
base_armor_value(LfItem *self)
{
	LfItemMaterialRules rules;
	gint leather;
	gint chain;
	gint shield;

	if (self->group == LF_ITEM_GROUP_ARMOR &&
	    lf_item_template_table_get_shield(self->templates, self->template_index, &shield, NULL))
		return shield;

	lf_item_template_table_get_soft_armor(self->templates, &leather, &chain);
	if (self->material == LF_ITEM_ARMOR_LEATHER || self->material == LF_ITEM_MATERIAL_NONE)
		return leather;
	if (self->material == LF_ITEM_ARMOR_CHAIN || self->material == LF_ITEM_ARMOR_CHAIN2)
		return chain;
	if (lf_item_template_table_get_material_rules(self->templates,
	                                              self->material - LF_ITEM_ARMOR_PLATE_BASE, &rules))
		return rules.plate_armor;
	return 0;
}

/*
 * lf_item_get_inventory_texture:
 * DFU GetInventoryTextureArchive/Record: some groups show their world
 * image; items with variants count from the template's first record
 * (cloaks skip their interior image).  M5: a potion shows its recipe's
 * image and an artifact its MAGIC.DEF image, both kept as the item's own
 * archive and record (DFU sets the item's world texture for potions and
 * returns the artifact's player texture before the variants).
 */
void
lf_item_get_inventory_texture(
	LfItem *self,
	gint   *out_archive,
	gint   *out_record
){
	const LfItemTemplate *template;
	gint archive;
	gint record;

	g_return_if_fail(LF_IS_ITEM(self));

	template = template_of(self);
	archive = self->archive;
	record = self->record;
	if (self->potion_recipe != 0 && self->group != LF_ITEM_GROUP_MISC_ITEMS) {
		/* a potion's own image (TEXTURE.205, the recipe's record) */
	} else if (self->artifact >= 0) {
		/* the artifact's image */
	} else if (template != NULL) {
		if (lf_item_template_table_uses_world_texture(self->templates, self->group,
		                                              self->template_index)) {
			archive = template->world_texture_archive;
			record = template->world_texture_record;
		} else if (template->variants > 0) {
			record = template->player_texture_record + self->variant;
			if (lf_item_template_table_is_cloak(self->templates, self->template_index))
				record++;
		}
	}
	if (out_archive != NULL)
		*out_archive = archive;
	if (out_record != NULL)
		*out_record = record;
}

/*
 * lf_item_is_stackable_with:
 * DFU ItemCollection.FindExistingStack: the same template, group,
 * material and message, nothing enchanted, and FormulaHelper.
 * IsItemStackable for both.
 */
gboolean
lf_item_is_stackable_with(
	LfItem *self,
	LfItem *other
){
	g_return_val_if_fail(LF_IS_ITEM(self), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(other), FALSE);

	if (self == other)
		return FALSE;
	if (self->template_index != other->template_index || self->group != other->group ||
	    self->group_index != other->group_index || self->material != other->material ||
	    self->message != other->message)
		return FALSE;
	if (lf_item_is_enchanted(self) || lf_item_is_enchanted(other))
		return FALSE;
	/* M11: rolled gear never stacks */
	if (self->gear != NULL || other->gear != NULL)
		return FALSE;
	/* M21: nor do two items drawn as different looks */
	if (g_strcmp0(self->look, other->look) != 0)
		return FALSE;
	/* M7: quest items never stack (DFU IsStackable: IsQuestItem) */
	if (self->quest_uid != 0 || other->quest_uid != 0)
		return FALSE;
	/* M5: potions of different recipes or poisoned items never stack */
	if (self->potion_recipe != other->potion_recipe || self->poison != other->poison)
		return FALSE;
	/* M7: a name only parts items of different names (copies of one book
	 * title stack, as in DFU) */
	if (g_strcmp0(self->custom_name, other->custom_name) != 0)
		return FALSE;
	return lf_formulas_is_item_stackable(self) && lf_formulas_is_item_stackable(other);
}

/* =========================================================================
 * Enchantment placeholder (M5 applies them)
 * ========================================================================= */

gboolean
lf_item_is_enchanted(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), FALSE);

	return self->enchantments->len > 0 || self->custom->len > 0;
}

guint
lf_item_get_enchantment_count(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), 0);

	return self->enchantments->len;
}

gboolean
lf_item_get_enchantment(
	LfItem *self,
	guint   index,
	gint   *out_type,
	gint   *out_param
){
	const Enchantment *enchantment;

	g_return_val_if_fail(LF_IS_ITEM(self), FALSE);

	if (index >= self->enchantments->len)
		return FALSE;
	enchantment = &g_array_index(self->enchantments, Enchantment, index);
	if (out_type != NULL)
		*out_type = enchantment->type;
	if (out_param != NULL)
		*out_param = enchantment->param;
	return TRUE;
}

void
lf_item_add_enchantment(
	LfItem *self,
	gint    type,
	gint    param
){
	Enchantment enchantment;

	g_return_if_fail(LF_IS_ITEM(self));
	g_return_if_fail(type >= 0);

	enchantment.type = type;
	enchantment.param = param;
	g_array_append_val(self->enchantments, enchantment);
}

/* =========================================================================
 * State
 * ========================================================================= */

/* M5: the magic fields as an a{sv} (absent in older saves) */
static GVariant *
magic_save_state(LfItem *self)
{
	GVariantBuilder builder;
	GVariantBuilder custom;
	guint i;

	g_variant_builder_init(&custom, G_VARIANT_TYPE("a(ss)"));
	for (i = 0; i < self->custom->len; i++) {
		const CustomEnchantment *e;

		e = &g_array_index(self->custom, CustomEnchantment, i);
		g_variant_builder_add(&custom, "(ss)", e->key, e->param != NULL ? e->param : "");
	}
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "custom", g_variant_builder_end(&custom));
	g_variant_builder_add(&builder, "{sv}", "name",
	                      g_variant_new_string(self->custom_name != NULL ? self->custom_name : ""));
	g_variant_builder_add(&builder, "{sv}", "enchantment-points",
	                      g_variant_new_int32(self->enchantment_points));
	g_variant_builder_add(&builder, "{sv}", "poison", g_variant_new_int32(self->poison));
	g_variant_builder_add(&builder, "{sv}", "potion-recipe", g_variant_new_int32(self->potion_recipe));
	g_variant_builder_add(&builder, "{sv}", "artifact", g_variant_new_int32(self->artifact));
	g_variant_builder_add(&builder, "{sv}", "trapped-soul", g_variant_new_int32(self->trapped_soul));
	g_variant_builder_add(&builder, "{sv}", "identified", g_variant_new_boolean(self->identified));
	g_variant_builder_add(&builder, "{sv}", "time-rerolled", g_variant_new_uint32(self->time_rerolled));
	g_variant_builder_add(&builder, "{sv}", "time-leech", g_variant_new_uint32(self->time_leech));
	if (self->quest_uid != 0)
		g_variant_builder_add(&builder, "{sv}", "quest-uid", g_variant_new_uint64(self->quest_uid));
	return g_variant_builder_end(&builder);
}

/* M5: reads the magic fields back; missing fields keep their defaults */
static void
magic_restore_state(
	LfItem   *self,
	GVariant *magic
){
	g_autoptr(GVariant) custom = NULL;
	const gchar *name;
	GVariantIter iter;
	const gchar *key;
	const gchar *param;

	custom = g_variant_lookup_value(magic, "custom", G_VARIANT_TYPE("a(ss)"));
	if (custom != NULL) {
		g_variant_iter_init(&iter, custom);
		while (g_variant_iter_next(&iter, "(&s&s)", &key, &param))
			lf_item_add_custom_enchantment(self, key, param[0] != '\0' ? param : NULL);
	}
	if (g_variant_lookup(magic, "name", "&s", &name) && name[0] != '\0')
		lf_item_set_custom_name(self, name);
	(void)g_variant_lookup(magic, "enchantment-points", "i", &self->enchantment_points);
	(void)g_variant_lookup(magic, "poison", "i", &self->poison);
	(void)g_variant_lookup(magic, "potion-recipe", "i", &self->potion_recipe);
	(void)g_variant_lookup(magic, "artifact", "i", &self->artifact);
	(void)g_variant_lookup(magic, "trapped-soul", "i", &self->trapped_soul);
	(void)g_variant_lookup(magic, "identified", "b", &self->identified);
	(void)g_variant_lookup(magic, "time-rerolled", "u", &self->time_rerolled);
	(void)g_variant_lookup(magic, "time-leech", "u", &self->time_leech);
	(void)g_variant_lookup(magic, "quest-uid", "t", &self->quest_uid);
}

GVariant *
lf_item_save_state(LfItem *self)
{
	GVariantBuilder builder;
	GVariantBuilder enchantments;
	guint i;

	g_return_val_if_fail(LF_IS_ITEM(self), NULL);

	g_variant_builder_init(&enchantments, G_VARIANT_TYPE("a(ii)"));
	for (i = 0; i < self->enchantments->len; i++) {
		const Enchantment *e;

		e = &g_array_index(self->enchantments, Enchantment, i);
		g_variant_builder_add(&enchantments, "(ii)", e->type, e->param);
	}

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "uid", g_variant_new_uint64(self->uid));
	g_variant_builder_add(&builder, "{sv}", "template", g_variant_new_int32(self->template_index));
	g_variant_builder_add(&builder, "{sv}", "group", g_variant_new_int32((gint32)self->group));
	g_variant_builder_add(&builder, "{sv}", "group-index", g_variant_new_int32(self->group_index));
	g_variant_builder_add(&builder, "{sv}", "material", g_variant_new_int32(self->material));
	g_variant_builder_add(&builder, "{sv}", "condition", g_variant_new_int32(self->condition));
	g_variant_builder_add(&builder, "{sv}", "max-condition", g_variant_new_int32(self->max_condition));
	g_variant_builder_add(&builder, "{sv}", "stack", g_variant_new_int32(self->stack));
	g_variant_builder_add(&builder, "{sv}", "dye", g_variant_new_int32(self->dye));
	g_variant_builder_add(&builder, "{sv}", "variant", g_variant_new_int32(self->variant));
	g_variant_builder_add(&builder, "{sv}", "message", g_variant_new_int32(self->message));
	g_variant_builder_add(&builder, "{sv}", "value", g_variant_new_int32(self->value));
	g_variant_builder_add(&builder, "{sv}", "weight", g_variant_new_double(self->weight));
	g_variant_builder_add(&builder, "{sv}", "archive", g_variant_new_int32(self->archive));
	g_variant_builder_add(&builder, "{sv}", "record", g_variant_new_int32(self->record));
	g_variant_builder_add(&builder, "{sv}", "enchantments", g_variant_builder_end(&enchantments));
	g_variant_builder_add(&builder, "{sv}", "magic", magic_save_state(self));
	/* M11: the layout version and the gear part (absent: never rolled) */
	g_variant_builder_add(&builder, "{sv}", "version", g_variant_new_uint32(LF_ITEM_STATE_VERSION));
	if (self->gear != NULL)
		g_variant_builder_add(&builder, "{sv}", "gear", lf_item_gear_save_state(self));
	/* M21: the transmogrified look (absent: the item shows its own) */
	if (self->look != NULL)
		g_variant_builder_add(&builder, "{sv}", "look", g_variant_new_string(self->look));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* reads a required `i` field of an item state */
static gboolean
state_int(
	GVariant     *state,
	const gchar  *key,
	gint         *out,
	GError      **error
){
	if (!g_variant_lookup(state, key, "i", out)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "item state: \"%s\" is missing or not an int32", key);
		return FALSE;
	}
	return TRUE;
}

/*
 * lf_item_new_from_state:
 * Every field is checked before the item exists: the template must
 * exist at that group and group index, counts must be sane.
 */
LfItem *
lf_item_new_from_state(
	LfItemTemplateTable  *templates,
	GVariant             *state,
	GError              **error
){
	g_autoptr(GVariant) enchantments = NULL;
	g_autoptr(GVariant) gear = NULL;
	LfItem *self;
	guint state_version;
	guint64 uid;
	gint template_index;
	gint group;
	gint group_index;
	gint material;
	gint condition;
	gint max_condition;
	gint stack;
	gint dye;
	gint variant;
	gint message;
	gint value;
	gint archive;
	gint record;
	gdouble weight;
	GVariantIter iter;
	gint e_type;
	gint e_param;

	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	g_return_val_if_fail(state != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	/* --- validate --- */
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "item state: expected a{sv}, got %s", g_variant_get_type_string(state));
		return NULL;
	}
	if (!g_variant_lookup(state, "uid", "t", &uid) || uid == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "item state: no uid");
		return NULL;
	}
	if (!state_int(state, "template", &template_index, error) ||
	    !state_int(state, "group", &group, error) ||
	    !state_int(state, "group-index", &group_index, error) ||
	    !state_int(state, "material", &material, error) ||
	    !state_int(state, "condition", &condition, error) ||
	    !state_int(state, "max-condition", &max_condition, error) ||
	    !state_int(state, "stack", &stack, error) ||
	    !state_int(state, "dye", &dye, error) ||
	    !state_int(state, "variant", &variant, error) ||
	    !state_int(state, "message", &message, error) ||
	    !state_int(state, "value", &value, error) ||
	    !state_int(state, "archive", &archive, error) ||
	    !state_int(state, "record", &record, error))
		return NULL;
	if (!g_variant_lookup(state, "weight", "d", &weight) || !isfinite(weight) || weight < 0.0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "item state: bad weight");
		return NULL;
	}
	/* pack-close: a mod's template (DET Harvestable Crops' Cherries ..)
	 * whose pack is not installed now: the item is its base, the classic
	 * template at its group index, with the base's own numbers and
	 * picture (docs/items/harvesting.org, "Custom ingredients") */
	if (template_index >= LF_ITEMS_FILE_ITEM_COUNT &&
	    lf_item_template_table_get_group(templates, template_index, NULL) == LF_ITEM_GROUP_NONE &&
	    lf_item_template_table_lookup(templates, (LfItemGroup)group, group_index) >= 0) {
		const LfItemTemplate *base;
		gint was;

		was = template_index;
		template_index = lf_item_template_table_lookup(templates, (LfItemGroup)group, group_index);
		base = lf_item_template_table_get_template(templates, template_index);
		g_message("item state: template %d is not registered (its pack is not installed); the item "
		          "loads as its base, template %d (%s)", was, template_index,
		          base != NULL && base->name != NULL ? base->name : "?");
		if (base != NULL) {
			value = base->base_price;
			weight = base->base_weight;
			archive = base->player_texture_archive;
			record = base->player_texture_record;
			max_condition = MAX(max_condition, 0);
			condition = MIN(condition, max_condition);
		}
	}
	/* M11 (U11.3): a custom template stands at its base's group index */
	if ((lf_item_template_table_lookup(templates, (LfItemGroup)group, group_index) != template_index &&
	     !(lf_item_template_table_is_custom(templates, template_index) &&
	       lf_item_template_table_lookup(templates, (LfItemGroup)group, group_index) ==
	       lf_item_template_table_get_base(templates, template_index))) ||
	    template_index < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "item state: template %d is not group %d index %d of these templates",
		            template_index, group, group_index);
		return NULL;
	}
	if (stack < 1 || max_condition < 0 || condition < 0 || condition > max_condition ||
	    variant < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "item state: stack %d, condition %d/%d or variant %d out of range",
		            stack, condition, max_condition, variant);
		return NULL;
	}
	enchantments = g_variant_lookup_value(state, "enchantments", G_VARIANT_TYPE("a(ii)"));
	if (enchantments == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "item state: no enchantments");
		return NULL;
	}
	/* M11: no "version" is the v0.1.0 layout (1); newer layouts are a
	 * later release's and never read back */
	if (!g_variant_lookup(state, "version", "u", &state_version))
		state_version = 1;
	if (state_version < 1 || state_version > LF_ITEM_STATE_VERSION) {
		g_set_error(error, LF_ERROR, LF_ERROR_INCOMPATIBLE,
		            "item state: layout version %u is not 1 .. %u", state_version,
		            (guint)LF_ITEM_STATE_VERSION);
		return NULL;
	}
	gear = g_variant_lookup_value(state, "gear", NULL);
	if (gear != NULL && !g_variant_is_of_type(gear, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "item state: \"gear\" is not an a{sv}");
		return NULL;
	}

	/* --- build --- */
	self = (LfItem *)g_object_new(LF_TYPE_ITEM, NULL);
	self->templates = (LfItemTemplateTable *)g_object_ref(templates);
	lf_item_set_uid(self, uid);
	self->template_index = template_index;
	self->group = (LfItemGroup)group;
	self->group_index = group_index;
	self->material = material;
	self->condition = condition;
	self->max_condition = max_condition;
	self->stack = stack;
	self->dye = dye;
	self->variant = variant;
	self->message = message;
	self->value = value;
	self->weight = weight;
	self->archive = archive;
	self->record = record;
	g_variant_iter_init(&iter, enchantments);
	while (g_variant_iter_next(&iter, "(ii)", &e_type, &e_param)) {
		Enchantment e;

		e.type = e_type;
		e.param = e_param;
		g_array_append_val(self->enchantments, e);
	}
	{
		g_autoptr(GVariant) magic = NULL;

		magic = g_variant_lookup_value(state, "magic", G_VARIANT_TYPE_VARDICT);
		if (magic != NULL)
			magic_restore_state(self, magic);
	}
	if (gear != NULL && !lf_item_gear_restore_state(self, gear, error)) {
		g_object_unref(self);
		return NULL;
	}
	/* M21: the look (layout 3); a text only, validated by the transmog
	 * module when it draws, so a stale id just shows the item's own */
	{
		const gchar *look;

		look = NULL;
		if (g_variant_lookup(state, "look", "&s", &look) && look != NULL && look[0] != '\0' &&
		    strlen(look) <= 128)
			self->look = g_strdup(look);
	}
	return self;
}

/* =========================================================================
 * M5: magic properties
 * ========================================================================= */

void
lf_item_add_custom_enchantment(
	LfItem      *self,
	const gchar *effect_key,
	const gchar *param
){
	CustomEnchantment e;

	g_return_if_fail(LF_IS_ITEM(self));
	g_return_if_fail(effect_key != NULL && effect_key[0] != '\0');

	e.key = g_strdup(effect_key);
	e.param = g_strdup(param);
	g_array_append_val(self->custom, e);
}

guint
lf_item_get_custom_enchantment_count(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), 0);

	return self->custom->len;
}

gboolean
lf_item_get_custom_enchantment(
	LfItem       *self,
	guint         index,
	const gchar **out_key,
	const gchar **out_param
){
	const CustomEnchantment *e;

	g_return_val_if_fail(LF_IS_ITEM(self), FALSE);

	if (index >= self->custom->len)
		return FALSE;
	e = &g_array_index(self->custom, CustomEnchantment, index);
	if (out_key != NULL)
		*out_key = e->key;
	if (out_param != NULL)
		*out_param = e->param;
	return TRUE;
}

void
lf_item_clear_enchantments(LfItem *self)
{
	g_return_if_fail(LF_IS_ITEM(self));

	g_array_set_size(self->enchantments, 0);
	g_array_set_size(self->custom, 0);
}

guint64
lf_item_get_quest_uid(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), 0);
	return self->quest_uid;
}

void
lf_item_set_quest_uid(
	LfItem  *self,
	guint64  uid
){
	g_return_if_fail(LF_IS_ITEM(self));
	self->quest_uid = uid;
}

const gchar *
lf_item_get_custom_name(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), NULL);

	return self->custom_name;
}

void
lf_item_set_custom_name(
	LfItem      *self,
	const gchar *name
){
	g_return_if_fail(LF_IS_ITEM(self));

	g_free(self->custom_name);
	self->custom_name = name != NULL && name[0] != '\0' ? g_strdup(name) : NULL;
}

gint
lf_item_get_enchantment_points(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), 0);

	return self->enchantment_points;
}

void
lf_item_set_enchantment_points(
	LfItem *self,
	gint    points
){
	g_return_if_fail(LF_IS_ITEM(self));

	self->enchantment_points = MAX(points, 0);
}

LfPoison
lf_item_get_poison(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), LF_POISON_NONE);

	return (LfPoison)self->poison;
}

void
lf_item_set_poison(
	LfItem   *self,
	LfPoison  poison
){
	g_return_if_fail(LF_IS_ITEM(self));

	self->poison = (gint)poison;
}

gint
lf_item_get_potion_recipe(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), 0);

	return self->potion_recipe;
}

void
lf_item_set_potion_recipe(
	LfItem *self,
	gint    recipe_key
){
	g_return_if_fail(LF_IS_ITEM(self));

	self->potion_recipe = recipe_key;
}

gint
lf_item_get_artifact(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), -1);

	return self->artifact;
}

void
lf_item_set_artifact(
	LfItem *self,
	gint    magic_def_index
){
	g_return_if_fail(LF_IS_ITEM(self));

	self->artifact = magic_def_index < 0 ? -1 : magic_def_index;
}

gboolean
lf_item_is_artifact(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), FALSE);

	return self->artifact >= 0;
}

gint
lf_item_get_trapped_soul(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), -1);

	return self->trapped_soul;
}

void
lf_item_set_trapped_soul(
	LfItem *self,
	gint    mobile_id
){
	g_return_if_fail(LF_IS_ITEM(self));

	self->trapped_soul = mobile_id < 0 ? -1 : mobile_id;
}

gboolean
lf_item_is_identified(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), TRUE);

	return self->identified;
}

void
lf_item_set_identified(
	LfItem   *self,
	gboolean  identified
){
	g_return_if_fail(LF_IS_ITEM(self));

	self->identified = identified;
}

guint32
lf_item_get_time_effects_rerolled(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), 0);

	return self->time_rerolled;
}

void
lf_item_set_time_effects_rerolled(
	LfItem  *self,
	guint32  classic_minute
){
	g_return_if_fail(LF_IS_ITEM(self));

	self->time_rerolled = classic_minute;
}

guint32
lf_item_get_time_health_leech(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), 0);

	return self->time_leech;
}

void
lf_item_set_time_health_leech(
	LfItem  *self,
	guint32  classic_minute
){
	g_return_if_fail(LF_IS_ITEM(self));

	self->time_leech = classic_minute;
}

/* =========================================================================
 * M11: the gear part (the rest lives in lf-item-gear.c)
 * ========================================================================= */

LfItemGear *
lf_item_gear_peek(LfItem *self)
{
	return self->gear;
}

LfItemGear *
lf_item_gear_ensure(LfItem *self)
{
	if (self->gear == NULL) {
		self->gear = g_new0(LfItemGear, 1);
		self->gear->affixes = g_array_new(FALSE, TRUE, sizeof(LfItemAffixRecord));
		self->gear->sockets = g_ptr_array_new_with_free_func(g_free);
	}
	return self->gear;
}

void
lf_item_set_max_condition_private(
	LfItem *self,
	gint    max_condition
){
	self->max_condition = MAX(0, max_condition);
	self->condition = MIN(self->condition, self->max_condition);
}

/* =========================================================================
 * M21 (U21.2): the transmogrified look
 * ========================================================================= */

/* the look's appearance id, NULL when the item shows its own */
const gchar *
lf_item_get_look(LfItem *self)
{
	g_return_val_if_fail(LF_IS_ITEM(self), NULL);

	return self->look;
}

/* sets (or, with NULL, clears) the look; an empty text clears it too */
void
lf_item_set_look(
	LfItem      *self,
	const gchar *look
){
	g_return_if_fail(LF_IS_ITEM(self));

	g_free(self->look);
	self->look = look != NULL && look[0] != '\0' ? g_strdup(look) : NULL;
}
