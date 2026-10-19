/*
 * lf-big-content.h - the offline game's big content: sigil sets, the
 *                    Firmament, super dungeons, Elite Gates and the sea
 *                    serpent
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.4 (docs/bigcontent/00_index.org).  With bigcontent.enabled
 * the session carries one #LfContentLedger (the sigils, the Firmament,
 * the lockouts) whose effects reach the game through the formula hooks,
 * and three kinds of big content that run offline exactly as the realm
 * runs them for a group (a party of bigcontent.party-size, one by
 * default):
 *
 *   super dungeons  several wings, each a dungeon grown from Daggerfall's
 *                   own blocks (a custom dungeon, like an Oblivion
 *                   plane) with a keeper at its far end; the last
 *                   keeper's fall is the full clear (gold, a gear
 *                   piece, a sigil, Firmament points) once a lockout;
 *   Elite Gates     a scheduler over M13's Oblivion gates: after enough
 *                   ordinary gates are closed a harder one opens now
 *                   and then, its plane's Daedra stronger, its sigil a
 *                   greater reward;
 *   the sea serpent a world event on M15's sea: while the player sails
 *                   in deep water a serpent rises, strikes the ship's
 *                   hull and is struck with harpoons.
 *
 * Saved as section %LF_BIG_CONTENT_SAVE_SECTION (version 1).  Nothing
 * runs while the option is off: a plain game is the base game.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_BIG_CONTENT_H
#define LF_BIG_CONTENT_H

#include <glib-object.h>

#include "lf-types.h"
#include "bigcontent/lf-content-defs.h"
#include "bigcontent/lf-content-ledger.h"
#include "bigcontent/lf-group-scale.h"
#include "bigcontent/lf-serpent-fight.h"

G_BEGIN_DECLS

/**
 * LF_BIG_CONTENT_SAVE_SECTION:
 *
 * The save section of the big content (version 1): the ledger, the
 * super dungeon run, the Elite Gate's scheduler and open gate, the
 * serpent's scheduler and fight.
 */
#define LF_BIG_CONTENT_SAVE_SECTION "bigcontent"

/**
 * LF_BIG_CONTENT_OWNER:
 *
 * The owner tag of the hook handlers #LfBigContent connects.
 */
#define LF_BIG_CONTENT_OWNER "bigcontent"

/**
 * LF_BIG_CONTENT_OVERLAY_FILE:
 *
 * The file a mod's data overlay holds to extend the catalogue: the
 * layout of data/big-content.yaml, read over the built-in catalogue in
 * the mod load order (lf_content_catalogue_parse_overlay()).
 */
#define LF_BIG_CONTENT_OVERLAY_FILE "big-content.yaml"

/**
 * LF_SUPER_TAG_PREFIX:
 *
 * Custom dungeon tags of super dungeon wings start with this
 * ("sd-3-1": run 3, wing 1).
 */
#define LF_SUPER_TAG_PREFIX "sd-"

/**
 * LF_BIG_CONTENT_ENTRY_PIXELS:
 *
 * Map pixels from a super dungeon's entrance within which the player
 * may enter it (bigcontent.anywhere lifts it).
 */
#define LF_BIG_CONTENT_ENTRY_PIXELS (2)

/**
 * LF_BIG_CONTENT_HARPOON_SECONDS:
 *
 * Seconds between the player's harpoons.
 */
#define LF_BIG_CONTENT_HARPOON_SECONDS (1.2)

#define LF_TYPE_BIG_CONTENT (lf_big_content_get_type())
G_DECLARE_FINAL_TYPE(LfBigContent, lf_big_content, LF, BIG_CONTENT, GObject)

/**
 * LfBigContent::announce:
 * @self: the big content
 * @text: the announcement
 *
 * Something worth the herald: a gate tears open, a serpent rises, a
 * keeper falls.
 */

/**
 * LfBigContent::event:
 * @self: the big content
 * @kind: what happened ("sigil", "points", "wing-cleared",
 *   "super-completed", "elite-opened", "elite-closed", "serpent-risen",
 *   "serpent-slain", "serpent-gone")
 * @id: the thing it concerns (a sigil's, dungeon's, grade's or
 *   serpent's id)
 *
 * The same as the %LF_HOOK_BIG_CONTENT_EVENT hook, for C code.
 */

