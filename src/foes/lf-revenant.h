/*
 * lf-revenant.h - one revenant of a feud, and the feud's rules
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M12 unit U12.3 (docs/entity/revenants.org).  #LfRevenant is one record
 * of a character's feud ledger: a foe that killed the player or escaped
 * at low health, remembered with its kind, its grade, its name ("Given
 * the Epithet", the naming rule of special foes), its deeds, when it is
 * due back, its lair and how its feud ended.  The functions below are
 * the feud's pure rules (strength per grade, names, taunts, the band,
 * the trophy, the choice of a lair); #LfRevenants applies them to a
 * session.  The shape is re-derived from Daggerfall Online's revenants
 * (MIT; no code copied, our own numbers and lines).
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_REVENANT_H
#define LF_REVENANT_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "foes/lf-foe-rank.h"
#include "items/lf-item-tier.h"
#include "formats/lf-maps-file.h"

G_BEGIN_DECLS

/**
 * LfRevenantDeed:
 * @LF_REVENANT_DEED_SLEW: it killed the player
 * @LF_REVENANT_DEED_FLED: it broke and ran at low health and got away
 *
 * What made (or last raised) a revenant.  Nicks "slew", "fled".
 */
typedef enum {
	LF_REVENANT_DEED_SLEW = 0,
	LF_REVENANT_DEED_FLED
} LfRevenantDeed;

GType lf_revenant_deed_get_type(void) G_GNUC_CONST;
#define LF_TYPE_REVENANT_DEED (lf_revenant_deed_get_type())

/**
 * LfRevenantState:
 * @LF_REVENANT_STATE_BIDING: waiting to return (due at its time)
 * @LF_REVENANT_STATE_OUT: standing in the world as a foe
 * @LF_REVENANT_STATE_YIELDED: beaten, on its knees, waiting for the
 *   player's choice (kill or spare)
 * @LF_REVENANT_STATE_ENDED: the feud is over (see #LfRevenantEnd)
 *
 * Nicks "biding", "out", "yielded", "ended".
 */
typedef enum {
	LF_REVENANT_STATE_BIDING = 0,
	LF_REVENANT_STATE_OUT,
	LF_REVENANT_STATE_YIELDED,
	LF_REVENANT_STATE_ENDED
} LfRevenantState;

GType lf_revenant_state_get_type(void) G_GNUC_CONST;
#define LF_TYPE_REVENANT_STATE (lf_revenant_state_get_type())

/**
 * LfRevenantEnd:
 * @LF_REVENANT_END_NONE: the feud goes on
 * @LF_REVENANT_END_SLAIN: beaten and killed by the player (a trophy)
 * @LF_REVENANT_END_SPARED: beaten and spared, it became an ally
 * @LF_REVENANT_END_LAIR_CLEARED: beaten and killed in its own lair
 * @LF_REVENANT_END_DIED: killed by someone else before it yielded
 * @LF_REVENANT_END_FORGOTTEN: pushed out of the ledger by a newer one
 *
 * How a feud ended.  Nicks "none", "slain", "spared", "lair-cleared",
 * "died", "forgotten".
 */
typedef enum {
	LF_REVENANT_END_NONE = 0,
	LF_REVENANT_END_SLAIN,
	LF_REVENANT_END_SPARED,
	LF_REVENANT_END_LAIR_CLEARED,
	LF_REVENANT_END_DIED,
	LF_REVENANT_END_FORGOTTEN
} LfRevenantEnd;

GType lf_revenant_end_get_type(void) G_GNUC_CONST;
#define LF_TYPE_REVENANT_END (lf_revenant_end_get_type())

/**
 * LfRevenantMercy:
 * @LF_REVENANT_MERCY_ALLY: spared, it swears off the feud and tells of
 *   another revenant's lair
 * @LF_REVENANT_MERCY_NEMESIS: spared, it slinks off and will return one
 *   grade stronger
 *
 * What sparing a revenant came to.  Nicks "ally", "nemesis".
 */
