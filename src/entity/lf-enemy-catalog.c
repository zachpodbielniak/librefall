/*
 * lf-enemy-catalog.c - enemy definitions: statistics table + careers
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Builds Daggerfall Unity's MobileEnemy definitions from the
 * data/tables/enemies.yaml table (numbers transcribed from DFU's
 * EnemyBasics.cs) and the random encounter lists of
 * data/tables/encounters.yaml (DFU RandomEncounters.cs); the careers and
 * names come from the user's MONSTER.BSA (monsters) and CLASS*.CFG
 * (humanoids).  lf_enemy_catalog_pick_random_encounter() ports
 * RandomEncounters.ChooseRandomEnemy.
 *
 * Portions ported from Daggerfall Unity (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop); see docs/licenses.org
 * and docs/entity/enemies.org.
 */

#include "librefall.h"
#include "entity/lf-entity-private.h"

#include <string.h>

/* --- LfMobileEnemy (boxed) --- */

LfMobileEnemy *
lf_mobile_enemy_copy(const LfMobileEnemy *self)
{
	LfMobileEnemy *copy;

	g_return_val_if_fail(self != NULL, NULL);

	copy = (LfMobileEnemy *)g_memdup2(self, sizeof(LfMobileEnemy));
	copy->loot_table_key = g_strdup(self->loot_table_key);
	return copy;
}

void
lf_mobile_enemy_free(LfMobileEnemy *self)
{
	if (self == NULL)
		return;
	g_free(self->loot_table_key);
	g_free(self);
}

G_DEFINE_BOXED_TYPE(LfMobileEnemy, lf_mobile_enemy, lf_mobile_enemy_copy, lf_mobile_enemy_free)

gint
lf_mobile_enemy_get_equipment_id(const LfMobileEnemy *self)
{
	g_return_val_if_fail(self != NULL, -1);

	return self->equipment_id > 0 ? self->equipment_id : self->id;
}

/* --- LfEnemyCatalog --- */

/* longest random encounter list accepted (classic lists have 20) */
#define LF_ENEMY_CATALOG_MAX_ENCOUNTERS (64)

struct _LfEnemyCatalog {
	GObject        parent_instance;

	GHashTable    *enemies;     /* GINT_TO_POINTER(id) -> LfMobileEnemy (owned) */
	GArray        *ids;         /* gint, ascending */
	GPtrArray     *encounters;  /* GArray of gint per table (owned) */
	gint           underwater;  /* index of the water list, -1 none */
	GPtrArray     *classic;     /* GArray of gint per table: the lists as loaded (owned) */
	GPtrArray     *candidates;  /* per table: GPtrArray of GArray (a pack's tables of that
	                             * index), NULL without any (owned) */
	GArray        *selected;    /* gint per table: the candidate in use, -1 none */
	LfMonsterFile *monsters;    /* owned, nullable */
	GPtrArray     *classes;     /* LfCareer (nullable entries), owned ref, nullable */
	GHashTable    *careers;     /* id -> LfCareer (owned ref), resolved lazily */
	GHashTable    *missing;     /* ids whose career lookup failed once */
};

G_DEFINE_FINAL_TYPE(LfEnemyCatalog, lf_enemy_catalog, G_TYPE_OBJECT)

/* one table's candidate lists (NULL: none) */
static void
free_candidates(gpointer data)
{
	if (data != NULL)
		g_ptr_array_unref((GPtrArray *)data);
}

static void
lf_enemy_catalog_dispose(GObject *object)
{
	LfEnemyCatalog *self;

	self = LF_ENEMY_CATALOG(object);
	g_clear_object(&self->monsters);
	g_clear_pointer(&self->classes, g_ptr_array_unref);
	G_OBJECT_CLASS(lf_enemy_catalog_parent_class)->dispose(object);
}

static void
lf_enemy_catalog_finalize(GObject *object)
{
	LfEnemyCatalog *self;

	self = LF_ENEMY_CATALOG(object);
	g_hash_table_unref(self->enemies);
	g_array_unref(self->ids);
	g_ptr_array_unref(self->encounters);
	g_ptr_array_unref(self->classic);
	g_ptr_array_unref(self->candidates);
	g_array_unref(self->selected);
	g_hash_table_unref(self->careers);
	g_hash_table_unref(self->missing);
	G_OBJECT_CLASS(lf_enemy_catalog_parent_class)->finalize(object);
}

static void
lf_enemy_catalog_class_init(LfEnemyCatalogClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_enemy_catalog_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_enemy_catalog_finalize;
}

static void
lf_enemy_catalog_init(LfEnemyCatalog *self)
{
	self->enemies = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL,
	                                      (GDestroyNotify)lf_mobile_enemy_free);
	self->ids = g_array_new(FALSE, FALSE, sizeof(gint));
	self->encounters = g_ptr_array_new_with_free_func((GDestroyNotify)g_array_unref);
	self->underwater = -1;
	self->classic = g_ptr_array_new_with_free_func((GDestroyNotify)g_array_unref);
	self->candidates = g_ptr_array_new_with_free_func(free_candidates);
	self->selected = g_array_new(FALSE, FALSE, sizeof(gint));
	self->careers = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL,
	                                      (GDestroyNotify)lf_career_unref);
	self->missing = g_hash_table_new(g_direct_hash, g_direct_equal);
}

/* ------------------------------------------------------------------ */
/* Row parsing                                                          */

/*
 * row_int:
 * Integer @key of @row into @out; absent keys keep @fallback.  Present
 * but non-integer values or values outside [@min, @max] fail.
 */
static gboolean
row_int(
	GVariant     *row,
	guint         index,
	const gchar  *key,
	gint64        min,
	gint64        max,
	gint          fallback,
	gint         *out,
	GError      **error
){
	g_autoptr(GVariant) value = NULL;
	gint64 number;

	value = lf_entity_dict_lookup(row, key);
	if (value == NULL) {
		*out = fallback;
		return TRUE;
	}
	if (!lf_entity_variant_get_int(value, &number) || number < min || number > max) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "enemies table: row %u: \"%s\" must be an integer in %" G_GINT64_FORMAT
		            " .. %" G_GINT64_FORMAT, index, key, min, max);
		return FALSE;
	}
	*out = (gint)number;
	return TRUE;
}

