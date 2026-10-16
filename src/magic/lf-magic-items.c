/*
 * lf-magic-items.c - magic items and artifacts from MAGIC.DEF
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 U5.5 (m5-items).  Ports Daggerfall Unity's
 * ItemBuilder.CreateRandomMagicItem / CreateRegularMagicItem (base item
 * by the template's group class, the MAGIC.DEF name, enchantments, uses
 * and worth), DaggerfallUnityItem.SetArtifact (the artifact's base
 * template, material, worth, uses, image and flags), ItemHelper's
 * artifact templates and image indices (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop).  Templates and names come from the
 * user's MAGIC.DEF at run time; worth numbers from
 * data/tables/enchantments.yaml.  See docs/items/magic.org.
 */

#include "librefall.h"
#include "items/lf-magic-items-private.h"

#include <string.h>

#define SESSION_KEY "lf-magic-items-session"

/* DFU CreateRegularMagicItem's base groups of template group classes 0 and 1 */
static const LfItemGroup regular_groups0[] = {
	LF_ITEM_GROUP_ARMOR, LF_ITEM_GROUP_WEAPONS, LF_ITEM_GROUP_MENS_CLOTHING,
	LF_ITEM_GROUP_RELIGIOUS_ITEMS, LF_ITEM_GROUP_WOMENS_CLOTHING, LF_ITEM_GROUP_GEMS,
	LF_ITEM_GROUP_JEWELLERY
};
static const LfItemGroup regular_groups1[] = {
	LF_ITEM_GROUP_ARMOR, LF_ITEM_GROUP_WEAPONS, LF_ITEM_GROUP_MENS_CLOTHING,
	LF_ITEM_GROUP_WOMENS_CLOTHING, LF_ITEM_GROUP_JEWELLERY
};

/* rerolls of an arrow before a weapon base gives up (DFU loops forever) */
#define ARROW_REROLLS (64)

/* =========================================================================
 * The session behind a template table
 * ========================================================================= */

static void
weak_ref_free(gpointer data)
{
	g_weak_ref_clear((GWeakRef *)data);
	g_free(data);
}

void
lf_magic_items_set_session(
	LfItemTemplateTable *templates,
	LfSession           *session
){
	GWeakRef *ref;

	g_return_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates));
	g_return_if_fail(session == NULL || LF_IS_SESSION(session));

	if (session == NULL) {
		g_object_set_data(G_OBJECT(templates), SESSION_KEY, NULL);
		return;
	}
	ref = g_new0(GWeakRef, 1);
	g_weak_ref_init(ref, session);
	g_object_set_data_full(G_OBJECT(templates), SESSION_KEY, ref, weak_ref_free);
}

LfSession *
lf_magic_items_get_session(LfItemTemplateTable *templates)
{
	g_autoptr(LfSession) session = NULL;
	GWeakRef *ref;

	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);

	ref = (GWeakRef *)g_object_get_data(G_OBJECT(templates), SESSION_KEY);
	if (ref == NULL)
		return NULL;
	/* the session owns the templates: it outlives every caller here */
	session = (LfSession *)g_weak_ref_get(ref);
	return session;
}

/* =========================================================================
 * Artifacts
 * ========================================================================= */

/* TRUE for an artifact template */
static gboolean
is_artifact(const LfMagicItemTemplate *template)
{
	return template != NULL && template->type != (guint)LF_MAGIC_ITEM_TYPE_REGULAR;
}

gint
lf_magic_items_artifact_index(
	LfMagicDef *magic_def,
	guint       index
){
	gint artifact;
	guint i;

	g_return_val_if_fail(LF_IS_MAGIC_DEF(magic_def), -1);

	if (index >= lf_magic_def_get_count(magic_def) ||
	    !is_artifact(lf_magic_def_get_template(magic_def, index)))
		return -1;
	artifact = 0;
	for (i = 0; i < index; i++)
		if (is_artifact(lf_magic_def_get_template(magic_def, i)))
			artifact++;
	return artifact;
}

gint
lf_magic_items_find_artifact(
	LfMagicDef  *magic_def,
	const gchar *name
){
	g_autofree gchar *wanted = NULL;
	guint i;

	g_return_val_if_fail(LF_IS_MAGIC_DEF(magic_def), -1);
	g_return_val_if_fail(name != NULL, -1);

	wanted = g_utf8_casefold(name, -1);
	for (i = 0; i < lf_magic_def_get_count(magic_def); i++) {
		const LfMagicItemTemplate *template;
		g_autofree gchar *have = NULL;

		template = lf_magic_def_get_template(magic_def, i);
		if (!is_artifact(template) || template->name == NULL)
			continue;
		have = g_utf8_casefold(template->name, -1);
		if (strcmp(have, wanted) == 0)
			return (gint)i;
	}
	return -1;
}

