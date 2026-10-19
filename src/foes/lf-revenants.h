/*
 * lf-revenants.h - a character's feud ledger: revenants in a session
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M12 unit U12.3 (docs/entity/revenants.org).  #LfRevenants keeps the
 * character's feud ledger (foes.revenants): a foe that kills the player
 * or escapes at low health becomes a revenant; it returns later in other
 * dungeons and wilderness encounters (the spawn injection rules),
 * stronger (its level, rank, health and blows by grade), renamed and
 * taunting, with a band from its second grade and a lair it may claim;
 * beaten, it yields and the player kills it (a trophy) or spares it (an
 * ally, or a nemesis that returns).  The ledger survives the death: it
 * is saved as the section "revenants" and also written, at every change
 * (a death included), to a file of the profile's data directory that a
 * reload merges back, so classic load-on-death keeps the feud.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_REVENANTS_H
#define LF_REVENANTS_H

#include <glib-object.h>

#include "lf-types.h"
#include "foes/lf-revenant.h"
#include "entity/lf-enemy.h"
#include "items/lf-item.h"

G_BEGIN_DECLS

/**
 * LF_REVENANTS_HOOK_OWNER:
 * The owner tag of the hook handlers #LfRevenants connects.
 */
#define LF_REVENANTS_HOOK_OWNER "revenants"

/**
 * LF_REVENANTS_SAVE_SECTION:
 * The save section of the feud ledger (version 1).
 */
#define LF_REVENANTS_SAVE_SECTION "revenants"

/**
 * LF_REVENANTS_FILE_VERSION:
 * The layout version of the ledger file.
 */
#define LF_REVENANTS_FILE_VERSION (1)

/**
 * LF_REVENANTS_MAX:
 * Living revenants a ledger keeps; a new one past it makes the weakest,
 * oldest forgotten.
 */
#define LF_REVENANTS_MAX (5)

/**
 * LF_REVENANTS_ENDED_MAX:
 * Ended feuds a ledger remembers (the newest).
 */
#define LF_REVENANTS_ENDED_MAX (12)

/**
 * LF_REVENANTS_FORGOTTEN_MAX:
 * Ids of dropped records a ledger keeps so that no merge raises them.
 */
#define LF_REVENANTS_FORGOTTEN_MAX (200)

/**
 * LF_REVENANTS_LAIR_PIN_PREFIX:
 * The name prefix of a lair's map pin.
 */
#define LF_REVENANTS_LAIR_PIN_PREFIX "Lair: "

#define LF_TYPE_REVENANTS (lf_revenants_get_type())
G_DECLARE_FINAL_TYPE(LfRevenants, lf_revenants, LF, REVENANTS, GObject)

/**
 * LfRevenants:
 *
 * A session's feud ledger (object data of the session, made once by
 * lf_revenants_attach()).  Signals:
 *
 * - #LfRevenants::created (#LfRevenant, first #gboolean) when a foe
 *   became a revenant or a revenant was raised a grade;
 * - #LfRevenants::returned (#LfRevenant, #LfEnemy) when it stood again;
 * - #LfRevenants::taunted (#LfRevenant, #LfEnemy, line) once a return,
 *   when it sees the player;
 * - #LfRevenants::yielded (#LfRevenant, #LfEnemy) when it was beaten and
 *   kneels, and again when the player comes back to it: the
 *   presentation asks the player to kill or spare it;
 * - #LfRevenants::ended (#LfRevenant) when a feud ended;
 * - #LfRevenants::changed after any change of the ledger.
 */

/**
 * LfRevenants::created:
 * @self: the ledger
 * @revenant: the revenant
 * @first: %TRUE for a new revenant, %FALSE for one raised a grade
 */

/**
 * LfRevenants::returned:
 * @self: the ledger
 * @revenant: the revenant
 * @enemy: the foe it stands as
 */

/**
 * LfRevenants::taunted:
 * @self: the ledger
 * @revenant: the revenant
 * @enemy: the foe it stands as
 * @line: what it says (lf_revenant_make_taunt())
 */

/**
 * LfRevenants::yielded:
 * @self: the ledger
 * @revenant: the revenant
 * @enemy: the kneeling foe
 */

/**
 * LfRevenants::ended:
 * @self: the ledger
 * @revenant: the revenant whose feud ended
 */

/**
 * LfRevenants::changed:
 * @self: the ledger
 */

