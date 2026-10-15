/*
 * lf-death.c - what happens when an entity dies
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U3.5 (combat).  Ports Daggerfall Unity's EnemyDeath.CompleteDeath and
 * PlayerDeath.PlayerEntity_OnDeath (Copyright (C) 2009-2023 Daggerfall
 * Workshop, MIT License; see docs/licenses.org).  GPU-free: the corpse
 * billboard is a state of the enemy's LfMobileBillboard and the death
 * fade and screen belong to the presentation (LfSession::player-died).
 */

#include "librefall.h"
#include "combat/lf-combat-private.h"

/*
 * corpse_texture:
 * The corpse flat of a mobile (EnemyDeath: the female corpse texture
 * when the enemy is female and has one).
 */
static void
corpse_texture(
	LfEnemy *enemy,
	gint    *out_archive,
	gint    *out_record
){
	const LfMobileEnemy *definition;

	*out_archive = -1;
	*out_record = -1;
	definition = lf_enemy_get_definition(enemy);
	if (definition == NULL)
		return;
	if (lf_entity_get_gender(LF_ENTITY(enemy)) == LF_MOBILE_GENDER_FEMALE &&
	    definition->female_corpse_texture_archive > 0) {
		*out_archive = definition->female_corpse_texture_archive;
		*out_record = definition->female_corpse_texture_record;
		return;
	}
	*out_archive = definition->corpse_texture_archive;
	*out_record = definition->corpse_texture_record;
}

/*
 * enemy_died:
 * The corpse billboard, the lootable corpse container (the loot
 * system's, or a bare one when the loot system cannot make it), the
 * body-fall sound.
 */
static void
enemy_died(
	LfSession *session,
	LfEnemy   *enemy
){
	LfMobileBillboard *billboard;
	LfLootSystem *loot;
	LfContainer *corpse;
	gfloat position[3];

	billboard = lf_enemy_get_billboard(enemy);
	if (billboard != NULL)
		lf_mobile_billboard_set_corpse(billboard);

	lf_entity_get_position(LF_ENTITY(enemy), position);

	/* one corpse per enemy: a restored or repeated death keeps it */
	corpse = lf_enemy_get_corpse(enemy);
	loot = lf_session_get_loot(session);
	if (corpse == NULL && loot != NULL)
		corpse = lf_loot_system_add_corpse(loot, enemy);
	if (corpse == NULL && loot != NULL) {
		g_autoptr(LfContainer) bare = NULL;
		gint archive;
		gint record;

		bare = lf_container_new(LF_CONTAINER_KIND_CORPSE,
		                        lf_entity_get_load_id(LF_ENTITY(enemy)), position);
		lf_container_set_name(bare, lf_entity_get_name(LF_ENTITY(enemy)));
		corpse_texture(enemy, &archive, &record);
		if (archive >= 0)
			lf_container_set_texture(bare, archive, record);
		lf_container_set_entity(bare, LF_ENTITY(enemy));
		lf_loot_system_add(loot, bare);
		lf_enemy_set_corpse(enemy, bare);
		g_debug("corpse of '%s' without loot (the loot system made none)",
		        lf_entity_get_name(LF_ENTITY(enemy)));
	}

	lf_session_play_sound(session, LF_COMBAT_CLIP_BODY_FALL, position, 1.0f);
}

/*
 * player_died:
 * The player-died hook and the classic death cry; the session marks
 * the player dead after this returns.
 */
static void
player_died(
	LfSession *session,
	LfEntity  *player,
	LfEntity  *killer
){
	LfHookBus *hooks;
	gfloat position[3];

	lf_entity_get_position(player, position);
	hooks = lf_session_get_hooks(session);
	if (hooks != NULL) {
		g_autoptr(LfHookEvent) event = NULL;

		event = lf_hook_event_new(LF_HOOK_PLAYER_DIED);
		if (killer != NULL) {
			lf_hook_event_set_int(event, "killer-load-id",
			                      (gint64)lf_entity_get_load_id(killer));
			lf_hook_event_set_string(event, "killer-name", lf_entity_get_name(killer));
		}
		lf_hook_event_set_double(event, "x", position[0]);
		lf_hook_event_set_double(event, "y", position[1]);
		lf_hook_event_set_double(event, "z", position[2]);
		lf_hook_event_set_subject(event, G_OBJECT(player));
		lf_hook_bus_emit(hooks, event);
	}
	lf_session_play_sound(session, LF_COMBAT_CLIP_PLAYER_DEATH, NULL, 1.0f);
}

void
lf_death_handle(
	LfSession *session,
	LfEntity  *entity,
	LfEntity  *killer
){
	g_return_if_fail(LF_IS_SESSION(session));
	g_return_if_fail(LF_IS_ENTITY(entity));
	g_return_if_fail(killer == NULL || LF_IS_ENTITY(killer));

	if (LF_IS_ENEMY(entity))
		enemy_died(session, LF_ENEMY(entity));
	else if (LF_IS_PLAYER(entity))
		player_died(session, entity, killer);
}
