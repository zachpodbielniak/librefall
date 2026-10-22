/*
 * lf-effects-thaumaturgy.c - the Thaumaturgy effects
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U5.2b (m5-effects-b).  Ports of Daggerfall Unity's
 * Game/MagicAndEffects/Effects/Thaumaturgy (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop, https://github.com/Interkarma/daggerfall-unity):
 * CharmEffect.cs, DetectEffect.cs (the private abstract base),
 * DetectEnemy.cs, DetectMagic.cs, DetectTreasure.cs, Identify.cs,
 * Levitate.cs, PacifyEffect.cs, SpellReflection.cs, SpellResistance.cs,
 * WaterWalking.cs.
 *
 * Detection follows DFU's PlayerGPS.GetNearbyObjects (14 m; enemies,
 * entities with live effects, loot containers that hold something) and
 * keeps load ids, so positions follow floating origin shifts until the
 * next magic round.  Identify waits for the player's choice like DFU's
 * trade window in identify mode (lf_effects_find_choice()).  Levitate
 * and Water Walking raise the flags the player motor reads.  Spell
 * Reflection and Spell Resistance only run: the manager's assignment
 * rolls their chance (DFU TryReflection / TryResistance).  See
 * docs/magic/thaumaturgy.org.
 */

#include "librefall.h"
#include "magic/effects/lf-effects-b-private.h"

#include <math.h>

/* ================================================================== */
/* Charm (DFU CharmEffect.cs)                                          */

#define LF_TYPE_CHARM_EFFECT (lf_charm_effect_get_type())
G_DECLARE_FINAL_TYPE(LfCharmEffect, lf_charm_effect, LF, CHARM_EFFECT, LfEffect)

struct _LfCharmEffect {
	LfEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(LfCharmEffect, lf_charm_effect, LF_TYPE_EFFECT)

/*
 * DFU MagicRound: a class enemy (not a monstrous humanoid) stops being
 * hostile.  Charming NPCs for reactions arrives with M6's dialogue.
 */
static void
charm_magic_round(LfEffect *effect)
{
	LfEntity *host;

	LF_EFFECT_CLASS(lf_charm_effect_parent_class)->magic_round(effect);
	host = lf_effect_get_entity(effect);
	if (host == NULL || !LF_IS_ENEMY(host) || lf_entity_get_kind(host) != LF_ENTITY_KIND_CLASS)
		return;
	lf_enemy_set_hostile(LF_ENEMY(host), FALSE);
}

static void
lf_charm_effect_class_init(LfCharmEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->magic_round = charm_magic_round;
}

static void
lf_charm_effect_init(LfCharmEffect *self)
{
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(LF_EFFECT(self));
	lf_effect_properties_set_key(props, "Charm");
	props->classic_key = lf_magic_make_classic_key(34, LF_MAGIC_SUBGROUP_NONE,
	                                               LF_MAGIC_FAMILY_SPELLS);
	lf_effect_properties_set_names(props, "Charm", NULL);
	props->spellmaker_text = 1589;
	props->spellbook_text = 1289;
	props->support_chance = TRUE;
	props->allowed_targets = LF_EFFECT_TARGETS_OTHER;
	props->allowed_elements = LF_EFFECT_ELEMENTS_ALL;
	props->allowed_stations = LF_MAGIC_STATION_SPELLMAKER;
	props->magic_skill = LF_SKILL_THAUMATURGY;
	lf_effects_set_costs(&props->chance_costs, 40.0f, 60.0f);
}

/* ================================================================== */
/* DetectEffect (DFU DetectEffect.cs, abstract)                        */

typedef enum {
	DETECT_ENEMY,
	DETECT_MAGIC,
	DETECT_TREASURE
} DetectKind;

/* one object found: an entity or a loot container, by load id */
typedef struct {
	gboolean container;
	guint64  load_id;
} Detected;

#define LF_TYPE_DETECT_EFFECT (lf_detect_effect_get_type())
G_GNUC_INTERNAL GType lf_detect_effect_get_type(void) G_GNUC_CONST;
G_DECLARE_DERIVABLE_TYPE(LfDetectEffect, lf_detect_effect, LF, DETECT_EFFECT, LfIncumbentEffect)

struct _LfDetectEffectClass {
	LfIncumbentEffectClass parent_class;

