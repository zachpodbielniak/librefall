/*
 * test-items.c - items, equipment, loot and containers (M3, U3.4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: item tables are built from synthetic templates and the
 * shipped data/tables/item-groups.yaml and loot.yaml (fixtures/
 * lf-test-items.c).  The rolls and stacking rules of the other M3
 * units (LfRandom, lf_formulas_is_item_stackable()) are real and
 * asserted; the helpers below check that they are.
 */

#include <librefall.h>
#include <libregnum.h>

#include <math.h>
#include <string.h>

#include "items/lf-items-private.h"
#include "fixtures/lf-test-items.h"
#include "fixtures/lf-test-session.h"

/* =========================================================================
 * Helpers
 * ========================================================================= */

/* TRUE once U3.2's LfRandom landed (the stub has no state) */
static gboolean
random_is_real(void)
{
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(GVariant) state = NULL;

	random = lf_random_new(1);
	state = lf_random_get_state(random);
	return state != NULL;
}

/* TRUE once U3.2's lf_formulas_is_item_stackable() landed */
static gboolean
stacking_is_real(LfItemTemplateTable *table)
{
	g_autoptr(LfItem) gold = NULL;

	gold = lf_item_new_gold(table, 1);
	return lf_formulas_is_item_stackable(gold);
}

/* a weapon of template @template_index */
static LfItem *
weapon(
	LfItemTemplateTable *table,
	gint                 template_index,
	gint                 material
){
	g_autoptr(GError) error = NULL;
	LfItem *item;

	item = lf_item_new_weapon(table, template_index - 113, material, &error);
	g_assert_no_error(error);
	g_assert_nonnull(item);
	return item;
}

/* an armor piece of template @template_index */
static LfItem *
armor(
	LfItemTemplateTable *table,
	gint                 template_index,
	gint                 material
){
	g_autoptr(GError) error = NULL;
	LfItem *item;

	item = lf_item_new_armor(table, template_index - 102, material, &error);
	g_assert_no_error(error);
	g_assert_nonnull(item);
	return item;
}

/* counts items of @group in @items */
static guint
count_group(
	LfItemCollection *items,
	LfItemGroup       group
){
	guint count;
	guint i;

	count = 0;
	for (i = 0; i < lf_item_collection_get_count(items); i++)
		if (lf_item_get_group(lf_item_collection_get_item(items, i)) == group)
			count++;
	return count;
}

/* a monster enemy without a catalog (U3.3's lf_enemy_new is not needed) */
static LfEnemy *
bare_enemy(
	const gchar *name,
	guint64      load_id
){
	LfEnemy *enemy;

	enemy = (LfEnemy *)g_object_new(LF_TYPE_ENEMY, "kind", LF_ENTITY_KIND_MONSTER, NULL);
	lf_entity_set_name(LF_ENTITY(enemy), name);
	lf_entity_set_load_id(LF_ENTITY(enemy), load_id);
	return enemy;
}

/* records hook nicks and the last item-picked-up fields */
typedef struct {
	GString *order;
	gint64   uid;
	gint64   count;
	gint64   container;
	gchar   *name;
	gchar   *group;
	gchar   *reason;
	gint64   load_id;
} HookLog;

static gboolean
on_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	HookLog *log;

	log = (HookLog *)user_data;
	if (log->order->len > 0)
		g_string_append_c(log->order, ',');
	g_string_append(log->order, lf_enum_to_nick(LF_TYPE_HOOK_POINT, (gint)lf_hook_event_get_point(event)));
	if (lf_hook_event_get_point(event) == LF_HOOK_ITEM_PICKED_UP) {
		g_assert_true(LF_IS_ITEM(lf_hook_event_get_subject(event)));
		log->uid = lf_hook_event_get_int(event, "uid", -1);
		log->count = lf_hook_event_get_int(event, "count", -1);
		log->container = lf_hook_event_get_int(event, "container-load-id", -1);
		g_free(log->name);
		log->name = g_strdup(lf_hook_event_get_string(event, "name"));
		g_free(log->group);
		log->group = g_strdup(lf_hook_event_get_string(event, "group"));
	} else {
		g_free(log->reason);
		log->reason = g_strdup(lf_hook_event_get_string(event, "reason"));
		log->load_id = lf_hook_event_get_int(event, "load-id", -1);
	}
	return FALSE;
}

static void
hook_log_clear(HookLog *log)
{
	g_string_free(log->order, TRUE);
	g_free(log->name);
	g_free(log->group);
	g_free(log->reason);
}

/* =========================================================================
 * Template table
 * ========================================================================= */

static void
test_template_layout(void)
{
	g_autoptr(LfItemTemplateTable) table = NULL;
	gint group_index;

	table = lf_ti_template_table();
	g_assert_null(lf_item_template_table_get_items_file(table));
	g_assert_cmpuint(lf_item_template_table_get_count(table), ==, LF_TI_TEMPLATE_COUNT);
	g_assert_cmpstr(lf_item_template_table_get_template(table, 113)->name, ==, "TestItem113");
	g_assert_null(lf_item_template_table_get_template(table, -1));
	g_assert_null(lf_item_template_table_get_template(table, LF_TI_TEMPLATE_COUNT));

	/* group index -> template index (DFU enum order) */
	g_assert_cmpint(lf_item_template_table_lookup(table, LF_ITEM_GROUP_WEAPONS, 0), ==, 113);
	g_assert_cmpint(lf_item_template_table_lookup(table, LF_ITEM_GROUP_WEAPONS, 18), ==, 131);
	g_assert_cmpint(lf_item_template_table_lookup(table, LF_ITEM_GROUP_WEAPONS, 19), ==, -1);
	g_assert_cmpint(lf_item_template_table_lookup(table, LF_ITEM_GROUP_PLANT_INGREDIENTS2, 9), ==, 21);
	g_assert_cmpint(lf_item_template_table_lookup(table, LF_ITEM_GROUP_MISC_ITEMS, 8), ==, 287);
	g_assert_cmpint(lf_item_template_table_lookup(table, LF_ITEM_GROUP_NONE, 0), ==, -1);
	g_assert_cmpuint(lf_item_template_table_get_group_count(table, LF_ITEM_GROUP_ARMOR), ==, 11);
	g_assert_cmpuint(lf_item_template_table_get_group_count(table, LF_ITEM_GROUP_BOOKS), ==, 4);
	g_assert_cmpuint(lf_item_template_table_get_group_count(table, LF_ITEM_GROUP_MAGIC_ITEMS), ==, 0);
	g_assert_cmpuint(lf_item_template_table_get_group_count(table, LF_ITEM_GROUP_NONE), ==, 0);

	/* template -> primary group */
	g_assert_cmpint(lf_item_template_table_get_group(table, 113, &group_index), ==, LF_ITEM_GROUP_WEAPONS);
	g_assert_cmpint(group_index, ==, 0);
	g_assert_cmpint(lf_item_template_table_get_group(table, 276, &group_index), ==, LF_ITEM_GROUP_CURRENCY);
	g_assert_cmpint(group_index, ==, 0);
	g_assert_cmpint(lf_item_template_table_get_group(table, 287, &group_index), ==, LF_ITEM_GROUP_MAPS);
	g_assert_cmpint(lf_item_template_table_get_group(table, 9, &group_index), ==, LF_ITEM_GROUP_PLANT_INGREDIENTS1);
	g_assert_cmpint(lf_item_template_table_get_group(table, 99, &group_index), ==, LF_ITEM_GROUP_NONE);
	g_assert_cmpint(group_index, ==, -1);
	g_assert_cmpint(lf_item_template_table_get_group(table, 9999, NULL), ==, LF_ITEM_GROUP_NONE);

	/* equip slots, weapon types, skills */
	g_assert_cmpint(lf_item_template_table_get_equip_slot(table, 102), ==, LF_EQUIP_SLOT_CHEST_ARMOR);
	g_assert_cmpint(lf_item_template_table_get_equip_slot(table, 112), ==, LF_EQUIP_SLOT_LEFT_HAND);
	g_assert_cmpint(lf_item_template_table_get_equip_slot(table, 113), ==, LF_EQUIP_SLOT_RIGHT_HAND);
	g_assert_cmpint(lf_item_template_table_get_equip_slot(table, 135), ==, LF_EQUIP_SLOT_RING0);
	g_assert_cmpint(lf_item_template_table_get_equip_slot(table, 154), ==, LF_EQUIP_SLOT_CLOAK2);
	g_assert_cmpint(lf_item_template_table_get_equip_slot(table, 3), ==, LF_EQUIP_SLOT_CRYSTAL0);
	g_assert_cmpint(lf_item_template_table_get_equip_slot(table, 131), ==, LF_EQUIP_SLOT_NONE);
	g_assert_cmpint(lf_item_template_table_get_equip_slot(table, 140), ==, LF_EQUIP_SLOT_NONE);
	g_assert_cmpint(lf_item_template_table_get_weapon_type(table, 113), ==, LF_WEAPON_TYPE_DAGGER);
	g_assert_cmpint(lf_item_template_table_get_weapon_type(table, 114), ==, LF_WEAPON_TYPE_LONG_BLADE);
	g_assert_cmpint(lf_item_template_table_get_weapon_type(table, 128), ==, LF_WEAPON_TYPE_BATTLEAXE);
	g_assert_cmpint(lf_item_template_table_get_weapon_type(table, 130), ==, LF_WEAPON_TYPE_BOW);
	g_assert_cmpint(lf_item_template_table_get_weapon_type(table, 131), ==, LF_WEAPON_TYPE_NONE);
	g_assert_cmpint(lf_item_template_table_get_weapon_type(table, 102), ==, LF_WEAPON_TYPE_NONE);
	g_assert_cmpint(lf_item_template_table_get_skill(table, 114), ==, LF_SKILL_SHORT_BLADE);
	g_assert_cmpint(lf_item_template_table_get_skill(table, 121), ==, LF_SKILL_LONG_BLADE);
	g_assert_cmpint(lf_item_template_table_get_skill(table, 115), ==, LF_SKILL_BLUNT_WEAPON);
	g_assert_cmpint(lf_item_template_table_get_skill(table, 127), ==, LF_SKILL_AXE);
	g_assert_cmpint(lf_item_template_table_get_skill(table, 129), ==, LF_SKILL_ARCHERY);
	g_assert_cmpint(lf_item_template_table_get_skill(table, 131), ==, LF_SKILL_NONE);
	g_assert_cmpint(lf_item_template_table_get_skill(table, 0), ==, LF_SKILL_NONE);

	/* rules the other item types read */
	g_assert_true(lf_item_template_table_has_no_encumbrance(table, 287));
	g_assert_true(lf_item_template_table_has_no_encumbrance(table, 94));
	g_assert_false(lf_item_template_table_has_no_encumbrance(table, 113));
	g_assert_true(lf_item_template_table_is_cloak(table, 191));
	g_assert_false(lf_item_template_table_is_cloak(table, 190));
	g_assert_true(lf_item_template_table_is_armor_piece(table, LF_ITEM_GROUP_ARMOR, 102));
	g_assert_true(lf_item_template_table_is_armor_piece(table, LF_ITEM_GROUP_MENS_CLOTHING, 149));
	g_assert_false(lf_item_template_table_is_armor_piece(table, LF_ITEM_GROUP_MENS_CLOTHING, 150));
	g_assert_nonnull(lf_item_template_table_get_starting_gear(table));
}

/* replaces "@from" by "@to" once in item-groups.yaml and builds a table */
static LfItemTemplateTable *
patched_table(
	const gchar  *from,
	const gchar  *to,
	GError      **error
){
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	g_autoptr(GString) patched = NULL;
	g_autoptr(GVariant) data = NULL;
	LfItemTemplate *templates;
	LfItemTemplateTable *table;

	path = g_build_filename(LF_DEV_PROJECT_DIR, "data", "tables", "item-groups.yaml", NULL);
	g_assert_true(g_file_get_contents(path, &text, NULL, NULL));
	patched = g_string_new(text);
	g_assert_cmpuint(g_string_replace(patched, from, to, 1), ==, 1);
	data = lf_ti_yaml_data(patched->str);
	templates = lf_ti_templates();
	table = lf_item_template_table_new_from_data(NULL, templates, LF_TI_TEMPLATE_COUNT, data, error);
	lf_ti_templates_free(templates);
	return table;
}

static void
test_template_layout_errors(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(GVariant) data = NULL;
	g_autoptr(GVariant) not_mapping = NULL;
	LfItemTemplate *templates;
	struct {
		const gchar *from;
		const gchar *to;
	} cases[] = {
		{ "templates: [78, 79, 80, 81]", "templates: [78, 79, 80, 9999]" },
		{ "group: drugs", "group: sweets" },
		{ "group: maps", "group: drugs" },
		{ "slot: crystal0", "slot: pocket" },
		{ "hands: either", "hands: three" },
		{ "weight: [4, 5, 4, 4, 3, 4, 4, 2, 4, 5]", "weight: [4, 5]" },
		{ "weapon-type: dagger", "weapon-type: spoon" },
		{ "parts: [left-arm, hands]", "parts: [tail]" },
		{ "template: 276\n      group: currency", "template: 276\n      group: maps" },
		{ "armor-archive-male: 249", "armor-archive-boy: 249" },
	};
	guint i;

	/* a missing table is "not found" (the session only degrades) */
	{
		g_autoptr(LfItemsFile) items = NULL;
		g_autoptr(LfTables) tables = NULL;

		items = (LfItemsFile *)g_object_new(LF_TYPE_ITEMS_FILE, NULL);
		tables = lf_tables_new();
		table = lf_item_template_table_new(items, tables, &error);
		g_assert_null(table);
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
		g_clear_error(&error);
	}

	/* every broken layout is invalid data */
	for (i = 0; i < G_N_ELEMENTS(cases); i++) {
		table = patched_table(cases[i].from, cases[i].to, &error);
		if (table != NULL || !g_error_matches(error, LF_ERROR, LF_ERROR_INVALID_DATA))
			g_error("case %u (%s) was accepted", i, cases[i].to);
		g_clear_error(&error);
	}

	/* the data must be a mapping and there must be templates */
	templates = lf_ti_templates();
	not_mapping = g_variant_ref_sink(g_variant_new_int64(3));
	table = lf_item_template_table_new_from_data(NULL, templates, LF_TI_TEMPLATE_COUNT, not_mapping, &error);
	g_assert_null(table);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	data = lf_ti_table_data("item-groups");
	table = lf_item_template_table_new_from_data(NULL, templates, 0, data, &error);
	g_assert_null(table);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* templates must carry their own index */
	templates[5].index = 6;
	table = lf_item_template_table_new_from_data(NULL, templates, LF_TI_TEMPLATE_COUNT, data, &error);
	g_assert_null(table);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	lf_ti_templates_free(templates);
}

