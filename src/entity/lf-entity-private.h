/*
 * lf-entity-private.h - helpers shared by the entity sources
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.  Small helpers the entity, enemy,
 * billboard, AI and manager sources share: reading the GVariant shapes
 * YAML tables and save states use, and horizontal vector maths in
 * engine space (Y up, yaw 0 looks along +Z, yaw 90 along +X).
 */

#ifndef LF_ENTITY_PRIVATE_H
#define LF_ENTITY_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* --- GVariant readers (YAML tables map integers to x, sequences to av) --- */

/*
 * lf_entity_variant_get_int:
 * Reads any integer type (and integral doubles) of @value, unboxing a
 * "v".  Returns FALSE for anything else.
 */
G_GNUC_INTERNAL gboolean
lf_entity_variant_get_int(
	GVariant *value,
	gint64   *out
);

/* reads a double (any number type), unboxing "v" */
G_GNUC_INTERNAL gboolean
lf_entity_variant_get_double(
	GVariant *value,
	gdouble  *out
);

/*
 * lf_entity_variant_get_int_array:
 * Reads a sequence of integers ("av" of numbers, or "ax", "ai") into
 * @out (at most @max elements).  Returns FALSE when @value is no such
 * sequence or holds more than @max elements.
 */
G_GNUC_INTERNAL gboolean
lf_entity_variant_get_int_array(
	GVariant *value,
	gint     *out,
	guint     max,
	guint    *out_count
);

/*
 * lf_entity_dict_lookup:
 * The value of @key in the "a{sv}" @dict, unboxed; NULL when absent
 * or when @dict is no dictionary.  (transfer full)
 */
G_GNUC_INTERNAL GVariant *
lf_entity_dict_lookup(
	GVariant    *dict,
	const gchar *key
);

/* --- M5: the effect manager recomputes the vital maxima after summing
 * attribute modifiers (live Strength, Endurance, Intelligence) --- */
G_GNUC_INTERNAL void
lf_entity_refresh_vital_maxima_private(LfEntity *self);

/* --- hooks --- */

/* emits @event on the entity's hook bus; nothing without a bus */
G_GNUC_INTERNAL void
lf_entity_emit_hook_private(
	LfEntity    *self,
	LfHookEvent *event
);

/* --- the entity manager --- */

/*
 * lf_entity_manager_emit_sound_private:
 * Emits LfEntityManager::sound for @clip at @position (feet); clips
 * below 0 are ignored.
 */
G_GNUC_INTERNAL void
lf_entity_manager_emit_sound_private(
	LfEntityManager *self,
	gint             clip,
	const gfloat    *position
);

/* --- enemy AI --- */

/*
 * lf_enemy_ai_respond_private:
 * DFU PlayerEntity.SpawnCityGuard: the city watch answers a crime, so
 * it knows @target at once (MakeEnemyHostileToAttacker) and pursues
 * three times longer than usual before giving up.
 */
G_GNUC_INTERNAL void
lf_enemy_ai_respond_private(
	LfEnemyAi *self,
	LfEntity  *target
);

/*
 * lf_enemy_ai_classic_weight_private:
 * DFU GetEnemyEntityWeightInClassicUnits: the MONSTER weight (or 240 /
 * 350 for female / male humanoids) plus four times the items' weight
 * (knock-back, M12 poise weight classes).
 */
G_GNUC_INTERNAL gfloat
lf_enemy_ai_classic_weight_private(LfEnemy *enemy);

/* --- horizontal maths --- */

/* forward vector (x, z) of a yaw in degrees */
G_GNUC_INTERNAL void
lf_entity_yaw_forward(
	gfloat  yaw,
	gfloat *out_x,
	gfloat *out_z
);

/* the yaw in degrees looking from @from to @to (horizontal) */
G_GNUC_INTERNAL gfloat
lf_entity_yaw_towards(
	const gfloat *from,
	const gfloat *to
);

/* the signed difference @to - @from wrapped to -180 .. 180 */
G_GNUC_INTERNAL gfloat
lf_entity_angle_delta(
	gfloat from,
	gfloat to
);

/* horizontal (XZ) distance */
G_GNUC_INTERNAL gfloat
lf_entity_distance_xz(
	const gfloat *a,
	const gfloat *b
);

/* full 3D distance */
G_GNUC_INTERNAL gfloat
lf_entity_distance(
	const gfloat *a,
	const gfloat *b
);

G_END_DECLS

#endif /* LF_ENTITY_PRIVATE_H */
