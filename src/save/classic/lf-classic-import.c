/*
 * lf-classic-import.c - turn a classic Daggerfall save into librefall state
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Follows Daggerfall Unity's StartGameBehaviour.StartFromClassicSave,
 * CharacterRecord.ToCharacterDocument, PlayerEntity.AssignItemsAndSpells
 * and DaggerfallUnityItem.FromItemRecord (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop, https://github.com/Interkarma/daggerfall-unity).
 *
 * Two phases: lf_classic_import_new() reads and converts everything
 * (no session needed, so it is testable and reusable by tools);
 * lf_classic_import_apply() puts the result into a running session.
 */

#include "librefall.h"
#include "save/lf-save-migrations-private.h"
#include "save/classic/lf-classic-import.h"
#include "formats/lf-map-coords.h"

#include <math.h>
#include <string.h>

/* a new player's health when the record has none (lf-player.c) */
#define IMPORT_BASE_HEALTH (25)

/* DFU Weapons.Arrow: arrows keep their stack in type_dependent */
#define WEAPON_INDEX_ARROW (18)

/* object data key of the raw state on a session */
#define SESSION_STATE_KEY "lf-classic-import-state"

struct _LfClassicImport {
	GObject              parent_instance;

	LfClassicSave       *save;
	LfClassicCharacter  *character;
	gint                 transformed_race;
	GPtrArray           *items;          /* LfClassicItem* */
	gint32               position[3];
	gint16               pitch;
	gint16               yaw;
	LfClassicEnvironment environment;
	guint16              map_id;
	guint32              game_time;
	GPtrArray           *quests;         /* LfClassicRecord* (referenced) */
};

G_DEFINE_FINAL_TYPE(LfClassicImport, lf_classic_import, G_TYPE_OBJECT)

static void
lf_classic_import_finalize(GObject *object)
{
	LfClassicImport *self;

	self = LF_CLASSIC_IMPORT(object);
	g_clear_object(&self->save);
	lf_classic_character_free(self->character);
	g_ptr_array_unref(self->items);
	g_ptr_array_unref(self->quests);

	G_OBJECT_CLASS(lf_classic_import_parent_class)->finalize(object);
}

static void
lf_classic_import_class_init(LfClassicImportClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_classic_import_finalize;
}

static void
lf_classic_import_init(LfClassicImport *self)
{
	self->items = g_ptr_array_new_with_free_func((GDestroyNotify)lf_classic_item_free);
	self->quests = g_ptr_array_new_with_free_func((GDestroyNotify)lf_classic_record_unref);
}

/* =========================================================================
 * Reading
 * ========================================================================= */

/* the quest records the quest machine (M7) will want, raw */
static void
collect_quests(
	LfClassicImport   *self,
	LfClassicSaveTree *tree
){
	static const LfClassicRecordType types[] = {
		LF_CLASSIC_RECORD_QBN_DATA, LF_CLASSIC_RECORD_QUEST_HOLDER, LF_CLASSIC_RECORD_QUEST_NPC
	};
	guint t;
	guint i;

	for (t = 0; t < G_N_ELEMENTS(types); t++) {
		g_autoptr(GPtrArray) found = NULL;

		found = lf_classic_save_tree_find_records(tree, types[t], NULL);
		for (i = 0; i < found->len; i++)
			g_ptr_array_add(self->quests,
			                lf_classic_record_ref(g_ptr_array_index(found, i)));
	}
}

