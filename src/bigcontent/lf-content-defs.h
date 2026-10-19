/*
 * lf-content-defs.h - the catalogue of big content: super dungeons,
 *                     Elite Gates, sea serpents, sigil sets, the
 *                     Firmament and the shared world quests' rules
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.4 (docs/bigcontent/catalogue.org).  Everything big
 * content is made of is data of our own: data/big-content.yaml, built
 * into the library and read by lf_content_catalogue_parse(), which
 * stages and validates the whole document and returns nothing when any
 * part is wrong (so a bad mod file adds nothing).  The same catalogue
 * serves the offline session (#LfBigContent) and the server
 * (#LfServerContent); no Bethesda text or data is in it, only mobile
 * ids, region indices and map pixels as numbers.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_CONTENT_DEFS_H
#define LF_CONTENT_DEFS_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LfContentEffectKind:
 * @LF_CONTENT_EFFECT_ATTACK_DAMAGE: percent more damage the player's
 *   attacks roll (nick "attack-damage")
 * @LF_CONTENT_EFFECT_TO_HIT: points added to the player's chance to hit
 *   (nick "to-hit")
 * @LF_CONTENT_EFFECT_ARMOR: points of armour the player's body parts
 *   have more (nick "armor")
 * @LF_CONTENT_EFFECT_GOLD: percent more gold in the piles and bodies
 *   (nick "gold")
 * @LF_CONTENT_EFFECT_PRICE: percent off what shops ask and on what
 *   they pay (nick "price")
 * @LF_CONTENT_EFFECT_MOVE_SPEED: percent faster the player moves (nick
 *   "move-speed")
 * @LF_CONTENT_EFFECT_SPELL_COST: percent off the player's spell costs
 *   (nick "spell-cost")
 * @LF_CONTENT_EFFECT_SPELL_MAGNITUDE: percent more magnitude of the
 *   player's effects (nick "spell-magnitude")
 *
 * What a sigil set's bonus or a Firmament node does, through the
 * formula hooks of M8 (docs/rules/formula-hooks.org).
 */
typedef enum {
	LF_CONTENT_EFFECT_ATTACK_DAMAGE,
	LF_CONTENT_EFFECT_TO_HIT,
	LF_CONTENT_EFFECT_ARMOR,
	LF_CONTENT_EFFECT_GOLD,
	LF_CONTENT_EFFECT_PRICE,
	LF_CONTENT_EFFECT_MOVE_SPEED,
	LF_CONTENT_EFFECT_SPELL_COST,
	LF_CONTENT_EFFECT_SPELL_MAGNITUDE,
	LF_CONTENT_EFFECT_COUNT
} LfContentEffectKind;

GType lf_content_effect_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_CONTENT_EFFECT_KIND (lf_content_effect_kind_get_type())

/**
 * LF_CONTENT_MAX_WINGS:
 *
 * The most wings a super dungeon has.
 */
#define LF_CONTENT_MAX_WINGS (8)

/**
 * LfContentEffect:
 * @kind: what it changes
 * @amount: by how much (percent or points, see #LfContentEffectKind;
 *   -100 .. 1000)
 *
 * One effect of a bonus or a node.
 */
typedef struct {
	LfContentEffectKind  kind;
	gint                 amount;
} LfContentEffect;

/**
 * LfSigilPiece:
 * @id: its unique id
 * @name: its name
 * @slot: the slot it is attuned in (one piece per slot)
 *
 * One sigil of a set.
 */
typedef struct {
	gchar *id;
	gchar *name;
	gchar *slot;
} LfSigilPiece;

/**
 * LfSigilBonus:
 * @pieces: how many attuned pieces of the set it needs
 * @effects: (element-type LfContentEffect): what it does
 *
 * One bonus of a set.
 */
typedef struct {
	guint      pieces;
	GArray    *effects;
} LfSigilBonus;

/**
 * LfSigilSet:
 * @id: its unique id
 * @name: its name
 * @text: what it is (one sentence)
 * @pieces: (element-type LfSigilPiece): its sigils
 * @bonuses: (element-type LfSigilBonus): its bonuses by pieces needed
 *
 * A sigil set: sigils dropped by the big content, attuned (at most
 * %LF_SIGIL_SLOTS at once) for the set's bonuses.
 */
typedef struct {
	gchar     *id;
	gchar     *name;
	gchar     *text;
	GPtrArray *pieces;
	GPtrArray *bonuses;
} LfSigilSet;