/* whether @row has @key */
static gboolean
row_has(
	GVariant    *row,
	const gchar *key
){
	g_autoptr(GVariant) value = NULL;

	value = lf_entity_dict_lookup(row, key);
	return value != NULL;
}

/* boolean @key of @row; absent is FALSE */
static gboolean
row_bool(
	GVariant     *row,
	guint         index,
	const gchar  *key,
	gboolean     *out,
	GError      **error
){
	g_autoptr(GVariant) value = NULL;

	value = lf_entity_dict_lookup(row, key);
	if (value == NULL) {
		*out = FALSE;
		return TRUE;
	}
	if (!g_variant_is_of_type(value, G_VARIANT_TYPE_BOOLEAN)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "enemies table: row %u: \"%s\" must be a boolean", index, key);
		return FALSE;
	}
	*out = g_variant_get_boolean(value);
	return TRUE;
}

/* enum nick @key of @row (required when @required) */
static gboolean
row_nick(
	GVariant     *row,
	guint         index,
	const gchar  *key,
	GType         enum_type,
	gboolean      required,
	gint          fallback,
	gint         *out,
	GError      **error
){
	g_autoptr(GVariant) value = NULL;

	value = lf_entity_dict_lookup(row, key);
	if (value == NULL && !required) {
		*out = fallback;
		return TRUE;
	}
	if (value == NULL || !g_variant_is_of_type(value, G_VARIANT_TYPE_STRING) ||
	    !lf_enum_from_nick(enum_type, g_variant_get_string(value, NULL), out)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "enemies table: row %u: \"%s\" must be a %s nick", index, key,
		            g_type_name(enum_type));
		return FALSE;
	}
	return TRUE;
}

/*
 * row_frames:
 * A frame sequence @key: at most LF_MOBILE_ENEMY_MAX_FRAMES entries,
 * each a frame index 0 .. 63 or LF_MOBILE_ENEMY_HIT_FRAME.
 */
static gboolean
row_frames(
	GVariant     *row,
	guint         index,
	const gchar  *key,
	gboolean      required,
	gint         *out,
	guint        *out_count,
	GError      **error
){
	g_autoptr(GVariant) value = NULL;
	guint count;
	guint i;

	*out_count = 0;
	value = lf_entity_dict_lookup(row, key);
	if (value == NULL && !required)
		return TRUE;
	if (value == NULL ||
	    !lf_entity_variant_get_int_array(value, out, LF_MOBILE_ENEMY_MAX_FRAMES, &count) ||
	    (required && count == 0)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "enemies table: row %u: \"%s\" must be a sequence of at most %d frames",
		            index, key, LF_MOBILE_ENEMY_MAX_FRAMES);
		return FALSE;
	}
	for (i = 0; i < count; i++) {
		if (out[i] != LF_MOBILE_ENEMY_HIT_FRAME && (out[i] < 0 || out[i] > 63)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "enemies table: row %u: \"%s\" holds frame %d", index, key, out[i]);
			return FALSE;
		}
	}
	*out_count = count;
	return TRUE;
}

/* an [archive, record] pair; absent keeps 0, 0 unless required */
static gboolean
row_texture_pair(
	GVariant     *row,
	guint         index,
	const gchar  *key,
	gboolean      required,
	gint         *out_archive,
	gint         *out_record,
	GError      **error
){
	g_autoptr(GVariant) value = NULL;
	gint pair[2];
	guint count;

	*out_archive = 0;
	*out_record = 0;
	value = lf_entity_dict_lookup(row, key);
	if (value == NULL && !required)
		return TRUE;
	if (value == NULL || !lf_entity_variant_get_int_array(value, pair, 2, &count) || count != 2 ||
	    pair[0] < 0 || pair[0] > 511 || pair[1] < 0 || pair[1] > 255) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "enemies table: row %u: \"%s\" must be [archive, record]", index, key);
		return FALSE;
	}
	*out_archive = pair[0];
	*out_record = pair[1];
	return TRUE;
}

/*
 * glow_from_row:
 * DFU stores glow as a Unity colour times a scale; librefall keeps the
 * colour components as 0xRRGGBB and the scale (0..1) as alpha.
 */
static gboolean
glow_from_row(
	GVariant     *row,
	guint         index,
	guint32      *out,
	GError      **error
){
	g_autoptr(GVariant) color = NULL;
	g_autoptr(GVariant) scale = NULL;
	gint rgb[3];
	guint count;
	gdouble s;

	*out = 0;
	color = lf_entity_dict_lookup(row, "glow-color");
	if (color == NULL)
		return TRUE;
	scale = lf_entity_dict_lookup(row, "glow-scale");
	s = 1.0;
	if (!lf_entity_variant_get_int_array(color, rgb, 3, &count) || count != 3 ||
	    (scale != NULL && !lf_entity_variant_get_double(scale, &s)) || s < 0.0 || s > 1.0 ||
	    rgb[0] < 0 || rgb[0] > 255 || rgb[1] < 0 || rgb[1] > 255 || rgb[2] < 0 || rgb[2] > 255) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "enemies table: row %u: \"glow-color\" must be [r, g, b] (0..255) with "
		            "\"glow-scale\" 0..1", index);
		return FALSE;
	}
	*out = ((guint32)rgb[0] << 24) | ((guint32)rgb[1] << 16) | ((guint32)rgb[2] << 8) |
	       (guint32)(s * 255.0 + 0.5);
	return TRUE;
}

/*
 * parse_row:
 * One enemies.yaml row into @enemy.  Required keys fail when absent;
 * everything present is range checked.
 */