typedef enum {
	LF_REVENANT_MERCY_ALLY = 0,
	LF_REVENANT_MERCY_NEMESIS
} LfRevenantMercy;

GType lf_revenant_mercy_get_type(void) G_GNUC_CONST;
#define LF_TYPE_REVENANT_MERCY (lf_revenant_mercy_get_type())

/**
 * LfRevenantHabit:
 * @LF_REVENANT_HABIT_NONE: none (it never saw the player fight)
 * @LF_REVENANT_HABIT_MELEE: blades, blunt weapons and fists
 * @LF_REVENANT_HABIT_RANGED: arrows and thrown missiles
 * @LF_REVENANT_HABIT_MAGIC: spells
 *
 * A way of fighting (G9, the feud's later arc): the habit a revenant
 * learned of the player (the way the player hurt it most in the fight
 * of its last deed) and the weakness it hides.  Nicks "none", "melee",
 * "ranged", "magic".
 */
typedef enum {
	LF_REVENANT_HABIT_NONE = 0,
	LF_REVENANT_HABIT_MELEE,
	LF_REVENANT_HABIT_RANGED,
	LF_REVENANT_HABIT_MAGIC
} LfRevenantHabit;

GType lf_revenant_habit_get_type(void) G_GNUC_CONST;
#define LF_TYPE_REVENANT_HABIT (lf_revenant_habit_get_type())

/**
 * LF_REVENANT_N_HABITS:
 * The number of #LfRevenantHabit values (with none).
 */
#define LF_REVENANT_N_HABITS (4)

/**
 * LF_REVENANT_MAX_GRADE:
 * The highest grade a revenant reaches (each deed after the first, and a
 * nemesis's return, raises it by one).
 */
#define LF_REVENANT_MAX_GRADE (5)

/**
 * LF_REVENANT_HEALTH_PER_GRADE:
 * A returning revenant's health is its rank's times 1 + this per grade.
 */
#define LF_REVENANT_HEALTH_PER_GRADE (0.25)

/**
 * LF_REVENANT_DAMAGE_PER_GRADE:
 * Its blows are its rank's times 1 + this per grade.
 */
#define LF_REVENANT_DAMAGE_PER_GRADE (0.1)

/**
 * LF_REVENANT_LEVEL_PER_GRADE:
 * Levels a revenant gains per grade over the level it was made at.
 */
#define LF_REVENANT_LEVEL_PER_GRADE (2)

/**
 * LF_REVENANT_CHAMPION_GRADE:
 * From this grade a revenant returns as a champion (an elite before).
 */
#define LF_REVENANT_CHAMPION_GRADE (3)

/**
 * LF_REVENANT_LAIR_GRADE:
 * From this grade a revenant claims a lair (foes.revenant-lairs).
 */
#define LF_REVENANT_LAIR_GRADE (2)

/**
 * LF_REVENANT_BAND_MAX:
 * The most followers a revenant brings (one a grade past the first).
 */
#define LF_REVENANT_BAND_MAX (3)

/**
 * LF_REVENANT_RETURN_MIN_SECONDS:
 * Game seconds after its deed before a revenant is due (one day).
 */
#define LF_REVENANT_RETURN_MIN_SECONDS (86400)

/**
 * LF_REVENANT_RETURN_MAX_SECONDS:
 * ... at most (three days).
 */
#define LF_REVENANT_RETURN_MAX_SECONDS (259200)

/**
 * LF_REVENANT_LOST_SECONDS:
 * A revenant that stood and was left behind (a load, a space left) is
 * due again this many game seconds later (six hours).
 */
#define LF_REVENANT_LOST_SECONDS (21600)

/**
 * LF_REVENANT_FLEE_HEALTH:
 * The share of its health under which a foe the player hurts may break
 * and run (foes.revenant-flee-chance).
 */
#define LF_REVENANT_FLEE_HEALTH (0.2)