	DetectKind kind;
};

typedef struct {
	GArray *detected;   /* Detected (DFU DetectedObjects) */
} LfDetectEffectPrivate;

G_DEFINE_ABSTRACT_TYPE_WITH_PRIVATE(LfDetectEffect, lf_detect_effect, LF_TYPE_INCUMBENT_EFFECT)

static LfDetectEffectPrivate *
detect_priv(LfDetectEffect *self)
{
	return (LfDetectEffectPrivate *)lf_detect_effect_get_instance_private(self);
}

static gboolean
within_range(
	const gfloat *a,
	const gfloat *b
){
	gfloat dx;
	gfloat dy;
	gfloat dz;

	dx = a[0] - b[0];
	dy = a[1] - b[1];
	dz = a[2] - b[2];
	return sqrtf(dx * dx + dy * dy + dz * dz) < LF_EFFECTS_B_NEARBY_RANGE;
}

/* DFU PlayerGPS.GetEntityFlags for one kind */
static gboolean
entity_matches(
	LfEntity   *entity,
	DetectKind  kind
){
	if (lf_entity_is_dead(entity))
		return FALSE;
	if (kind == DETECT_ENEMY)
		return LF_IS_ENEMY(entity);
	/* "magic": the entity has live effects */
	if (kind == DETECT_MAGIC)
		return lf_effect_manager_get_effect_count(lf_entity_get_effects(entity)) > 0;
	return FALSE;
}

/* DFU MagicRound: DetectedObjects = GetNearbyObjects(flags) */
static void
detect_refresh(LfDetectEffect *self)
{
	LfDetectEffectPrivate *priv;
	LfEffectManager *manager;
	LfSession *session;
	LfEntity *host;
	DetectKind kind;
	gfloat here[3];
	guint i;

	priv = detect_priv(self);
	g_array_set_size(priv->detected, 0);
	manager = lf_effect_get_manager(LF_EFFECT(self));
	host = lf_effect_get_entity(LF_EFFECT(self));
	session = manager != NULL ? lf_effect_manager_get_session(manager) : NULL;
	if (session == NULL || host == NULL)
		return;
	kind = LF_DETECT_EFFECT_GET_CLASS(self)->kind;
	lf_entity_get_position(host, here);

	if (kind != DETECT_TREASURE && lf_session_get_entities(session) != NULL) {
		LfEntityManager *entities;

		entities = lf_session_get_entities(session);
		for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
			LfEntity *entity;
			Detected found;
			gfloat there[3];

			entity = lf_entity_manager_get_entity(entities, i);
			if (entity == host || !entity_matches(entity, kind))
				continue;
			lf_entity_get_position(entity, there);
			if (!within_range(here, there))
				continue;
			found.container = FALSE;
			found.load_id = lf_entity_get_load_id(entity);
			g_array_append_val(priv->detected, found);
		}
	}
	if (kind == DETECT_TREASURE && lf_session_get_loot(session) != NULL) {
		LfLootSystem *loot;

		loot = lf_session_get_loot(session);
		for (i = 0; i < lf_loot_system_get_count(loot); i++) {
			LfContainer *container;
			Detected found;
			gfloat there[3];

			container = lf_loot_system_get_container(loot, i);
			if (container == NULL ||
			    lf_item_collection_get_count(lf_container_get_items(container)) == 0)
				continue;
			lf_container_get_position(container, there);
			if (!within_range(here, there))
				continue;
			found.container = TRUE;
			found.load_id = lf_container_get_load_id(container);
			g_array_append_val(priv->detected, found);
		}
	}
}

static void
detect_magic_round(LfEffect *effect)
{
	LF_EFFECT_CLASS(lf_detect_effect_parent_class)->magic_round(effect);
	detect_refresh(LF_DETECT_EFFECT(effect));
}

/* DFU End: the compass forgets the detector */
static void
detect_end(LfEffect *effect)
{
	g_array_set_size(detect_priv(LF_DETECT_EFFECT(effect))->detected, 0);
	LF_EFFECT_CLASS(lf_detect_effect_parent_class)->end(effect);
}