guint
lf_magic_items_get_artifact_count(LfMagicDef *magic_def)
{
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_MAGIC_DEF(magic_def), 0);

	count = 0;
	for (i = 0; i < lf_magic_def_get_count(magic_def); i++)
		if (is_artifact(lf_magic_def_get_template(magic_def, i)))
			count++;
	return count;
}

/* =========================================================================
 * Worth (CreateRegularMagicItem)
 * ========================================================================= */

gint
lf_magic_items_get_value(
	const LfMagicItemTemplate *template,
	LfSpellsStd               *spells,
	LfEnemyCatalog            *enemies
){
	gint value;
	guint i;

	g_return_val_if_fail(template != NULL, 0);

	value = 0;
	for (i = 0; i < LF_MAGIC_ITEM_ENCHANTMENT_COUNT; i++) {
		gint type;
		gint param;

		type = template->enchantment_types[i];
		param = template->enchantment_params[i];
		/* empty slots and the side effects add nothing */
		if (type < 0 || type >= (gint)LF_ENCHANTMENT_TYPE_ITEM_DETERIORATES)
			continue;
		switch ((LfEnchantmentType)type) {
		case LF_ENCHANTMENT_TYPE_CAST_WHEN_USED:
		case LF_ENCHANTMENT_TYPE_CAST_WHEN_HELD:
		case LF_ENCHANTMENT_TYPE_CAST_WHEN_STRIKES:
			/* the spell's enchantment points */
			value += lf_enchant_spell_enchant_cost(spells, param);
			break;
		case LF_ENCHANTMENT_TYPE_REPAIRS_OBJECTS:
		case LF_ENCHANTMENT_TYPE_ABSORBS_SPELLS:
		case LF_ENCHANTMENT_TYPE_ENHANCES_SKILL:
		case LF_ENCHANTMENT_TYPE_FEATHER_WEIGHT:
		case LF_ENCHANTMENT_TYPE_STRENGTHENS_ARMOR:
			/* powers without parameter points */
			value += lf_enchant_table_non_param_cost(type);
			break;
		case LF_ENCHANTMENT_TYPE_SOUL_BOUND:
			/* the bound soul's points */
			if (enemies != NULL) {
				const LfMobileEnemy *mobile;

				mobile = lf_enemy_catalog_lookup(enemies, param);
				if (mobile != NULL)
					value += mobile->soul_points;
			}
			break;
		default:
			/* powers with a parameter */
			value += lf_enchant_table_param_cost(type, param);
			break;
		}
	}
	return value;
}

/* =========================================================================
 * Creating the items
 * ========================================================================= */

/*
 * restyle:
 * Condition, worth, weight and image through the item's saved state (an
 * LfItem has no setters for them; the state round trip is its validated
 * path).  Negative values keep the item's own.
 */
static LfItem *
restyle(
	LfItem   *item,
	gint      uses,
	gint      value,
	gdouble   weight,
	gint      archive,
	gint      record,
	GError  **error
){
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) edited = NULL;
	GVariantDict dict;

	state = lf_item_save_state(item);
	g_variant_dict_init(&dict, state);
	if (uses >= 0) {
		g_variant_dict_insert(&dict, "condition", "i", uses);
		g_variant_dict_insert(&dict, "max-condition", "i", uses);
	}
	if (value >= 0)
		g_variant_dict_insert(&dict, "value", "i", value);
	if (weight >= 0.0)
		g_variant_dict_insert(&dict, "weight", "d", weight);
	if (archive >= 0) {
		g_variant_dict_insert(&dict, "archive", "i", archive);
		g_variant_dict_insert(&dict, "record", "i", record);
	}
	edited = g_variant_ref_sink(g_variant_dict_end(&dict));
	return lf_item_new_from_state(lf_item_get_templates(item), edited, error);
}

/* the template's classic enchantments onto @item (empty slots skipped) */
static void
add_enchantments(
	LfItem                    *item,
	const LfMagicItemTemplate *template
){
	guint i;

	for (i = 0; i < LF_MAGIC_ITEM_ENCHANTMENT_COUNT; i++)
		if (template->enchantment_types[i] >= 0)
			lf_item_add_enchantment(item, template->enchantment_types[i],
			                        template->enchantment_params[i]);
}

/* a random weapon that is not an arrow (no magic arrows exist) */
static LfItem *
random_weapon(
	LfItemTemplateTable *templates,
	gint                 level,
	LfMobileGender       gender,
	LfRandom            *random
){
	LfItem *item;
	guint tries;

	item = lf_item_builder_create_random_weapon(templates, level, gender, random);
	for (tries = 0; item != NULL && tries < ARROW_REROLLS &&
	     lf_item_get_template_index(item) == LF_ITEM_TEMPLATE_ARROW; tries++) {
		g_object_unref(item);
		item = lf_item_builder_create_random_weapon(templates, level, gender, random);
	}
	return item;
}