LfClassicImport *
lf_classic_import_new(
	LfClassicSave  *save,
	GError        **error
){
	g_autoptr(LfClassicImport) self = NULL;
	g_autoptr(GPtrArray) items = NULL;
	LfClassicSaveTree *tree;
	LfClassicRecord *record;
	guint i;

	g_return_val_if_fail(LF_IS_CLASSIC_SAVE(save), NULL);

	self = (LfClassicImport *)g_object_new(LF_TYPE_CLASSIC_IMPORT, NULL);
	self->save = (LfClassicSave *)g_object_ref(save);
	tree = lf_classic_save_get_tree(save);

	/* --- the character --- */
	record = lf_classic_save_tree_find_record(tree, LF_CLASSIC_RECORD_CHARACTER, NULL);
	if (record == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: SAVETREE.DAT has no character record", lf_classic_save_get_dir(save));
		return NULL;
	}
	self->character = lf_classic_character_new_from_record(record, error);
	if (self->character == NULL)
		return NULL;
	self->transformed_race = lf_classic_character_strip_transformation(self->character);

	/* --- items, place, time, quests --- */
	items = lf_classic_save_tree_get_inventory(tree);
	for (i = 0; i < items->len; i++)
		g_ptr_array_add(self->items, lf_classic_item_copy(g_ptr_array_index(items, i)));
	record = lf_classic_save_tree_find_record(tree, LF_CLASSIC_RECORD_CHARACTER_POSITION, NULL);
	if (record != NULL && !lf_classic_record_is_failed(record)) {
		lf_classic_record_get_position(record, &self->position[0], &self->position[1],
		                               &self->position[2]);
		lf_classic_record_get_orientation(record, &self->pitch, &self->yaw, NULL);
	} else {
		lf_classic_save_tree_get_header_position(tree, &self->position[0], &self->position[1],
		                                         &self->position[2]);
	}
	self->environment = lf_classic_save_tree_get_environment(tree);
	self->map_id = lf_classic_save_tree_get_map_id(tree);
	self->game_time = lf_classic_save_vars_get_game_time(lf_classic_save_get_vars(save));
	collect_quests(self, tree);
	return (LfClassicImport *)g_steal_pointer(&self);
}

LfClassicSave *
lf_classic_import_get_save(LfClassicImport *self)
{
	g_return_val_if_fail(LF_IS_CLASSIC_IMPORT(self), NULL);

	return self->save;
}

const LfClassicCharacter *
lf_classic_import_get_character(LfClassicImport *self)
{
	g_return_val_if_fail(LF_IS_CLASSIC_IMPORT(self), NULL);

	return self->character;
}

gint
lf_classic_import_get_transformed_race(LfClassicImport *self)
{
	g_return_val_if_fail(LF_IS_CLASSIC_IMPORT(self), 0);

	return self->transformed_race;
}

guint
lf_classic_import_get_item_count(LfClassicImport *self)
{
	g_return_val_if_fail(LF_IS_CLASSIC_IMPORT(self), 0);

	return self->items->len;
}

const LfClassicItem *
lf_classic_import_get_item(
	LfClassicImport *self,
	guint            index
){
	g_return_val_if_fail(LF_IS_CLASSIC_IMPORT(self), NULL);

	if (index >= self->items->len)
		return NULL;
	return (const LfClassicItem *)g_ptr_array_index(self->items, index);
}

gboolean
lf_classic_import_is_equipped(
	LfClassicImport     *self,
	const LfClassicItem *item
){
	guint i;

	g_return_val_if_fail(LF_IS_CLASSIC_IMPORT(self), FALSE);
	g_return_val_if_fail(item != NULL, FALSE);

	for (i = 0; i < LF_CLASSIC_EQUIPPED_COUNT; i++) {
		if (self->character->equipped[i] != 0 && self->character->equipped[i] == item->record_id)
			return TRUE;
	}
	return FALSE;
}

void
lf_classic_import_get_world_position(
	LfClassicImport *self,
	gint32          *world_x,
	gint32          *world_y,
	gint32          *world_z
){
	g_return_if_fail(LF_IS_CLASSIC_IMPORT(self));

	if (world_x != NULL)
		*world_x = self->position[0];
	if (world_y != NULL)
		*world_y = self->position[1];
	if (world_z != NULL)
		*world_z = self->position[2];
}

/* MapsFile.WorldCoordToMapPixel, clamped to the map */
void
lf_classic_import_get_map_pixel(
	LfClassicImport *self,
	gint            *map_x,
	gint            *map_y
){
	gint x;
	gint y;

	g_return_if_fail(LF_IS_CLASSIC_IMPORT(self));

	lf_map_coords_world_coord_to_map_pixel(self->position[0], self->position[2], &x, &y);
	if (map_x != NULL)
		*map_x = CLAMP(x, 0, 999);
	if (map_y != NULL)
		*map_y = CLAMP(y, 0, 499);
}

/*
 * lf_classic_import_get_look:
 * Classic yaw is a compass heading (2048 units a turn, 0 north,
 * clockwise); librefall's yaw is 180 - heading.  Classic pitch is 256
 * units per 45 degrees, positive down.
 */
