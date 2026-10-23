/*
 * lf-enemy.c - a monster or humanoid enemy
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ports Daggerfall Unity's EnemyEntity.SetEnemyCareer (MIT): monsters
 * take level, health range and armor from their definition; humanoid
 * classes are levelled to the player (the city watch 3 to 6 above) with
 * FormulaHelper.RollEnemyClassMaxHealth; every skill is level * 5 + 30.
 * Humanoids of unspecified gender pick one (DaggerfallMobileUnit
 * .GetTextureArchive).  Being hit turns an enemy hostile towards its
 * attacker and plays the hurt animation (EnemyMotor
 * .MakeEnemyHostileToAttacker, KnockbackMovement).
 *
 * Portions ported from Daggerfall Unity (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop); see docs/licenses.org
 * and docs/entity/enemies.org.
 */

#include "librefall.h"
#include "entity/lf-entity-private.h"

#include <math.h>
#include <string.h>

/* the city watch: levelled above the player (DFU MobileTypes.Knight_CityWatch) */
#define LF_ENEMY_CITY_WATCH_ID (146)

/* health of a humanoid when the class health roll yields nothing */
#define LF_ENEMY_BASE_CLASS_HEALTH (25)

struct _LfEnemy {
	LfEntity           parent_instance;

	gint               mobile_id;
	LfMobileEnemy     *definition;   /* owned */
	LfEnemyAi         *ai;           /* owned */
	LfMobileBillboard *billboard;    /* owned */
	LfContainer       *corpse;       /* owned, nullable */
	gboolean           hostile;

	/* M11 (U11.2): what it stands as (saved under "foe") */
	LfFoeRank          rank;
	guint              affixes;      /* champion powers, 1 << LfFoeAffix */
	gdouble            damage_scale; /* its blows times this */
	gboolean           meaner;       /* Meaner Monsters' row applied */
	guint64            summoner;     /* the champion that called it, 0 none */
	gchar             *kind_name;    /* the catalog's name, before any special name */
	gboolean           defender;     /* a town watch defender (U12.4) */
	gboolean           burnt;        /* a corpse that stays down (foes.expansion) */
	gdouble            respawn_left; /* seconds before its corpse gets back up, -1 none (saved) */
	gboolean           quest_foe;    /* G9: a quest spawned it (not saved) */
	gboolean           hidden;       /* M19: not drawn (lf_enemy_set_drawn()) */
	gdouble            power_clocks[LF_ENEMY_CLOCK_COUNT]; /* champion power cycles (saved) */
	gboolean           powers_started; /* the clocks were seeded */
};

G_DEFINE_FINAL_TYPE(LfEnemy, lf_enemy, LF_TYPE_ENTITY)

static void
lf_enemy_dispose(GObject *object)
{
	LfEnemy *self;

	self = LF_ENEMY(object);
	g_clear_object(&self->ai);
	g_clear_object(&self->billboard);
	g_clear_object(&self->corpse);
	G_OBJECT_CLASS(lf_enemy_parent_class)->dispose(object);
}

static void
lf_enemy_finalize(GObject *object)
{
	g_clear_pointer(&LF_ENEMY(object)->definition, lf_mobile_enemy_free);
	g_clear_pointer(&LF_ENEMY(object)->kind_name, g_free);
	G_OBJECT_CLASS(lf_enemy_parent_class)->finalize(object);
}

/* death: the corpse sprite at once (the corpse container is the loot system's) */
static void
lf_enemy_die(
	LfEntity *entity,
	LfEntity *killer
){
	LfEnemy *self;

	self = LF_ENEMY(entity);
	LF_ENTITY_CLASS(lf_enemy_parent_class)->die(entity, killer);
	if (self->billboard != NULL)
		lf_mobile_billboard_set_corpse(self->billboard);
}

/*
 * foe_state:
 * M11 (U11.2): the "foe" dictionary of the record (entities section
 * version 3): "rank" (LfFoeRank nick), "affixes" (as: power nicks),
 * "damage-scale" (d), "meaner" (b), "summoner" (t, 0 none) and
 * "kind-name" (s).  A plain foe of Daggerfall's carries rank "plain".
 */
