/*
 * lf-item-builder.c - random items and starting equipment
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U3.4 (items).  Ports Daggerfall Unity's ItemBuilder.CreateWeapon,
 * CreateArmor, CreateRandomWeapon, CreateRandomArmor,
 * CreateRandomClothing, CreateRandomGem/Jewellery/ReligiousItem/Drug,
 * CreateRandomIngredient, CreateRandomBook and ItemHelper.
 * AssignStartingGear (MIT, Copyright (c) 2009-2023 Daggerfall Workshop).
 * Random draws happen in DFU's order so a seeded run is reproducible.
 * See docs/items/items.org.
 */

#include "librefall.h"
#include "items/lf-items-private.h"

/* the group index of @template_index inside @group, or -1 */
static gint
group_index_of(
	LfItemTemplateTable *templates,
	LfItemGroup          group,
	gint                 template_index
){
	guint count;
	guint i;

	count = lf_item_template_table_get_group_count(templates, group);
	for (i = 0; i < count; i++)
		if (lf_item_template_table_lookup(templates, group, (gint)i) == template_index)
			return (gint)i;
	return -1;
}

/* sets LF_ERROR_NOT_FOUND for a template outside @group */
static gboolean
check_index(
	gint          group_index,
	LfItemGroup   group,
	gint          template_index,
	GError      **error
){
	if (group_index >= 0)
		return TRUE;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
	            "template %d is not in group %s", template_index,
	            lf_enum_to_nick(LF_TYPE_ITEM_GROUP, (gint)group));
	return FALSE;
}

