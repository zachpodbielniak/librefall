/*
 * lf-effects-special.c - the special effects
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U5.2c (m5-effects-c).  Ports of Daggerfall Unity's
 * Game/MagicAndEffects/Effects/Special (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity): AzurasStarEffect,
 * LycanthropyEffect, MaceOfMolagBalEffect, MasqueOfClavicusEffect,
 * MehrunesRazorEffect, OghmaInfiniumEffect, PassiveSpecialsEffect,
 * RacialOverrideEffect (a private abstract type), RingOfNamiraEffect,
 * SanguineRoseEffect, SkullOfCorruptionEffect, VampirismEffect and
 * WabbajackEffect; the lycanthropy and vampirism queries of lf-effects.h
 * (EntityEffectManager.LycanthropyType, IsTransformedLycanthrope,
 * EndVampirism, EndLycanthropy); and the helpers of
 * lf-effects-c-private.h that read the game around an effect
 * (PlayerEnterExit's sunlight and holy places, PlayerGPS's nearby
 * objects, DaggerfallUnityItem.LowerCondition).
 *
 * Effects reach the world through their manager's session; the artifact
 * payloads run on registry templates (as DFU's do) and use the entities
 * they are handed.  The curses keep their state in the effect's save
 * data; what needs systems of later milestones (reputation and reactions,
 * vampire and lycanthrope quests, the paper doll and head images, the
 * crime system) is kept as state and documented in docs/magic/special.org.
 */

#include "librefall.h"
#include "magic/effects/lf-effects-c-private.h"
#include "magic/effects/lf-effects-b-private.h"
#include "magic/effects/lf-effects-special-private.h"
#include "entity/lf-entity-private.h"

#include <string.h>

/* DFU DaggerfallDateTime */
#define MINUTES_PER_DAY       (1440u)
#define DAYS_PER_MONTH        (30u)
#define DUSK_HOUR             (18)

/* DFU DFCareer flags */
#define REGEN_IN_LIGHT        (1u)
#define REGEN_IN_DARKNESS     (2u)
#define REGEN_IN_WATER        (4u)
#define REGEN_ALWAYS          (8u)
#define MAGERY_UNABLE         (1u)
#define MAGERY_REDUCED        (2u)

/* DFU FactionFile.FactionIDs.Fighter_Trainers */
#define FACTION_FIGHTER_TRAINERS (849)

/* DFU FactionFile.SocialGroups 0 .. 10 */
#define SOCIAL_GROUP_COUNT    (11)

/* ------------------------------------------------------------------ */
/* the session around an effect                                         */

static LfSession *attached_session = NULL;   /* weak */

void
lf_effects_c_set_attached_session(LfSession *session)
{
	g_set_weak_pointer(&attached_session, session);
}

LfSession *
lf_effects_c_get_session(LfEffectManager *manager)
{
	LfSession *session;

	session = manager != NULL ? lf_effect_manager_get_session(manager) : NULL;
	return session != NULL ? session : attached_session;
}

static LfWorldTime *
get_clock(LfEffectManager *manager)
{
	LfSession *session;

	session = lf_effects_c_get_session(manager);
	return session != NULL ? lf_session_get_world_time(session) : NULL;
}

guint32
lf_effects_c_classic_minute(LfEffectManager *manager)
{
	LfWorldTime *clock;

	clock = get_clock(manager);
	return clock != NULL ? lf_world_time_to_classic(clock) : 0;
}

guint
lf_effects_c_magic_rounds(LfEffectManager *manager)
{
	LfSession *session;
	LfMagic *magic;

	session = lf_effects_c_get_session(manager);
	magic = session != NULL ? lf_session_get_magic(session) : NULL;
	return magic != NULL ? lf_magic_get_rounds(magic) : 0;
}

static LfSpace
get_space(LfEffectManager *manager)
{
	LfSession *session;
	LfWorld *world;

	session = lf_effects_c_get_session(manager);
	world = session != NULL ? lf_session_get_world(session) : NULL;
	return world != NULL ? lf_world_get_space(world) : LF_SPACE_NONE;
}

gboolean
lf_effects_c_is_inside(LfEffectManager *manager)
{
	LfSpace space;

	space = get_space(manager);
	return space == LF_SPACE_DUNGEON || space == LF_SPACE_INTERIOR;
}

gboolean
lf_effects_c_in_dungeon(LfEffectManager *manager)
{
	return get_space(manager) == LF_SPACE_DUNGEON;
}

gboolean
lf_effects_c_is_night(LfEffectManager *manager)
{
	LfWorldTime *clock;

	clock = get_clock(manager);
	return clock != NULL && lf_world_time_is_night(clock);
}

/* DFU: IsDay && !IsPlayerInside (prisons arrive with the crime system) */
gboolean
lf_effects_c_in_sunlight(LfEffectManager *manager)
{
	LfWorldTime *clock;

	clock = get_clock(manager);
	return clock != NULL && lf_world_time_is_day(clock) && get_space(manager) == LF_SPACE_EXTERIOR;
}

/*
 * building_faction:
 * The owning faction of the building @key of the current location from
 * its RMB block (as LfMusic reads it), -1 when unreadable.  The last
 * answer is cached by the world's space key: the block is decoded once
 * per visit.
 */
static gint
building_faction(
	LfWorld       *world,
	LfBuildingKey *key
){
	static gchar *cached_key = NULL;
	static gint cached_faction = -1;
	g_autofree gchar *space_key = NULL;
	g_autoptr(LfRmbBlock) block = NULL;
	LfLocation *location;
	LfBlocksFile *blocks;
	const LfRmbBuildingData *data;
	const gchar *raw;
	const gchar *name;
	guint index;
	guint count;

	space_key = lf_world_get_space_key(world);
	if (cached_key != NULL && g_strcmp0(cached_key, space_key) == 0)
		return cached_faction;

	location = lf_world_get_location(world);
	blocks = lf_world_get_blocks(world);
	if (location == NULL || blocks == NULL)
		return -1;
	raw = lf_location_get_block_name(location, key->block_x, key->block_y);
	name = raw != NULL ? lf_blocks_file_check_name(blocks, raw) : NULL;
	if (name == NULL || !lf_blocks_file_find_block(blocks, name, &index))
		return -1;
	block = lf_blocks_file_get_rmb(blocks, index, NULL);
	if (block == NULL)
		return -1;
	data = lf_rmb_block_get_building_data(block, &count);
	if (data == NULL || key->record >= count)
		return -1;

	g_free(cached_key);
	cached_key = g_steal_pointer(&space_key);
	cached_faction = (gint)data[key->record].faction_id;
	return cached_faction;
}

gboolean
lf_effects_c_in_holy_place(LfEffectManager *manager)
{
	LfSession *session;
	LfWorld *world;
	LfBuildingKey key;
	gint building_type;

	session = lf_effects_c_get_session(manager);
	world = session != NULL ? lf_session_get_world(session) : NULL;
	if (world == NULL || !lf_world_get_interior(world, &key, &building_type))
		return FALSE;
	if (building_type == LF_BUILDING_TYPE_TEMPLE)
		return TRUE;
	return building_faction(world, &key) == FACTION_FIGHTER_TRAINERS;
}

gboolean
lf_effects_c_moon_phase(
	LfEffectManager *manager,
	LfLunarPhase     phase
){
	LfWorldTime *clock;
	LfLunarPhase masser;
	LfLunarPhase secunda;

	clock = get_clock(manager);
	if (clock == NULL)
		return FALSE;
	masser = lf_world_time_get_lunar_phase(clock, TRUE);
	secunda = lf_world_time_get_lunar_phase(clock, FALSE);
	if (phase == LF_LUNAR_PHASE_HALF_WAX || phase == LF_LUNAR_PHASE_HALF_WANE)
		return masser == LF_LUNAR_PHASE_HALF_WAX || masser == LF_LUNAR_PHASE_HALF_WANE ||
		       secunda == LF_LUNAR_PHASE_HALF_WAX || secunda == LF_LUNAR_PHASE_HALF_WANE;
	return masser == phase || secunda == phase;
}

LfMobileAffinity
lf_effects_c_affinity(LfEntity *entity)
{
	const LfMobileEnemy *definition;

	if (entity == NULL || !LF_IS_ENEMY(entity))
		return LF_MOBILE_AFFINITY_NONE;
	definition = lf_enemy_get_definition(LF_ENEMY(entity));
	return definition != NULL ? definition->affinity : LF_MOBILE_AFFINITY_NONE;
}

/* @entity passes every bit of @filter (DFU NearbyObjectFlags) */
static gboolean
nearby_matches(
	LfEntity *entity,
	guint     filter
){
	LfMobileAffinity affinity;

	affinity = lf_effects_c_affinity(entity);
	if ((filter & LF_EFFECTS_C_NEARBY_UNDEAD) != 0 && affinity != LF_MOBILE_AFFINITY_UNDEAD)
		return FALSE;
	if ((filter & LF_EFFECTS_C_NEARBY_DAEDRA) != 0 && affinity != LF_MOBILE_AFFINITY_DAEDRA)
		return FALSE;
	if ((filter & LF_EFFECTS_C_NEARBY_ANIMAL) != 0 && affinity != LF_MOBILE_AFFINITY_ANIMAL)
		return FALSE;
	if ((filter & LF_EFFECTS_C_NEARBY_HUMANOID) != 0 && affinity != LF_MOBILE_AFFINITY_HUMAN &&
	    lf_entity_get_kind(entity) != LF_ENTITY_KIND_CLASS)
		return FALSE;
	return TRUE;
}

GPtrArray *
lf_effects_c_nearby(
	LfEffectManager *manager,
	gfloat           radius,
	guint            filter
){
	GPtrArray *result;
	LfSession *session;
	LfEntityManager *entities;
	LfEntity *host;
	gfloat origin[3];
	guint i;

	result = g_ptr_array_new();
	host = manager != NULL ? lf_effect_manager_get_entity(manager) : NULL;
	session = lf_effects_c_get_session(manager);
	entities = session != NULL ? lf_session_get_entities(session) : NULL;
	if (host == NULL || entities == NULL)
		return result;
	lf_entity_get_position(host, origin);
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity;
		gfloat position[3];

		entity = lf_entity_manager_get_entity(entities, i);
		if (entity == host || lf_entity_is_dead(entity) || !LF_IS_ENEMY(entity))
			continue;
		lf_entity_get_position(entity, position);
		if (lf_entity_distance(origin, position) > radius)
			continue;
		if (nearby_matches(entity, filter))
			g_ptr_array_add(result, entity);
	}
	return result;
}

/* --- items --- */

void
lf_effects_c_lower_condition(
	LfItem   *item,
	gint      amount,
	LfEntity *owner
){
	g_autoptr(LfItem) keep = NULL;
	gint condition;

	g_return_if_fail(LF_IS_ITEM(item));

	if (amount <= 0)
		return;
	condition = lf_item_get_condition(item) - amount;
	lf_item_set_condition(item, condition);
	if (condition > 0 || owner == NULL)
		return;

	/* DFU ItemBreak: the breaks payloads, then the item is gone */
	keep = (LfItem *)g_object_ref(item);
	if (!lf_item_collection_contains(lf_entity_get_items(owner), item))
		return;
	lf_enchant_do_payloads(lf_entity_get_effects(owner), LF_PAYLOAD_FLAGS_BREAKS, item,
	                       lf_entity_get_items(owner), NULL, 0);
	lf_equip_table_force_unequip(lf_entity_get_equipment(owner), item);
	lf_item_collection_remove(lf_entity_get_items(owner), item);
}