void
lf_classic_import_get_look(
	LfClassicImport *self,
	gfloat          *yaw,
	gfloat          *pitch
){
	gfloat heading;

	g_return_if_fail(LF_IS_CLASSIC_IMPORT(self));

	heading = (gfloat)self->yaw * 360.0f / 2048.0f;
	if (yaw != NULL) {
		*yaw = fmodf(180.0f - heading, 360.0f);
		if (*yaw < 0.0f)
			*yaw += 360.0f;
	}
	if (pitch != NULL)
		*pitch = CLAMP(-(gfloat)self->pitch * 45.0f / 256.0f, -89.0f, 89.0f);
}

LfClassicEnvironment
lf_classic_import_get_environment(LfClassicImport *self)
{
	g_return_val_if_fail(LF_IS_CLASSIC_IMPORT(self), LF_CLASSIC_ENVIRONMENT_UNKNOWN);

	return self->environment;
}

guint32
lf_classic_import_get_game_time(LfClassicImport *self)
{
	g_return_val_if_fail(LF_IS_CLASSIC_IMPORT(self), 0);

	return self->game_time;
}

guint
lf_classic_import_get_quest_record_count(LfClassicImport *self)
{
	g_return_val_if_fail(LF_IS_CLASSIC_IMPORT(self), 0);

	return self->quests->len;
}

/* =========================================================================
 * The variant
 * ========================================================================= */

/* ai of @count ints */
static GVariant *
int_array(
	const gint *values,
	guint       count
){
	GVariantBuilder builder;
	guint i;

	g_variant_builder_init(&builder, G_VARIANT_TYPE("ai"));
	for (i = 0; i < count; i++)
		g_variant_builder_add(&builder, "i", values[i]);
	return g_variant_builder_end(&builder);
}

static GVariant *
character_variant(LfClassicImport *self)
{
	GVariantDict dict;
	const LfClassicCharacter *c;

	c = self->character;
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "name", "s", c->name);
	g_variant_dict_insert(&dict, "race", "i", c->race);
	g_variant_dict_insert(&dict, "transformed-race", "i", self->transformed_race);
	g_variant_dict_insert(&dict, "female", "b", c->female);
	g_variant_dict_insert(&dict, "level", "i", c->level);
	g_variant_dict_insert(&dict, "health", "i", c->current_health);
	g_variant_dict_insert(&dict, "max-health", "i", c->base_health);
	g_variant_dict_insert(&dict, "fatigue", "i", c->current_fatigue);
	g_variant_dict_insert(&dict, "magicka", "i", c->current_spell_points);
	g_variant_dict_insert(&dict, "max-magicka", "i", c->max_spell_points);
	g_variant_dict_insert(&dict, "gold", "u", c->gold);
	g_variant_dict_insert(&dict, "class", "s",
	                      c->career != NULL && c->career->name != NULL ? c->career->name : "");
	g_variant_dict_insert(&dict, "reflexes", "i", c->reflexes);
	g_variant_dict_insert(&dict, "face", "i", c->face_index);
	g_variant_dict_insert_value(&dict, "attributes", int_array(c->current_stats, 8));
	g_variant_dict_insert_value(&dict, "skills", int_array(c->skills, 35));
	g_variant_dict_insert_value(&dict, "skill-uses", int_array(c->skill_uses, 35));
	g_variant_dict_insert_value(&dict, "reputation", int_array(c->reputation, 5));
	return g_variant_dict_end(&dict);
}