static GVariant *
foe_state(LfEnemy *self)
{
	GVariantBuilder affixes;
	GVariantDict foe;
	guint i;

	g_variant_builder_init(&affixes, G_VARIANT_TYPE("as"));
	for (i = 0; i < LF_FOE_AFFIX_COUNT; i++)
		if ((self->affixes & (1u << i)) != 0)
			g_variant_builder_add(&affixes, "s", lf_enum_to_nick(LF_TYPE_FOE_AFFIX, (gint)i));
	g_variant_dict_init(&foe, NULL);
	g_variant_dict_insert(&foe, "rank", "s", lf_enum_to_nick(LF_TYPE_FOE_RANK, (gint)self->rank));
	g_variant_dict_insert_value(&foe, "affixes", g_variant_builder_end(&affixes));
	g_variant_dict_insert(&foe, "damage-scale", "d", self->damage_scale);
	g_variant_dict_insert(&foe, "meaner", "b", self->meaner);
	g_variant_dict_insert(&foe, "summoner", "t", self->summoner);
	g_variant_dict_insert(&foe, "kind-name", "s", self->kind_name != NULL ? self->kind_name : "");
	/* the champions' power clocks (entities 5): only once seeded */
	if (self->powers_started)
		g_variant_dict_insert_value(&foe, "clocks",
		                            g_variant_new_fixed_array(G_VARIANT_TYPE_DOUBLE, self->power_clocks,
		                                                      LF_ENEMY_CLOCK_COUNT, sizeof(gdouble)));
	return g_variant_dict_end(&foe);
}

/*
 * restore_foe:
 * Reads the "foe" dictionary back (absent: a plain foe, as every enemy
 * of a save before M11 was).  Validated whole before anything changes;
 * Meaner Monsters' row is applied to the definition again (its level,
 * health and armour come back with the entity's own fields).
 */
static gboolean
restore_foe(
	LfEnemy       *self,
	GVariantDict  *dict,
	GError       **error
){
	g_autoptr(GVariant) foe = NULL;
	g_autoptr(GVariant) list = NULL;
	const gchar *nick;
	const gchar *kind_name;
	GVariantIter iter;
	gint rank;
	guint affixes;
	gdouble scale;
	gboolean meaner;
	guint64 summoner;
	gdouble clocks[LF_ENEMY_CLOCK_COUNT];
	gboolean have_clocks;
	g_autoptr(GVariant) clock_list = NULL;

	foe = g_variant_dict_lookup_value(dict, "foe", G_VARIANT_TYPE_VARDICT);
	if (foe == NULL) {
		if (g_variant_dict_contains(dict, "foe")) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "enemy state: \"foe\" is not a dictionary");
			return FALSE;
		}
		return TRUE;
	}
	if (!g_variant_lookup(foe, "rank", "&s", &nick) || !lf_enum_from_nick(LF_TYPE_FOE_RANK, nick, &rank)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "enemy state: \"foe\" has no valid rank");
		return FALSE;
	}
	affixes = 0;
	list = g_variant_lookup_value(foe, "affixes", G_VARIANT_TYPE("as"));
	if (list != NULL) {
		g_variant_iter_init(&iter, list);
		while (g_variant_iter_next(&iter, "&s", &nick)) {
			gint affix;

			if (!lf_enum_from_nick(LF_TYPE_FOE_AFFIX, nick, &affix)) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "enemy state: unknown champion power \"%s\"", nick);
				return FALSE;
			}
			affixes |= 1u << (guint)affix;
		}
	}
	if (!g_variant_lookup(foe, "damage-scale", "d", &scale))
		scale = 1.0;
	if (!isfinite(scale) || scale <= 0.0 || scale > 100.0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "enemy state: damage scale %g out of range", scale);
		return FALSE;
	}
	if (!g_variant_lookup(foe, "meaner", "b", &meaner))
		meaner = FALSE;
	if (!g_variant_lookup(foe, "summoner", "t", &summoner))
		summoner = 0;
	if (!g_variant_lookup(foe, "kind-name", "&s", &kind_name))
		kind_name = "";
	have_clocks = FALSE;
	clock_list = g_variant_lookup_value(foe, "clocks", G_VARIANT_TYPE("ad"));
	if (clock_list != NULL) {
		gsize n;
		const gdouble *values;
		guint c;

		values = (const gdouble *)g_variant_get_fixed_array(clock_list, &n, sizeof(gdouble));
		if (n != LF_ENEMY_CLOCK_COUNT) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "enemy state: %" G_GSIZE_FORMAT " power clocks, wanted %d", n, LF_ENEMY_CLOCK_COUNT);
			return FALSE;
		}
		for (c = 0; c < LF_ENEMY_CLOCK_COUNT; c++) {
			if (!isfinite(values[c]) || values[c] < 0.0 || values[c] > 1e7) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "enemy state: power clock %u out of range", c);
				return FALSE;
			}
			clocks[c] = values[c];
		}
		have_clocks = TRUE;
	}

	/* --- apply --- */
	self->rank = (LfFoeRank)rank;
	self->affixes = rank == LF_FOE_RANK_CHAMPION ? affixes : 0;
	self->damage_scale = scale;
	self->summoner = summoner;
	if (have_clocks) {
		memcpy(self->power_clocks, clocks, sizeof(clocks));
		self->powers_started = TRUE;
	}
	if (kind_name[0] != '\0') {
		g_free(self->kind_name);
		self->kind_name = g_strdup(kind_name);
	}
	if (meaner && !self->meaner && self->definition != NULL &&
	    lf_foe_meaner_monsters_apply(self->definition)) {
		self->meaner = TRUE;
		if (self->billboard != NULL)
			lf_mobile_billboard_set_scale(self->billboard,
			                              lf_mobile_billboard_get_scale(self->billboard) *
			                              lf_foe_meaner_monsters_get_scale(self->mobile_id));
	}
	return TRUE;
}