LfLiveBundle *
lf_effects_c_assign_classic_spell(
	LfEffectManager *target_manager,
	gint             spell_id,
	LfBundleType     bundle_type,
	LfEntity        *caster,
	LfItem          *from_item,
	LfItem          *by_item,
	guint            runtime_flags,
	guint            flags
){
	g_autoptr(LfEffectBundleSettings) settings = NULL;
	g_autoptr(LfEffectBundle) bundle = NULL;
	g_autoptr(GError) error = NULL;
	LfEffectRegistry *registry;
	const LfSpellRecord *record;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(target_manager), NULL);

	registry = lf_effect_manager_get_registry(target_manager);
	record = lf_effect_registry_get_classic_spell(registry, spell_id);
	if (record == NULL)
		return NULL;
	settings = lf_effect_registry_spell_to_bundle_settings(registry, record, bundle_type, &error);
	if (settings == NULL) {
		g_debug("magic: spell %d: %s", spell_id, error->message);
		return NULL;
	}
	settings->runtime_flags |= runtime_flags;
	bundle = lf_effect_bundle_new(settings, caster);
	lf_effect_bundle_set_from_equipped_item(bundle, from_item);
	lf_effect_bundle_set_cast_by_item(bundle, by_item);
	return lf_effect_manager_assign_bundle(target_manager, bundle, flags);
}

/* --- tables --- */

gint
lf_effects_c_table_int(
	const gchar *table,
	const gchar *path,
	gint         fallback
){
	gint64 value;

	if (!lf_tables_lookup_int(lf_tables_get_default(), table, path, &value))
		return fallback;
	return (gint)value;
}

gdouble
lf_effects_c_table_double(
	const gchar *table,
	const gchar *path,
	gdouble      fallback
){
	gdouble value;

	if (!lf_tables_lookup_double(lf_tables_get_default(), table, path, &value))
		return fallback;
	return value;
}

GArray *
lf_effects_c_table_ints(
	const gchar *table,
	const gchar *path
){
	g_autoptr(GVariant) node = NULL;
	GArray *values;
	gsize i;

	values = g_array_new(FALSE, FALSE, sizeof(gint));
	node = lf_tables_lookup(lf_tables_get_default(), table, path);
	if (node == NULL || !g_variant_is_of_type(node, G_VARIANT_TYPE("av")))
		return values;
	for (i = 0; i < g_variant_n_children(node); i++) {
		g_autoptr(GVariant) boxed = NULL;
		g_autoptr(GVariant) value = NULL;
		gint number;

		boxed = g_variant_get_child_value(node, i);
		value = g_variant_get_variant(boxed);
		if (!g_variant_is_of_type(value, G_VARIANT_TYPE_INT64))
			continue;
		number = (gint)g_variant_get_int64(value);
		g_array_append_val(values, number);
	}
	return values;
}

/* --- artifacts --- */

/* DFU ArtifactsSubTypes names of the artifacts with an effect of their own */
static const gchar *const artifact_keys[LF_EFFECTS_C_ARTIFACT_COUNT] = {
	LF_EFFECT_KEY_MASQUE_OF_CLAVICUS,   /* 0 */
	LF_EFFECT_KEY_MEHRUNES_RAZOR,       /* 1 */
	LF_EFFECT_KEY_MACE_OF_MOLAG_BAL,    /* 2 */
	NULL,                               /* 3 Hircine's Ring: lycanthropy reads it */
	LF_EFFECT_KEY_SANGUINE_ROSE,        /* 4 */
	LF_EFFECT_KEY_OGHMA_INFINIUM,       /* 5 */
	LF_EFFECT_KEY_WABBAJACK,            /* 6 */
	LF_EFFECT_KEY_RING_OF_NAMIRA,       /* 7 */
	LF_EFFECT_KEY_SKULL_OF_CORRUPTION,  /* 8 */
	LF_EFFECT_KEY_AZURAS_STAR,          /* 9 */
	NULL, NULL, NULL, NULL, NULL, NULL, /* 10 .. 15: classic enchantments only */
	NULL, NULL, NULL, NULL, NULL, NULL, /* 16 .. 21 */
	NULL                                /* 22 */
};

const gchar *
lf_effects_c_artifact_key(gint subtype)
{
	if (subtype < 0 || subtype >= LF_EFFECTS_C_ARTIFACT_COUNT)
		return NULL;
	return artifact_keys[subtype];
}

/* the artifact's subtype of an artifact effect key, -1 for none */
static gint
artifact_subtype(const gchar *key)
{
	gint i;

	for (i = 0; i < LF_EFFECTS_C_ARTIFACT_COUNT; i++) {
		if (artifact_keys[i] != NULL && g_strcmp0(artifact_keys[i], key) == 0)
			return i;
	}
	return -1;
}

/* @item carries the special artifact enchantment @subtype */
static gboolean
item_has_artifact_power(
	LfItem *item,
	gint    subtype
){
	guint i;

	if (item == NULL)
		return FALSE;
	for (i = 0; i < lf_item_get_enchantment_count(item); i++) {
		gint type;
		gint param;

		if (lf_item_get_enchantment(item, i, &type, &param) &&
		    type == LF_ENCHANTMENT_TYPE_SPECIAL_ARTIFACT_EFFECT && param == subtype)
			return TRUE;
	}
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* shared parts of the special effects                                  */

/* DFU SetProperties of the specials: the key, no icon, the payloads */
static void
special_props(
	LfEffect    *effect,
	const gchar *key,
	guint        payload_flags
){
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(effect);
	lf_effect_properties_set_key(props, key);
	props->show_spell_icon = FALSE;
	props->payload_flags = payload_flags;
}

/*
 * artifact_enchantment_settings:
 * The special artifact enchantment an artifact effect stands for (classic
 * type 26, parameter the DFU ArtifactsSubTypes number): MAGIC.DEF's
 * artifacts carry it, and lf_effect_find_enchantment_settings() maps an
 * item's enchantment to the effect through it.  The artifact effects are
 * not offered at the item maker (no station).
 */
static GPtrArray *
artifact_enchantment_settings(LfEffect *effect)
{
	GPtrArray *settings;
	gint subtype;

	settings = g_ptr_array_new_with_free_func((GDestroyNotify)lf_enchantment_settings_free);
	subtype = artifact_subtype(lf_effect_get_key(effect));
	if (subtype >= 0)
		g_ptr_array_add(settings, lf_enchantment_settings_new(lf_effect_get_key(effect),
		                                                      LF_ENCHANTMENT_TYPE_SPECIAL_ARTIFACT_EFFECT,
		                                                      subtype));
	return settings;
}

/* lf_session_post_message() to the player through @manager or the session */
static void
post_message(
	LfEffectManager *manager,
	const gchar     *text
){
	LfSession *session;

	if (manager != NULL) {
		lf_effect_manager_post_message(manager, text);
		return;
	}
	session = lf_effects_c_get_session(NULL);
	if (session != NULL)
		lf_session_post_message(session, text);
}

/* a point @distance metres in front of @entity at its feet */
static void
point_in_front(
	LfEntity *entity,
	gfloat    distance,
	gfloat   *out
){
	gfloat fx;
	gfloat fz;

	lf_entity_get_position(entity, out);
	lf_entity_yaw_forward(lf_entity_get_yaw(entity), &fx, &fz);
	out[0] += fx * distance;
	out[2] += fz * distance;
}

/*
 * spawn_ally:
 * DFU GameObjectHelper.CreateFoeSpawner(foeType, 1, alliedToPlayer): one
 * enemy @mobile_id beside @near, on the player's team when @allied.
 * (transfer none) (nullable)
 */
static LfEnemy *
spawn_foe(
	LfEffectManager *manager,
	LfEntity        *near,
	gint             mobile_id,
	gboolean         allied
){
	g_autoptr(GError) error = NULL;
	LfSession *session;
	LfEntityManager *entities;
	LfEnemy *enemy;
	gfloat feet[3];

	session = lf_effects_c_get_session(manager);
	entities = session != NULL ? lf_session_get_entities(session) : NULL;
	if (entities == NULL || near == NULL)
		return NULL;
	point_in_front(near, 2.0f, feet);
	enemy = lf_entity_manager_spawn_enemy(entities, mobile_id, feet, &error);
	if (enemy == NULL) {
		g_debug("magic: cannot spawn mobile %d: %s", mobile_id, error->message);
		return NULL;
	}
	if (allied) {
		lf_entity_set_team(LF_ENTITY(enemy), LF_MOBILE_TEAM_PLAYER_ALLY);
		lf_enemy_set_hostile(enemy, FALSE);
	}
	return enemy;
}

/* forced rounds: effects that manage their own lifetime (DFU RoundsRemaining) */
static void
set_forced_rounds(
	LfEffect *effect,
	gint     *forced,
	gint      rounds
){
	*forced = rounds;
	lf_effect_set_rounds_remaining(effect, rounds);
}

/* ------------------------------------------------------------------ */
/* Azura's Star (DFU AzurasStarEffect)                                  */

#define LF_TYPE_AZURAS_STAR_EFFECT (lf_azuras_star_effect_get_type())
G_DECLARE_FINAL_TYPE(LfAzurasStarEffect, lf_azuras_star_effect, LF, AZURAS_STAR_EFFECT, LfEffect)

struct _LfAzurasStarEffect {
	LfEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(LfAzurasStarEffect, lf_azuras_star_effect, LF_TYPE_EFFECT)

/*
 * used: an empty star says so, a full one lets its soul go.  DFU raises
 * IsAzurasStarEquipped while held; librefall's soul trap asks
 * lf_effects_c_azuras_star_equipped() instead.
 */
static gboolean
azuras_star_payload(
	LfEffect                 *effect,
	LfPayloadFlags            context,
	const LfEnchantmentParam *param,
	LfEntity                 *source,
	LfEntity                 *target,
	LfItem                   *item,
	gint                      source_damage,
	LfPayloadResult          *result
){
	LfEffectManager *manager;

	(void)effect;
	(void)param;
	(void)target;
	(void)source_damage;
	(void)result;
	if (item == NULL || context != LF_PAYLOAD_FLAGS_USED)
		return FALSE;
	manager = source != NULL ? lf_entity_get_effects(source) : NULL;
	if (lf_item_get_trapped_soul(item) >= 0) {
		lf_item_set_trapped_soul(item, -1);
		post_message(manager, LF_EFFECTS_C_MSG_SOUL_RELEASED);
	} else {
		post_message(manager, LF_EFFECTS_C_MSG_NO_SOUL);
	}
	return TRUE;
}

/*
 * held: monsters slain while the star is worn go into it, which U5.2b's
 * damage hook does (lf_effects_b_soul_trap_on_death()); make sure the
 * hook is connected
 */
static void
azuras_star_start(
	LfEffect        *effect,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LF_EFFECT_CLASS(lf_azuras_star_effect_parent_class)->start(effect, manager, caster);
	lf_effects_b_ensure_damage_hook(effect);
}

static void
azuras_star_resume(
	LfEffect        *effect,
	GVariant        *state,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LF_EFFECT_CLASS(lf_azuras_star_effect_parent_class)->resume(effect, state, manager, caster);
	lf_effects_b_ensure_damage_hook(effect);
}

static void
lf_azuras_star_effect_class_init(LfAzurasStarEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->start = azuras_star_start;
	LF_EFFECT_CLASS(klass)->resume = azuras_star_resume;
	LF_EFFECT_CLASS(klass)->enchantment_payload = azuras_star_payload;
	LF_EFFECT_CLASS(klass)->get_enchantment_settings = artifact_enchantment_settings;
}

static void
lf_azuras_star_effect_init(LfAzurasStarEffect *self)
{
	special_props(LF_EFFECT(self), LF_EFFECT_KEY_AZURAS_STAR,
	              LF_PAYLOAD_FLAGS_HELD | LF_PAYLOAD_FLAGS_USED);
}

gboolean
lf_effects_c_azuras_star_equipped(LfEffectManager *manager)
{
	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), FALSE);

	return lf_effect_manager_has_effect(manager, LF_EFFECT_KEY_AZURAS_STAR);
}