/*
 * create_regular:
 * DFU CreateRegularMagicItem: the group class picks the base group
 * (class 0: seven groups, class 1: five, class 2: weapons, anything else
 * jewellery as DFU's fall-through), the base item is random in it; the
 * MAGIC.DEF name, enchantments, uses as condition and the worth replace
 * the base's.  Regular magic items are found unidentified.
 */
static LfItem *
create_regular(
	const LfMagicItemTemplate  *template,
	LfItemTemplateTable        *templates,
	gint                        level,
	LfMobileGender              gender,
	LfSpellsStd                *spells,
	LfEnemyCatalog             *enemies,
	LfRandom                   *random,
	GError                    **error
){
	g_autoptr(LfItem) base = NULL;
	LfItemGroup group;
	LfItem *item;

	/* --- the base group --- */
	if (template->group == 0)
		group = regular_groups0[lf_random_range(random, 0, (gint)G_N_ELEMENTS(regular_groups0))];
	else if (template->group == 1)
		group = regular_groups1[lf_random_range(random, 0, (gint)G_N_ELEMENTS(regular_groups1))];
	else if (template->group == 2)
		group = LF_ITEM_GROUP_WEAPONS;
	else
		group = LF_ITEM_GROUP_JEWELLERY;

	/* --- the base item --- */
	switch (group) {
	case LF_ITEM_GROUP_WEAPONS:
		base = random_weapon(templates, level, gender, random);
		break;
	case LF_ITEM_GROUP_ARMOR:
		base = lf_item_builder_create_random_armor(templates, level, gender, random);
		break;
	case LF_ITEM_GROUP_MENS_CLOTHING:
	case LF_ITEM_GROUP_WOMENS_CLOTHING:
		base = lf_item_builder_create_random_clothing(templates, gender, random);
		break;
	case LF_ITEM_GROUP_RELIGIOUS_ITEMS:
	case LF_ITEM_GROUP_GEMS:
	case LF_ITEM_GROUP_JEWELLERY:
	default:
		base = lf_item_builder_create_random_from_group(templates, group, random);
		break;
	}
	if (base == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "magic item \"%s\": no base item in group %d", template->name, (gint)group);
		return NULL;
	}

	/* --- the magic --- */
	item = restyle(base, template->uses, lf_magic_items_get_value(template, spells, enemies),
	               -1.0, -1, -1, error);
	if (item == NULL)
		return NULL;
	lf_item_set_custom_name(item, template->name);
	add_enchantments(item, template);
	lf_item_set_identified(item, FALSE);
	return item;
}

/*
 * create_artifact:
 * DFU SetArtifact: the template's group and group index are the base
 * (armor materials are plate materials), the MAGIC.DEF worth, uses as
 * condition, the base template's weight without material scaling, the
 * artifact image of the player's gender; artifacts are identified.
 */
static LfItem *
create_artifact(
	LfMagicDef                 *magic_def,
	guint                       index,
	const LfMagicItemTemplate  *template,
	LfItemTemplateTable        *templates,
	LfMobileGender              gender,
	GError                    **error
){
	g_autoptr(LfItem) base = NULL;
	const LfItemTemplate *base_template;
	gint artifact;
	gint archive;
	gint record;
	LfItem *item;

	switch ((LfItemGroup)template->group) {
	case LF_ITEM_GROUP_WEAPONS:
		base = lf_item_new_weapon(templates, (gint)template->group_index,
		                          (gint)template->material, error);
		break;
	case LF_ITEM_GROUP_ARMOR:
		base = lf_item_new_armor(templates, (gint)template->group_index,
		                         LF_ITEM_ARMOR_PLATE_BASE + (gint)template->material, error);
		break;
	default:
		base = lf_item_new(templates, (LfItemGroup)template->group,
		                   (gint)template->group_index, error);
		break;
	}
	if (base == NULL)
		return NULL;

	artifact = lf_magic_items_artifact_index(magic_def, index);
	archive = -1;
	record = -1;
	if (!lf_enchant_table_artifact_texture(artifact, gender == LF_MOBILE_GENDER_FEMALE,
	                                       &archive, &record)) {
		archive = -1;
		record = -1;
	}
	base_template = lf_item_template_table_get_template(templates,
	                                                    lf_item_get_template_index(base));
	item = restyle(base, template->uses, template->value,
	               base_template != NULL ? base_template->base_weight : -1.0,
	               archive, record, error);
	if (item == NULL)
		return NULL;
	lf_item_set_custom_name(item, template->name);
	add_enchantments(item, template);
	lf_item_set_artifact(item, (gint)index);
	lf_item_set_identified(item, TRUE);
	return item;
}

