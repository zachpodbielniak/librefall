/*
 * lf-item-template-table.c - item templates by group and group index
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U3.4 (items).  Joins the FALL.EXE templates (LfItemsFile) with the
 * group layout and rules of data/tables/item-groups.yaml.  The layout
 * and the rules are ported from Daggerfall Unity (MIT, Copyright (c)
 * 2009-2023 Daggerfall Workshop): ItemEnums.cs and
 * ItemHelper.GetEnumArray/GetGroupIndex (group layout),
 * ItemEquipTable.cs (slots and hands), ItemHelper.
 * ConvertItemToAPIWeaponType and DaggerfallUnityItem.GetWeaponSkillUsed
 * (weapon types and skills), ItemBuilder.cs (material multipliers).
 * See docs/items/templates.org.
 */

#include "librefall.h"
#include "items/lf-items-private.h"

#include <math.h>
#include <string.h>

/* LfItemGroup values 0 .. 28 */
#define N_GROUPS (LF_ITEM_GROUP_CURRENCY + 1)

/* one equip rule of a group index */
typedef struct {
	LfEquipSlot slot;
	LfEquipSlot pair;
	LfItemHands hands;
} EquipRule;

/* M11 (U11.3): one custom template (data/tables/custom-items.yaml) */
typedef struct {
	gint   index;
	gint   base;
	gchar *id;      /* owned */
	gchar *cover;   /* owned: "chain", "leather", "" */
} CustomItem;

static void
custom_item_clear(gpointer data)
{
	CustomItem *custom;

	custom = (CustomItem *)data;
	g_free(custom->id);
	g_free(custom->cover);
}

/* what the table knows about one template index */
typedef struct {
	LfItemGroup  group;          /* primary group, NONE when unlisted */
	gint         group_index;
	LfWeaponType weapon_type;
	LfSkill      skill;
	gint         shield_armor;   /* 0: not a shield */
	guint        shield_parts;   /* LfBodyPart bits */
	gboolean     no_encumbrance;
	gboolean     world_texture;
	gboolean     cloak;
} TemplateInfo;

struct _LfItemTemplateTable {
	GObject              parent_instance;

	LfItemsFile         *items;          /* owned, nullable */
	GArray              *templates;      /* LfItemTemplate, names owned */
	GArray              *info;           /* TemplateInfo per template */
	GArray              *groups[N_GROUPS];   /* gint template index per group index */
	GArray              *rules[N_GROUPS];    /* EquipRule per group index */
	GHashTable          *armor_clothing; /* (group << 16 | template) set */
	guint                world_groups;   /* LfItemGroup bits */
	LfItemMaterialRules  materials[LF_ITEM_MATERIAL_COUNT];
	gint                 leather_armor;
	gint                 chain_armor;
	gint                 armor_archive_female;
	gint                 armor_archive_male;
	gint                 weapon_female_offset;
	gboolean             stackable_bandages; /* G9: supply.stackable-bandages */
	gint                 body_morphology;
	GVariant            *starting_gear;  /* owned, nullable */
	gboolean             bow_left_hand;  /* M7: bows left-only */
	GArray              *custom;         /* M11 (U11.3): CustomItem */
};

G_DEFINE_FINAL_TYPE(LfItemTemplateTable, lf_item_template_table, G_TYPE_OBJECT)

static void
lf_item_template_table_dispose(GObject *object)
{
	g_clear_object(&LF_ITEM_TEMPLATE_TABLE(object)->items);
	G_OBJECT_CLASS(lf_item_template_table_parent_class)->dispose(object);
}

static void
lf_item_template_table_finalize(GObject *object)
{
	LfItemTemplateTable *self;
	guint i;

	self = LF_ITEM_TEMPLATE_TABLE(object);
	for (i = 0; i < self->templates->len; i++)
		g_free(g_array_index(self->templates, LfItemTemplate, i).name);
	g_array_unref(self->templates);
	g_array_unref(self->info);
	for (i = 0; i < N_GROUPS; i++) {
		g_array_unref(self->groups[i]);
		g_array_unref(self->rules[i]);
	}
	g_hash_table_unref(self->armor_clothing);
	g_array_unref(self->custom);
	g_clear_pointer(&self->starting_gear, g_variant_unref);
	G_OBJECT_CLASS(lf_item_template_table_parent_class)->finalize(object);
}

static void
lf_item_template_table_class_init(LfItemTemplateTableClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_item_template_table_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_item_template_table_finalize;
}

static void
lf_item_template_table_init(LfItemTemplateTable *self)
{
	guint i;

	self->templates = g_array_new(FALSE, TRUE, sizeof(LfItemTemplate));
	self->info = g_array_new(FALSE, TRUE, sizeof(TemplateInfo));
	for (i = 0; i < N_GROUPS; i++) {
		self->groups[i] = g_array_new(FALSE, FALSE, sizeof(gint));
		self->rules[i] = g_array_new(FALSE, TRUE, sizeof(EquipRule));
	}
	self->armor_clothing = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->custom = g_array_new(FALSE, TRUE, sizeof(CustomItem));
	g_array_set_clear_func(self->custom, custom_item_clear);
}

/* =========================================================================
 * Table node helpers (the YAML mapping of LfTables)
 * ========================================================================= */

/* unboxes nested variants ("v" inside "v") */
static GVariant *
unbox(GVariant *node)
{
	GVariant *inner;

	while (node != NULL && g_variant_is_of_type(node, G_VARIANT_TYPE_VARIANT)) {
		inner = g_variant_get_variant(node);
		g_variant_unref(node);
		node = inner;
	}
	return node;
}

GVariant *
lf_items_node_member(
	GVariant    *dict,
	const gchar *key
){
	GVariant *value;

	if (dict == NULL || !g_variant_is_of_type(dict, G_VARIANT_TYPE_VARDICT))
		return NULL;
	value = g_variant_lookup_value(dict, key, NULL);
	return unbox(value);
}

gsize
lf_items_node_length(GVariant *array)
{
	if (array == NULL || !g_variant_is_of_type(array, G_VARIANT_TYPE("av")))
		return 0;
	return g_variant_n_children(array);
}

GVariant *
lf_items_node_element(
	GVariant *array,
	gsize     index
){
	if (index >= lf_items_node_length(array))
		return NULL;
	return unbox(g_variant_get_child_value(array, index));
}