static gboolean
parse_row(
	GVariant       *row,
	guint           index,
	LfMobileEnemy  *enemy,
	GError        **error
){
	static const gchar * const damage_keys[6] = {
		"min-damage", "max-damage", "min-damage2", "max-damage2", "min-damage3", "max-damage3"
	};
	static const gchar * const attack_keys[5] = {
		"attack-frames", "attack-frames2", "attack-frames3", "attack-frames4", "attack-frames5"
	};
	static const gchar * const chance_keys[5] = {
		NULL, "chance-for-attack2", "chance-for-attack3", "chance-for-attack4", "chance-for-attack5"
	};
	g_autoptr(GVariant) loot = NULL;
	gint *damage[6];
	gint value;
	guint i;

	if (!g_variant_is_of_type(row, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "enemies table: row %u is not a mapping", index);
		return FALSE;
	}
	memset(enemy, 0, sizeof(*enemy));

	/* --- identity and classification --- */
	if (!row_has(row, "id")) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "enemies table: row %u has no \"id\"", index);
		return FALSE;
	}
	if (!row_int(row, index, "id", 0, 0xFFFE, 0, &enemy->id, error))
		return FALSE;
	if (!row_nick(row, index, "behaviour", LF_TYPE_MOBILE_BEHAVIOUR, TRUE, 0, &value, error))
		return FALSE;
	enemy->behaviour = (LfMobileBehaviour)value;
	if (!row_nick(row, index, "affinity", LF_TYPE_MOBILE_AFFINITY, TRUE, 0, &value, error))
		return FALSE;
	enemy->affinity = (LfMobileAffinity)value;
	if (!row_nick(row, index, "gender", LF_TYPE_MOBILE_GENDER, FALSE,
	              LF_MOBILE_GENDER_UNSPECIFIED, &value, error))
		return FALSE;
	enemy->gender = (LfMobileGender)value;
	if (!row_nick(row, index, "team", LF_TYPE_MOBILE_TEAM, TRUE, 0, &value, error))
		return FALSE;
	enemy->team = (LfMobileTeam)value;

	/* --- textures --- */
	if (!row_has(row, "male-texture")) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "enemies table: row %u has no \"male-texture\"", index);
		return FALSE;
	}
	if (!row_int(row, index, "male-texture", 0, 511, 0, &enemy->male_texture, error) ||
	    !row_int(row, index, "female-texture", 0, 511, enemy->male_texture,
	             &enemy->female_texture, error) ||
	    !row_texture_pair(row, index, "corpse-texture", TRUE, &enemy->corpse_texture_archive,
	                      &enemy->corpse_texture_record, error) ||
	    !row_texture_pair(row, index, "female-corpse-texture", FALSE,
	                      &enemy->female_corpse_texture_archive,
	                      &enemy->female_corpse_texture_record, error))
		return FALSE;

	/* --- flags --- */
	if (!row_bool(row, index, "passive", &enemy->passive, error) ||
	    !row_bool(row, index, "has-idle", &enemy->has_idle, error) ||
	    !row_bool(row, index, "has-ranged-attack1", &enemy->has_ranged_attack1, error) ||
	    !row_bool(row, index, "has-ranged-attack2", &enemy->has_ranged_attack2, error) ||
	    !row_bool(row, index, "can-open-doors", &enemy->can_open_doors, error) ||
	    !row_bool(row, index, "prefers-ranged", &enemy->prefers_ranged, error) ||
	    !row_bool(row, index, "parry-sounds", &enemy->parry_sounds, error) ||
	    !row_bool(row, index, "casts-magic", &enemy->casts_spells, error) ||
	    !row_bool(row, index, "sees-through-invisibility", &enemy->sees_through_invisibility, error) ||
	    !row_bool(row, index, "no-shadow", &enemy->no_shadow, error) ||
	    !row_bool(row, index, "has-spell-animation", &enemy->has_spell_animation, error) ||
	    !row_bool(row, index, "has-seducer-transform1", &enemy->has_seducer_transform1, error) ||
	    !row_bool(row, index, "has-seducer-transform2", &enemy->has_seducer_transform2, error))
		return FALSE;

	/* DFU EnemyMotor.hasBowAttack: a bow unless the ranged group is a spell */
	if (!row_bool(row, index, "has-ranged-combat", &enemy->has_ranged_combat, error))
		return FALSE;
	if (!row_has(row, "has-ranged-combat"))
		enemy->has_ranged_combat = enemy->has_ranged_attack1 &&
		                           (!enemy->casts_spells || enemy->has_ranged_attack2);

	/* --- numbers --- */
	damage[0] = &enemy->min_damage;
	damage[1] = &enemy->max_damage;
	damage[2] = &enemy->min_damage2;
	damage[3] = &enemy->max_damage2;
	damage[4] = &enemy->min_damage3;
	damage[5] = &enemy->max_damage3;
	for (i = 0; i < 6; i++) {
		if (!row_int(row, index, damage_keys[i], 0, 1000, 0, damage[i], error))
			return FALSE;
	}
	if (enemy->min_damage > enemy->max_damage || enemy->min_damage2 > enemy->max_damage2 ||
	    enemy->min_damage3 > enemy->max_damage3) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "enemies table: row %u: a minimum damage exceeds its maximum", index);
		return FALSE;
	}
	if (!row_int(row, index, "blood-index", 0, 255, 0, &enemy->blood_index, error) ||
	    !row_int(row, index, "move-sound", -1, 0xFFFF, -1, &enemy->move_sound, error) ||
	    !row_int(row, index, "bark-sound", -1, 0xFFFF, -1, &enemy->bark_sound, error) ||
	    !row_int(row, index, "attack-sound", -1, 0xFFFF, -1, &enemy->attack_sound, error) ||
	    !row_int(row, index, "sight-modifier", -10000, 10000, 0, &enemy->sight_modifier, error) ||
	    !row_int(row, index, "hearing-modifier", -10000, 10000, 0, &enemy->hearing_modifier, error) ||
	    !row_int(row, index, "min-metal-to-hit", -1, 9, -1, &enemy->min_metal_to_hit, error) ||
	    !row_int(row, index, "min-health", 0, 100000, 0, &enemy->min_health, error) ||
	    !row_int(row, index, "max-health", 0, 100000, 0, &enemy->max_health, error) ||
	    !row_int(row, index, "level", 0, 100, 0, &enemy->level, error) ||
	    !row_int(row, index, "armor-value", -100, 100, 0, &enemy->armor_value, error) ||
	    !row_int(row, index, "map-chance", 0, 100, 0, &enemy->map_chance, error) ||
	    !row_int(row, index, "weight", 0, 100000, 0, &enemy->weight, error) ||
	    !row_int(row, index, "soul-points", 0, 1000000, 0, &enemy->soul_points, error))
		return FALSE;
	if (enemy->min_health > enemy->max_health) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "enemies table: row %u: min-health exceeds max-health", index);
		return FALSE;
	}
	if (!glow_from_row(row, index, &enemy->glow_color, error))
		return FALSE;

	loot = lf_entity_dict_lookup(row, "loot-table-key");
	if (loot != NULL) {
		const gchar *key;

		key = g_variant_is_of_type(loot, G_VARIANT_TYPE_STRING) ?
		      g_variant_get_string(loot, NULL) : NULL;
		if (key == NULL || strlen(key) > 1 || (key[0] != '\0' && (key[0] < 'A' || key[0] > 'U'))) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "enemies table: row %u: \"loot-table-key\" must be a letter A .. U",
			            index);
			return FALSE;
		}
		enemy->loot_table_key = g_strdup(key);
	} else {
		enemy->loot_table_key = g_strdup("");
	}

	/* --- animation sequences --- */
	for (i = 0; i < 5; i++) {
		if (!row_frames(row, index, attack_keys[i], i == 0,
		                &enemy->attack_frames[i * LF_MOBILE_ENEMY_MAX_FRAMES],
		                &enemy->n_attack_frames[i], error))
			return FALSE;
		if (chance_keys[i] != NULL &&
		    !row_int(row, index, chance_keys[i], 0, 100, 0, &enemy->attack_chances[i], error))
			return FALSE;
	}
	if (!row_frames(row, index, "ranged-attack-frames", FALSE, enemy->ranged_attack_frames,
	                &enemy->n_ranged_attack_frames, error) ||
	    !row_frames(row, index, "spell-frames", FALSE, enemy->spell_frames,
	                &enemy->n_spell_frames, error) ||
	    !row_frames(row, index, "seducer-transform1-frames", FALSE,
	                enemy->seducer_transform1_frames, &enemy->n_seducer_transform1_frames, error) ||
	    !row_frames(row, index, "seducer-transform2-frames", FALSE,
	                enemy->seducer_transform2_frames, &enemy->n_seducer_transform2_frames, error))
		return FALSE;
	return TRUE;
}