static GVariant *
items_variant(LfClassicImport *self)
{
	GVariantBuilder builder;
	guint i;

	g_variant_builder_init(&builder, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < self->items->len; i++) {
		const LfClassicItem *item;
		GVariantDict dict;
		GVariantBuilder magic;
		guint m;

		item = (const LfClassicItem *)g_ptr_array_index(self->items, i);
		g_variant_dict_init(&dict, NULL);
		g_variant_dict_insert(&dict, "record-id", "u", item->record_id);
		g_variant_dict_insert(&dict, "name", "s", item->name);
		g_variant_dict_insert(&dict, "group", "i", item->group);
		g_variant_dict_insert(&dict, "group-index", "i", item->group_index);
		g_variant_dict_insert(&dict, "material", "i", item->material);
		g_variant_dict_insert(&dict, "condition", "i", item->condition);
		g_variant_dict_insert(&dict, "max-condition", "i", item->max_condition);
		g_variant_dict_insert(&dict, "stack", "i",
		                      item->group == LF_ITEM_GROUP_WEAPONS &&
		                      item->group_index == WEAPON_INDEX_ARROW
		                      ? (gint)MAX(item->type_dependent, 1u) : 1);
		g_variant_dict_insert(&dict, "weight", "d", (gdouble)item->weight * 0.25);
		g_variant_dict_insert(&dict, "value", "u", item->value);
		g_variant_dict_insert(&dict, "dye", "i", item->color);
		g_variant_dict_insert(&dict, "wagon", "b", item->wagon);
		g_variant_dict_insert(&dict, "equipped", "b", lf_classic_import_is_equipped(self, item));
		g_variant_builder_init(&magic, G_VARIANT_TYPE("a(ii)"));
		for (m = 0; m < 10; m++) {
			if (item->magic_types[m] >= 0)
				g_variant_builder_add(&magic, "(ii)", item->magic_types[m], item->magic_params[m]);
		}
		g_variant_dict_insert_value(&dict, "enchantments", g_variant_builder_end(&magic));
		g_variant_builder_add_value(&builder, g_variant_dict_end(&dict));
	}
	return g_variant_builder_end(&builder);
}

static GVariant *
position_variant(LfClassicImport *self)
{
	GVariantDict dict;
	gint map_x;
	gint map_y;
	gfloat yaw;
	gfloat pitch;

	lf_classic_import_get_map_pixel(self, &map_x, &map_y);
	lf_classic_import_get_look(self, &yaw, &pitch);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "world-x", "i", self->position[0]);
	g_variant_dict_insert(&dict, "world-y", "i", self->position[1]);
	g_variant_dict_insert(&dict, "world-z", "i", self->position[2]);
	g_variant_dict_insert(&dict, "map-x", "i", map_x);
	g_variant_dict_insert(&dict, "map-y", "i", map_y);
	g_variant_dict_insert(&dict, "yaw", "d", (gdouble)yaw);
	g_variant_dict_insert(&dict, "pitch", "d", (gdouble)pitch);
	g_variant_dict_insert(&dict, "environment", "s",
	                      lf_enum_to_nick(LF_TYPE_CLASSIC_ENVIRONMENT, (gint)self->environment));
	g_variant_dict_insert(&dict, "map-id", "i", (gint)self->map_id);
	return g_variant_dict_end(&dict);
}

