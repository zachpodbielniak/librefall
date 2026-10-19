/*
 * lf-delves.h - delves: short runs through a dungeon's few blocks with
 *               tiers, affixes, rewards, a companion, keys and a journey
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M12 unit U12.5 (docs/delves/delves.org).  With delves.enabled, the
 * delve board (the delve-board action, in towns and at dungeons) lists
 * the delves of the region: its dungeons, one of them the week's
 * bountiful delve.  A run builds the dungeon's delve layout (a few of its
 * blocks, lf_delve_layout_build()) as an instance of the dungeon
 * (lf_world_enter_dungeon_layout()), scales its foes by the tier (level,
 * health, damage, elites and champions through #LfFoes) and the week's
 * affixes, and brings the companion, who follows and fights in the role
 * the player chose.  When enough foes fell the delve's keeper comes; its
 * fall completes the run: gear of the tier's item level and tier (through
 * #LfGear), gold, the bountiful coffer for a key, keys, journey
 * experience and its rewards, companion experience.  Progress, the
 * companion, keys and the journey are saved (section "delves").
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_DELVES_H
#define LF_DELVES_H

#include <glib-object.h>

#include "lf-types.h"
#include "delves/lf-delve-rules.h"
#include "entity/lf-enemy.h"

G_BEGIN_DECLS

/**
 * LF_DELVES_INSTANCE:
 * The instance tag of a delve (lf_world_enter_dungeon_layout()): a
 * delve's space key is "dungeon:<x>,<y>:delve".
 */
#define LF_DELVES_INSTANCE "delve"

/**
 * LF_DELVES_SAVE_SECTION:
 * The save section of delve progress.
 */
#define LF_DELVES_SAVE_SECTION "delves"

/**
 * LF_DELVES_HOOK_OWNER:
 * The owner tag of the hook handlers #LfDelves connects.
 */
#define LF_DELVES_HOOK_OWNER "delves"

/**
 * LF_DELVES_BOARD_SIZE:
 * Delves the board lists at most (the nearest, and the bountiful one).
 */
#define LF_DELVES_BOARD_SIZE (8)

/**
 * LF_DELVES_MAX_OBJECTIVE:
 * The most kills a delve's objective asks for (a delve stays short in a
 * dungeon's crowded blocks).
 */
#define LF_DELVES_MAX_OBJECTIVE (20)

/**
 * LF_DELVES_KILL_XP:
 * Companion experience for every foe that falls while it is there.
 */
#define LF_DELVES_KILL_XP (5)

/**
 * LF_DELVES_DOWNED_SECONDS:
 * Seconds a companion beaten down stays down before it rises.
 */
#define LF_DELVES_DOWNED_SECONDS (10.0)

/**
 * LF_DELVES_FOLLOW_DISTANCE:
 * Metres from the player the companion keeps when it has nothing to
 * fight.
 */
#define LF_DELVES_FOLLOW_DISTANCE (3.5f)

/**
 * LF_DELVES_CATCH_UP_DISTANCE:
 * Metres past which (or out of sight for a few seconds) the companion
 * catches up at the player's side.
 */
#define LF_DELVES_CATCH_UP_DISTANCE (16.0f)

/* ------------------------------------------------------------------ */

#define LF_TYPE_DELVE_SITE (lf_delve_site_get_type())

/**
 * LfDelveSite:
 * @region: the region index
 * @location: the location index in the region
 * @map_id: the dungeon's map id
 * @map_x: map pixel X
 * @map_y: map pixel Y
 * @name: (not nullable): the location's name
 * @distance: map pixels from the player
 * @bountiful: the week's bountiful delve of the region
 *
 * One delve of the board (lf_delves_list_sites()).
 */
typedef struct {
	gint      region;
	gint      location;
	gint32    map_id;
	gint      map_x;
	gint      map_y;
	gchar    *name;
	gdouble   distance;
	gboolean  bountiful;
} LfDelveSite;

GType lf_delve_site_get_type(void) G_GNUC_CONST;

/**
 * lf_delve_site_copy:
 * @self: a site
 *
 * Returns: (transfer full): a copy
 */
LfDelveSite *
lf_delve_site_copy(const LfDelveSite *self);

/**
 * lf_delve_site_free:
 * @self: (nullable): a site
 */
void
lf_delve_site_free(LfDelveSite *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfDelveSite, lf_delve_site_free)

/* ------------------------------------------------------------------ */