static gboolean
detect_is_like_kind(
	LfIncumbentEffect *self,
	LfIncumbentEffect *other
){
	return G_TYPE_FROM_INSTANCE(self) == G_TYPE_FROM_INSTANCE(other);
}

static void
lf_detect_effect_finalize(GObject *object)
{
	g_array_unref(detect_priv(LF_DETECT_EFFECT(object))->detected);
	G_OBJECT_CLASS(lf_detect_effect_parent_class)->finalize(object);
}

static void
lf_detect_effect_class_init(LfDetectEffectClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_detect_effect_finalize;
	LF_EFFECT_CLASS(klass)->magic_round = detect_magic_round;
	LF_EFFECT_CLASS(klass)->end = detect_end;
	LF_INCUMBENT_EFFECT_CLASS(klass)->is_like_kind = detect_is_like_kind;
}

static void
lf_detect_effect_init(LfDetectEffect *self)
{
	detect_priv(self)->detected = g_array_new(FALSE, FALSE, sizeof(Detected));
}

/* the SetProperties of the three detects */
static void
detect_props(
	LfEffect    *effect,
	const gchar *key,
	guint        subgroup,
	const gchar *subgroup_name,
	gint         text,
	gfloat       offset_gold
){
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(effect);
	lf_effect_properties_set_key(props, key);
	props->classic_key = lf_magic_make_classic_key(39, subgroup, LF_MAGIC_FAMILY_SPELLS);
	lf_effect_properties_set_names(props, "Detect", subgroup_name);
	props->spellmaker_text = text;
	props->spellbook_text = text - 300;
	props->support_duration = TRUE;
	props->allowed_targets = LF_EFFECT_TARGET_CASTER;
	props->allowed_elements = LF_EFFECT_ELEMENT_MAGIC;
	props->allowed_stations = LF_MAGIC_STATION_SPELLMAKER;
	props->magic_skill = LF_SKILL_THAUMATURGY;
	lf_effect_costs_make(&props->duration_costs, 20.0f, 8.0f, offset_gold);
}

/* DFU DetectEnemy.cs */
#define LF_TYPE_DETECT_ENEMY_EFFECT (lf_detect_enemy_effect_get_type())
G_DECLARE_FINAL_TYPE(LfDetectEnemyEffect, lf_detect_enemy_effect, LF, DETECT_ENEMY_EFFECT,
                     LfDetectEffect)

struct _LfDetectEnemyEffect {
	LfDetectEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(LfDetectEnemyEffect, lf_detect_enemy_effect, LF_TYPE_DETECT_EFFECT)

static void
lf_detect_enemy_effect_class_init(LfDetectEnemyEffectClass *klass)
{
	LF_DETECT_EFFECT_CLASS(klass)->kind = DETECT_ENEMY;
}

static void
lf_detect_enemy_effect_init(LfDetectEnemyEffect *self)
{
	detect_props(LF_EFFECT(self), LF_EFFECTS_B_KEY_DETECT_ENEMY, 1, "Enemy", 1597, 200.0f);
}

/* DFU DetectMagic.cs */
#define LF_TYPE_DETECT_MAGIC_EFFECT (lf_detect_magic_effect_get_type())
G_DECLARE_FINAL_TYPE(LfDetectMagicEffect, lf_detect_magic_effect, LF, DETECT_MAGIC_EFFECT,
                     LfDetectEffect)

struct _LfDetectMagicEffect {
	LfDetectEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(LfDetectMagicEffect, lf_detect_magic_effect, LF_TYPE_DETECT_EFFECT)

static void
lf_detect_magic_effect_class_init(LfDetectMagicEffectClass *klass)
{
	LF_DETECT_EFFECT_CLASS(klass)->kind = DETECT_MAGIC;
}

static void
lf_detect_magic_effect_init(LfDetectMagicEffect *self)
{
	detect_props(LF_EFFECT(self), LF_EFFECTS_B_KEY_DETECT_MAGIC, 0, "Magic", 1596, 200.0f);
}

/* DFU DetectTreasure.cs */
#define LF_TYPE_DETECT_TREASURE_EFFECT (lf_detect_treasure_effect_get_type())
G_DECLARE_FINAL_TYPE(LfDetectTreasureEffect, lf_detect_treasure_effect, LF,
                     DETECT_TREASURE_EFFECT, LfDetectEffect)

struct _LfDetectTreasureEffect {
	LfDetectEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(LfDetectTreasureEffect, lf_detect_treasure_effect, LF_TYPE_DETECT_EFFECT)

static void
lf_detect_treasure_effect_class_init(LfDetectTreasureEffectClass *klass)
{
	LF_DETECT_EFFECT_CLASS(klass)->kind = DETECT_TREASURE;
}

static void
lf_detect_treasure_effect_init(LfDetectTreasureEffect *self)
{
	detect_props(LF_EFFECT(self), LF_EFFECTS_B_KEY_DETECT_TREASURE, 2, "Treasure", 1598,
	             160.0f);
}

/* --- queries --- */

static LfDetectEffect *
find_detect(
	LfEffectManager *manager,
	const gchar     *key
){
	LfEffect *effect;

	effect = lf_effect_manager_find_incumbent(manager, key);
	if (effect == NULL || !LF_IS_DETECT_EFFECT(effect) || lf_effect_has_ended(effect))
		return NULL;
	return LF_DETECT_EFFECT(effect);
}

guint
lf_effects_get_detected_count(
	LfEffectManager *manager,
	const gchar     *key
){
	LfDetectEffect *detect;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), 0);
	g_return_val_if_fail(key != NULL, 0);