/**
 * LF_REVENANT_FLEE_SECONDS:
 * Seconds of simulation a fleeing foe runs before it has escaped (or is
 * cornered).
 */
#define LF_REVENANT_FLEE_SECONDS (6.0)

/**
 * LF_REVENANT_FLEE_SPEED:
 * Metres per second a fleeing foe runs.
 */
#define LF_REVENANT_FLEE_SPEED (4.5f)

/**
 * LF_REVENANT_ESCAPE_NEAR:
 * A fleeing foe whose run ends within this many metres of the player is
 * cornered: it turns and fights to the end.
 */
#define LF_REVENANT_ESCAPE_NEAR (12.0f)

/**
 * LF_REVENANT_ESCAPE_DISTANCE:
 * A fleeing foe this many metres off has escaped at once.
 */
#define LF_REVENANT_ESCAPE_DISTANCE (30.0f)

/**
 * LF_REVENANT_TAUNT_DISTANCE:
 * Metres within which a returned revenant taunts the player (once a
 * return).
 */
#define LF_REVENANT_TAUNT_DISTANCE (25.0f)

/**
 * LF_REVENANT_YIELD_SECONDS:
 * Seconds of simulation a beaten revenant kneels; left longer, it slips
 * away (one grade stronger).
 */
#define LF_REVENANT_YIELD_SECONDS (90.0)

/**
 * LF_REVENANT_YIELD_ASK_REACH:
 * Metres within which a kneeling revenant asks the player again, after
 * the player stepped back out of %LF_REVENANT_YIELD_LEAVE_REACH.
 */
#define LF_REVENANT_YIELD_ASK_REACH (2.5f)

/**
 * LF_REVENANT_YIELD_LEAVE_REACH:
 * See %LF_REVENANT_YIELD_ASK_REACH.
 */
#define LF_REVENANT_YIELD_LEAVE_REACH (4.0f)

/**
 * LF_REVENANT_YIELD_ESCAPE_DISTANCE:
 * A kneeling revenant the player walks this far from slips away.
 */
#define LF_REVENANT_YIELD_ESCAPE_DISTANCE (60.0f)

/**
 * LF_REVENANT_ALLY_PER_MILLE:
 * Per mille of spared revenants that become allies (the rest nemeses);
 * one spared in its own lair always does.
 */
#define LF_REVENANT_ALLY_PER_MILLE (500)

/**
 * LF_REVENANT_HABIT_SCALE:
 * With foes.revenant-arc, the player's blows of the habit a revenant
 * learned do this share of their damage (it has learned to meet them).
 */
#define LF_REVENANT_HABIT_SCALE (0.75)

/**
 * LF_REVENANT_WEAKNESS_SCALE:
 * The player's blows of a revenant's hidden weakness do this many times
 * their damage.
 */
#define LF_REVENANT_WEAKNESS_SCALE (1.5)

/**
 * LF_REVENANT_LAST_STAND_HEALTH:
 * Under this share of its health a standing revenant makes its last
 * stand (once a return).
 */
#define LF_REVENANT_LAST_STAND_HEALTH (0.25)

/**
 * LF_REVENANT_LAST_STAND_SECONDS:
 * How long a last stand lasts.
 */
#define LF_REVENANT_LAST_STAND_SECONDS (12.0)

/**
 * LF_REVENANT_LAST_STAND_SCALE:
 * Its blows during a last stand do this many times their damage.
 */
#define LF_REVENANT_LAST_STAND_SCALE (1.5)

/**
 * LF_REVENANT_SIGNATURE_SECONDS:
 * A standing revenant's signature blow comes this many seconds after it
 * first strikes, and again as often.
 */
#define LF_REVENANT_SIGNATURE_SECONDS (10.0)

/**
 * LF_REVENANT_SIGNATURE_SCALE:
 * A signature blow does this many times the blow's damage.
 */
#define LF_REVENANT_SIGNATURE_SCALE (2.0)

#define LF_TYPE_REVENANT (lf_revenant_get_type())

