/*
 * lf-loot-generator.c - random loot for corpses and treasure piles
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U3.4 (items).  Ports Daggerfall Unity's LootTables (GetMatrix,
 * GenerateLoot, GenerateRandomLoot, RandomIngredient), DaggerfallLoot
 * (GenerateItems, RandomlyAddMap/Potion/PotionRecipe), the loot part of
 * EnemyEntity.SetEnemyCareer and ItemHelper.AssignEnemyStartingEquipment
 * (MIT, Copyright (c) 2009-2023 Daggerfall Workshop).  The chances come
 * from data/tables/loot.yaml.  Every random decision draws from the
 * caller's LfRandom in DFU's order.  See docs/items/loot.org.
 *
 * M5 (U5.5 block below): magic items come from the session's MAGIC.DEF
 * (lf_magic_items_create_random_full(); without MAGIC.DEF the mundane
 * base item stays the loot), potion and recipe rolls give a random
 * registered potion or recipe, enemy weapons may be poisoned.  The
 * session is found through the template table
 * (lf_magic_items_get_session()).  Books have no title until the book
 * reader lands.
 */

#include "librefall.h"
#include "items/lf-items-private.h"
#include "items/lf-magic-items-private.h"

#include <string.h>

/* one DFU LootChanceMatrix */
typedef struct {
	gint min_gold;
	gint max_gold;
	gint p1;
	gint p2;
	gint c1;
	gint c2;
	gint c3;
	gint m1;
	gint am;
	gint wp;
	gint mi;
	gint cl;
	gint bk;
	gint m2;
	gint rl;
} Matrix;

/* the map, potion and recipe chances of a dungeon key */
typedef struct {
	gint map;
	gint potion;
	gint recipe;
} Extras;

struct _LfLootGenerator {
	GObject              parent_instance;

	LfItemTemplateTable *templates;        /* owned */
	GHashTable          *matrices;         /* key -> Matrix (owned) */
	GPtrArray           *dungeon_keys;     /* gchar* by dungeon type */
	GHashTable          *extras;           /* key -> Extras (owned) */
	gint                 enemy_potion;
	gint                 enemy_recipe;
	gint                 map_group_index;
	gint                 treasure_archive;
	GArray              *treasure_icons;   /* gint */
	GArray              *magic_groups;     /* LfItemGroup */
	GHashTable          *monster_variants; /* mobile id -> variant + 1 */
	gint                 class_variants;
	gint                 city_watch;
	gint                 one_handed[2];
	gint                 shields[2];
	gint                 off_hand[2];
	gint                 off_hand_chance;
	gint                 two_handed[2];
	GArray              *armor_chances;    /* gint by variant */
	GArray              *armor_pieces;     /* gint template */
	LfMobileGender       gender;
	LfBookCatalog       *books;            /* M7: owned, nullable */
};

G_DEFINE_FINAL_TYPE(LfLootGenerator, lf_loot_generator, G_TYPE_OBJECT)

static void
lf_loot_generator_dispose(GObject *object)
{
	g_clear_object(&LF_LOOT_GENERATOR(object)->templates);
	g_clear_object(&LF_LOOT_GENERATOR(object)->books);
	G_OBJECT_CLASS(lf_loot_generator_parent_class)->dispose(object);
}

static void
lf_loot_generator_finalize(GObject *object)
{
	LfLootGenerator *self;

	self = LF_LOOT_GENERATOR(object);
	g_hash_table_unref(self->matrices);
	g_ptr_array_unref(self->dungeon_keys);
	g_hash_table_unref(self->extras);
	g_array_unref(self->treasure_icons);
	g_array_unref(self->magic_groups);
	g_hash_table_unref(self->monster_variants);
	g_array_unref(self->armor_chances);
	g_array_unref(self->armor_pieces);
	G_OBJECT_CLASS(lf_loot_generator_parent_class)->finalize(object);
}

static void
lf_loot_generator_class_init(LfLootGeneratorClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_loot_generator_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_loot_generator_finalize;
}

static void
lf_loot_generator_init(LfLootGenerator *self)
{
	self->matrices = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	self->dungeon_keys = g_ptr_array_new_with_free_func(g_free);
	self->extras = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	self->treasure_icons = g_array_new(FALSE, FALSE, sizeof(gint));
	self->magic_groups = g_array_new(FALSE, FALSE, sizeof(gint));
	self->monster_variants = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->armor_chances = g_array_new(FALSE, FALSE, sizeof(gint));
	self->armor_pieces = g_array_new(FALSE, FALSE, sizeof(gint));
	self->gender = LF_MOBILE_GENDER_MALE;
	self->map_group_index = -1;
	self->city_watch = -1;
}

/* =========================================================================
 * Reading the "loot" table
 * ========================================================================= */

