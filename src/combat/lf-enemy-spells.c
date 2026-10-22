/*
 * lf-enemy-spells.c - enemies that cast spells
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The spells of spellcasting monsters and class enemies and the choice
 * of what to cast:
 *
 *   assign  EnemyEntity.SetEnemySpells: the monster's list, or a
 *           spellcasting class enemy's list by level / 3, converted from
 *           the user's SPELLS.STD; spell points 10 x level + 100 and
 *           80 in every magic school;
 *   choose  EnemyMotor.CanCastTouchSpell (within melee reach: touch and
 *           caster-only spells, classic; touch and area around caster
 *           with enhanced combat AI) and CanCastRangedSpell (6 .. 51.2 m
 *           with a clear line: target at range and area at range); one of
 *           them at random, not when the target already carries all of
 *           its effects (EffectsAlreadyOnTarget; for caster-only spells
 *           the caster); none without spell points;
 *   cast    SetReadySpell (enemies are not refused for points) and
 *           CastReadySpell, which releases at once for enemies
 *           (EnemyCastReadySpell); the sprite plays its spell animation.
 *
 * Spell lists and spell point numbers are in
 * data/tables/enemy-spells.yaml.  Spell points come from a copy of the
 * enemy's career whose spell point multiplier makes Intelligence x
 * multiplier the classic 10 x level + 100: librefall derives maximum
 * magicka from the career, and a restored enemy keeps the saved
 * maximum.
 *
 * Ported from Daggerfall Unity (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop): EnemyEntity.cs, EnemyMotor.cs (DoRangedAttack,
 * DoTouchSpell, CanCastRangedSpell, CanCastTouchSpell,
 * EffectsAlreadyOnTarget, HasClearPathToShootProjectile).  See
 * docs/licenses.org and docs/combat/spells.org.
 */

#include "librefall.h"
#include "combat/lf-casting-private.h"
#include "entity/lf-entity-private.h"

#include <math.h>

#define TABLE "enemy-spells"

/* the integers of a table sequence node (av of int64) */
static void
append_ints(
	GArray   *out,
	GVariant *sequence
){
	gsize i;

	if (sequence == NULL || !g_variant_is_of_type(sequence, G_VARIANT_TYPE("av")))
		return;
	for (i = 0; i < g_variant_n_children(sequence); i++) {
		g_autoptr(GVariant) boxed = NULL;
		g_autoptr(GVariant) value = NULL;
		gint id;

		boxed = g_variant_get_child_value(sequence, i);
		value = g_variant_get_variant(boxed);
		if (!g_variant_is_of_type(value, G_VARIANT_TYPE_INT64))
			continue;
		id = (gint)g_variant_get_int64(value);
		g_array_append_val(out, id);
	}
}

static gint
table_int(
	const gchar *path,
	gint         fallback
){
	gint64 value;

	if (!lf_tables_lookup_int(lf_tables_get_default(), TABLE, path, &value))
		return fallback;
	return (gint)value;
}