gboolean
lf_items_node_int(
	GVariant *node,
	gint64   *out
){
	gdouble d;

	if (node == NULL)
		return FALSE;
	if (g_variant_is_of_type(node, G_VARIANT_TYPE_INT64))
		*out = g_variant_get_int64(node);
	else if (g_variant_is_of_type(node, G_VARIANT_TYPE_INT32))
		*out = (gint64)g_variant_get_int32(node);
	else if (g_variant_is_of_type(node, G_VARIANT_TYPE_UINT32))
		*out = (gint64)g_variant_get_uint32(node);
	else if (g_variant_is_of_type(node, G_VARIANT_TYPE_UINT64))
		*out = (gint64)g_variant_get_uint64(node);
	else if (g_variant_is_of_type(node, G_VARIANT_TYPE_INT16))
		*out = (gint64)g_variant_get_int16(node);
	else if (g_variant_is_of_type(node, G_VARIANT_TYPE_UINT16))
		*out = (gint64)g_variant_get_uint16(node);
	else if (g_variant_is_of_type(node, G_VARIANT_TYPE_BYTE))
		*out = (gint64)g_variant_get_byte(node);
	else if (g_variant_is_of_type(node, G_VARIANT_TYPE_DOUBLE)) {
		/* integral doubles only: a table writer may spell 4 as 4.0 */
		d = g_variant_get_double(node);
		if (d != (gdouble)(gint64)d)
			return FALSE;
		*out = (gint64)d;
	} else
		return FALSE;
	return TRUE;
}

gboolean
lf_items_node_member_int(
	GVariant    *dict,
	const gchar *key,
	gint64      *out
){
	g_autoptr(GVariant) node = NULL;

	node = lf_items_node_member(dict, key);
	return lf_items_node_int(node, out);
}

const gchar *
lf_items_node_string(GVariant *node)
{
	if (node == NULL || !g_variant_is_of_type(node, G_VARIANT_TYPE_STRING))
		return NULL;
	return g_variant_get_string(node, NULL);
}

/* =========================================================================
 * Building the table
 * ========================================================================= */

/* sets an LF_ERROR_INVALID_DATA error about the item-groups table */
static gboolean
layout_error(
	GError      **error,
	const gchar  *what
){
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
	            "item-groups table: %s", what);
	return FALSE;
}

/* reads an enum nick member (@key of @dict) into @out; FALSE when absent or unknown */
static gboolean
member_nick(
	GVariant    *dict,
	const gchar *key,
	GType        type,
	gint        *out
){
	g_autoptr(GVariant) node = NULL;
	const gchar *nick;

	node = lf_items_node_member(dict, key);
	nick = lf_items_node_string(node);
	if (nick == NULL)
		return FALSE;
	return lf_enum_from_nick(type, nick, out);
}

/* reads a template index node and checks it fits the templates */
static gboolean
template_node(
	LfItemTemplateTable  *self,
	GVariant             *node,
	gint                 *out,
	GError              **error
){
	gint64 value;

	if (!lf_items_node_int(node, &value))
		return layout_error(error, "a template index is not an integer");
	if (value < 0 || value >= (gint64)self->templates->len) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "item-groups table: template %" G_GINT64_FORMAT
		            " is outside the %u templates", value, self->templates->len);
		return FALSE;
	}
	*out = (gint)value;
	return TRUE;
}

/* the template info of @index (caller checked the range) */
static TemplateInfo *
info_at(
	LfItemTemplateTable *self,
	gint                 index
){
	return &g_array_index(self->info, TemplateInfo, index);
}

/*
 * read_groups:
 * data.groups: every group's template list; then the primary group of
 * each template (first listing, unless data.primary-groups names one).
 */
static gboolean
read_groups(
	LfItemTemplateTable  *self,
	GVariant             *data,
	GError              **error
){
	g_autoptr(GVariant) groups = NULL;
	g_autoptr(GVariant) primary = NULL;
	gsize i;
	gsize j;
	gint g;

	groups = lf_items_node_member(data, "groups");
	if (lf_items_node_length(groups) == 0)
		return layout_error(error, "no groups");

	for (i = 0; i < lf_items_node_length(groups); i++) {
		g_autoptr(GVariant) entry = NULL;
		g_autoptr(GVariant) list = NULL;
		gint group;

		entry = lf_items_node_element(groups, i);
		if (!member_nick(entry, "group", LF_TYPE_ITEM_GROUP, &group) ||
		    group < 0 || group >= N_GROUPS)
			return layout_error(error, "a groups entry names no item group");
		if (self->groups[group]->len > 0)
			return layout_error(error, "a group is listed twice");
		list = lf_items_node_member(entry, "templates");
		if (list == NULL || !g_variant_is_of_type(list, G_VARIANT_TYPE("av")))
			return layout_error(error, "a group has no templates list");
		for (j = 0; j < lf_items_node_length(list); j++) {
			g_autoptr(GVariant) node = NULL;
			gint template_index;
			EquipRule none;

			node = lf_items_node_element(list, j);
			if (!template_node(self, node, &template_index, error))
				return FALSE;
			g_array_append_val(self->groups[group], template_index);
			none.slot = LF_EQUIP_SLOT_NONE;
			none.pair = LF_EQUIP_SLOT_NONE;
			none.hands = LF_ITEM_HANDS_NONE;
			g_array_append_val(self->rules[group], none);
		}
	}

	/* first listing wins, in group order */
	for (g = 0; g < N_GROUPS; g++) {
		for (j = 0; j < self->groups[g]->len; j++) {
			TemplateInfo *info;

			info = info_at(self, g_array_index(self->groups[g], gint, j));
			if (info->group == LF_ITEM_GROUP_NONE) {
				info->group = (LfItemGroup)g;
				info->group_index = (gint)j;
			}
		}
	}

	/* explicit primary groups */
	primary = lf_items_node_member(data, "primary-groups");
	for (i = 0; i < lf_items_node_length(primary); i++) {
		g_autoptr(GVariant) entry = NULL;
		g_autoptr(GVariant) node = NULL;
		gint template_index;
		gint group;
		gint group_index;

		entry = lf_items_node_element(primary, i);
		node = lf_items_node_member(entry, "template");
		if (!template_node(self, node, &template_index, error))
			return FALSE;
		if (!member_nick(entry, "group", LF_TYPE_ITEM_GROUP, &group) ||
		    group < 0 || group >= N_GROUPS)
			return layout_error(error, "a primary-groups entry names no item group");
		for (group_index = 0; group_index < (gint)self->groups[group]->len; group_index++)
			if (g_array_index(self->groups[group], gint, group_index) == template_index)
				break;
		if (group_index >= (gint)self->groups[group]->len)
			return layout_error(error, "a primary group does not list its template");
		info_at(self, template_index)->group = (LfItemGroup)group;
		info_at(self, template_index)->group_index = group_index;
	}
	return TRUE;
}