#define LF_TYPE_DELVES (lf_delves_get_type())
G_DECLARE_FINAL_TYPE(LfDelves, lf_delves, LF, DELVES, GObject)

/**
 * LfDelves:
 *
 * A session's delves (object data of the session, made once by
 * lf_delves_attach()).  Signals:
 * - #LfDelves::started (tier) after a run began;
 * - #LfDelves::completed (tier) after a run's rewards were given;
 * - #LfDelves::keeper (load id as string) when the keeper came;
 * - #LfDelves::companion-leveled (level), #LfDelves::journey-leveled
 *   (level).
 */

/**
 * LfDelves::started:
 * @self: the delves
 * @tier: the run's tier
 */

/**
 * LfDelves::completed:
 * @self: the delves
 * @tier: the run's tier
 */

/**
 * LfDelves::keeper:
 * @self: the delves
 * @load_id: the keeper's load id, in decimal
 */

/**
 * LfDelves::companion-leveled:
 * @self: the delves
 * @level: the companion's new level
 */

/**
 * LfDelves::journey-leveled:
 * @self: the delves
 * @level: the journey's new level
 */

/**
 * lf_delves_attach:
 * @session: an #LfSession
 *
 * The session's delves: their save section, the hook handlers that
 * scale a run's foes (%LF_HOOK_ENTITY_SPAWNED), count its kills and
 * bring its keeper (%LF_HOOK_ENTITY_DIED), weigh the companion's and its
 * foes' blows (%LF_HOOK_DAMAGE), drive the companion
 * (%LF_HOOK_POST_UPDATE) and start every character afresh
 * (%LF_HOOK_NEW_GAME).
 *
 * Returns: (transfer none): the delves
 */
LfDelves *
lf_delves_attach(LfSession *session);

/**
 * lf_delves_get_for_session:
 * @session: an #LfSession
 *
 * Returns: (transfer none) (nullable): the session's delves
 */
LfDelves *
lf_delves_get_for_session(LfSession *session);

/**
 * lf_delves_is_enabled:
 * @self: an #LfDelves
 *
 * Returns: delves.enabled
 */
gboolean
lf_delves_is_enabled(LfDelves *self);

/**
 * LF_DELVES_N_BOARD_SPOTS:
 * The placed delve objects of a location (G9): the delve board (spot
 * 0, beside a town's first bulletin board) and the delve stone (spot 1,
 * beside a delve dungeon's way in).
 */
#define LF_DELVES_N_BOARD_SPOTS (2)

/**
 * LF_DELVES_BOARD_OFFSET:
 * Metres from the bulletin board (along east) or the dungeon's start
 * marker (along south) to the placed board or stone.
 */
#define LF_DELVES_BOARD_OFFSET (2.5f)

/**
 * LF_DELVES_BOARD_HEIGHT:
 * The placed board's (and stone's) height in metres; a look within half
 * of it of its middle touches it.
 */
#define LF_DELVES_BOARD_HEIGHT (2.0f)

/**
 * LF_DELVES_BOARD_REACH:
 * How far along the look a placed board or stone can be activated.
 */
#define LF_DELVES_BOARD_REACH (3.0f)

/**
 * LF_DELVES_EYE_HEIGHT:
 * The eye above the feet for the board's look ray.
 */
#define LF_DELVES_EYE_HEIGHT (1.6f)

/**
 * lf_delves_get_board_spot_count:
 * @self: an #LfDelves
 *
 * Returns: %LF_DELVES_N_BOARD_SPOTS
 */
guint
lf_delves_get_board_spot_count(LfDelves *self);

/**
 * lf_delves_get_board_spot:
 * @self: an #LfDelves
 * @index: 0 the board, 1 the stone
 * @out_position: (out caller-allocates) (array fixed-size=3) (optional):
 *   its feet, engine space
 *
 * Where a placed delve object stands at the player's location (G9,
 * delves.board-object): outside, with delves on, the board beside the
 * town's first bulletin board, the stone beside the way into a delve
 * dungeon (its first start marker; never a main story dungeon).
 *
 * Returns: %TRUE when that object stands here
 */
gboolean
lf_delves_get_board_spot(
	LfDelves *self,
	guint     index,
	gfloat   *out_position
);