/* ------------------------------------------------------------------ */
/* Mace of Molag Bal (DFU MaceOfMolagBalEffect)                         */

#define MACE_MAX_INCREASE_ROUNDS (12u)

#define LF_TYPE_MACE_EFFECT (lf_mace_effect_get_type())
G_DECLARE_FINAL_TYPE(LfMaceEffect, lf_mace_effect, LF, MACE_EFFECT, LfIncumbentEffect)

struct _LfMaceEffect {
	LfIncumbentEffect parent_instance;

	guint32 last_strike;          /* classic minute */
	gint    max_magicka_increase; /* spell points above the maximum */
};

G_DEFINE_FINAL_TYPE(LfMaceEffect, lf_mace_effect, LF_TYPE_INCUMBENT_EFFECT)

static gboolean
mace_is_like_kind(
	LfIncumbentEffect *self,
	LfIncumbentEffect *other
){
	(void)self;
	return LF_IS_MACE_EFFECT(other);
}

static void
mace_add_state(
	LfIncumbentEffect *self,
	LfIncumbentEffect *incumbent
){
	(void)self;
	(void)incumbent;
}

static void
mace_constant(LfEffect *effect)
{
	LfEffectManager *manager;

	manager = lf_effect_get_manager(effect);
	if (manager != NULL)
		lf_effect_manager_change_modifier(manager, LF_EFFECT_MODIFIER_MAX_MAGICKA,
		                                  LF_MACE_EFFECT(effect)->max_magicka_increase);
}

/* the bonuses fade 12 game minutes after the last strike */
static void
mace_magic_round(LfEffect *effect)
{
	LfMaceEffect *self;

	LF_EFFECT_CLASS(lf_mace_effect_parent_class)->magic_round(effect);
	self = LF_MACE_EFFECT(effect);
	if (lf_effects_c_classic_minute(lf_effect_get_manager(effect)) >
	    self->last_strike + MACE_MAX_INCREASE_ROUNDS) {
		self->max_magicka_increase = 0;
		lf_effect_set_stat_max_mod(effect, LF_ATTRIBUTE_STRENGTH, 0);
		lf_effect_set_stat_mod(effect, LF_ATTRIBUTE_STRENGTH, 0);
	}
}

/*
 * drain_target_strength:
 * DFU DrainTargetStrength: the target's Drain Strength incumbent grows by
 * @amount.  Destruction's drain (U5.2a) adds a new instance's magnitude
 * to its incumbent, so a caster-less, caster-only bundle of exactly
 * @amount is assigned (saving throws bypassed: the target already had
 * its chance).  Without the drain effect in the registry nothing happens.
 */
static void
drain_target_strength(
	LfEntity *target,
	gint      amount
){
	g_autoptr(LfEffectBundleSettings) settings = NULL;
	g_autoptr(LfEffectBundle) bundle = NULL;
	LfEffectManager *manager;
	LfEffectSettings drain;

	manager = lf_entity_get_effects(target);
	if (!lf_effect_registry_has_key(lf_effect_manager_get_registry(manager), "Drain-Strength"))
		return;
	lf_effect_settings_init_default(&drain);
	lf_effect_settings_set_magnitude(&drain, amount, amount, 0, 0, 1);
	settings = lf_effect_bundle_settings_new(LF_BUNDLE_TYPE_SPELL, LF_EFFECT_TARGET_CASTER,
	                                         LF_EFFECT_ELEMENT_MAGIC);
	lf_effect_bundle_settings_add_effect(settings, "Drain-Strength", &drain);
	bundle = lf_effect_bundle_new(settings, NULL);
	lf_effect_manager_assign_bundle(manager, bundle,
	                                LF_ASSIGN_FLAGS_BYPASS_SAVING_THROWS | LF_ASSIGN_FLAGS_BYPASS_CHANCE);
}

/*
 * strikes: the victim saves versus magic, or loses spell points (to the
 * wielder, even above the maximum) or, without any, 1-6 Strength (the
 * wielder gains it as a buff).  The item loses as much condition as the
 * strike did damage.
 */
static gboolean
mace_payload(
	LfEffect                 *effect,
	LfPayloadFlags            context,
	const LfEnchantmentParam *param,
	LfEntity                 *source,
	LfEntity                 *target,
	LfItem                   *item,
	gint                      source_damage,
	LfPayloadResult          *result
){
	LfEffectManager *source_manager;
	LfMaceEffect *live;
	LfRandom *random;
	LfEffect *found;

	(void)effect;
	(void)param;
	if (context != LF_PAYLOAD_FLAGS_STRIKES || source == NULL || target == NULL || item == NULL ||
	    source_damage == 0)
		return FALSE;
	source_manager = lf_entity_get_effects(source);
	random = lf_effect_manager_get_random(source_manager);
	if (lf_magic_saving_throw(LF_RESIST_ELEMENT_MAGIC, LF_FORMULAS_EFFECT_FLAG(LF_RESISTANCE_MAGIC),
	                          target, 0, random) == 0)
		return FALSE;

	/* the live effect on the wielder (payloads run on the template) */
	found = lf_effect_manager_find_incumbent(source_manager, LF_EFFECT_KEY_MACE_OF_MOLAG_BAL);
	live = found != NULL ? LF_MACE_EFFECT(found) : NULL;
	if (live == NULL)
		g_debug("magic: Mace of Molag Bal: no live effect on the wielder");

	if (lf_entity_get_magicka(target) > 0) {
		gint drained;
		gint overflow;

		drained = MIN(lf_entity_get_magicka(target), source_damage);
		lf_entity_set_magicka(target, lf_entity_get_magicka(target) - drained);
		overflow = lf_entity_get_magicka(source) + drained - lf_entity_get_max_magicka(source);
		if (overflow > 0) {
			lf_effect_manager_change_modifier(source_manager, LF_EFFECT_MODIFIER_MAX_MAGICKA,
			                                  overflow);
			if (live != NULL)
				live->max_magicka_increase += overflow;
		}
		lf_entity_set_magicka(source, lf_entity_get_magicka(source) + drained);
	} else {
		gint strength;

		strength = lf_random_range(random, 1, 7);
		drain_target_strength(target, strength);
		if (live != NULL) {
			lf_effect_change_stat_max_mod(LF_EFFECT(live), LF_ATTRIBUTE_STRENGTH, strength);
			lf_effect_change_stat_mod(LF_EFFECT(live), LF_ATTRIBUTE_STRENGTH, strength);
		}
	}
	if (live != NULL)
		live->last_strike = lf_effects_c_classic_minute(source_manager);
	result->durability_loss = source_damage;
	return TRUE;
}

static GVariant *
mace_save_data(LfEffect *effect)
{
	LfMaceEffect *self;

	self = LF_MACE_EFFECT(effect);
	return g_variant_new("(ui)", self->last_strike, self->max_magicka_increase);
}

static gboolean
mace_restore_data(
	LfEffect  *effect,
	GVariant  *data,
	GError   **error
){
	LfMaceEffect *self;

	self = LF_MACE_EFFECT(effect);
	if (!g_variant_is_of_type(data, G_VARIANT_TYPE("(ui)"))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "mace data is not (ui)");
		return FALSE;
	}
	g_variant_get(data, "(ui)", &self->last_strike, &self->max_magicka_increase);
	return TRUE;
}

static void
lf_mace_effect_class_init(LfMaceEffectClass *klass)
{
	LfEffectClass *effect_class;

	effect_class = LF_EFFECT_CLASS(klass);
	effect_class->constant_effect = mace_constant;
	effect_class->magic_round = mace_magic_round;
	effect_class->enchantment_payload = mace_payload;
	effect_class->get_enchantment_settings = artifact_enchantment_settings;
	effect_class->save_data = mace_save_data;
	effect_class->restore_data = mace_restore_data;
	LF_INCUMBENT_EFFECT_CLASS(klass)->is_like_kind = mace_is_like_kind;
	LF_INCUMBENT_EFFECT_CLASS(klass)->add_state = mace_add_state;
}

static void
lf_mace_effect_init(LfMaceEffect *self)
{
	special_props(LF_EFFECT(self), LF_EFFECT_KEY_MACE_OF_MOLAG_BAL,
	              LF_PAYLOAD_FLAGS_STRIKES | LF_PAYLOAD_FLAGS_HELD);
}

/* ------------------------------------------------------------------ */
/* Masque of Clavicus (DFU MasqueOfClavicusEffect)                      */

#define LF_TYPE_MASQUE_EFFECT (lf_masque_effect_get_type())
G_DECLARE_FINAL_TYPE(LfMasqueEffect, lf_masque_effect, LF, MASQUE_EFFECT, LfEffect)

