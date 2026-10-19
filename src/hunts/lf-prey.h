/*
 * lf-prey.h - hunts: a prey, its difficulty and the hunt's rules
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.3 (docs/entity/hunts.org).  The value side of a hunt,
 * free of any session: the difficulties and their stable nicks, the
 * prey record (a named foe made with the special foes' naming rule, or
 * a revenant of the feud ledger), the signs that lead to it and narrow
 * where it lairs, the torment schedule of hard and nightmare hunts, the
 * ambush roll and the rewards.  Every rule is a pure function of its
 * arguments (a seed instead of a random stream), so a hunt reads the
 * same after a reload.  #LfHunts (hunts/lf-hunts.h) runs them in a
 * session.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_PREY_H
#define LF_PREY_H

#include <glib-object.h>

#include "lf-types.h"
#include "foes/lf-foe-rank.h"
#include "items/lf-item-tier.h"

G_BEGIN_DECLS

/**
 * LfHuntDifficulty:
 * @LF_HUNT_DIFFICULTY_NORMAL: an elite prey, three signs, no torment
 * @LF_HUNT_DIFFICULTY_HARD: a champion prey, four signs, torment events
 * @LF_HUNT_DIFFICULTY_NIGHTMARE: a stronger champion, five signs,
 *   frequent torment, a likely ambush, the best rewards; dying ends the
 *   hunt
 *
 * How hard a hunt is.  The nicks (`normal`, `hard`, `nightmare`) are
 * saved and used by hooks and scripts.
 */
typedef enum {
	LF_HUNT_DIFFICULTY_NORMAL = 0,
	LF_HUNT_DIFFICULTY_HARD,
	LF_HUNT_DIFFICULTY_NIGHTMARE
} LfHuntDifficulty;

GType lf_hunt_difficulty_get_type(void) G_GNUC_CONST;
#define LF_TYPE_HUNT_DIFFICULTY (lf_hunt_difficulty_get_type())

/**
 * LfHuntSignKind:
 * @LF_HUNT_SIGN_TRACKS: tracks in the ground
 * @LF_HUNT_SIGN_BLOOD: a blood trail
 * @LF_HUNT_SIGN_REMAINS: the remains of something it killed
 * @LF_HUNT_SIGN_RUMOUR: a witness's rumour, heard at a hunt board (or
 *   bought from the hunt vendor as a lure)
 *
 * What a found sign was.  Tracks, blood and remains lie in the
 * wilderness and are found by walking to them; a rumour is heard.
 */
typedef enum {
	LF_HUNT_SIGN_TRACKS = 0,
	LF_HUNT_SIGN_BLOOD,
	LF_HUNT_SIGN_REMAINS,
	LF_HUNT_SIGN_RUMOUR
} LfHuntSignKind;

GType lf_hunt_sign_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_HUNT_SIGN_KIND (lf_hunt_sign_kind_get_type())

/**
 * LfHuntTorment:
 * @LF_HUNT_TORMENT_MINIONS: its minions ambush the player
 * @LF_HUNT_TORMENT_HOBBLE: a curse that slows the player's steps
 * @LF_HUNT_TORMENT_UNNERVE: a curse that spoils the player's aim
 * @LF_HUNT_TORMENT_THEFT: it steals some of the player's gold (returned
 *   with its death)
 *
 * The prey harrying its hunter (hard and nightmare hunts).
 */
typedef enum {
	LF_HUNT_TORMENT_MINIONS = 0,
	LF_HUNT_TORMENT_HOBBLE,
	LF_HUNT_TORMENT_UNNERVE,
	LF_HUNT_TORMENT_THEFT
} LfHuntTorment;

GType lf_hunt_torment_get_type(void) G_GNUC_CONST;
#define LF_TYPE_HUNT_TORMENT (lf_hunt_torment_get_type())