	detect = find_detect(manager, key);
	return detect != NULL ? detect_priv(detect)->detected->len : 0;
}

gboolean
lf_effects_get_detected_position(
	LfEffectManager *manager,
	const gchar     *key,
	guint            index,
	gfloat          *position
){
	LfDetectEffect *detect;
	LfSession *session;
	const Detected *found;

	g_return_val_if_fail(LF_IS_EFFECT_MANAGER(manager), FALSE);
	g_return_val_if_fail(key != NULL, FALSE);
	g_return_val_if_fail(position != NULL, FALSE);

	detect = find_detect(manager, key);
	session = lf_effect_manager_get_session(manager);
	if (detect == NULL || session == NULL || index >= detect_priv(detect)->detected->len)
		return FALSE;
	found = &g_array_index(detect_priv(detect)->detected, Detected, index);
	if (found->container) {
		LfContainer *container;

		container = lf_session_get_loot(session) != NULL ?
		            lf_loot_system_find(lf_session_get_loot(session), found->load_id) : NULL;
		if (container == NULL)
			return FALSE;
		lf_container_get_position(container, position);
		return TRUE;
	} else {
		LfEntity *entity;

		entity = lf_session_get_entities(session) != NULL ?
		         lf_entity_manager_find(lf_session_get_entities(session), found->load_id) : NULL;
		if (entity == NULL)
			return FALSE;
		lf_entity_get_position(entity, position);
		return TRUE;
	}
}

/* ================================================================== */
/* Identify (DFU Identify.cs)                                          */

#define LF_TYPE_IDENTIFY_EFFECT (lf_identify_effect_get_type())
G_DECLARE_FINAL_TYPE(LfIdentifyEffect, lf_identify_effect, LF, IDENTIFY_EFFECT, LfChoiceEffect)

struct _LfIdentifyEffect {
	LfChoiceEffect parent_instance;