/**
 * lf_delves_activate_board:
 * @self: an #LfDelves
 * @eye: (array fixed-size=3): the look's origin
 * @direction: (array fixed-size=3): its unit direction
 *
 * A look at a placed board or stone within %LF_DELVES_BOARD_REACH: emits
 * #LfDelves::board-activated (the windows open the delve window).  The
 * delves' =activate= handler calls it with the player's look.
 *
 * Returns: %TRUE when a board or stone was touched
 */
gboolean
lf_delves_activate_board(
	LfDelves     *self,
	const gfloat *eye,
	const gfloat *direction
);

/**
 * lf_delves_board_available:
 * @self: an #LfDelves
 *
 * Returns: %TRUE where the delve board may be used: delves on, the
 *   player at a town or a dungeon's location outside or in one of its
 *   buildings, not inside a dungeon
 */
gboolean
lf_delves_board_available(LfDelves *self);

/* --- the week and the board --- */

/**
 * lf_delves_get_week:
 * @self: an #LfDelves
 *
 * Returns: the delve week of the game's clock (lf_delve_week_of_seconds())
 */
guint
lf_delves_get_week(LfDelves *self);

/**
 * lf_delves_get_week_affixes:
 * @self: an #LfDelves
 *
 * Returns: the week's two affixes (0 with delves.affixes off)
 */
guint
lf_delves_get_week_affixes(LfDelves *self);

/**
 * lf_delves_affixes_for_tier:
 * @self: an #LfDelves
 * @tier: a tier
 *
 * Returns: the affixes a run at @tier would have this week
 */
guint
lf_delves_affixes_for_tier(
	LfDelves *self,
	gint      tier
);

/**
 * lf_delves_list_region_sites:
 * @self: an #LfDelves
 * @region: a region index
 * @error: return location for a #GError
 *
 * Every delve of @region in location order: its dungeons, the main
 * story's left out; the week's bountiful one is marked.  Distances are
 * from the player's map pixel.
 *
 * Returns: (transfer full) (element-type LfDelveSite) (nullable): the
 *   sites, %NULL with %LF_ERROR_NOT_FOUND for a bad region
 */
GPtrArray *
lf_delves_list_region_sites(
	LfDelves  *self,
	gint       region,
	GError   **error
);

/**
 * lf_delves_list_sites:
 * @self: an #LfDelves
 *
 * The board: the delves of the player's region nearest first, at most
 * %LF_DELVES_BOARD_SIZE, the bountiful one always among them.
 *
 * Returns: (transfer full) (element-type LfDelveSite): the sites (empty
 *   outside a region or without delves)
 */
GPtrArray *
lf_delves_list_sites(LfDelves *self);

/**
 * lf_delves_build_layout:
 * @self: an #LfDelves
 * @region: a region index
 * @location: a location index
 * @out_n_blocks: (out): blocks returned
 * @error: return location for a #GError
 *
 * The dungeon's delve layout this week (delves.layout, delves.size,
 * lf_delve_layout_seed() of its map id and the week).
 *
 * Returns: (transfer full) (nullable) (array length=out_n_blocks): the
 *   layout (block names interned)
 */
LfDungeonBlock *
lf_delves_build_layout(
	LfDelves  *self,
	gint       region,
	gint       location,
	guint     *out_n_blocks,
	GError   **error
);

/* --- a run --- */

/**
 * lf_delves_start:
 * @self: an #LfDelves
 * @region: the dungeon's region index
 * @location: its location index
 * @tier: the tier, 1 .. 11
 * @party: members entering, 1 .. %LF_DELVE_MAX_PARTY (1: the player
 *   alone, with the companion; more for M19's groups: no companion,
 *   foes' health scaled by lf_delve_party_health_scale())
 * @error: return location for a #GError
 *
 * Starts a run: the tier must be open (lf_delve_tier_is_open()) and a
 * tier from %LF_DELVE_KEY_TIER costs a key; the delve layout is entered
 * as the "delve" instance of the dungeon at its entrance, its records of
 * an earlier run forgotten; the companion comes (delves.companion, alone
 * only); %LF_HOOK_DELVE_STARTED and #LfDelves::started follow.
 *
 * Returns: %TRUE on success; %LF_ERROR_UNSUPPORTED with delves off,
 *   %LF_ERROR_FAILED for a closed tier, no key or a run under way,
 *   %LF_ERROR_NOT_FOUND / %LF_ERROR_INVALID_DATA for a location that is
 *   no delve (nothing changes then)
 */
gboolean
lf_delves_start(
	LfDelves  *self,
	gint       region,
	gint       location,
	gint       tier,
	guint      party,
	GError   **error
);