GVariant *
lf_classic_import_to_variant(LfClassicImport *self)
{
	LfClassicSaveVars *vars;
	GVariantDict dict;
	GVariantBuilder quests;
	GVariantBuilder factions;
	g_autoptr(GBytes) globals = NULL;
	gint biography[5];
	gint legal[LF_CLASSIC_REGION_COUNT];
	guint i;

	g_return_val_if_fail(LF_IS_CLASSIC_IMPORT(self), NULL);

	vars = lf_classic_save_get_vars(self->save);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "format", "u", (guint32)LF_CLASSIC_IMPORT_FORMAT_VERSION);
	g_variant_dict_insert(&dict, "save-name", "s", lf_classic_save_get_name(self->save));
	g_variant_dict_insert(&dict, "slot", "i", lf_classic_save_get_slot(self->save));
	g_variant_dict_insert_value(&dict, "character", character_variant(self));
	g_variant_dict_insert_value(&dict, "items", items_variant(self));
	g_variant_dict_insert_value(&dict, "position", position_variant(self));
	g_variant_dict_insert(&dict, "time", "u", self->game_time);

	/* --- raw classic state for later systems --- */
	globals = lf_classic_save_vars_get_global_vars(vars);
	g_variant_dict_insert_value(&dict, "globals",
		g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, g_bytes_get_data(globals, NULL),
		                          g_bytes_get_size(globals), 1));
	g_variant_builder_init(&quests, G_VARIANT_TYPE("a(uuay)"));
	for (i = 0; i < self->quests->len; i++) {
		LfClassicRecord *record;
		g_autoptr(GBytes) stream = NULL;

		record = (LfClassicRecord *)g_ptr_array_index(self->quests, i);
		stream = lf_classic_record_get_stream(record);
		g_variant_builder_add(&quests, "(uu@ay)", lf_classic_record_get_id(record),
		                      (guint32)lf_classic_record_get_type_id(record),
		                      g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE,
		                                                g_bytes_get_data(stream, NULL),
		                                                g_bytes_get_size(stream), 1));
	}
	g_variant_dict_insert_value(&dict, "quests", g_variant_builder_end(&quests));
	lf_classic_save_vars_get_biography_modifiers(vars, &biography[0], &biography[1],
	                                             &biography[2], &biography[3], &biography[4]);
	g_variant_dict_insert_value(&dict, "biography", int_array(biography, 5));
	for (i = 0; i < LF_CLASSIC_REGION_COUNT; i++)
		legal[i] = lf_classic_save_vars_get_region_legal_reputation(vars, i);
	g_variant_dict_insert_value(&dict, "region-legal-reputation",
	                            int_array(legal, LF_CLASSIC_REGION_COUNT));
	g_variant_builder_init(&factions, G_VARIANT_TYPE("a(ii)"));
	for (i = 0; i < lf_classic_save_vars_get_faction_count(vars); i++) {
		gint id;
		gint reputation;

		if (lf_classic_save_vars_get_faction(vars, i, &id, &reputation, NULL, NULL))
			g_variant_builder_add(&factions, "(ii)", id, reputation);
	}
	g_variant_dict_insert_value(&dict, "factions", g_variant_builder_end(&factions));
	g_variant_dict_insert(&dict, "god-mode", "b", lf_classic_save_vars_get_god_mode(vars));
	g_variant_dict_insert(&dict, "weapon-drawn", "b", lf_classic_save_vars_is_weapon_drawn(vars));
	g_variant_dict_insert(&dict, "last-skill-check", "u",
	                      lf_classic_save_vars_get_last_skill_check_time(vars));
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

/* =========================================================================
 * The player
 * ========================================================================= */

/*
 * import_item:
 * DaggerfallUnityItem.FromItemRecord on top of librefall's own item: the
 * template's item (weapons and armour with their material) is saved to
 * its state, the classic fields replace the template's, and the state
 * is restored.  NULL with @error when the template is unknown.
 */
static LfItem *
import_item(
	LfItemTemplateTable  *templates,
	const LfClassicItem  *classic,
	GError              **error
){
	g_autoptr(LfItem) base = NULL;
	g_autoptr(GVariant) state = NULL;
	GVariantDict dict;
	GVariantBuilder magic;
	gint max_condition;
	gint condition;
	gint stack;
	guint m;

	if (classic->group == LF_ITEM_GROUP_WEAPONS)
		base = lf_item_new_weapon(templates, classic->group_index, classic->material, NULL);
	else if (classic->group == LF_ITEM_GROUP_ARMOR)
		base = lf_item_new_armor(templates, classic->group_index, classic->material, NULL);
	if (base == NULL)
		base = lf_item_new(templates, (LfItemGroup)classic->group, classic->group_index, error);
	if (base == NULL)
		return NULL;

	/* --- the classic fields over the template's --- */
	state = lf_item_save_state(base);
	g_variant_dict_init(&dict, state);
	max_condition = MAX(classic->max_condition, 0);
	condition = CLAMP(classic->condition, 0, max_condition);
	stack = classic->group == LF_ITEM_GROUP_WEAPONS && classic->group_index == WEAPON_INDEX_ARROW
	        ? (gint)MAX(classic->type_dependent, 1u) : 1;
	g_variant_dict_insert(&dict, "material", "i", classic->material);
	g_variant_dict_insert(&dict, "condition", "i", condition);
	g_variant_dict_insert(&dict, "max-condition", "i", max_condition);
	g_variant_dict_insert(&dict, "stack", "i", stack);
	g_variant_dict_insert(&dict, "dye", "i", classic->color);
	g_variant_dict_insert(&dict, "value", "i", (gint)MIN(classic->value, (guint32)G_MAXINT));
	g_variant_dict_insert(&dict, "weight", "d", (gdouble)classic->weight * 0.25);
	g_variant_dict_insert(&dict, "message", "i", (gint)classic->message);
	if (classic->image1 != 0 && classic->image1 != 0xffff) {
		g_variant_dict_insert(&dict, "archive", "i", (gint)(classic->image1 >> 7));
		g_variant_dict_insert(&dict, "record", "i", (gint)(classic->image1 & 0x7f));
	}
	g_variant_builder_init(&magic, G_VARIANT_TYPE("a(ii)"));
	for (m = 0; m < 10; m++) {
		if (classic->magic_types[m] >= 0)
			g_variant_builder_add(&magic, "(ii)", classic->magic_types[m], classic->magic_params[m]);
	}
	g_variant_dict_insert_value(&dict, "enchantments", g_variant_builder_end(&magic));
	g_clear_pointer(&state, g_variant_unref);
	state = g_variant_ref_sink(g_variant_dict_end(&dict));
	return lf_item_new_from_state(templates, state, error);
}

