/*
 * lf-entity-manager.h - the entities of the active space
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0); implemented by U3.3 (entities).  Spawning follows
 * Daggerfall Unity's RDBLayout (AddFixedRDBEnemy, AddRandomRDBEnemy) and
 * the per-scene persistence of SaveLoadManager's scene cache (MIT); see
 * docs/entity/manager.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ENTITY_MANAGER_H
#define LF_ENTITY_MANAGER_H

#include <glib-object.h>

#include "lf-types.h"
#include "assets/lf-assets.h"
#include "entity/lf-entity.h"
#include "entity/lf-enemy-catalog.h"
#include "world/lf-scene.h"

G_BEGIN_DECLS

#define LF_TYPE_ENTITY_MANAGER (lf_entity_manager_get_type())

G_DECLARE_FINAL_TYPE(LfEntityManager, lf_entity_manager, LF, ENTITY_MANAGER, GObject)

/**
 * LfEntityManager:
 *
 * Owns the enemies of the active #LfWorld space and remembers, per space
 * (lf_world_get_space_key()), what happened to them.  It follows
 * #LfWorld::space-changed by itself:
 *
 * 1. the old space's records are kept (dead or alive, health, position,
 *    by load id) and its enemies dropped;
 * 2. the new scene's #LfSceneSpawn list is walked: fixed enemies become
 *    their mobile id, random enemies a pick from
 *    lf_enemy_catalog_pick_random_encounter() seeded so the same marker
 *    always gives the same enemy for a save; each enemy gets the spawn's
 *    load id, is placed on the ground (lf_collision_world_probe_ground())
 *    and records of a previous visit are applied (dead enemies come back
 *    as corpses);
 * 3. %LF_HOOK_ENTITY_SPAWNED fires per enemy ("load-id", "mobile-id",
 *    "kind", "name", "x", "y", "z", "restored"; subject: the entity) and
 *    #LfEntityManager::entity-added.
 *
 * lf_entity_manager_update() runs every AI and billboard; dead enemies
 * stay as corpses.  Positions follow floating origin shifts through
 * lf_entity_manager_translate().  Without a catalog (no MONSTER.BSA) no
 * enemy spawns and everything else still works.
 *
 * It also turns the player's falls (%LF_HOOK_PLAYER_LANDED "damage")
 * and RDB trap actions (%LF_HOOK_ACTION_TRIGGERED of hurt21 .. hurt25,
 * Daggerfall Unity's DrainHealth21 / DrainHealth) into lf_entity_damage()
 * of the player (sources %LF_DAMAGE_SOURCE_FALL and
 * %LF_DAMAGE_SOURCE_ACTION).
 *
 * Signals: #LfEntityManager::entity-added (#LfEntity),
 * #LfEntityManager::entity-removed (#LfEntity),
 * #LfEntityManager::sound (clip int, x, y, z doubles): an enemy asks for
 * a DAGGER.SND clip at its feet (bark, attack); the session forwards it
 * to lf_session_play_sound().
 */

/**
 * lf_entity_manager_new:
 * @config: the configuration (`enhancements.*`)
 * @hooks: the hook bus
 * @world: (nullable): the world to follow; %NULL in unit tests
 * @catalog: (nullable): enemy definitions; %NULL spawns nothing
 * @random: the random source
 *
 * Returns: (transfer full): an empty manager
 */
LfEntityManager *
lf_entity_manager_new(
	LfConfig       *config,
	LfHookBus      *hooks,
	LfWorld        *world,
	LfEnemyCatalog *catalog,
	LfRandom       *random
);

/**
 * lf_entity_manager_set_player:
 * @self: an #LfEntityManager
 * @player: (nullable): the player, the default target
 */
void
lf_entity_manager_set_player(
	LfEntityManager *self,
	LfPlayer        *player
);

/**
 * lf_entity_manager_get_player:
 * @self: an #LfEntityManager
 *
 * Returns: (transfer none) (nullable): the player
 */
LfPlayer *
lf_entity_manager_get_player(LfEntityManager *self);

/**
 * lf_entity_manager_get_world:
 * @self: an #LfEntityManager
 *
 * Returns: (transfer none) (nullable): the world followed
 */
LfWorld *
lf_entity_manager_get_world(LfEntityManager *self);

/**
 * lf_entity_manager_get_collision_world:
 * @self: an #LfEntityManager
 *
 * Returns: (transfer none) (nullable): the collision world the AIs use
 */
LfCollisionWorld *
lf_entity_manager_get_collision_world(LfEntityManager *self);

/**
 * lf_entity_manager_set_collision_world:
 * @self: an #LfEntityManager
 * @collision: (nullable): collision for unit tests without a world
 */
void
lf_entity_manager_set_collision_world(
	LfEntityManager  *self,
	LfCollisionWorld *collision
);