	gint cost;   /* DFU IdentifySpellCost: spell points per item */
};

G_DEFINE_FINAL_TYPE(LfIdentifyEffect, lf_identify_effect, LF_TYPE_CHOICE_EFFECT)

/* the host's unidentified items (transfer full) */
static GPtrArray *
unidentified_items(LfEffect *effect)
{
	GPtrArray *items;
	LfItemCollection *collection;
	LfEntity *host;
	guint i;

	items = g_ptr_array_new_with_free_func(g_object_unref);
	host = lf_effect_get_entity(effect);
	if (host == NULL)
		return items;
	collection = lf_entity_get_items(host);
	for (i = 0; i < lf_item_collection_get_count(collection); i++) {
		LfItem *item;

		item = lf_item_collection_get_item(collection, i);
		if (!lf_item_is_identified(item))
			g_ptr_array_add(items, g_object_ref(item));
	}
	return items;
}

/*
 * DFU Start: the effect's spell point cost goes back to the caster (it is
 * paid per item instead); the identify prompt opens for a player host.
 */
static void
identify_start(
	LfEffect        *effect,
	LfEffectManager *manager,
	LfEntity        *caster
){
	LfIdentifyEffect *self;
	gint spell_points;

	self = LF_IDENTIFY_EFFECT(effect);
	LF_EFFECT_CLASS(lf_identify_effect_parent_class)->start(effect, manager, caster);
	lf_magic_effect_costs(lf_effect_get_properties(effect), lf_effect_get_settings(effect),
	                      caster, NULL, &spell_points);
	self->cost = MAX(spell_points, LF_EFFECT_MANAGER_MIN_CAST_COST);
	if (caster != NULL)
		lf_entity_set_magicka(caster, lf_entity_get_magicka(caster) + self->cost);
	if (lf_effects_b_host_is_player(effect))
		lf_choice_effect_set_pending(LF_CHOICE_EFFECT(effect), TRUE);
}

static GPtrArray *
identify_get_choices(LfChoiceEffect *self)
{
	g_autoptr(GPtrArray) items = NULL;
	GPtrArray *labels;
	guint i;

	items = unidentified_items(LF_EFFECT(self));
	labels = g_ptr_array_new_with_free_func(g_free);
	for (i = 0; i < items->len; i++)
		g_ptr_array_add(labels, lf_item_get_name(LF_ITEM(g_ptr_array_index(items, i))));
	return labels;
}

/*
 * DFU DaggerfallTradeWindow (identify spell mode): each item costs the
 * spell points and succeeds on the effect's chance; the window stays
 * open for more.
 */
static gboolean
identify_choose(
	LfChoiceEffect  *choice,
	guint            index,
	GError         **error
){
	g_autoptr(GPtrArray) items = NULL;
	LfIdentifyEffect *self;
	LfEntity *host;
	LfItem *item;

	self = LF_IDENTIFY_EFFECT(choice);
	host = lf_effect_get_entity(LF_EFFECT(self));
	items = unidentified_items(LF_EFFECT(self));
	item = LF_ITEM(g_ptr_array_index(items, index));
	if (host == NULL || lf_entity_get_magicka(host) < self->cost) {
		lf_effects_b_message(LF_EFFECT(self), LF_MAGIC_MSG_NO_SPELL_POINTS);
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "Identify: %d spell points are needed", self->cost);
		return FALSE;
	}
	lf_entity_set_magicka(host, lf_entity_get_magicka(host) - self->cost);
	if (lf_random_success_roll(lf_effect_manager_get_random(lf_effect_get_manager(
		LF_EFFECT(self))), lf_effect_get_chance_value(LF_EFFECT(self)))) {
		lf_item_set_identified(item, TRUE);
		lf_effects_b_message(LF_EFFECT(self), LF_EFFECTS_B_MSG_IDENTIFIED);
	} else {
		lf_effects_b_message(LF_EFFECT(self), LF_EFFECTS_B_MSG_NOT_IDENTIFIED);
	}
	return TRUE;
}

static void
lf_identify_effect_class_init(LfIdentifyEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->start = identify_start;
	LF_CHOICE_EFFECT_CLASS(klass)->get_choices = identify_get_choices;
	LF_CHOICE_EFFECT_CLASS(klass)->choose = identify_choose;
}

