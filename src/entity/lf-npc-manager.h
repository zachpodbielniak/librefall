/*
 * lf-npc-manager.h - the people of the active space
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0); implemented by U6.3 (m6-npcs), porting Daggerfall
 * Unity's StaticNPC placement (RMB and interior people flats,
 * RMBLayout / DaggerfallInterior.AddPeople), PopulationManager (mobile
 * townsfolk around the player), PlayerActivate's person dispatch
 * (ActivateStaticNPC, ActivateMobileNPC) and the city watch spawn of
 * PlayerEntity.SpawnCityGuards (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop).  See docs/entity/npcs.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_NPC_MANAGER_H
#define LF_NPC_MANAGER_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "config/lf-config.h"
#include "hooks/lf-hook-bus.h"
#include "rules/lf-random.h"
#include "entity/lf-npc.h"
#include "entity/lf-mobile-npc.h"
#include "entity/lf-city-navigation.h"

G_BEGIN_DECLS

/**
 * LF_NPC_REACH:
 *
 * How far the player reaches to click a person, world units (Daggerfall
 * Unity's PlayerActivate.DefaultActivationDistance).
 */
#define LF_NPC_REACH (2.3f)

/**
 * LF_NPC_MANAGER_STATE_VERSION:
 *
 * Version of lf_npc_manager_save_state()'s layout.
 */
#define LF_NPC_MANAGER_STATE_VERSION (1u)

#define LF_TYPE_NPC_MANAGER (lf_npc_manager_get_type())

G_DECLARE_FINAL_TYPE(LfNpcManager, lf_npc_manager, LF, NPC_MANAGER, GObject)

/**
 * LfNpcManager:
 *
 * Every person of the active space: the static NPCs of the interior or
 * of the town's blocks (placed when the space is entered, named and
 * given their faction, face and service), the mobile townsfolk walking
 * the town's #LfCityNavigation near the player, and quest persons the
 * quest machine placed.  The session owns one (lf_session_get_npcs()),
 * attaches it (it follows #LfWorld::space-changed), steps it every tick
 * after the player moved, moves it with the floating origin and saves
 * it (section "npcs": the dead and the quest persons).
 *
 * Clicking a person (lf_npc_manager_click()) emits the consumable
 * %LF_HOOK_NPC_CLICKED; when no handler consumes it the manager emits
 * #LfNpcManager::npc-activated with the person's default service, which
 * the windowed game routes to the talk, merchant, guild, bank or tavern
 * window and scripts can follow.
 */

/**
 * LfNpcManager::npc-activated:
 * @manager: the manager
 * @npc: the person clicked
 * @service: the #LfNpcService to offer
 *
 * A click no %LF_HOOK_NPC_CLICKED handler consumed.
 */

/**
 * LfNpcManager::npc-added:
 * @manager: the manager
 * @npc: the person
 *
 * A person joined the active space.
 */

/**
 * LfNpcManager::npc-removed:
 * @manager: the manager
 * @npc: the person
 *
 * A person left the active space (space change, out of range, death).
 */

/**
 * lf_npc_manager_new:
 * @config: the configuration
 * @hooks: the hook bus
 * @random: the session's random source
 *
 * Returns: (transfer full): a manager without people
 */
LfNpcManager *
lf_npc_manager_new(
	LfConfig  *config,
	LfHookBus *hooks,
	LfRandom  *random
);

/**
 * lf_npc_manager_attach:
 * @self: an #LfNpcManager
 * @session: (nullable): the session to follow (weak), %NULL detaches
 *
 * Follows the session's world: every space change replaces the people.
 */
void
lf_npc_manager_attach(
	LfNpcManager *self,
	LfSession    *session
);

/**
 * lf_npc_manager_update:
 * @self: an #LfNpcManager
 * @session: the session
 * @delta: seconds
 *
 * Walks the townsfolk, spawns and despawns them around the player
 * (by day, in towns), and runs the persons' reactions to crimes
 * (fleeing).
 */
void
lf_npc_manager_update(
	LfNpcManager *self,
	LfSession    *session,
	gdouble       delta
);

/**
 * lf_npc_manager_translate:
 * @self: an #LfNpcManager
 * @offset: (array fixed-size=3): the floating origin's shift
 */