/**
 * LfHuntArmorSlot:
 * @LF_HUNT_ARMOR_ANY: any piece (the vendor's armour as it was: a random one)
 * @LF_HUNT_ARMOR_CUIRASS: a cuirass
 * @LF_HUNT_ARMOR_GAUNTLETS: gauntlets
 * @LF_HUNT_ARMOR_GREAVES: greaves
 * @LF_HUNT_ARMOR_PAULDRON: a pauldron (left or right)
 * @LF_HUNT_ARMOR_HELM: a helm
 * @LF_HUNT_ARMOR_BOOTS: boots
 * @LF_HUNT_ARMOR_SHIELD: a shield (a buckler, round, kite or tower shield)
 *
 * Gaps (G10): the armour the hunt vendor sells, chosen by slot
 * (lf_hunts_set_vendor_slot()).  Nicks: "any", "cuirass", "gauntlets",
 * "greaves", "pauldron", "helm", "boots", "shield".
 */
typedef enum {
	LF_HUNT_ARMOR_ANY,
	LF_HUNT_ARMOR_CUIRASS,
	LF_HUNT_ARMOR_GAUNTLETS,
	LF_HUNT_ARMOR_GREAVES,
	LF_HUNT_ARMOR_PAULDRON,
	LF_HUNT_ARMOR_HELM,
	LF_HUNT_ARMOR_BOOTS,
	LF_HUNT_ARMOR_SHIELD
} LfHuntArmorSlot;

GType lf_hunt_armor_slot_get_type(void) G_GNUC_CONST;
#define LF_TYPE_HUNT_ARMOR_SLOT (lf_hunt_armor_slot_get_type())

/**
 * LF_HUNT_ARMOR_SLOT_COUNT:
 *
 * The number of #LfHuntArmorSlot values.
 */
#define LF_HUNT_ARMOR_SLOT_COUNT (8)

/**
 * LfHuntOutcome:
 * @LF_HUNT_OUTCOME_NONE: the hunt goes on
 * @LF_HUNT_OUTCOME_SLAIN: the prey was killed (full rewards)
 * @LF_HUNT_OUTCOME_SPARED: a revenant prey was beaten and spared (half
 *   the currency, no gear)
 * @LF_HUNT_OUTCOME_ABANDONED: the player gave up the hunt
 * @LF_HUNT_OUTCOME_FAILED: the player died on a nightmare hunt, or a
 *   revenant prey's feud ended another way
 *
 * How a hunt ended.
 */
typedef enum {
	LF_HUNT_OUTCOME_NONE = 0,
	LF_HUNT_OUTCOME_SLAIN,
	LF_HUNT_OUTCOME_SPARED,
	LF_HUNT_OUTCOME_ABANDONED,
	LF_HUNT_OUTCOME_FAILED
} LfHuntOutcome;

GType lf_hunt_outcome_get_type(void) G_GNUC_CONST;
#define LF_TYPE_HUNT_OUTCOME (lf_hunt_outcome_get_type())

/**
 * LF_HUNT_WORLD_UNITS_PER_METRE:
 * Daggerfall world units in one engine metre (hunt positions are world
 * coordinates, distances are metres).
 */
#define LF_HUNT_WORLD_UNITS_PER_METRE (40.0)

/**
 * LF_HUNT_LAIR_MIN_METRES:
 * The nearest a prey lairs from the board that offered it.
 */
#define LF_HUNT_LAIR_MIN_METRES (500.0)

/**
 * LF_HUNT_LAIR_MAX_METRES:
 * The farthest a prey lairs from the board that offered it.
 */
#define LF_HUNT_LAIR_MAX_METRES (1400.0)

/**
 * LF_HUNT_SIGN_SHRINK:
 * Each sign lies this fraction of the way from the last one (the board
 * at first) to the lair; the area where the prey lairs shrinks by it
 * with every sign.
 */
#define LF_HUNT_SIGN_SHRINK (0.55)

/**
 * LF_HUNT_SIGN_FIND_METRES:
 * How near the player must come to a sign in the wilderness to find it.
 */
#define LF_HUNT_SIGN_FIND_METRES (25.0)