/* ascending order of the id array */
static gint
compare_ids(
	gconstpointer a,
	gconstpointer b
){
	return *(const gint *)a - *(const gint *)b;
}

/*
 * parse_encounters:
 * The "tables" list of lists of mobile ids and the water table index;
 * every list must be non-empty and every id known to @enemies.
 */
static gboolean
parse_encounters(
	GVariant     *data,
	GHashTable   *enemies,
	GPtrArray    *out_tables,
	gint         *out_underwater,
	GError      **error
){
	g_autoptr(GVariant) tables = NULL;
	g_autoptr(GVariant) water = NULL;
	gint64 water_index;
	gsize n;
	gsize i;

	if (!g_variant_is_of_type(data, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "encounters table: data is not a mapping");
		return FALSE;
	}
	tables = lf_entity_dict_lookup(data, "tables");
	if (tables == NULL || !g_variant_is_of_type(tables, G_VARIANT_TYPE("av"))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "encounters table: \"tables\" must be a sequence");
		return FALSE;
	}
	n = g_variant_n_children(tables);
	for (i = 0; i < n; i++) {
		g_autoptr(GVariant) list = NULL;
		g_autoptr(GArray) ids = NULL;
		gint buffer[LF_ENEMY_CATALOG_MAX_ENCOUNTERS];
		guint count;
		guint j;

		list = g_variant_get_child_value(tables, i);
		if (!lf_entity_variant_get_int_array(list, buffer, LF_ENEMY_CATALOG_MAX_ENCOUNTERS, &count) ||
		    count == 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "encounters table: table %" G_GSIZE_FORMAT
			            " must be a non-empty sequence of mobile ids", i);
			return FALSE;
		}
		for (j = 0; j < count; j++) {
			if (!g_hash_table_contains(enemies, GINT_TO_POINTER(buffer[j]))) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "encounters table: table %" G_GSIZE_FORMAT
				            " names unknown mobile id %d", i, buffer[j]);
				return FALSE;
			}
		}
		ids = g_array_sized_new(FALSE, FALSE, sizeof(gint), count);
		g_array_append_vals(ids, buffer, count);
		g_ptr_array_add(out_tables, g_steal_pointer(&ids));
	}

	*out_underwater = -1;
	water = lf_entity_dict_lookup(data, "underwater-table");
	if (water != NULL) {
		if (!lf_entity_variant_get_int(water, &water_index) || water_index < 0 ||
		    water_index >= (gint64)n) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "encounters table: \"underwater-table\" must index a table");
			return FALSE;
		}
		*out_underwater = (gint)water_index;
	}
	return TRUE;
}

/*
 * lf_enemy_catalog_new_from_data:
 * Parses and validates everything into local containers first; the
 * catalog object only exists once the data passed.
 */