/**
 * lf_delves_start_group:
 * @self: an #LfDelves
 * @region: the region of the delve's location
 * @location: the location's index in the region
 * @tier: the tier the group finder chose (1 .. 11)
 * @party: the group's size (1 .. 5): foes' health scales with it, no companion
 * @instance: the instance tag the realm gave the group's room
 * @seed: the layout seed (from the tag)
 * @size: the layout size (from the tag, 1 .. 4)
 * @error: return location for a #GError
 *
 * M19 (U19.1): starts the group finder's delve: the layout the tag names
 * (every member and the server build the same), the instance's tag as the
 * space key's, no tier gate and no key (the realm chose), never saved
 * (a load does not restart it alone).  The finder-enter hook calls it.
 *
 * Returns: %TRUE when the player is inside
 */
gboolean
lf_delves_start_group(
	LfDelves     *self,
	gint          region,
	gint          location,
	gint          tier,
	guint         party,
	const gchar  *instance,
	guint32       seed,
	guint         size,
	GError      **error
);

/**
 * lf_delves_leave:
 * @self: an #LfDelves
 * @error: return location for a #GError
 *
 * Leaves the run's delve for the dungeon's entrance outside (an
 * unfinished run is abandoned: no rewards).
 *
 * Returns: %TRUE on success; %LF_ERROR_FAILED without a run
 */
gboolean
lf_delves_leave(
	LfDelves  *self,
	GError   **error
);

/**
 * lf_delves_reenter:
 * @self: an #LfDelves
 * @error: return location for a #GError
 *
 * M21 (U21.6): enters the run's instance again from outside, at its
 * entrance, as it was left (its foes, treasure, doors and map are kept,
 * nothing is rolled anew).  A run is kept while the player is outside
 * it only as long as the corpse of a WoW style death lies in it
 * (lf_spirit_holds_space()): the ghost runs back in through the
 * dungeon's door.
 *
 * Returns: %TRUE when the player stands in the instance;
 *   %LF_ERROR_FAILED without a run
 */
gboolean
lf_delves_reenter(
	LfDelves  *self,
	GError   **error
);

/**
 * lf_delves_get_run_space_key:
 * @self: an #LfDelves
 *
 * Returns: (nullable): the space key of the run's instance
 *   ("dungeon:x,y:delve"), %NULL without a run
 */
const gchar *
lf_delves_get_run_space_key(LfDelves *self);

/**
 * lf_delves_in_run:
 * @self: an #LfDelves
 *
 * Returns: %TRUE while a run is under way (until the player leaves the
 *   delve, completed or not)
 */
gboolean
lf_delves_in_run(LfDelves *self);

/**
 * lf_delves_get_run_tier:
 * @self: an #LfDelves
 *
 * Returns: the run's tier, 0 without a run
 */
gint
lf_delves_get_run_tier(LfDelves *self);

/**
 * lf_delves_get_run_affixes:
 * @self: an #LfDelves
 *
 * Returns: the run's affixes
 */
guint
lf_delves_get_run_affixes(LfDelves *self);

/**
 * lf_delves_get_run_bountiful:
 * @self: an #LfDelves
 *
 * Returns: %TRUE when the run's delve is the week's bountiful one
 */
gboolean
lf_delves_get_run_bountiful(LfDelves *self);

/**
 * lf_delves_get_run_site:
 * @self: an #LfDelves
 * @out_region: (out) (optional): the region index
 * @out_location: (out) (optional): the location index
 *
 * Returns: %TRUE with a run
 */
gboolean
lf_delves_get_run_site(
	LfDelves *self,
	gint     *out_region,
	gint     *out_location
);

/**
 * lf_delves_get_run_party:
 * @self: an #LfDelves
 *
 * Returns: the run's members (0 without a run)
 */
guint
lf_delves_get_run_party(LfDelves *self);

/**
 * lf_delves_get_run_kills:
 * @self: an #LfDelves
 *
 * Returns: foes of the run slain so far (the keeper not counted)
 */
guint
lf_delves_get_run_kills(LfDelves *self);

/**
 * lf_delves_get_run_foes:
 * @self: an #LfDelves
 *
 * Returns: the foes the delve held when the run began
 */
guint
lf_delves_get_run_foes(LfDelves *self);