/**
 * LfFirmamentNode:
 * @id: its unique id
 * @name: its name
 * @constellation: the id of its constellation
 * @cost: Firmament points to unlock it (1 .. 20)
 * @requires: (element-type utf8): ids of nodes that must be unlocked first
 * @effects: (element-type LfContentEffect): what it does
 *
 * One star of the Firmament.
 */
typedef struct {
	gchar     *id;
	gchar     *name;
	gchar     *constellation;
	guint      cost;
	GPtrArray *requires;
	GArray    *effects;
} LfFirmamentNode;

/**
 * LfFirmamentConstellation:
 * @id: its unique id
 * @name: its name
 * @text: what its stars are for (one sentence)
 *
 * A group of stars of the Firmament.
 */
typedef struct {
	gchar *id;
	gchar *name;
	gchar *text;
} LfFirmamentConstellation;

/**
 * LfContentReward:
 * @gold_per_level: gold for a full clear for each level of the content
 * @tier: the gear tier of the guaranteed piece (an #LfItemTier nick's
 *   value: "uncommon" .. "legendary")
 * @sigil_set: (nullable): the id of the sigil set the content drops
 *   from, %NULL for none
 * @sigil_chance: chance in per mille a clear drops a sigil (1000: always)
 * @points: Firmament points a clear gives
 * @renown: renown a clear gives online
 *
 * What clearing a piece of content gives.
 */
typedef struct {
	gint     gold_per_level;
	gint     tier;
	gchar   *sigil_set;
	gint     sigil_chance;
	guint    points;
	gint     renown;
} LfContentReward;

/**
 * LfSuperWing:
 * @name: the wing's name
 * @blocks: dungeon blocks of the wing, the keeper's included (2 .. 12)
 * @roster: (element-type gint): mobile ids of its foes
 * @keeper_name: the keeper's name
 * @keeper_mobile: the keeper's mobile id
 * @keeper_health: how many times the base health of the keeper's kind it
 *   has (1 .. 100)
 * @keeper_damage: how many times the base damage (0.5 .. 10)
 * @foes_extra: foes a block holds more than the blocks' markers make
 *   (online plans), 0 .. 8
 *
 * One wing of a super dungeon: a dungeon grown from Daggerfall's own
 * blocks (like an Oblivion plane) with its keeper at the far end.
 */
typedef struct {
	gchar   *name;
	guint    blocks;
	GArray  *roster;
	gchar   *keeper_name;
	gint     keeper_mobile;
	gdouble  keeper_health;
	gdouble  keeper_damage;
	guint    foes_extra;
} LfSuperWing;

/**
 * LfSuperDungeonDef:
 * @id: its unique id
 * @name: its name
 * @text: what it is (one sentence)
 * @map_x: the map pixel of the location it is entered from
 * @map_y: the map pixel's Y
 * @min_level: the lowest level it admits
 * @min_group: the smallest group a server run starts with
 * @max_group: the largest group
 * @lockout_hours: game hours before a character may run it again for the
 *   full reward (0: no lockout)
 * @wings: (element-type LfSuperWing): the wings, in order
 * @reward: the full clear's reward
 * @wing_points: Firmament points each wing's keeper gives
 *
 * A super dungeon: several wings run one after the other, a wing's
 * keeper opening the next; the last keeper's fall is the full clear.
 */
typedef struct {
	gchar           *id;
	gchar           *name;
	gchar           *text;
	gint             map_x;
	gint             map_y;
	gint             min_level;
	guint            min_group;
	guint            max_group;
	guint            lockout_hours;
	GPtrArray       *wings;
	LfContentReward  reward;
	guint            wing_points;
} LfSuperDungeonDef;

/**
 * LfEliteGateDef:
 * @id: its unique id
 * @name: its name
 * @text: what it is (one sentence)
 * @min_level: the lowest level it opens for
 * @closed_gates: ordinary Oblivion gates the character must have closed
 *   before the first one opens
 * @blocks: dungeon blocks of its plane (2 .. 12)
 * @health: extra multiplier of the Daedra's health, on top of the gate
 *   scaling (1 .. 10)
 * @damage: extra multiplier of their damage (1 .. 5)
 * @warden_mobile: the warden's mobile id
 * @min_group: the smallest server group
 * @max_group: the largest
 * @interval_hours: game hours of one scheduling window
 * @chance: per mille of windows that open one
 * @lifetime_hours: game hours before it collapses
 * @map_x: the map pixel X of the location its plane belongs to (the
 *   realm's gate; offline it opens near the player)
 * @map_y: its Y
 * @reward: the reward for closing it
 *
 * A grade of Elite Gate: a harder Oblivion gate that needs a group
 * online, scales its Daedra up and gives a sigil.
 */