struct _LfMasqueEffect {
	LfEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(LfMasqueEffect, lf_masque_effect, LF_TYPE_EFFECT)

/*
 * DFU's MagicRound adds live Personality / 5 to the player's reaction
 * with every social group; librefall's reactions (M6) read the sum of
 * the live effects through lf_effects_c_reaction_mod(), which DFU's
 * per-round reaction mods amount to.  Its rounds never run out (an
 * equipped item's bundle).
 */
static void
masque_magic_round(LfEffect *effect)
{
	(void)effect;
}

static void
lf_masque_effect_class_init(LfMasqueEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->magic_round = masque_magic_round;
	LF_EFFECT_CLASS(klass)->get_enchantment_settings = artifact_enchantment_settings;
}

static void
lf_masque_effect_init(LfMasqueEffect *self)
{
	special_props(LF_EFFECT(self), LF_EFFECT_KEY_MASQUE_OF_CLAVICUS, LF_PAYLOAD_FLAGS_HELD);
}

/* ------------------------------------------------------------------ */
/* Mehrunes' Razor (DFU MehrunesRazorEffect)                            */

#define LF_TYPE_RAZOR_EFFECT (lf_razor_effect_get_type())
G_DECLARE_FINAL_TYPE(LfRazorEffect, lf_razor_effect, LF, RAZOR_EFFECT, LfEffect)

struct _LfRazorEffect {
	LfEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(LfRazorEffect, lf_razor_effect, LF_TYPE_EFFECT)

/* strikes: a victim that fails to save versus magic dies at once */
static gboolean
razor_payload(
	LfEffect                 *effect,
	LfPayloadFlags            context,
	const LfEnchantmentParam *param,
	LfEntity                 *source,
	LfEntity                 *target,
	LfItem                   *item,
	gint                      source_damage,
	LfPayloadResult          *result
){
	LfRandom *random;
	gint health;

	(void)effect;
	(void)param;
	(void)source_damage;
	if (context != LF_PAYLOAD_FLAGS_STRIKES || target == NULL || item == NULL)
		return FALSE;
	random = source != NULL ? lf_effect_manager_get_random(lf_entity_get_effects(source))
	                        : lf_effect_manager_get_random(lf_entity_get_effects(target));
	if (lf_magic_saving_throw(LF_RESIST_ELEMENT_MAGIC, LF_FORMULAS_EFFECT_FLAG(LF_RESISTANCE_MAGIC),
	                          target, 0, random) == 0)
		return FALSE;
	health = lf_entity_get_health(target);
	result->strikes_modulate_damage = health;
	result->durability_loss = health;
	return TRUE;
}

static void
lf_razor_effect_class_init(LfRazorEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->enchantment_payload = razor_payload;
	LF_EFFECT_CLASS(klass)->get_enchantment_settings = artifact_enchantment_settings;
}

static void
lf_razor_effect_init(LfRazorEffect *self)
{
	special_props(LF_EFFECT(self), LF_EFFECT_KEY_MEHRUNES_RAZOR, LF_PAYLOAD_FLAGS_STRIKES);
}

/* ------------------------------------------------------------------ */
/* Oghma Infinium (DFU OghmaInfiniumEffect)                             */

#define LF_TYPE_OGHMA_EFFECT (lf_oghma_effect_get_type())
G_DECLARE_FINAL_TYPE(LfOghmaEffect, lf_oghma_effect, LF, OGHMA_EFFECT, LfEffect)

struct _LfOghmaEffect {
	LfEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(LfOghmaEffect, lf_oghma_effect, LF_TYPE_EFFECT)

/*
 * used by the player: DFU starts an Oghma level up (bonus attribute
 * points without a new level) and the book is used up.  librefall marks
 * the player ("lf-oghma-level-up" object data, read by the character
 * sheet when it gains the Oghma level up) and the book goes.
 */
static gboolean
oghma_payload(
	LfEffect                 *effect,
	LfPayloadFlags            context,
	const LfEnchantmentParam *param,
	LfEntity                 *source,
	LfEntity                 *target,
	LfItem                   *item,
	gint                      source_damage,
	LfPayloadResult          *result
){
	(void)effect;
	(void)param;
	(void)target;
	(void)source_damage;
	if (context != LF_PAYLOAD_FLAGS_USED || source == NULL || !LF_IS_PLAYER(source) ||
	    item == NULL)
		return FALSE;
	g_object_set_data(G_OBJECT(source), "lf-oghma-level-up", GINT_TO_POINTER(1));
	result->remove_item = TRUE;
	return TRUE;
}

static void
lf_oghma_effect_class_init(LfOghmaEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->enchantment_payload = oghma_payload;
	LF_EFFECT_CLASS(klass)->get_enchantment_settings = artifact_enchantment_settings;
}

static void
lf_oghma_effect_init(LfOghmaEffect *self)
{
	special_props(LF_EFFECT(self), LF_EFFECT_KEY_OGHMA_INFINIUM, LF_PAYLOAD_FLAGS_USED);
}

/* ------------------------------------------------------------------ */
/* Passive Specials (DFU PassiveSpecialsEffect)                         */

#define PASSIVE_SUN_DAMAGE      (12)
#define PASSIVE_HOLY_DAMAGE     (12)
#define PASSIVE_REGENERATE      (1)
#define PASSIVE_PER_ROUNDS      (4u)

#define LF_TYPE_PASSIVE_SPECIALS_EFFECT (lf_passive_specials_effect_get_type())
G_DECLARE_FINAL_TYPE(LfPassiveSpecialsEffect, lf_passive_specials_effect, LF,
                     PASSIVE_SPECIALS_EFFECT, LfIncumbentEffect)

struct _LfPassiveSpecialsEffect {
	LfIncumbentEffect parent_instance;