LfItem *
lf_magic_items_create_full(
	LfMagicDef           *magic_def,
	guint                 index,
	LfItemTemplateTable  *templates,
	gint                  player_level,
	LfMobileGender        gender,
	LfSpellsStd          *spells,
	LfEnemyCatalog       *enemies,
	LfRandom             *random,
	GError              **error
){
	const LfMagicItemTemplate *template;

	g_return_val_if_fail(LF_IS_MAGIC_DEF(magic_def), NULL);
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	g_return_val_if_fail(LF_IS_RANDOM(random), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	template = lf_magic_def_get_template(magic_def, index);
	if (template == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "MAGIC.DEF has no template %u (of %u)", index, lf_magic_def_get_count(magic_def));
		return NULL;
	}
	if (is_artifact(template))
		return create_artifact(magic_def, index, template, templates, gender, error);
	return create_regular(template, templates, MAX(player_level, 1), gender, spells, enemies,
	                      random, error);
}

LfItem *
lf_magic_items_create_random_full(
	LfMagicDef           *magic_def,
	LfItemTemplateTable  *templates,
	gint                  player_level,
	LfMobileGender        gender,
	LfSpellsStd          *spells,
	LfEnemyCatalog       *enemies,
	LfRandom             *random,
	GError              **error
){
	g_autoptr(GArray) regular = NULL;
	guint chosen;
	guint i;

	g_return_val_if_fail(LF_IS_MAGIC_DEF(magic_def), NULL);
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	g_return_val_if_fail(LF_IS_RANDOM(random), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	/* DFU narrows MAGIC.DEF to the regular templates and draws one */
	regular = g_array_new(FALSE, FALSE, sizeof(guint));
	for (i = 0; i < lf_magic_def_get_count(magic_def); i++)
		if (!is_artifact(lf_magic_def_get_template(magic_def, i)))
			g_array_append_val(regular, i);
	if (regular->len == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "MAGIC.DEF has no regular magic items");
		return NULL;
	}
	chosen = g_array_index(regular, guint, lf_random_range(random, 0, (gint)regular->len));
	return lf_magic_items_create_full(magic_def, chosen, templates, player_level, gender,
	                                  spells, enemies, random, error);
}

/* the session's spells, catalog and player gender behind @templates */
static void
session_context(
	LfItemTemplateTable  *templates,
	LfSpellsStd         **out_spells,
	LfEnemyCatalog      **out_enemies,
	LfMobileGender       *out_gender
){
	LfSession *session;
	LfPlayer *player;

	*out_spells = lf_effect_registry_get_standard_spells(lf_effect_registry_get_default());
	*out_enemies = NULL;
	*out_gender = LF_MOBILE_GENDER_MALE;
	session = lf_magic_items_get_session(templates);
	if (session == NULL)
		return;
	if (lf_session_get_magic(session) != NULL)
		*out_spells = lf_magic_get_spells(lf_session_get_magic(session));
	*out_enemies = lf_session_get_enemies(session);
	player = lf_session_get_player(session);
	if (player != NULL && lf_entity_get_gender(LF_ENTITY(player)) == LF_MOBILE_GENDER_FEMALE)
		*out_gender = LF_MOBILE_GENDER_FEMALE;
}

LfItem *
lf_magic_items_create(
	LfMagicDef           *magic_def,
	guint                 index,
	LfItemTemplateTable  *templates,
	gint                  player_level,
	LfRandom             *random,
	GError              **error
){
	LfSpellsStd *spells;
	LfEnemyCatalog *enemies;
	LfMobileGender gender;

	g_return_val_if_fail(LF_IS_MAGIC_DEF(magic_def), NULL);
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	g_return_val_if_fail(LF_IS_RANDOM(random), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	session_context(templates, &spells, &enemies, &gender);
	return lf_magic_items_create_full(magic_def, index, templates, player_level, gender, spells,
	                                  enemies, random, error);
}

LfItem *
lf_magic_items_create_random(
	LfMagicDef           *magic_def,
	LfItemTemplateTable  *templates,
	gint                  player_level,
	LfRandom             *random,
	GError              **error
){
	LfSpellsStd *spells;
	LfEnemyCatalog *enemies;
	LfMobileGender gender;

	g_return_val_if_fail(LF_IS_MAGIC_DEF(magic_def), NULL);
	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	g_return_val_if_fail(LF_IS_RANDOM(random), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	session_context(templates, &spells, &enemies, &gender);
	return lf_magic_items_create_random_full(magic_def, templates, player_level, gender, spells,
	                                         enemies, random, error);
}