/* collects the group indices of @group a rule selects (all without "templates") */
static gboolean
rule_targets(
	LfItemTemplateTable  *self,
	GVariant             *rule,
	gint                  group,
	GArray               *out_indices,
	GError              **error
){
	g_autoptr(GVariant) list = NULL;
	gsize i;
	guint j;

	list = lf_items_node_member(rule, "templates");
	if (list == NULL) {
		/* the whole group */
		for (j = 0; j < self->groups[group]->len; j++)
			g_array_append_val(out_indices, j);
		return TRUE;
	}
	for (i = 0; i < lf_items_node_length(list); i++) {
		g_autoptr(GVariant) node = NULL;
		gint template_index;
		gboolean found;

		node = lf_items_node_element(list, i);
		if (!template_node(self, node, &template_index, error))
			return FALSE;
		found = FALSE;
		for (j = 0; j < self->groups[group]->len; j++) {
			if (g_array_index(self->groups[group], gint, j) == template_index) {
				g_array_append_val(out_indices, j);
				found = TRUE;
			}
		}
		if (!found)
			return layout_error(error, "a rule names a template outside its group");
	}
	return TRUE;
}

/*
 * read_equipment:
 * data.equipment: slot, optional pair and hands per group index.
 */
static gboolean
read_equipment(
	LfItemTemplateTable  *self,
	GVariant             *data,
	GError              **error
){
	g_autoptr(GVariant) rules = NULL;
	gsize i;

	rules = lf_items_node_member(data, "equipment");
	for (i = 0; i < lf_items_node_length(rules); i++) {
		g_autoptr(GVariant) rule = NULL;
		g_autoptr(GVariant) hands_node = NULL;
		g_autoptr(GVariant) pair_node = NULL;
		g_autoptr(GArray) indices = NULL;
		const gchar *hands_nick;
		EquipRule value;
		gint group;
		gint slot;
		gint pair;
		guint j;

		rule = lf_items_node_element(rules, i);
		if (!member_nick(rule, "group", LF_TYPE_ITEM_GROUP, &group) ||
		    group < 0 || group >= N_GROUPS)
			return layout_error(error, "an equipment rule names no item group");
		if (!member_nick(rule, "slot", LF_TYPE_EQUIP_SLOT, &slot) || slot < 0)
			return layout_error(error, "an equipment rule names no slot");
		/* the pair slot is optional, but when present it must be valid */
		pair = LF_EQUIP_SLOT_NONE;
		pair_node = lf_items_node_member(rule, "pair");
		if (pair_node != NULL &&
		    (!member_nick(rule, "pair", LF_TYPE_EQUIP_SLOT, &pair) || pair < 0))
			return layout_error(error, "an equipment rule names a bad pair slot");

		value.slot = (LfEquipSlot)slot;
		value.pair = (LfEquipSlot)pair;
		value.hands = LF_ITEM_HANDS_NONE;
		hands_node = lf_items_node_member(rule, "hands");
		hands_nick = lf_items_node_string(hands_node);
		if (hands_nick != NULL) {
			if (g_strcmp0(hands_nick, "either") == 0)
				value.hands = LF_ITEM_HANDS_EITHER;
			else if (g_strcmp0(hands_nick, "both") == 0)
				value.hands = LF_ITEM_HANDS_BOTH;
			else if (g_strcmp0(hands_nick, "left-only") == 0)
				value.hands = LF_ITEM_HANDS_LEFT_ONLY;
			else if (g_strcmp0(hands_nick, "right-only") == 0)
				value.hands = LF_ITEM_HANDS_RIGHT_ONLY;
			else
				return layout_error(error, "an equipment rule has unknown hands");
		}

		indices = g_array_new(FALSE, FALSE, sizeof(guint));
		if (!rule_targets(self, rule, group, indices, error))
			return FALSE;
		for (j = 0; j < indices->len; j++)
			g_array_index(self->rules[group], EquipRule, g_array_index(indices, guint, j)) = value;
	}
	return TRUE;
}

/* data.weapons: weapon type and skill per template */
static gboolean
read_weapons(
	LfItemTemplateTable  *self,
	GVariant             *data,
	GError              **error
){
	g_autoptr(GVariant) weapons = NULL;
	gsize i;
	gsize j;

	weapons = lf_items_node_member(data, "weapons");
	for (i = 0; i < lf_items_node_length(weapons); i++) {
		g_autoptr(GVariant) entry = NULL;
		g_autoptr(GVariant) list = NULL;
		gint weapon_type;
		gint skill;

		entry = lf_items_node_element(weapons, i);
		if (!member_nick(entry, "weapon-type", LF_TYPE_WEAPON_TYPE, &weapon_type) ||
		    !member_nick(entry, "skill", LF_TYPE_SKILL, &skill))
			return layout_error(error, "a weapons entry has a bad weapon-type or skill");
		list = lf_items_node_member(entry, "templates");
		if (lf_items_node_length(list) == 0)
			return layout_error(error, "a weapons entry has no templates");
		for (j = 0; j < lf_items_node_length(list); j++) {
			g_autoptr(GVariant) node = NULL;
			gint template_index;

			node = lf_items_node_element(list, j);
			if (!template_node(self, node, &template_index, error))
				return FALSE;
			info_at(self, template_index)->weapon_type = (LfWeaponType)weapon_type;
			info_at(self, template_index)->skill = (LfSkill)skill;
		}
	}
	return TRUE;
}

/* data.shields: classic armor bonus and covered body parts */
static gboolean
read_shields(
	LfItemTemplateTable  *self,
	GVariant             *data,
	GError              **error
){
	g_autoptr(GVariant) shields = NULL;
	gsize i;
	gsize j;

	shields = lf_items_node_member(data, "shields");
	for (i = 0; i < lf_items_node_length(shields); i++) {
		g_autoptr(GVariant) entry = NULL;
		g_autoptr(GVariant) node = NULL;
		g_autoptr(GVariant) parts = NULL;
		gint template_index;
		gint64 armor;
		guint mask;

		entry = lf_items_node_element(shields, i);
		node = lf_items_node_member(entry, "template");
		if (!template_node(self, node, &template_index, error))
			return FALSE;
		if (!lf_items_node_member_int(entry, "armor", &armor) || armor <= 0 || armor > 100)
			return layout_error(error, "a shield has no armor bonus");
		parts = lf_items_node_member(entry, "parts");
		mask = 0;
		for (j = 0; j < lf_items_node_length(parts); j++) {
			g_autoptr(GVariant) part_node = NULL;
			gint part;

			part_node = lf_items_node_element(parts, j);
			if (lf_items_node_string(part_node) == NULL ||
			    !lf_enum_from_nick(LF_TYPE_BODY_PART, lf_items_node_string(part_node), &part))
				return layout_error(error, "a shield names an unknown body part");
			mask |= 1u << part;
		}
		info_at(self, template_index)->shield_armor = (gint)armor;
		info_at(self, template_index)->shield_parts = mask;
	}
	return TRUE;
}