void
lf_npc_manager_translate(
	LfNpcManager *self,
	const gfloat *offset
);

/**
 * lf_npc_manager_get_count:
 * @self: an #LfNpcManager
 *
 * Returns: the number of people in the active space
 */
guint
lf_npc_manager_get_count(LfNpcManager *self);

/**
 * lf_npc_manager_get_npc:
 * @self: an #LfNpcManager
 * @index: 0 .. lf_npc_manager_get_count() - 1
 *
 * Returns: (transfer none) (nullable): the person
 */
LfNpc *
lf_npc_manager_get_npc(
	LfNpcManager *self,
	guint         index
);

/**
 * lf_npc_manager_find:
 * @self: an #LfNpcManager
 * @load_id: a person's load id
 *
 * Returns: (transfer none) (nullable): the person
 */
LfNpc *
lf_npc_manager_find(
	LfNpcManager *self,
	guint64       load_id
);

/**
 * lf_npc_manager_find_in_building:
 * @self: an #LfNpcManager
 * @key: a packed building key
 * @faction_id: a faction, 0 for anyone
 *
 * The first person in the building (of @faction_id): the shopkeeper,
 * the guild's questor.
 *
 * Returns: (transfer none) (nullable): the person
 */
LfNpc *
lf_npc_manager_find_in_building(
	LfNpcManager *self,
	gint          key,
	gint          faction_id
);

/**
 * lf_npc_manager_add:
 * @self: an #LfNpcManager
 * @npc: a person (a quest person, a script's)
 *
 * Places @npc in the active space (its position and building key as
 * set) and emits #LfNpcManager::npc-added.
 */
void
lf_npc_manager_add(
	LfNpcManager *self,
	LfNpc        *npc
);

/**
 * lf_npc_manager_remove:
 * @self: an #LfNpcManager
 * @npc: a person of the active space
 *
 * Returns: %TRUE when @npc was there
 */
gboolean
lf_npc_manager_remove(
	LfNpcManager *self,
	LfNpc        *npc
);

/**
 * lf_npc_manager_hide:
 * @self: an #LfNpcManager
 * @npc: a person of the active space
 *
 * M7: takes @npc out of the space and hides its billboard, as Daggerfall
 * Unity disables an individual's layout NPC while a quest has put the
 * individual elsewhere (QuestMachine.SetupIndividualStaticNPC).  The
 * next visit of the space places the person again.
 *
 * Returns: %TRUE when @npc was there
 */
gboolean
lf_npc_manager_hide(
	LfNpcManager *self,
	LfNpc        *npc
);

/**
 * lf_npc_manager_pick:
 * @self: an #LfNpcManager
 * @origin: (array fixed-size=3): the ray's start (the player's eye)
 * @direction: (array fixed-size=3): the unit direction
 * @reach: the longest distance
 * @distance: (out) (optional): the hit distance
 *
 * Returns: (transfer none) (nullable): the nearest living person whose
 *   billboard the ray hits within @reach
 */
LfNpc *
lf_npc_manager_pick(
	LfNpcManager *self,
	const gfloat *origin,
	const gfloat *direction,
	gfloat        reach,
	gfloat       *distance
);

/**
 * lf_npc_manager_click:
 * @self: an #LfNpcManager
 * @session: the session
 * @npc: the person
 * @mode: the activation mode (grab and talk click, info names the
 *   person, steal pickpockets: the crime system decides)
 * @error: return location for a #GError
 *
 * Emits %LF_HOOK_NPC_CLICKED (fields "load-id", "name", "faction",
 * "kind", "service", "building-key", "mode"; subject the person); when
 * no handler consumes it, the mode's default: info posts the name, steal
 * pickpockets, grab and talk emit #LfNpcManager::npc-activated.
 *
 * Returns: %TRUE when the click did something
 */
gboolean
lf_npc_manager_click(
	LfNpcManager      *self,
	LfSession         *session,
	LfNpc             *npc,
	LfActivationMode   mode,
	GError           **error
);

/**
 * lf_npc_manager_get_navigation:
 * @self: an #LfNpcManager
 *
 * Returns: (transfer none) (nullable): the grid of the town the player
 *   is in, %NULL elsewhere
 */
LfCityNavigation *
lf_npc_manager_get_navigation(LfNpcManager *self);