	gint forced_rounds;
};

G_DEFINE_FINAL_TYPE(LfPassiveSpecialsEffect, lf_passive_specials_effect, LF_TYPE_INCUMBENT_EFFECT)

static gint
passive_remove_round(LfEffect *effect)
{
	LfPassiveSpecialsEffect *self;

	self = LF_PASSIVE_SPECIALS_EFFECT(effect);
	lf_effect_set_rounds_remaining(effect, self->forced_rounds);
	return self->forced_rounds;
}

static gboolean
passive_is_like_kind(
	LfIncumbentEffect *self,
	LfIncumbentEffect *other
){
	(void)self;
	return LF_IS_PASSIVE_SPECIALS_EFFECT(other);
}

static void
passive_add_state(
	LfIncumbentEffect *self,
	LfIncumbentEffect *incumbent
){
	(void)self;
	(void)incumbent;
}

static void
passive_start(
	LfEffect        *effect,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LfPassiveSpecialsEffect *self;

	LF_EFFECT_CLASS(lf_passive_specials_effect_parent_class)->start(effect, manager, caster);
	self = LF_PASSIVE_SPECIALS_EFFECT(effect);
	set_forced_rounds(effect, &self->forced_rounds, self->forced_rounds);
}

static void
passive_resume(
	LfEffect        *effect,
	GVariant        *state,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LfPassiveSpecialsEffect *self;

	LF_EFFECT_CLASS(lf_passive_specials_effect_parent_class)->resume(effect, state, manager, caster);
	self = LF_PASSIVE_SPECIALS_EFFECT(effect);
	set_forced_rounds(effect, &self->forced_rounds, self->forced_rounds);
}

/* DFU LightPoweredMagery / DarknessPoweredMagery: less (or no) magicka */
static void
passive_constant(LfEffect *effect)
{
	LfEffectManager *manager;
	LfEntity *host;
	LfCareer *career;
	gint raw_max;

	manager = lf_effect_get_manager(effect);
	host = lf_effect_get_entity(effect);
	career = host != NULL ? lf_entity_get_career(host) : NULL;
	if (career == NULL)
		return;
	raw_max = lf_entity_get_max_magicka(host) -
	          lf_effect_manager_get_modifier(manager, LF_EFFECT_MODIFIER_MAX_MAGICKA);

	/* light powered: a disadvantage at night or inside */
	if (lf_effects_c_is_night(manager) || lf_effects_c_is_inside(manager)) {
		if ((career->light_powered_magery & MAGERY_REDUCED) != 0)
			lf_effect_manager_change_modifier(manager, LF_EFFECT_MODIFIER_MAX_MAGICKA,
			                                  (gint)((gfloat)raw_max * -0.33f));
		else if ((career->light_powered_magery & MAGERY_UNABLE) != 0)
			lf_effect_manager_change_modifier(manager, LF_EFFECT_MODIFIER_MAX_MAGICKA, -10000000);
	}
	/* darkness powered: a disadvantage in sunlight */
	if (lf_effects_c_in_sunlight(manager)) {
		if ((career->darkness_powered_magery & MAGERY_REDUCED) != 0)
			lf_effect_manager_change_modifier(manager, LF_EFFECT_MODIFIER_MAX_MAGICKA,
			                                  (gint)((gfloat)raw_max * -0.33f));
		else if ((career->darkness_powered_magery & MAGERY_UNABLE) != 0)
			lf_effect_manager_change_modifier(manager, LF_EFFECT_MODIFIER_MAX_MAGICKA, -10000000);
	}
}

/* DFU RegenerateHealth: once every 4 rounds when the career's condition holds */
static void
passive_regenerate(
	LfEffectManager *manager,
	LfEntity        *host,
	const LfCareer  *career
){
	gboolean regenerate;

	if (lf_effects_c_magic_rounds(manager) % PASSIVE_PER_ROUNDS != 0)
		return;
	regenerate = FALSE;
	if ((career->regeneration & REGEN_ALWAYS) != 0)
		regenerate = TRUE;
	else if ((career->regeneration & REGEN_IN_DARKNESS) != 0)
		regenerate = lf_effects_c_is_night(manager) || lf_effects_c_in_dungeon(manager);
	else if ((career->regeneration & REGEN_IN_LIGHT) != 0)
		regenerate = !lf_effects_c_is_night(manager) && !lf_effects_c_in_dungeon(manager);
	/* REGEN_IN_WATER waits for the motor's swimming (later milestone) */
	if (regenerate)
		lf_entity_set_health(host, lf_entity_get_health(host) + PASSIVE_REGENERATE);
}

/*
 * DFU DamageFromSunlight / DamageFromHolyPlaces: a career that suffers
 * them, or a vampire player (the curse's compound race has the sun and
 * holy damage specials), loses 12 health every 4 rounds there.
 */
static void
passive_damage(
	LfEffectManager *manager,
	LfEntity        *host,
	const LfCareer  *career
){
	gboolean vampire;

	if (lf_effects_c_magic_rounds(manager) % PASSIVE_PER_ROUNDS != 0)
		return;
	vampire = lf_effect_manager_is_player(manager) && lf_effect_manager_has_vampirism(manager);
	if ((career->damage_from_sunlight || vampire) && lf_effects_c_in_sunlight(manager))
		lf_entity_damage(host, PASSIVE_SUN_DAMAGE, LF_DAMAGE_SOURCE_SPELL, NULL);
	if ((career->damage_from_holy_places || vampire) && lf_effects_c_in_holy_place(manager))
		lf_entity_damage(host, PASSIVE_HOLY_DAMAGE, LF_DAMAGE_SOURCE_SPELL, NULL);
}

static void
passive_magic_round(LfEffect *effect)
{
	LfEffectManager *manager;
	LfEntity *host;
	LfCareer *career;

	LF_EFFECT_CLASS(lf_passive_specials_effect_parent_class)->magic_round(effect);
	manager = lf_effect_get_manager(effect);
	host = lf_effect_get_entity(effect);
	career = host != NULL ? lf_entity_get_career(host) : NULL;
	if (career == NULL || lf_entity_is_dead(host))
		return;
	passive_regenerate(manager, host, career);
	passive_damage(manager, host, career);
}

static void
lf_passive_specials_effect_class_init(LfPassiveSpecialsEffectClass *klass)
{
	LfEffectClass *effect_class;

	effect_class = LF_EFFECT_CLASS(klass);
	effect_class->start = passive_start;
	effect_class->resume = passive_resume;
	effect_class->constant_effect = passive_constant;
	effect_class->magic_round = passive_magic_round;
	effect_class->remove_round = passive_remove_round;
	LF_INCUMBENT_EFFECT_CLASS(klass)->is_like_kind = passive_is_like_kind;
	LF_INCUMBENT_EFFECT_CLASS(klass)->add_state = passive_add_state;
}

static void
lf_passive_specials_effect_init(LfPassiveSpecialsEffect *self)
{
	special_props(LF_EFFECT(self), LF_EFFECT_KEY_PASSIVE_SPECIALS, LF_PAYLOAD_FLAGS_NONE);
	lf_effect_set_bypass_saving_throws(LF_EFFECT(self), TRUE);
	self->forced_rounds = 1;
}

/* ------------------------------------------------------------------ */
/* Ring of Namira (DFU RingOfNamiraEffect)                              */

#define LF_TYPE_NAMIRA_EFFECT (lf_namira_effect_get_type())
G_DECLARE_FINAL_TYPE(LfNamiraEffect, lf_namira_effect, LF, NAMIRA_EFFECT, LfEffect)

struct _LfNamiraEffect {
	LfEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(LfNamiraEffect, lf_namira_effect, LF_TYPE_EFFECT)

/*
 * the wearer was hit by @target for @source_damage: the attacker takes
 * the damage back (half for daedra, double for undead, nothing for
 * animals and spriggans) at the ring's cost.
 */
static gboolean
namira_payload(
	LfEffect                 *effect,
	LfPayloadFlags            context,
	const LfEnchantmentParam *param,
	LfEntity                 *source,
	LfEntity                 *target,
	LfItem                   *item,
	gint                      source_damage,
	LfPayloadResult          *result
){
	gint reflected;

	(void)effect;
	(void)context;
	(void)param;
	(void)item;
	if (target == NULL || !LF_IS_ENEMY(target) || source_damage <= 0)
		return FALSE;
	switch (lf_entity_get_team(target)) {
	case LF_MOBILE_TEAM_VERMIN:
	case LF_MOBILE_TEAM_SPRIGGANS:
	case LF_MOBILE_TEAM_BEARS:
	case LF_MOBILE_TEAM_TIGERS:
	case LF_MOBILE_TEAM_SPIDERS:
	case LF_MOBILE_TEAM_SCORPIONS:
		return FALSE;
	case LF_MOBILE_TEAM_DAEDRA:
		reflected = source_damage / 2;
		break;
	case LF_MOBILE_TEAM_UNDEAD:
		reflected = source_damage * 2;
		break;
	default:
		reflected = source_damage;
		break;
	}
	lf_entity_damage(target, reflected, LF_DAMAGE_SOURCE_SPELL, source);
	result->durability_loss = reflected;
	return TRUE;
}

static void
lf_namira_effect_class_init(LfNamiraEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->enchantment_payload = namira_payload;
	LF_EFFECT_CLASS(klass)->get_enchantment_settings = artifact_enchantment_settings;
}

static void
lf_namira_effect_init(LfNamiraEffect *self)
{
	special_props(LF_EFFECT(self), LF_EFFECT_KEY_RING_OF_NAMIRA, LF_PAYLOAD_FLAGS_NONE);
}

/* ------------------------------------------------------------------ */
/* Sanguine Rose and Skull of Corruption                                */

#define SUMMON_ENEMY_RANGE (12.0f)

/* the non-allied enemies within the summoning range of @source */
static GPtrArray *
summon_candidates(LfEntity *source)
{
	GPtrArray *nearby;
	guint i;

	nearby = lf_effects_c_nearby(lf_entity_get_effects(source), SUMMON_ENEMY_RANGE,
	                             LF_EFFECTS_C_NEARBY_ENEMY);
	for (i = nearby->len; i > 0; i--) {
		if (lf_entity_get_team(LF_ENTITY(g_ptr_array_index(nearby, i - 1))) ==
		    LF_MOBILE_TEAM_PLAYER_ALLY)
			g_ptr_array_remove_index(nearby, i - 1);
	}
	return nearby;
}

#define LF_TYPE_SANGUINE_EFFECT (lf_sanguine_effect_get_type())
G_DECLARE_FINAL_TYPE(LfSanguineEffect, lf_sanguine_effect, LF, SANGUINE_EFFECT, LfEffect)

struct _LfSanguineEffect {
	LfEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(LfSanguineEffect, lf_sanguine_effect, LF_TYPE_EFFECT)

/* used with enemies near: a Daedroth fights for the player */
static gboolean
sanguine_payload(
	LfEffect                 *effect,
	LfPayloadFlags            context,
	const LfEnchantmentParam *param,
	LfEntity                 *source,
	LfEntity                 *target,
	LfItem                   *item,
	gint                      source_damage,
	LfPayloadResult          *result
){
	g_autoptr(GPtrArray) nearby = NULL;

	(void)effect;
	(void)param;
	(void)target;
	(void)item;
	(void)source_damage;
	if (context != LF_PAYLOAD_FLAGS_USED || source == NULL)
		return FALSE;
	nearby = summon_candidates(source);
	if (nearby->len == 0) {
		post_message(lf_entity_get_effects(source), LF_EFFECTS_C_MSG_NO_MONSTERS);
		return FALSE;
	}
	spawn_foe(lf_entity_get_effects(source), source,
	          lf_effects_c_table_int("enchantment-effects", "Sanguine_Rose/mobile", 27), TRUE);
	result->durability_loss = 100;
	return TRUE;
}

static void
lf_sanguine_effect_class_init(LfSanguineEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->enchantment_payload = sanguine_payload;
	LF_EFFECT_CLASS(klass)->get_enchantment_settings = artifact_enchantment_settings;
}

static void
lf_sanguine_effect_init(LfSanguineEffect *self)
{
	special_props(LF_EFFECT(self), LF_EFFECT_KEY_SANGUINE_ROSE, LF_PAYLOAD_FLAGS_USED);
}

#define LF_TYPE_SKULL_EFFECT (lf_skull_effect_get_type())
G_DECLARE_FINAL_TYPE(LfSkullEffect, lf_skull_effect, LF, SKULL_EFFECT, LfEffect)

struct _LfSkullEffect {
	LfEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(LfSkullEffect, lf_skull_effect, LF_TYPE_EFFECT)

/* used: the nearest non-allied enemy is cloned as an ally */
static gboolean
skull_payload(
	LfEffect                 *effect,
	LfPayloadFlags            context,
	const LfEnchantmentParam *param,
	LfEntity                 *source,
	LfEntity                 *target,
	LfItem                   *item,
	gint                      source_damage,
	LfPayloadResult          *result
){
	g_autoptr(GPtrArray) nearby = NULL;
	LfEntity *nearest;
	gfloat origin[3];
	gfloat best;
	guint i;

	(void)effect;
	(void)param;
	(void)target;
	(void)item;
	(void)source_damage;
	if (context != LF_PAYLOAD_FLAGS_USED || source == NULL)
		return FALSE;
	nearby = summon_candidates(source);
	if (nearby->len == 0) {
		post_message(lf_entity_get_effects(source), LF_EFFECTS_C_MSG_NO_MONSTERS);
		return FALSE;
	}
	lf_entity_get_position(source, origin);
	nearest = NULL;
	best = G_MAXFLOAT;
	for (i = 0; i < nearby->len; i++) {
		LfEntity *entity;
		gfloat position[3];
		gfloat distance;

		entity = LF_ENTITY(g_ptr_array_index(nearby, i));
		lf_entity_get_position(entity, position);
		distance = lf_entity_distance(origin, position);
		if (distance < best) {
			best = distance;
			nearest = entity;
		}
	}
	spawn_foe(lf_entity_get_effects(source), source, lf_enemy_get_mobile_id(LF_ENEMY(nearest)),
	          TRUE);
	result->durability_loss = 100;
	return TRUE;
}

static void
lf_skull_effect_class_init(LfSkullEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->enchantment_payload = skull_payload;
	LF_EFFECT_CLASS(klass)->get_enchantment_settings = artifact_enchantment_settings;
}

static void
lf_skull_effect_init(LfSkullEffect *self)
{
	special_props(LF_EFFECT(self), LF_EFFECT_KEY_SKULL_OF_CORRUPTION, LF_PAYLOAD_FLAGS_USED);
}

/* ------------------------------------------------------------------ */
/* Wabbajack (DFU WabbajackEffect)                                      */

#define LF_TYPE_WABBAJACK_EFFECT (lf_wabbajack_effect_get_type())
G_DECLARE_FINAL_TYPE(LfWabbajackEffect, lf_wabbajack_effect, LF, WABBAJACK_EFFECT, LfEffect)

struct _LfWabbajackEffect {
	LfEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(LfWabbajackEffect, lf_wabbajack_effect, LF_TYPE_EFFECT)

/*
 * Enemies a Wabbajack replaced: kept alive until the next strike or
 * magic round, since the striking code may still hold them (DFU only
 * deactivates the old game object).
 */
static GPtrArray *wabbajack_replaced = NULL;

void
lf_effects_c_release_replaced(void)
{
	if (wabbajack_replaced != NULL)
		g_ptr_array_set_size(wabbajack_replaced, 0);
}

/*
 * strikes an enemy that is not already one of the staff's creations:
 * it becomes a random other creature of the list at its place, keeping
 * the damage it had taken.  Quest foes are spared once quests arrive
 * (M6).
 */
static gboolean
wabbajack_payload(
	LfEffect                 *effect,
	LfPayloadFlags            context,
	const LfEnchantmentParam *param,
	LfEntity                 *source,
	LfEntity                 *target,
	LfItem                   *item,
	gint                      source_damage,
	LfPayloadResult          *result
){
	g_autoptr(GArray) mobiles = NULL;
	g_autoptr(GError) error = NULL;
	LfSession *session;
	LfEntityManager *entities;
	LfEnemy *created;
	LfRandom *random;
	gfloat feet[3];
	gint mobile;
	gint damage_taken;
	guint tries;

	(void)effect;
	(void)param;
	(void)item;
	(void)source_damage;
	(void)result;
	if (context != LF_PAYLOAD_FLAGS_STRIKES || target == NULL || !LF_IS_ENEMY(target) ||
	    g_object_get_data(G_OBJECT(target), "lf-wabbajack") != NULL)
		return FALSE;
	session = lf_effects_c_get_session(lf_entity_get_effects(target));
	entities = session != NULL ? lf_session_get_entities(session) : NULL;
	mobiles = lf_effects_c_table_ints("enchantment-effects", "Wabbajack/mobiles");
	if (entities == NULL || mobiles->len < 2)
		return FALSE;

	/* a different creature */
	random = lf_effect_manager_get_random(lf_entity_get_effects(source != NULL ? source : target));
	mobile = g_array_index(mobiles, gint, 0);
	for (tries = 0; tries < 64; tries++) {
		mobile = g_array_index(mobiles, gint, lf_random_range(random, 0, (gint)mobiles->len));
		if (mobile != lf_enemy_get_mobile_id(LF_ENEMY(target)))
			break;
	}
	lf_entity_get_position(target, feet);
	created = lf_entity_manager_spawn_enemy(entities, mobile, feet, &error);
	if (created == NULL) {
		g_debug("magic: Wabbajack: %s", error->message);
		return FALSE;
	}
	g_object_set_data(G_OBJECT(created), "lf-wabbajack", GINT_TO_POINTER(1));
	lf_entity_set_yaw(LF_ENTITY(created), lf_entity_get_yaw(target));
	damage_taken = lf_entity_get_max_health(target) - lf_entity_get_health(target);
	lf_entity_set_health(LF_ENTITY(created), lf_entity_get_health(LF_ENTITY(created)) - damage_taken);

	/* the old creature leaves the world but stays referenced for a while */
	if (wabbajack_replaced == NULL)
		wabbajack_replaced = g_ptr_array_new_with_free_func(g_object_unref);
	g_ptr_array_add(wabbajack_replaced, g_object_ref(target));
	lf_entity_manager_remove(entities, target);
	return TRUE;
}

static void
lf_wabbajack_effect_class_init(LfWabbajackEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->enchantment_payload = wabbajack_payload;
	LF_EFFECT_CLASS(klass)->get_enchantment_settings = artifact_enchantment_settings;
}

static void
lf_wabbajack_effect_init(LfWabbajackEffect *self)
{
	special_props(LF_EFFECT(self), LF_EFFECT_KEY_WABBAJACK, LF_PAYLOAD_FLAGS_STRIKES);
	lf_effect_set_bypass_saving_throws(LF_EFFECT(self), TRUE);
}

/* ------------------------------------------------------------------ */
/* Racial override (DFU RacialOverrideEffect, private abstract)         */

#define LF_TYPE_RACIAL_OVERRIDE_EFFECT (lf_racial_override_effect_get_type())
G_DECLARE_DERIVABLE_TYPE(LfRacialOverrideEffect, lf_racial_override_effect, LF,
                         RACIAL_OVERRIDE_EFFECT, LfIncumbentEffect)

struct _LfRacialOverrideEffectClass {
	LfIncumbentEffectClass parent_class;
};

typedef struct {
	gint forced_rounds;
} LfRacialOverrideEffectPrivate;

G_DEFINE_ABSTRACT_TYPE_WITH_PRIVATE(LfRacialOverrideEffect, lf_racial_override_effect,
                                    LF_TYPE_INCUMBENT_EFFECT)

static LfRacialOverrideEffectPrivate *
override_priv(LfEffect *effect)
{
	return (LfRacialOverrideEffectPrivate *)lf_racial_override_effect_get_instance_private(
		LF_RACIAL_OVERRIDE_EFFECT(effect));
}

static gint
override_remove_round(LfEffect *effect)
{
	LfRacialOverrideEffectPrivate *priv;

	priv = override_priv(effect);
	lf_effect_set_rounds_remaining(effect, priv->forced_rounds);
	return priv->forced_rounds;
}

static gboolean
override_is_like_kind(
	LfIncumbentEffect *self,
	LfIncumbentEffect *other
){
	(void)self;
	return LF_IS_RACIAL_OVERRIDE_EFFECT(other);
}

static void
override_add_state(
	LfIncumbentEffect *self,
	LfIncumbentEffect *incumbent
){
	(void)self;
	(void)incumbent;
}

static void
override_start(
	LfEffect        *effect,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LF_EFFECT_CLASS(lf_racial_override_effect_parent_class)->start(effect, manager, caster);
	lf_effect_set_rounds_remaining(effect, override_priv(effect)->forced_rounds);
}

static void
override_resume(
	LfEffect        *effect,
	GVariant        *state,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LF_EFFECT_CLASS(lf_racial_override_effect_parent_class)->resume(effect, state, manager, caster);
	/* a curse saved after its cure (forced rounds 0) stays ended */
	override_priv(effect)->forced_rounds = lf_effect_get_rounds_remaining(effect) > 0 ? 1 : 0;
}

/* the curse ends at the next round (DFU CureVampirism / CureLycanthropy) */
static void
override_cure(LfEffect *effect)
{
	LfWorldTime *clock;

	set_forced_rounds(effect, &override_priv(effect)->forced_rounds, 0);
	lf_incumbent_effect_resign(LF_INCUMBENT_EFFECT(effect));
	/* DFU raises the time a minute so the payload expires almost at once */
	clock = get_clock(lf_effect_get_manager(effect));
	if (clock != NULL)
		lf_world_time_raise_time(clock, 60.0);
}

static void
lf_racial_override_effect_class_init(LfRacialOverrideEffectClass *klass)
{
	LfEffectClass *effect_class;

	effect_class = LF_EFFECT_CLASS(klass);
	effect_class->start = override_start;
	effect_class->resume = override_resume;
	effect_class->remove_round = override_remove_round;
	LF_INCUMBENT_EFFECT_CLASS(klass)->is_like_kind = override_is_like_kind;
	LF_INCUMBENT_EFFECT_CLASS(klass)->add_state = override_add_state;
}

static void
lf_racial_override_effect_init(LfRacialOverrideEffect *self)
{
	override_priv(LF_EFFECT(self))->forced_rounds = 1;
}

LfEffect *
lf_effects_c_get_racial_override(LfEffectManager *manager)
{
	LfEffect *effect;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), NULL);