static void
lf_identify_effect_init(LfIdentifyEffect *self)
{
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(LF_EFFECT(self));
	lf_effect_properties_set_key(props, "Identify");
	props->classic_key = lf_magic_make_classic_key(40, LF_MAGIC_SUBGROUP_NONE,
	                                               LF_MAGIC_FAMILY_SPELLS);
	lf_effect_properties_set_names(props, "Identify", NULL);
	props->spellmaker_text = 1599;
	props->spellbook_text = 1299;
	props->support_chance = TRUE;
	props->chance_function = LF_CHANCE_FUNCTION_CUSTOM;
	props->allowed_targets = LF_EFFECT_TARGET_CASTER;
	props->allowed_elements = LF_EFFECT_ELEMENT_MAGIC;
	props->allowed_stations = LF_MAGIC_STATION_SPELLMAKER;
	props->magic_skill = LF_SKILL_THAUMATURGY;
	/* MakeEffectCosts(40, 100, 28): 28 gold offset */
	lf_effect_costs_make(&props->chance_costs, 40.0f, 100.0f, 28.0f);
	self->cost = LF_EFFECT_MANAGER_MIN_CAST_COST;
}

/* ================================================================== */
/* Levitate (DFU Levitate.cs)                                          */

#define LF_TYPE_LEVITATE_EFFECT (lf_levitate_effect_get_type())
G_DECLARE_FINAL_TYPE(LfLevitateEffect, lf_levitate_effect, LF, LEVITATE_EFFECT, LfFlagEffect)