typedef struct {
	gchar           *id;
	gchar           *name;
	gchar           *text;
	gint             min_level;
	guint            closed_gates;
	guint            blocks;
	gdouble          health;
	gdouble          damage;
	gint             warden_mobile;
	guint            min_group;
	guint            max_group;
	guint            interval_hours;
	gint             chance;
	guint            lifetime_hours;
	gint             map_x;
	gint             map_y;
	LfContentReward  reward;
} LfEliteGateDef;

/**
 * LfSerpentDef:
 * @id: its unique id
 * @name: its name
 * @text: what it is (one sentence)
 * @health: its health for a party of one
 * @strike_hull: hull points a strike takes from a ship
 * @strike_seconds: seconds between its strikes
 * @reach: metres within which it strikes and is struck
 * @min_group: the smallest group online
 * @interval_hours: game hours of one scheduling window
 * @chance: per mille of windows that bring one
 * @lifetime_minutes: game minutes it stays before it dives for good
 * @reward: the reward for slaying it
 *
 * A sea serpent: it rises from deep water, strikes the ships near it
 * and is struck with harpoons; everyone in reach who hurt it shares the
 * reward.
 */
typedef struct {
	gchar           *id;
	gchar           *name;
	gchar           *text;
	guint            health;
	guint            strike_hull;
	gdouble          strike_seconds;
	gdouble          reach;
	guint            min_group;
	guint            interval_hours;
	gint             chance;
	guint            lifetime_minutes;
	LfContentReward  reward;
} LfSerpentDef;

/**
 * LfSharedQuestRules:
 * @goal_factor: a shared world quest's community goal is its template's
 *   count times this
 * @min_share: the least a player contributes to be paid
 * @claim_cap: the most one claim may carry
 * @claim_seconds: the least real seconds between two claims of a player
 * @gold_factor: percent of a quest's gold reward paid to each
 *   contributor
 * @renown: renown each contributor gets
 * @points_every: every this many shared quests a player finished earns
 *   a Firmament point
 *
 * How the shared world quests of a region are counted and paid.
 */
typedef struct {
	guint  goal_factor;
	guint  min_share;
	guint  claim_cap;
	gdouble claim_seconds;
	gint   gold_factor;
	gint   renown;
	guint  points_every;
} LfSharedQuestRules;

/**
 * LfContentCatalogue:
 *
 * The parsed catalogue.  Reference counted; never changes after it is
 * parsed.
 */
typedef struct _LfContentCatalogue LfContentCatalogue;

GType lf_content_catalogue_get_type(void) G_GNUC_CONST;
#define LF_TYPE_CONTENT_CATALOGUE (lf_content_catalogue_get_type())

/**
 * lf_content_catalogue_ref:
 * @self: a catalogue
 *
 * Returns: (transfer full): @self
 */
LfContentCatalogue *
lf_content_catalogue_ref(LfContentCatalogue *self);

/**
 * lf_content_catalogue_unref:
 * @self: (transfer full): a catalogue
 */
void
lf_content_catalogue_unref(LfContentCatalogue *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfContentCatalogue, lf_content_catalogue_unref)

/**
 * lf_content_catalogue_parse:
 * @text: a catalogue document (YAML, "version: 1";
 *   docs/bigcontent/catalogue.org)
 * @length: its length, -1 for NUL-terminated
 * @error: return location for a #GError
 *
 * Parses and validates the whole document before returning anything:
 * a wrong version, a missing or repeated id, a number out of its range,
 * an unknown effect kind or mobile id list, a node that requires an
 * unknown node or itself (or a cycle), a bonus that needs more pieces
 * than its set has, a sigil set a reward names that does not exist: all
 * are %LF_ERROR_INVALID_DATA naming the entry.  Two sigil sets may not
 * share a piece id.
 *
 * Returns: (transfer full) (nullable): the catalogue, %NULL on error
 */
LfContentCatalogue *
lf_content_catalogue_parse(
	const gchar  *text,
	gssize        length,
	GError      **error
);