	effect = lf_effect_manager_find_incumbent(manager, LF_EFFECT_KEY_VAMPIRISM_CURSE);
	if (effect == NULL)
		effect = lf_effect_manager_find_incumbent(manager, LF_EFFECT_KEY_LYCANTHROPY_CURSE);
	return effect;
}

/* removes the spells of @tag from the host's spellbook (DFU DeleteTaggedSpells) */
static void
delete_tagged_spells(
	LfEntity    *host,
	const gchar *tag
){
	LfSpellbook *book;
	guint i;

	if (host == NULL)
		return;
	book = lf_entity_get_spellbook(host);
	for (i = lf_spellbook_get_count(book); i > 0; i--) {
		if (g_strcmp0(lf_spellbook_get_spell(book, i - 1)->tag, tag) == 0)
			lf_spellbook_remove_spell(book, i - 1);
	}
}

/* ------------------------------------------------------------------ */
/* Vampirism (DFU VampirismEffect)                                      */

#define LF_TYPE_VAMPIRISM_EFFECT (lf_vampirism_effect_get_type())
G_DECLARE_FINAL_TYPE(LfVampirismEffect, lf_vampirism_effect, LF, VAMPIRISM_EFFECT,
                     LfRacialOverrideEffect)

struct _LfVampirismEffect {
	LfRacialOverrideEffect parent_instance;

	gint     clan;            /* DFU VampireClans */
	guint32  last_fed;        /* classic minute */
	gboolean started_quest;   /* DFU hasStartedInitialVampireQuest (M6) */
};

G_DEFINE_FINAL_TYPE(LfVampirismEffect, lf_vampirism_effect, LF_TYPE_RACIAL_OVERRIDE_EFFECT)

/*
 * DFU Start: the clan of the stage one infection (Lyrezi by default),
 * fed at once, and the dark transformation cures everything (the
 * infection included).  The compound race's disease and paralysis
 * immunities are the constant flags below; its sun and holy damage are
 * Passive-Specials' (lf_effect_manager_has_vampirism()).
 */
static void
vampirism_start(
	LfEffect        *effect,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LfVampirismEffect *self;
	LfEffect *infection;

	LF_EFFECT_CLASS(lf_vampirism_effect_parent_class)->start(effect, manager, caster);
	self = LF_VAMPIRISM_EFFECT(effect);
	infection = lf_effect_manager_find_incumbent(manager, LF_EFFECT_KEY_VAMPIRISM_INFECTION);
	if (infection != NULL)
		self->clan = lf_effects_c_infection_clan(infection);
	self->last_fed = lf_effects_c_classic_minute(manager);
	lf_effect_manager_cure_all(manager);
}

static void
vampirism_constant(LfEffect *effect)
{
	LfEffectManager *manager;

	manager = lf_effect_get_manager(effect);
	if (manager == NULL)
		return;
	lf_effect_manager_set_flag(manager, LF_ENTITY_EFFECT_FLAGS_IMMUNE_DISEASE, TRUE);
	lf_effect_manager_set_flag(manager, LF_ENTITY_EFFECT_FLAGS_IMMUNE_PARALYSIS, TRUE);
	/* DFU MinMetalToHit = Silver: the combat rules' material immunity
	 * reads lf_effect_manager_has_vampirism() when they arrive */
}

/* DFU ApplyVampireAdvantages: +20 to all but Intelligence (Anthotis: all), +30 skills */
static void
vampirism_magic_round(LfEffect *effect)
{
	static const LfSkill skills[] = {
		LF_SKILL_JUMPING, LF_SKILL_RUNNING, LF_SKILL_STEALTH,
		LF_SKILL_CRITICAL_STRIKE, LF_SKILL_CLIMBING, LF_SKILL_HAND_TO_HAND
	};
	LfVampirismEffect *self;
	gint stat_bonus;
	gint skill_bonus;
	guint i;

	LF_EFFECT_CLASS(lf_vampirism_effect_parent_class)->magic_round(effect);
	self = LF_VAMPIRISM_EFFECT(effect);
	stat_bonus = lf_effects_c_table_int("diseases", "vampirism/stat-bonus", 20);
	skill_bonus = lf_effects_c_table_int("diseases", "vampirism/skill-bonus", 30);
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++) {
		if ((LfAttribute)i != LF_ATTRIBUTE_INTELLIGENCE)
			lf_effect_set_stat_mod(effect, (LfAttribute)i, stat_bonus);
	}
	for (i = 0; i < G_N_ELEMENTS(skills); i++)
		lf_effect_set_skill_mod(effect, skills[i], skill_bonus);
	if (self->clan == lf_effects_c_table_int("diseases", "vampirism/intelligence-clan",
	                                          LF_EFFECTS_C_CLAN_ANTHOTIS))
		lf_effect_set_stat_mod(effect, LF_ATTRIBUTE_INTELLIGENCE, stat_bonus);
}

static GVariant *
vampirism_save_data(LfEffect *effect)
{
	LfVampirismEffect *self;

	self = LF_VAMPIRISM_EFFECT(effect);
	return g_variant_new("(iub)", self->clan, self->last_fed, self->started_quest);
}

static gboolean
vampirism_restore_data(
	LfEffect  *effect,
	GVariant  *data,
	GError   **error
){
	LfVampirismEffect *self;

	self = LF_VAMPIRISM_EFFECT(effect);
	if (!g_variant_is_of_type(data, G_VARIANT_TYPE("(iub)"))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "vampirism data is not (iub)");
		return FALSE;
	}
	g_variant_get(data, "(iub)", &self->clan, &self->last_fed, &self->started_quest);
	return TRUE;
}

static void
lf_vampirism_effect_class_init(LfVampirismEffectClass *klass)
{
	LfEffectClass *effect_class;

	effect_class = LF_EFFECT_CLASS(klass);
	effect_class->start = vampirism_start;
	effect_class->constant_effect = vampirism_constant;
	effect_class->magic_round = vampirism_magic_round;
	effect_class->save_data = vampirism_save_data;
	effect_class->restore_data = vampirism_restore_data;
}

static void
lf_vampirism_effect_init(LfVampirismEffect *self)
{
	special_props(LF_EFFECT(self), LF_EFFECT_KEY_VAMPIRISM_CURSE, LF_PAYLOAD_FLAGS_NONE);
	lf_effect_set_bypass_saving_throws(LF_EFFECT(self), TRUE);
	self->clan = lf_effects_c_table_int("diseases", "vampirism/default-clan",
	                                    LF_EFFECTS_C_CLAN_LYREZI);
}

void
lf_effects_c_vampire_feed(LfEffectManager *manager)
{
	LfEffect *effect;

	g_return_if_fail(LF_IS_EFFECT_MANAGER(manager));

	effect = lf_effect_manager_find_incumbent(manager, LF_EFFECT_KEY_VAMPIRISM_CURSE);
	if (effect != NULL)
		LF_VAMPIRISM_EFFECT(effect)->last_fed = lf_effects_c_classic_minute(manager);
}

gboolean
lf_effects_c_vampire_is_sated(LfEffectManager *manager)
{
	LfEffect *effect;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), FALSE);