/**
 * LF_HUNT_CLOSE_METRES:
 * Tracking close: within this of the lair the prey may ambush.
 */
#define LF_HUNT_CLOSE_METRES (150.0)

/**
 * LF_HUNT_STAND_METRES:
 * Within this of the lair of a revealed prey, the prey stands.
 */
#define LF_HUNT_STAND_METRES (80.0)

/**
 * LF_HUNT_DEBUFF_SECONDS:
 * Game seconds a torment's curse lasts (two hours).
 */
#define LF_HUNT_DEBUFF_SECONDS (7200)

/**
 * LF_HUNT_HOBBLE_SCALE:
 * The factor on the player's speed while hobbled.
 */
#define LF_HUNT_HOBBLE_SCALE (0.8)

/**
 * LF_HUNT_UNNERVE_TO_HIT:
 * Points off the player's chance to hit while unnerved.
 */
#define LF_HUNT_UNNERVE_TO_HIT (10)

/**
 * LF_HUNT_MINIONS_MAX:
 * Minions one torment sends at most.
 */
#define LF_HUNT_MINIONS_MAX (3)

#define LF_TYPE_PREY (lf_prey_get_type())

/**
 * LfPrey:
 *
 * One prey: what it is (kind, level, rank, powers), its name, the
 * difficulty it is hunted at and, for a revenant, the ledger id.  An
 * opaque reference-counted record; the getters read it.
 */
typedef struct _LfPrey LfPrey;

GType lf_prey_get_type(void) G_GNUC_CONST;

/**
 * lf_prey_new:
 * @seed: the prey's seed (its name, powers and every later roll)
 * @mobile_id: its kind
 * @kind_name: (nullable): the kind's name ("Orc")
 * @humanoid: a person (human given names) rather than a creature
 * @player_level: the hunter's level
 * @difficulty: the hunt's difficulty
 *
 * A prey made by the rules of its difficulty: its level
 * (lf_hunt_prey_level()), rank (lf_hunt_prey_rank()), a champion's
 * powers drawn from @seed (lf_hunt_prey_affix_count() of them) and its
 * name by the special foes' naming rule (lf_foe_make_name()).
 *
 * Returns: (transfer full): the prey
 */
LfPrey *
lf_prey_new(
	guint32           seed,
	gint              mobile_id,
	const gchar      *kind_name,
	gboolean          humanoid,
	gint              player_level,
	LfHuntDifficulty  difficulty
);

/**
 * lf_prey_new_revenant:
 * @revenant_id: the revenant's ledger id
 * @seed: its seed
 * @name: its name
 * @mobile_id: its kind
 * @kind_name: (nullable): the kind's name
 * @humanoid: a person
 * @level: its level now
 * @rank: its rank now
 * @difficulty: the hunt's difficulty
 *
 * A revenant of the feud ledger as prey: its own name, level and rank
 * (it stands through the ledger, as strong as its grade makes it).
 *
 * Returns: (transfer full): the prey
 */
LfPrey *
lf_prey_new_revenant(
	guint             revenant_id,
	guint32           seed,
	const gchar      *name,
	gint              mobile_id,
	const gchar      *kind_name,
	gboolean          humanoid,
	gint              level,
	LfFoeRank         rank,
	LfHuntDifficulty  difficulty
);

/**
 * lf_prey_ref:
 * @self: a prey
 *
 * Returns: (transfer full): @self
 */
LfPrey *
lf_prey_ref(LfPrey *self);

/**
 * lf_prey_unref:
 * @self: (transfer full): a prey
 */
void
lf_prey_unref(LfPrey *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfPrey, lf_prey_unref)

/**
 * lf_prey_get_seed:
 * @self: a prey
 *
 * Returns: its seed
 */
guint32
lf_prey_get_seed(const LfPrey *self);

/**
 * lf_prey_get_name:
 * @self: a prey
 *
 * Returns: (transfer none): its name ("Given the Epithet")
 */
const gchar *
lf_prey_get_name(const LfPrey *self);