/**
 * lf_content_catalogue_parse_overlay:
 * @base: the catalogue to build on (the built-in one, or one already
 *   overlaid)
 * @text: an overlay document, the same layout as data/big-content.yaml
 *   ("version: 1"), usually a mod's big-content.yaml
 * @length: its length, -1 for NUL-terminated
 * @error: return location for a #GError
 *
 * A new catalogue: @base's documents read again, then @text over them.
 * An entry of the overlay replaces the one of the same id where it
 * stood (a super dungeon, an Elite Gate grade, a serpent, a sigil set
 * with its pieces and bonuses, a constellation with all its stars, a
 * single star); a new id is added after the others; the overlay's
 * "shared-quests" keys replace the ones it names.  Nothing can be
 * removed.  The result is validated as a whole like
 * lf_content_catalogue_parse() (a star that requires one the overlay
 * took away is an error); @base is never changed.
 *
 * Returns: (transfer full) (nullable): the overlaid catalogue, %NULL
 *   with %LF_ERROR_INVALID_DATA (prefixed "overlay N: ") on error
 */
LfContentCatalogue *
lf_content_catalogue_parse_overlay(
	LfContentCatalogue  *base,
	const gchar         *text,
	gssize               length,
	GError             **error
);

/**
 * lf_content_catalogue_parse_overlay_files:
 * @base: the catalogue to build on
 * @paths: (array zero-terminated=1): overlay files, applied in order
 *   (the lowest mod first)
 * @error: return location for a #GError
 *
 * lf_content_catalogue_parse_overlay() for each file in turn.  A file
 * that cannot be read is %LF_ERROR_NOT_FOUND, one that does not parse
 * %LF_ERROR_INVALID_DATA; either names the file and nothing is
 * returned.  An empty list returns @base referenced.
 *
 * Returns: (transfer full) (nullable): the overlaid catalogue
 */
LfContentCatalogue *
lf_content_catalogue_parse_overlay_files(
	LfContentCatalogue   *base,
	const gchar * const  *paths,
	GError              **error
);

/**
 * lf_content_catalogue_get_document_count:
 * @self: a catalogue
 *
 * Returns: the documents it was read from: 1 for the built-in one, one
 *   more for each overlay
 */
guint
lf_content_catalogue_get_document_count(LfContentCatalogue *self);

/**
 * lf_content_catalogue_get_builtin:
 *
 * Returns: (transfer none): the catalogue built into the library
 *   (data/big-content.yaml), parsed once
 */
LfContentCatalogue *
lf_content_catalogue_get_builtin(void);

/**
 * lf_content_catalogue_builtin_text:
 *
 * Returns: (transfer none): data/big-content.yaml as built into the
 *   library
 */
const gchar *
lf_content_catalogue_builtin_text(void);

/**
 * lf_content_catalogue_get_super_dungeon_count:
 * @self: a catalogue
 *
 * Returns: the super dungeons
 */
guint
lf_content_catalogue_get_super_dungeon_count(LfContentCatalogue *self);

/**
 * lf_content_catalogue_get_super_dungeon:
 * @self: a catalogue
 * @index: 0 .. count - 1
 *
 * Returns: (transfer none) (nullable) (skip): the definition
 */
const LfSuperDungeonDef *
lf_content_catalogue_get_super_dungeon(
	LfContentCatalogue *self,
	guint               index
);

/**
 * lf_content_catalogue_find_super_dungeon:
 * @self: a catalogue
 * @id: a super dungeon's id
 *
 * Returns: (transfer none) (nullable) (skip): the definition
 */
const LfSuperDungeonDef *
lf_content_catalogue_find_super_dungeon(
	LfContentCatalogue *self,
	const gchar        *id
);

/**
 * lf_content_catalogue_get_elite_gate_count:
 * @self: a catalogue
 *
 * Returns: the Elite Gate grades
 */
guint
lf_content_catalogue_get_elite_gate_count(LfContentCatalogue *self);

/**
 * lf_content_catalogue_get_elite_gate:
 * @self: a catalogue
 * @index: 0 .. count - 1
 *
 * Returns: (transfer none) (nullable) (skip): the grade
 */
const LfEliteGateDef *
lf_content_catalogue_get_elite_gate(
	LfContentCatalogue *self,
	guint               index
);

/**
 * lf_content_catalogue_find_elite_gate:
 * @self: a catalogue
 * @id: a grade's id
 *
 * Returns: (transfer none) (nullable) (skip): the grade
 */