LfItem *
lf_item_builder_create_weapon(
	LfItemTemplateTable  *templates,
	gint                  template_index,
	gint                  material,
	LfMobileGender        gender,
	LfRandom             *random,
	GError              **error
){
	LfItem *item;
	gint group_index;

	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	g_return_val_if_fail(LF_IS_RANDOM(random), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	/* M11 (U11.3): a custom weapon is built as its base */
	if (lf_item_template_table_is_custom(templates, template_index) &&
	    lf_item_template_table_get_group(templates, template_index, NULL) == LF_ITEM_GROUP_WEAPONS)
		return lf_item_new_custom(templates, template_index, material, gender == LF_MOBILE_GENDER_FEMALE, error);
	group_index = group_index_of(templates, LF_ITEM_GROUP_WEAPONS, template_index);
	if (!check_index(group_index, LF_ITEM_GROUP_WEAPONS, template_index, error))
		return NULL;
	item = lf_item_new_with_gender(templates, LF_ITEM_GROUP_WEAPONS, group_index, material,
	                               gender == LF_MOBILE_GENDER_FEMALE, error);
	if (item != NULL && template_index == LF_ITEM_TEMPLATE_ARROW)
		lf_item_set_stack_count(item, lf_random_range(random, 1, 20 + 1));
	return item;
}

LfItem *
lf_item_builder_create_armor(
	LfItemTemplateTable  *templates,
	gint                  template_index,
	gint                  material,
	LfMobileGender        gender,
	LfRandom             *random,
	GError              **error
){
	LfItem *item;
	gint group_index;

	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	g_return_val_if_fail(LF_IS_RANDOM(random), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	/* M11 (U11.3): a custom piece is built as its base */
	if (lf_item_template_table_is_custom(templates, template_index) &&
	    lf_item_template_table_get_group(templates, template_index, NULL) == LF_ITEM_GROUP_ARMOR) {
		item = lf_item_new_custom(templates, template_index, material, gender == LF_MOBILE_GENDER_FEMALE,
		                          error);
		if (item != NULL)
			lf_item_randomize_armor_variant(item, random);
		return item;
	}
	group_index = group_index_of(templates, LF_ITEM_GROUP_ARMOR, template_index);
	if (!check_index(group_index, LF_ITEM_GROUP_ARMOR, template_index, error))
		return NULL;
	item = lf_item_new_with_gender(templates, LF_ITEM_GROUP_ARMOR, group_index, material,
	                               gender == LF_MOBILE_GENDER_FEMALE, error);
	if (item != NULL)
		lf_item_randomize_armor_variant(item, random);
	return item;
}

/*
 * lf_item_builder_create_random_weapon:
 * Draws the weapon, then its material (DFU draws the material for
 * arrows too), then an arrow stack size.
 */
LfItem *
lf_item_builder_create_random_weapon(
	LfItemTemplateTable *templates,
	gint                 player_level,
	LfMobileGender       gender,
	LfRandom            *random
){
	g_autoptr(GError) error = NULL;
	LfItem *item;
	guint count;
	gint group_index;
	gint material;

	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	g_return_val_if_fail(LF_IS_RANDOM(random), NULL);

	count = lf_item_template_table_get_group_count(templates, LF_ITEM_GROUP_WEAPONS);
	if (count == 0)
		return NULL;
	group_index = lf_random_range(random, 0, (gint)count);
	material = lf_formulas_random_weapon_material(player_level, random);
	if (material < 0 || material >= LF_ITEM_MATERIAL_COUNT)
		material = 0;
	item = lf_item_new_with_gender(templates, LF_ITEM_GROUP_WEAPONS, group_index, material,
	                               gender == LF_MOBILE_GENDER_FEMALE, &error);
	if (item == NULL) {
		g_warning("item builder: random weapon: %s", error->message);
		return NULL;
	}
	if (lf_item_get_template_index(item) == LF_ITEM_TEMPLATE_ARROW)
		lf_item_set_stack_count(item, lf_random_range(random, 1, 20 + 1));
	return item;
}

/* the armor material @material, or leather when the formula returned nonsense */
static gint
sane_armor_material(gint material)
{
	if (material == LF_ITEM_ARMOR_LEATHER || material == LF_ITEM_ARMOR_CHAIN ||
	    material == LF_ITEM_ARMOR_CHAIN2 ||
	    (material >= LF_ITEM_ARMOR_PLATE_BASE &&
	     material < LF_ITEM_ARMOR_PLATE_BASE + LF_ITEM_MATERIAL_COUNT))
		return material;
	return LF_ITEM_ARMOR_LEATHER;
}

/* DFU CreateRandomArmor: the piece, then its material; variant 0 */
LfItem *
lf_item_builder_create_random_armor(
	LfItemTemplateTable *templates,
	gint                 player_level,
	LfMobileGender       gender,
	LfRandom            *random
){
	g_autoptr(GError) error = NULL;
	LfItem *item;
	guint count;
	gint group_index;
	gint material;

	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	g_return_val_if_fail(LF_IS_RANDOM(random), NULL);

	count = lf_item_template_table_get_group_count(templates, LF_ITEM_GROUP_ARMOR);
	if (count == 0)
		return NULL;
	group_index = lf_random_range(random, 0, (gint)count);
	material = sane_armor_material(lf_formulas_random_armor_material(player_level, random));
	item = lf_item_new_with_gender(templates, LF_ITEM_GROUP_ARMOR, group_index, material,
	                               gender == LF_MOBILE_GENDER_FEMALE, &error);
	if (item == NULL)
		g_warning("item builder: random armor: %s", error->message);
	return item;
}

/* DFU CreateRandomClothing: piece, dye, variant (in that order) */
LfItem *
lf_item_builder_create_random_clothing(
	LfItemTemplateTable *templates,
	LfMobileGender       gender,
	LfRandom            *random
){
	g_autoptr(GError) error = NULL;
	const LfItemTemplate *template;
	LfItemGroup group;
	LfItem *item;
	guint count;
	gint group_index;

	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	g_return_val_if_fail(LF_IS_RANDOM(random), NULL);

	group = gender == LF_MOBILE_GENDER_FEMALE ? LF_ITEM_GROUP_WOMENS_CLOTHING :
	                                            LF_ITEM_GROUP_MENS_CLOTHING;
	count = lf_item_template_table_get_group_count(templates, group);
	if (count == 0)
		return NULL;
	group_index = lf_random_range(random, 0, (gint)count);
	item = lf_item_new_with_gender(templates, group, group_index, LF_ITEM_MATERIAL_NONE,
	                               gender == LF_MOBILE_GENDER_FEMALE, &error);
	if (item == NULL) {
		g_warning("item builder: random clothing: %s", error->message);
		return NULL;
	}
	lf_item_set_dye(item, lf_random_range(random, 0, LF_ITEM_DYE_CLOTHING_COUNT));
	template = lf_item_template_table_get_template(templates, lf_item_get_template_index(item));
	lf_item_set_variant(item, lf_random_range(random, 0, template != NULL ? (gint)template->variants : 0));
	return item;
}

LfItem *
lf_item_builder_create_random_from_group(
	LfItemTemplateTable *templates,
	LfItemGroup          group,
	LfRandom            *random
){
	guint count;

	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	g_return_val_if_fail(LF_IS_RANDOM(random), NULL);

	count = lf_item_template_table_get_group_count(templates, group);
	if (count == 0)
		return NULL;
	return lf_item_new(templates, group, lf_random_range(random, 0, (gint)count), NULL);
}

/* DFU CreateRandomBook (cover variant only; see the header) */
LfItem *
lf_item_builder_create_random_book(
	LfItemTemplateTable *templates,
	LfRandom            *random
){
	const LfItemTemplate *template;
	LfItem *item;

	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	g_return_val_if_fail(LF_IS_RANDOM(random), NULL);

	item = lf_item_new(templates, LF_ITEM_GROUP_BOOKS, 0, NULL);
	if (item == NULL)
		return NULL;
	template = lf_item_template_table_get_template(templates, lf_item_get_template_index(item));
	lf_item_set_variant(item, lf_random_range(random, 0, template != NULL ? (gint)template->variants : 0));
	return item;
}

/* =========================================================================
 * Starting gear (DFU ItemHelper.AssignStartingGear)
 * ========================================================================= */

/* reads a [template, material] pair node */
static gboolean
weapon_pair(
	GVariant *node,
	gint     *out_template,
	gint     *out_material
){
	g_autoptr(GVariant) first = NULL;
	g_autoptr(GVariant) second = NULL;
	gint64 template_index;
	gint64 material;

	if (lf_items_node_length(node) != 2)
		return FALSE;
	first = lf_items_node_element(node, 0);
	second = lf_items_node_element(node, 1);
	if (!lf_items_node_int(first, &template_index) || !lf_items_node_int(second, &material))
		return FALSE;
	*out_template = (gint)template_index;
	*out_material = (gint)material;
	return TRUE;
}

/* a clothing item of @group by template index (variant @variant, -1 random) */
static LfItem *
make_clothing(
	LfItemTemplateTable  *templates,
	LfItemGroup           group,
	gint                  template_index,
	gint                  variant,
	gboolean              female,
	LfRandom             *random,
	GError              **error
){
	const LfItemTemplate *template;
	LfItem *item;
	gint group_index;

	group_index = group_index_of(templates, group, template_index);
	if (!check_index(group_index, group, template_index, error))
		return NULL;
	item = lf_item_new_with_gender(templates, group, group_index, LF_ITEM_MATERIAL_NONE, female, error);
	if (item == NULL)
		return NULL;
	if (variant < 0) {
		/* ItemBuilder.CreateMensClothing with variant -1: a random one */
		template = lf_item_template_table_get_template(templates, template_index);
		variant = lf_random_range(random, 0, template != NULL ? (gint)template->variants : 0);
	}
	lf_item_set_variant(item, variant);
	return item;
}

/*
 * lf_item_builder_assign_starting_gear:
 * Builds every item first (any failure leaves the entity alone), then
 * adds them in DFU's order: spellbook, shirt, trousers (both worn),
 * weapon(s), and adds the gold.
 */
gboolean
lf_item_builder_assign_starting_gear(
	LfItemTemplateTable  *templates,
	LfEntity             *entity,
	gint                  class_index,
	gboolean              equip_weapon,
	LfRandom             *random,
	GError              **error
){
	g_autoptr(GPtrArray) items = NULL;
	g_autoptr(GVariant) weapons = NULL;
	g_autoptr(GVariant) weapon = NULL;
	g_autoptr(LfItem) shirt = NULL;
	g_autoptr(LfItem) pants = NULL;
	g_autoptr(LfItem) spellbook = NULL;
	g_autoptr(LfItem) main_weapon = NULL;
	GVariant *gear;
	LfItemCollection *collection;
	LfEquipTable *equipment;
	LfItemGroup clothing;
	gboolean female;
	gint64 value;
	gint64 gold;
	gint64 archer;
	gint template_index;
	gint material;
	gint group_index;
	guint i;

	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), FALSE);
	g_return_val_if_fail(LF_IS_ENTITY(entity), FALSE);
	g_return_val_if_fail(LF_IS_RANDOM(random), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	gear = lf_item_template_table_get_starting_gear(templates);
	if (gear == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "item-groups table: no starting-gear");
		return FALSE;
	}
	female = lf_entity_get_gender(entity) == LF_MOBILE_GENDER_FEMALE;
	clothing = female ? LF_ITEM_GROUP_WOMENS_CLOTHING : LF_ITEM_GROUP_MENS_CLOTHING;
	items = g_ptr_array_new_with_free_func(g_object_unref);

	/* --- spellbook (every character starts with one) --- */
	if (!lf_items_node_member_int(gear, "spellbook", &value)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "starting-gear: no spellbook");
		return FALSE;
	}
	group_index = group_index_of(templates, LF_ITEM_GROUP_MISC_ITEMS, (gint)value);
	if (!check_index(group_index, LF_ITEM_GROUP_MISC_ITEMS, (gint)value, error))
		return FALSE;
	spellbook = lf_item_new(templates, LF_ITEM_GROUP_MISC_ITEMS, group_index, error);
	if (spellbook == NULL)
		return FALSE;

	/* --- shirt (variant 0, random dye) and trousers (random variant) --- */
	if (!lf_items_node_member_int(gear, female ? "female-shirt" : "male-shirt", &value)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "starting-gear: no shirt");
		return FALSE;
	}
	shirt = make_clothing(templates, clothing, (gint)value, 0, female, random, error);
	if (shirt == NULL)
		return FALSE;
	if (!lf_items_node_member_int(gear, female ? "female-pants" : "male-pants", &value)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "starting-gear: no trousers");
		return FALSE;
	}
	pants = make_clothing(templates, clothing, (gint)value, -1, female, random, error);
	if (pants == NULL)
		return FALSE;
	/* DFU: the shirt dye is drawn after both pieces exist, then the
	 * trousers' variant is drawn a second time (RandomizeClothingVariant) */
	lf_item_set_dye(shirt, lf_random_range(random, 0, LF_ITEM_DYE_CLOTHING_COUNT));
	{
		const LfItemTemplate *template;

		template = lf_item_template_table_get_template(templates, lf_item_get_template_index(pants));
		lf_item_set_variant(pants, lf_random_range(random, 0,
			template != NULL ? (gint)template->variants : 0));
	}

	/* --- the class weapon --- */
	weapons = lf_items_node_member(gear, "class-weapons");
	if (class_index >= 0 && (gsize)class_index < lf_items_node_length(weapons))
		weapon = lf_items_node_element(weapons, (gsize)class_index);
	else
		weapon = lf_items_node_member(gear, "custom-weapon");
	if (!weapon_pair(weapon, &template_index, &material)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "starting-gear: no weapon for class %d", class_index);
		return FALSE;
	}
	main_weapon = lf_item_builder_create_weapon(templates, template_index, material,
	                                            lf_entity_get_gender(entity), random, error);
	if (main_weapon == NULL)
		return FALSE;

	/* --- the archer's extras: a battle axe and a quiver --- */
	if (lf_items_node_member_int(gear, "archer-class", &archer) && class_index == (gint)archer) {
		g_autoptr(GVariant) extra = NULL;
		LfItem *item;
		gint64 arrows;

		extra = lf_items_node_member(gear, "archer-extra-weapon");
		if (!weapon_pair(extra, &template_index, &material)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "starting-gear: bad archer-extra-weapon");
			return FALSE;
		}
		item = lf_item_builder_create_weapon(templates, template_index, material,
		                                     lf_entity_get_gender(entity), random, error);
		if (item == NULL)
			return FALSE;
		g_ptr_array_add(items, item);
		item = lf_item_builder_create_weapon(templates, LF_ITEM_TEMPLATE_ARROW, 0,
		                                     lf_entity_get_gender(entity), random, error);
		if (item == NULL)
			return FALSE;
		if (lf_items_node_member_int(gear, "archer-arrows", &arrows) && arrows > 0)
			lf_item_set_stack_count(item, (gint)arrows);
		g_ptr_array_add(items, item);
	}
	gold = 0;
	lf_items_node_member_int(gear, "gold", &gold);

	/* --- apply --- */
	collection = lf_entity_get_items(entity);
	equipment = lf_entity_get_equipment(entity);
	lf_item_collection_add(collection, spellbook);
	lf_item_collection_add(collection, shirt);
	lf_item_collection_add(collection, pants);
	lf_equip_table_equip(equipment, shirt, NULL);
	lf_equip_table_equip(equipment, pants, NULL);
	lf_item_collection_add(collection, main_weapon);
	if (equip_weapon)
		lf_equip_table_equip(equipment, main_weapon, NULL);
	for (i = 0; i < items->len; i++)
		lf_item_collection_add(collection, (LfItem *)g_ptr_array_index(items, i));
	lf_entity_set_gold(entity, lf_entity_get_gold(entity) + (gint)CLAMP(gold, 0, G_MAXINT / 2));
	return TRUE;
}