struct _LfLevitateEffect {
	LfFlagEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(LfLevitateEffect, lf_levitate_effect, LF_TYPE_FLAG_EFFECT)

static void
lf_levitate_effect_class_init(LfLevitateEffectClass *klass)
{
	/* the player motor flies while the flag is up (DFU LevitateMotor);
	 * enemies read it in their AI (DFU EnemyMotor.IsLevitating) */
	LF_FLAG_EFFECT_CLASS(klass)->flag = LF_ENTITY_EFFECT_FLAGS_LEVITATING;
	LF_FLAG_EFFECT_CLASS(klass)->bind_world = TRUE;
}

static void
lf_levitate_effect_init(LfLevitateEffect *self)
{
	LfEffectProperties *props;

	props = lf_effects_b_flag_props(LF_EFFECT(self), LF_EFFECTS_B_KEY_LEVITATE, 14,
	                                LF_MAGIC_SUBGROUP_NONE, "Levitate", 1562);
	props->allowed_targets = LF_EFFECT_TARGET_CASTER;
	props->allowed_elements = LF_EFFECT_ELEMENT_MAGIC;
	props->allowed_stations = LF_MAGIC_STATION_SPELLMAKER | LF_MAGIC_STATION_POTION_MAKER;
	props->magic_skill = LF_SKILL_THAUMATURGY;
	lf_effects_set_costs(&props->duration_costs, 60.0f, 100.0f);
}

/* ================================================================== */
/* Pacify (DFU PacifyEffect.cs, four variants)                         */

#define PACIFY_VARIANTS (4)

/* DFU subGroupTextKeys and the enemy group of each variant */
static const gchar *const pacify_names[PACIFY_VARIANTS] = {
	"Animal", "Undead", "Humanoid", "Daedra"
};

static const LfEnemyGroup pacify_groups[PACIFY_VARIANTS] = {
	LF_ENEMY_GROUP_ANIMALS, LF_ENEMY_GROUP_UNDEAD, LF_ENEMY_GROUP_HUMANOID, LF_ENEMY_GROUP_DAEDRA
};

/* DFU SetVariantProperties: MakeEffectCosts(a, b, offset) per group */
static const gfloat pacify_costs[PACIFY_VARIANTS][3] = {
	{ 60.0f, 100.0f, 160.0f },
	{ 80.0f, 140.0f, 60.0f },
	{ 80.0f, 140.0f, 60.0f },
	{ 60.0f, 120.0f, 36.0f }
};

#define LF_TYPE_PACIFY_EFFECT (lf_pacify_effect_get_type())
G_DECLARE_FINAL_TYPE(LfPacifyEffect, lf_pacify_effect, LF, PACIFY_EFFECT, LfEffect)

struct _LfPacifyEffect {
	LfEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(LfPacifyEffect, lf_pacify_effect, LF_TYPE_EFFECT)

static void
pacify_set_variant(
	LfEffect *effect,
	gint      variant
){
	g_autofree gchar *key = NULL;
	LfEffectProperties *props;

	variant = CLAMP(variant, 0, PACIFY_VARIANTS - 1);
	props = lf_effect_get_properties_mut(effect);
	key = g_strdup_printf("Pacify-%s", pacify_names[variant]);
	lf_effect_properties_set_key(props, key);
	props->classic_key = lf_magic_make_classic_key(33, (guint)variant, LF_MAGIC_FAMILY_SPELLS);
	lf_effect_properties_set_names(props, "Pacify", pacify_names[variant]);
	props->spellmaker_text = 1585 + variant;
	props->spellbook_text = 1285 + variant;
	lf_effect_costs_make(&props->chance_costs, pacify_costs[variant][0],
	                     pacify_costs[variant][1], pacify_costs[variant][2]);
}

/*
 * DFU MagicRound: a monster of the variant's group stops being hostile
 * (Pacify Humanoid works on monstrous humanoids, not class enemies).
 */
static void
pacify_magic_round(LfEffect *effect)
{
	LfEntity *host;
	gint variant;

	LF_EFFECT_CLASS(lf_pacify_effect_parent_class)->magic_round(effect);
	host = lf_effect_get_entity(effect);
	if (host == NULL || !LF_IS_ENEMY(host) || lf_entity_get_kind(host) != LF_ENTITY_KIND_MONSTER)
		return;
	variant = CLAMP(lf_effect_get_current_variant(effect), 0, PACIFY_VARIANTS - 1);
	if ((lf_enemy_get_definition(LF_ENEMY(host)) != NULL
	     ? lf_formulas_enemy_group(lf_enemy_get_definition(LF_ENEMY(host)))
	     : lf_formulas_monster_enemy_group(lf_enemy_get_mobile_id(LF_ENEMY(host)))) ==
	    pacify_groups[variant])
		lf_enemy_set_hostile(LF_ENEMY(host), FALSE);
}

static void
lf_pacify_effect_class_init(LfPacifyEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->set_variant = pacify_set_variant;
	LF_EFFECT_CLASS(klass)->magic_round = pacify_magic_round;
}

static void
lf_pacify_effect_init(LfPacifyEffect *self)
{
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(LF_EFFECT(self));
	props->support_chance = TRUE;
	props->allowed_targets = LF_EFFECT_TARGETS_OTHER;
	props->allowed_elements = LF_EFFECT_ELEMENT_MAGIC;
	props->allowed_stations = LF_MAGIC_STATION_SPELLMAKER;
	props->magic_skill = LF_SKILL_THAUMATURGY;
	lf_effect_set_variant_count(LF_EFFECT(self), PACIFY_VARIANTS);
	pacify_set_variant(LF_EFFECT(self), 0);
}

/* ================================================================== */
/* Spell Reflection and Spell Resistance                               */

/* the SetProperties of both: incumbents with a custom chance */
static void
spell_guard_props(
	LfEffect    *effect,
	const gchar *key,
	guint        group,
	const gchar *group_name,
	gint         text,
	gfloat       cost_a,
	gfloat       cost_b
){
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(effect);
	lf_effect_properties_set_key(props, key);
	props->classic_key = lf_magic_make_classic_key(group, LF_MAGIC_SUBGROUP_NONE,
	                                               LF_MAGIC_FAMILY_SPELLS);
	lf_effect_properties_set_names(props, group_name, NULL);
	props->spellmaker_text = text;
	props->spellbook_text = text - 300;
	props->support_duration = TRUE;
	props->support_chance = TRUE;
	props->chance_function = LF_CHANCE_FUNCTION_CUSTOM;
	props->allowed_targets = LF_EFFECT_TARGETS_ALL;
	props->allowed_elements = LF_EFFECT_ELEMENT_MAGIC;
	props->allowed_stations = LF_MAGIC_STATION_SPELLMAKER;
	props->magic_skill = LF_SKILL_THAUMATURGY;
	lf_effects_set_costs(&props->duration_costs, cost_a, cost_b);
	lf_effects_set_costs(&props->chance_costs, cost_a, cost_b);
}

/* DFU SpellReflection.cs (IsLikeKind: the same key, the default) */
#define LF_TYPE_SPELL_REFLECTION_EFFECT (lf_spell_reflection_effect_get_type())
G_DECLARE_FINAL_TYPE(LfSpellReflectionEffect, lf_spell_reflection_effect, LF,
                     SPELL_REFLECTION_EFFECT, LfIncumbentEffect)

struct _LfSpellReflectionEffect {
	LfIncumbentEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(LfSpellReflectionEffect, lf_spell_reflection_effect,
                    LF_TYPE_INCUMBENT_EFFECT)

static void
lf_spell_reflection_effect_class_init(LfSpellReflectionEffectClass *klass)
{
	(void)klass;
}

static void
lf_spell_reflection_effect_init(LfSpellReflectionEffect *self)
{
	spell_guard_props(LF_EFFECT(self), LF_EFFECT_KEY_SPELL_REFLECTION, 21, "Spell Reflection",
	                  1569, 28.0f, 140.0f);
}

/* DFU SpellResistance.cs */
#define LF_TYPE_SPELL_RESISTANCE_EFFECT (lf_spell_resistance_effect_get_type())
G_DECLARE_FINAL_TYPE(LfSpellResistanceEffect, lf_spell_resistance_effect, LF,
                     SPELL_RESISTANCE_EFFECT, LfIncumbentEffect)

struct _LfSpellResistanceEffect {
	LfIncumbentEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(LfSpellResistanceEffect, lf_spell_resistance_effect,
                    LF_TYPE_INCUMBENT_EFFECT)

static void
lf_spell_resistance_effect_class_init(LfSpellResistanceEffectClass *klass)
{
	(void)klass;
}

static void
lf_spell_resistance_effect_init(LfSpellResistanceEffect *self)
{
	spell_guard_props(LF_EFFECT(self), LF_EFFECT_KEY_SPELL_RESISTANCE, 22, "Spell Resistance",
	                  1570, 20.0f, 100.0f);
}

/* ================================================================== */
/* Water Walking (DFU WaterWalking.cs)                                 */

#define LF_TYPE_WATER_WALKING_EFFECT (lf_water_walking_effect_get_type())
G_DECLARE_FINAL_TYPE(LfWaterWalkingEffect, lf_water_walking_effect, LF, WATER_WALKING_EFFECT,
                     LfFlagEffect)

struct _LfWaterWalkingEffect {
	LfFlagEffect parent_instance;
};

G_DEFINE_FINAL_TYPE(LfWaterWalkingEffect, lf_water_walking_effect, LF_TYPE_FLAG_EFFECT)

static void
lf_water_walking_effect_class_init(LfWaterWalkingEffectClass *klass)
{
	LF_FLAG_EFFECT_CLASS(klass)->flag = LF_ENTITY_EFFECT_FLAGS_WATER_WALKING;
	LF_FLAG_EFFECT_CLASS(klass)->bind_world = TRUE;
}

static void
lf_water_walking_effect_init(LfWaterWalkingEffect *self)
{
	LfEffectProperties *props;

	props = lf_effects_b_flag_props(LF_EFFECT(self), "WaterWalking", 31, LF_MAGIC_SUBGROUP_NONE,
	                                "Water Walking", 1583);
	props->allowed_targets = LF_EFFECT_TARGETS_ALL;
	props->allowed_elements = LF_EFFECT_ELEMENT_MAGIC;
	props->allowed_stations = LF_MAGIC_STATION_SPELLMAKER | LF_MAGIC_STATION_POTION_MAKER;
	props->magic_skill = LF_SKILL_THAUMATURGY;
	lf_effects_set_costs(&props->duration_costs, 20.0f, 8.0f);
}

/* ================================================================== */

void
lf_effects_register_thaumaturgy(LfEffectRegistry *registry)
{
	g_return_if_fail(LF_IS_EFFECT_REGISTRY(registry));

	/* DFU's directory order (DetectEffect is abstract) */
	lf_effects_register_one(registry, LF_TYPE_CHARM_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_DETECT_ENEMY_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_DETECT_MAGIC_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_DETECT_TREASURE_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_IDENTIFY_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_LEVITATE_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_PACIFY_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_SPELL_REFLECTION_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_SPELL_RESISTANCE_EFFECT);
	lf_effects_register_one(registry, LF_TYPE_WATER_WALKING_EFFECT);
}