/**
 * lf_delves_get_run_reachable:
 * @self: an #LfDelves
 *
 * Returns: the foes of lf_delves_get_run_foes() that the walk grid joins
 *   to the entrance (door links included)
 */
guint
lf_delves_get_run_reachable(LfDelves *self);

/**
 * lf_delves_get_run_objective:
 * @self: an #LfDelves
 *
 * Returns: the kills that bring the keeper (delves.objective percent of
 *   the reachable foes, or of all of them when the walk grid reaches
 *   none; at least one when there are any, at most
 *   %LF_DELVES_MAX_OBJECTIVE)
 */
guint
lf_delves_get_run_objective(LfDelves *self);

/**
 * lf_delves_get_keeper:
 * @self: an #LfDelves
 *
 * Returns: the keeper's load id, 0 before it came
 */
guint64
lf_delves_get_keeper(LfDelves *self);

/**
 * lf_delves_is_run_complete:
 * @self: an #LfDelves
 *
 * Returns: %TRUE once the run's keeper fell
 */
gboolean
lf_delves_is_run_complete(LfDelves *self);

/**
 * lf_delves_get_run_rewards:
 * @self: an #LfDelves
 *
 * Returns: (transfer none) (nullable): the last completed run's reward
 *   line ("2 rare pieces, 400 gold, a key"), %NULL before any
 */
const gchar *
lf_delves_get_run_rewards(LfDelves *self);

/* --- progress --- */

/**
 * lf_delves_get_best_tier:
 * @self: an #LfDelves
 *
 * Returns: the highest tier completed (0: none)
 */
gint
lf_delves_get_best_tier(LfDelves *self);

/**
 * lf_delves_set_best_tier:
 * @self: an #LfDelves
 * @tier: a tier, 0 .. 11
 * @error: return location for a #GError
 *
 * Sets the highest tier completed (opening the tiers above it up to
 * @tier + 1).  Lowering it is always allowed; raising it past the tiers
 * the character completed is a grant (scripts and tests that start at a
 * higher tier, mods that grant delve progress) and is refused
 * (%LF_ERROR_NOT_ALLOWED) unless the option delves.grant-tiers is on
 * (G9: no script skips tiers behind the player's back).  A tier outside
 * 0 .. 11 is %LF_ERROR_INVALID_DATA.
 *
 * Returns: %TRUE when set
 */
gboolean
lf_delves_set_best_tier(
	LfDelves  *self,
	gint       tier,
	GError   **error
);

/**
 * lf_delves_get_completions:
 * @self: an #LfDelves
 * @tier: a tier, or 0 for every tier
 *
 * Returns: runs completed at @tier
 */
guint
lf_delves_get_completions(
	LfDelves *self,
	gint      tier
);

/**
 * lf_delves_get_keys:
 * @self: an #LfDelves
 *
 * Returns: keys held, 0 .. %LF_DELVE_MAX_KEYS
 */
gint
lf_delves_get_keys(LfDelves *self);

/**
 * lf_delves_add_keys:
 * @self: an #LfDelves
 * @count: keys to add (negative to take)
 *
 * Returns: the keys held now (clamped to 0 .. %LF_DELVE_MAX_KEYS)
 */
gint
lf_delves_add_keys(
	LfDelves *self,
	gint      count
);

/**
 * lf_delves_get_journey_xp:
 * @self: an #LfDelves
 *
 * Returns: journey experience
 */
gint64
lf_delves_get_journey_xp(LfDelves *self);

/**
 * lf_delves_get_journey_level:
 * @self: an #LfDelves
 *
 * Returns: the journey level
 */
gint
lf_delves_get_journey_level(LfDelves *self);

/**
 * lf_delves_add_journey_xp:
 * @self: an #LfDelves
 * @xp: experience (at least 0)
 *
 * Adds journey experience and gives the rewards of every level reached
 * (lf_delve_journey_reward(): gold, keys, cache pieces) with
 * #LfDelves::journey-leveled.
 *
 * Returns: the journey levels gained
 */
gint
lf_delves_add_journey_xp(
	LfDelves *self,
	gint64    xp
);

/* --- the companion --- */

/**
 * lf_delves_get_companion_role:
 * @self: an #LfDelves
 *
 * Returns: the companion's role
 */
LfDelveRole
lf_delves_get_companion_role(LfDelves *self);

/**
 * lf_delves_set_companion_role:
 * @self: an #LfDelves
 * @role: the role
 *
 * Chooses the companion's role; a companion in the delve takes it at
 * once (another figure for another role).
 */