GArray *
lf_enemy_spells_get_list(
	gint     mobile_id,
	gint     level,
	gboolean casts_spells
){
	GArray *ids;
	guint i;

	ids = g_array_new(FALSE, FALSE, sizeof(gint));

	/* --- monsters: their own list (mobile ids below 128) --- */
	if (mobile_id < 128) {
		for (i = 0; ; i++) {
			g_autofree gchar *id_path = NULL;
			g_autofree gchar *spells_path = NULL;
			g_autoptr(GVariant) spells = NULL;
			gint64 id;

			id_path = g_strdup_printf("monsters/%u/id", i);
			if (!lf_tables_lookup_int(lf_tables_get_default(), TABLE, id_path, &id))
				break;
			if ((gint)id != mobile_id)
				continue;
			spells_path = g_strdup_printf("monsters/%u/spells", i);
			spells = lf_tables_lookup(lf_tables_get_default(), TABLE, spells_path);
			append_ints(ids, spells);
			break;
		}
		return ids;
	}

	/* --- class enemies that cast: the set of their level --- */
	if (casts_spells) {
		g_autofree gchar *path = NULL;
		g_autoptr(GVariant) sets = NULL;
		g_autoptr(GVariant) spells = NULL;
		guint n_sets;
		guint set;

		sets = lf_tables_lookup(lf_tables_get_default(), TABLE, "class-sets");
		n_sets = sets != NULL && g_variant_is_of_type(sets, G_VARIANT_TYPE("av"))
		         ? (guint)g_variant_n_children(sets) : 0;
		if (n_sets == 0)
			return ids;
		set = (guint)MIN(MAX(level, 0) / 3, (gint)n_sets - 1);
		path = g_strdup_printf("class-sets/%u", set);
		spells = lf_tables_lookup(lf_tables_get_default(), TABLE, path);
		append_ints(ids, spells);
	}
	return ids;
}

gint
lf_enemy_spells_get_max_magicka(gint level)
{
	return table_int("spell-points-per-level", 10) * MAX(level, 0) +
	       table_int("spell-points-base", 100);
}

/*
 * The classic spell points: a copy of the career whose multiplier gives
 * Intelligence x multiplier = points (rounded up to the next whole
 * point by a hair, as lf_formulas_spell_points() floors).
 */
static void
give_spell_points(
	LfEntity *entity,
	gint      points
){
	LfCareer *career;
	gint intelligence;

	intelligence = lf_entity_get_permanent_attribute(entity, LF_ATTRIBUTE_INTELLIGENCE);
	if (intelligence <= 0)
		return;
	career = lf_entity_get_career(entity) != NULL ? lf_career_copy(lf_entity_get_career(entity))
	                                              : lf_career_new();
	career->spell_point_multiplier_value = ((gdouble)points + 0.001) / (gdouble)intelligence;
	lf_entity_set_career(entity, career);
	lf_career_unref(career);
	lf_entity_refresh_vital_maxima_private(entity);
	lf_entity_set_magicka(entity, lf_entity_get_max_magicka(entity));
}