/**
 * LfRevenant:
 *
 * One record of a feud ledger.  Reference counted; #LfRevenants owns the
 * live records and changes them, everything else only reads them.
 */
typedef struct _LfRevenant LfRevenant;

GType
lf_revenant_get_type(void) G_GNUC_CONST;

/**
 * lf_revenant_ref:
 * @self: a revenant
 *
 * Returns: (transfer full): @self
 */
LfRevenant *
lf_revenant_ref(LfRevenant *self);

/**
 * lf_revenant_unref:
 * @self: (transfer full): a revenant
 */
void
lf_revenant_unref(LfRevenant *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfRevenant, lf_revenant_unref)

/**
 * lf_revenant_get_id:
 * @self: a revenant
 *
 * Returns: its id in its ledger, from 1, never reused
 */
guint
lf_revenant_get_id(const LfRevenant *self);

/**
 * lf_revenant_get_revision:
 * @self: a revenant
 *
 * Returns: the ledger revision of its last change (a merge keeps the
 *   copy of the higher revision)
 */
guint
lf_revenant_get_revision(const LfRevenant *self);

/**
 * lf_revenant_get_seed:
 * @self: a revenant
 *
 * Returns: the seed of its name, return delays, band and trophy
 */
guint32
lf_revenant_get_seed(const LfRevenant *self);

/**
 * lf_revenant_get_name:
 * @self: a revenant
 *
 * Returns: (transfer none): "Given the Epithet"
 */
const gchar *
lf_revenant_get_name(const LfRevenant *self);

/**
 * lf_revenant_get_given:
 * @self: a revenant
 *
 * Returns: (transfer none): its given name, kept for good
 */
const gchar *
lf_revenant_get_given(const LfRevenant *self);

/**
 * lf_revenant_get_kind_name:
 * @self: a revenant
 *
 * Returns: (transfer none): what it is ("Orc")
 */
const gchar *
lf_revenant_get_kind_name(const LfRevenant *self);

/**
 * lf_revenant_get_mobile_id:
 * @self: a revenant
 *
 * Returns: the mobile id it stands as
 */
gint
lf_revenant_get_mobile_id(const LfRevenant *self);

/**
 * lf_revenant_is_humanoid:
 * @self: a revenant
 *
 * Returns: %TRUE for a person (a class foe), who speaks its taunts
 */
gboolean
lf_revenant_is_humanoid(const LfRevenant *self);

/**
 * lf_revenant_get_level:
 * @self: a revenant
 *
 * Returns: the level it was made at
 */
gint
lf_revenant_get_level(const LfRevenant *self);

/**
 * lf_revenant_get_grade:
 * @self: a revenant
 *
 * Returns: its grade, 1 .. %LF_REVENANT_MAX_GRADE
 */
gint
lf_revenant_get_grade(const LfRevenant *self);

/**
 * lf_revenant_get_rank:
 * @self: a revenant
 *
 * Returns: the rank it stood as when made (#LfFoeRank)
 */
LfFoeRank
lf_revenant_get_rank(const LfRevenant *self);

/**
 * lf_revenant_get_affixes:
 * @self: a revenant
 *
 * Returns: a champion's powers (#LfFoeAffix bits), kept between returns
 */
guint
lf_revenant_get_affixes(const LfRevenant *self);

/**
 * lf_revenant_get_deed:
 * @self: a revenant
 *
 * Returns: its last deed
 */
LfRevenantDeed
lf_revenant_get_deed(const LfRevenant *self);

/**
 * lf_revenant_get_state:
 * @self: a revenant
 *
 * Returns: where it is in its feud
 */
LfRevenantState
lf_revenant_get_state(const LfRevenant *self);

/**
 * lf_revenant_get_end:
 * @self: a revenant
 *
 * Returns: how its feud ended (%LF_REVENANT_END_NONE while it goes on)
 */
LfRevenantEnd
lf_revenant_get_end(const LfRevenant *self);