/* =========================================================================
 * Items
 * ========================================================================= */

static void
test_item_weapons(void)
{
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(LfItem) iron = NULL;
	g_autoptr(LfItem) steel = NULL;
	g_autoptr(LfItem) daedric = NULL;
	g_autoptr(LfItem) arrows = NULL;
	g_autoptr(LfItem) claymore = NULL;
	g_autoptr(LfItem) female = NULL;
	g_autoptr(LfItem) bad = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *name = NULL;
	gint archive;
	gint record;

	table = lf_ti_template_table();

	/* iron dagger: template 113 (1.25 kg, 123 gold, 100 hp) */
	iron = weapon(table, 113, 0);
	g_assert_true(lf_item_get_templates(iron) == table);
	g_assert_cmpuint(lf_item_get_uid(iron), >, 0);
	g_assert_cmpint(lf_item_get_template_index(iron), ==, 113);
	g_assert_cmpint(lf_item_get_group(iron), ==, LF_ITEM_GROUP_WEAPONS);
	g_assert_cmpint(lf_item_get_group_index(iron), ==, 0);
	g_assert_cmpint(lf_item_get_material(iron), ==, 0);
	/* value * 3 * 1; weight round(5 * 4 / 4) / 4; condition 100 * 4 / 4 */
	g_assert_cmpint(lf_item_get_value(iron), ==, 123 * 3);
	g_assert_cmpfloat_with_epsilon(lf_item_get_weight(iron), 1.25, 1e-9);
	g_assert_cmpint(lf_item_get_max_condition(iron), ==, 100);
	g_assert_cmpint(lf_item_get_condition(iron), ==, 100);
	g_assert_cmpint(lf_item_get_dye(iron), ==, 15);
	name = lf_item_get_name(iron);
	g_assert_cmpstr(name, ==, "Iron TestItem113");
	g_clear_pointer(&name, g_free);
	g_assert_true(lf_item_is_weapon(iron));
	g_assert_false(lf_item_is_two_handed(iron));
	g_assert_false(lf_item_is_shield(iron));
	g_assert_cmpint(lf_item_get_weapon_type(iron), ==, LF_WEAPON_TYPE_DAGGER);
	g_assert_cmpint(lf_item_get_equip_slot(iron), ==, LF_EQUIP_SLOT_RIGHT_HAND);
	g_assert_cmpint(lf_item_get_armor_value(iron), ==, 0);

	/* steel: value x2, weight 5 quarters * 5 / 4 = 6.25 -> 6 quarters, condition x6/4 */
	steel = weapon(table, 113, 1);
	g_assert_cmpint(lf_item_get_value(steel), ==, 123 * 3 * 2);
	g_assert_cmpfloat_with_epsilon(lf_item_get_weight(steel), 1.5, 1e-9);
	g_assert_cmpint(lf_item_get_max_condition(steel), ==, 150);
	g_assert_cmpint(lf_item_get_dye(steel), ==, 16);
	g_assert_cmpuint(lf_item_get_uid(steel), !=, lf_item_get_uid(iron));

	/* daedric: value x512, weight 5 * 5 / 4 = 6.25 -> 6; condition x32/4; dye 25 */
	daedric = weapon(table, 113, 9);
	g_assert_cmpint(lf_item_get_value(daedric), ==, 123 * 3 * 512);
	g_assert_cmpint(lf_item_get_max_condition(daedric), ==, 800);
	g_assert_cmpint(lf_item_get_dye(daedric), ==, 25);
	name = lf_item_get_name(daedric);
	g_assert_cmpstr(name, ==, "Daedric TestItem113");
	g_clear_pointer(&name, g_free);

	/* arrows: no material, no condition, no weight */
	arrows = weapon(table, 131, 5);
	g_assert_cmpint(lf_item_get_material(arrows), ==, -1);
	g_assert_cmpint(lf_item_get_condition(arrows), ==, 0);
	lf_item_set_stack_count(arrows, 12);
	g_assert_cmpfloat(lf_item_get_weight(arrows), ==, 0.0);
	name = lf_item_get_name(arrows);
	g_assert_cmpstr(name, ==, "TestItem131");
	g_clear_pointer(&name, g_free);
	g_assert_cmpint(lf_item_get_equip_slot(arrows), ==, LF_EQUIP_SLOT_NONE);
	/* arrows show their world image */
	lf_item_get_inventory_texture(arrows, &archive, &record);
	g_assert_cmpint(archive, ==, 205);
	g_assert_cmpint(record, ==, 131 % 64);

	claymore = weapon(table, 122, 0);
	g_assert_true(lf_item_is_two_handed(claymore));
	g_assert_cmpint(lf_item_get_weapon_type(claymore), ==, LF_WEAPON_TYPE_LONG_BLADE);

	/* female hands use the archive before */
	female = lf_item_new_with_gender(table, LF_ITEM_GROUP_WEAPONS, 0, 0, TRUE, &error);
	g_assert_no_error(error);
	lf_item_get_inventory_texture(female, &archive, NULL);
	g_assert_cmpint(archive, ==, 113 / 64 + 200 - 1);

	/* unknown material and template */
	bad = lf_item_new_weapon(table, 0, 10, &error);
	g_assert_null(bad);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	bad = lf_item_new_weapon(table, 19, 0, &error);
	g_assert_null(bad);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	bad = lf_item_new(table, LF_ITEM_GROUP_MAGIC_ITEMS, 0, &error);
	g_assert_null(bad);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

static void
test_item_armor(void)
{
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(LfItem) leather = NULL;
	g_autoptr(LfItem) chain = NULL;
	g_autoptr(LfItem) steel = NULL;
	g_autoptr(LfItem) shield = NULL;
	g_autoptr(LfItem) helm = NULL;
	g_autoptr(LfItem) greaves = NULL;
	g_autoptr(LfItem) bad = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *name = NULL;
	gint archive;
	gint record;

	table = lf_ti_template_table();

	/* leather cuirass: 102 weighs 1.5 kg: (int)(6) / 2 / 4 = 0.75 */
	leather = armor(table, 102, 0x0000);
	g_assert_cmpfloat_with_epsilon(lf_item_get_weight(leather), 0.75, 1e-9);
	g_assert_cmpint(lf_item_get_value(leather), ==, 112);
	g_assert_cmpint(lf_item_get_armor_value(leather), ==, 3);
	g_assert_cmpint(lf_item_get_variant(leather), ==, 0);
	name = lf_item_get_name(leather);
	g_assert_cmpstr(name, ==, "Leather TestItem102");
	g_clear_pointer(&name, g_free);
	/* male human armor archive 249 + 2, variant 0 of 5 */
	lf_item_get_inventory_texture(leather, &archive, &record);
	g_assert_cmpint(archive, ==, 251);
	g_assert_cmpint(record, ==, 102 % 64);

	/* chain: price doubled, variant pinned to 4 */
	chain = armor(table, 102, 0x0100);
	g_assert_cmpint(lf_item_get_value(chain), ==, 224);
	g_assert_cmpint(lf_item_get_armor_value(chain), ==, 6);
	lf_item_set_variant(chain, 2);
	g_assert_cmpint(lf_item_get_variant(chain), ==, 4);

	/* steel plate: material properties of steel, variants 1 .. 3 */
	steel = armor(table, 102, 0x0201);
	g_assert_cmpint(lf_item_get_value(steel), ==, 112 * 3 * 2);
	g_assert_cmpint(lf_item_get_max_condition(steel), ==, 150);
	g_assert_cmpint(lf_item_get_armor_value(steel), ==, 9);
	g_assert_cmpint(lf_item_get_variant(steel), ==, 1);
	lf_item_set_variant(steel, 4);
	g_assert_cmpint(lf_item_get_variant(steel), ==, 3);
	lf_item_set_variant(steel, 99);
	g_assert_cmpint(lf_item_get_variant(steel), ==, 3);
	g_assert_cmpint(lf_item_get_equip_slot(steel), ==, LF_EQUIP_SLOT_CHEST_ARMOR);
	name = lf_item_get_name(steel);
	g_assert_cmpstr(name, ==, "Steel TestItem102");
	g_clear_pointer(&name, g_free);

	/* shields: fixed bonus, no material in the name */
	shield = armor(table, 112, 0x0207);
	g_assert_true(lf_item_is_shield(shield));
	g_assert_cmpint(lf_item_get_armor_value(shield), ==, 4);
	name = lf_item_get_name(shield);
	g_assert_cmpstr(name, ==, "TestItem112");
	g_clear_pointer(&name, g_free);
	helm = armor(table, 107, 0x0200);
	name = lf_item_get_name(helm);
	g_assert_cmpstr(name, ==, "TestItem107");
	g_clear_pointer(&name, g_free);

	/* greaves: leather 0 .. 1, chain 6, plate 2 .. 5 */
	greaves = armor(table, 104, 0x0000);
	lf_item_set_variant(greaves, 5);
	g_assert_cmpint(lf_item_get_variant(greaves), ==, 1);

	bad = lf_item_new_armor(table, 0, 0x0300, &error);
	g_assert_null(bad);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

static void
test_item_misc(void)
{
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(LfItem) gold = NULL;
	g_autoptr(LfItem) map = NULL;
	g_autoptr(LfItem) twig = NULL;
	g_autoptr(LfItem) palm = NULL;
	g_autoptr(LfItem) jar = NULL;
	g_autoptr(LfItem) cloak = NULL;
	g_autoptr(LfItem) shirt = NULL;
	g_autoptr(LfItem) boots = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *name = NULL;
	gint archive;
	gint record;
	gint type;
	gint param;

	table = lf_ti_template_table();

	gold = lf_item_new_gold(table, 25);
	g_assert_nonnull(gold);
	g_assert_cmpint(lf_item_get_group(gold), ==, LF_ITEM_GROUP_CURRENCY);
	g_assert_cmpint(lf_item_get_stack_count(gold), ==, 25);
	g_assert_cmpint(lf_item_get_value(gold), ==, 1);
	g_assert_cmpint(lf_item_get_material(gold), ==, -1);
	name = lf_item_get_name(gold);
	g_assert_cmpstr(name, ==, "25 TestItem276");
	g_clear_pointer(&name, g_free);
	/* the stack weighs count times the unit */
	g_assert_cmpfloat_with_epsilon(lf_item_get_weight(gold), 25.0 * 1.0, 1e-9);
	lf_item_set_stack_count(gold, 0);
	g_assert_cmpint(lf_item_get_stack_count(gold), ==, 1);

	/* maps weigh nothing */
	map = lf_item_new(table, LF_ITEM_GROUP_MISC_ITEMS, 8, &error);
	g_assert_no_error(error);
	g_assert_cmpfloat(lf_item_get_weight(map), ==, 0.0);
	g_assert_cmpint(lf_item_get_template_index(map), ==, 287);

	/* plant ingredients of both regions */
	twig = lf_item_new(table, LF_ITEM_GROUP_PLANT_INGREDIENTS1, 0, &error);
	name = lf_item_get_name(twig);
	g_assert_cmpstr(name, ==, "TestItem008 (northern)");
	g_clear_pointer(&name, g_free);
	lf_item_get_inventory_texture(twig, &archive, &record);
	g_assert_cmpint(archive, ==, 205);
	palm = lf_item_new(table, LF_ITEM_GROUP_PLANT_INGREDIENTS2, 15, &error);
	g_assert_no_error(error);
	name = lf_item_get_name(palm);
	g_assert_cmpstr(name, ==, "TestItem029");
	g_clear_pointer(&name, g_free);
	g_clear_object(&twig);
	twig = lf_item_new(table, LF_ITEM_GROUP_PLANT_INGREDIENTS2, 0, &error);
	name = lf_item_get_name(twig);
	g_assert_cmpstr(name, ==, "TestItem008 (southern)");
	g_clear_pointer(&name, g_free);

	/* useless items show their world image */
	jar = lf_item_new(table, LF_ITEM_GROUP_USELESS_ITEMS1, 0, &error);
	lf_item_get_inventory_texture(jar, &archive, &record);
	g_assert_cmpint(archive, ==, 205);
	g_assert_cmpint(record, ==, 82 % 64);

	/* cloaks skip their interior image; clothing counts variants */
	cloak = lf_item_new_with_gender(table, LF_ITEM_GROUP_MENS_CLOTHING, 13, -1, FALSE, &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_item_get_template_index(cloak), ==, 154);
	lf_item_set_variant(cloak, 2);
	lf_item_get_inventory_texture(cloak, &archive, &record);
	g_assert_cmpint(archive, ==, 154 / 64 + 200 + 2);
	g_assert_cmpint(record, ==, 154 % 64 + 1 + 2);
	shirt = lf_item_new_with_gender(table, LF_ITEM_GROUP_MENS_CLOTHING, 24, -1, FALSE, &error);
	g_assert_cmpint(lf_item_get_dye(shirt), ==, 0);
	g_assert_cmpint(lf_item_get_armor_value(shirt), ==, 0);
	lf_item_set_variant(shirt, 7);
	g_assert_cmpint(lf_item_get_variant(shirt), ==, 0);

	/* boots count as leather armor */
	boots = lf_item_new_with_gender(table, LF_ITEM_GROUP_MENS_CLOTHING, 8, -1, FALSE, &error);
	g_assert_cmpint(lf_item_get_template_index(boots), ==, 149);
	g_assert_cmpint(lf_item_get_armor_value(boots), ==, 3);
	g_assert_cmpint(lf_item_get_equip_slot(boots), ==, LF_EQUIP_SLOT_FEET);

	/* condition clamps */
	lf_item_set_condition(boots, 1000);
	g_assert_cmpint(lf_item_get_condition(boots), ==, lf_item_get_max_condition(boots));
	lf_item_set_condition(boots, -4);
	g_assert_cmpint(lf_item_get_condition(boots), ==, 0);

	/* enchantment placeholder: kept, counted, magic animation set */
	g_assert_false(lf_item_is_enchanted(boots));
	lf_item_add_enchantment(boots, 1, 20);
	g_assert_true(lf_item_is_enchanted(boots));
	g_assert_cmpuint(lf_item_get_enchantment_count(boots), ==, 1);
	g_assert_true(lf_item_get_enchantment(boots, 0, &type, &param));
	g_assert_cmpint(type, ==, 1);
	g_assert_cmpint(param, ==, 20);
	g_assert_false(lf_item_get_enchantment(boots, 1, NULL, NULL));
	{
		g_autoptr(LfItem) dagger = NULL;

		dagger = weapon(table, 113, 0);
		lf_item_add_enchantment(dagger, 3, -1);
		g_assert_cmpint(lf_item_get_weapon_type(dagger), ==, LF_WEAPON_TYPE_DAGGER_MAGIC);
	}
}

static void
test_item_state(void)
{
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(LfItem) item = NULL;
	g_autoptr(LfItem) copy = NULL;
	g_autoptr(LfItem) fresh = NULL;
	g_autoptr(LfItem) bad = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) again = NULL;
	g_autoptr(GError) error = NULL;
	GVariantDict dict;
	gint type;

	table = lf_ti_template_table();
	item = armor(table, 104, 0x0203);
	lf_item_set_variant(item, 4);
	lf_item_set_condition(item, 77);
	lf_item_set_dye(item, 9);
	lf_item_set_message(item, 12);
	lf_item_add_enchantment(item, 5, 6);

	state = lf_item_save_state(item);
	g_assert_false(g_variant_is_floating(state));
	g_assert_true(g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT));
	copy = lf_item_new_from_state(table, state, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_item_get_uid(copy), ==, lf_item_get_uid(item));
	g_assert_cmpint(lf_item_get_template_index(copy), ==, 104);
	g_assert_cmpint(lf_item_get_material(copy), ==, 0x0203);
	g_assert_cmpint(lf_item_get_condition(copy), ==, 77);
	g_assert_cmpint(lf_item_get_variant(copy), ==, 4);
	g_assert_cmpint(lf_item_get_dye(copy), ==, 9);
	g_assert_cmpint(lf_item_get_message(copy), ==, 12);
	g_assert_cmpint(lf_item_get_value(copy), ==, lf_item_get_value(item));
	g_assert_cmpfloat(lf_item_get_weight(copy), ==, lf_item_get_weight(item));
	g_assert_true(lf_item_get_enchantment(copy, 0, &type, NULL));
	g_assert_cmpint(type, ==, 5);
	again = lf_item_save_state(copy);
	g_assert_true(g_variant_equal(state, again));

	/* restored uids push the counter: new items never collide */
	lf_item_set_uid(item, G_GUINT64_CONSTANT(5000000));
	fresh = weapon(table, 113, 0);
	g_assert_cmpuint(lf_item_get_uid(fresh), >, G_GUINT64_CONSTANT(5000000));

	/* broken states */
	{
		g_autoptr(GVariant) number = NULL;

		number = g_variant_ref_sink(g_variant_new_int32(1));
		bad = lf_item_new_from_state(table, number, &error);
		g_assert_null(bad);
	}
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	{
		const gchar *fields[] = { "uid", "template", "stack", "weight", "enchantments", "record" };
		guint i;

		for (i = 0; i < G_N_ELEMENTS(fields); i++) {
			g_autoptr(GVariant) broken = NULL;

			g_variant_dict_init(&dict, state);
			g_variant_dict_remove(&dict, fields[i]);
			broken = g_variant_ref_sink(g_variant_dict_end(&dict));
			bad = lf_item_new_from_state(table, broken, &error);
			g_assert_null(bad);
			g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
			g_clear_error(&error);
		}
	}
	{
		g_autoptr(GVariant) broken = NULL;

		/* a template that is not at that group index */
		g_variant_dict_init(&dict, state);
		g_variant_dict_insert(&dict, "template", "i", 105);
		broken = g_variant_ref_sink(g_variant_dict_end(&dict));
		bad = lf_item_new_from_state(table, broken, &error);
		g_assert_null(bad);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
		g_clear_pointer(&broken, g_variant_unref);

		g_variant_dict_init(&dict, state);
		g_variant_dict_insert(&dict, "stack", "i", 0);
		broken = g_variant_ref_sink(g_variant_dict_end(&dict));
		bad = lf_item_new_from_state(table, broken, &error);
		g_assert_null(bad);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
		g_clear_pointer(&broken, g_variant_unref);

		g_variant_dict_init(&dict, state);
		g_variant_dict_insert(&dict, "condition", "i", 999);
		broken = g_variant_ref_sink(g_variant_dict_end(&dict));
		bad = lf_item_new_from_state(table, broken, &error);
		g_assert_null(bad);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
}

/* =========================================================================
 * Collections
 * ========================================================================= */

static void
on_changed(
	GObject  *object,
	gpointer  user_data
){
	(void)object;
	(*(guint *)user_data)++;
}

static void
test_collection(void)
{
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(LfItemCollection) a = NULL;
	g_autoptr(LfItemCollection) b = NULL;
	g_autoptr(LfItem) dagger = NULL;
	g_autoptr(LfItem) sword = NULL;
	g_autoptr(LfItem) map = NULL;
	g_autoptr(LfItem) gold = NULL;
	g_autoptr(LfItem) twin = NULL;
	guint changes_a;
	guint changes_b;

	table = lf_ti_template_table();
	a = lf_item_collection_new();
	b = lf_item_collection_new();
	changes_a = 0;
	changes_b = 0;
	g_signal_connect(a, "changed", G_CALLBACK(on_changed), &changes_a);
	g_signal_connect(b, "changed", G_CALLBACK(on_changed), &changes_b);

	dagger = weapon(table, 113, 0);
	sword = weapon(table, 120, 1);
	map = lf_item_new(table, LF_ITEM_GROUP_MAPS, 0, NULL);
	gold = lf_item_new_gold(table, 30);

	/* adding keeps order and a reference */
	g_assert_true(lf_item_collection_add(a, dagger) == dagger);
	g_assert_true(lf_item_collection_add(a, sword) == sword);
	g_assert_true(lf_item_collection_add(a, map) == map);
	g_assert_true(lf_item_collection_add(a, gold) == gold);
	g_assert_cmpuint(changes_a, ==, 4);
	g_assert_cmpuint(lf_item_collection_get_count(a), ==, 4);
	g_assert_true(lf_item_collection_get_item(a, 1) == sword);
	g_assert_null(lf_item_collection_get_item(a, 4));
	g_assert_true(lf_item_collection_find(a, lf_item_get_uid(map)) == map);
	g_assert_null(lf_item_collection_find(a, 1));
	g_assert_true(lf_item_collection_contains(a, gold));

	/* adding the same object again changes nothing */
	g_assert_true(lf_item_collection_add(a, dagger) == dagger);
	g_assert_cmpuint(lf_item_collection_get_count(a), ==, 4);

	/* another object with a known uid is refused */
	twin = weapon(table, 113, 0);
	lf_item_set_uid(twin, lf_item_get_uid(dagger));
	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "*second item with uid*");
	g_assert_null(lf_item_collection_add(a, twin));
	g_test_assert_expected_messages();

	/* weight: 1.25 (iron dagger 113) + steel longsword 120 (1.0 kg -> 1.25) + map 0 + 30 gold */
	g_assert_cmpfloat_with_epsilon(lf_item_collection_get_weight(a), 1.25 + 1.25 + 0.0 + 30.0, 1e-9);
	g_assert_cmpint(lf_item_collection_count_gold(a), ==, 30);

	/* transfer one, then the rest */
	g_assert_true(lf_item_collection_transfer(a, sword, b));
	g_assert_false(lf_item_collection_contains(a, sword));
	g_assert_true(lf_item_collection_contains(b, sword));
	g_assert_false(lf_item_collection_transfer(a, sword, b));
	g_assert_true(lf_item_collection_transfer(b, sword, b));
	g_assert_cmpuint(lf_item_collection_transfer_all(a, b), ==, 3);
	g_assert_cmpuint(lf_item_collection_get_count(a), ==, 0);
	g_assert_cmpuint(lf_item_collection_get_count(b), ==, 4);
	g_assert_true(lf_item_collection_get_item(b, 0) == sword);
	g_assert_cmpuint(lf_item_collection_transfer_all(a, b), ==, 0);

	/* remove and clear */
	g_assert_true(lf_item_collection_remove(b, map));
	g_assert_false(lf_item_collection_remove(b, map));
	changes_b = 0;
	lf_item_collection_clear(b);
	g_assert_cmpuint(changes_b, ==, 1);
	lf_item_collection_clear(b);
	g_assert_cmpuint(changes_b, ==, 1);
	g_assert_cmpuint(lf_item_collection_get_count(b), ==, 0);
}