/**
 * lf_big_content_attach:
 * @session: a session
 *
 * The session's big content, made on the first call (object data of
 * the session): the save section, the hooks (every update, new games,
 * loads, level-ups, spawns, deaths, the gates' close and the formula
 * hooks while an effect is on) and the slash command /content.  It does
 * nothing while `bigcontent.enabled` is off.
 *
 * Returns: (transfer none): the big content
 */
LfBigContent *
lf_big_content_attach(LfSession *session);

/**
 * lf_big_content_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): its big content, once attached
 */
LfBigContent *
lf_big_content_get_for_session(LfSession *session);

/**
 * lf_big_content_get_session:
 * @self: the big content
 *
 * Returns: (transfer none) (nullable): its session
 */
LfSession *
lf_big_content_get_session(LfBigContent *self);

/**
 * lf_big_content_is_enabled:
 * @self: the big content
 *
 * Returns: whether `bigcontent.enabled` is on
 */
gboolean
lf_big_content_is_enabled(LfBigContent *self);

/**
 * lf_big_content_get_party_size:
 * @self: the big content
 *
 * Returns: the players the content scales for (`bigcontent.party-size`)
 */
guint
lf_big_content_get_party_size(LfBigContent *self);

/**
 * lf_big_content_get_catalogue:
 * @self: the big content
 *
 * Returns: (transfer none): the catalogue it runs: the built-in one,
 *   with the mods' overlays (lf_big_content_refresh_catalogue())
 */
LfContentCatalogue *
lf_big_content_get_catalogue(LfBigContent *self);

/**
 * lf_big_content_set_catalogue:
 * @self: the big content
 * @catalogue: the catalogue to run (referenced)
 *
 * Runs @catalogue from now on; the ledger keeps every id (one the
 * catalogue does not know has no effect), and a run, gate or serpent of
 * an entry that is gone simply finds nothing more to do.
 */
void
lf_big_content_set_catalogue(
	LfBigContent       *self,
	LfContentCatalogue *catalogue
);

/**
 * lf_big_content_refresh_catalogue:
 * @self: the big content
 * @error: return location for a #GError
 *
 * Reads %LF_BIG_CONTENT_OVERLAY_FILE from every mod overlay of the
 * session's VFS (lf_vfs_find_override_all(), the lowest mod first) over
 * the built-in catalogue, when the files or their contents changed
 * since the last read.  The content does this when it attaches, at each new
 * game and before its save section loads.  A file that does not parse
 * leaves the built-in catalogue in play, warns and fails with the
 * file's error.
 *
 * Returns: %TRUE when the catalogue is the mods' (or there are none)
 */
gboolean
lf_big_content_refresh_catalogue(
	LfBigContent  *self,
	GError       **error
);

/**
 * lf_big_content_get_realm_serpent:
 * @self: the big content
 * @out_room: (out) (optional) (transfer full) (nullable): the exterior
 *   room key it is in
 * @out_name: (out) (optional) (transfer full) (nullable): its name
 * @out_x: (out) (optional): its X in the room's frame
 * @out_z: (out) (optional): its Z in the room's frame
 * @out_health: (out) (optional): its health
 * @out_max_health: (out) (optional): its maximum health
 *
 * Online: the sea serpent the realm runs where the player sails, as the
 * realm last told it (it speaks of it every second; after five silent
 * seconds it is gone from view).  The game draws it like the offline
 * fight's.
 *
 * Returns: %TRUE when the realm has a serpent up near the player
 */
gboolean
lf_big_content_get_realm_serpent(
	LfBigContent  *self,
	gchar        **out_room,
	gchar        **out_name,
	gdouble       *out_x,
	gdouble       *out_z,
	guint         *out_health,
	guint         *out_max_health
);

/**
 * lf_big_content_get_ledger:
 * @self: the big content
 *
 * Returns: (transfer none): the character's ledger
 */
LfContentLedger *
lf_big_content_get_ledger(LfBigContent *self);

/**
 * lf_big_content_update:
 * @self: the big content
 * @delta: real seconds since the last update
 *
 * One tick (the post-update hook calls it): the Elite Gate scheduler,
 * the serpent's scheduler and fight, the super dungeon keeper.  Tests
 * and scripts may call it themselves.
 */