	effect = lf_effect_manager_find_incumbent(manager, LF_EFFECT_KEY_VAMPIRISM_CURSE);
	if (effect == NULL)
		return FALSE;
	return lf_effects_c_classic_minute(manager) - LF_VAMPIRISM_EFFECT(effect)->last_fed <=
	       MINUTES_PER_DAY;
}

gint
lf_effects_c_vampire_clan(LfEffectManager *manager)
{
	LfEffect *effect;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), 0);

	effect = lf_effect_manager_find_incumbent(manager, LF_EFFECT_KEY_VAMPIRISM_CURSE);
	return effect != NULL ? LF_VAMPIRISM_EFFECT(effect)->clan : 0;
}

/* ------------------------------------------------------------------ */
/* Lycanthropy (DFU LycanthropyEffect)                                  */

#define NEED_TO_KILL_NOTIFY_SECONDS (120.0)
#define NEED_TO_KILL_PERIOD         (MINUTES_PER_DAY * DAYS_PER_MONTH)
#define NEED_TO_KILL_LOSS_PER_MINUTE (24.0 / (gdouble)MINUTES_PER_DAY)

#define LF_TYPE_LYCANTHROPY_EFFECT (lf_lycanthropy_effect_get_type())
G_DECLARE_FINAL_TYPE(LfLycanthropyEffect, lf_lycanthropy_effect, LF, LYCANTHROPY_EFFECT,
                     LfRacialOverrideEffect)

struct _LfLycanthropyEffect {
	LfRacialOverrideEffect parent_instance;

	LfLycanthropy type;
	guint32       last_killed_innocent;   /* classic minute */
	guint32       last_cast_morph_self;   /* classic minute */
	gboolean      wearing_hircine_ring;
	gboolean      transformed;
	gboolean      full_moon;
	gboolean      urge_to_kill;
	gdouble       move_sound_at;          /* session seconds */
	gdouble       notify_at;              /* session seconds */
};

G_DEFINE_FINAL_TYPE(LfLycanthropyEffect, lf_lycanthropy_effect, LF_TYPE_RACIAL_OVERRIDE_EFFECT)

/* simulated seconds of the effect's session (DFU Time.deltaTime timers) */
static gdouble
session_seconds(LfEffectManager *manager)
{
	LfSession *session;

	session = lf_effects_c_get_session(manager);
	return session != NULL ? lf_session_get_time(session) : 0.0;
}

/* DFU InitMoveSoundTimer: the next move sound in 4 .. 20 seconds */
static void
lycanthropy_init_move_sound(
	LfLycanthropyEffect *self,
	LfEffectManager     *manager
){
	self->move_sound_at = session_seconds(manager) +
	                      (gdouble)lf_random_float_range(lf_effect_manager_get_random(manager),
	                                                     4.0f, 20.0f);
}

static void
lycanthropy_sate(
	LfLycanthropyEffect *self,
	LfEffectManager     *manager
){
	self->last_killed_innocent = lf_effects_c_classic_minute(manager);
	self->notify_at = 0.0;
	self->urge_to_kill = FALSE;
}

/*
 * DFU Start: the infection's type (werewolf or wereboar), sated, and the
 * transformation cures everything (the infection included).
 */
static void
lycanthropy_start(
	LfEffect        *effect,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LfLycanthropyEffect *self;
	LfEffect *infection;

	LF_EFFECT_CLASS(lf_lycanthropy_effect_parent_class)->start(effect, manager, caster);
	self = LF_LYCANTHROPY_EFFECT(effect);
	infection = lf_effect_manager_find_incumbent(manager, LF_EFFECT_KEY_WEREWOLF_INFECTION);
	if (infection == NULL)
		infection = lf_effect_manager_find_incumbent(manager, LF_EFFECT_KEY_WEREBOAR_INFECTION);
	if (infection != NULL)
		self->type = lf_effects_c_infection_lycanthropy(infection);
	lycanthropy_sate(self, manager);
	lycanthropy_init_move_sound(self, manager);
	lf_effect_manager_cure_all(manager);
}

/* the player's move sound of the beast (DFU PlayLycanthropeMoveSound) */
static void
lycanthropy_move_sound(
	LfLycanthropyEffect *self,
	LfEffectManager     *manager
){
	LfSession *session;
	LfEnemyCatalog *catalog;
	const LfMobileEnemy *mobile;
	gint mobile_id;

	session = lf_effects_c_get_session(manager);
	catalog = session != NULL ? lf_session_get_enemies(session) : NULL;
	if (catalog == NULL)
		return;
	mobile_id = self->type == LF_LYCANTHROPY_WEREBOAR ? 14 : 9;
	mobile = lf_enemy_catalog_lookup(catalog, mobile_id);
	if (mobile != NULL && mobile->move_sound >= 0)
		lf_session_play_sound(session, mobile->move_sound, NULL, 1.0f);
}

static void
lycanthropy_constant(LfEffect *effect)
{
	LfLycanthropyEffect *self;
	LfEffectManager *manager;
	LfEntity *host;
	gdouble now;

	self = LF_LYCANTHROPY_EFFECT(effect);
	manager = lf_effect_get_manager(effect);
	host = lf_effect_get_entity(effect);
	if (manager == NULL || host == NULL)
		return;
	lf_effect_manager_set_flag(manager, LF_ENTITY_EFFECT_FLAGS_IMMUNE_DISEASE, TRUE);
	/* DFU MinMetalToHit = Silver while transformed: the combat rules read
	 * lf_effects_is_transformed_lycanthrope() */
	now = session_seconds(manager);

	/* the beast's sounds now and then */
	if (self->transformed && now >= self->move_sound_at) {
		lycanthropy_move_sound(self, manager);
		lycanthropy_init_move_sound(self, manager);
	}

	/* a month without killing an innocent: the urge rises and health wanes */
	self->urge_to_kill = !self->wearing_hircine_ring &&
	                     lf_effects_c_classic_minute(manager) - self->last_killed_innocent >
	                     NEED_TO_KILL_PERIOD;
	if (self->urge_to_kill) {
		guint32 urge;
		gint limit;
		gint minimum;

		if (now >= self->notify_at) {
			lf_effect_manager_post_message(manager, LF_EFFECTS_C_MSG_HUNT_INNOCENT);
			self->notify_at = now + NEED_TO_KILL_NOTIFY_SECONDS;
		}
		urge = lf_effects_c_classic_minute(manager) - self->last_killed_innocent -
		       NEED_TO_KILL_PERIOD;
		minimum = lf_effects_c_table_int("diseases", "lycanthropy/health-limit-minimum", 4);
		limit = lf_entity_get_max_health(host) -
		        (gint)(((gdouble)urge * NEED_TO_KILL_LOSS_PER_MINUTE) + 0.5);
		if (limit < minimum)
			limit = minimum;
		lf_effect_manager_change_modifier(manager, LF_EFFECT_MODIFIER_MAX_HEALTH_LIMITER, limit);
	}
}

/* DFU IsWearingHircineRing: either ring slot holds the artifact */
static gboolean
wearing_hircine_ring(LfEntity *host)
{
	LfEquipTable *equipment;

	equipment = lf_entity_get_equipment(host);
	return item_has_artifact_power(lf_equip_table_get_item(equipment, LF_EQUIP_SLOT_RING0),
	                               LF_EFFECTS_C_ARTIFACT_HIRCINE_RING) ||
	       item_has_artifact_power(lf_equip_table_get_item(equipment, LF_EQUIP_SLOT_RING1),
	                               LF_EFFECTS_C_ARTIFACT_HIRCINE_RING);
}

/* takes off what @host holds in @slot */
static void
unequip_slot(
	LfEntity    *host,
	LfEquipSlot  slot
){
	LfItem *item;

	item = lf_equip_table_get_item(lf_entity_get_equipment(host), slot);
	if (item != NULL)
		lf_equip_table_force_unequip(lf_entity_get_equipment(host), item);
}

/* DFU MorphSelf */
static gboolean
lycanthropy_morph(
	LfLycanthropyEffect *self,
	LfEffectManager     *manager,
	gboolean             force
){
	LfEntity *host;
	guint32 now;

	host = lf_effect_manager_get_entity(manager);
	if (host == NULL)
		return FALSE;
	now = lf_effects_c_classic_minute(manager);
	if (!self->transformed) {
		/* a day's cooldown into the beast, unless forced or ringed */
		if (!force && !self->wearing_hircine_ring &&
		    !(now - self->last_cast_morph_self > MINUTES_PER_DAY)) {
			lf_effect_manager_post_message(manager, LF_EFFECTS_C_MSG_ONCE_PER_DAY);
			return FALSE;
		}
		self->transformed = TRUE;
		/* the beast holds nothing */
		unequip_slot(host, LF_EQUIP_SLOT_RIGHT_HAND);
		unequip_slot(host, LF_EQUIP_SLOT_LEFT_HAND);
		lycanthropy_init_move_sound(self, manager);
		/* librefall: the beast's claws are out at once (DFU waits for
		 * the ready key; a player who changed saw no claws until then) */
		if (LF_IS_PLAYER(host))
			lf_player_set_weapon_ready(LF_PLAYER(host), TRUE);
	} else {
		self->transformed = FALSE;
	}
	/* classic heals to full at each change */
	lf_entity_set_health(host, lf_entity_get_max_health(host));
	self->last_cast_morph_self = now;
	return TRUE;
}

/*
 * DFU MagicRound: Hircine's Ring, the full moons, the beast's advantages
 * (+40 STR AGI END SPD, +30 to seven skills) and the forced change
 * during a full moon.
 */
static void
lycanthropy_magic_round(LfEffect *effect)
{
	static const LfSkill skills[] = {
		LF_SKILL_SWIMMING, LF_SKILL_RUNNING, LF_SKILL_STEALTH, LF_SKILL_CRITICAL_STRIKE,
		LF_SKILL_CLIMBING, LF_SKILL_HAND_TO_HAND, LF_SKILL_JUMPING
	};
	static const LfAttribute stats[] = {
		LF_ATTRIBUTE_STRENGTH, LF_ATTRIBUTE_AGILITY, LF_ATTRIBUTE_ENDURANCE, LF_ATTRIBUTE_SPEED
	};
	LfLycanthropyEffect *self;
	LfEffectManager *manager;
	LfEntity *host;
	gint stat_bonus;
	gint skill_bonus;
	guint i;

	LF_EFFECT_CLASS(lf_lycanthropy_effect_parent_class)->magic_round(effect);
	self = LF_LYCANTHROPY_EFFECT(effect);
	manager = lf_effect_get_manager(effect);
	host = lf_effect_get_entity(effect);
	if (manager == NULL || host == NULL)
		return;
	self->wearing_hircine_ring = wearing_hircine_ring(host);
	self->full_moon = lf_effects_c_moon_phase(manager, LF_LUNAR_PHASE_FULL);

	stat_bonus = lf_effects_c_table_int("diseases", "lycanthropy/stat-bonus", 40);
	skill_bonus = lf_effects_c_table_int("diseases", "lycanthropy/skill-bonus", 30);
	for (i = 0; i < G_N_ELEMENTS(stats); i++)
		lf_effect_set_stat_mod(effect, stats[i], stat_bonus);
	for (i = 0; i < G_N_ELEMENTS(skills); i++)
		lf_effect_set_skill_mod(effect, skills[i], skill_bonus);

	/* every round of a full moon the beast takes over (classic lets the
	 * player change back for the rest of the round) */
	if (!self->wearing_hircine_ring && self->full_moon && !self->transformed &&
	    lf_effect_get_rounds_remaining(effect) > 0) {
		lf_effect_manager_post_message(manager, LF_EFFECTS_C_MSG_DREAM_OF_MOON);
		lycanthropy_morph(self, manager, TRUE);
	}
}