/* data.armor-clothing: clothing that counts for armor values */
static gboolean
read_armor_clothing(
	LfItemTemplateTable  *self,
	GVariant             *data,
	GError              **error
){
	g_autoptr(GVariant) entries = NULL;
	gsize i;
	gsize j;

	entries = lf_items_node_member(data, "armor-clothing");
	for (i = 0; i < lf_items_node_length(entries); i++) {
		g_autoptr(GVariant) entry = NULL;
		g_autoptr(GVariant) list = NULL;
		gint group;

		entry = lf_items_node_element(entries, i);
		if (!member_nick(entry, "group", LF_TYPE_ITEM_GROUP, &group) || group < 0)
			return layout_error(error, "an armor-clothing entry names no group");
		list = lf_items_node_member(entry, "templates");
		for (j = 0; j < lf_items_node_length(list); j++) {
			g_autoptr(GVariant) node = NULL;
			gint template_index;

			node = lf_items_node_element(list, j);
			if (!template_node(self, node, &template_index, error))
				return FALSE;
			g_hash_table_add(self->armor_clothing,
			                 GINT_TO_POINTER((group << 16) | template_index));
		}
	}
	return TRUE;
}

/* reads an av of exactly LF_ITEM_MATERIAL_COUNT integers into @out */
static gboolean
material_array(
	GVariant     *materials,
	const gchar  *key,
	gint         *out,
	GError      **error
){
	g_autoptr(GVariant) list = NULL;
	gsize i;

	list = lf_items_node_member(materials, key);
	if (lf_items_node_length(list) != LF_ITEM_MATERIAL_COUNT) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "item-groups table: materials.%s needs %d numbers", key,
		            LF_ITEM_MATERIAL_COUNT);
		return FALSE;
	}
	for (i = 0; i < LF_ITEM_MATERIAL_COUNT; i++) {
		g_autoptr(GVariant) node = NULL;
		gint64 value;

		node = lf_items_node_element(list, i);
		if (!lf_items_node_int(node, &value) || value < 0 || value > 100000)
			return layout_error(error, "a material multiplier is not a small integer");
		out[i] = (gint)value;
	}
	return TRUE;
}

/* data.materials */
static gboolean
read_materials(
	LfItemTemplateTable  *self,
	GVariant             *data,
	GError              **error
){
	g_autoptr(GVariant) materials = NULL;
	gint weight[LF_ITEM_MATERIAL_COUNT];
	gint price[LF_ITEM_MATERIAL_COUNT];
	gint condition[LF_ITEM_MATERIAL_COUNT];
	gint plate[LF_ITEM_MATERIAL_COUNT];
	gint64 value;
	guint i;

	materials = lf_items_node_member(data, "materials");
	if (materials == NULL)
		return layout_error(error, "no materials");
	if (!material_array(materials, "weight", weight, error) ||
	    !material_array(materials, "value", price, error) ||
	    !material_array(materials, "condition", condition, error) ||
	    !material_array(materials, "plate-armor", plate, error))
		return FALSE;
	for (i = 0; i < LF_ITEM_MATERIAL_COUNT; i++) {
		self->materials[i].weight = weight[i];
		self->materials[i].value = price[i];
		self->materials[i].condition = condition[i];
		self->materials[i].plate_armor = plate[i];
	}
	if (!lf_items_node_member_int(materials, "leather-armor", &value))
		return layout_error(error, "no materials.leather-armor");
	self->leather_armor = (gint)value;
	if (!lf_items_node_member_int(materials, "chain-armor", &value))
		return layout_error(error, "no materials.chain-armor");
	self->chain_armor = (gint)value;
	return TRUE;
}

/* data.textures and data.no-encumbrance */
static gboolean
read_textures(
	LfItemTemplateTable  *self,
	GVariant             *data,
	GError              **error
){
	g_autoptr(GVariant) textures = NULL;
	g_autoptr(GVariant) groups = NULL;
	g_autoptr(GVariant) templates = NULL;
	g_autoptr(GVariant) cloaks = NULL;
	g_autoptr(GVariant) free_weight = NULL;
	gint64 value;
	gsize i;

	textures = lf_items_node_member(data, "textures");
	if (textures == NULL)
		return layout_error(error, "no textures");
	if (!lf_items_node_member_int(textures, "armor-archive-female", &value))
		return layout_error(error, "no textures.armor-archive-female");
	self->armor_archive_female = (gint)value;
	if (!lf_items_node_member_int(textures, "armor-archive-male", &value))
		return layout_error(error, "no textures.armor-archive-male");
	self->armor_archive_male = (gint)value;
	if (lf_items_node_member_int(textures, "weapon-archive-female-offset", &value))
		self->weapon_female_offset = (gint)value;
	if (lf_items_node_member_int(textures, "body-morphology", &value))
		self->body_morphology = (gint)value;

	groups = lf_items_node_member(textures, "world-texture-groups");
	for (i = 0; i < lf_items_node_length(groups); i++) {
		g_autoptr(GVariant) node = NULL;
		gint group;

		node = lf_items_node_element(groups, i);
		if (lf_items_node_string(node) == NULL ||
		    !lf_enum_from_nick(LF_TYPE_ITEM_GROUP, lf_items_node_string(node), &group) ||
		    group < 0)
			return layout_error(error, "textures.world-texture-groups names an unknown group");
		self->world_groups |= 1u << group;
	}
	templates = lf_items_node_member(textures, "world-texture-templates");
	for (i = 0; i < lf_items_node_length(templates); i++) {
		g_autoptr(GVariant) node = NULL;
		gint template_index;

		node = lf_items_node_element(templates, i);
		if (!template_node(self, node, &template_index, error))
			return FALSE;
		info_at(self, template_index)->world_texture = TRUE;
	}
	cloaks = lf_items_node_member(textures, "cloaks");
	for (i = 0; i < lf_items_node_length(cloaks); i++) {
		g_autoptr(GVariant) node = NULL;
		gint template_index;

		node = lf_items_node_element(cloaks, i);
		if (!template_node(self, node, &template_index, error))
			return FALSE;
		info_at(self, template_index)->cloak = TRUE;
	}

	free_weight = lf_items_node_member(data, "no-encumbrance");
	for (i = 0; i < lf_items_node_length(free_weight); i++) {
		g_autoptr(GVariant) node = NULL;
		gint template_index;

		node = lf_items_node_element(free_weight, i);
		if (!template_node(self, node, &template_index, error))
			return FALSE;
		info_at(self, template_index)->no_encumbrance = TRUE;
	}
	return TRUE;
}