void
lf_big_content_update(
	LfBigContent *self,
	gdouble       delta
);

/* --- sigils and the Firmament --- */

/**
 * lf_big_content_give_sigil:
 * @self: the big content
 * @set_id: a sigil set's id
 * @seed: the roll's seed
 * @error: return location for a #GError
 *
 * Rolls a sigil of the set (the one the character has fewest of), adds
 * it to the ledger and says so.
 *
 * Returns: (transfer none) (nullable): the sigil's id (the
 *   catalogue's); %LF_ERROR_NOT_ALLOWED while the option is off,
 *   %LF_ERROR_NOT_FOUND for an unknown set
 */
const gchar *
lf_big_content_give_sigil(
	LfBigContent  *self,
	const gchar   *set_id,
	guint64        seed,
	GError       **error
);

/**
 * lf_big_content_add_points:
 * @self: the big content
 * @points: Firmament points earned
 * @reason: (nullable): why, said to the player
 */
void
lf_big_content_add_points(
	LfBigContent *self,
	guint         points,
	const gchar  *reason
);

/**
 * lf_big_content_unlock:
 * @self: the big content
 * @node_id: a star's id
 * @error: return location for a #GError
 *
 * lf_content_ledger_unlock_node() with the game's message.
 *
 * Returns: %TRUE when the star is unlocked
 */
gboolean
lf_big_content_unlock(
	LfBigContent  *self,
	const gchar   *node_id,
	GError       **error
);

/**
 * lf_big_content_respec:
 * @self: the big content
 * @error: return location for a #GError
 *
 * Takes every star back for `bigcontent.respec-gold` gold per point
 * spent; the gold must be there first.
 *
 * Returns: %TRUE when the stars were taken back; %LF_ERROR_NOT_ALLOWED
 *   when the gold is short
 */
gboolean
lf_big_content_respec(
	LfBigContent  *self,
	GError       **error
);

/* --- rewards --- */

/**
 * lf_big_content_give_reward:
 * @self: the big content
 * @reward: (skip): what a clear gives
 * @level: the content's level
 * @party_size: the players it was cleared by
 * @source: what was cleared ("super:drowned-reliquary", ...), said to
 *   the player and counted as a clear
 * @seed: the seed of the rolls
 * @out_sigil: (out) (optional) (transfer none): the sigil dropped, or
 *   %NULL
 *
 * Gold (per level, and for the group's loot scale), a gear piece of the
 * reward's tier raised for the group, a sigil by chance, Firmament
 * points.
 *
 * Returns: the gold given
 */
guint
lf_big_content_give_reward(
	LfBigContent         *self,
	const LfContentReward *reward,
	gint                  level,
	guint                 party_size,
	const gchar          *source,
	guint64               seed,
	const gchar         **out_sigil
);

/* --- super dungeons --- */

/**
 * lf_big_content_enter_super:
 * @self: the big content
 * @id: a super dungeon's id
 * @wing: the wing (0 .. its wings - 1); each needs the one before cleared
 * @error: return location for a #GError
 *
 * Enters a wing: from the street near the dungeon's entrance (or
 * anywhere with `bigcontent.anywhere`), or from the wing before it.  The
 * wing is grown from the run's seed (the same layout on every visit),
 * its Daedra, undead or giants scale to the player's level and the
 * party, and its keeper stands at the far end.
 *
 * Returns: %TRUE when entered; %LF_ERROR_NOT_ALLOWED (off, too low a
 *   level, too far from the entrance, the wing before not cleared,
 *   another run's wing open), %LF_ERROR_NOT_FOUND (unknown dungeon, no
 *   location at its pixel, no dungeon blocks)
 */
gboolean
lf_big_content_enter_super(
	LfBigContent  *self,
	const gchar   *id,
	guint          wing,
	GError       **error
);

/**
 * lf_big_content_get_super_run:
 * @self: the big content
 * @out_wings_cleared: (out) (optional): wings cleared
 * @out_wing: (out) (optional): the wing the player is in, -1 when not
 *   inside one
 *
 * Returns: (transfer none) (nullable): the id of the super dungeon being
 *   run, %NULL when none
 */