/* the enemy's own save fields */
static void
lf_enemy_save_state(
	LfEntity     *entity,
	GVariantDict *dict
){
	LfEnemy *self;

	self = LF_ENEMY(entity);
	g_variant_dict_insert(dict, "mobile-id", "i", self->mobile_id);
	g_variant_dict_insert(dict, "hostile", "b", self->hostile);
	g_variant_dict_insert_value(dict, "foe", foe_state(self));
	/* written only for a town watch defender (U12.4), so every other
	 * enemy's record is the layout it always was; a record without the
	 * key reads as no defender */
	if (self->defender)
		g_variant_dict_insert(dict, "defender", "b", TRUE);
	/* the same for a burnt corpse (foes.expansion): absent reads as not */
	if (self->burnt)
		g_variant_dict_insert(dict, "burnt", "b", TRUE);
	/* and for a corpse waiting to get back up: the time it has left (an
	 * older record without the key waits the whole time again) */
	if (self->respawn_left >= 0.0)
		g_variant_dict_insert(dict, "respawn-left", "d", self->respawn_left);
}

/* reads them back; the mobile id must be the enemy's own */
static gboolean
lf_enemy_restore_state(
	LfEntity      *entity,
	GVariantDict  *dict,
	GError       **error
){
	LfEnemy *self;
	gint mobile_id;
	gboolean hostile;

	self = LF_ENEMY(entity);
	if (!g_variant_dict_lookup(dict, "mobile-id", "i", &mobile_id) ||
	    !g_variant_dict_lookup(dict, "hostile", "b", &hostile)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "enemy state: \"mobile-id\" or \"hostile\" missing");
		return FALSE;
	}
	if (mobile_id != self->mobile_id) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "enemy state: mobile id %d does not match the enemy's %d",
		            mobile_id, self->mobile_id);
		return FALSE;
	}
	self->hostile = hostile;
	if (!g_variant_dict_lookup(dict, "defender", "b", &self->defender))
		self->defender = FALSE;
	if (!g_variant_dict_lookup(dict, "burnt", "b", &self->burnt))
		self->burnt = FALSE;
	if (!g_variant_dict_lookup(dict, "respawn-left", "d", &self->respawn_left) ||
	    !(self->respawn_left >= 0.0))
		self->respawn_left = -1.0;
	return restore_foe(self, dict, error);
}