/*
 * lf_item_template_table_new_from_data:
 * Copies the templates (each must carry its own index), then reads the
 * layout and rules; any error drops the half-built table.
 */
LfItemTemplateTable *
lf_item_template_table_new_from_data(
	LfItemsFile           *items,
	const LfItemTemplate  *templates,
	guint                  n_templates,
	GVariant              *data,
	GError               **error
){
	g_autoptr(LfItemTemplateTable) self = NULL;
	guint i;

	g_return_val_if_fail(items == NULL || LF_IS_ITEMS_FILE(items), NULL);
	g_return_val_if_fail(templates != NULL || n_templates == 0, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (data == NULL || !g_variant_is_of_type(data, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "item-groups table: data is not a mapping");
		return NULL;
	}
	if (n_templates == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "item-groups table: no item templates");
		return NULL;
	}

	self = (LfItemTemplateTable *)g_object_new(LF_TYPE_ITEM_TEMPLATE_TABLE, NULL);
	if (items != NULL)
		self->items = (LfItemsFile *)g_object_ref(items);

	/* --- the templates, by index --- */
	for (i = 0; i < n_templates; i++) {
		LfItemTemplate copy;
		TemplateInfo info;

		if (templates[i].index != (gint)i) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "item templates: record %u carries index %d", i, templates[i].index);
			return NULL;
		}
		copy = templates[i];
		copy.name = g_strdup(templates[i].name != NULL ? templates[i].name : "");
		g_array_append_val(self->templates, copy);

		memset(&info, 0, sizeof(info));
		info.group = LF_ITEM_GROUP_NONE;
		info.group_index = -1;
		info.weapon_type = LF_WEAPON_TYPE_NONE;
		info.skill = LF_SKILL_NONE;
		g_array_append_val(self->info, info);
	}

	/* --- the layout and the rules --- */
	if (!read_groups(self, data, error) ||
	    !read_equipment(self, data, error) ||
	    !read_weapons(self, data, error) ||
	    !read_shields(self, data, error) ||
	    !read_armor_clothing(self, data, error) ||
	    !read_materials(self, data, error) ||
	    !read_textures(self, data, error))
		return NULL;
	self->starting_gear = lf_items_node_member(data, "starting-gear");
	return (LfItemTemplateTable *)g_steal_pointer(&self);
}

/*
 * lf_item_template_table_new:
 * The "item-groups" table over the FALL.EXE templates.  A missing table
 * is LF_ERROR_NOT_FOUND (the session degrades to no items).
 */
LfItemTemplateTable *
lf_item_template_table_new(
	LfItemsFile  *items,
	LfTables     *tables,
	GError      **error
){
	g_autofree LfItemTemplate *copies = NULL;
	g_autoptr(GError) custom_error = NULL;
	LfItemTemplateTable *table;
	GVariant *data;
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_ITEMS_FILE(items), NULL);
	g_return_val_if_fail(LF_IS_TABLES(tables), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	data = lf_tables_get_data(tables, "item-groups");
	if (data == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no item-groups table");
		return NULL;
	}

	/* shallow copies: new_from_data duplicates the names */
	count = lf_items_file_get_count(items);
	copies = g_new0(LfItemTemplate, MAX(count, 1u));
	for (i = 0; i < count; i++) {
		const LfItemTemplate *template;

		template = lf_items_file_get_template(items, i);
		if (template == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "FALL.EXE: template %u is missing", i);
			return NULL;
		}
		copies[i] = *template;
	}
	table = lf_item_template_table_new_from_data(items, copies, count, data, error);
	if (table == NULL)
		return NULL;
	/* M11 (U11.3): librefall's own templates; a broken table is reported
	 * and leaves the classic ones (the game still runs) */
	if (lf_item_template_table_add_custom_items(table, tables, &custom_error) < 0)
		g_warning("items: %s", custom_error->message);
	return table;
}

/* =========================================================================
 * Lookups
 * ========================================================================= */

LfItemsFile *
lf_item_template_table_get_items_file(LfItemTemplateTable *self)
{
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self), NULL);

	return self->items;
}

guint
lf_item_template_table_get_count(LfItemTemplateTable *self)
{
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self), 0);

	return self->templates->len;
}

const LfItemTemplate *
lf_item_template_table_get_template(
	LfItemTemplateTable *self,
	gint                 template_index
){
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self), NULL);

	if (template_index < 0 || template_index >= (gint)self->templates->len)
		return NULL;
	return &g_array_index(self->templates, LfItemTemplate, template_index);
}

gint
lf_item_template_table_lookup(
	LfItemTemplateTable *self,
	LfItemGroup          group,
	gint                 group_index
){
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self), -1);

	if (group < 0 || group >= N_GROUPS || group_index < 0 ||
	    group_index >= (gint)self->groups[group]->len)
		return -1;
	return g_array_index(self->groups[group], gint, group_index);
}

LfItemGroup
lf_item_template_table_get_group(
	LfItemTemplateTable *self,
	gint                 template_index,
	gint                *out_group_index
){
	const TemplateInfo *info;

	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self), LF_ITEM_GROUP_NONE);

	if (out_group_index != NULL)
		*out_group_index = -1;
	if (template_index < 0 || template_index >= (gint)self->info->len)
		return LF_ITEM_GROUP_NONE;
	info = info_at(self, template_index);
	if (out_group_index != NULL)
		*out_group_index = info->group_index;
	return info->group;
}

guint
lf_item_template_table_get_group_count(
	LfItemTemplateTable *self,
	LfItemGroup          group
){
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self), 0);

	if (group < 0 || group >= N_GROUPS)
		return 0;
	return self->groups[group]->len;
}

gboolean
lf_item_template_table_get_equip_rule(
	LfItemTemplateTable *self,
	LfItemGroup          group,
	gint                 group_index,
	LfEquipSlot         *out_slot,
	LfEquipSlot         *out_pair,
	LfItemHands         *out_hands
){
	const EquipRule *rule;

	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self), FALSE);

	if (out_slot != NULL)
		*out_slot = LF_EQUIP_SLOT_NONE;
	if (out_pair != NULL)
		*out_pair = LF_EQUIP_SLOT_NONE;
	if (out_hands != NULL)
		*out_hands = LF_ITEM_HANDS_NONE;
	if (group < 0 || group >= N_GROUPS || group_index < 0 ||
	    group_index >= (gint)self->rules[group]->len)
		return FALSE;
	rule = &g_array_index(self->rules[group], EquipRule, group_index);
	if (rule->slot == LF_EQUIP_SLOT_NONE)
		return FALSE;
	if (out_slot != NULL)
		*out_slot = rule->slot;
	if (out_pair != NULL)
		*out_pair = rule->pair;
	if (out_hands != NULL)
		*out_hands = rule->hands;
	/* M7: BowLeftHandWithSwitching (ItemEquipTable.GetItemHands) */
	if (out_hands != NULL && self->bow_left_hand && group == LF_ITEM_GROUP_WEAPONS &&
	    group_index < (gint)self->groups[group]->len) {
		gint template_index;

		template_index = g_array_index(self->groups[group], gint, group_index);
		if (template_index == LF_ITEM_TEMPLATE_SHORT_BOW ||
		    template_index == LF_ITEM_TEMPLATE_LONG_BOW)
			*out_hands = LF_ITEM_HANDS_LEFT_ONLY;
	}
	return TRUE;
}