/**
 * lf_revenant_is_living:
 * @self: a revenant
 *
 * Returns: %TRUE while its feud goes on
 */
gboolean
lf_revenant_is_living(const LfRevenant *self);

/**
 * lf_revenant_get_kills:
 * @self: a revenant
 *
 * Returns: times it killed the player
 */
guint
lf_revenant_get_kills(const LfRevenant *self);

/**
 * lf_revenant_get_escapes:
 * @self: a revenant
 *
 * Returns: times it got away (fled, slipped away, spared as a nemesis)
 */
guint
lf_revenant_get_escapes(const LfRevenant *self);

/**
 * lf_revenant_get_returns:
 * @self: a revenant
 *
 * Returns: times it stood again
 */
guint
lf_revenant_get_returns(const LfRevenant *self);

/**
 * lf_revenant_get_born:
 * @self: a revenant
 *
 * Returns: game seconds (lf_world_time_to_seconds()) it was made at
 */
guint64
lf_revenant_get_born(const LfRevenant *self);

/**
 * lf_revenant_get_due:
 * @self: a revenant
 *
 * Returns: game seconds from which it may return
 */
guint64
lf_revenant_get_due(const LfRevenant *self);

/**
 * lf_revenant_get_origin:
 * @self: a revenant
 * @map_x: (out) (optional): the world map pixel X where it was made
 * @map_y: (out) (optional): ... Y
 *
 * Returns: %FALSE when it was made nowhere known
 */
gboolean
lf_revenant_get_origin(
	const LfRevenant *self,
	gint             *map_x,
	gint             *map_y
);

/**
 * lf_revenant_get_lair:
 * @self: a revenant
 * @map_x: (out) (optional): its lair's world map pixel X
 * @map_y: (out) (optional): ... Y
 *
 * Returns: (transfer none) (nullable): the lair's location name, %NULL
 *   without a lair
 */
const gchar *
lf_revenant_get_lair(
	const LfRevenant *self,
	gint             *map_x,
	gint             *map_y
);

/**
 * lf_revenant_get_trophy:
 * @self: a revenant
 *
 * Returns: (transfer none) (nullable): the name of the trophy its death
 *   gave, %NULL before
 */
const gchar *
lf_revenant_get_trophy(const LfRevenant *self);

/**
 * lf_revenant_get_told:
 * @self: a revenant
 *
 * Returns: for one spared as an ally, the id of the revenant whose lair
 *   it told of (0 none; kept until the ledger is reloaded)
 */
guint
lf_revenant_get_told(const LfRevenant *self);

/**
 * lf_revenant_get_load_id:
 * @self: a revenant
 *
 * Returns: the load id of the foe it stands as (0 when not standing)
 */
guint64
lf_revenant_get_load_id(const LfRevenant *self);

/**
 * lf_revenant_save_state:
 * @self: a revenant
 *
 * Returns: (transfer full): its record (a{sv}; docs/entity/revenants.org)
 */
GVariant *
lf_revenant_save_state(const LfRevenant *self);

/**
 * lf_revenant_new_from_state:
 * @state: a record of lf_revenant_save_state()
 * @error: return location for a #GError
 *
 * Reads a record, checking every field.
 *
 * Returns: (transfer full) (nullable): the revenant, or %NULL with
 *   %LF_ERROR_INVALID_DATA
 */
LfRevenant *
lf_revenant_new_from_state(
	GVariant  *state,
	GError   **error
);

/* --- the rules --- */

/**
 * lf_revenant_rank_for_grade:
 * @rank: the rank it was made at
 * @grade: its grade
 *
 * Returns: the rank it returns as: an elite, a champion from
 *   %LF_REVENANT_CHAMPION_GRADE or when it was one already
 */
LfFoeRank
lf_revenant_rank_for_grade(
	LfFoeRank rank,
	gint      grade
);

/**
 * lf_revenant_health_scale:
 * @grade: a grade
 *
 * Returns: 1 + %LF_REVENANT_HEALTH_PER_GRADE x @grade (clamped)
 */