/**
 * lf_prey_get_kind_name:
 * @self: a prey
 *
 * Returns: (transfer none): its kind's name ("" unknown)
 */
const gchar *
lf_prey_get_kind_name(const LfPrey *self);

/**
 * lf_prey_get_mobile_id:
 * @self: a prey
 *
 * Returns: its kind
 */
gint
lf_prey_get_mobile_id(const LfPrey *self);

/**
 * lf_prey_is_humanoid:
 * @self: a prey
 *
 * Returns: %TRUE for a person
 */
gboolean
lf_prey_is_humanoid(const LfPrey *self);

/**
 * lf_prey_get_level:
 * @self: a prey
 *
 * Returns: the level it stands at
 */
gint
lf_prey_get_level(const LfPrey *self);

/**
 * lf_prey_get_rank:
 * @self: a prey
 *
 * Returns: its rank
 */
LfFoeRank
lf_prey_get_rank(const LfPrey *self);

/**
 * lf_prey_get_affixes:
 * @self: a prey
 *
 * Returns: a champion's powers (an #LfFoeAffix mask)
 */
guint
lf_prey_get_affixes(const LfPrey *self);

/**
 * lf_prey_get_difficulty:
 * @self: a prey
 *
 * Returns: the difficulty it is hunted at
 */
LfHuntDifficulty
lf_prey_get_difficulty(const LfPrey *self);

/**
 * lf_prey_get_revenant_id:
 * @self: a prey
 *
 * Returns: the revenant's ledger id, 0 for a prey of the board
 */
guint
lf_prey_get_revenant_id(const LfPrey *self);

/**
 * lf_prey_save_state:
 * @self: a prey
 *
 * Returns: (transfer full): the record (a{sv}: "seed", "name",
 *   "kind-name", "mobile-id", "humanoid", "level", "rank", "affixes",
 *   "difficulty", "revenant")
 */
GVariant *
lf_prey_save_state(const LfPrey *self);

/**
 * lf_prey_new_from_state:
 * @state: a record of lf_prey_save_state()
 * @error: return location for a #GError
 *
 * Every field is checked: a missing or bad one is
 * %LF_ERROR_INVALID_DATA.
 *
 * Returns: (transfer full) (nullable): the prey
 */
LfPrey *
lf_prey_new_from_state(
	GVariant  *state,
	GError   **error
);

/* --- the rules --- */

/**
 * lf_hunt_difficulty_get_label:
 * @difficulty: a difficulty
 *
 * Returns: (transfer none): "Normal", "Hard" or "Nightmare"
 */
const gchar *
lf_hunt_difficulty_get_label(LfHuntDifficulty difficulty);

/**
 * lf_hunt_sign_kind_get_label:
 * @kind: a sign
 *
 * Returns: (transfer none): "Tracks", "Blood trail", "Remains" or
 *   "Rumour"
 */
const gchar *
lf_hunt_sign_kind_get_label(LfHuntSignKind kind);

/**
 * lf_hunt_hash:
 * @seed: a seed
 * @a: a first value
 * @b: a second value
 *
 * The hunts' one mixing function (FNV-1a over the three, then a final
 * avalanche): every seeded rule of a hunt draws from it.
 *
 * Returns: the hash
 */
guint32
lf_hunt_hash(
	guint32 seed,
	guint32 a,
	guint32 b
);

/**
 * lf_hunt_prey_level:
 * @player_level: the hunter's level
 * @difficulty: the difficulty
 *
 * Returns: the prey's level: one above the hunter at normal, three at
 *   hard, five at nightmare (1 .. 100)
 */
gint
lf_hunt_prey_level(
	gint             player_level,
	LfHuntDifficulty difficulty
);

/**
 * lf_hunt_prey_rank:
 * @difficulty: the difficulty
 *
 * Returns: an elite at normal, a champion at hard and nightmare
 */
LfFoeRank
lf_hunt_prey_rank(LfHuntDifficulty difficulty);