/* an LF_ERROR_INVALID_DATA error about the loot table */
static gboolean
loot_error(
	GError      **error,
	const gchar  *what
){
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "loot table: %s", what);
	return FALSE;
}

/* a required non-negative integer member */
static gboolean
member_count(
	GVariant     *dict,
	const gchar  *key,
	gint         *out,
	GError      **error
){
	gint64 value;

	if (!lf_items_node_member_int(dict, key, &value) || value < 0 || value > G_MAXINT / 4) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "loot table: \"%s\" is missing or not a small non-negative integer", key);
		return FALSE;
	}
	*out = (gint)value;
	return TRUE;
}

/* an av of integers into @out */
static gboolean
int_list(
	GVariant     *node,
	GArray       *out,
	const gchar  *what,
	GError      **error
){
	gsize i;

	for (i = 0; i < lf_items_node_length(node); i++) {
		g_autoptr(GVariant) element = NULL;
		gint64 value;
		gint v;

		element = lf_items_node_element(node, i);
		if (!lf_items_node_int(element, &value))
			return loot_error(error, what);
		v = (gint)value;
		g_array_append_val(out, v);
	}
	return TRUE;
}

/* a two-element [first, last] template range */
static gboolean
template_range(
	GVariant     *dict,
	const gchar  *key,
	gint         *out,
	GError      **error
){
	g_autoptr(GVariant) node = NULL;
	g_autoptr(GArray) values = NULL;

	node = lf_items_node_member(dict, key);
	values = g_array_new(FALSE, FALSE, sizeof(gint));
	if (!int_list(node, values, key, error))
		return FALSE;
	if (values->len != 2 || g_array_index(values, gint, 0) > g_array_index(values, gint, 1)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "loot table: enemy-equipment.%s needs [first, last]", key);
		return FALSE;
	}
	out[0] = g_array_index(values, gint, 0);
	out[1] = g_array_index(values, gint, 1);
	return TRUE;
}

/* data.tables: one matrix per key */
static gboolean
read_matrices(
	LfLootGenerator  *self,
	GVariant         *data,
	GError          **error
){
	g_autoptr(GVariant) tables = NULL;
	GVariantIter iter;
	const gchar *key;
	GVariant *boxed;

	tables = lf_items_node_member(data, "tables");
	if (tables == NULL || !g_variant_is_of_type(tables, G_VARIANT_TYPE_VARDICT) ||
	    g_variant_n_children(tables) == 0)
		return loot_error(error, "no tables");

	g_variant_iter_init(&iter, tables);
	while (g_variant_iter_next(&iter, "{&sv}", &key, &boxed)) {
		g_autoptr(GVariant) row = NULL;
		Matrix m;

		row = boxed;
		while (g_variant_is_of_type(row, G_VARIANT_TYPE_VARIANT)) {
			GVariant *inner;

			inner = g_variant_get_variant(row);
			g_variant_unref(row);
			row = inner;
		}
		if (!member_count(row, "min-gold", &m.min_gold, error) ||
		    !member_count(row, "max-gold", &m.max_gold, error) ||
		    !member_count(row, "p1", &m.p1, error) || !member_count(row, "p2", &m.p2, error) ||
		    !member_count(row, "c1", &m.c1, error) || !member_count(row, "c2", &m.c2, error) ||
		    !member_count(row, "c3", &m.c3, error) || !member_count(row, "m1", &m.m1, error) ||
		    !member_count(row, "am", &m.am, error) || !member_count(row, "wp", &m.wp, error) ||
		    !member_count(row, "mi", &m.mi, error) || !member_count(row, "cl", &m.cl, error) ||
		    !member_count(row, "bk", &m.bk, error) || !member_count(row, "m2", &m.m2, error) ||
		    !member_count(row, "rl", &m.rl, error)) {
			g_prefix_error(error, "key %s: ", key);
			return FALSE;
		}
		if (m.min_gold > m.max_gold) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "loot table: key %s has min-gold above max-gold", key);
			return FALSE;
		}
		g_hash_table_insert(self->matrices, g_strdup(key), g_memdup2(&m, sizeof(m)));
	}
	return TRUE;
}