LfEnemyCatalog *
lf_enemy_catalog_new_from_data(
	GVariant       *enemies,
	GVariant       *encounters,
	LfMonsterFile  *monsters,
	GPtrArray      *classes,
	GError        **error
){
	g_autoptr(LfEnemyCatalog) self = NULL;
	g_autoptr(GVariant) rows = NULL;
	gsize n;
	gsize i;

	g_return_val_if_fail(enemies != NULL, NULL);
	g_return_val_if_fail(monsters == NULL || LF_IS_MONSTER_FILE(monsters), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	self = (LfEnemyCatalog *)g_object_new(LF_TYPE_ENEMY_CATALOG, NULL);

	/* --- the enemy rows --- */
	if (!g_variant_is_of_type(enemies, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "enemies table: data is not a mapping");
		return NULL;
	}
	rows = lf_entity_dict_lookup(enemies, "enemies");
	if (rows == NULL || !g_variant_is_of_type(rows, G_VARIANT_TYPE("av"))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "enemies table: \"enemies\" must be a sequence");
		return NULL;
	}
	n = g_variant_n_children(rows);
	for (i = 0; i < n; i++) {
		g_autoptr(GVariant) boxed = NULL;
		g_autoptr(GVariant) row = NULL;
		LfMobileEnemy *enemy;

		boxed = g_variant_get_child_value(rows, i);
		row = g_variant_get_variant(boxed);
		enemy = g_new0(LfMobileEnemy, 1);
		if (!parse_row(row, (guint)i, enemy, error)) {
			lf_mobile_enemy_free(enemy);
			return NULL;
		}
		if (g_hash_table_contains(self->enemies, GINT_TO_POINTER(enemy->id))) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "enemies table: mobile id %d is listed twice", enemy->id);
			lf_mobile_enemy_free(enemy);
			return NULL;
		}
		g_array_append_val(self->ids, enemy->id);
		g_hash_table_insert(self->enemies, GINT_TO_POINTER(enemy->id), enemy);
	}
	g_array_sort(self->ids, compare_ids);

	/* --- random encounters --- */
	if (encounters != NULL &&
	    !parse_encounters(encounters, self->enemies, self->encounters, &self->underwater, error))
		return NULL;
	/* the lists as loaded, what a pack's "Default" tables stand in for */
	{
		guint t;

		for (t = 0; t < self->encounters->len; t++) {
			GArray *list;
			GArray *copy;
			gint none;

			list = (GArray *)g_ptr_array_index(self->encounters, t);
			copy = g_array_new(FALSE, FALSE, sizeof(gint));
			if (list != NULL)
				g_array_append_vals(copy, list->data, list->len);
			g_ptr_array_add(self->classic, copy);
			g_ptr_array_add(self->candidates, NULL);
			none = -1;
			g_array_append_val(self->selected, none);
		}
	}

	/* --- career sources --- */
	if (monsters != NULL)
		self->monsters = (LfMonsterFile *)g_object_ref(monsters);
	if (classes != NULL)
		self->classes = g_ptr_array_ref(classes);
	return (LfEnemyCatalog *)g_steal_pointer(&self);
}

/*
 * lf_enemy_catalog_new:
 * Looks up the "enemies" (required) and "encounters" (optional) tables.
 */
LfEnemyCatalog *
lf_enemy_catalog_new(
	LfTables       *tables,
	LfMonsterFile  *monsters,
	GPtrArray      *classes,
	GError        **error
){
	GVariant *enemies;

	g_return_val_if_fail(LF_IS_TABLES(tables), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	enemies = lf_tables_get_data(tables, "enemies");
	if (enemies == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "enemy catalog: no \"enemies\" table");
		return NULL;
	}
	return lf_enemy_catalog_new_from_data(enemies, lf_tables_get_data(tables, "encounters"),
	                                      monsters, classes, error);
}

guint
lf_enemy_catalog_get_count(LfEnemyCatalog *self)
{
	g_return_val_if_fail(LF_IS_ENEMY_CATALOG(self), 0);

	return self->ids->len;
}

const gint *
lf_enemy_catalog_get_ids(
	LfEnemyCatalog *self,
	guint          *out_count
){
	g_return_val_if_fail(LF_IS_ENEMY_CATALOG(self), NULL);

	if (out_count != NULL)
		*out_count = self->ids->len;
	return (const gint *)(gpointer)self->ids->data;
}

const LfMobileEnemy *
lf_enemy_catalog_lookup(
	LfEnemyCatalog *self,
	gint            mobile_id
){
	g_return_val_if_fail(LF_IS_ENEMY_CATALOG(self), NULL);

	return (const LfMobileEnemy *)g_hash_table_lookup(self->enemies, GINT_TO_POINTER(mobile_id));
}

/* a stat plus a delta, clamped; health stays at least 1, armor at least 0 */
static gint
clamp_shifted(
	gint value,
	gint delta,
	gint lo,
	gint hi
){
	gint64 next;

	next = (gint64)value + (gint64)delta;
	if (next < (gint64)lo)
		next = lo;
	if (next > (gint64)hi)
		next = hi;
	return (gint)next;
}

static void
shift_enemy(
	LfMobileEnemy *enemy,
	gint           min_health_delta,
	gint           max_health_delta,
	gint           armor_delta
){
	enemy->min_health = clamp_shifted(enemy->min_health, min_health_delta, 1, 100000);
	enemy->max_health = clamp_shifted(enemy->max_health, max_health_delta, 1, 100000);
	if (enemy->min_health > enemy->max_health)
		enemy->max_health = enemy->min_health;
	enemy->armor_value = clamp_shifted(enemy->armor_value, armor_delta, 0, 100000);
}

gboolean
lf_enemy_catalog_adjust(
	LfEnemyCatalog *self,
	gint            mobile_id,
	gint            min_health_delta,
	gint            max_health_delta,
	gint            armor_delta
){
	LfMobileEnemy *enemy;

	g_return_val_if_fail(LF_IS_ENEMY_CATALOG(self), FALSE);

	enemy = (LfMobileEnemy *)g_hash_table_lookup(self->enemies, GINT_TO_POINTER(mobile_id));
	if (enemy == NULL)
		return FALSE;
	shift_enemy(enemy, min_health_delta, max_health_delta, armor_delta);
	return TRUE;
}

gboolean
lf_enemy_catalog_add_copy(
	LfEnemyCatalog *self,
	gint            new_id,
	gint            copy_of,
	gint            min_health_delta,
	gint            max_health_delta,
	gint            armor_delta
){
	const LfMobileEnemy *source;
	LfMobileEnemy *copy;

	g_return_val_if_fail(LF_IS_ENEMY_CATALOG(self), FALSE);

	if (g_hash_table_contains(self->enemies, GINT_TO_POINTER(new_id)))
		return FALSE;
	source = lf_enemy_catalog_lookup(self, copy_of);
	if (source == NULL)
		return FALSE;
	copy = lf_mobile_enemy_copy(source);
	copy->id = new_id;
	shift_enemy(copy, min_health_delta, max_health_delta, armor_delta);
	g_hash_table_insert(self->enemies, GINT_TO_POINTER(copy->id), copy);
	g_array_append_val(self->ids, copy->id);
	g_array_sort(self->ids, compare_ids);
	return TRUE;
}