/*
 * lf_item_template_table_set_bow_left_hand:
 * Changes only what get_equip_rule() reports; bows already equipped
 * keep their slots until they are equipped again.
 */
void
lf_item_template_table_set_bow_left_hand(
	LfItemTemplateTable *self,
	gboolean             left_hand
){
	g_return_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self));

	self->bow_left_hand = left_hand != FALSE;
}

gboolean
lf_item_template_table_get_bow_left_hand(LfItemTemplateTable *self)
{
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self), FALSE);

	return self->bow_left_hand;
}

LfEquipSlot
lf_item_template_table_get_equip_slot(
	LfItemTemplateTable *self,
	gint                 template_index
){
	LfEquipSlot slot;
	LfItemGroup group;
	gint group_index;

	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self), LF_EQUIP_SLOT_NONE);

	group = lf_item_template_table_get_group(self, template_index, &group_index);
	if (!lf_item_template_table_get_equip_rule(self, group, group_index, &slot, NULL, NULL))
		return LF_EQUIP_SLOT_NONE;
	return slot;
}

LfWeaponType
lf_item_template_table_get_weapon_type(
	LfItemTemplateTable *self,
	gint                 template_index
){
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self), LF_WEAPON_TYPE_NONE);

	if (template_index < 0 || template_index >= (gint)self->info->len ||
	    info_at(self, template_index)->group != LF_ITEM_GROUP_WEAPONS)
		return LF_WEAPON_TYPE_NONE;
	return info_at(self, template_index)->weapon_type;
}

LfSkill
lf_item_template_table_get_skill(
	LfItemTemplateTable *self,
	gint                 template_index
){
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self), LF_SKILL_NONE);

	if (template_index < 0 || template_index >= (gint)self->info->len ||
	    info_at(self, template_index)->group != LF_ITEM_GROUP_WEAPONS)
		return LF_SKILL_NONE;
	return info_at(self, template_index)->skill;
}

gboolean
lf_item_template_table_get_shield(
	LfItemTemplateTable *self,
	gint                 template_index,
	gint                *out_armor,
	guint               *out_parts
){
	const TemplateInfo *info;

	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self), FALSE);

	if (template_index < 0 || template_index >= (gint)self->info->len)
		return FALSE;
	info = info_at(self, template_index);
	if (info->shield_armor <= 0)
		return FALSE;
	if (out_armor != NULL)
		*out_armor = info->shield_armor;
	if (out_parts != NULL)
		*out_parts = info->shield_parts;
	return TRUE;
}

gboolean
lf_item_template_table_is_armor_piece(
	LfItemTemplateTable *self,
	LfItemGroup          group,
	gint                 template_index
){
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self), FALSE);

	if (group == LF_ITEM_GROUP_ARMOR)
		return TRUE;
	return g_hash_table_contains(self->armor_clothing,
	                             GINT_TO_POINTER(((gint)group << 16) | template_index));
}

gboolean
lf_item_template_table_get_material_rules(
	LfItemTemplateTable *self,
	gint                 material,
	LfItemMaterialRules *out_rules
){
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self), FALSE);
	g_return_val_if_fail(out_rules != NULL, FALSE);

	if (material < 0 || material >= LF_ITEM_MATERIAL_COUNT)
		return FALSE;
	*out_rules = self->materials[material];
	return TRUE;
}

void
lf_item_template_table_get_soft_armor(
	LfItemTemplateTable *self,
	gint                *out_leather,
	gint                *out_chain
){
	g_return_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self));

	if (out_leather != NULL)
		*out_leather = self->leather_armor;
	if (out_chain != NULL)
		*out_chain = self->chain_armor;
}

gboolean
lf_item_template_table_has_no_encumbrance(
	LfItemTemplateTable *self,
	gint                 template_index
){
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self), FALSE);

	if (template_index < 0 || template_index >= (gint)self->info->len)
		return FALSE;
	return info_at(self, template_index)->no_encumbrance;
}

/* DFU DaggerfallUnityItem.UseWorldTexture: listed groups and templates, ingredients */
gboolean
lf_item_template_table_uses_world_texture(
	LfItemTemplateTable *self,
	LfItemGroup          group,
	gint                 template_index
){
	const LfItemTemplate *template;

	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self), FALSE);

	if (group >= 0 && group < N_GROUPS && (self->world_groups & (1u << group)) != 0)
		return TRUE;
	template = lf_item_template_table_get_template(self, template_index);
	if (template == NULL)
		return FALSE;
	if (template->is_ingredient)
		return TRUE;
	return group == LF_ITEM_GROUP_WEAPONS && info_at(self, template_index)->world_texture;
}

gboolean
lf_item_template_table_is_cloak(
	LfItemTemplateTable *self,
	gint                 template_index
){
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self), FALSE);

	if (template_index < 0 || template_index >= (gint)self->info->len)
		return FALSE;
	return info_at(self, template_index)->cloak;
}

gint
lf_item_template_table_get_armor_archive(
	LfItemTemplateTable *self,
	gboolean             female
){
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self), 0);

	return female ? self->armor_archive_female : self->armor_archive_male;
}

gint
lf_item_template_table_get_weapon_female_offset(LfItemTemplateTable *self)
{
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self), 0);

	return self->weapon_female_offset;
}

gint
lf_item_template_table_get_body_morphology(LfItemTemplateTable *self)
{
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self), 0);

	return self->body_morphology;
}

GVariant *
lf_item_template_table_get_starting_gear(LfItemTemplateTable *self)
{
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self), NULL);

	return self->starting_gear;
}

/* =========================================================================
 * M11 (U11.3): custom templates
 * ========================================================================= */