const gchar *
lf_big_content_get_super_run(
	LfBigContent *self,
	guint        *out_wings_cleared,
	gint         *out_wing
);

/**
 * lf_big_content_get_keeper:
 * @self: the big content
 *
 * Returns: the load id of the current wing's keeper, 0 when none stands
 */
guint64
lf_big_content_get_keeper(LfBigContent *self);

/**
 * lf_big_content_abandon_super:
 * @self: the big content
 *
 * Forgets the run (its cleared wings) so another may begin; the
 * lockouts stay.
 *
 * Returns: %TRUE when a run was forgotten
 */
gboolean
lf_big_content_abandon_super(LfBigContent *self);

/* --- Elite Gates --- */

/**
 * lf_big_content_open_elite_gate:
 * @self: the big content
 * @grade_id: an Elite Gate grade's id
 * @error: return location for a #GError
 *
 * Opens an Elite Gate of the grade near the player now (scripts, the
 * console, tests): an M13 Oblivion gate with the grade's scaling.
 *
 * Returns: %TRUE; %LF_ERROR_NOT_ALLOWED when the option is off, the
 *   player's level is below the grade's or a gate is open already,
 *   %LF_ERROR_NOT_FOUND for an unknown grade
 */
gboolean
lf_big_content_open_elite_gate(
	LfBigContent  *self,
	const gchar   *grade_id,
	GError       **error
);

/**
 * lf_big_content_get_elite_grade:
 * @self: the big content
 *
 * Returns: (transfer none) (nullable): the grade of the open gate when
 *   it is an Elite Gate, %NULL otherwise
 */
const gchar *
lf_big_content_get_elite_grade(LfBigContent *self);

/**
 * lf_big_content_get_elite_next_opening:
 * @self: the big content
 * @grade_id: a grade's id
 *
 * Returns: game seconds of the grade's next window's opening, 0 when
 *   unknown or off
 */
guint64
lf_big_content_get_elite_next_opening(
	LfBigContent *self,
	const gchar  *grade_id
);

/* --- the sea serpent --- */

/**
 * lf_big_content_summon_serpent:
 * @self: the big content
 * @serpent_id: a serpent's id
 * @error: return location for a #GError
 *
 * Raises a serpent near the ship at the helm now (scripts, the console,
 * tests).
 *
 * Returns: %TRUE; %LF_ERROR_NOT_ALLOWED when off, a serpent is up
 *   already or no ship is at the helm, %LF_ERROR_NOT_FOUND for an
 *   unknown serpent
 */
gboolean
lf_big_content_summon_serpent(
	LfBigContent  *self,
	const gchar   *serpent_id,
	GError       **error
);

/**
 * lf_big_content_get_serpent:
 * @self: the big content
 *
 * Returns: (transfer none) (nullable): the serpent's fight, %NULL when
 *   none is up
 */
LfSerpentFight *
lf_big_content_get_serpent(LfBigContent *self);

/**
 * lf_big_content_harpoon:
 * @self: the big content
 * @error: return location for a #GError
 *
 * The player's harpoon: damage by level (and the attack damage
 * effects), once every %LF_BIG_CONTENT_HARPOON_SECONDS, at a serpent
 * within reach of the helm's ship.  The ship's crew harpoon by
 * themselves.
 *
 * Returns: the health taken off the serpent; 0 with %LF_ERROR_NOT_ALLOWED
 *   when no serpent is in reach or the last harpoon was too soon
 */
guint
lf_big_content_harpoon(
	LfBigContent  *self,
	GError       **error
);

/* --- on a realm --- */

/**
 * LfBigContentRemoteFunc:
 * @self: the big content
 * @command: a /content command as the player typed it ("start super ID")
 * @user_data: the data given to lf_big_content_set_remote()
 *
 * Sends a command to the realm.
 *
 * Returns: %TRUE when the realm took the command (the player plays on
 *   it), %FALSE to run it here
 */
typedef gboolean (*LfBigContentRemoteFunc)(
	LfBigContent *self,
	const gchar  *command,
	gpointer      user_data
);