/**
 * lf_entity_manager_get_config:
 * @self: an #LfEntityManager
 *
 * Returns: (transfer none): the configuration
 */
LfConfig *
lf_entity_manager_get_config(LfEntityManager *self);

/**
 * lf_entity_manager_get_hooks:
 * @self: an #LfEntityManager
 *
 * Returns: (transfer none): the hook bus
 */
LfHookBus *
lf_entity_manager_get_hooks(LfEntityManager *self);

/**
 * lf_entity_manager_get_random:
 * @self: an #LfEntityManager
 *
 * Returns: (transfer none): the random source
 */
LfRandom *
lf_entity_manager_get_random(LfEntityManager *self);

/**
 * lf_entity_manager_get_catalog:
 * @self: an #LfEntityManager
 *
 * Returns: (transfer none) (nullable): the enemy definitions
 */
LfEnemyCatalog *
lf_entity_manager_get_catalog(LfEntityManager *self);

/**
 * lf_entity_manager_add:
 * @self: an #LfEntityManager
 * @entity: an enemy (or NPC later); a reference is kept
 *
 * Adds an entity to the active space (sets its hook bus) and emits
 * %LF_HOOK_ENTITY_SPAWNED.
 */
void
lf_entity_manager_add(
	LfEntityManager *self,
	LfEntity        *entity
);

/**
 * lf_entity_manager_remove:
 * @self: an #LfEntityManager
 * @entity: an entity of the active space
 *
 * Returns: %TRUE when it was there
 */
gboolean
lf_entity_manager_remove(
	LfEntityManager *self,
	LfEntity        *entity
);

/**
 * lf_entity_manager_spawn_enemy:
 * @self: an #LfEntityManager
 * @mobile_id: which enemy
 * @feet: (array fixed-size=3): engine position
 * @error: return location for a #GError
 *
 * Creates an enemy at run time (scripts, tests) with a dynamic load id.
 *
 * Returns: (transfer none) (nullable): the enemy, or %NULL with
 *   %LF_ERROR_NOT_FOUND (unknown id or no catalog)
 */
LfEnemy *
lf_entity_manager_spawn_enemy(
	LfEntityManager  *self,
	gint              mobile_id,
	const gfloat     *feet,
	GError          **error
);

/**
 * lf_entity_manager_get_count:
 * @self: an #LfEntityManager
 *
 * Returns: entities of the active space (corpses included, the player
 *   not)
 */
guint
lf_entity_manager_get_count(LfEntityManager *self);

/**
 * lf_entity_manager_get_entity:
 * @self: an #LfEntityManager
 * @index: an index below lf_entity_manager_get_count()
 *
 * Returns: (transfer none) (nullable): the entity
 */
LfEntity *
lf_entity_manager_get_entity(
	LfEntityManager *self,
	guint            index
);

/**
 * lf_entity_manager_find:
 * @self: an #LfEntityManager
 * @load_id: a load id (%LF_ENTITY_PLAYER_LOAD_ID finds the player)
 *
 * Returns: (transfer none) (nullable): the entity
 */
LfEntity *
lf_entity_manager_find(
	LfEntityManager *self,
	guint64          load_id
);

/**
 * lf_entity_manager_get_alive_count:
 * @self: an #LfEntityManager
 *
 * Returns: living entities of the active space
 */
guint
lf_entity_manager_get_alive_count(LfEntityManager *self);

/**
 * lf_entity_manager_find_nearest:
 * @self: an #LfEntityManager
 * @position: (array fixed-size=3): engine position
 * @max_distance: search radius in metres
 * @alive_only: skip corpses
 * @out_distance: (out) (optional): distance to it
 *
 * Returns: (transfer none) (nullable): the nearest entity
 */
LfEntity *
lf_entity_manager_find_nearest(
	LfEntityManager *self,
	const gfloat    *position,
	gfloat           max_distance,
	gboolean         alive_only,
	gfloat          *out_distance
);

/**
 * lf_entity_manager_raycast:
 * @self: an #LfEntityManager
 * @origin: (array fixed-size=3): ray start
 * @direction: (array fixed-size=3): unit direction
 * @max_distance: ray length in metres
 * @alive_only: skip corpses
 * @out_distance: (out) (optional): distance along the ray
 *
 * The nearest entity whose upright cylinder (radius
 * %LF_ENEMY_AI_RADIUS, the billboard's height) the ray hits; world
 * geometry is not tested (callers compare with
 * lf_collision_world_raycast()).  Melee hit detection uses it.
 *
 * Returns: (transfer none) (nullable): the entity hit
 */
LfEntity *
lf_entity_manager_raycast(
	LfEntityManager *self,
	const gfloat    *origin,
	const gfloat    *direction,
	gfloat           max_distance,
	gboolean         alive_only,
	gfloat          *out_distance
);