LfPlayer *
lf_classic_import_create_player(
	LfClassicImport      *self,
	LfItemTemplateTable  *templates,
	guint                *out_skipped,
	GError              **error
){
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfCareer) career = NULL;
	const LfClassicCharacter *c;
	LfClassicSaveVars *vars;
	LfEntity *entity;
	gint biography[5];
	gint max_health;
	guint skipped;
	guint i;

	g_return_val_if_fail(LF_IS_CLASSIC_IMPORT(self), NULL);
	g_return_val_if_fail(templates == NULL || LF_IS_ITEM_TEMPLATE_TABLE(templates), NULL);

	c = self->character;
	vars = lf_classic_save_get_vars(self->save);

	/* --- AssignCharacter: the career with the record's attributes --- */
	career = c->career != NULL ? lf_career_copy(c->career) : lf_career_new();
	for (i = 0; i < 8; i++)
		career->attributes[i] = MAX(c->current_stats[i], 0);
	player = (LfPlayer *)g_object_new(LF_TYPE_PLAYER, "kind", LF_ENTITY_KIND_PLAYER, "gender",
	                                  c->female ? LF_MOBILE_GENDER_FEMALE : LF_MOBILE_GENDER_MALE,
	                                  NULL);
	entity = LF_ENTITY(player);
	lf_entity_set_name(entity, c->name[0] != '\0' ? c->name : "Nameless");
	lf_entity_set_career(entity, career);
	lf_entity_set_load_id(entity, LF_ENTITY_PLAYER_LOAD_ID);
	lf_entity_set_team(entity, LF_MOBILE_TEAM_PLAYER_ALLY);
	lf_entity_set_level(entity, MAX(c->level, 1));
	max_health = c->base_health > 0 ? c->base_health
	             : c->max_health > 0 ? c->max_health : IMPORT_BASE_HEALTH;
	lf_entity_set_max_health(entity, max_health);
	lf_entity_apply_career(entity);

	/* --- attributes, skills, vitals, gold --- */
	for (i = 0; i < 8; i++)
		lf_entity_set_permanent_attribute(entity, (LfAttribute)i, MAX(c->current_stats[i], 0));
	for (i = 0; i < 35; i++) {
		lf_entity_set_skill(entity, (LfSkill)i, MAX(c->skills[i], 0));
		if (c->skill_uses[i] > 0)
			lf_player_tally_skill(player, (LfSkill)i, c->skill_uses[i]);
	}
	for (i = 0; i < 7; i++)
		lf_entity_set_armor_value(entity, (LfBodyPart)i, c->armor_values[i]);
	/* an imported character is alive: at least one hit point */
	lf_entity_set_health(entity, CLAMP(c->current_health, 1, max_health));
	lf_entity_set_fatigue(entity, MAX(c->current_fatigue, 0));
	lf_entity_set_magicka(entity, MAX(c->current_spell_points, 0));
	lf_entity_set_gold(entity, (gint)MIN(c->gold, (guint)G_MAXINT));

	/* --- race, face, reflexes, reputation, biography --- */
	lf_player_set_race(player, c->race >= LF_RACE_BRETON && c->race <= LF_RACE_ARGONIAN
	                           ? (LfRace)c->race : LF_RACE_NONE);
	lf_player_set_face_index(player, c->face_index);
	lf_player_set_reflexes(player, (LfReflexes)CLAMP(c->reflexes, LF_REFLEXES_VERY_HIGH,
	                                                 LF_REFLEXES_VERY_LOW));
	for (i = 0; i < 5; i++)
		lf_player_set_reputation(player, (LfSocialGroup)i, c->reputation[i]);
	lf_classic_save_vars_get_biography_modifiers(vars, &biography[0], &biography[1],
	                                             &biography[2], &biography[3], &biography[4]);
	lf_player_set_biography_modifier(player, LF_BIOGRAPHY_MODIFIER_RESIST_DISEASE, biography[0]);
	lf_player_set_biography_modifier(player, LF_BIOGRAPHY_MODIFIER_RESIST_MAGIC, biography[1]);
	lf_player_set_biography_modifier(player, LF_BIOGRAPHY_MODIFIER_AVOID_HIT, biography[2]);
	lf_player_set_biography_modifier(player, LF_BIOGRAPHY_MODIFIER_RESIST_POISON, biography[3]);
	lf_player_set_biography_modifier(player, LF_BIOGRAPHY_MODIFIER_FATIGUE, biography[4]);
	lf_player_set_biography_modifier(player, LF_BIOGRAPHY_MODIFIER_REACTION,
	                                 c->biography_reaction_mod);
	lf_player_set_starting_level_up_skill_sum(player, c->starting_level_up_skill_sum);

	/* --- inventory and equipment (the wagon stays in the raw state) --- */
	skipped = 0;
	for (i = 0; templates != NULL && i < self->items->len; i++) {
		const LfClassicItem *classic;
		g_autoptr(LfItem) item = NULL;
		g_autoptr(GError) item_error = NULL;

		classic = (const LfClassicItem *)g_ptr_array_index(self->items, i);
		if (classic->wagon)
			continue;
		item = import_item(templates, classic, &item_error);
		if (item == NULL) {
			g_debug("classic import: item %s (group %d index %d) skipped: %s", classic->name,
			        classic->group, classic->group_index, item_error->message);
			skipped++;
			continue;
		}
		lf_item_collection_add(lf_entity_get_items(entity), item);
		if (lf_classic_import_is_equipped(self, classic))
			lf_equip_table_equip(lf_entity_get_equipment(entity), item, NULL);
	}
	if (out_skipped != NULL)
		*out_skipped = skipped;
	(void)error;
	return (LfPlayer *)g_steal_pointer(&player);
}