/**
 * lf_hunt_prey_affix_count:
 * @level: the prey's level
 * @difficulty: the difficulty
 *
 * Returns: a champion's powers: none at normal, lf_foe_affixes_for_level()
 *   at hard, one more (three at most) at nightmare
 */
guint
lf_hunt_prey_affix_count(
	gint             level,
	LfHuntDifficulty difficulty
);

/**
 * lf_hunt_health_scale:
 * @difficulty: the difficulty
 *
 * Returns: the factor on the prey's health after its promotion (1,
 *   1.4, 2)
 */
gdouble
lf_hunt_health_scale(LfHuntDifficulty difficulty);

/**
 * lf_hunt_damage_scale:
 * @difficulty: the difficulty
 *
 * Returns: the factor on the prey's blows after its promotion (1, 1.15,
 *   1.35)
 */
gdouble
lf_hunt_damage_scale(LfHuntDifficulty difficulty);

/**
 * lf_hunt_signs_needed:
 * @difficulty: the difficulty
 *
 * Returns: the signs that reveal the lair: 3, 4 or 5
 */
guint
lf_hunt_signs_needed(LfHuntDifficulty difficulty);

/**
 * lf_hunt_lair_offset:
 * @seed: the prey's seed
 * @out_dx: (out): world units east of the board
 * @out_dz: (out): world units north of the board
 *
 * Where the prey lairs from the board that offered it: a bearing and a
 * distance of %LF_HUNT_LAIR_MIN_METRES .. %LF_HUNT_LAIR_MAX_METRES,
 * both from @seed.
 */
void
lf_hunt_lair_offset(
	guint32  seed,
	gdouble *out_dx,
	gdouble *out_dz
);

/**
 * lf_hunt_sign_position:
 * @seed: the prey's seed
 * @index: the sign (0 the first)
 * @start_x: the board's world X
 * @start_z: the board's world Z
 * @lair_x: the lair's world X
 * @lair_z: the lair's world Z
 * @out_x: (out): the sign's world X
 * @out_z: (out): the sign's world Z
 *
 * Sign @index lies %LF_HUNT_SIGN_SHRINK^(@index + 1) of the board's
 * distance from the lair, on the line from the board, set aside by up
 * to a sixth of that distance (from @seed): each sign leads nearer.
 */
void
lf_hunt_sign_position(
	guint32  seed,
	guint    index,
	gdouble  start_x,
	gdouble  start_z,
	gdouble  lair_x,
	gdouble  lair_z,
	gdouble *out_x,
	gdouble *out_z
);

/**
 * lf_hunt_search_radius:
 * @start_distance: metres from the board to the lair
 * @signs_found: signs found
 * @signs_needed: signs that reveal the lair
 *
 * The area where the prey lairs, as the tracker tells it: the board's
 * distance shrunk by %LF_HUNT_SIGN_SHRINK per sign, a fifth wider; 0
 * once the lair is revealed.
 *
 * Returns: metres
 */
gdouble
lf_hunt_search_radius(
	gdouble start_distance,
	guint   signs_found,
	guint   signs_needed
);

/**
 * lf_hunt_sign_kind:
 * @seed: the prey's seed
 * @index: the sign
 * @signs_needed: signs of the hunt
 *
 * Returns: what a sign in the wilderness is: tracks, a blood trail
 *   nearer the end, the remains of its kill at the last
 */
LfHuntSignKind
lf_hunt_sign_kind(
	guint32 seed,
	guint   index,
	guint   signs_needed
);

/**
 * lf_hunt_make_sign_text:
 * @prey: the prey
 * @kind: what was found
 * @index: the sign (0 the first)
 * @bearing: (nullable): the compass point of the next sign or the lair
 *   from it ("north-east"), %NULL for none
 *
 * Returns: (transfer full): what the player reads (our own words)
 */
gchar *
lf_hunt_make_sign_text(
	const LfPrey   *prey,
	LfHuntSignKind  kind,
	guint           index,
	const gchar    *bearing
);