/**
 * lf_revenants_attach:
 * @session: an #LfSession
 *
 * The session's ledger: records deaths on %LF_HOOK_PLAYER_DIED, starts
 * flights on %LF_HOOK_DAMAGE_APPLIED, makes a beaten revenant yield on
 * %LF_HOOK_DAMAGE, closes one slain by another on %LF_HOOK_ENTITY_DIED,
 * injects due revenants on %LF_HOOK_ENTITY_SPAWNED, notices its lair
 * and the foes left behind on %LF_HOOK_SPACE_CHANGED, runs flights,
 * taunts and the kneeling every %LF_HOOK_POST_UPDATE, starts a new
 * ledger on %LF_HOOK_NEW_GAME and merges the ledger file on
 * %LF_HOOK_LOAD.  Registers the save section
 * %LF_REVENANTS_SAVE_SECTION and points the ledger file into the active
 * profile's data directory.
 *
 * Returns: (transfer none): the ledger
 */
LfRevenants *
lf_revenants_attach(LfSession *session);

/**
 * lf_revenants_get_for_session:
 * @session: an #LfSession
 *
 * Returns: (transfer none) (nullable): the session's ledger
 */
LfRevenants *
lf_revenants_get_for_session(LfSession *session);

/**
 * lf_revenants_get_session:
 * @self: an #LfRevenants
 *
 * Returns: (transfer none) (nullable): its session
 */
LfSession *
lf_revenants_get_session(LfRevenants *self);

/**
 * lf_revenants_is_enabled:
 * @self: an #LfRevenants
 *
 * Returns: the option foes.revenants
 */
gboolean
lf_revenants_is_enabled(LfRevenants *self);

/**
 * lf_revenants_get_ledger_id:
 * @self: an #LfRevenants
 *
 * Returns: (transfer none): the ledger's id (its file's name)
 */
const gchar *
lf_revenants_get_ledger_id(LfRevenants *self);

/**
 * lf_revenants_get_character:
 * @self: an #LfRevenants
 *
 * Returns: (transfer none): the character the ledger belongs to ("" not
 *   known yet)
 */
const gchar *
lf_revenants_get_character(LfRevenants *self);

/**
 * lf_revenants_get_count:
 * @self: an #LfRevenants
 * @living: only feuds that go on
 *
 * Returns: the records of the ledger
 */
guint
lf_revenants_get_count(
	LfRevenants *self,
	gboolean     living
);

/**
 * lf_revenants_list:
 * @self: an #LfRevenants
 *
 * Returns: (transfer full) (element-type LfRevenant): the records,
 *   the living first (highest grade first), then the ended
 */
GPtrArray *
lf_revenants_list(LfRevenants *self);

/**
 * lf_revenants_get:
 * @self: an #LfRevenants
 * @id: a revenant's id
 *
 * Returns: (transfer none) (nullable): the record
 */
LfRevenant *
lf_revenants_get(
	LfRevenants *self,
	guint        id
);

/**
 * lf_revenants_find_for_enemy:
 * @enemy: a foe
 *
 * Returns: (transfer none) (nullable): the revenant @enemy stands as
 */
LfRevenant *
lf_revenants_find_for_enemy(LfEnemy *enemy);

/**
 * lf_revenants_get_band_leader:
 * @enemy: a foe
 *
 * Returns: the id of the revenant whose band @enemy follows, 0 none
 */
guint
lf_revenants_get_band_leader(LfEnemy *enemy);

/**
 * lf_revenants_describe:
 * @enemy: a foe
 *
 * The target frame's badge line of a revenant ("Revenant III: Elite
 * Orc"), else lf_foes_describe().
 *
 * Returns: (transfer full) (nullable): the line, %NULL for a plain foe
 */
gchar *
lf_revenants_describe(LfEnemy *enemy);

/**
 * lf_revenants_get_badge_color:
 * @rgb: (out caller-allocates) (array fixed-size=3): the colour of a
 *   revenant's name and badge
 */
void
lf_revenants_get_badge_color(gfloat *rgb);

/**
 * lf_revenants_record:
 * @self: an #LfRevenants
 * @enemy: the foe
 * @deed: what it did
 * @error: return location for a #GError
 *
 * Makes @enemy a revenant, or raises the revenant it stands as (or
 * whose band it follows) a grade: its name, the deed counts, when it is
 * due, maybe a lair; %LF_HOOK_REVENANT_CREATED and
 * #LfRevenants::created; the ledger file is written.  A new revenant is
 * named on @enemy at once and stands as it.  Refused with
 * %LF_ERROR_NOT_ALLOWED for the city watch, a summoned minion or a foe
 * below foes.min-level (foes.revenants is checked by the callers, not
 * here, so scripts and tests can record).
 *
 * Returns: (transfer none) (nullable): the revenant
 */
LfRevenant *
lf_revenants_record(
	LfRevenants     *self,
	LfEnemy         *enemy,
	LfRevenantDeed   deed,
	GError         **error
);