gboolean
lf_enemy_spells_assign(
	LfEnemy  *enemy,
	LfMagic  *magic,
	GError  **error
){
	g_autoptr(GArray) ids = NULL;
	const LfMobileEnemy *definition;
	LfEffectRegistry *registry;
	LfSpellbook *book;
	LfEntity *entity;
	gint skill;
	guint learnt;
	guint i;

	g_return_val_if_fail(LF_IS_ENEMY(enemy), FALSE);
	g_return_val_if_fail(LF_IS_MAGIC(magic), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	entity = LF_ENTITY(enemy);
	definition = lf_enemy_get_definition(enemy);
	if (definition != NULL && definition->has_spellbook) {
		/* an enemy pack's Spellbook column: its own ids, or the class
		 * enemies' sets by level ("Class") */
		if (definition->spellbook_class) {
			ids = lf_enemy_spells_get_list(LF_MOBILE_ENEMY_FIRST_CLASS_ID, lf_entity_get_level(entity),
			                               TRUE);
		} else {
			ids = g_array_new(FALSE, FALSE, sizeof(gint));
			g_array_append_vals(ids, definition->spellbook,
			                    MIN(definition->n_spellbook, (guint)LF_MOBILE_ENEMY_MAX_SPELLS));
		}
	} else {
		ids = lf_enemy_spells_get_list(lf_enemy_get_mobile_id(enemy), lf_entity_get_level(entity),
		                               definition != NULL && definition->casts_spells);
	}
	if (ids->len == 0)
		return TRUE;

	/* --- SetEnemySpells: spell points and the schools --- */
	give_spell_points(entity, lf_enemy_spells_get_max_magicka(lf_entity_get_level(entity)));
	skill = table_int("school-skill", 80);
	lf_entity_set_skill(entity, LF_SKILL_DESTRUCTION, skill);
	lf_entity_set_skill(entity, LF_SKILL_RESTORATION, skill);
	lf_entity_set_skill(entity, LF_SKILL_ILLUSION, skill);
	lf_entity_set_skill(entity, LF_SKILL_ALTERATION, skill);
	lf_entity_set_skill(entity, LF_SKILL_THAUMATURGY, skill);
	lf_entity_set_skill(entity, LF_SKILL_MYSTICISM, skill);

	/* --- the spells from SPELLS.STD; missing ones are skipped (DFU logs
	 * them), so an install without SPELLS.STD gives no spells --- */
	registry = lf_magic_get_registry(magic);
	book = lf_entity_get_spellbook(entity);
	learnt = 0;
	for (i = 0; i < ids->len; i++) {
		g_autoptr(LfEffectBundleSettings) spell = NULL;
		g_autoptr(GError) local = NULL;
		gint id;

		id = g_array_index(ids, gint, i);
		spell = lf_effect_registry_classic_spell_settings(registry, id, &local);
		if (spell == NULL) {
			g_debug("enemy spells: %s: spell %d: %s", lf_entity_get_name(entity), id,
			        local != NULL ? local->message : "not available");
			continue;
		}
		lf_spellbook_add_spell(book, spell);
		learnt++;
	}
	g_debug("enemy spells: %s knows %u of %u spells", lf_entity_get_name(entity), learnt,
	        ids->len);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* choosing                                                             */

static gboolean
enhanced_ai(LfEntity *entity)
{
	LfSession *session;
	gboolean enhanced;

	session = lf_effect_manager_get_session(lf_entity_get_effects(entity));
	enhanced = FALSE;
	if (session != NULL && lf_session_get_config(session) != NULL)
		g_object_get(lf_session_get_config(session), "enhancements-enhanced-combat-ai", &enhanced,
		             NULL);
	return enhanced;
}

/* DFU EffectsAlreadyOnTarget: every effect of @spell already lives there */
static gboolean
effects_already_on(
	LfEntity                     *entity,
	const LfEffectBundleSettings *spell
){
	LfEffectManager *manager;
	guint i;

	manager = lf_entity_get_effects(entity);
	for (i = 0; i < spell->effects->len; i++) {
		const LfEffectEntry *entry;

		entry = (const LfEffectEntry *)g_ptr_array_index(spell->effects, i);
		if (!lf_effect_manager_has_effect(manager, entry->key))
			return FALSE;
	}
	return TRUE;
}

/*
 * DFU HasClearPathToShootProjectile: a missile's sphere from the
 * caster's centre towards the target meets the target first (the
 * world and other entities do not block it).
 */
static gboolean
clear_path(
	LfEntity *enemy,
	LfEntity *target
){
	LfSession *session;
	LfEntity *hit;
	gfloat origin[3];
	gfloat aim[3];
	gfloat direction[3];
	gfloat length;
	guint i;

	session = lf_effect_manager_get_session(lf_entity_get_effects(enemy));
	if (session == NULL)
		return TRUE;
	lf_casting_entity_centre(enemy, origin);
	lf_casting_entity_centre(target, aim);
	for (i = 0; i < 3; i++)
		direction[i] = aim[i] - origin[i];
	length = sqrtf(direction[0] * direction[0] + direction[1] * direction[1] +
	               direction[2] * direction[2]);
	if (length < 1e-4f)
		return TRUE;
	for (i = 0; i < 3; i++)
		direction[i] /= length;
	hit = lf_casting_sweep(session, origin, direction, LF_MISSILE_RADIUS, length + 1.0f, enemy,
	                       NULL, NULL);
	return hit == target;
}

LfEffectBundleSettings *
lf_enemy_spells_choose(
	LfEnemy  *enemy,
	LfEntity *target,
	gfloat    distance,
	LfRandom *random
){
	g_autoptr(GPtrArray) candidates = NULL;
	LfEffectBundleSettings *spell;
	LfSpellbook *book;
	LfEntity *entity;
	gboolean touch;
	gboolean ranged;
	gboolean enhanced;
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_ENEMY(enemy), NULL);
	g_return_val_if_fail(LF_IS_ENTITY(target), NULL);
	g_return_val_if_fail(LF_IS_RANDOM(random), NULL);

	entity = LF_ENTITY(enemy);
	if (lf_entity_get_magicka(entity) <= 0 || lf_entity_is_dead(entity))
		return NULL;
	book = lf_entity_get_spellbook(entity);
	count = lf_spellbook_get_count(book);
	if (count == 0)
		return NULL;

	/* --- which kind the distance allows --- */
	touch = distance <= LF_ENEMY_AI_MELEE_RANGE;
	ranged = distance > LF_CASTING_ENEMY_MIN_RANGED && distance < LF_CASTING_ENEMY_MAX_RANGED;
	if (!touch && !ranged)
		return NULL;
	enhanced = enhanced_ai(entity);

	candidates = g_ptr_array_new();
	for (i = 0; i < count; i++) {
		LfEffectTarget type;

		spell = lf_spellbook_get_spell(book, i);
		if (spell == NULL)
			continue;
		type = spell->target;
		if (touch && (type == LF_EFFECT_TARGET_TOUCH ||
		              (!enhanced && type == LF_EFFECT_TARGET_CASTER) ||
		              (enhanced && type == LF_EFFECT_TARGET_AREA_AROUND_CASTER)))
			g_ptr_array_add(candidates, spell);
		else if (ranged && (type == LF_EFFECT_TARGET_SINGLE_AT_RANGE ||
		                    type == LF_EFFECT_TARGET_AREA_AT_RANGE))
			g_ptr_array_add(candidates, spell);
	}
	if (candidates->len == 0)
		return NULL;

	/* --- one at random; useless (already there) or blocked: none --- */
	spell = (LfEffectBundleSettings *)g_ptr_array_index(
		candidates, (guint)lf_random_range(random, 0, (gint)candidates->len));
	if (effects_already_on(spell->target == LF_EFFECT_TARGET_CASTER ? entity : target, spell))
		return NULL;
	if (ranged && !touch && !clear_path(entity, target))
		return NULL;
	return spell;
}

gboolean
lf_enemy_spells_try_cast(
	LfEnemy    *enemy,
	LfSession  *session,
	LfEntity   *target,
	GError    **error
){
	LfEffectBundleSettings *spell;
	LfEffectManager *manager;
	LfMobileBillboard *billboard;
	LfEntity *entity;
	gfloat feet[3];
	gfloat target_feet[3];

	g_return_val_if_fail(LF_IS_ENEMY(enemy), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(LF_IS_ENTITY(target), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	entity = LF_ENTITY(enemy);
	manager = lf_entity_get_effects(entity);
	if (lf_entity_is_dead(entity) || lf_effect_manager_is_cast_in_progress(manager))
		return FALSE;
	lf_entity_get_position(entity, feet);
	lf_entity_get_position(target, target_feet);
	spell = lf_enemy_spells_choose(enemy, target, lf_entity_distance(feet, target_feet),
	                               lf_session_get_random(session));
	if (spell == NULL)
		return FALSE;

	/* --- ready (enemies pay what they have) and cast --- */
	if (!lf_effect_manager_set_ready_spell(manager, spell, FALSE, error))
		return FALSE;
	billboard = lf_enemy_get_billboard(enemy);
	if (billboard != NULL)
		lf_mobile_billboard_set_state(billboard, LF_MOBILE_STATE_SPELL, 0);
	if (!lf_effect_manager_cast_ready_spell(manager, error)) {
		lf_effect_manager_abort_ready_spell(manager);
		return FALSE;
	}
	return TRUE;
}