/* data.dungeon-keys and data.dungeon-extras */
static gboolean
read_dungeons(
	LfLootGenerator  *self,
	GVariant         *data,
	GError          **error
){
	g_autoptr(GVariant) keys = NULL;
	g_autoptr(GVariant) extras = NULL;
	GVariantIter iter;
	const gchar *key;
	GVariant *boxed;
	gsize i;

	keys = lf_items_node_member(data, "dungeon-keys");
	for (i = 0; i < lf_items_node_length(keys); i++) {
		g_autoptr(GVariant) node = NULL;
		const gchar *name;

		node = lf_items_node_element(keys, i);
		name = lf_items_node_string(node);
		if (name == NULL || !g_hash_table_contains(self->matrices, name))
			return loot_error(error, "a dungeon key names no table");
		g_ptr_array_add(self->dungeon_keys, g_strdup(name));
	}

	extras = lf_items_node_member(data, "dungeon-extras");
	if (extras == NULL)
		return TRUE;
	if (!g_variant_is_of_type(extras, G_VARIANT_TYPE_VARDICT))
		return loot_error(error, "dungeon-extras is not a mapping");
	g_variant_iter_init(&iter, extras);
	while (g_variant_iter_next(&iter, "{&sv}", &key, &boxed)) {
		g_autoptr(GVariant) row = NULL;
		Extras e;

		row = boxed;
		while (g_variant_is_of_type(row, G_VARIANT_TYPE_VARIANT)) {
			GVariant *inner;

			inner = g_variant_get_variant(row);
			g_variant_unref(row);
			row = inner;
		}
		if (!member_count(row, "map", &e.map, error) ||
		    !member_count(row, "potion", &e.potion, error) ||
		    !member_count(row, "recipe", &e.recipe, error))
			return FALSE;
		g_hash_table_insert(self->extras, g_strdup(key), g_memdup2(&e, sizeof(e)));
	}
	return TRUE;
}

/* data.enemy-equipment */
static gboolean
read_equipment(
	LfLootGenerator  *self,
	GVariant         *data,
	GError          **error
){
	g_autoptr(GVariant) equipment = NULL;
	g_autoptr(GVariant) monsters = NULL;
	g_autoptr(GVariant) chances = NULL;
	g_autoptr(GVariant) pieces = NULL;
	gint64 value;
	gsize i;

	equipment = lf_items_node_member(data, "enemy-equipment");
	if (equipment == NULL)
		return loot_error(error, "no enemy-equipment");

	monsters = lf_items_node_member(equipment, "monsters");
	for (i = 0; i < lf_items_node_length(monsters); i++) {
		g_autoptr(GVariant) entry = NULL;
		gint mobile;
		gint variant;

		entry = lf_items_node_element(monsters, i);
		if (!member_count(entry, "mobile", &mobile, error) ||
		    !member_count(entry, "variant", &variant, error))
			return FALSE;
		g_hash_table_insert(self->monster_variants, GINT_TO_POINTER(mobile),
		                    GINT_TO_POINTER(variant + 1));
	}
	if (!member_count(equipment, "class-variants", &self->class_variants, error) ||
	    !member_count(equipment, "off-hand-chance", &self->off_hand_chance, error) ||
	    !template_range(equipment, "one-handed", self->one_handed, error) ||
	    !template_range(equipment, "shields", self->shields, error) ||
	    !template_range(equipment, "off-hand", self->off_hand, error) ||
	    !template_range(equipment, "two-handed", self->two_handed, error))
		return FALSE;
	if (lf_items_node_member_int(equipment, "city-watch", &value))
		self->city_watch = (gint)value;

	chances = lf_items_node_member(equipment, "armor-chances");
	pieces = lf_items_node_member(equipment, "armor-pieces");
	if (!int_list(chances, self->armor_chances, "armor-chances", error) ||
	    !int_list(pieces, self->armor_pieces, "armor-pieces", error))
		return FALSE;
	if (self->armor_chances->len == 0)
		return loot_error(error, "no armor-chances");
	return TRUE;
}

/*
 * lf_loot_generator_new_from_data:
 * Reads and checks every part of the loot table; any error drops the
 * generator.
 */
LfLootGenerator *
lf_loot_generator_new_from_data(
	LfItemTemplateTable  *templates,
	GVariant             *data,
	GError              **error
){
	g_autoptr(LfLootGenerator) self = NULL;
	g_autoptr(GVariant) icons = NULL;
	g_autoptr(GVariant) groups = NULL;
	gint64 value;
	gsize i;

	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (data == NULL || !g_variant_is_of_type(data, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "loot table: data is not a mapping");
		return NULL;
	}

	self = (LfLootGenerator *)g_object_new(LF_TYPE_LOOT_GENERATOR, NULL);
	self->templates = (LfItemTemplateTable *)g_object_ref(templates);

	if (!read_matrices(self, data, error) ||
	    !read_dungeons(self, data, error) ||
	    !read_equipment(self, data, error))
		return NULL;
	if (!member_count(data, "enemy-potion-chance", &self->enemy_potion, error) ||
	    !member_count(data, "enemy-recipe-chance", &self->enemy_recipe, error) ||
	    !member_count(data, "map-group-index", &self->map_group_index, error))
		return NULL;

	self->treasure_archive = 216;
	if (lf_items_node_member_int(data, "treasure-archive", &value))
		self->treasure_archive = (gint)value;
	icons = lf_items_node_member(data, "treasure-icons");
	if (!int_list(icons, self->treasure_icons, "treasure-icons", error))
		return NULL;
	if (self->treasure_icons->len == 0) {
		loot_error(error, "no treasure-icons");
		return NULL;
	}

	groups = lf_items_node_member(data, "magic-item-groups");
	for (i = 0; i < lf_items_node_length(groups); i++) {
		g_autoptr(GVariant) node = NULL;
		gint group;

		node = lf_items_node_element(groups, i);
		if (lf_items_node_string(node) == NULL ||
		    !lf_enum_from_nick(LF_TYPE_ITEM_GROUP, lf_items_node_string(node), &group)) {
			loot_error(error, "magic-item-groups names an unknown group");
			return NULL;
		}
		g_array_append_val(self->magic_groups, group);
	}
	return (LfLootGenerator *)g_steal_pointer(&self);
}