/**
 * lf_npc_manager_spawn_guards:
 * @self: an #LfNpcManager
 * @session: the session
 * @count: how many
 * @error: return location for a #GError
 *
 * Spawns city watch enemies (Daggerfall Unity's SpawnCityGuards) near
 * the player, out of sight where possible, through the session's
 * #LfEntityManager.
 *
 * Returns: the number spawned; 0 with %LF_ERROR_NOT_ALLOWED outside a
 *   town or without enemy data
 */
guint
lf_npc_manager_spawn_guards(
	LfNpcManager  *self,
	LfSession     *session,
	guint          count,
	GError       **error
);

/**
 * lf_npc_manager_draw:
 * @self: an #LfNpcManager
 * @assets: the asset store (billboard textures)
 * @eye: (array fixed-size=3): the camera position
 *
 * Presentation only: the people's billboards (the windowed game draws
 * them with the entities).
 */
void
lf_npc_manager_draw(
	LfNpcManager *self,
	LfAssets     *assets,
	const gfloat *eye
);

/**
 * lf_npc_manager_release_gpu:
 * @self: an #LfNpcManager
 *
 * Frees GPU data while the graphics context exists.
 */
void
lf_npc_manager_release_gpu(LfNpcManager *self);

/**
 * lf_npc_manager_save_state:
 * @self: an #LfNpcManager
 *
 * `a{sv}` with "version" (u, %LF_NPC_MANAGER_STATE_VERSION), "dead"
 * (`at`: load ids of killed persons) and "quest-persons" (`aa{sv}`: one
 * dictionary per placed quest person, keys documented in
 * docs/entity/npcs.org).
 *
 * Returns: (transfer full): the state (not floating)
 */
GVariant *
lf_npc_manager_save_state(LfNpcManager *self);

/**
 * lf_npc_manager_restore_state:
 * @self: an #LfNpcManager
 * @state: a state from lf_npc_manager_save_state()
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success
 */
gboolean
lf_npc_manager_restore_state(
	LfNpcManager  *self,
	GVariant      *state,
	GError       **error
);

/**
 * LfNpcDrawFunc:
 * @npc: a walking person about to be drawn
 * @walker: its walker (yaw, walking or idle)
 * @eye: (array fixed-size=3): the camera
 * @user_data: the data given to lf_npc_manager_set_draw_func()
 *
 * Called inside the 3D pass for every living townsperson before its
 * billboard is added.
 *
 * Returns: %TRUE when the function drew the person itself (no
 *   billboard then)
 */
typedef gboolean (*LfNpcDrawFunc)(LfNpc        *npc,
                                  LfMobileNpc  *walker,
                                  const gfloat *eye,
                                  gpointer      user_data);

/**
 * lf_npc_manager_set_draw_func:
 * @self: an #LfNpcManager
 * @func: (nullable) (scope notified) (closure user_data): the function, %NULL
 *   for billboards only
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data when replaced
 *
 * M14 U14.4: lets the Morrowind layer draw townspeople as bodies.
 */
void
lf_npc_manager_set_draw_func(
	LfNpcManager   *self,
	LfNpcDrawFunc   func,
	gpointer        user_data,
	GDestroyNotify  destroy
);

/**
 * lf_npc_manager_get_pose_count:
 * @self: an #LfNpcManager
 * @seated: %TRUE for the seated patrons, %FALSE for the lying sleepers
 *
 * The gaps unit (G2): under `living.schedules` sleepers lie on their
 * beds (their flat laid on the bed's top) and a tavern's patrons sit on
 * its chairs and benches (their billboard sunk into the seat).
 *
 * Returns: how many were placed so (since the manager was made)
 */
guint
lf_npc_manager_get_pose_count(
	LfNpcManager *self,
	gboolean      seated
);

/**
 * lf_npc_manager_get_npc_pose:
 * @self: an #LfNpcManager
 * @npc: a person of the active space
 *
 * The gaps unit (G2): how a person is posed (lf_npc_manager_get_pose_count()).
 *
 * Returns: 1 lying on a bed, 2 seated, 0 standing (or not here)
 */
gint
lf_npc_manager_get_npc_pose(
	LfNpcManager *self,
	LfNpc        *npc
);

G_END_DECLS

#endif /* LF_NPC_MANAGER_H */