/**
 * lf_big_content_set_remote:
 * @self: the big content
 * @func: (nullable) (scope notified) (closure user_data): the realm's side,
 *   %NULL for none
 * @user_data: data for @func
 * @notify: (nullable): frees @user_data
 *
 * The online feature hands every /content command and the harpoon to
 * the realm while the player plays on one: the realm's ledger is the
 * character's there.
 */
void
lf_big_content_set_remote(
	LfBigContent            *self,
	LfBigContentRemoteFunc   func,
	gpointer                 user_data,
	GDestroyNotify           notify
);

/**
 * lf_big_content_set_remote_effects:
 * @self: the big content
 * @amounts: (array fixed-size=8) (nullable): the realm ledger's totals of
 *   each #LfContentEffectKind, %NULL to use the local ledger again
 *
 * While set, the formula hooks use these totals instead of the local
 * ledger's (the realm sends them as its "ledger" event).
 */
void
lf_big_content_set_remote_effects(
	LfBigContent *self,
	const gint   *amounts
);

/**
 * lf_big_content_run_remote:
 * @self: the big content
 * @command: a /content command
 *
 * Returns: %TRUE when the realm took it
 */
gboolean
lf_big_content_run_remote(
	LfBigContent *self,
	const gchar  *command
);

/**
 * lf_big_content_enter_realm_wing:
 * @self: the big content
 * @kind: "super" or "elite"
 * @def_id: the super dungeon's or the grade's id
 * @wing: the wing (0 for an Elite Gate)
 * @tag: the custom dungeon's tag the realm named
 * @seed: the layout's seed the realm named
 * @map_x: the map pixel X of the dungeon's location
 * @map_y: its Y
 * @level: the group's level (picks an Elite Gate's roster)
 * @error: return location for a #GError
 *
 * The realm told the player to enter a wing: the same layout the realm
 * runs (lf_super_wing_make()), entered from the street or from the wing
 * before; the realm's foes are puppets here (U17.1), so nothing is
 * spawned or scaled locally.
 *
 * Returns: %TRUE when entered
 */
gboolean
lf_big_content_enter_realm_wing(
	LfBigContent  *self,
	const gchar   *kind,
	const gchar   *def_id,
	guint          wing,
	const gchar   *tag,
	guint32        seed,
	gint           map_x,
	gint           map_y,
	gint           level,
	GError       **error
);

/**
 * lf_big_content_apply_serpent_strike:
 * @self: the big content
 * @hull: the hull points the realm's serpent took
 *
 * The strike of a realm serpent on the ship at the helm: the hull never
 * falls below one point.
 *
 * Returns: %TRUE when a ship took it
 */
gboolean
lf_big_content_apply_serpent_strike(
	LfBigContent *self,
	guint         hull
);

/**
 * lf_big_content_harpoon_action:
 * @self: the big content
 *
 * The harpoon key: the realm's harpoon while playing on one, else
 * lf_big_content_harpoon().
 *
 * Returns: %TRUE when a harpoon was thrown
 */
gboolean
lf_big_content_harpoon_action(LfBigContent *self);

/* --- saving --- */

/**
 * lf_big_content_save_state:
 * @self: the big content
 *
 * Returns: (transfer full): the section's state, an a{sv}
 */
GVariant *
lf_big_content_save_state(LfBigContent *self);

/**
 * lf_big_content_restore_state:
 * @self: the big content
 * @state: a state of lf_big_content_save_state()
 * @error: return location for a #GError
 *
 * Stages everything and takes it only when all of it is valid
 * (%LF_ERROR_INVALID_DATA otherwise, nothing changed).  A run whose
 * dungeon the world still holds comes back inside it.
 *
 * Returns: %TRUE when taken
 */
gboolean
lf_big_content_restore_state(
	LfBigContent  *self,
	GVariant      *state,
	GError       **error
);

/**
 * lf_big_content_reset:
 * @self: the big content
 *
 * Forgets everything (a new game).
 */
void
lf_big_content_reset(LfBigContent *self);

/**
 * lf_big_content_get_last_announcement:
 * @self: the big content
 *
 * Returns: (transfer none) (nullable): the last announcement
 */
const gchar *
lf_big_content_get_last_announcement(LfBigContent *self);

G_END_DECLS

#endif /* LF_BIG_CONTENT_H */