static void
test_collection_stacking(void)
{
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(LfItemCollection) a = NULL;
	g_autoptr(LfItemCollection) b = NULL;
	g_autoptr(LfItem) gold1 = NULL;
	g_autoptr(LfItem) gold2 = NULL;
	g_autoptr(LfItem) gold3 = NULL;
	g_autoptr(LfItem) dagger1 = NULL;
	g_autoptr(LfItem) dagger2 = NULL;

	table = lf_ti_template_table();
	gold1 = lf_item_new_gold(table, 10);
	gold2 = lf_item_new_gold(table, 5);
	gold3 = lf_item_new_gold(table, 7);
	dagger1 = weapon(table, 113, 0);
	dagger2 = weapon(table, 113, 0);

	/* weapons never stack (whatever the formulas say about them) */
	g_assert_false(lf_item_is_stackable_with(dagger1, dagger2));
	g_assert_false(lf_item_is_stackable_with(gold1, gold1));
	g_assert_false(lf_item_is_stackable_with(gold1, dagger1));

	g_assert_true(stacking_is_real(table));

	a = lf_item_collection_new();
	b = lf_item_collection_new();
	g_assert_true(lf_item_is_stackable_with(gold1, gold2));
	lf_item_collection_add(a, gold1);
	g_assert_true(lf_item_collection_add(a, gold2) == gold1);
	g_assert_cmpuint(lf_item_collection_get_count(a), ==, 1);
	g_assert_cmpint(lf_item_get_stack_count(gold1), ==, 15);
	g_assert_cmpint(lf_item_collection_count_gold(a), ==, 15);

	/* transferring merges into the destination's stack */
	lf_item_collection_add(b, gold3);
	g_assert_true(lf_item_collection_transfer(a, gold1, b));
	g_assert_cmpuint(lf_item_collection_get_count(b), ==, 1);
	g_assert_cmpint(lf_item_collection_count_gold(b), ==, 22);

	/* enchanted items never stack */
	lf_item_add_enchantment(gold2, 1, 1);
	g_assert_false(lf_item_is_stackable_with(gold2, gold3));
}

/* a merge past G_MAXINT used to wrap and collapse both piles to 1 */
static void
test_collection_stack_ceiling(void)
{
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(LfItemCollection) dest = NULL;
	g_autoptr(LfItemCollection) src = NULL;
	g_autoptr(LfItemCollection) fitted = NULL;
	g_autoptr(LfItem) full = NULL;
	g_autoptr(LfItem) extra = NULL;
	g_autoptr(LfItem) near = NULL;
	g_autoptr(LfItem) ten = NULL;

	table = lf_ti_template_table();
	g_assert_true(stacking_is_real(table));
	full = lf_item_new_gold(table, G_MAXINT - 5);
	extra = lf_item_new_gold(table, 10);
	dest = lf_item_collection_new();
	src = lf_item_collection_new();
	lf_item_collection_add(dest, full);
	lf_item_collection_add(src, extra);
	g_assert_true(lf_item_collection_transfer(src, extra, dest));
	g_assert_cmpuint(lf_item_collection_get_count(src), ==, 0);
	g_assert_cmpuint(lf_item_collection_get_count(dest), ==, 2);
	g_assert_cmpint(lf_item_get_stack_count(full), ==, G_MAXINT);
	g_assert_cmpint(lf_item_get_stack_count(extra), ==, 5);
	g_assert_true(lf_item_collection_contains(dest, extra));
	g_assert_cmpint(lf_item_collection_count_gold(dest), ==, G_MAXINT);

	/* a sum that fits is still one stack */
	fitted = lf_item_collection_new();
	near = lf_item_new_gold(table, G_MAXINT - 10);
	ten = lf_item_new_gold(table, 10);
	lf_item_collection_add(fitted, near);
	g_assert_true(lf_item_collection_add(fitted, ten) == near);
	g_assert_cmpuint(lf_item_collection_get_count(fitted), ==, 1);
	g_assert_cmpint(lf_item_get_stack_count(near), ==, G_MAXINT);
	g_assert_cmpint(lf_item_collection_count_gold(fitted), ==, G_MAXINT);
}