static void
lf_enemy_class_init(LfEnemyClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_enemy_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_enemy_finalize;
	LF_ENTITY_CLASS(klass)->die = lf_enemy_die;
	LF_ENTITY_CLASS(klass)->save_state = lf_enemy_save_state;
	LF_ENTITY_CLASS(klass)->restore_state = lf_enemy_restore_state;
}

static void
lf_enemy_init(LfEnemy *self)
{
	self->mobile_id = -1;
	self->hostile = TRUE;
	self->rank = LF_FOE_RANK_PLAIN;
	self->damage_scale = 1.0;
	self->respawn_left = -1.0;
}

gint
lf_enemy_get_mobile_id(LfEnemy *self)
{
	g_return_val_if_fail(LF_IS_ENEMY(self), -1);

	return self->mobile_id;
}

const LfMobileEnemy *
lf_enemy_get_definition(LfEnemy *self)
{
	g_return_val_if_fail(LF_IS_ENEMY(self), NULL);

	return self->definition;
}

LfEnemyAi *
lf_enemy_get_ai(LfEnemy *self)
{
	g_return_val_if_fail(LF_IS_ENEMY(self), NULL);

	return self->ai;
}

LfMobileBillboard *
lf_enemy_get_billboard(LfEnemy *self)
{
	g_return_val_if_fail(LF_IS_ENEMY(self), NULL);

	return self->billboard;
}

void
lf_enemy_set_drawn(
	LfEnemy  *self,
	gboolean  drawn
){
	g_return_if_fail(LF_IS_ENEMY(self));

	self->hidden = !drawn;
}

gboolean
lf_enemy_is_drawn(LfEnemy *self)
{
	g_return_val_if_fail(LF_IS_ENEMY(self), FALSE);

	return !self->hidden;
}

gboolean
lf_enemy_is_hostile(LfEnemy *self)
{
	g_return_val_if_fail(LF_IS_ENEMY(self), FALSE);

	return self->hostile;
}

void
lf_enemy_set_hostile(
	LfEnemy  *self,
	gboolean  hostile
){
	g_return_if_fail(LF_IS_ENEMY(self));

	self->hostile = hostile;
}

gboolean
lf_enemy_is_defender(LfEnemy *self)
{
	g_return_val_if_fail(LF_IS_ENEMY(self), FALSE);

	return self->defender;
}

void
lf_enemy_set_defender(
	LfEnemy  *self,
	gboolean  defender
){
	g_return_if_fail(LF_IS_ENEMY(self));

	self->defender = defender;
}

gboolean
lf_enemy_is_burnt(LfEnemy *self)
{
	g_return_val_if_fail(LF_IS_ENEMY(self), FALSE);

	return self->burnt;
}

void
lf_enemy_set_burnt(
	LfEnemy  *self,
	gboolean  burnt
){
	g_return_if_fail(LF_IS_ENEMY(self));

	self->burnt = burnt;
}

gdouble
lf_enemy_get_respawn_left(LfEnemy *self)
{
	g_return_val_if_fail(LF_IS_ENEMY(self), -1.0);

	return self->respawn_left;
}

void
lf_enemy_set_respawn_left(
	LfEnemy *self,
	gdouble  seconds
){
	g_return_if_fail(LF_IS_ENEMY(self));

	self->respawn_left = seconds >= 0.0 ? seconds : -1.0;
}

gboolean
lf_enemy_is_quest_foe(LfEnemy *self)
{
	g_return_val_if_fail(LF_IS_ENEMY(self), FALSE);

	return self->quest_foe;
}