/* a member as a double (integers and floating values) */
static gboolean
member_double(
	GVariant    *row,
	const gchar *key,
	gdouble     *out
){
	g_autoptr(GVariant) node = NULL;
	gint64 whole;

	node = lf_items_node_member(row, key);
	if (node == NULL)
		return FALSE;
	if (g_variant_is_of_type(node, G_VARIANT_TYPE_DOUBLE)) {
		*out = g_variant_get_double(node);
		return TRUE;
	}
	if (!lf_items_node_int(node, &whole))
		return FALSE;
	*out = (gdouble)whole;
	return TRUE;
}

/* a string member, NULL when missing */
static gchar *
member_string(
	GVariant    *row,
	const gchar *key
){
	g_autoptr(GVariant) node = NULL;
	const gchar *text;

	node = lf_items_node_member(row, key);
	text = node != NULL ? lf_items_node_string(node) : NULL;
	return text != NULL ? g_strdup(text) : NULL;
}

/*
 * staged custom row: validated whole before anything is added, so a
 * malformed table leaves the template table as it was
 */
typedef struct {
	gint            index;
	gint            base;
	gchar          *id;
	gchar          *cover;
	LfItemTemplate  template;   /* name owned */
} StagedCustom;

static void
staged_custom_clear(gpointer data)
{
	StagedCustom *staged;

	staged = (StagedCustom *)data;
	g_free(staged->id);
	g_free(staged->cover);
	g_free(staged->template.name);
}

/* parses one "custom-items" row into @staged */
static gboolean
stage_custom(
	LfItemTemplateTable  *self,
	const gchar          *key,
	GVariant             *row,
	StagedCustom         *staged,
	GError              **error
){
	const LfItemTemplate *base;
	gchar *end;
	gint64 index;
	gint64 base_index;
	gdouble weight;
	gdouble price;
	gdouble hit_points;
	gdouble enchantment;
	g_autoptr(GVariant) base_node = NULL;

	index = g_ascii_strtoll(key, &end, 10);
	if (end == key || *end != '\0' || index < (gint64)self->templates->len || index > 4095) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "custom-items: \"%s\" is not a free template index", key);
		return FALSE;
	}
	base_node = lf_items_node_member(row, "base");
	if (!lf_items_node_int(base_node, &base_index)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "custom-items: %s has no base", key);
		return FALSE;
	}
	staged->index = (gint)index;
	staged->base = (gint)base_index;
	staged->id = member_string(row, "id");
	staged->cover = member_string(row, "cover");
	staged->template.name = member_string(row, "name");
	if (staged->id == NULL || staged->template.name == NULL ||
	    !member_double(row, "weight", &weight) || !member_double(row, "price", &price) ||
	    !member_double(row, "hit-points", &hit_points) ||
	    !member_double(row, "enchantment-points", &enchantment) ||
	    weight < 0.0 || price < 0.0 || hit_points < 1.0 || enchantment < 0.0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "custom-items: %s needs id, name, weight, price, hit-points and enchantment-points", key);
		return FALSE;
	}
	if (staged->cover == NULL)
		staged->cover = g_strdup("");
	if (g_strcmp0(staged->cover, "") != 0 && g_strcmp0(staged->cover, "chain") != 0 &&
	    g_strcmp0(staged->cover, "leather") != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "custom-items: %s: unknown cover \"%s\"",
		            key, staged->cover);
		return FALSE;
	}
	/* a base outside this template set is skipped, not an error */
	base = lf_item_template_table_get_template(self, staged->base);
	if (base == NULL || lf_item_template_table_is_custom(self, staged->base))
		return TRUE;
	g_free(staged->template.name);
	staged->template = *base;
	staged->template.index = staged->index;
	staged->template.name = member_string(row, "name");
	staged->template.base_weight = weight;
	staged->template.base_price = (gint)price;
	staged->template.hit_points = (gint)hit_points;
	staged->template.enchantment_points = (gint)enchantment;
	staged->template.file_offset = -1;
	return TRUE;
}

gint
lf_item_template_table_add_custom_items(
	LfItemTemplateTable  *self,
	LfTables             *tables,
	GError              **error
){
	g_autoptr(GArray) staged = NULL;
	g_autoptr(GVariant) rows = NULL;
	GVariantIter iter;
	GVariant *data;
	const gchar *key;
	GVariant *row;
	guint i;

	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self), -1);
	g_return_val_if_fail(LF_IS_TABLES(tables), -1);
	g_return_val_if_fail(error == NULL || *error == NULL, -1);

	if (self->custom->len > 0)
		return (gint)self->custom->len;
	data = lf_tables_get_data(tables, "custom-items");
	rows = data != NULL ? lf_items_node_member(data, "custom-items") : NULL;
	if (rows == NULL)
		return 0;
	if (!g_variant_is_of_type(rows, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "custom-items: not a mapping");
		return -1;
	}

	/* --- stage every row --- */
	staged = g_array_new(FALSE, TRUE, sizeof(StagedCustom));
	g_array_set_clear_func(staged, staged_custom_clear);
	g_variant_iter_init(&iter, rows);
	while (g_variant_iter_next(&iter, "{&sv}", &key, &row)) {
		StagedCustom entry;
		g_autoptr(GVariant) owned = NULL;
		gboolean ok;

		owned = unbox(row);
		memset(&entry, 0, sizeof(entry));
		ok = stage_custom(self, key, owned, &entry, error);
		g_array_append_val(staged, entry);
		if (!ok)
			return -1;
		for (i = 0; i + 1 < staged->len; i++) {
			const StagedCustom *other;

			other = &g_array_index(staged, StagedCustom, i);
			if (other->index == entry.index || g_strcmp0(other->id, entry.id) == 0) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "custom-items: %s repeats an index or the id \"%s\"", key, entry.id);
				return -1;
			}
		}
	}

	/* --- add them (blank templates fill the gaps) --- */
	for (i = 0; i < staged->len; i++) {
		StagedCustom *entry;
		TemplateInfo info;
		CustomItem custom;

		entry = &g_array_index(staged, StagedCustom, i);
		if (entry->template.index != entry->index)
			continue;   /* its base is not in this set */
		while ((gint)self->templates->len <= entry->index) {
			LfItemTemplate blank;
			TemplateInfo none;

			memset(&blank, 0, sizeof(blank));
			blank.index = (gint)self->templates->len;
			blank.name = g_strdup("");
			blank.file_offset = -1;
			g_array_append_val(self->templates, blank);
			memset(&none, 0, sizeof(none));
			none.group = LF_ITEM_GROUP_NONE;
			none.group_index = -1;
			none.weapon_type = LF_WEAPON_TYPE_NONE;
			none.skill = LF_SKILL_NONE;
			g_array_append_val(self->info, none);
		}
		/* the template takes the staged name's ownership */
		g_free(g_array_index(self->templates, LfItemTemplate, entry->index).name);
		g_array_index(self->templates, LfItemTemplate, entry->index) = entry->template;
		entry->template.name = NULL;
		info = g_array_index(self->info, TemplateInfo, entry->base);
		g_array_index(self->info, TemplateInfo, entry->index) = info;

		custom.index = entry->index;
		custom.base = entry->base;
		custom.id = g_steal_pointer(&entry->id);
		custom.cover = g_steal_pointer(&entry->cover);
		g_array_append_val(self->custom, custom);
	}
	return (gint)self->custom->len;
}