/*
 * lf_mobile_enemy_id_is_class:
 * DaggerfallEntity.IsClassEnemyId (Daggerfall Unity, MIT, Copyright (C)
 * 2009-2023 Daggerfall Workshop): bit 7 tells a class from a monster,
 * so 0-127 are monsters, 128-255 classes, 256-383 monsters again ...
 */
gboolean
lf_mobile_enemy_id_is_class(gint mobile_id)
{
	return mobile_id >= 0 && (mobile_id & 128) != 0;
}

/*
 * lf_enemy_catalog_insert:
 * Adds or replaces a definition (EnemyBasics.Enemies, which mods
 * extend), and registers its career (RegisterCustomCareerTemplate:
 * a later registration wins).
 */
void
lf_enemy_catalog_insert(
	LfEnemyCatalog      *self,
	const LfMobileEnemy *definition,
	LfCareer            *career
){
	LfMobileEnemy *copy;
	gboolean known;

	g_return_if_fail(LF_IS_ENEMY_CATALOG(self));
	g_return_if_fail(definition != NULL);

	known = g_hash_table_contains(self->enemies, GINT_TO_POINTER(definition->id));
	copy = lf_mobile_enemy_copy(definition);
	g_hash_table_replace(self->enemies, GINT_TO_POINTER(copy->id), copy);
	if (!known) {
		g_array_append_val(self->ids, copy->id);
		g_array_sort(self->ids, compare_ids);
	}
	if (career != NULL) {
		g_hash_table_replace(self->careers, GINT_TO_POINTER(copy->id), lf_career_ref(career));
		g_hash_table_remove(self->missing, GINT_TO_POINTER(copy->id));
	}
}

gboolean
lf_enemy_catalog_set_encounters(
	LfEnemyCatalog *self,
	guint           table,
	const gint     *ids,
	guint           n_ids
){
	GArray *list;
	guint i;

	g_return_val_if_fail(LF_IS_ENEMY_CATALOG(self), FALSE);
	g_return_val_if_fail(ids != NULL || n_ids == 0, FALSE);

	if (table >= self->encounters->len || n_ids == 0 || n_ids > LF_ENEMY_CATALOG_MAX_ENCOUNTERS)
		return FALSE;
	/* as the table loader: every entry must be an enemy the catalog has */
	for (i = 0; i < n_ids; i++) {
		if (!g_hash_table_contains(self->enemies, GINT_TO_POINTER(ids[i])))
			return FALSE;
	}
	list = g_array_sized_new(FALSE, FALSE, sizeof(gint), n_ids);
	g_array_append_vals(list, ids, n_ids);
	if (g_ptr_array_index(self->encounters, table) != NULL)
		g_array_unref((GArray *)g_ptr_array_index(self->encounters, table));
	g_ptr_array_index(self->encounters, table) = list;
	return TRUE;
}

const gint *
lf_enemy_catalog_get_encounters(
	LfEnemyCatalog *self,
	guint           table,
	guint          *out_count
){
	GArray *list;

	g_return_val_if_fail(LF_IS_ENEMY_CATALOG(self), NULL);

	if (out_count != NULL)
		*out_count = 0;
	if (table >= self->encounters->len)
		return NULL;
	list = (GArray *)g_ptr_array_index(self->encounters, table);
	if (list == NULL)
		return NULL;
	if (out_count != NULL)
		*out_count = list->len;
	return (const gint *)(gpointer)list->data;
}

guint
lf_enemy_catalog_get_encounter_table_count(LfEnemyCatalog *self)
{
	g_return_val_if_fail(LF_IS_ENEMY_CATALOG(self), 0);

	return self->encounters->len;
}

const gint *
lf_enemy_catalog_get_classic_encounters(
	LfEnemyCatalog *self,
	guint           table,
	guint          *out_count
){
	GArray *list;

	g_return_val_if_fail(LF_IS_ENEMY_CATALOG(self), NULL);

	if (out_count != NULL)
		*out_count = 0;
	if (table >= self->classic->len)
		return NULL;
	list = (GArray *)g_ptr_array_index(self->classic, table);
	if (list->len == 0)
		return NULL;
	if (out_count != NULL)
		*out_count = list->len;
	return (const gint *)(gpointer)list->data;
}

/* ------------------------------------------------------------------ */
/* Candidate lists (enemy packs: several tables per index)             */

/*
 * A pack may give one table index several lists (Daggerfall Enemy
 * Expansion's DefaultTableReplacement rows sharing a "Table Indices"
 * value).  The catalog keeps them all; a selection copies one into the
 * list the spawners read, so lf_enemy_catalog_get_encounters() and the
 * pickers below see exactly one list per index as before.
 */

gboolean
lf_enemy_catalog_add_encounter_candidate(
	LfEnemyCatalog *self,
	guint           table,
	const gint     *ids,
	guint           n_ids
){
	GPtrArray *lists;
	GArray *list;
	guint i;

	g_return_val_if_fail(LF_IS_ENEMY_CATALOG(self), FALSE);
	g_return_val_if_fail(ids != NULL || n_ids == 0, FALSE);

	if (table >= self->encounters->len || n_ids == 0 || n_ids > LF_ENEMY_CATALOG_MAX_ENCOUNTERS)
		return FALSE;
	/* as lf_enemy_catalog_set_encounters(): only enemies the catalog has */
	for (i = 0; i < n_ids; i++) {
		if (!g_hash_table_contains(self->enemies, GINT_TO_POINTER(ids[i])))
			return FALSE;
	}
	lists = (GPtrArray *)g_ptr_array_index(self->candidates, table);
	if (lists == NULL) {
		lists = g_ptr_array_new_with_free_func((GDestroyNotify)g_array_unref);
		g_ptr_array_index(self->candidates, table) = lists;
	}
	list = g_array_sized_new(FALSE, FALSE, sizeof(gint), n_ids);
	g_array_append_vals(list, ids, n_ids);
	g_ptr_array_add(lists, list);
	return TRUE;
}