void
lf_delves_set_companion_role(
	LfDelves    *self,
	LfDelveRole  role
);

/**
 * lf_delves_get_companion_xp:
 * @self: an #LfDelves
 *
 * Returns: the companion's experience
 */
gint64
lf_delves_get_companion_xp(LfDelves *self);

/**
 * lf_delves_get_companion_level:
 * @self: an #LfDelves
 *
 * Returns: the companion's level (lf_delve_companion_level())
 */
gint
lf_delves_get_companion_level(LfDelves *self);

/**
 * lf_delves_add_companion_xp:
 * @self: an #LfDelves
 * @xp: experience (at least 0)
 *
 * Returns: the companion levels gained (#LfDelves::companion-leveled
 *   for each)
 */
gint
lf_delves_add_companion_xp(
	LfDelves *self,
	gint64    xp
);

/**
 * lf_delves_get_talent_rank:
 * @self: an #LfDelves
 * @talent: a talent id
 *
 * Returns: its rank, -1 for an unknown id
 */
gint
lf_delves_get_talent_rank(
	LfDelves    *self,
	const gchar *talent
);

/**
 * lf_delves_get_free_talent_points:
 * @self: an #LfDelves
 *
 * Returns: points earned and not spent
 */
gint
lf_delves_get_free_talent_points(LfDelves *self);

/**
 * lf_delves_spend_talent:
 * @self: an #LfDelves
 * @talent: a talent id
 * @error: return location for a #GError
 *
 * Raises a talent a rank for one point.
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_FOUND for an unknown talent,
 *   %LF_ERROR_FAILED without a free point or at the highest rank
 */
gboolean
lf_delves_spend_talent(
	LfDelves     *self,
	const gchar  *talent,
	GError      **error
);

/**
 * lf_delves_reset_talents:
 * @self: an #LfDelves
 *
 * Gives every spent point back.
 */
void
lf_delves_reset_talents(LfDelves *self);

/**
 * lf_delves_get_companion_stats:
 * @self: an #LfDelves
 * @out: (out caller-allocates): the companion's numbers now
 */
void
lf_delves_get_companion_stats(
	LfDelves              *self,
	LfDelveCompanionStats *out
);

/**
 * lf_delves_get_companion:
 * @self: an #LfDelves
 *
 * Returns: (transfer none) (nullable): the companion in the delve
 */
LfEnemy *
lf_delves_get_companion(LfDelves *self);

/**
 * lf_delves_is_companion_downed:
 * @self: an #LfDelves
 *
 * Returns: %TRUE while the companion is beaten down (it never dies: at
 *   its last hit point it goes down for %LF_DELVES_DOWNED_SECONDS)
 */
gboolean
lf_delves_is_companion_downed(LfDelves *self);

/**
 * lf_delves_update:
 * @self: an #LfDelves
 * @delta: seconds passed
 *
 * One step of the run (attached: every post-update): a run restarted
 * after a load, the companion's following, heals, taunts and rising, a
 * run left behind.
 */
void
lf_delves_update(
	LfDelves *self,
	gdouble   delta
);

/* --- saves --- */

/**
 * lf_delves_save_state:
 * @self: an #LfDelves
 *
 * The section's state (version %LF_SAVE_VERSION_DELVES, 1): `a{sv}` with
 * "best-tier", "completions" (`ai`, one a tier), "keys", "journey-xp",
 * "companion-role" (nick), "companion-xp", "talents" (`a{si}`) and, with
 * a run, "run" (`a{sv}`: "region", "location", "tier", "party",
 * "affixes" (nicks), "bountiful", "completed").
 *
 * Returns: (transfer full): the state
 */
GVariant *
lf_delves_save_state(LfDelves *self);

/**
 * lf_delves_restore_state:
 * @self: an #LfDelves
 * @state: a state from lf_delves_save_state()
 * @error: return location for a #GError
 *
 * Restores progress, the companion, keys and the journey; a saved run
 * that was not completed starts again at the delve's entrance on the
 * next update (a delve is an instance: its foes come back).
 *
 * Returns: %TRUE on success; %LF_ERROR_INVALID_DATA (nothing changes)
 *   for a malformed state
 */
gboolean
lf_delves_restore_state(
	LfDelves  *self,
	GVariant  *state,
	GError   **error
);

G_END_DECLS

#endif /* LF_DELVES_H */