/**
 * lf_revenants_stand:
 * @self: an #LfRevenants
 * @id: a living revenant that is not standing
 * @feet: (array fixed-size=3): engine position in the active space
 * @error: return location for a #GError
 *
 * Its return: spawns its kind at @feet at its grade's level, promoted
 * (lf_revenant_rank_for_grade() through lf_foes_promote()), its health
 * and blows scaled by grade, named, hunting the player, with its band
 * (foes.revenant-bands); %LF_HOOK_REVENANT_RETURNED and
 * #LfRevenants::returned.  %LF_ERROR_NOT_FOUND for an unknown or ended
 * revenant or a kind the catalog lacks, %LF_ERROR_NOT_ALLOWED when it
 * stands already.
 *
 * Returns: (transfer none) (nullable): the foe
 */
LfEnemy *
lf_revenants_stand(
	LfRevenants   *self,
	guint          id,
	const gfloat  *feet,
	GError       **error
);

/**
 * lf_revenants_release:
 * @self: an #LfRevenants
 * @id: a standing or kneeling revenant
 * @error: return location for a #GError
 *
 * Sends it off: its foe leaves the world and it bides again, due no
 * sooner than it was (scripts; the rule a lost revenant follows, without
 * its delay).  %LF_ERROR_NOT_ALLOWED when it does not stand.
 *
 * Returns: %TRUE when it left
 */
gboolean
lf_revenants_release(
	LfRevenants  *self,
	guint         id,
	GError      **error
);

/**
 * lf_revenants_realm_stood:
 * @self: an #LfRevenants
 * @id: a living, biding revenant
 *
 * The gaps unit G5: online the realm stands the revenant in its room (a
 * foe of the realm's, which every player there sees): it is out, its
 * return counted, with no foe of the game's own.
 *
 * Returns: %TRUE when it was biding
 */
gboolean
lf_revenants_realm_stood(
	LfRevenants *self,
	guint        id
);

/**
 * lf_revenants_realm_ended:
 * @self: an #LfRevenants
 * @id: a revenant out on the realm
 * @slain: the realm's foe fell (the feud ends, slain); %FALSE: it left
 *   the room (it bides again, due no sooner than %LF_REVENANT_LOST_SECONDS)
 *
 * The gaps unit G5: what became of the revenant the realm stood.
 *
 * Returns: %TRUE when it was out
 */
gboolean
lf_revenants_realm_ended(
	LfRevenants *self,
	guint        id,
	gboolean     slain
);

/**
 * lf_revenants_count_band:
 * @self: an #LfRevenants
 * @id: a revenant
 *
 * Returns: its followers alive in the active space
 */
guint
lf_revenants_count_band(
	LfRevenants *self,
	guint        id
);

/**
 * lf_revenants_kill:
 * @self: an #LfRevenants
 * @id: a kneeling revenant
 * @out_trophy: (out) (optional) (transfer full): the trophy
 * @error: return location for a #GError
 *
 * The player's choice "kill": the trophy (a weapon of
 * lf_revenant_trophy_tier(), named lf_revenant_make_trophy_name()) goes
 * into its body, it dies, the feud ends (slain, or lair-cleared in its
 * own lair).  %LF_ERROR_NOT_ALLOWED unless it kneels in the active
 * space.
 *
 * Returns: %TRUE when it was killed
 */
gboolean
lf_revenants_kill(
	LfRevenants  *self,
	guint         id,
	LfItem      **out_trophy,
	GError      **error
);

/**
 * lf_revenants_spare:
 * @self: an #LfRevenants
 * @id: a kneeling revenant
 * @out_mercy: (out) (optional): what came of it
 * @error: return location for a #GError
 *
 * The player's choice "spare": it leaves; an ally (%LF_REVENANT_ALLY_PER_MILLE
 * of them, all in their own lair) ends the feud and tells of another
 * living revenant's lair (claiming one for it); a nemesis bides, a grade
 * stronger.  %LF_ERROR_NOT_ALLOWED unless it kneels in the active space.
 *
 * Returns: %TRUE when it was spared
 */
gboolean
lf_revenants_spare(
	LfRevenants      *self,
	guint             id,
	LfRevenantMercy  *out_mercy,
	GError          **error
);