/* =========================================================================
 * Applying to a session
 * ========================================================================= */

/* the save section: the session's raw state */
static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	GVariant *state;

	(void)error;
	state = (GVariant *)g_object_get_data(G_OBJECT(user_data), SESSION_STATE_KEY);
	if (state == NULL)
		return g_variant_new("a{sv}", NULL);
	return g_variant_ref(state);
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "classic import state: expected a{sv}, got %s",
		            g_variant_get_type_string(state));
		return FALSE;
	}
	if (g_variant_n_children(state) == 0)
		g_object_set_data(G_OBJECT(user_data), SESSION_STATE_KEY, NULL);
	else
		g_object_set_data_full(G_OBJECT(user_data), SESSION_STATE_KEY, g_variant_ref(state),
		                       (GDestroyNotify)g_variant_unref);
	return TRUE;
}

GVariant *
lf_classic_import_get_session_state(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	return (GVariant *)g_object_get_data(G_OBJECT(session), SESSION_STATE_KEY);
}

/*
 * place_player:
 * The map pixel in the exterior, then the exact world position on the
 * ground when the exterior streams; a dungeon save enters the
 * location's dungeon at its entrance.
 */
static gboolean
place_player(
	LfClassicImport  *self,
	LfSession        *session,
	GError          **error
){
	LfWorld *world;
	LfOverworld *overworld;
	LfLocation *location;
	gint map_x;
	gint map_y;

	world = lf_session_get_world(session);
	if (world == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "the session has no world (start a game before importing)");
		return FALSE;
	}
	lf_classic_import_get_map_pixel(self, &map_x, &map_y);
	if (!lf_world_teleport_map_pixel(world, map_x, map_y, LF_ARRIVAL_ORIGIN, error))
		return FALSE;

	/* --- the exact spot outside --- */
	overworld = lf_world_get_overworld(world);
	if (overworld != NULL && lf_world_get_space(world) == LF_SPACE_EXTERIOR) {
		LfStreamingPlan *plan;
		gfloat feet[3];
		gfloat ground;

		plan = lf_overworld_get_streaming_plan(overworld);
		if (plan != NULL) {
			lf_streaming_plan_world_to_engine(plan, (gdouble)self->position[0],
			                                  (gdouble)self->position[2], feet);
			if (lf_overworld_get_ground_height(overworld, feet[0], feet[2], &ground))
				feet[1] = ground;
			lf_session_teleport_player(session, feet);
		}
	}

	/* --- inside --- */
	if (self->environment == LF_CLASSIC_ENVIRONMENT_DUNGEON) {
		g_autoptr(GError) local = NULL;

		location = lf_world_get_location(world);
		if (location == NULL || !lf_world_enter_dungeon(world, location, TRUE, &local))
			g_message("classic import: the save was in a dungeon at %d,%d, but %s; staying "
			          "outside", map_x, map_y,
			          local != NULL ? local->message : "there is no location there");
	} else if (self->environment == LF_CLASSIC_ENVIRONMENT_BUILDING) {
		g_debug("classic import: the save was inside a building; starting at its location");
	}
	return TRUE;
}