static GVariant *
lycanthropy_save_data(LfEffect *effect)
{
	LfLycanthropyEffect *self;

	self = LF_LYCANTHROPY_EFFECT(effect);
	return g_variant_new("(iuubb)", (gint32)self->type, self->last_killed_innocent,
	                     self->last_cast_morph_self, self->wearing_hircine_ring,
	                     self->transformed);
}

static gboolean
lycanthropy_restore_data(
	LfEffect  *effect,
	GVariant  *data,
	GError   **error
){
	LfLycanthropyEffect *self;
	gint32 type;

	self = LF_LYCANTHROPY_EFFECT(effect);
	if (!g_variant_is_of_type(data, G_VARIANT_TYPE("(iuubb)"))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lycanthropy data is not (iuubb)");
		return FALSE;
	}
	g_variant_get(data, "(iuubb)", &type, &self->last_killed_innocent,
	              &self->last_cast_morph_self, &self->wearing_hircine_ring, &self->transformed);
	self->type = (type == LF_LYCANTHROPY_WEREWOLF || type == LF_LYCANTHROPY_WEREBOAR)
	             ? (LfLycanthropy)type : LF_LYCANTHROPY_NONE;
	return TRUE;
}

static void
lf_lycanthropy_effect_class_init(LfLycanthropyEffectClass *klass)
{
	LfEffectClass *effect_class;

	effect_class = LF_EFFECT_CLASS(klass);
	effect_class->start = lycanthropy_start;
	effect_class->constant_effect = lycanthropy_constant;
	effect_class->magic_round = lycanthropy_magic_round;
	effect_class->save_data = lycanthropy_save_data;
	effect_class->restore_data = lycanthropy_restore_data;
}

static void
lf_lycanthropy_effect_init(LfLycanthropyEffect *self)
{
	special_props(LF_EFFECT(self), LF_EFFECT_KEY_LYCANTHROPY_CURSE, LF_PAYLOAD_FLAGS_NONE);
	lf_effect_set_bypass_saving_throws(LF_EFFECT(self), TRUE);
	self->type = LF_LYCANTHROPY_NONE;
}

static LfLycanthropyEffect *
find_lycanthropy(LfEffectManager *manager)
{
	LfEffect *effect;

	effect = lf_effect_manager_find_incumbent(manager, LF_EFFECT_KEY_LYCANTHROPY_CURSE);
	return effect != NULL ? LF_LYCANTHROPY_EFFECT(effect) : NULL;
}

void
lf_effects_c_set_lycanthropy_type(
	LfEffectManager *manager,
	LfLycanthropy    type
){
	LfLycanthropyEffect *self;

	g_return_if_fail(LF_IS_EFFECT_MANAGER(manager));

	self = find_lycanthropy(manager);
	if (self != NULL)
		self->type = type;
}

gboolean
lf_effects_c_morph_self(
	LfEffectManager *manager,
	gboolean         force
){
	LfLycanthropyEffect *self;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), FALSE);

	self = find_lycanthropy(manager);
	return self != NULL && lycanthropy_morph(self, manager, force);
}

void
lf_effects_c_lycanthrope_sate(LfEffectManager *manager)
{
	LfLycanthropyEffect *self;

	g_return_if_fail(LF_IS_EFFECT_MANAGER(manager));

	self = find_lycanthropy(manager);
	if (self != NULL)
		lycanthropy_sate(self, manager);
}

gboolean
lf_effects_c_lycanthrope_needs_to_kill(LfEffectManager *manager)
{
	LfLycanthropyEffect *self;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), FALSE);

	self = find_lycanthropy(manager);
	return self != NULL && self->urge_to_kill;
}

/*
 * DFU OnWeaponHitEntity: a vampire's strike feeds it; a lycanthrope that
 * killed an innocent (the city watch now, town people with M6) is sated.
 */
void
lf_effects_c_weapon_hit(
	LfEffectManager *manager,
	LfEntity        *target
){
	g_return_if_fail(LF_IS_EFFECT_MANAGER(manager));

	if (lf_effect_manager_has_vampirism(manager)) {
		lf_effects_c_vampire_feed(manager);
		return;
	}
	if (target != NULL && lf_entity_get_health(target) <= 0 &&
	    (lf_entity_get_kind(target) == LF_ENTITY_KIND_NPC ||
	     lf_entity_get_team(target) == LF_MOBILE_TEAM_CITY_WATCH))
		lf_effects_c_lycanthrope_sate(manager);
}

/* ------------------------------------------------------------------ */
/* reactions (M6 reads them)                                            */

/*
 * lf_effects_c_reaction_mod:
 * The reaction modifier with social group @group (DFU FactionFile
 * SocialGroups 0 .. 10) the live effects grant this round: the Masque of
 * Clavicus' live Personality / 5 for every group, good and bad reputation
 * enchantments +-10 for theirs (parameter 5: commoners .. underworld).
 */
gint
lf_effects_c_reaction_mod(
	LfEffectManager *manager,
	gint             group
){
	gint sum;
	guint b;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), 0);

	if (group < 0 || group >= SOCIAL_GROUP_COUNT || !lf_effect_manager_is_player(manager))
		return 0;
	sum = 0;
	for (b = 0; b < lf_effect_manager_get_bundle_count(manager); b++) {
		LfLiveBundle *bundle;
		guint e;

		bundle = lf_effect_manager_get_bundle(manager, b);
		for (e = 0; e < lf_live_bundle_get_effect_count(bundle); e++) {
			LfEffect *effect;
			const LfEnchantmentParam *param;
			const gchar *key;
			gint amount;

			effect = lf_live_bundle_get_effect(bundle, e);
			key = lf_effect_get_key(effect);
			param = lf_effect_get_enchantment_param(effect);
			if (g_strcmp0(key, LF_EFFECT_KEY_MASQUE_OF_CLAVICUS) == 0) {
				sum += lf_entity_get_attribute(lf_effect_manager_get_entity(manager),
				                               LF_ATTRIBUTE_PERSONALITY) / 5;
				continue;
			}
			if (g_strcmp0(key, LF_EFFECT_KEY_GOOD_REP_WITH) == 0)
				amount = 10;
			else if (g_strcmp0(key, LF_EFFECT_KEY_BAD_REP_WITH) == 0)
				amount = -10;
			else
				continue;
			if (param == NULL)
				continue;
			if (param->classic_param == group || (param->classic_param == 5 && group <= 4))
				sum += amount;
		}
	}
	return sum;
}

/* ------------------------------------------------------------------ */
/* registration and the public queries                                  */

void
lf_effects_register_special(LfEffectRegistry *registry)
{
	g_return_if_fail(LF_IS_EFFECT_REGISTRY(registry));

	lf_effects_register_one(registry, LF_TYPE_AZURAS_STAR_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_LYCANTHROPY_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_MACE_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_MASQUE_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_RAZOR_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_OGHMA_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_PASSIVE_SPECIALS_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_NAMIRA_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_SANGUINE_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_SKULL_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_VAMPIRISM_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_WABBAJACK_EFFECT);
}

/* DFU LycanthropyType */
LfLycanthropy
lf_effects_get_lycanthropy_type(LfEffectManager *manager)
{
	LfLycanthropyEffect *self;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), LF_LYCANTHROPY_NONE);

	self = find_lycanthropy(manager);
	return self != NULL ? self->type : LF_LYCANTHROPY_NONE;
}

/* DFU IsTransformedLycanthrope */
gboolean
lf_effects_is_transformed_lycanthrope(LfEffectManager *manager)
{
	LfLycanthropyEffect *self;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), FALSE);

	self = find_lycanthropy(manager);
	return self != NULL && self->transformed;
}

/* DFU EndVampirism / CureVampirism: the vampire spells go too */
gboolean
lf_effects_end_vampirism(LfEffectManager *manager)
{
	LfEffect *effect;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), FALSE);

	effect = lf_effect_manager_find_incumbent(manager, LF_EFFECT_KEY_VAMPIRISM_CURSE);
	if (effect == NULL)
		return FALSE;
	override_cure(effect);
	delete_tagged_spells(lf_effect_manager_get_entity(manager), LF_EFFECTS_C_VAMPIRE_SPELL_TAG);
	return TRUE;
}

/*
 * DFU EndLycanthropy / CureLycanthropy: back to human form, full raw
 * health, the shapechange spell goes.
 */
gboolean
lf_effects_end_lycanthropy(LfEffectManager *manager)
{
	LfLycanthropyEffect *self;
	LfEntity *host;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), FALSE);

	self = find_lycanthropy(manager);
	if (self == NULL)
		return FALSE;
	if (self->transformed)
		lycanthropy_morph(self, manager, TRUE);
	host = lf_effect_manager_get_entity(manager);
	if (host != NULL)
		lf_entity_set_health(host, lf_entity_get_max_health(host));
	override_cure(LF_EFFECT(self));
	delete_tagged_spells(host, LF_EFFECTS_C_LYCANTHROPY_SPELL_TAG);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* M9 lane special: curse accessors (lf-effects-special-private.h)      */

gboolean
lf_effects_c_set_vampire_clan(
	LfEffectManager *manager,
	gint             clan
){
	LfEffect *effect;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), FALSE);

	effect = lf_effect_manager_find_incumbent(manager, LF_EFFECT_KEY_VAMPIRISM_CURSE);
	if (effect == NULL)
		return FALSE;
	LF_VAMPIRISM_EFFECT(effect)->clan = clan;
	return TRUE;
}

gboolean
lf_effects_c_vampire_started_quest(LfEffectManager *manager)
{
	LfEffect *effect;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), FALSE);

	effect = lf_effect_manager_find_incumbent(manager, LF_EFFECT_KEY_VAMPIRISM_CURSE);
	return effect != NULL && LF_VAMPIRISM_EFFECT(effect)->started_quest;
}

void
lf_effects_c_vampire_set_started_quest(
	LfEffectManager *manager,
	gboolean         started
){
	LfEffect *effect;

	g_return_if_fail(LF_IS_EFFECT_MANAGER(manager));

	effect = lf_effect_manager_find_incumbent(manager, LF_EFFECT_KEY_VAMPIRISM_CURSE);
	if (effect != NULL)
		LF_VAMPIRISM_EFFECT(effect)->started_quest = started;
}

guint32
lf_effects_c_vampire_last_fed(LfEffectManager *manager)
{
	LfEffect *effect;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), 0);

	effect = lf_effect_manager_find_incumbent(manager, LF_EFFECT_KEY_VAMPIRISM_CURSE);
	return effect != NULL ? LF_VAMPIRISM_EFFECT(effect)->last_fed : 0;
}

guint32
lf_effects_c_lycanthrope_last_kill(LfEffectManager *manager)
{
	LfLycanthropyEffect *self;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), 0);

	self = find_lycanthropy(manager);
	return self != NULL ? self->last_killed_innocent : 0;
}