static void
test_collection_state(void)
{
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(LfItemCollection) a = NULL;
	g_autoptr(LfItemCollection) b = NULL;
	g_autoptr(LfItem) dagger = NULL;
	g_autoptr(LfItem) gold = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) again = NULL;
	g_autoptr(GVariant) twice = NULL;
	g_autoptr(GVariant) broken = NULL;
	g_autoptr(GError) error = NULL;
	GVariantBuilder builder;
	g_autoptr(GVariant) first = NULL;

	table = lf_ti_template_table();
	a = lf_item_collection_new();
	b = lf_item_collection_new();
	dagger = weapon(table, 113, 2);
	gold = lf_item_new_gold(table, 40);
	lf_item_collection_add(a, dagger);
	lf_item_collection_add(a, gold);

	state = lf_item_collection_save_state(a);
	g_assert_true(g_variant_is_of_type(state, G_VARIANT_TYPE("av")));
	g_assert_cmpuint(g_variant_n_children(state), ==, 2);
	g_assert_true(lf_item_collection_restore_state(b, table, state, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_item_collection_get_count(b), ==, 2);
	g_assert_cmpuint(lf_item_get_uid(lf_item_collection_get_item(b, 0)), ==, lf_item_get_uid(dagger));
	g_assert_cmpint(lf_item_collection_count_gold(b), ==, 40);
	again = lf_item_collection_save_state(b);
	g_assert_true(g_variant_equal(state, again));

	/* a duplicate uid or a broken item changes nothing */
	g_variant_builder_init(&builder, G_VARIANT_TYPE("av"));
	first = g_variant_get_child_value(state, 0);
	g_variant_builder_add_value(&builder, first);
	g_variant_builder_add_value(&builder, first);
	twice = g_variant_ref_sink(g_variant_builder_end(&builder));
	g_assert_false(lf_item_collection_restore_state(b, table, twice, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	broken = g_variant_ref_sink(g_variant_new("as", NULL));
	g_assert_false(lf_item_collection_restore_state(b, table, broken, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpuint(lf_item_collection_get_count(b), ==, 2);
}

/* =========================================================================
 * Equipment
 * ========================================================================= */

static void
on_slot_changed(
	LfEquipTable *table,
	LfEquipSlot   slot,
	gpointer      user_data
){
	(void)table;
	(void)slot;
	(*(guint *)user_data)++;
}

static void
test_equip_rules(void)
{
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(LfItemCollection) items = NULL;
	g_autoptr(LfEquipTable) equip = NULL;
	g_autoptr(LfItem) dagger = NULL;
	g_autoptr(LfItem) sword = NULL;
	g_autoptr(LfItem) claymore = NULL;
	g_autoptr(LfItem) shield = NULL;
	g_autoptr(LfItem) ring1 = NULL;
	g_autoptr(LfItem) ring2 = NULL;
	g_autoptr(LfItem) ring3 = NULL;
	g_autoptr(LfItem) arrows = NULL;
	g_autoptr(LfItem) stranger = NULL;
	g_autoptr(GPtrArray) off = NULL;
	guint changes;

	table = lf_ti_template_table();
	items = lf_item_collection_new();
	equip = lf_equip_table_new(items);
	changes = 0;
	g_signal_connect(equip, "changed", G_CALLBACK(on_slot_changed), &changes);

	dagger = weapon(table, 113, 0);
	sword = weapon(table, 118, 0);
	claymore = weapon(table, 122, 0);
	shield = armor(table, 110, 0x0200);
	ring1 = lf_item_new(table, LF_ITEM_GROUP_JEWELLERY, 2, NULL);
	ring2 = lf_item_new(table, LF_ITEM_GROUP_JEWELLERY, 2, NULL);
	ring3 = lf_item_new(table, LF_ITEM_GROUP_JEWELLERY, 2, NULL);
	arrows = weapon(table, 131, 0);
	stranger = weapon(table, 113, 0);
	lf_item_collection_add(items, dagger);
	lf_item_collection_add(items, sword);
	lf_item_collection_add(items, claymore);
	lf_item_collection_add(items, shield);
	lf_item_collection_add(items, ring1);
	lf_item_collection_add(items, ring2);
	lf_item_collection_add(items, ring3);
	lf_item_collection_add(items, arrows);

	/* items outside the collection and arrows are never worn */
	g_assert_cmpint(lf_equip_table_equip(equip, stranger, NULL), ==, LF_EQUIP_SLOT_NONE);
	g_assert_cmpint(lf_equip_table_equip(equip, arrows, &off), ==, LF_EQUIP_SLOT_NONE);
	g_assert_null(off);

	/* one-handed weapons fill the right hand, then the left */
	g_assert_cmpint(lf_equip_table_equip(equip, dagger, &off), ==, LF_EQUIP_SLOT_RIGHT_HAND);
	g_assert_cmpuint(off->len, ==, 0);
	g_clear_pointer(&off, g_ptr_array_unref);
	g_assert_cmpint(lf_equip_table_equip(equip, sword, NULL), ==, LF_EQUIP_SLOT_LEFT_HAND);
	g_assert_cmpint(lf_equip_table_get_slot(equip, sword), ==, LF_EQUIP_SLOT_LEFT_HAND);
	/* equipping again is a no-op */
	g_assert_cmpint(lf_equip_table_equip(equip, sword, NULL), ==, LF_EQUIP_SLOT_LEFT_HAND);

	/* a two-handed weapon frees both hands */
	g_assert_cmpint(lf_equip_table_equip(equip, claymore, &off), ==, LF_EQUIP_SLOT_RIGHT_HAND);
	g_assert_cmpuint(off->len, ==, 2);
	g_clear_pointer(&off, g_ptr_array_unref);
	g_assert_null(lf_equip_table_get_item(equip, LF_EQUIP_SLOT_LEFT_HAND));
	g_assert_cmpint(lf_equip_table_get_slot(equip, dagger), ==, LF_EQUIP_SLOT_NONE);

	/* a shield frees the two-handed weapon */
	g_assert_cmpint(lf_equip_table_equip(equip, shield, &off), ==, LF_EQUIP_SLOT_LEFT_HAND);
	g_assert_cmpuint(off->len, ==, 1);
	g_assert_true(g_ptr_array_index(off, 0) == claymore);
	g_clear_pointer(&off, g_ptr_array_unref);
	g_assert_null(lf_equip_table_get_item(equip, LF_EQUIP_SLOT_RIGHT_HAND));

	/* a weapon with a shield goes right; replacing a two-hander goes right */
	g_assert_cmpint(lf_equip_table_equip(equip, dagger, NULL), ==, LF_EQUIP_SLOT_RIGHT_HAND);
	g_assert_true(lf_equip_table_get_item(equip, LF_EQUIP_SLOT_LEFT_HAND) == shield);

	/* paired slots: free one first, then replace the first */
	g_assert_cmpint(lf_equip_table_equip(equip, ring1, NULL), ==, LF_EQUIP_SLOT_RING0);
	g_assert_cmpint(lf_equip_table_equip(equip, ring2, NULL), ==, LF_EQUIP_SLOT_RING1);
	g_assert_cmpint(lf_equip_table_equip(equip, ring3, &off), ==, LF_EQUIP_SLOT_RING0);
	g_assert_true(g_ptr_array_index(off, 0) == ring1);
	g_clear_pointer(&off, g_ptr_array_unref);

	/* unequip, clear */
	g_assert_true(lf_equip_table_unequip(equip, ring2));
	g_assert_false(lf_equip_table_unequip(equip, ring2));
	g_assert_null(lf_equip_table_get_item(equip, LF_EQUIP_SLOT_RING1));
	g_assert_null(lf_equip_table_get_item(equip, LF_EQUIP_SLOT_NONE));
	g_assert_null(lf_equip_table_get_item(equip, (LfEquipSlot)LF_EQUIP_SLOT_COUNT));
	g_assert_cmpuint(changes, >, 0);

	/* an item that leaves the collection leaves its slot */
	g_assert_true(lf_item_collection_remove(items, dagger));
	g_assert_null(lf_equip_table_get_item(equip, LF_EQUIP_SLOT_RIGHT_HAND));
	lf_equip_table_clear(equip);
	g_assert_null(lf_equip_table_get_item(equip, LF_EQUIP_SLOT_LEFT_HAND));
	g_assert_null(lf_equip_table_get_item(equip, LF_EQUIP_SLOT_RING0));
}

static void
test_equip_armor_values(void)
{
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(LfItemCollection) items = NULL;
	g_autoptr(LfEquipTable) equip = NULL;
	g_autoptr(LfItem) cuirass = NULL;
	g_autoptr(LfItem) helm = NULL;
	g_autoptr(LfItem) tower = NULL;
	g_autoptr(LfItem) boots = NULL;
	g_autoptr(LfItem) shirt = NULL;
	gint values[LF_BODY_PART_COUNT];
	gint part;

	table = lf_ti_template_table();
	items = lf_item_collection_new();
	equip = lf_equip_table_new(items);

	lf_equip_table_get_armor_values(equip, values);
	for (part = 0; part < LF_BODY_PART_COUNT; part++)
		g_assert_cmpint(values[part], ==, 100);

	cuirass = armor(table, 102, 0x0201);
	helm = armor(table, 107, 0x0100);
	tower = armor(table, 112, 0x0000);
	boots = lf_item_new_with_gender(table, LF_ITEM_GROUP_MENS_CLOTHING, 8, -1, FALSE, NULL);
	shirt = lf_item_new_with_gender(table, LF_ITEM_GROUP_MENS_CLOTHING, 24, -1, FALSE, NULL);
	lf_item_collection_add(items, cuirass);
	lf_item_collection_add(items, helm);
	lf_item_collection_add(items, tower);
	lf_item_collection_add(items, boots);
	lf_item_collection_add(items, shirt);
	lf_equip_table_equip(equip, cuirass, NULL);
	lf_equip_table_equip(equip, helm, NULL);
	lf_equip_table_equip(equip, tower, NULL);
	lf_equip_table_equip(equip, boots, NULL);
	lf_equip_table_equip(equip, shirt, NULL);

	lf_equip_table_get_armor_values(equip, values);
	g_assert_cmpint(values[LF_BODY_PART_CHEST], ==, 100 - 9 * 5);
	g_assert_cmpint(values[LF_BODY_PART_HEAD], ==, 100 - 6 * 5 - 4 * 5);
	g_assert_cmpint(values[LF_BODY_PART_LEFT_ARM], ==, 100 - 4 * 5);
	g_assert_cmpint(values[LF_BODY_PART_HANDS], ==, 100 - 4 * 5);
	g_assert_cmpint(values[LF_BODY_PART_LEGS], ==, 100 - 4 * 5);
	g_assert_cmpint(values[LF_BODY_PART_RIGHT_ARM], ==, 100);
	g_assert_cmpint(values[LF_BODY_PART_FEET], ==, 100 - 3 * 5);
}

static void
test_equip_state(void)
{
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(LfItemCollection) items = NULL;
	g_autoptr(LfItemCollection) other_items = NULL;
	g_autoptr(LfEquipTable) equip = NULL;
	g_autoptr(LfEquipTable) other = NULL;
	g_autoptr(LfItem) dagger = NULL;
	g_autoptr(LfItem) helm = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) items_state = NULL;
	g_autoptr(GVariant) short_state = NULL;
	g_autoptr(GVariant) bad_state = NULL;
	g_autoptr(GVariant) twice_state = NULL;
	g_autoptr(GError) error = NULL;
	guint64 uids[LF_EQUIP_SLOT_COUNT];

	memset(uids, 0, sizeof(uids));
	table = lf_ti_template_table();
	items = lf_item_collection_new();
	equip = lf_equip_table_new(items);
	dagger = weapon(table, 113, 0);
	helm = armor(table, 107, 0x0200);
	lf_item_collection_add(items, dagger);
	lf_item_collection_add(items, helm);
	lf_equip_table_equip(equip, dagger, NULL);
	lf_equip_table_equip(equip, helm, NULL);

	state = lf_equip_table_save_state(equip);
	g_assert_true(g_variant_is_of_type(state, G_VARIANT_TYPE("at")));
	g_assert_cmpuint(g_variant_n_children(state), ==, LF_EQUIP_SLOT_COUNT);

	/* restore needs the collection first */
	other_items = lf_item_collection_new();
	other = lf_equip_table_new(other_items);
	g_assert_false(lf_equip_table_restore_state(other, state, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	items_state = lf_item_collection_save_state(items);
	g_assert_true(lf_item_collection_restore_state(other_items, table, items_state, &error));
	g_assert_true(lf_equip_table_restore_state(other, state, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_item_get_uid(lf_equip_table_get_item(other, LF_EQUIP_SLOT_RIGHT_HAND)), ==,
	                 lf_item_get_uid(dagger));
	g_assert_cmpuint(lf_item_get_uid(lf_equip_table_get_item(other, LF_EQUIP_SLOT_HEAD)), ==,
	                 lf_item_get_uid(helm));

	/* wrong length, type, or an item in two slots */
	short_state = g_variant_ref_sink(g_variant_new_fixed_array(G_VARIANT_TYPE_UINT64, uids, 3,
	                                                           sizeof(guint64)));
	g_assert_false(lf_equip_table_restore_state(other, short_state, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	bad_state = g_variant_ref_sink(g_variant_new_int32(0));
	g_assert_false(lf_equip_table_restore_state(other, bad_state, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	memset(uids, 0, sizeof(uids));
	uids[0] = lf_item_get_uid(dagger);
	uids[1] = lf_item_get_uid(dagger);
	twice_state = g_variant_ref_sink(g_variant_new_fixed_array(G_VARIANT_TYPE_UINT64, uids,
	                                                           LF_EQUIP_SLOT_COUNT, sizeof(guint64)));
	g_assert_false(lf_equip_table_restore_state(other, twice_state, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	/* nothing changed */
	g_assert_nonnull(lf_equip_table_get_item(other, LF_EQUIP_SLOT_HEAD));
	g_assert_null(lf_equip_table_get_item(other, LF_EQUIP_SLOT_AMULET0));
}

/* =========================================================================
 * Builder and starting gear
 * ========================================================================= */

static void
test_starting_gear(void)
{
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfPlayer) spellsword = NULL;
	g_autoptr(LfPlayer) archer = NULL;
	g_autoptr(LfPlayer) custom = NULL;
	g_autoptr(LfEntity) woman = NULL;
	g_autoptr(GError) error = NULL;
	LfItemCollection *items;
	LfEquipTable *equip;
	LfItem *item;
	guint i;
	gboolean found_arrows;
	gboolean found_axe;

	table = lf_ti_template_table();
	random = lf_random_new(7);

	/* class 1 (spellsword): spellbook, shirt, trousers, iron saber, 100 gold */
	spellsword = lf_player_new("Tester", NULL);
	g_assert_true(lf_item_builder_assign_starting_gear(table, LF_ENTITY(spellsword), 1, FALSE,
	                                                   random, &error));
	g_assert_no_error(error);
	items = lf_entity_get_items(LF_ENTITY(spellsword));
	equip = lf_entity_get_equipment(LF_ENTITY(spellsword));
	g_assert_cmpuint(lf_item_collection_get_count(items), ==, 4);
	g_assert_cmpint(lf_item_get_template_index(lf_item_collection_get_item(items, 0)), ==, 132);
	item = lf_equip_table_get_item(equip, LF_EQUIP_SLOT_CHEST_CLOTHES);
	g_assert_nonnull(item);
	g_assert_cmpint(lf_item_get_template_index(item), ==, 165);
	g_assert_cmpint(lf_item_get_variant(item), ==, 0);
	g_assert_cmpint(lf_item_get_dye(item), >=, 0);
	g_assert_cmpint(lf_item_get_dye(item), <, 10);
	item = lf_equip_table_get_item(equip, LF_EQUIP_SLOT_LEGS_CLOTHES);
	g_assert_nonnull(item);
	g_assert_cmpint(lf_item_get_template_index(item), ==, 151);
	item = lf_item_collection_get_item(items, 3);
	g_assert_cmpint(lf_item_get_template_index(item), ==, 119);
	g_assert_cmpint(lf_item_get_material(item), ==, 0);
	g_assert_null(lf_equip_table_get_item(equip, LF_EQUIP_SLOT_RIGHT_HAND));
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(spellsword)), ==, 100);

	/* the archer: steel... no, iron long bow, a steel battle axe and 24 arrows; armed */
	archer = lf_player_new("Archer", NULL);
	g_assert_true(lf_item_builder_assign_starting_gear(table, LF_ENTITY(archer), 13, TRUE,
	                                                   random, &error));
	items = lf_entity_get_items(LF_ENTITY(archer));
	equip = lf_entity_get_equipment(LF_ENTITY(archer));
	item = lf_equip_table_get_item(equip, LF_EQUIP_SLOT_RIGHT_HAND);
	g_assert_nonnull(item);
	g_assert_cmpint(lf_item_get_template_index(item), ==, 130);
	found_arrows = FALSE;
	found_axe = FALSE;
	for (i = 0; i < lf_item_collection_get_count(items); i++) {
		item = lf_item_collection_get_item(items, i);
		if (lf_item_get_template_index(item) == 131) {
			found_arrows = TRUE;
			g_assert_cmpint(lf_item_get_stack_count(item), ==, 24);
		}
		if (lf_item_get_template_index(item) == 127) {
			found_axe = TRUE;
			g_assert_cmpint(lf_item_get_material(item), ==, 1);
		}
	}
	g_assert_true(found_arrows);
	g_assert_true(found_axe);

	/* custom classes: an iron longsword */
	custom = lf_player_new("Custom", NULL);
	g_assert_true(lf_item_builder_assign_starting_gear(table, LF_ENTITY(custom), -1, FALSE,
	                                                   random, &error));
	items = lf_entity_get_items(LF_ENTITY(custom));
	g_assert_cmpint(lf_item_get_template_index(lf_item_collection_get_item(items, 3)), ==, 120);

	/* women wear the women's shirt and trousers */
	woman = (LfEntity *)g_object_new(LF_TYPE_PLAYER, "kind", LF_ENTITY_KIND_PLAYER,
	                                 "gender", LF_MOBILE_GENDER_FEMALE, NULL);
	g_assert_true(lf_item_builder_assign_starting_gear(table, woman, 0, FALSE, random, &error));
	equip = lf_entity_get_equipment(woman);
	g_assert_cmpint(lf_item_get_template_index(lf_equip_table_get_item(equip, LF_EQUIP_SLOT_CHEST_CLOTHES)),
	                ==, 206);
	g_assert_cmpint(lf_item_get_template_index(lf_equip_table_get_item(equip, LF_EQUIP_SLOT_LEGS_CLOTHES)),
	                ==, 190);
}

static void
test_starting_gear_errors(void)
{
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(GError) error = NULL;

	random = lf_random_new(1);
	player = lf_player_new("Tester", NULL);

	/* a starting-gear table naming a template outside its group */
	table = patched_table("male-shirt: 165", "male-shirt: 113", &error);
	g_assert_no_error(error);
	g_assert_false(lf_item_builder_assign_starting_gear(table, LF_ENTITY(player), 1, FALSE,
	                                                    random, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_clear_object(&table);

	table = patched_table("custom-weapon: [120, 0]", "custom-weapon: [120]", &error);
	g_assert_false(lf_item_builder_assign_starting_gear(table, LF_ENTITY(player), -1, FALSE,
	                                                    random, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_clear_object(&table);

	table = patched_table("starting-gear:", "starting-gearbox:", &error);
	g_assert_false(lf_item_builder_assign_starting_gear(table, LF_ENTITY(player), 1, FALSE,
	                                                    random, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);

	/* the player is untouched */
	g_assert_cmpuint(lf_item_collection_get_count(lf_entity_get_items(LF_ENTITY(player))), ==, 0);
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(player)), ==, 0);
}

static void
test_builder_random(void)
{
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(GError) error = NULL;
	guint i;

	table = lf_ti_template_table();
	random = lf_random_new(42);
	for (i = 0; i < 40; i++) {
		g_autoptr(LfItem) w = NULL;
		g_autoptr(LfItem) a = NULL;
		g_autoptr(LfItem) c = NULL;
		g_autoptr(LfItem) g = NULL;
		g_autoptr(LfItem) b = NULL;
		g_autoptr(LfItem) f = NULL;

		w = lf_item_builder_create_random_weapon(table, 5, LF_MOBILE_GENDER_MALE, random);
		g_assert_cmpint(lf_item_get_group(w), ==, LF_ITEM_GROUP_WEAPONS);
		if (lf_item_get_template_index(w) == 131) {
			g_assert_cmpint(lf_item_get_stack_count(w), >=, 1);
			g_assert_cmpint(lf_item_get_stack_count(w), <=, 20);
		} else {
			g_assert_cmpint(lf_item_get_material(w), >=, 0);
		}
		a = lf_item_builder_create_random_armor(table, 5, LF_MOBILE_GENDER_FEMALE, random);
		g_assert_cmpint(lf_item_get_group(a), ==, LF_ITEM_GROUP_ARMOR);
		c = lf_item_builder_create_random_clothing(table, LF_MOBILE_GENDER_FEMALE, random);
		g_assert_cmpint(lf_item_get_group(c), ==, LF_ITEM_GROUP_WOMENS_CLOTHING);
		g_assert_cmpint(lf_item_get_dye(c), <, 10);
		g = lf_item_builder_create_random_from_group(table, LF_ITEM_GROUP_GEMS, random);
		g_assert_cmpint(lf_item_get_group(g), ==, LF_ITEM_GROUP_GEMS);
		b = lf_item_builder_create_random_book(table, random);
		g_assert_cmpint(lf_item_get_template_index(b), ==, 277);
		f = lf_item_builder_create_random_from_group(table, LF_ITEM_GROUP_DEEDS, random);
		g_assert_null(f);
	}

	/* explicit pieces */
	{
		g_autoptr(LfItem) arrows = NULL;
		g_autoptr(LfItem) helm = NULL;
		g_autoptr(LfItem) bad = NULL;

		arrows = lf_item_builder_create_weapon(table, 131, 0, LF_MOBILE_GENDER_MALE, random, &error);
		g_assert_no_error(error);
		g_assert_cmpint(lf_item_get_stack_count(arrows), >=, 1);
		g_assert_cmpint(lf_item_get_stack_count(arrows), <=, 20);
		helm = lf_item_builder_create_armor(table, 107, 0x0202, LF_MOBILE_GENDER_FEMALE, random, &error);
		g_assert_no_error(error);
		g_assert_cmpint(lf_item_get_variant(helm), <, 4);
		bad = lf_item_builder_create_armor(table, 113, 0, LF_MOBILE_GENDER_MALE, random, &error);
		g_assert_null(bad);
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	}
}

/* =========================================================================
 * Loot generator
 * ========================================================================= */

/* the template indices of @items as "a,b,c" */
static gchar *
describe(LfItemCollection *items)
{
	GString *text;
	guint i;

	text = g_string_new(NULL);
	for (i = 0; i < lf_item_collection_get_count(items); i++) {
		LfItem *item;

		item = lf_item_collection_get_item(items, i);
		g_string_append_printf(text, "%s%d:%d", i > 0 ? "," : "", lf_item_get_template_index(item),
		                       lf_item_get_stack_count(item));
	}
	return g_string_free(text, FALSE);
}

static void
test_loot_tables(void)
{
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(LfLootGenerator) generator = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfItemCollection) items = NULL;
	g_autoptr(GError) error = NULL;
	gint archive;
	gint record;
	gint gold;
	guint i;

	table = lf_ti_template_table();
	generator = lf_ti_loot_generator(table);
	random = lf_random_new(3);

	g_assert_true(lf_loot_generator_has_key(generator, "A"));
	g_assert_true(lf_loot_generator_has_key(generator, "-"));
	g_assert_false(lf_loot_generator_has_key(generator, "Z"));
	g_assert_false(lf_loot_generator_has_key(generator, NULL));
	g_assert_cmpstr(lf_loot_generator_get_dungeon_key(generator, 0), ==, "K");
	g_assert_cmpstr(lf_loot_generator_get_dungeon_key(generator, 9), ==, "U");
	g_assert_cmpstr(lf_loot_generator_get_dungeon_key(generator, 18), ==, "N");
	g_assert_null(lf_loot_generator_get_dungeon_key(generator, 19));
	g_assert_null(lf_loot_generator_get_dungeon_key(generator, -1));
	g_assert_cmpint(lf_loot_generator_get_player_gender(generator), ==, LF_MOBILE_GENDER_MALE);
	lf_loot_generator_set_player_gender(generator, LF_MOBILE_GENDER_FEMALE);
	g_assert_cmpint(lf_loot_generator_get_player_gender(generator), ==, LF_MOBILE_GENDER_FEMALE);

	/* an unknown key is an error and adds nothing */
	items = lf_item_collection_new();
	g_assert_false(lf_loot_generator_generate(generator, "Z", 1, random, items, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_cmpuint(lf_item_collection_get_count(items), ==, 0);

	/* "-" has nothing at all */
	g_assert_true(lf_loot_generator_generate(generator, "-", 5, random, items, &error));
	g_assert_cmpuint(lf_item_collection_get_count(items), ==, 0);

	/* "J": 50 .. 150 gold times the level, every time */
	g_assert_true(lf_loot_generator_generate(generator, "J", 3, random, items, &error));
	g_assert_no_error(error);
	gold = lf_item_collection_count_gold(items);
	g_assert_cmpint(gold, >=, 150);
	g_assert_cmpint(gold, <=, 450);
	g_assert_cmpint(gold % 3, ==, 0);

	/* treasure icons come from the list */
	for (i = 0; i < 20; i++) {
		lf_loot_generator_pick_treasure_icon(generator, random, &archive, &record);
		g_assert_cmpint(archive, ==, 216);
		g_assert_true(record == 0 || (record >= 20 && record <= 47));
	}

	/* equipment variants */
	g_assert_cmpint(lf_loot_generator_get_equipment_variant(generator, 7, LF_ENTITY_KIND_MONSTER, random), ==, 0);
	g_assert_cmpint(lf_loot_generator_get_equipment_variant(generator, 8, LF_ENTITY_KIND_MONSTER, random), ==, 1);
	g_assert_cmpint(lf_loot_generator_get_equipment_variant(generator, 24, LF_ENTITY_KIND_MONSTER, random), ==, 2);
	g_assert_cmpint(lf_loot_generator_get_equipment_variant(generator, 0, LF_ENTITY_KIND_MONSTER, random), ==, -1);
	g_assert_cmpint(lf_loot_generator_get_equipment_variant(generator, 0, LF_ENTITY_KIND_PLAYER, random), ==, -1);
	for (i = 0; i < 10; i++) {
		gint variant;

		variant = lf_loot_generator_get_equipment_variant(generator, 128, LF_ENTITY_KIND_CLASS, random);
		g_assert_true(variant == 0 || variant == 1);
	}
}

static void
test_loot_rolls(void)
{
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(LfLootGenerator) generator = NULL;
	g_autoptr(LfRandom) random1 = NULL;
	g_autoptr(LfRandom) random2 = NULL;
	g_autoptr(LfItemCollection) one = NULL;
	g_autoptr(LfItemCollection) two = NULL;
	g_autoptr(LfItemCollection) treasure = NULL;
	g_autofree gchar *text1 = NULL;
	g_autofree gchar *text2 = NULL;
	guint i;

	table = lf_ti_template_table();
	generator = lf_ti_loot_generator(table);

	/* the same seed rolls the same loot */
	random1 = lf_random_new(99);
	random2 = lf_random_new(99);
	one = lf_item_collection_new();
	two = lf_item_collection_new();
	for (i = 0; i < 10; i++) {
		g_assert_true(lf_loot_generator_generate(generator, "Q", 4, random1, one, NULL));
		g_assert_true(lf_loot_generator_generate(generator, "Q", 4, random2, two, NULL));
	}
	text1 = describe(one);
	text2 = describe(two);
	g_assert_cmpstr(text1, ==, text2);

	/* treasure of an unknown dungeon type is empty */
	treasure = lf_item_collection_new();
	lf_loot_generator_generate_treasure(generator, 77, 1, random1, treasure);
	g_assert_cmpuint(lf_item_collection_get_count(treasure), ==, 0);

	g_assert_true(random_is_real());

	/* "T" always gives weapons and armor; "H" always weapons */
	lf_item_collection_clear(one);
	g_assert_true(lf_loot_generator_generate(generator, "T", 1, random1, one, NULL));
	g_assert_cmpuint(count_group(one, LF_ITEM_GROUP_WEAPONS), >=, 1);
	g_assert_cmpuint(count_group(one, LF_ITEM_GROUP_ARMOR), >=, 1);
	g_assert_cmpint(lf_item_collection_count_gold(one), >=, 20);

	/* a crypt (key K, religious 100) always has a religious item */
	lf_item_collection_clear(treasure);
	lf_loot_generator_generate_treasure(generator, 0, 1, random1, treasure);
	g_assert_cmpuint(count_group(treasure, LF_ITEM_GROUP_RELIGIOUS_ITEMS), >=, 1);

	/* across many rolls every category of "C" shows up */
	lf_item_collection_clear(one);
	for (i = 0; i < 300; i++)
		lf_loot_generator_generate(generator, "C", 3, random1, one, NULL);
	g_assert_cmpuint(count_group(one, LF_ITEM_GROUP_PLANT_INGREDIENTS1), >, 0);
	g_assert_cmpuint(count_group(one, LF_ITEM_GROUP_CREATURE_INGREDIENTS1), >, 0);
	g_assert_cmpuint(count_group(one, LF_ITEM_GROUP_BOOKS), >, 0);
}

static void
test_loot_enemies(void)
{
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(LfLootGenerator) generator = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfItemCollection) loot = NULL;
	g_autoptr(LfEntity) orc = NULL;
	g_autoptr(LfEnemy) bare = NULL;
	LfMobileEnemy definition;
	LfItem *right;
	guint i;

	table = lf_ti_template_table();
	generator = lf_ti_loot_generator(table);
	random = lf_random_new(5);

	/* variant 1 (centaur): a two-handed weapon in the right hand */
	orc = (LfEntity *)g_object_new(LF_TYPE_ENEMY, "kind", LF_ENTITY_KIND_MONSTER, NULL);
	lf_loot_generator_assign_enemy_equipment(generator, orc, 8, 3, 1, random);
	right = lf_equip_table_get_item(lf_entity_get_equipment(orc), LF_EQUIP_SLOT_RIGHT_HAND);
	g_assert_nonnull(right);
	g_assert_cmpint(lf_item_get_template_index(right), >=, 122);
	g_assert_cmpint(lf_item_get_template_index(right), <=, 127);
	g_assert_true(lf_item_collection_contains(lf_entity_get_items(orc), right));
	/* variant -1: nothing */
	lf_item_collection_clear(lf_entity_get_items(orc));
	lf_loot_generator_assign_enemy_equipment(generator, orc, 0, 3, -1, random);
	g_assert_cmpuint(lf_item_collection_get_count(lf_entity_get_items(orc)), ==, 0);
	/* variant 0: a one-handed weapon first */
	lf_loot_generator_assign_enemy_equipment(generator, orc, 7, 3, 0, random);
	right = lf_equip_table_get_item(lf_entity_get_equipment(orc), LF_EQUIP_SLOT_RIGHT_HAND);
	g_assert_nonnull(right);

	/* a definition: loot key "J" (gold), class equipment into the loot */
	memset(&definition, 0, sizeof(definition));
	definition.id = 140;
	definition.loot_table_key = (gchar *)"J";
	definition.map_chance = 0;
	loot = lf_item_collection_new();
	lf_loot_generator_generate_for_definition(generator, &definition, LF_ENTITY_KIND_CLASS, 2, random,
	                                          TRUE, loot);
	g_assert_cmpint(lf_item_collection_count_gold(loot), >=, 100);
	g_assert_cmpuint(count_group(loot, LF_ITEM_GROUP_WEAPONS), >=, 1);

	/* no definition, no loot; a NULL key, no table roll */
	lf_item_collection_clear(loot);
	lf_loot_generator_generate_for_definition(generator, NULL, LF_ENTITY_KIND_MONSTER, 2, random, TRUE, loot);
	g_assert_cmpuint(lf_item_collection_get_count(loot), ==, 0);
	definition.loot_table_key = NULL;
	definition.id = 0;
	lf_loot_generator_generate_for_definition(generator, &definition, LF_ENTITY_KIND_MONSTER, 2, random,
	                                          TRUE, loot);
	g_assert_cmpuint(lf_item_collection_get_count(loot), ==, 0);

	/* an enemy without a definition gives nothing */
	bare = bare_enemy("Nothing", 9);
	lf_loot_generator_generate_for_enemy(generator, bare, 1, random, loot);
	g_assert_cmpuint(lf_item_collection_get_count(loot), ==, 0);

	g_assert_true(random_is_real());
	/* a sure map */
	definition.map_chance = 100;
	for (i = 0; i < 3; i++)
		lf_loot_generator_generate_for_definition(generator, &definition, LF_ENTITY_KIND_MONSTER, 1,
		                                          random, FALSE, loot);
	g_assert_cmpuint(count_group(loot, LF_ITEM_GROUP_MISC_ITEMS), ==, 3);
}

/* replaces "@from" by "@to" once in loot.yaml and builds a generator */
static LfLootGenerator *
patched_loot(
	LfItemTemplateTable  *table,
	const gchar          *from,
	const gchar          *to,
	GError              **error
){
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	g_autoptr(GString) patched = NULL;
	g_autoptr(GVariant) data = NULL;

	path = g_build_filename(LF_DEV_PROJECT_DIR, "data", "tables", "loot.yaml", NULL);
	g_assert_true(g_file_get_contents(path, &text, NULL, NULL));
	patched = g_string_new(text);
	g_assert_cmpuint(g_string_replace(patched, from, to, 1), ==, 1);
	data = lf_ti_yaml_data(patched->str);
	return lf_loot_generator_new_from_data(table, data, error);
}

static void
test_loot_table_errors(void)
{
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(LfLootGenerator) generator = NULL;
	g_autoptr(LfTables) tables = NULL;
	g_autoptr(GError) error = NULL;
	struct {
		const gchar *from;
		const gchar *to;
	} cases[] = {
		{ "A: {min-gold: 1, max-gold: 10", "A: {min-gold: 11, max-gold: 10" },
		{ "A: {min-gold: 1", "A: {min-gould: 1" },
		{ "dungeon-keys: [K,", "dungeon-keys: [Z," },
		{ "map: 15", "map: -15" },
		{ "one-handed: [118, 120]", "one-handed: [120, 118]" },
		{ "armor-chances: [50, 75, 90]", "armor-chances: []" },
		{ "treasure-icons: [0,", "treasure-icons: [zero," },
		{ "magic-item-groups: [armor,", "magic-item-groups: [armour," },
		{ "map-group-index: 8", "map-grouping: 8" },
		{ "tables:", "tablez:" },
	};
	guint i;

	table = lf_ti_template_table();

	tables = lf_tables_new();
	generator = lf_loot_generator_new(table, tables, &error);
	g_assert_null(generator);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	for (i = 0; i < G_N_ELEMENTS(cases); i++) {
		generator = patched_loot(table, cases[i].from, cases[i].to, &error);
		if (generator != NULL || !g_error_matches(error, LF_ERROR, LF_ERROR_INVALID_DATA))
			g_error("loot case %u (%s) was accepted", i, cases[i].to);
		g_clear_error(&error);
	}
}

/* =========================================================================
 * Containers and the loot system
 * ========================================================================= */

static void
test_container_state(void)
{
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(LfContainer) pile = NULL;
	g_autoptr(LfContainer) copy = NULL;
	g_autoptr(LfContainer) empty = NULL;
	g_autoptr(LfContainer) bad = NULL;
	g_autoptr(LfItem) dagger = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) again = NULL;
	g_autoptr(GVariant) empty_state = NULL;
	g_autoptr(GError) error = NULL;
	GVariantDict dict;
	gfloat position[3] = { 1.5f, -2.0f, 3.25f };
	gfloat out[3];
	gint archive;
	gint record;

	table = lf_ti_template_table();
	pile = lf_container_new(LF_CONTAINER_KIND_RANDOM_TREASURE, 4242, position);
	lf_container_set_texture(pile, 216, 23);
	lf_container_set_name(pile, "Pile");
	lf_container_set_generated(pile, TRUE);
	dagger = weapon(table, 113, 3);
	lf_item_collection_add(lf_container_get_items(pile), dagger);

	state = lf_container_save_state(pile);
	copy = lf_container_new_from_state(table, state, &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_container_get_kind(copy), ==, LF_CONTAINER_KIND_RANDOM_TREASURE);
	g_assert_cmpuint(lf_container_get_load_id(copy), ==, 4242);
	lf_container_get_position(copy, out);
	g_assert_cmpfloat(out[2], ==, 3.25f);
	lf_container_get_texture(copy, &archive, &record);
	g_assert_cmpint(record, ==, 23);
	g_assert_cmpstr(lf_container_get_name(copy), ==, "Pile");
	g_assert_true(lf_container_is_generated(copy));
	g_assert_cmpuint(lf_item_collection_get_count(lf_container_get_items(copy)), ==, 1);
	again = lf_container_save_state(copy);
	g_assert_true(g_variant_equal(state, again));

	/* without templates only empty containers come back */
	bad = lf_container_new_from_state(NULL, state, &error);
	g_assert_null(bad);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	empty = lf_container_new(LF_CONTAINER_KIND_CORPSE, 7, position);
	empty_state = lf_container_save_state(empty);
	g_clear_object(&empty);
	empty = lf_container_new_from_state(NULL, empty_state, &error);
	g_assert_no_error(error);
	g_assert_null(lf_container_get_name(empty));
	g_assert_cmpint(lf_container_get_kind(empty), ==, LF_CONTAINER_KIND_CORPSE);

	/* broken records */
	{
		const gchar *fields[] = { "kind", "load-id", "position", "items", "generated" };
		guint i;

		for (i = 0; i < G_N_ELEMENTS(fields); i++) {
			g_autoptr(GVariant) broken = NULL;

			g_variant_dict_init(&dict, state);
			g_variant_dict_remove(&dict, fields[i]);
			broken = g_variant_ref_sink(g_variant_dict_end(&dict));
			bad = lf_container_new_from_state(table, broken, &error);
			g_assert_null(bad);
			g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
			g_clear_error(&error);
		}
	}
	{
		g_autoptr(GVariant) broken = NULL;

		g_variant_dict_init(&dict, state);
		g_variant_dict_insert(&dict, "kind", "s", "barrel");
		broken = g_variant_ref_sink(g_variant_dict_end(&dict));
		bad = lf_container_new_from_state(table, broken, &error);
		g_assert_null(bad);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
}

/* a treasure spawn record */
static LfSceneSpawn
treasure_spawn(
	LfSpawnKind kind,
	guint64     load_id,
	gfloat      x
){
	LfSceneSpawn spawn;

	memset(&spawn, 0, sizeof(spawn));
	spawn.kind = kind;
	spawn.load_id = load_id;
	spawn.position[0] = x;
	spawn.texture_archive = kind == LF_SPAWN_KIND_FIXED_TREASURE ? 216 : 199;
	spawn.texture_record = kind == LF_SPAWN_KIND_FIXED_TREASURE ? 5 : 19;
	return spawn;
}

typedef struct {
	guint added;
	guint removed;
} ContainerLog;

static void
on_container_added(
	LfLootSystem *loot,
	LfContainer  *container,
	gpointer      user_data
){
	(void)loot;
	g_assert_true(LF_IS_CONTAINER(container));
	((ContainerLog *)user_data)->added++;
}

static void
on_container_removed(
	LfLootSystem *loot,
	LfContainer  *container,
	gpointer      user_data
){
	(void)loot;
	g_assert_true(LF_IS_CONTAINER(container));
	((ContainerLog *)user_data)->removed++;
}

static void
test_loot_system_spaces(void)
{
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(LfLootGenerator) generator = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfLootSystem) loot = NULL;
	g_autoptr(LfPlayer) player = NULL;
	LfSceneSpawn spawns[4];
	ContainerLog log;
	LfContainer *fixed;
	LfContainer *first;
	gint archive;
	gint record;

	table = lf_ti_template_table();
	generator = lf_ti_loot_generator(table);
	random = lf_random_new(11);
	hooks = lf_hook_bus_new();
	loot = lf_loot_system_new(hooks, NULL, table, generator, random);
	player = lf_player_new("Looter", NULL);
	lf_loot_system_set_player(loot, player);
	memset(&log, 0, sizeof(log));
	g_signal_connect(loot, "container-added", G_CALLBACK(on_container_added), &log);
	g_signal_connect(loot, "container-removed", G_CALLBACK(on_container_removed), &log);
	g_assert_null(lf_loot_system_get_space_key(loot));

	spawns[0] = treasure_spawn(LF_SPAWN_KIND_RANDOM_TREASURE, 101, 1.0f);
	spawns[1] = treasure_spawn(LF_SPAWN_KIND_FIXED_TREASURE, 102, 2.0f);
	spawns[2] = treasure_spawn(LF_SPAWN_KIND_FIXED_ENEMY, 103, 3.0f);
	spawns[3] = treasure_spawn(LF_SPAWN_KIND_RANDOM_TREASURE, 104, 4.0f);

	/* --- first visit: three piles, rolled once (gold at least) --- */
	lf_loot_system_enter_space(loot, "dungeon:1,2", spawns, 4, 0);
	g_assert_cmpstr(lf_loot_system_get_space_key(loot), ==, "dungeon:1,2");
	g_assert_cmpuint(lf_loot_system_get_count(loot), ==, 3);
	g_assert_cmpuint(log.added, ==, 3);
	g_assert_null(lf_loot_system_find(loot, 103));
	fixed = lf_loot_system_find(loot, 102);
	g_assert_nonnull(fixed);
	lf_container_get_texture(fixed, &archive, &record);
	g_assert_cmpint(archive, ==, 216);
	g_assert_cmpint(record, ==, 5);
	first = lf_loot_system_find(loot, 101);
	lf_container_get_texture(first, &archive, &record);
	g_assert_cmpint(archive, ==, 216);
	g_assert_true(lf_container_is_generated(first));
	g_assert_cmpint(lf_container_get_kind(first), ==, LF_CONTAINER_KIND_RANDOM_TREASURE);
	/* crypt treasure: "K" has 1 .. 10 gold */
	g_assert_cmpint(lf_item_collection_count_gold(lf_container_get_items(first)), >=, 1);

	/* --- leaving and coming back: the same containers --- */
	lf_loot_system_enter_space(loot, "exterior", NULL, 0, -1);
	g_assert_cmpuint(lf_loot_system_get_count(loot), ==, 0);
	g_assert_cmpuint(log.removed, ==, 3);
	lf_loot_system_enter_space(loot, "dungeon:1,2", spawns, 4, 0);
	g_assert_cmpuint(lf_loot_system_get_count(loot), ==, 3);
	g_assert_true(lf_loot_system_find(loot, 101) == first);

	/* --- emptying a pile removes it for good --- */
	g_assert_cmpuint(lf_loot_system_take_all(loot, first), >, 0);
	g_assert_null(lf_loot_system_find(loot, 101));
	g_assert_cmpuint(lf_loot_system_get_count(loot), ==, 2);
	lf_loot_system_enter_space(loot, "exterior", NULL, 0, -1);
	lf_loot_system_enter_space(loot, "dungeon:1,2", spawns, 4, 0);
	g_assert_null(lf_loot_system_find(loot, 101));
	g_assert_cmpuint(lf_loot_system_get_count(loot), ==, 2);

	/* --- clear forgets everything; the piles come back fresh --- */
	lf_loot_system_clear(loot);
	g_assert_cmpuint(lf_loot_system_get_count(loot), ==, 0);
	g_assert_null(lf_loot_system_get_space_key(loot));
	lf_loot_system_enter_space(loot, "dungeon:1,2", spawns, 4, 0);
	g_assert_nonnull(lf_loot_system_find(loot, 101));
	g_assert_true(lf_loot_system_find(loot, 101) != first);

	/* --- without templates piles exist but stay empty --- */
	{
		g_autoptr(LfLootSystem) bare = NULL;

		bare = lf_loot_system_new(hooks, NULL, NULL, NULL, random);
		lf_loot_system_enter_space(bare, "dungeon:1,2", spawns, 4, 0);
		g_assert_cmpuint(lf_loot_system_get_count(bare), ==, 3);
		g_assert_cmpuint(lf_item_collection_get_count(
			lf_container_get_items(lf_loot_system_get_container(bare, 0))), ==, 0);
	}
}

static void
test_loot_system_taking(void)
{
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfLootSystem) loot = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfContainer) pile = NULL;
	g_autoptr(LfContainer) corpse_box = NULL;
	g_autoptr(LfItem) dagger = NULL;
	g_autoptr(LfItem) gold = NULL;
	g_autoptr(LfItem) map = NULL;
	g_autoptr(LfItem) coins = NULL;
	gfloat position[3] = { 0.0f, 0.0f, 5.0f };
	HookLog log;
	LfEntity *who;

	table = lf_ti_template_table();
	random = lf_random_new(1);
	hooks = lf_hook_bus_new();
	loot = lf_loot_system_new(hooks, NULL, table, NULL, random);
	memset(&log, 0, sizeof(log));
	log.order = g_string_new(NULL);
	lf_hook_bus_connect(hooks, LF_HOOK_ITEM_PICKED_UP, on_hook, &log, NULL, 0);
	lf_hook_bus_connect(hooks, LF_HOOK_INVENTORY_CHANGED, on_hook, &log, NULL, 0);

	pile = lf_container_new(LF_CONTAINER_KIND_RANDOM_TREASURE, 55, position);
	dagger = weapon(table, 113, 0);
	gold = lf_item_new_gold(table, 33);
	map = lf_item_new(table, LF_ITEM_GROUP_MAPS, 0, NULL);
	lf_item_collection_add(lf_container_get_items(pile), dagger);
	lf_item_collection_add(lf_container_get_items(pile), gold);
	lf_item_collection_add(lf_container_get_items(pile), map);
	lf_loot_system_enter_space(loot, "dungeon:9,9", NULL, 0, 0);
	lf_loot_system_add(loot, pile);

	/* nobody to take it */
	g_assert_false(lf_loot_system_take(loot, pile, dagger));
	g_assert_cmpuint(lf_loot_system_take_all(loot, pile), ==, 0);

	player = lf_player_new("Looter", NULL);
	lf_loot_system_set_player(loot, player);
	who = LF_ENTITY(player);

	/* an item: into the inventory, then the hooks */
	g_assert_true(lf_loot_system_take(loot, pile, dagger));
	g_assert_true(lf_item_collection_contains(lf_entity_get_items(who), dagger));
	g_assert_false(lf_item_collection_contains(lf_container_get_items(pile), dagger));
	g_assert_cmpstr(log.order->str, ==, "item-picked-up,inventory-changed");
	g_assert_cmpint(log.uid, ==, (gint64)lf_item_get_uid(dagger));
	g_assert_cmpint(log.count, ==, 1);
	g_assert_cmpint(log.container, ==, 55);
	g_assert_cmpstr(log.name, ==, "Iron TestItem113");
	g_assert_cmpstr(log.group, ==, "weapons");
	g_assert_cmpstr(log.reason, ==, "take");
	g_assert_cmpint(log.load_id, ==, (gint64)LF_ENTITY_PLAYER_LOAD_ID);
	/* not twice */
	g_assert_false(lf_loot_system_take(loot, pile, dagger));

	/* gold becomes the player's gold */
	g_assert_true(lf_loot_system_take(loot, pile, gold));
	g_assert_cmpint(lf_entity_get_gold(who), ==, 33);
	g_assert_false(lf_item_collection_contains(lf_entity_get_items(who), gold));
	g_assert_cmpint(log.count, ==, 33);
	g_assert_cmpstr(log.group, ==, "currency");

	/* the last item empties the pile: it disappears */
	g_assert_true(lf_loot_system_take(loot, pile, map));
	g_assert_cmpuint(lf_loot_system_get_count(loot), ==, 0);

	/* corpses stay when emptied */
	corpse_box = lf_container_new(LF_CONTAINER_KIND_CORPSE, 66, position);
	coins = lf_item_new_gold(table, 2);
	lf_item_collection_add(lf_container_get_items(corpse_box), coins);
	lf_loot_system_add(loot, corpse_box);
	g_assert_cmpuint(lf_loot_system_take_all(loot, corpse_box), ==, 1);
	g_assert_cmpuint(lf_loot_system_get_count(loot), ==, 1);
	g_assert_cmpint(lf_entity_get_gold(who), ==, 35);

	hook_log_clear(&log);
}

/* a gint sum of purse + stack must not wrap; the rest stays in the pile */
static void
test_loot_gold_ceiling(void)
{
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfLootSystem) loot = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfContainer) pile = NULL;
	g_autoptr(LfContainer) limited = NULL;
	g_autoptr(LfItem) coins = NULL;
	g_autoptr(LfItem) more = NULL;
	gfloat position[3] = { 0.0f, 0.0f, 5.0f };
	LfEntity *who;

	table = lf_ti_template_table();
	random = lf_random_new(1);
	hooks = lf_hook_bus_new();
	loot = lf_loot_system_new(hooks, NULL, table, NULL, random);
	player = lf_player_new("Looter", NULL);
	lf_loot_system_set_player(loot, player);
	who = LF_ENTITY(player);
	lf_loot_system_enter_space(loot, "dungeon:9,9", NULL, 0, 0);

	lf_entity_set_gold(who, 40);
	coins = lf_item_new_gold(table, G_MAXINT);
	pile = lf_container_new(LF_CONTAINER_KIND_RANDOM_TREASURE, 70, position);
	lf_item_collection_add(lf_container_get_items(pile), coins);
	lf_loot_system_add(loot, pile);
	g_assert_true(lf_loot_system_take(loot, pile, coins));
	g_assert_cmpint(lf_entity_get_gold(who), ==, G_MAXINT);
	g_assert_cmpint(lf_item_get_stack_count(coins), ==, 40);
	g_assert_true(lf_item_collection_contains(lf_container_get_items(pile), coins));
	g_assert_false(lf_loot_system_take(loot, pile, coins));
	g_assert_cmpint(lf_entity_get_gold(who), ==, G_MAXINT);
	g_assert_cmpint(lf_item_get_stack_count(coins), ==, 40);

	/* the wallet ceiling uses the same arithmetic when the stack is huge */
	lf_loot_system_set_gold_limit(loot, 1000);
	lf_entity_set_gold(who, 900);
	more = lf_item_new_gold(table, G_MAXINT);
	limited = lf_container_new(LF_CONTAINER_KIND_RANDOM_TREASURE, 71, position);
	lf_item_collection_add(lf_container_get_items(limited), more);
	lf_loot_system_add(loot, limited);
	g_assert_true(lf_loot_system_take(loot, limited, more));
	g_assert_cmpint(lf_entity_get_gold(who), ==, 1000);
	g_assert_cmpint(lf_item_get_stack_count(more), ==, G_MAXINT - 100);
}

static void
test_loot_system_corpse_drop_pick(void)
{
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(LfLootGenerator) generator = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfLootSystem) loot = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfEnemy) rat = NULL;
	g_autoptr(LfItem) sword = NULL;
	g_autoptr(LfItem) dagger = NULL;
	LfContainer *corpse;
	LfContainer *drop;
	LfContainer *hit;
	gfloat feet[3] = { 4.0f, 0.0f, 6.0f };
	gfloat where[3] = { 0.0f, 0.0f, 3.0f };
	gfloat eye[3] = { 0.0f, 0.5f, 0.0f };
	gfloat forward[3] = { 0.0f, 0.0f, 1.0f };
	gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	gfloat shift[3] = { 1.0f, 0.0f, 0.0f };
	gfloat distance;
	gfloat out[3];
	gint archive;

	table = lf_ti_template_table();
	generator = lf_ti_loot_generator(table);
	random = lf_random_new(2);
	hooks = lf_hook_bus_new();
	loot = lf_loot_system_new(hooks, NULL, table, generator, random);
	player = lf_player_new("Killer", NULL);
	lf_loot_system_set_player(loot, player);
	lf_loot_system_enter_space(loot, "dungeon:3,3", NULL, 0, 0);

	/* --- a dead enemy carrying a sword (worn) and gold --- */
	rat = bare_enemy("TestRat", 777);
	lf_entity_set_position(LF_ENTITY(rat), feet);
	sword = weapon(table, 118, 1);
	lf_item_collection_add(lf_entity_get_items(LF_ENTITY(rat)), sword);
	lf_equip_table_equip(lf_entity_get_equipment(LF_ENTITY(rat)), sword, NULL);
	lf_entity_set_gold(LF_ENTITY(rat), 12);
	corpse = lf_loot_system_add_corpse(loot, rat);
	g_assert_nonnull(corpse);
	g_assert_true(lf_loot_system_add_corpse(loot, rat) == corpse);
	g_assert_true(lf_enemy_get_corpse(rat) == corpse);
	g_assert_true(lf_container_get_entity(corpse) == LF_ENTITY(rat));
	g_assert_cmpint(lf_container_get_kind(corpse), ==, LF_CONTAINER_KIND_CORPSE);
	g_assert_cmpuint(lf_container_get_load_id(corpse), ==, 777);
	g_assert_cmpstr(lf_container_get_name(corpse), ==, "TestRat");
	lf_container_get_texture(corpse, &archive, NULL);
	g_assert_cmpint(archive, ==, -1);
	lf_container_get_position(corpse, out);
	g_assert_cmpfloat(out[2], ==, 6.0f);
	g_assert_true(lf_item_collection_contains(lf_container_get_items(corpse), sword));
	g_assert_cmpint(lf_item_collection_count_gold(lf_container_get_items(corpse)), ==, 12);
	g_assert_cmpuint(lf_item_collection_get_count(lf_entity_get_items(LF_ENTITY(rat))), ==, 0);
	g_assert_null(lf_equip_table_get_item(lf_entity_get_equipment(LF_ENTITY(rat)), LF_EQUIP_SLOT_RIGHT_HAND));
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(rat)), ==, 0);

	/* --- dropping: out of the hands, into a new pile --- */
	dagger = weapon(table, 113, 0);
	g_assert_null(lf_loot_system_drop(loot, dagger, where));
	lf_item_collection_add(lf_entity_get_items(LF_ENTITY(player)), dagger);
	lf_equip_table_equip(lf_entity_get_equipment(LF_ENTITY(player)), dagger, NULL);
	drop = lf_loot_system_drop(loot, dagger, where);
	g_assert_nonnull(drop);
	g_assert_cmpint(lf_container_get_kind(drop), ==, LF_CONTAINER_KIND_DROPPED_LOOT);
	g_assert_cmpuint(lf_container_get_load_id(drop), >, LF_LOOT_SYSTEM_DROP_LOAD_ID_BASE);
	g_assert_true(lf_item_collection_contains(lf_container_get_items(drop), dagger));
	g_assert_null(lf_equip_table_get_item(lf_entity_get_equipment(LF_ENTITY(player)),
	                                      LF_EQUIP_SLOT_RIGHT_HAND));
	g_assert_cmpuint(lf_loot_system_get_count(loot), ==, 2);

	/* --- picking: the drop straight ahead, not behind, not too far --- */
	hit = lf_loot_system_pick(loot, eye, forward, LF_LOOT_SYSTEM_REACH, &distance);
	g_assert_true(hit == drop);
	g_assert_cmpfloat_with_epsilon(distance, 3.0f - 0.45f, 1e-4f);
	forward[2] = -1.0f;
	g_assert_null(lf_loot_system_pick(loot, eye, forward, LF_LOOT_SYSTEM_REACH, NULL));
	forward[2] = 1.0f;
	g_assert_null(lf_loot_system_pick(loot, eye, forward, 1.0f, NULL));
	g_assert_null(lf_loot_system_pick(loot, eye, up, 10.0f, NULL));

	/* the floating origin moves every container */
	lf_loot_system_translate(loot, shift);
	lf_container_get_position(drop, out);
	g_assert_cmpfloat(out[0], ==, 1.0f);
	g_assert_null(lf_loot_system_pick(loot, eye, forward, LF_LOOT_SYSTEM_REACH, NULL));
}

static void
test_loot_system_state(void)
{
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(LfLootGenerator) generator = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfLootSystem) loot = NULL;
	g_autoptr(LfLootSystem) other = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfItem) dagger = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) again = NULL;
	g_autoptr(GVariant) broken = NULL;
	g_autoptr(GError) error = NULL;
	LfSceneSpawn spawns[2];
	gfloat where[3] = { 1.0f, 0.0f, 1.0f };
	LfContainer *drop;
	guint64 drop_id;
	GVariantDict dict;

	table = lf_ti_template_table();
	generator = lf_ti_loot_generator(table);
	random = lf_random_new(8);
	hooks = lf_hook_bus_new();
	loot = lf_loot_system_new(hooks, NULL, table, generator, random);
	player = lf_player_new("Saver", NULL);
	lf_loot_system_set_player(loot, player);

	spawns[0] = treasure_spawn(LF_SPAWN_KIND_RANDOM_TREASURE, 201, 1.0f);
	spawns[1] = treasure_spawn(LF_SPAWN_KIND_RANDOM_TREASURE, 202, 2.0f);
	lf_loot_system_enter_space(loot, "dungeon:5,5", spawns, 2, 6);
	lf_loot_system_take_all(loot, lf_loot_system_find(loot, 201));
	lf_loot_system_enter_space(loot, "interior:1,1:0,0:3", NULL, 0, -1);
	dagger = weapon(table, 113, 0);
	lf_item_collection_add(lf_entity_get_items(LF_ENTITY(player)), dagger);
	drop = lf_loot_system_drop(loot, dagger, where);
	drop_id = lf_container_get_load_id(drop);

	state = lf_loot_system_save_state(loot);
	g_assert_false(g_variant_is_floating(state));
	g_assert_true(g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT));

	/* a second system restores into the interior (its active space) */
	other = lf_loot_system_new(hooks, NULL, table, generator, random);
	lf_loot_system_set_player(other, player);
	lf_loot_system_enter_space(other, "interior:1,1:0,0:3", NULL, 0, -1);
	g_assert_true(lf_loot_system_restore_state(other, state, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_loot_system_get_count(other), ==, 1);
	g_assert_true(lf_item_collection_get_count(lf_container_get_items(lf_loot_system_find(other, drop_id))) == 1);
	again = lf_loot_system_save_state(other);
	g_assert_true(g_variant_equal(state, again));

	/* the dungeon: the emptied pile stays gone, the other is back */
	lf_loot_system_enter_space(other, "dungeon:5,5", spawns, 2, 6);
	g_assert_null(lf_loot_system_find(other, 201));
	g_assert_nonnull(lf_loot_system_find(other, 202));
	g_assert_cmpuint(lf_loot_system_get_count(other), ==, 1);

	/* drops keep counting after a restore */
	{
		g_autoptr(LfItem) map = NULL;
		LfContainer *next;

		map = lf_item_new(table, LF_ITEM_GROUP_MAPS, 0, NULL);
		lf_item_collection_add(lf_entity_get_items(LF_ENTITY(player)), map);
		next = lf_loot_system_drop(other, map, where);
		g_assert_cmpuint(lf_container_get_load_id(next), ==, drop_id + 1);
	}

	/* broken states change nothing */
	broken = g_variant_ref_sink(g_variant_new_int32(3));
	g_assert_false(lf_loot_system_restore_state(other, broken, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_clear_pointer(&broken, g_variant_unref);
	g_variant_dict_init(&dict, state);
	g_variant_dict_remove(&dict, "removed");
	broken = g_variant_ref_sink(g_variant_dict_end(&dict));
	g_assert_false(lf_loot_system_restore_state(other, broken, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_clear_pointer(&broken, g_variant_unref);
	{
		GVariantBuilder spaces;
		GVariantBuilder bad_list;

		g_variant_builder_init(&bad_list, G_VARIANT_TYPE("av"));
		g_variant_builder_add(&bad_list, "v", g_variant_new_int32(1));
		g_variant_builder_init(&spaces, G_VARIANT_TYPE_VARDICT);
		g_variant_builder_add(&spaces, "{sv}", "dungeon:5,5", g_variant_builder_end(&bad_list));
		g_variant_dict_init(&dict, state);
		g_variant_dict_insert_value(&dict, "spaces", g_variant_builder_end(&spaces));
		broken = g_variant_ref_sink(g_variant_dict_end(&dict));
		g_assert_false(lf_loot_system_restore_state(other, broken, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
	g_assert_nonnull(lf_loot_system_find(other, 202));
	g_assert_cmpstr(lf_loot_system_get_space_key(other), ==, "dungeon:5,5");
}

/* =========================================================================
 * The session and the script API
 * ========================================================================= */

static void
test_session_follows_world(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	LfLootSystem *loot;

	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);
	loot = lf_session_get_loot(session);
	g_assert_null(lf_loot_system_get_space_key(loot));

	options = lf_new_game_options_new_from_config(world.config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
	/* the loot system follows LfWorld::space-changed */
	g_assert_cmpstr(lf_loot_system_get_space_key(loot), ==, "dungeon:101,200");

	/* the fixture dungeon has no treasure markers */
	g_assert_cmpuint(lf_loot_system_get_count(loot), ==, 0);

	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

static gboolean
lua_available(void)
{
	return lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(),
	                                          LRG_SCRIPT_LANGUAGE_LUA);
}

/* reads a Lua global of @owner */
static void
get_global(
	LfModHost   *host,
	const gchar *owner,
	const gchar *name,
	GValue      *out
){
	g_autoptr(GError) error = NULL;
	LrgScripting *scripting;

	scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner));
	g_assert_nonnull(scripting);
	g_assert_true(lrg_scripting_get_global(scripting, name, out, &error));
	g_assert_no_error(error);
}

static gboolean
global_boolean(
	LfModHost   *host,
	const gchar *owner,
	const gchar *name
){
	GValue value = G_VALUE_INIT;
	gboolean result;

	get_global(host, owner, name, &value);
	g_assert_true(G_VALUE_HOLDS_BOOLEAN(&value));
	result = g_value_get_boolean(&value);
	g_value_unset(&value);
	return result;
}

static void
test_script_api(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(LfContainer) pile = NULL;
	g_autoptr(LfItem) dagger = NULL;
	g_autoptr(LfItem) sword = NULL;
	g_autoptr(LfItem) gold = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *owner = NULL;
	g_autofree gchar *script = NULL;
	g_autoptr(LfHookEvent) startup = NULL;
	gfloat position[3] = { 0.0f, 0.0f, 0.0f };
	LfEntity *player;

	if (!lua_available()) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}

	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);
	table = lf_ti_template_table();
	player = LF_ENTITY(lf_session_get_player(session));

	/* the player carries a dagger; a pile holds a sword and gold */
	dagger = weapon(table, 113, 0);
	lf_item_collection_add(lf_entity_get_items(player), dagger);
	pile = lf_container_new(LF_CONTAINER_KIND_RANDOM_TREASURE, 9001, position);
	sword = weapon(table, 120, 1);
	gold = lf_item_new_gold(table, 15);
	lf_item_collection_add(lf_container_get_items(pile), sword);
	lf_item_collection_add(lf_container_get_items(pile), gold);
	lf_loot_system_add(lf_session_get_loot(session), pile);

	script = g_strdup_printf(
		"function check(ev)\n"
		"  ok_count = lf.items.count() == 1\n"
		"  ok_name = lf.items.name(0) == 'Iron TestItem113' and lf.items.name(5) == nil\n"
		"  local uid = lf.items.uid(0)\n"
		"  ok_uid = uid == '%" G_GUINT64_FORMAT "' and lf.items.uid(3) == nil\n"
		"  ok_equip = lf.items.equip(uid) == 'right-hand' and lf.items.equipped('right-hand') == uid\n"
		"  ok_unequip = lf.items.unequip(uid) and not lf.items.unequip(uid)\n"
		"    and lf.items.equipped('right-hand') == nil\n"
		"  ok_bad_slot = not pcall(lf.items.equipped, 'pocket')\n"
		"  ok_bad_item = not pcall(lf.items.equip, '99999999999')\n"
		"  ok_containers = lf.items.containers() == 1 and lf.items.container_id(0) == '9001'\n"
		"    and lf.items.container_id(1) == nil and lf.items.container_items('9001') == 2\n"
		"  ok_open = lf.items.open('9001')\n"
		"  ok_missing = not pcall(lf.items.take_all, '42')\n"
		"  ok_take = lf.items.take('9001', '%" G_GUINT64_FORMAT "')\n"
		"    and not lf.items.take('9001', '%" G_GUINT64_FORMAT "')\n"
		"  ok_take_all = lf.items.take_all('9001') == 1 and lf.items.gold() == 15\n"
		"    and lf.items.containers() == 0 and lf.items.count() == 2\n"
		"  local dropped = lf.items.drop(uid)\n"
		"  ok_drop = dropped ~= nil and lf.items.containers() == 1 and lf.items.count() == 1\n"
		"    and lf.items.container_items(dropped) == 1\n"
		"end\n"
		"lf.on('startup', 'check')\n",
		lf_item_get_uid(dagger), lf_item_get_uid(sword), lf_item_get_uid(sword));
	dir = g_build_filename(g_get_user_data_dir(), "scripts", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	path = g_build_filename(dir, "items.lua", NULL);
	g_assert_true(g_file_set_contents(path, script, -1, &error));

	host = lf_mod_host_new(world.config, world.hooks, NULL);
	lf_mod_host_set_session(host, session);
	owner = lf_mod_host_load_script_file(host, path, &error);
	g_assert_no_error(error);
	g_assert_nonnull(owner);
	startup = lf_hook_event_new(LF_HOOK_STARTUP);
	lf_hook_bus_emit(world.hooks, startup);

	g_assert_true(global_boolean(host, owner, "ok_count"));
	g_assert_true(global_boolean(host, owner, "ok_name"));
	g_assert_true(global_boolean(host, owner, "ok_uid"));
	g_assert_true(global_boolean(host, owner, "ok_equip"));
	g_assert_true(global_boolean(host, owner, "ok_unequip"));
	g_assert_true(global_boolean(host, owner, "ok_bad_slot"));
	g_assert_true(global_boolean(host, owner, "ok_bad_item"));
	g_assert_true(global_boolean(host, owner, "ok_containers"));
	g_assert_true(global_boolean(host, owner, "ok_open"));
	g_assert_true(global_boolean(host, owner, "ok_missing"));
	g_assert_true(global_boolean(host, owner, "ok_take"));
	g_assert_true(global_boolean(host, owner, "ok_take_all"));
	g_assert_true(global_boolean(host, owner, "ok_drop"));

	g_clear_object(&host);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/items/templates/layout", test_template_layout);
	g_test_add_func("/items/templates/errors", test_template_layout_errors);
	g_test_add_func("/items/item/weapons", test_item_weapons);
	g_test_add_func("/items/item/armor", test_item_armor);
	g_test_add_func("/items/item/misc", test_item_misc);
	g_test_add_func("/items/item/state", test_item_state);
	g_test_add_func("/items/collection/basics", test_collection);
	g_test_add_func("/items/collection/stacking", test_collection_stacking);
	g_test_add_func("/items/collection/stack-ceiling", test_collection_stack_ceiling);
	g_test_add_func("/items/collection/state", test_collection_state);
	g_test_add_func("/items/equip/rules", test_equip_rules);
	g_test_add_func("/items/equip/armor-values", test_equip_armor_values);
	g_test_add_func("/items/equip/state", test_equip_state);
	g_test_add_func("/items/builder/starting-gear", test_starting_gear);
	g_test_add_func("/items/builder/starting-gear-errors", test_starting_gear_errors);
	g_test_add_func("/items/builder/random", test_builder_random);
	g_test_add_func("/items/loot/tables", test_loot_tables);
	g_test_add_func("/items/loot/rolls", test_loot_rolls);
	g_test_add_func("/items/loot/enemies", test_loot_enemies);
	g_test_add_func("/items/loot/table-errors", test_loot_table_errors);
	g_test_add_func("/items/container/state", test_container_state);
	g_test_add_func("/items/loot-system/spaces", test_loot_system_spaces);
	g_test_add_func("/items/loot-system/taking", test_loot_system_taking);
	g_test_add_func("/items/loot-system/gold-ceiling", test_loot_gold_ceiling);
	g_test_add_func("/items/loot-system/corpse-drop-pick", test_loot_system_corpse_drop_pick);
	g_test_add_func("/items/loot-system/state", test_loot_system_state);
	g_test_add_func("/items/session/follows-world", test_session_follows_world);
	g_test_add_func("/items/script-api", test_script_api);

	return g_test_run();
}