const LfEliteGateDef *
lf_content_catalogue_find_elite_gate(
	LfContentCatalogue *self,
	const gchar        *id
);

/**
 * lf_content_catalogue_get_serpent_count:
 * @self: a catalogue
 *
 * Returns: the sea serpents
 */
guint
lf_content_catalogue_get_serpent_count(LfContentCatalogue *self);

/**
 * lf_content_catalogue_get_serpent:
 * @self: a catalogue
 * @index: 0 .. count - 1
 *
 * Returns: (transfer none) (nullable) (skip): the serpent
 */
const LfSerpentDef *
lf_content_catalogue_get_serpent(
	LfContentCatalogue *self,
	guint               index
);

/**
 * lf_content_catalogue_find_serpent:
 * @self: a catalogue
 * @id: a serpent's id
 *
 * Returns: (transfer none) (nullable) (skip): the serpent
 */
const LfSerpentDef *
lf_content_catalogue_find_serpent(
	LfContentCatalogue *self,
	const gchar        *id
);

/**
 * lf_content_catalogue_get_sigil_set_count:
 * @self: a catalogue
 *
 * Returns: the sigil sets
 */
guint
lf_content_catalogue_get_sigil_set_count(LfContentCatalogue *self);

/**
 * lf_content_catalogue_get_sigil_set:
 * @self: a catalogue
 * @index: 0 .. count - 1
 *
 * Returns: (transfer none) (nullable) (skip): the set
 */
const LfSigilSet *
lf_content_catalogue_get_sigil_set(
	LfContentCatalogue *self,
	guint               index
);

/**
 * lf_content_catalogue_find_sigil_set:
 * @self: a catalogue
 * @id: a set's id
 *
 * Returns: (transfer none) (nullable) (skip): the set
 */
const LfSigilSet *
lf_content_catalogue_find_sigil_set(
	LfContentCatalogue *self,
	const gchar        *id
);

/**
 * lf_content_catalogue_find_sigil_piece:
 * @self: a catalogue
 * @piece_id: a sigil's id
 * @out_set: (out) (optional) (transfer none) (skip): its set
 *
 * Returns: (transfer none) (nullable) (skip): the sigil
 */
const LfSigilPiece *
lf_content_catalogue_find_sigil_piece(
	LfContentCatalogue  *self,
	const gchar         *piece_id,
	const LfSigilSet   **out_set
);

/**
 * lf_content_catalogue_get_constellation_count:
 * @self: a catalogue
 *
 * Returns: the constellations of the Firmament
 */
guint
lf_content_catalogue_get_constellation_count(LfContentCatalogue *self);

/**
 * lf_content_catalogue_get_constellation:
 * @self: a catalogue
 * @index: 0 .. count - 1
 *
 * Returns: (transfer none) (nullable) (skip): the constellation
 */
const LfFirmamentConstellation *
lf_content_catalogue_get_constellation(
	LfContentCatalogue *self,
	guint               index
);

/**
 * lf_content_catalogue_get_node_count:
 * @self: a catalogue
 *
 * Returns: the stars of the Firmament
 */
guint
lf_content_catalogue_get_node_count(LfContentCatalogue *self);

/**
 * lf_content_catalogue_get_node:
 * @self: a catalogue
 * @index: 0 .. count - 1
 *
 * Returns: (transfer none) (nullable) (skip): the star
 */
const LfFirmamentNode *
lf_content_catalogue_get_node(
	LfContentCatalogue *self,
	guint               index
);

/**
 * lf_content_catalogue_find_node:
 * @self: a catalogue
 * @id: a star's id
 *
 * Returns: (transfer none) (nullable) (skip): the star
 */
const LfFirmamentNode *
lf_content_catalogue_find_node(
	LfContentCatalogue *self,
	const gchar        *id
);

/**
 * lf_content_catalogue_get_shared_rules:
 * @self: a catalogue
 *
 * Returns: (transfer none) (skip): the shared world quests' rules
 */
const LfSharedQuestRules *
lf_content_catalogue_get_shared_rules(LfContentCatalogue *self);

/**
 * lf_content_effect_describe:
 * @effect: an effect
 *
 * Returns: (transfer full): one line of text, e.g. "+5% attack damage"
 */
gchar *
lf_content_effect_describe(const LfContentEffect *effect);

G_END_DECLS

#endif /* LF_CONTENT_DEFS_H */