/**
 * lf_hunt_bearing:
 * @dx: world units east
 * @dz: world units north
 *
 * Returns: (transfer none): the compass point ("north", "north-east",
 *   ...), "here" for no offset
 */
const gchar *
lf_hunt_bearing(
	gdouble dx,
	gdouble dz
);

/**
 * lf_hunt_torment_interval:
 * @difficulty: the difficulty
 * @seed: the prey's seed
 * @index: the torment (0 the first)
 *
 * Game seconds from one torment (or the hunt's start) to the next:
 * three to five hours at hard, one and a half to two and a half at
 * nightmare, 0 (never) at normal.
 *
 * Returns: seconds, 0 for none
 */
guint64
lf_hunt_torment_interval(
	LfHuntDifficulty difficulty,
	guint32          seed,
	guint            index
);

/**
 * lf_hunt_torment_kind:
 * @difficulty: the difficulty
 * @seed: the prey's seed
 * @index: the torment
 *
 * Returns: torment @index of the schedule: minions two times in five
 *   (three in five at nightmare), else a curse or a theft
 */
LfHuntTorment
lf_hunt_torment_kind(
	LfHuntDifficulty difficulty,
	guint32          seed,
	guint            index
);

/**
 * lf_hunt_minion_count:
 * @difficulty: the difficulty
 *
 * Returns: minions a torment sends: 2 at hard, 3 at nightmare (0 at
 *   normal)
 */
guint
lf_hunt_minion_count(LfHuntDifficulty difficulty);

/**
 * lf_hunt_theft_amount:
 * @difficulty: the difficulty
 * @gold: the gold the player carries
 * @level: the prey's level
 *
 * Returns: gold a theft takes: a twentieth (hard) or a tenth
 *   (nightmare) of @gold, at most 40 a level
 */
gint
lf_hunt_theft_amount(
	LfHuntDifficulty difficulty,
	gint             gold,
	gint             level
);

/**
 * lf_hunt_ambush_per_mille:
 * @difficulty: the difficulty
 *
 * Returns: per mille that a prey tracked close strikes first: 250, 500,
 *   800
 */
gint
lf_hunt_ambush_per_mille(LfHuntDifficulty difficulty);

/**
 * lf_hunt_ambush_roll:
 * @difficulty: the difficulty
 * @seed: the prey's seed
 * @attempt: how many times the player came close before
 *
 * Returns: %TRUE when the prey ambushes on this approach
 */
gboolean
lf_hunt_ambush_roll(
	LfHuntDifficulty difficulty,
	guint32          seed,
	guint            attempt
);

/**
 * lf_hunt_ambush_blow:
 * @difficulty: the difficulty
 * @max_health: the player's maximum health
 *
 * Returns: the opening blow of an ambush: a twentieth, a tenth or three
 *   twentieths of @max_health (1 at least)
 */
gint
lf_hunt_ambush_blow(
	LfHuntDifficulty difficulty,
	gint             max_health
);

/**
 * lf_hunt_reward_currency:
 * @difficulty: the difficulty
 * @outcome: how the hunt ended
 * @revenant_grade: a revenant prey's grade, 0 for a board prey
 *
 * Returns: hunt marks earned: 10, 25 or 50 for a kill, five more a
 *   grade of a revenant; half for a spared revenant; none otherwise
 */
gint
lf_hunt_reward_currency(
	LfHuntDifficulty difficulty,
	LfHuntOutcome    outcome,
	gint             revenant_grade
);

/**
 * lf_hunt_reward_gold:
 * @difficulty: the difficulty
 * @level: the prey's level
 *
 * Returns: the bounty for a kill: 40, 80 or 160 gold a level
 */
gint
lf_hunt_reward_gold(
	LfHuntDifficulty difficulty,
	gint             level
);

/**
 * lf_hunt_reward_tier:
 * @difficulty: the difficulty
 *
 * Returns: the tier of the kill's gear piece: rare, epic, legendary
 */
LfItemTier
lf_hunt_reward_tier(LfHuntDifficulty difficulty);

G_END_DECLS

#endif /* LF_PREY_H */