void
lf_enemy_set_quest_foe(
	LfEnemy  *self,
	gboolean  quest_foe
){
	g_return_if_fail(LF_IS_ENEMY(self));

	self->quest_foe = quest_foe ? TRUE : FALSE;
}

/*
 * lf_enemy_is_watch_foe:
 * Exactly one of the two is a defender; the other is a living hostile
 * monster of no watch and no player-allied team.
 */
gboolean
lf_enemy_is_watch_foe(
	LfEnemy *self,
	LfEnemy *other
){
	LfEnemy *monster;
	LfMobileTeam team;

	g_return_val_if_fail(LF_IS_ENEMY(self), FALSE);
	g_return_val_if_fail(LF_IS_ENEMY(other), FALSE);

	if (self->defender == other->defender)
		return FALSE;
	monster = self->defender ? other : self;
	/* G9: a quest's foe is the player's to fight */
	if (lf_entity_is_dead(LF_ENTITY(monster)) || !monster->hostile || monster->quest_foe)
		return FALSE;
	team = lf_entity_get_team(LF_ENTITY(monster));
	return team != LF_MOBILE_TEAM_CITY_WATCH && team != LF_MOBILE_TEAM_PLAYER_ALLY;
}

LfContainer *
lf_enemy_get_corpse(LfEnemy *self)
{
	g_return_val_if_fail(LF_IS_ENEMY(self), NULL);

	return self->corpse;
}

void
lf_enemy_set_corpse(
	LfEnemy     *self,
	LfContainer *corpse
){
	g_return_if_fail(LF_IS_ENEMY(self));

	if (corpse != NULL)
		g_object_ref(corpse);
	g_clear_object(&self->corpse);
	self->corpse = corpse;
}

/*
 * on_damaged:
 * A hit makes the enemy hostile towards its attacker (the AI targets
 * it) and, unless it is attacking, plays the hurt animation.
 */
static void
on_damaged(
	LfEntity       *entity,
	gint            amount,
	LfDamageSource  source,
	LfEntity       *attacker,
	gpointer        user_data
){
	LfEnemy *self;
	LfMobileState state;

	(void)amount;
	(void)source;
	(void)user_data;
	self = LF_ENEMY(entity);
	if (lf_entity_is_dead(entity))
		return;
	if (attacker != NULL && attacker != entity) {
		if (LF_IS_PLAYER(attacker))
			self->hostile = TRUE;
		/* DFU MakeEnemyHostileToAttacker (enemy AI lane) */
		if (self->ai != NULL)
			lf_enemy_ai_react_to_attacker(self->ai, attacker);
	}
	/* a bare enemy (g_object_new, tests) has neither AI nor sprite */
	if (self->billboard == NULL)
		return;
	state = lf_mobile_billboard_get_state(self->billboard);
	if (state != LF_MOBILE_STATE_PRIMARY_ATTACK && state != LF_MOBILE_STATE_RANGED_ATTACK1 &&
	    state != LF_MOBILE_STATE_RANGED_ATTACK2 && state != LF_MOBILE_STATE_SEDUCER_TRANSFORM1 &&
	    state != LF_MOBILE_STATE_SEDUCER_TRANSFORM2)
		lf_mobile_billboard_set_state(self->billboard, LF_MOBILE_STATE_HURT, 0);
}

/*
 * lf_enemy_new:
 * DFU EnemyEntity.SetEnemyCareer (without equipment, spells and loot:
 * the loot generator rolls the corpse's contents, spells arrive in M5).
 */