LfLootGenerator *
lf_loot_generator_new(
	LfItemTemplateTable  *templates,
	LfTables             *tables,
	GError              **error
){
	GVariant *data;

	g_return_val_if_fail(LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);
	g_return_val_if_fail(LF_IS_TABLES(tables), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	data = lf_tables_get_data(tables, "loot");
	if (data == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no loot table");
		return NULL;
	}
	return lf_loot_generator_new_from_data(templates, data, error);
}

void
lf_loot_generator_set_player_gender(
	LfLootGenerator *self,
	LfMobileGender   gender
){
	g_return_if_fail(LF_IS_LOOT_GENERATOR(self));

	self->gender = gender;
}

LfMobileGender
lf_loot_generator_get_player_gender(LfLootGenerator *self)
{
	g_return_val_if_fail(LF_IS_LOOT_GENERATOR(self), LF_MOBILE_GENDER_MALE);

	return self->gender;
}

gboolean
lf_loot_generator_has_key(
	LfLootGenerator *self,
	const gchar     *key
){
	g_return_val_if_fail(LF_IS_LOOT_GENERATOR(self), FALSE);

	return key != NULL && g_hash_table_contains(self->matrices, key);
}

const gchar *
lf_loot_generator_get_dungeon_key(
	LfLootGenerator *self,
	gint             dungeon_type
){
	g_return_val_if_fail(LF_IS_LOOT_GENERATOR(self), NULL);

	if (dungeon_type < 0 || dungeon_type >= (gint)self->dungeon_keys->len)
		return NULL;
	return (const gchar *)g_ptr_array_index(self->dungeon_keys, dungeon_type);
}

/* =========================================================================
 * Generation
 * ========================================================================= */

/* adds @item (when made) to @destination and drops our reference */
static void
put(
	LfItemCollection *destination,
	LfItem           *item
){
	if (item == NULL)
		return;
	lf_item_collection_add(destination, item);
	g_object_unref(item);
}

/* --- U5.5 (items) block: magic items, potions, weapon poison --- */

/* the session's magic system behind the templates, NULL without one */
static LfMagic *
session_magic(LfLootGenerator *self)
{
	LfSession *session;

	session = lf_magic_items_get_session(self->templates);
	return session != NULL ? lf_session_get_magic(session) : NULL;
}

/*
 * magic_item:
 * DFU CreateRandomMagicItem from the session's MAGIC.DEF; NULL when there
 * is no MAGIC.DEF (the caller falls back to the mundane base item).
 */
static LfItem *
magic_item(
	LfLootGenerator *self,
	gint             level,
	LfRandom        *random
){
	g_autoptr(GError) error = NULL;
	LfSession *session;
	LfMagic *magic;
	LfItem *item;

	magic = session_magic(self);
	if (magic == NULL || lf_magic_get_magic_def(magic) == NULL)
		return NULL;
	session = lf_magic_items_get_session(self->templates);
	item = lf_magic_items_create_random_full(lf_magic_get_magic_def(magic), self->templates,
	                                         level, self->gender, lf_magic_get_spells(magic),
	                                         lf_session_get_enemies(session), random, &error);
	if (item == NULL)
		g_debug("loot: magic item: %s", error->message);
	return item;
}

/*
 * maybe_potions:
 * DFU RandomlyAddPotion / RandomlyAddPotionRecipe: a random registered
 * potion, a random recipe.  Without the magic system the rolls still
 * happen so the sequence of draws stays DFU's.
 */
static void
maybe_potions(
	LfLootGenerator  *self,
	gint              potion_chance,
	gint              recipe_chance,
	LfRandom         *random,
	LfItemCollection *destination
){
	LfMagic *magic;

	magic = session_magic(self);
	if (lf_random_success_roll(random, potion_chance) && magic != NULL) {
		g_autoptr(GError) error = NULL;

		put(destination, lf_potion_create_random(lf_magic_get_registry(magic), self->templates,
		                                         random, &error));
		if (error != NULL)
			g_debug("loot: potion: %s", error->message);
	}
	if (lf_random_success_roll(random, recipe_chance) && magic != NULL)
		put(destination, lf_potion_create_recipe_item(lf_magic_get_registry(magic),
		                                              self->templates, random));
}

/* --- end of the U5.5 block --- */

/*
 * magic_base_item:
 * A magic item roll.  DFU picks a MAGIC.DEF template and from it a base
 * group (magic_item(), U5.5); without MAGIC.DEF the base group is drawn
 * uniformly from magic-item-groups and the mundane base item is the
 * loot.
 */
static LfItem *
magic_base_item(
	LfLootGenerator *self,
	gint             level,
	LfRandom        *random
){
	LfItemGroup group;
	LfItem *item;
	guint tries;

	item = magic_item(self, level, random);
	if (item != NULL)
		return item;
	if (self->magic_groups->len == 0)
		return NULL;
	group = (LfItemGroup)g_array_index(self->magic_groups, gint,
	                                   lf_random_range(random, 0, (gint)self->magic_groups->len));
	switch (group) {
	case LF_ITEM_GROUP_WEAPONS:
		/* magic arrows do not exist: roll again, as DFU (bounded, so a
		 * degenerate random source cannot hang the game) */
		item = lf_item_builder_create_random_weapon(self->templates, level, self->gender, random);
		for (tries = 0; item != NULL && tries < 64 &&
		     lf_item_get_template_index(item) == LF_ITEM_TEMPLATE_ARROW; tries++) {
			g_object_unref(item);
			item = lf_item_builder_create_random_weapon(self->templates, level, self->gender, random);
		}
		return item;
	case LF_ITEM_GROUP_ARMOR:
		return lf_item_builder_create_random_armor(self->templates, level, self->gender, random);
	case LF_ITEM_GROUP_MENS_CLOTHING:
	case LF_ITEM_GROUP_WOMENS_CLOTHING:
		return lf_item_builder_create_random_clothing(self->templates, self->gender, random);
	default:
		return lf_item_builder_create_random_from_group(self->templates, group, random);
	}
}

/* DFU RandomIngredient: repeated rolls at halving chance */
static void
random_ingredients(
	LfLootGenerator  *self,
	gfloat            chance,
	LfItemGroup       group,
	LfRandom         *random,
	LfItemCollection *destination
){
	while (lf_random_success_roll(random, (gint)chance)) {
		put(destination, lf_item_builder_create_random_from_group(self->templates, group, random));
		chance *= 0.5f;
	}
}

/* the kind of item a repeated category roll makes */
typedef enum {
	CATEGORY_WEAPON,
	CATEGORY_ARMOR,
	CATEGORY_MAGIC,
	CATEGORY_CLOTHING,
	CATEGORY_BOOK,
	CATEGORY_RELIGIOUS
} Category;

/* one item of @category */
static LfItem *
category_item(
	LfLootGenerator *self,
	Category         category,
	gint             level,
	LfRandom        *random
){
	switch (category) {
	case CATEGORY_WEAPON:
		return lf_item_builder_create_random_weapon(self->templates, level, self->gender, random);
	case CATEGORY_ARMOR:
		return lf_item_builder_create_random_armor(self->templates, level, self->gender, random);
	case CATEGORY_MAGIC:
		return magic_base_item(self, level, random);
	case CATEGORY_CLOTHING:
		return lf_item_builder_create_random_clothing(self->templates, self->gender, random);
	case CATEGORY_BOOK: {
		LfItem *book;

		book = lf_item_builder_create_random_book(self->templates, random);
		/* M7: a real book and its price (the shops' rule, U7.4) */
		if (book != NULL && self->books != NULL)
			(void)lf_book_catalog_apply_random(self->books, book, random);
		return book;
	}
	case CATEGORY_RELIGIOUS:
	default:
		return lf_item_builder_create_random_from_group(self->templates,
		                                                LF_ITEM_GROUP_RELIGIOUS_ITEMS, random);
	}
}

/* while the roll succeeds: one more item, half the chance */
static void
roll_category(
	LfLootGenerator  *self,
	Category          category,
	gfloat            chance,
	gint              level,
	LfRandom         *random,
	LfItemCollection *destination
){
	while (lf_random_success_roll(random, (gint)chance)) {
		put(destination, category_item(self, category, level, random));
		chance *= 0.5f;
	}
}

/*
 * generate_matrix:
 * DFU LootTables.GenerateRandomLoot: gold (range times level), weapons,
 * armor, ingredients (creature and plant tables one and two scale with
 * the level), magic items, clothing, books, religious items.
 */
static void
generate_matrix(
	LfLootGenerator  *self,
	const Matrix     *m,
	gint              level,
	LfRandom         *random,
	LfItemCollection *destination
){
	LfHookEvent *event;
	gint gold;

	/* U8.7: the level loot is rolled for, then the gold, as mods see them */
	event = lf_formula_hooks_begin(LF_HOOK_FORMULA_LOOT_LEVEL);
	if (event != NULL) {
		level = lf_formula_hooks_finish_int(event, level);
		level = MAX(1, level);
	}
	gold = lf_random_range(random, m->min_gold, m->max_gold + 1) * level;
	event = lf_formula_hooks_begin(LF_HOOK_FORMULA_GOLD);
	if (event != NULL) {
		lf_hook_event_set_int(event, "level", level);
		gold = lf_formula_hooks_finish_int(event, gold);
		gold = MAX(0, gold);
	}
	if (gold > 0)
		put(destination, lf_item_new_gold(self->templates, gold));

	roll_category(self, CATEGORY_WEAPON, (gfloat)m->wp, level, random, destination);
	roll_category(self, CATEGORY_ARMOR, (gfloat)m->am, level, random, destination);

	random_ingredients(self, (gfloat)(m->c1 * level), LF_ITEM_GROUP_CREATURE_INGREDIENTS1, random, destination);
	random_ingredients(self, (gfloat)(m->c2 * level), LF_ITEM_GROUP_CREATURE_INGREDIENTS2, random, destination);
	random_ingredients(self, (gfloat)m->c3, LF_ITEM_GROUP_CREATURE_INGREDIENTS3, random, destination);
	random_ingredients(self, (gfloat)(m->p1 * level), LF_ITEM_GROUP_PLANT_INGREDIENTS1, random, destination);
	random_ingredients(self, (gfloat)(m->p2 * level), LF_ITEM_GROUP_PLANT_INGREDIENTS2, random, destination);
	random_ingredients(self, (gfloat)m->m1, LF_ITEM_GROUP_MISCELLANEOUS_INGREDIENTS1, random, destination);
	random_ingredients(self, (gfloat)m->m2, LF_ITEM_GROUP_MISCELLANEOUS_INGREDIENTS2, random, destination);

	roll_category(self, CATEGORY_MAGIC, (gfloat)m->mi, level, random, destination);
	roll_category(self, CATEGORY_CLOTHING, (gfloat)m->cl, level, random, destination);
	roll_category(self, CATEGORY_BOOK, (gfloat)m->bk, level, random, destination);
	roll_category(self, CATEGORY_RELIGIOUS, (gfloat)m->rl, level, random, destination);
}

/* DFU RandomlyAddMap: a map (misc items) on success */
static void
maybe_map(
	LfLootGenerator  *self,
	gint              chance,
	LfRandom         *random,
	LfItemCollection *destination
){
	if (lf_random_success_roll(random, chance))
		put(destination, lf_item_new(self->templates, LF_ITEM_GROUP_MISC_ITEMS,
		                             self->map_group_index, NULL));
}

gboolean
lf_loot_generator_generate(
	LfLootGenerator   *self,
	const gchar       *key,
	gint               player_level,
	LfRandom          *random,
	LfItemCollection  *destination,
	GError           **error
){
	const Matrix *m;

	g_return_val_if_fail(LF_IS_LOOT_GENERATOR(self), FALSE);
	g_return_val_if_fail(key != NULL, FALSE);
	g_return_val_if_fail(LF_IS_RANDOM(random), FALSE);
	g_return_val_if_fail(LF_IS_ITEM_COLLECTION(destination), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	m = (const Matrix *)g_hash_table_lookup(self->matrices, key);
	if (m == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no loot table key \"%s\"", key);
		return FALSE;
	}
	generate_matrix(self, m, MAX(player_level, 1), random, destination);
	return TRUE;
}

/* =========================================================================
 * Enemies
 * ========================================================================= */

gint
lf_loot_generator_get_equipment_variant(
	LfLootGenerator *self,
	gint             mobile_id,
	LfEntityKind     kind,
	LfRandom        *random
){
	gpointer stored;

	g_return_val_if_fail(LF_IS_LOOT_GENERATOR(self), -1);
	g_return_val_if_fail(LF_IS_RANDOM(random), -1);

	if (kind == LF_ENTITY_KIND_MONSTER) {
		stored = g_hash_table_lookup(self->monster_variants, GINT_TO_POINTER(mobile_id));
		return stored != NULL ? GPOINTER_TO_INT(stored) - 1 : -1;
	}
	if (kind == LF_ENTITY_KIND_CLASS && self->class_variants > 0)
		return lf_random_range(random, 0, self->class_variants);
	return -1;
}

/* adds @item to @items, equips it when there is a table, drops our ref */
static void
wear(
	LfItemCollection *items,
	LfEquipTable     *equipment,
	LfItem           *item
){
	if (item == NULL)
		return;
	lf_item_collection_add(items, item);
	if (equipment != NULL)
		lf_equip_table_equip(equipment, item, NULL);
	g_object_unref(item);
}

/* a weapon of template @template_index in a level-appropriate material */
static LfItem *
equipment_weapon(
	LfLootGenerator *self,
	gint             template_index,
	gint             level,
	LfRandom        *random
){
	g_autoptr(GError) error = NULL;
	LfItem *item;
	gint material;

	material = lf_formulas_random_weapon_material(level, random);
	if (material < 0 || material >= LF_ITEM_MATERIAL_COUNT)
		material = 0;
	item = lf_item_builder_create_weapon(self->templates, template_index, material,
	                                     self->gender, random, &error);
	if (item == NULL)
		g_warning("loot: enemy weapon %d: %s", template_index, error->message);
	return item;
}

/* an armor piece of template @template_index in a level-appropriate material */
static LfItem *
equipment_armor(
	LfLootGenerator *self,
	gint             template_index,
	gint             level,
	LfRandom        *random
){
	g_autoptr(GError) error = NULL;
	LfItem *item;
	gint material;

	material = lf_formulas_random_armor_material(level, random);
	if (material != LF_ITEM_ARMOR_LEATHER && material != LF_ITEM_ARMOR_CHAIN &&
	    material != LF_ITEM_ARMOR_CHAIN2 &&
	    (material < LF_ITEM_ARMOR_PLATE_BASE ||
	     material >= LF_ITEM_ARMOR_PLATE_BASE + LF_ITEM_MATERIAL_COUNT))
		material = LF_ITEM_ARMOR_LEATHER;
	item = lf_item_builder_create_armor(self->templates, template_index, material,
	                                    self->gender, random, &error);
	if (item == NULL)
		g_warning("loot: enemy armor %d: %s", template_index, error->message);
	return item;
}

/*
 * equip_variant:
 * The body of AssignEnemyStartingEquipment over a collection and an
 * optional equip table (a dead enemy's loot goes straight into its
 * corpse, unequipped).
 */
static void
equip_variant(
	LfLootGenerator  *self,
	gint              mobile_id,
	gboolean          is_class,
	gint              level,
	gint              variant,
	LfRandom         *random,
	LfItemCollection *items,
	LfEquipTable     *equipment
){
	gint chance;
	gint shield;
	guint i;

	if (variant < 0)
		return;
	/* the city watch never carries more than iron or steel */
	if (is_class && mobile_id == self->city_watch)
		level = 1;

	if (variant == 0) {
		wear(items, equipment, equipment_weapon(self,
			lf_random_range(random, self->one_handed[0], self->one_handed[1] + 1), level, random));
		chance = self->off_hand_chance;
		/* the shield is drawn whether or not it is given */
		shield = lf_random_range(random, self->shields[0], self->shields[1] + 1);
		if (lf_random_success_roll(random, chance))
			wear(items, equipment, equipment_armor(self, shield, level, random));
		else if (lf_random_success_roll(random, chance))
			wear(items, equipment, equipment_weapon(self,
				lf_random_range(random, self->off_hand[0], self->off_hand[1] + 1), level, random));
		chance = g_array_index(self->armor_chances, gint, 0);
	} else {
		wear(items, equipment, equipment_weapon(self,
			lf_random_range(random, self->two_handed[0], self->two_handed[1] + 1), level, random));
		chance = g_array_index(self->armor_chances, gint,
		                       MIN((guint)variant, self->armor_chances->len - 1));
	}

	for (i = 0; i < self->armor_pieces->len; i++)
		if (lf_random_success_roll(random, chance))
			wear(items, equipment, equipment_armor(self,
				g_array_index(self->armor_pieces, gint, i), level, random));
}

void
lf_loot_generator_assign_enemy_equipment(
	LfLootGenerator *self,
	LfEntity        *entity,
	gint             mobile_id,
	gint             player_level,
	gint             variant,
	LfRandom        *random
){
	g_return_if_fail(LF_IS_LOOT_GENERATOR(self));
	g_return_if_fail(LF_IS_ENTITY(entity));
	g_return_if_fail(LF_IS_RANDOM(random));

	equip_variant(self, mobile_id, lf_entity_get_kind(entity) == LF_ENTITY_KIND_CLASS,
	              MAX(player_level, 1), variant, random,
	              lf_entity_get_items(entity), lf_entity_get_equipment(entity));

	/* U5.5: DFU's chance of a poisoned weapon closes the equipment */
	if (variant >= 0)
		lf_enchant_poison_enemy_weapon(entity, mobile_id, player_level, random);
}

/*
 * lf_loot_generator_generate_for_definition:
 * DFU SetEnemyCareer's order: loot table, equipment, map, then potion
 * and recipe for enemies with a loot table.
 */
void
lf_loot_generator_generate_for_definition(
	LfLootGenerator     *self,
	const LfMobileEnemy *definition,
	LfEntityKind         kind,
	gint                 player_level,
	LfRandom            *random,
	gboolean             equipment,
	LfItemCollection    *destination
){
	const gchar *key;
	gint level;
	gint variant;

	g_return_if_fail(LF_IS_LOOT_GENERATOR(self));
	g_return_if_fail(LF_IS_RANDOM(random));
	g_return_if_fail(LF_IS_ITEM_COLLECTION(destination));

	if (definition == NULL)
		return;
	level = MAX(player_level, 1);
	key = definition->loot_table_key;

	if (key != NULL && key[0] != '\0') {
		g_autoptr(GError) error = NULL;

		if (!lf_loot_generator_generate(self, key, level, random, destination, &error))
			g_warning("loot: enemy %d: %s", definition->id, error->message);
	}
	if (equipment) {
		/* an enemy pack's EquipmentTable: the rules of the class it names */
		variant = lf_loot_generator_get_equipment_variant(self,
			lf_mobile_enemy_get_equipment_id(definition), kind, random);
		equip_variant(self, lf_mobile_enemy_get_equipment_id(definition), kind == LF_ENTITY_KIND_CLASS,
		              level, variant, random, destination, NULL);
	}
	maybe_map(self, definition->map_chance, random, destination);
	if (key != NULL && key[0] != '\0')
		maybe_potions(self, self->enemy_potion, self->enemy_recipe, random, destination);
}

/*
 * lf_loot_generator_generate_for_enemy:
 * An enemy that carries nothing (no equipment was handed out at spawn)
 * gets its humanoid equipment rolled into the loot instead.
 */
void
lf_loot_generator_generate_for_enemy(
	LfLootGenerator  *self,
	LfEnemy          *enemy,
	gint              player_level,
	LfRandom         *random,
	LfItemCollection *destination
){
	gboolean equipment;

	g_return_if_fail(LF_IS_LOOT_GENERATOR(self));
	g_return_if_fail(LF_IS_ENEMY(enemy));
	g_return_if_fail(LF_IS_RANDOM(random));
	g_return_if_fail(LF_IS_ITEM_COLLECTION(destination));

	equipment = lf_item_collection_get_count(lf_entity_get_items(LF_ENTITY(enemy))) == 0;
	lf_loot_generator_generate_for_definition(self, lf_enemy_get_definition(enemy),
	                                          lf_entity_get_kind(LF_ENTITY(enemy)),
	                                          player_level, random, equipment, destination);
}

/* =========================================================================
 * Treasure piles
 * ========================================================================= */

/* DFU LootTables.GenerateLoot: the dungeon's key, then J .. O extras */
void
lf_loot_generator_generate_treasure(
	LfLootGenerator  *self,
	gint              dungeon_type,
	gint              player_level,
	LfRandom         *random,
	LfItemCollection *destination
){
	const gchar *key;
	const Extras *extras;

	g_return_if_fail(LF_IS_LOOT_GENERATOR(self));
	g_return_if_fail(LF_IS_RANDOM(random));
	g_return_if_fail(LF_IS_ITEM_COLLECTION(destination));

	key = lf_loot_generator_get_dungeon_key(self, dungeon_type);
	if (key == NULL) {
		g_debug("loot: dungeon type %d has no treasure table", dungeon_type);
		return;
	}
	generate_matrix(self, (const Matrix *)g_hash_table_lookup(self->matrices, key),
	                MAX(player_level, 1), random, destination);
	extras = (const Extras *)g_hash_table_lookup(self->extras, key);
	if (extras != NULL) {
		maybe_map(self, extras->map, random, destination);
		maybe_potions(self, extras->potion, extras->recipe, random, destination);
	}
}

void
lf_loot_generator_pick_treasure_icon(
	LfLootGenerator *self,
	LfRandom        *random,
	gint            *out_archive,
	gint            *out_record
){
	gint record;

	g_return_if_fail(LF_IS_LOOT_GENERATOR(self));
	g_return_if_fail(LF_IS_RANDOM(random));

	record = g_array_index(self->treasure_icons, gint,
	                       lf_random_range(random, 0, (gint)self->treasure_icons->len));
	if (out_archive != NULL)
		*out_archive = self->treasure_archive;
	if (out_record != NULL)
		*out_record = record;
}

void
lf_loot_generator_set_book_catalog(
	LfLootGenerator *self,
	LfBookCatalog   *catalog
){
	g_return_if_fail(LF_IS_LOOT_GENERATOR(self));
	g_return_if_fail(catalog == NULL || LF_IS_BOOK_CATALOG(catalog));

	g_set_object(&self->books, catalog);
}