gdouble
lf_revenant_health_scale(gint grade);

/**
 * lf_revenant_damage_scale:
 * @grade: a grade
 *
 * Returns: 1 + %LF_REVENANT_DAMAGE_PER_GRADE x @grade (clamped)
 */
gdouble
lf_revenant_damage_scale(gint grade);

/**
 * lf_revenant_level_for_grade:
 * @level: the level it was made at
 * @grade: its grade
 *
 * Returns: @level + %LF_REVENANT_LEVEL_PER_GRADE x @grade, at most 100
 */
gint
lf_revenant_level_for_grade(
	gint level,
	gint grade
);

/**
 * lf_revenant_band_size:
 * @grade: a grade
 *
 * Returns: its followers: one a grade past the first, at most
 *   %LF_REVENANT_BAND_MAX
 */
guint
lf_revenant_band_size(gint grade);

/**
 * lf_revenant_make_epithet:
 * @deed: its last deed
 * @grade: its grade
 * @seed: its seed
 * @player: (nullable): the player's first name ("Bane of Ayla")
 *
 * The epithet of a revenant: by its deed (a killer's, a runaway's),
 * from %LF_REVENANT_CHAMPION_GRADE the risen ones', picked by @seed and
 * @grade (each new grade a new epithet).
 *
 * Returns: (transfer full): the epithet ("Butcher")
 */
gchar *
lf_revenant_make_epithet(
	LfRevenantDeed  deed,
	gint            grade,
	guint32         seed,
	const gchar    *player
);

/**
 * lf_revenant_make_given:
 * @humanoid: a person (human names) rather than a creature
 * @seed: its seed
 *
 * The given name of the naming rule (lf_foe_make_name()'s list).
 *
 * Returns: (transfer full): the given name
 */
gchar *
lf_revenant_make_given(
	gboolean humanoid,
	guint32  seed
);

/**
 * lf_revenant_make_taunt:
 * @self: a revenant
 * @player: (nullable): the player's first name
 *
 * What it says as it returns, by its last deed and grade (a person
 * speaks; a beast's manner is told), our own lines.
 *
 * Returns: (transfer full): the line ("Grushnak the Butcher: \"...\"")
 */
gchar *
lf_revenant_make_taunt(
	const LfRevenant *self,
	const gchar      *player
);

/**
 * lf_revenant_make_plea:
 * @self: a revenant
 *
 * What it says on its knees.
 *
 * Returns: (transfer full): the line
 */
gchar *
lf_revenant_make_plea(const LfRevenant *self);

/**
 * lf_revenant_trophy_tier:
 * @grade: a grade
 *
 * Returns: its trophy's tier: uncommon at the first grade, rare at the
 *   second, epic at the third and fourth, legendary at the fifth
 */
LfItemTier
lf_revenant_trophy_tier(gint grade);

/**
 * lf_revenant_make_trophy_name:
 * @given: its given name
 * @seed: its seed
 *
 * Returns: (transfer full): the trophy's name ("Grushnak's Grudge")
 */
gchar *
lf_revenant_make_trophy_name(
	const gchar *given,
	guint32      seed
);

/**
 * lf_revenant_return_delay:
 * @seed: its seed
 * @grade: its grade (each grade its own delay)
 *
 * Returns: game seconds from a deed to its return, between
 *   %LF_REVENANT_RETURN_MIN_SECONDS and %LF_REVENANT_RETURN_MAX_SECONDS
 */
guint64
lf_revenant_return_delay(
	guint32 seed,
	gint    grade
);

/**
 * lf_revenant_is_lair_type:
 * @type: a location type
 *
 * Returns: %TRUE for a dungeon a revenant may claim (a labyrinth, keep,
 *   ruin, graveyard or coven)
 */
gboolean
lf_revenant_is_lair_type(LfLocationType type);