LfEnemy *
lf_enemy_new(
	LfEnemyCatalog  *catalog,
	gint             mobile_id,
	LfMobileGender   gender,
	gint             player_level,
	LfRandom        *random,
	GError         **error
){
	const LfMobileEnemy *definition;
	LfEnemy *self;
	LfEntity *entity;
	LfEntityKind kind;
	LfCareer *career;
	const gchar *name;
	g_autofree gchar *fallback = NULL;
	gint level;
	gint health;
	guint i;

	g_return_val_if_fail(LF_IS_ENEMY_CATALOG(catalog), NULL);
	g_return_val_if_fail(LF_IS_RANDOM(random), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	definition = lf_enemy_catalog_lookup(catalog, mobile_id);
	if (definition == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no enemy with mobile id %d", mobile_id);
		return NULL;
	}
	/* DFU IsClassEnemyId: mods' ids 256 .. 383 are monsters again */
	kind = lf_mobile_enemy_id_is_class(mobile_id) ? LF_ENTITY_KIND_CLASS : LF_ENTITY_KIND_MONSTER;

	/* --- gender: fixed, given, or picked for humanoids --- */
	if (definition->gender != LF_MOBILE_GENDER_UNSPECIFIED)
		gender = definition->gender;
	else if (definition->affinity != LF_MOBILE_AFFINITY_HUMAN)
		gender = LF_MOBILE_GENDER_UNSPECIFIED;
	else if (gender == LF_MOBILE_GENDER_UNSPECIFIED)
		gender = lf_random_range(random, 0, 2) == 0 ? LF_MOBILE_GENDER_MALE : LF_MOBILE_GENDER_FEMALE;

	self = (LfEnemy *)g_object_new(LF_TYPE_ENEMY, "kind", kind, "gender", gender, NULL);
	entity = LF_ENTITY(self);
	self->mobile_id = mobile_id;
	self->definition = lf_mobile_enemy_copy(definition);
	self->hostile = !definition->passive;
	lf_entity_set_team(entity, definition->team);

	/* --- career and name (from the user's data) --- */
	career = lf_enemy_catalog_get_career(catalog, mobile_id);
	lf_entity_set_career(entity, career);
	name = lf_enemy_catalog_get_name(catalog, mobile_id);
	if (name == NULL) {
		fallback = g_strdup_printf("Enemy %d", mobile_id);
		name = fallback;
	}
	lf_entity_set_name(entity, name);
	self->kind_name = g_strdup(name);

	/* --- level, health, armor --- */
	if (kind == LF_ENTITY_KIND_MONSTER) {
		level = MAX(definition->level, 1);
		health = lf_random_range(random, definition->min_health, definition->max_health + 1);
		for (i = 0; i < LF_BODY_PART_COUNT; i++)
			lf_entity_set_armor_value(entity, (LfBodyPart)i, definition->armor_value * 5);
	} else {
		level = MAX(player_level, 1);
		if (mobile_id == LF_ENEMY_CITY_WATCH_ID)
			level += lf_random_range(random, 3, 7);
		health = lf_formulas_roll_enemy_class_max_health(level,
		                                                  career != NULL ? career->hit_points_per_level : 0,
		                                                  random);
		if (health < 1)
			health = LF_ENEMY_BASE_CLASS_HEALTH;
	}
	lf_entity_set_level(entity, level);
	lf_entity_set_max_health(entity, MAX(health, 1));
	lf_entity_apply_career(entity);

	/* --- brain and sprite --- */
	self->ai = lf_enemy_ai_new(self);
	self->billboard = lf_mobile_billboard_new(definition, gender);
	g_signal_connect(self, "damaged", G_CALLBACK(on_damaged), NULL);
	return self;
}

/* =========================================================================
 * M11 (U11.2): elite and champion foes, Meaner Monsters
 * ========================================================================= */

LfFoeRank
lf_enemy_get_rank(LfEnemy *self)
{
	g_return_val_if_fail(LF_IS_ENEMY(self), LF_FOE_RANK_PLAIN);

	return self->rank;
}

guint
lf_enemy_get_affixes(LfEnemy *self)
{
	g_return_val_if_fail(LF_IS_ENEMY(self), 0);

	return self->affixes;
}

gboolean
lf_enemy_has_affix(
	LfEnemy    *self,
	LfFoeAffix  affix
){
	g_return_val_if_fail(LF_IS_ENEMY(self), FALSE);

	return (guint)affix < LF_FOE_AFFIX_COUNT && (self->affixes & (1u << (guint)affix)) != 0;
}

gdouble
lf_enemy_get_damage_scale(LfEnemy *self)
{
	g_return_val_if_fail(LF_IS_ENEMY(self), 1.0);

	return self->damage_scale;
}

const gchar *
lf_enemy_get_kind_name(LfEnemy *self)
{
	g_return_val_if_fail(LF_IS_ENEMY(self), NULL);

	return self->kind_name != NULL ? self->kind_name : lf_entity_get_name(LF_ENTITY(self));
}

/* the rank's fields only: #LfFoes scales health, names and draws it */
void
lf_enemy_set_rank(
	LfEnemy   *self,
	LfFoeRank  rank,
	guint      affixes,
	gdouble    damage_scale
){
	g_return_if_fail(LF_IS_ENEMY(self));

	self->rank = rank;
	self->affixes = rank == LF_FOE_RANK_CHAMPION ? (affixes & LF_FOE_AFFIX_MASK_ALL) : 0;
	self->damage_scale = (isfinite(damage_scale) && damage_scale > 0.0) ? CLAMP(damage_scale, 0.01, 100.0)
	                                                                    : 1.0;
}

gboolean
lf_enemy_is_meaner(LfEnemy *self)
{
	g_return_val_if_fail(LF_IS_ENEMY(self), FALSE);

	return self->meaner;
}

/*
 * lf_enemy_apply_meaner_monsters:
 * The mod's row over the enemy's own definition, then what
 * lf_enemy_new() derived from it again: a monster's level, a health roll
 * in the new range, the armour; the sprite's scale.
 */
gboolean
lf_enemy_apply_meaner_monsters(
	LfEnemy  *self,
	LfRandom *random
){
	LfEntity *entity;
	gint health;
	guint i;

	g_return_val_if_fail(LF_IS_ENEMY(self), FALSE);
	g_return_val_if_fail(LF_IS_RANDOM(random), FALSE);

	if (self->meaner || self->definition == NULL ||
	    lf_mobile_enemy_id_is_class(self->mobile_id) ||
	    !lf_foe_meaner_monsters_apply(self->definition))
		return FALSE;
	self->meaner = TRUE;
	entity = LF_ENTITY(self);
	lf_entity_set_level(entity, MAX(self->definition->level, 1));
	health = lf_random_range(random, self->definition->min_health, self->definition->max_health + 1);
	lf_entity_set_max_health(entity, MAX(health, 1));
	lf_entity_set_health(entity, MAX(health, 1));
	for (i = 0; i < LF_BODY_PART_COUNT; i++)
		lf_entity_set_armor_value(entity, (LfBodyPart)i, self->definition->armor_value * 5);
	if (self->billboard != NULL)
		lf_mobile_billboard_set_scale(self->billboard,
		                              lf_mobile_billboard_get_scale(self->billboard) *
		                              lf_foe_meaner_monsters_get_scale(self->mobile_id));
	return TRUE;
}

guint64
lf_enemy_get_summoner(LfEnemy *self)
{
	g_return_val_if_fail(LF_IS_ENEMY(self), 0);

	return self->summoner;
}

void
lf_enemy_set_summoner(
	LfEnemy *self,
	guint64  load_id
){
	g_return_if_fail(LF_IS_ENEMY(self));

	self->summoner = load_id;
}

gdouble
lf_enemy_get_power_clock(
	LfEnemy *self,
	guint    slot
){
	g_return_val_if_fail(LF_IS_ENEMY(self), 0.0);

	return slot < LF_ENEMY_CLOCK_COUNT ? self->power_clocks[slot] : 0.0;
}

void
lf_enemy_set_power_clock(
	LfEnemy *self,
	guint    slot,
	gdouble  value
){
	g_return_if_fail(LF_IS_ENEMY(self));

	if (slot >= LF_ENEMY_CLOCK_COUNT || !isfinite(value) || value < 0.0)
		return;
	self->power_clocks[slot] = value;
	self->powers_started = TRUE;
}

gboolean
lf_enemy_get_powers_started(LfEnemy *self)
{
	g_return_val_if_fail(LF_IS_ENEMY(self), FALSE);

	return self->powers_started;
}