void
lf_enemy_catalog_clear_encounter_candidates(
	LfEnemyCatalog *self,
	guint           table
){
	g_return_if_fail(LF_IS_ENEMY_CATALOG(self));

	if (table >= self->candidates->len)
		return;
	free_candidates(g_ptr_array_index(self->candidates, table));
	g_ptr_array_index(self->candidates, table) = NULL;
	g_array_index(self->selected, gint, table) = -1;
}

guint
lf_enemy_catalog_get_encounter_candidate_count(
	LfEnemyCatalog *self,
	guint           table
){
	GPtrArray *lists;

	g_return_val_if_fail(LF_IS_ENEMY_CATALOG(self), 0);

	if (table >= self->candidates->len)
		return 0;
	lists = (GPtrArray *)g_ptr_array_index(self->candidates, table);
	return lists != NULL ? lists->len : 0;
}

const gint *
lf_enemy_catalog_get_encounter_candidate(
	LfEnemyCatalog *self,
	guint           table,
	guint           candidate,
	guint          *out_count
){
	GPtrArray *lists;
	GArray *list;

	g_return_val_if_fail(LF_IS_ENEMY_CATALOG(self), NULL);

	if (out_count != NULL)
		*out_count = 0;
	if (candidate >= lf_enemy_catalog_get_encounter_candidate_count(self, table))
		return NULL;
	lists = (GPtrArray *)g_ptr_array_index(self->candidates, table);
	list = (GArray *)g_ptr_array_index(lists, candidate);
	if (out_count != NULL)
		*out_count = list->len;
	return (const gint *)(gpointer)list->data;
}

gboolean
lf_enemy_catalog_select_encounters(
	LfEnemyCatalog *self,
	guint           table,
	guint           candidate
){
	const gint *ids;
	guint count;

	g_return_val_if_fail(LF_IS_ENEMY_CATALOG(self), FALSE);

	ids = lf_enemy_catalog_get_encounter_candidate(self, table, candidate, &count);
	if (ids == NULL || !lf_enemy_catalog_set_encounters(self, table, ids, count))
		return FALSE;
	g_array_index(self->selected, gint, table) = (gint)candidate;
	return TRUE;
}

gint
lf_enemy_catalog_get_selected_encounters(
	LfEnemyCatalog *self,
	guint           table
){
	g_return_val_if_fail(LF_IS_ENEMY_CATALOG(self), -1);

	if (table >= self->selected->len)
		return -1;
	return g_array_index(self->selected, gint, table);
}

/*
 * lf_enemy_catalog_select_dungeon_encounters:
 * The dungeon's own pick, the same at every visit: DFRandom seeded with
 * the dungeon record's Unknown2 (as an unsigned short) xor the region
 * index (as a byte) shifted into the high byte, one rand() modulo the
 * number of lists.  The classic stream lives in a private LfRandom so
 * nothing else's draws move.
 */
gint
lf_enemy_catalog_select_dungeon_encounters(
	LfEnemyCatalog *self,
	guint           table,
	guint32         unknown2,
	gint            region
){
	g_autoptr(LfRandom) classic = NULL;
	guint count;
	guint32 seed;
	guint pick;

	g_return_val_if_fail(LF_IS_ENEMY_CATALOG(self), -1);

	count = lf_enemy_catalog_get_encounter_candidate_count(self, table);
	if (count == 0)
		return -1;
	seed = (guint32)(guint16)unknown2 ^ ((guint32)(guint8)region << 8);
	classic = lf_random_new(1);
	lf_random_classic_seed(classic, seed);
	pick = lf_random_classic_rand(classic) % count;
	if (!lf_enemy_catalog_select_encounters(self, table, pick))
		return -1;
	return (gint)pick;
}

gint
lf_enemy_catalog_select_random_encounters(
	LfEnemyCatalog *self,
	guint           table,
	LfRandom       *random
){
	guint count;
	guint pick;

	g_return_val_if_fail(LF_IS_ENEMY_CATALOG(self), -1);
	g_return_val_if_fail(LF_IS_RANDOM(random), -1);

	count = lf_enemy_catalog_get_encounter_candidate_count(self, table);
	if (count == 0)
		return -1;
	pick = (guint)lf_random_range(random, 0, (gint)count);
	if (!lf_enemy_catalog_select_encounters(self, table, pick))
		return -1;
	return (gint)pick;
}

/*
 * lf_enemy_catalog_get_career:
 * Monsters (ids below 128) read ENEMYnnn.CFG from MONSTER.BSA once;
 * humanoids index the class array (class n is mobile 128 + n).  A
 * failed lookup is remembered so a broken record logs only once.
 */
LfCareer *
lf_enemy_catalog_get_career(
	LfEnemyCatalog *self,
	gint            mobile_id
){
	LfCareer *career;

	g_return_val_if_fail(LF_IS_ENEMY_CATALOG(self), NULL);

	if (!g_hash_table_contains(self->enemies, GINT_TO_POINTER(mobile_id)))
		return NULL;
	career = (LfCareer *)g_hash_table_lookup(self->careers, GINT_TO_POINTER(mobile_id));
	if (career != NULL || g_hash_table_contains(self->missing, GINT_TO_POINTER(mobile_id)))
		return career;

	if (mobile_id < LF_MOBILE_ENEMY_FIRST_CLASS_ID) {
		if (self->monsters != NULL) {
			g_autoptr(GError) error = NULL;

			career = lf_monster_file_get_career(self->monsters, (guint)mobile_id, &error);
			if (career == NULL)
				g_debug("enemy catalog: no career for monster %d: %s", mobile_id,
				        error != NULL ? error->message : "unknown");
		}
	} else if (self->classes != NULL &&
	           (guint)(mobile_id - LF_MOBILE_ENEMY_FIRST_CLASS_ID) < self->classes->len) {
		career = (LfCareer *)g_ptr_array_index(self->classes,
		                                        (guint)(mobile_id - LF_MOBILE_ENEMY_FIRST_CLASS_ID));
		if (career != NULL)
			lf_career_ref(career);
	}

	if (career == NULL) {
		g_hash_table_add(self->missing, GINT_TO_POINTER(mobile_id));
		return NULL;
	}
	g_hash_table_insert(self->careers, GINT_TO_POINTER(mobile_id), career);
	return career;
}