/**
 * lf_revenants_claim_lair:
 * @self: an #LfRevenants
 * @id: a living revenant
 * @map_x: the dungeon's world map pixel X
 * @map_y: ... Y
 * @name: the dungeon's location name
 * @error: return location for a #GError
 *
 * Makes the dungeon its lair and pins it on the travel map ("Lair:
 * <name>").  In its lair it always stands; beaten there, its feud ends.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_revenants_claim_lair(
	LfRevenants  *self,
	guint         id,
	gint          map_x,
	gint          map_y,
	const gchar  *name,
	GError      **error
);

/**
 * lf_revenants_pick_lair:
 * @self: an #LfRevenants
 * @id: a living revenant
 *
 * Claims a lair by lf_revenant_pick_lair() over the region where it was
 * made (MAPS.BSA of the session's world).
 *
 * Returns: %TRUE when it claimed one
 */
gboolean
lf_revenants_pick_lair(
	LfRevenants *self,
	guint        id
);

/**
 * lf_revenants_is_fleeing:
 * @enemy: a foe
 *
 * Returns: %TRUE while it runs from the player
 */
gboolean
lf_revenants_is_fleeing(LfEnemy *enemy);

/**
 * lf_revenants_flee:
 * @self: an #LfRevenants
 * @enemy: a living foe
 *
 * Starts its flight (as a won flee roll does): it stops fighting and
 * runs for %LF_REVENANT_FLEE_SECONDS; out of %LF_REVENANT_ESCAPE_NEAR
 * then (or %LF_REVENANT_ESCAPE_DISTANCE off at any time) it has escaped
 * and is recorded; caught, it is cornered and fights to the end.
 *
 * Returns: %TRUE when it began to run
 */
gboolean
lf_revenants_flee(
	LfRevenants *self,
	LfEnemy     *enemy
);

/**
 * lf_revenants_update:
 * @self: an #LfRevenants
 * @delta: seconds of simulation
 *
 * A due revenant's queued return, the flights, the taunts and the
 * kneeling revenants (attached: every post-update).
 */
void
lf_revenants_update(
	LfRevenants *self,
	gdouble      delta
);

/**
 * lf_revenants_save_state:
 * @self: an #LfRevenants
 *
 * Returns: (transfer full): the ledger (a{sv}: "ledger-id",
 *   "character", "next-id", "revision", "forgotten", "records")
 */
GVariant *
lf_revenants_save_state(LfRevenants *self);

/**
 * lf_revenants_restore_state:
 * @self: an #LfRevenants
 * @state: a ledger of lf_revenants_save_state()
 * @error: return location for a #GError
 *
 * Replaces the ledger, merged with the one held before when both are the
 * same ledger (the newer revision of each record wins).  Everything is
 * checked first: a bad ledger changes nothing (%LF_ERROR_INVALID_DATA).
 *
 * Returns: %TRUE on success
 */
gboolean
lf_revenants_restore_state(
	LfRevenants  *self,
	GVariant     *state,
	GError      **error
);

/**
 * lf_revenants_clear:
 * @self: an #LfRevenants
 * @character: (nullable): the character of the new ledger
 *
 * Starts an empty ledger with a new id.
 */
void
lf_revenants_clear(
	LfRevenants *self,
	const gchar *character
);

/**
 * lf_revenants_set_directory:
 * @self: an #LfRevenants
 * @directory: (nullable): where ledger files live, %NULL for none
 *
 * Ledger files are `<directory>/<ledger-id>.yaml`.
 */
void
lf_revenants_set_directory(
	LfRevenants *self,
	const gchar *directory
);

/**
 * lf_revenants_get_file:
 * @self: an #LfRevenants
 *
 * Returns: (transfer full) (nullable): the current ledger's file
 */
gchar *
lf_revenants_get_file(LfRevenants *self);

/**
 * lf_revenants_write_file:
 * @self: an #LfRevenants
 * @error: return location for a #GError
 *
 * Writes the ledger file now (standing and kneeling revenants written
 * as biding: a fresh world holds no foe for them).  Without a directory
 * it does nothing.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_revenants_write_file(
	LfRevenants  *self,
	GError      **error
);

/**
 * lf_revenants_merge_file:
 * @self: an #LfRevenants
 * @error: return location for a #GError
 *
 * Merges the current ledger's file into the ledger (the newer revision
 * of each record wins, forgotten ids stay dropped).  No file is no
 * change; a broken file is %LF_ERROR_INVALID_DATA and changes nothing.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_revenants_merge_file(
	LfRevenants  *self,
	GError      **error
);

/**
 * lf_revenants_get_ally_count:
 * @self: an #LfRevenants
 *
 * The gaps unit (G2): with `foes.revenant-companion` a spared revenant
 * that becomes an ally fights at the player's side in the space it was
 * spared in (driven by a bot brain); it leaves when it falls or the
 * player leaves the space.
 *
 * Returns: the spared allies at the player's side now
 */
guint
lf_revenants_get_ally_count(LfRevenants *self);

G_END_DECLS

#endif /* LF_REVENANTS_H */