gboolean
lf_classic_import_apply(
	LfClassicImport  *self,
	LfSession        *session,
	GError          **error
){
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(GVariant) state = NULL;
	LfWorldTime *time;
	LfSaveGame *save_game;
	gfloat yaw;
	gfloat pitch;
	guint skipped;

	g_return_val_if_fail(LF_IS_CLASSIC_IMPORT(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);

	if (lf_session_get_world(session) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "the session has no world (start a game before importing)");
		return FALSE;
	}

	/* --- the player and the time --- */
	player = lf_classic_import_create_player(self, lf_session_get_item_templates(session),
	                                         &skipped, error);
	if (player == NULL)
		return FALSE;
	if (skipped > 0)
		g_message("classic import: %u item(s) have no template in this FALL.EXE and were left "
		          "out", skipped);
	lf_session_set_player(session, player);
	time = lf_session_get_world_time(session);
	if (time != NULL)
		lf_world_time_from_classic(time, self->game_time);

	/* --- M7 (special lane request 12): a vampire or lycanthrope keeps
	 * the curse, the vampire its clan (DFU CharacterRecord's
	 * classicTransformedRace and vampire clan) --- */
	if (self->transformed_race >= LF_CLASSIC_RACE_VAMPIRE &&
	    lf_entity_get_effects(LF_ENTITY(player)) != NULL) {
		LfCurse curse;
		LfVampireClan clan;

		curse = self->transformed_race == LF_CLASSIC_RACE_VAMPIRE ? LF_CURSE_VAMPIRE
		      : self->transformed_race == LF_CLASSIC_RACE_VAMPIRE + 1 ? LF_CURSE_WEREWOLF
		      : LF_CURSE_WEREBOAR;
		clan = LF_VAMPIRE_CLAN_NONE;
		if (curse == LF_CURSE_VAMPIRE)
			clan = self->character->vampire_clan >= (gint)LF_VAMPIRE_CLAN_VRASETH &&
			       self->character->vampire_clan <= (gint)LF_VAMPIRE_CLAN_SELENU
			       ? (LfVampireClan)self->character->vampire_clan : LF_VAMPIRE_CLAN_LYREZI;
		lf_curses_make_cursed(lf_entity_get_effects(LF_ENTITY(player)), curse, clan);
	}

	/* --- the place and the look --- */
	if (!place_player(self, session, error))
		return FALSE;
	lf_classic_import_get_look(self, &yaw, &pitch);
	lf_session_set_player_look(session, yaw, pitch);

	/* --- the raw state rides along in every later save --- */
	state = lf_classic_import_to_variant(self);
	g_object_set_data_full(G_OBJECT(session), SESSION_STATE_KEY, g_variant_ref(state),
	                       (GDestroyNotify)g_variant_unref);
	save_game = lf_session_get_save_game(session);
	if (save_game != NULL)
		lf_save_game_register_section(save_game, LF_CLASSIC_IMPORT_SAVE_SECTION,
		                              LF_SAVE_VERSION_CLASSIC_IMPORT, section_save,
		                              section_load, session, NULL);
	return TRUE;
}