gboolean
lf_item_template_table_add_mod_item(
	LfItemTemplateTable   *self,
	const gchar           *id,
	gint                   base,
	const LfItemTemplate  *numbers,
	GError               **error
){
	const LfItemTemplate *base_template;
	LfItemTemplate template;
	CustomItem custom;
	gint index;
	guint i;

	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self), FALSE);
	g_return_val_if_fail(id != NULL, FALSE);
	g_return_val_if_fail(numbers != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	index = numbers->index;
	/* --- validated before anything changes --- */
	for (i = 0; i < self->custom->len; i++) {
		if (g_strcmp0(g_array_index(self->custom, CustomItem, i).id, id) == 0 &&
		    g_array_index(self->custom, CustomItem, i).index == index)
			return TRUE;   /* registered before (a second session start) */
	}
	if (index < 0 || index > 4095 ||
	    (index < (gint)self->templates->len &&
	     (g_array_index(self->info, TemplateInfo, index).group != LF_ITEM_GROUP_NONE ||
	      lf_item_template_table_is_custom(self, index)))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "mod item %s: template index %d is taken or out of range", id, index);
		return FALSE;
	}
	base_template = lf_item_template_table_get_template(self, base);
	if (base_template == NULL || lf_item_template_table_is_custom(self, base) ||
	    g_array_index(self->info, TemplateInfo, base).group == LF_ITEM_GROUP_NONE) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "mod item %s: no base template %d", id, base);
		return FALSE;
	}
	if (numbers->name == NULL || numbers->name[0] == '\0' || !isfinite(numbers->base_weight) ||
	    numbers->base_weight < 0.0 || numbers->base_price < 0 || numbers->hit_points < 1) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "mod item %s: needs a name, a weight, a price and hit points", id);
		return FALSE;
	}

	/* --- the base's template with the mod's numbers and pictures --- */
	template = *base_template;
	template.index = index;
	template.name = g_strdup(numbers->name);
	template.base_weight = numbers->base_weight;
	template.base_price = numbers->base_price;
	template.hit_points = numbers->hit_points;
	template.enchantment_points = numbers->enchantment_points;
	template.rarity = numbers->rarity;
	template.is_ingredient = numbers->is_ingredient || base_template->is_ingredient;
	template.world_texture_archive = numbers->world_texture_archive;
	template.world_texture_record = numbers->world_texture_record;
	template.player_texture_archive = numbers->player_texture_archive;
	template.player_texture_record = numbers->player_texture_record;
	template.file_offset = -1;
	while ((gint)self->templates->len <= index) {
		LfItemTemplate blank;
		TemplateInfo none;

		memset(&blank, 0, sizeof(blank));
		blank.index = (gint)self->templates->len;
		blank.name = g_strdup("");
		blank.file_offset = -1;
		g_array_append_val(self->templates, blank);
		memset(&none, 0, sizeof(none));
		none.group = LF_ITEM_GROUP_NONE;
		none.group_index = -1;
		none.weapon_type = LF_WEAPON_TYPE_NONE;
		none.skill = LF_SKILL_NONE;
		g_array_append_val(self->info, none);
	}
	g_free(g_array_index(self->templates, LfItemTemplate, index).name);
	g_array_index(self->templates, LfItemTemplate, index) = template;
	g_array_index(self->info, TemplateInfo, index) = g_array_index(self->info, TemplateInfo, base);
	custom.index = index;
	custom.base = base;
	custom.id = g_strdup(id);
	custom.cover = g_strdup("");
	g_array_append_val(self->custom, custom);
	return TRUE;
}

gboolean
lf_item_template_table_is_custom(
	LfItemTemplateTable *self,
	gint                 template_index
){
	guint i;

	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self), FALSE);

	for (i = 0; i < self->custom->len; i++)
		if (g_array_index(self->custom, CustomItem, i).index == template_index)
			return TRUE;
	return FALSE;
}

gint
lf_item_template_table_get_base(
	LfItemTemplateTable *self,
	gint                 template_index
){
	guint i;

	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self), -1);

	for (i = 0; i < self->custom->len; i++)
		if (g_array_index(self->custom, CustomItem, i).index == template_index)
			return g_array_index(self->custom, CustomItem, i).base;
	if (template_index < 0 || template_index >= (gint)self->templates->len)
		return -1;
	/* a blank between FALL.EXE's and the custom ones is no template */
	if (g_array_index(self->info, TemplateInfo, template_index).group == LF_ITEM_GROUP_NONE &&
	    g_array_index(self->templates, LfItemTemplate, template_index).file_offset == -1)
		return -1;
	return template_index;
}

gint
lf_item_template_table_find_custom(
	LfItemTemplateTable  *self,
	const gchar          *id,
	const gchar         **out_cover
){
	guint i;

	if (out_cover != NULL)
		*out_cover = "";
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self), -1);

	for (i = 0; id != NULL && i < self->custom->len; i++) {
		const CustomItem *custom;

		custom = &g_array_index(self->custom, CustomItem, i);
		if (g_strcmp0(custom->id, id) == 0) {
			if (out_cover != NULL)
				*out_cover = custom->cover;
			return custom->index;
		}
	}
	return -1;
}

gchar **
lf_item_template_table_list_custom(LfItemTemplateTable *self)
{
	GPtrArray *ids;
	guint i;

	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self), NULL);

	ids = g_ptr_array_new();
	for (i = 0; i < self->custom->len; i++)
		g_ptr_array_add(ids, g_strdup(g_array_index(self->custom, CustomItem, i).id));
	g_ptr_array_add(ids, NULL);
	return (gchar **)g_ptr_array_free(ids, FALSE);
}

/* G9: the session's stackable bandages flag (supply.stackable-bandages) */
void
lf_item_template_table_set_stackable_bandages(
	LfItemTemplateTable *self,
	gboolean             stackable
){
	g_return_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self));

	self->stackable_bandages = stackable ? TRUE : FALSE;
}

gboolean
lf_item_template_table_get_stackable_bandages(LfItemTemplateTable *self)
{
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(self), FALSE);

	return self->stackable_bandages;
}