/**
 * lf_entity_manager_update:
 * @self: an #LfEntityManager
 * @delta: seconds
 *
 * AI, movement, attacks and animation of every entity of the space.
 */
void
lf_entity_manager_update(
	LfEntityManager *self,
	gfloat           delta
);

/**
 * lf_entity_manager_translate:
 * @self: an #LfEntityManager
 * @offset: (array fixed-size=3): floating origin shift
 */
void
lf_entity_manager_translate(
	LfEntityManager *self,
	const gfloat    *offset
);

/**
 * lf_entity_manager_clear:
 * @self: an #LfEntityManager
 *
 * Drops the active space's entities and every remembered space (new
 * game, before a load).
 */
void
lf_entity_manager_clear(LfEntityManager *self);

/**
 * lf_entity_manager_save_state:
 * @self: an #LfEntityManager
 *
 * The records of every visited space, the active one refreshed first:
 * `a{sv}` with "spaces" (`a{sv}`: space key -> `a{sv}` load id string ->
 * lf_entity_save_state() of the enemy) and "next-dynamic-id".
 *
 * Returns: (transfer full): the state
 */
GVariant *
lf_entity_manager_save_state(LfEntityManager *self);

/**
 * lf_entity_manager_restore_state:
 * @self: an #LfEntityManager
 * @state: a state from lf_entity_manager_save_state()
 * @templates: (nullable): item templates for inventories
 * @error: return location for a #GError
 *
 * Replaces every remembered space; the active space is rebuilt from its
 * records (call it after the world restored the space).
 *
 * Returns: %TRUE on success; on %LF_ERROR_INVALID_DATA nothing changes
 */
gboolean
lf_entity_manager_restore_state(
	LfEntityManager      *self,
	GVariant             *state,
	LfItemTemplateTable  *templates,
	GError              **error
);

/**
 * lf_entity_manager_draw:
 * @self: an #LfEntityManager
 * @assets: the asset store
 * @eye: (array fixed-size=3): the camera
 *
 * Presentation only: draws every entity's billboard in the 3D pass.
 */
void
lf_entity_manager_draw(
	LfEntityManager *self,
	LfAssets        *assets,
	const gfloat    *eye
);

/**
 * lf_entity_manager_release_gpu:
 * @self: an #LfEntityManager
 *
 * Presentation only: drops every billboard's GPU data.
 */
void
lf_entity_manager_release_gpu(LfEntityManager *self);

/**
 * LfEntitySpawnFilter:
 * @manager: the manager
 * @spawn: the scene's marker the enemy is built for
 * @mobile_id: the mobile id the marker gave (fixed, or the random pick)
 * @user_data: the data given to lf_entity_manager_set_spawn_filter()
 *
 * Called for every enemy marker of the active space before its enemy
 * is built, deterministically (the same marker must give the same
 * answer on a load, the enemy keeps the marker's load id).
 *
 * Returns: the mobile id to build instead (@mobile_id to keep it); an
 *   aquatic id may replace a dry one wherever the filter's owner has
 *   water of its own (the sea's drowned dungeons)
 */
typedef gint (*LfEntitySpawnFilter)(
	LfEntityManager    *manager,
	const LfSceneSpawn *spawn,
	gint                mobile_id,
	gpointer            user_data
);

/**
 * lf_entity_manager_set_spawn_filter:
 * @self: an #LfEntityManager
 * @filter: (nullable) (scope notified): the filter, %NULL for none
 * @user_data: data for @filter (the caller keeps it alive until it
 *   clears the filter)
 *
 * The gaps unit (G6): lets a feature change which enemy a marker
 * builds, e.g. the drowned dungeons' water monsters.  One filter at a
 * time; setting one replaces the last.
 */
void
lf_entity_manager_set_spawn_filter(
	LfEntityManager     *self,
	LfEntitySpawnFilter  filter,
	gpointer             user_data
);

/**
 * lf_entity_manager_forget_space:
 * @self: an #LfEntityManager
 * @space_key: a space key (lf_world_get_space_key())
 *
 * M12 (U12.5): forgets the records kept for @space_key, so the next
 * visit starts as the first (a delve run's instance).  The active
 * space is never forgotten.
 *
 * Returns: %TRUE when records were dropped
 */
gboolean
lf_entity_manager_forget_space(
	LfEntityManager *self,
	const gchar *space_key
);

/**
 * lf_entity_manager_set_item_templates:
 * @self: an #LfEntityManager
 * @templates: (nullable): the item templates remembered inventories are
 *   restored with when a space is entered again (the session's)
 */
void
lf_entity_manager_set_item_templates(
	LfEntityManager     *self,
	LfItemTemplateTable *templates
);

G_END_DECLS

#endif /* LF_ENTITY_MANAGER_H */