const gchar *
lf_enemy_catalog_get_name(
	LfEnemyCatalog *self,
	gint            mobile_id
){
	LfCareer *career;

	g_return_val_if_fail(LF_IS_ENEMY_CATALOG(self), NULL);

	career = lf_enemy_catalog_get_career(self, mobile_id);
	if (career == NULL || career->name == NULL || career->name[0] == '\0')
		return NULL;
	return career->name;
}

/*
 * lf_enemy_catalog_pick_random_encounter:
 * DFU RandomEncounters.ChooseRandomEnemy, from the table selection on:
 * a Dice100 roll and the player's level pick a window of the 20-entry
 * list (weak enemies at low levels, a rare stronger one), then a
 * uniform pick inside it.  Shorter lists are clamped as DFU does.
 */
gint
lf_enemy_catalog_pick_random_encounter(
	LfEnemyCatalog *self,
	gint            dungeon_type,
	gint            player_level,
	gboolean        in_water,
	LfRandom       *random
){
	GArray *table;
	gint index;
	gint roll;
	gint min;
	gint max;
	gint length;

	g_return_val_if_fail(LF_IS_ENEMY_CATALOG(self), -1);
	g_return_val_if_fail(LF_IS_RANDOM(random), -1);

	/* --- which list --- */
	index = in_water ? self->underwater : dungeon_type;
	if (index < 0 || (guint)index >= self->encounters->len)
		return -1;
	table = (GArray *)g_ptr_array_index(self->encounters, (guint)index);
	length = (gint)table->len;

	/* --- the level window --- */
	roll = lf_random_dice100(random);
	if (roll > 80) {
		if (roll > 95) {
			min = 0;
			max = player_level <= 5 ? player_level + 2 : 19;
		} else {
			min = 0;
			max = player_level + 1;
		}
	} else {
		min = player_level - 3;
		max = player_level + 3;
	}
	if (min < 0) {
		min = 0;
		max = 5;
	}
	if (max > 19) {
		min = 14;
		max = 19;
	}

	/* not in classic: lists shorter than 20 */
	if (max + 1 > length) {
		max = length - 1;
		if (max >= 5)
			min = max - 5;
		else
			min = max > 0 ? lf_random_range(random, 0, max) : 0;
	}

	return g_array_index(table, gint, lf_random_range(random, min, max + 1));
}

/* the list of @dungeon_type (or the underwater list), NULL without one */
static GArray *
encounter_list(
	LfEnemyCatalog *self,
	gint            dungeon_type,
	gboolean        in_water
){
	gint index;

	index = in_water ? self->underwater : dungeon_type;
	if (index < 0 || (guint)index >= self->encounters->len)
		return NULL;
	return (GArray *)g_ptr_array_index(self->encounters, (guint)index);
}

/*
 * choose_classic:
 * RDBLayout.ChooseRandomEnemyType on the classic stream: a d100 picks
 * the level window (above 95 at level 5 or less: up to level + 2; above
 * 80: up to level + 1; else level - 3 .. level + 3), clamped to the
 * table as classic does; lists shorter than 20 (not in classic) are
 * clamped to their end.
 */
static gint
choose_classic(
	GArray   *list,
	gint      player_level,
	LfRandom *classic
){
	gint length;
	gint roll;
	gint min;
	gint max;

	length = (gint)list->len;
	if (length == 0)
		return -1;
	min = 0;
	max = length;
	roll = lf_random_classic_range(classic, 1, 101);
	if (roll > 95 && player_level <= 5) {
		max = player_level + 2;
	} else if (roll > 80) {
		max = player_level + 1;
	} else {
		min = player_level - 3;
		max = player_level + 3;
	}
	if (min < 0) {
		min = 0;
		max = 5;
	} else if (max > 19) {
		min = 14;
		max = 19;
	}
	max = MIN(max, length - 1);
	min = MIN(min, max);
	return g_array_index(list, gint, lf_random_classic_range(classic, min, max + 1));
}

void
lf_enemy_catalog_classic_dungeon_slots(
	LfEnemyCatalog *self,
	gint            dungeon_type,
	gint            player_level,
	guint16         seed,
	gint           *out_dry,
	gint           *out_water
){
	g_autoptr(LfRandom) classic = NULL;
	GArray *dry;
	GArray *water;
	guint i;

	g_return_if_fail(LF_IS_ENEMY_CATALOG(self));
	g_return_if_fail(out_dry != NULL && out_water != NULL);

	dry = encounter_list(self, dungeon_type, FALSE);
	water = encounter_list(self, dungeon_type, TRUE);
	classic = lf_random_new(1);
	lf_random_classic_seed(classic, seed);
	/* the order of the draws is classic's: every dry slot, then every wet one */
	for (i = 0; i < LF_ENEMY_CATALOG_CLASSIC_SLOTS; i++)
		out_dry[i] = dry != NULL ? choose_classic(dry, player_level, classic) : -1;
	for (i = 0; i < LF_ENEMY_CATALOG_CLASSIC_SLOTS; i++)
		out_water[i] = water != NULL ? choose_classic(water, player_level, classic) : -1;
}

gint
lf_enemy_catalog_pick_alternate(
	LfEnemyCatalog *self,
	gint            dungeon_type,
	gint            player_level,
	gboolean        in_water,
	LfRandom       *random
){
	GArray *list;
	gdouble power;
	gint base;
	gint min;
	gint max;

	g_return_val_if_fail(LF_IS_ENEMY_CATALOG(self), -1);
	g_return_val_if_fail(LF_IS_RANDOM(random), -1);

	list = encounter_list(self, dungeon_type, in_water);
	if (list == NULL || list->len == 0)
		return -1;
	/* DaggerfallDungeon: monsterPower = Clamp01(level / 20), variance 4 */
	power = CLAMP((gdouble)player_level / 20.0, 0.0, 1.0);
	base = (gint)((gdouble)list->len * power);
	min = MAX(base - 4, 0);
	max = MIN(base + 4, (gint)list->len - 1);
	min = MIN(min, max);
	return g_array_index(list, gint, lf_random_range(random, min, max + 1));
}