/**
 * lf_revenant_pick_lair:
 * @locations: (array length=count): a region's locations
 * @count: how many
 * @from_x: the world map pixel X it was made at
 * @from_y: ... Y
 * @seed: its seed
 *
 * The lair rule: of the three claimable dungeons nearest to where it
 * was made (never that very pixel), one picked by @seed.
 *
 * Returns: the index in @locations, -1 when none is claimable
 */
gint
lf_revenant_pick_lair(
	const LfLocationSummary *locations,
	guint                    count,
	gint                     from_x,
	gint                     from_y,
	guint32                  seed
);

/**
 * lf_revenant_get_habit:
 * @self: a revenant
 *
 * Returns: the habit it learned of the player (%LF_REVENANT_HABIT_NONE
 *   before it saw the player fight)
 */
LfRevenantHabit
lf_revenant_get_habit(const LfRevenant *self);

/**
 * lf_revenant_get_weakness:
 * @self: a revenant
 *
 * Its hidden weakness, drawn from its seed (melee, ranged or magic; one
 * revenant always has the same).
 *
 * Returns: the weakness, never %LF_REVENANT_HABIT_NONE
 */
LfRevenantHabit
lf_revenant_get_weakness(const LfRevenant *self);

/**
 * lf_revenant_is_weakness_known:
 * @self: a revenant
 *
 * Returns: %TRUE once a blow of its weakness has struck it (saved)
 */
gboolean
lf_revenant_is_weakness_known(const LfRevenant *self);

/**
 * lf_revenant_habit_for_source:
 * @source: an #LfDamageSource
 *
 * Returns: the way of fighting a blow of @source is (melee and hand to
 *   hand, ranged, spell), %LF_REVENANT_HABIT_NONE for the rest (falls,
 *   traps, poison, scripts)
 */
LfRevenantHabit
lf_revenant_habit_for_source(LfDamageSource source);

/**
 * lf_revenant_pick_habit:
 * @tallies: (array fixed-size=4): blows per #LfRevenantHabit
 *
 * The habit learned from a fight: the way that landed the most blows
 * (on a tie the later of melee, ranged, magic).
 *
 * Returns: the habit, %LF_REVENANT_HABIT_NONE without a blow
 */
LfRevenantHabit
lf_revenant_pick_habit(const guint *tallies);

/**
 * lf_revenant_blow_scale:
 * @self: a revenant
 * @habit: the way the blow was struck
 *
 * The arc's scale on a player's blow: %LF_REVENANT_HABIT_SCALE for its
 * learned habit, %LF_REVENANT_WEAKNESS_SCALE for its weakness (both
 * when they are the same way: it trained against its weakness).
 *
 * Returns: the factor on the blow's damage
 */
gdouble
lf_revenant_blow_scale(
	const LfRevenant *self,
	LfRevenantHabit   habit
);

/**
 * lf_revenant_make_signature:
 * @self: a revenant
 *
 * Returns: (transfer full): the name of its signature blow, drawn from
 *   its seed (a person's from the weapon list, a beast's from the claw
 *   and fang list; "Widowmaker")
 */
gchar *
lf_revenant_make_signature(const LfRevenant *self);

/**
 * lf_revenant_make_arc_line:
 * @self: a revenant
 * @moment: "habit" (it turned a blow of its habit), "weakness" (a blow
 *   found its weakness), "last-stand" or "signature"
 *
 * Returns: (transfer full) (nullable): the HUD line of that moment, our
 *   own words; %NULL for an unknown @moment
 */
gchar *
lf_revenant_make_arc_line(
	const LfRevenant *self,
	const gchar      *moment
);

/**
 * lf_revenant_seed:
 * @load_id: the load id of the foe it was made from
 * @mobile_id: its mobile id
 * @game_seconds: when
 *
 * Returns: the seed a new revenant is given
 */
guint32
lf_revenant_seed(
	guint64 load_id,
	gint    mobile_id,
	guint64 game_seconds
);

G_END_DECLS

#endif /* LF_REVENANT_H */
