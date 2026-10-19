/*
 * lf-professions.h - professions: gathering, crafting, stations, the bag
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.1 (docs/professions/professions.org).  #LfProfessions is
 * the character's professions on libregnum's #LrgProfessionState,
 * redesigned for single player: every profession may be learned, ranks
 * are trained for gold, a specialisation is chosen at a rank.  It keeps
 * the materials bag (#LfMaterialsBag, which also takes U11.1's salvage),
 * places gather nodes in the world (ore veins in dungeons, herbs, wood
 * and stone outside by climate) with respawn timers, skins beasts'
 * corpses, finds crafting stations (smiths', alchemists' and the other
 * buildings' interiors, or stations scripts and world data place), runs
 * crafts with a timing act and masterworks, and gives everything it
 * makes or gathers an M11 tier.  Save section "professions" (version 1).
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_PROFESSIONS_H
#define LF_PROFESSIONS_H

#include <glib-object.h>
#include "lf-types.h"
#include "items/lf-item-tier.h"
#include "professions/lf-materials-bag.h"
#include "professions/lf-professions-table.h"
#include "professions/lf-timing-act.h"
#include "world/lf-overworld.h"

G_BEGIN_DECLS

/**
 * LF_PROFESSIONS_SAVE_SECTION:
 *
 * The save section of the character's professions (version 1).
 */
#define LF_PROFESSIONS_SAVE_SECTION "professions"

/**
 * LF_PROFESSIONS_REACH:
 *
 * How far (engine units) the player reaches a gather node or a placed
 * station.
 */
#define LF_PROFESSIONS_REACH (3.0f)

/**
 * LF_PROFESSIONS_NODES_PER_SPACE:
 *
 * The most gather nodes placed in one dungeon or around one exterior
 * arrival.
 */
#define LF_PROFESSIONS_NODES_PER_SPACE (12)

/**
 * LF_PROFESSIONS_NODES_PER_PIXEL:
 *
 * The gaps unit G1 (U13.1): the most gather nodes of one map pixel
 * outside (lf_professions_exterior_spots()).
 */
#define LF_PROFESSIONS_NODES_PER_PIXEL (24)

/**
 * LF_PROFESSIONS_BODY_MOBILE_KEY:
 *
 * The gaps unit G1: the object data key of a container that stands for a
 * slain beast held elsewhere (a realm's body: the mobile id plus one, as
 * a GINT_TO_POINTER()); opening it skins that beast.
 */
#define LF_PROFESSIONS_BODY_MOBILE_KEY "lf-professions-body-mobile"

#define LF_TYPE_PROFESSIONS (lf_professions_get_type())
G_DECLARE_FINAL_TYPE(LfProfessions, lf_professions, LF, PROFESSIONS, GObject)

/**
 * LfProfessions::changed:
 * @professions: the professions
 *
 * A profession, rank, skill, specialisation, recipe or node changed
 * (the windows refresh).
 */

/**
 * LfProfessions::crafted:
 * @professions: the professions
 * @recipe: the recipe id
 * @tier: the product's #LfItemTier
 * @masterwork: whether it was a masterwork
 *
 * A craft finished (after %LF_HOOK_PROFESSION_CRAFTED).
 */

/**
 * lf_professions_new:
 * @table: (nullable): the table (%NULL: lf_professions_table_get_default())
 *
 * Professions without a session (tools and tests): enabled, no hooks,
 * no world; the time is lf_professions_set_time()'s.
 *
 * Returns: (transfer full) (nullable): the professions, %NULL without a
 *   table
 */
LfProfessions *
lf_professions_new(LfProfessionsTable *table);

/**
 * lf_professions_attach:
 * @session: an #LfSession
 *
 * The session's professions (object data, made once): registers the
 * save section %LF_PROFESSIONS_SAVE_SECTION, hands the bag to the
 * session's #LfGear (salvage and reforging use it), places gather nodes
 * when a dungeon or the exterior is entered (with professions.enabled
 * and professions.gather-nodes), gathers a node the player activates,
 * skins a beast's corpse when it is opened, advances crafts, applies
 * the bag's weight (professions.bag-weight) to the encumbrance formula,
 * levels alchemy and enchanting at the potion and item makers, and
 * forgets everything at a new game.
 *
 * Returns: (transfer none) (nullable): the professions
 */
LfProfessions *
lf_professions_attach(LfSession *session);

/**
 * lf_professions_get_for_session:
 * @session: an #LfSession
 *
 * Returns: (transfer none) (nullable): the session's professions
 */
LfProfessions *
lf_professions_get_for_session(LfSession *session);

/**
 * lf_professions_get_table:
 * @self: an #LfProfessions
 *
 * Returns: (transfer none): the table
 */
LfProfessionsTable *
lf_professions_get_table(LfProfessions *self);

/**
 * lf_professions_get_bag:
 * @self: an #LfProfessions
 *
 * Returns: (transfer none): the materials bag
 */
LfMaterialsBag *
lf_professions_get_bag(LfProfessions *self);

/**
 * lf_professions_is_enabled:
 * @self: an #LfProfessions
 *
 * Returns: %TRUE when professions are on (attached: professions.enabled)
 */
gboolean
lf_professions_is_enabled(LfProfessions *self);

/**
 * lf_professions_set_enabled:
 * @self: an #LfProfessions
 * @enabled: on or off
 *
 * For professions without a session; attached ones follow the option.
 */
void
lf_professions_set_enabled(
	LfProfessions *self,
	gboolean       enabled
);

/**
 * lf_professions_set_item_templates:
 * @self: an #LfProfessions
 * @templates: (nullable): the item templates crafted items are made from
 *
 * For professions without a session (attached ones use the session's).
 */
void
lf_professions_set_item_templates(
	LfProfessions       *self,
	LfItemTemplateTable *templates
);

/**
 * lf_professions_set_time:
 * @self: an #LfProfessions
 * @seconds: world seconds (lf_world_time_to_seconds())
 *
 * The clock of professions without a session (respawn timers).
 */
void
lf_professions_set_time(
	LfProfessions *self,
	guint64        seconds
);

/**
 * lf_professions_get_time:
 * @self: an #LfProfessions
 *
 * Returns: world seconds now (the session's world clock when attached)
 */
guint64
lf_professions_get_time(LfProfessions *self);

/* --- professions, ranks, specialisations, recipes --- */

/**
 * lf_professions_learn:
 * @self: an #LfProfessions
 * @profession: a profession id
 * @error: return location for a #GError
 *
 * Learns @profession at skill 1 and the first rank, with its starter
 * recipes.  %LF_ERROR_NOT_FOUND for an unknown id,
 * %LF_ERROR_NOT_ALLOWED when known or below the first rank's level.
 *
 * Returns: %TRUE when learned
 */
gboolean
lf_professions_learn(
	LfProfessions  *self,
	const gchar    *profession,
	GError        **error
);

/**
 * lf_professions_unlearn:
 * @self: an #LfProfessions
 * @profession: a profession id
 *
 * Forgets @profession, its skill, recipes and specialisation.
 *
 * Returns: %TRUE when it was known
 */
gboolean
lf_professions_unlearn(
	LfProfessions *self,
	const gchar   *profession
);

/**
 * lf_professions_knows:
 * @self: an #LfProfessions
 * @profession: a profession id
 *
 * Returns: %TRUE when learned
 */
gboolean
lf_professions_knows(
	LfProfessions *self,
	const gchar   *profession
);

/**
 * lf_professions_get_known:
 * @self: an #LfProfessions
 *
 * Returns: (transfer full): the professions learned, sorted
 */
gchar **
lf_professions_get_known(LfProfessions *self);

/**
 * lf_professions_get_skill:
 * @self: an #LfProfessions
 * @profession: a profession id
 *
 * Returns: the skill, 0 when not learned
 */
guint
lf_professions_get_skill(
	LfProfessions *self,
	const gchar   *profession
);

/**
 * lf_professions_get_max_skill:
 * @self: an #LfProfessions
 * @profession: a profession id
 *
 * Returns: the trained rank's cap, 0 when not learned
 */
guint
lf_professions_get_max_skill(
	LfProfessions *self,
	const gchar   *profession
);

/**
 * lf_professions_set_skill:
 * @self: an #LfProfessions
 * @profession: a learned profession id
 * @skill: the new skill (clamped to the cap)
 *
 * Sets a learned profession's skill (scripts, tests, the console); new
 * starter recipes come with it.
 *
 * Returns: %TRUE for a learned profession
 */
gboolean
lf_professions_set_skill(
	LfProfessions *self,
	const gchar   *profession,
	guint          skill
);

/**
 * lf_professions_get_rank:
 * @self: an #LfProfessions
 * @profession: a profession id
 *
 * Returns: the trained rank's index, -1 when not learned
 */
gint
lf_professions_get_rank(
	LfProfessions *self,
	const gchar   *profession
);

/**
 * lf_professions_get_rank_name:
 * @self: an #LfProfessions
 * @profession: a profession id
 *
 * Returns: (transfer none) (nullable): the trained rank's name
 */
const gchar *
lf_professions_get_rank_name(
	LfProfessions *self,
	const gchar   *profession
);

/**
 * lf_professions_get_train_cost:
 * @self: an #LfProfessions
 * @profession: a learned profession id
 * @level: the character's level
 * @error: return location for a #GError
 *
 * Returns: the gold the next rank costs, -1 (with %LF_ERROR_NOT_ALLOWED
 *   saying why) when it cannot be trained now
 */
gint
lf_professions_get_train_cost(
	LfProfessions  *self,
	const gchar    *profession,
	guint           level,
	GError        **error
);

/**
 * lf_professions_train:
 * @self: an #LfProfessions
 * @profession: a learned profession id
 * @payer: (nullable): who pays (and whose level counts); %NULL trains
 *   free at any level
 * @error: return location for a #GError
 *
 * Trains the next rank: its cap, its starter recipes.
 *
 * Returns: %TRUE when trained
 */
gboolean
lf_professions_train(
	LfProfessions  *self,
	const gchar    *profession,
	LfEntity       *payer,
	GError        **error
);

/**
 * lf_professions_specialise:
 * @self: an #LfProfessions
 * @profession: a learned profession id
 * @specialisation: one of its specialisation ids
 * @error: return location for a #GError
 *
 * Chooses @profession's specialisation once its rank is reached (one
 * per profession; unlearning forgets it).
 *
 * Returns: %TRUE when chosen
 */
gboolean
lf_professions_specialise(
	LfProfessions  *self,
	const gchar    *profession,
	const gchar    *specialisation,
	GError        **error
);

/**
 * lf_professions_get_specialisation:
 * @self: an #LfProfessions
 * @profession: a profession id
 *
 * Returns: (transfer none) (nullable): the chosen specialisation's id
 */
const gchar *
lf_professions_get_specialisation(
	LfProfessions *self,
	const gchar   *profession
);

/**
 * lf_professions_learn_recipe:
 * @self: an #LfProfessions
 * @recipe: a recipe id
 * @payer: (nullable): who pays the trainer's gold; %NULL learns free
 * @error: return location for a #GError
 *
 * Learns a recipe: the profession and skill are needed, and the
 * specialisation for a specialist's recipe.
 *
 * Returns: %TRUE when learned
 */
gboolean
lf_professions_learn_recipe(
	LfProfessions  *self,
	const gchar    *recipe,
	LfEntity       *payer,
	GError        **error
);

/**
 * lf_professions_knows_recipe:
 * @self: an #LfProfessions
 * @recipe: a recipe id
 *
 * Returns: %TRUE when known
 */
gboolean
lf_professions_knows_recipe(
	LfProfessions *self,
	const gchar   *recipe
);

/**
 * lf_professions_get_recipes:
 * @self: an #LfProfessions
 * @profession: (nullable): a profession id, %NULL for all
 *
 * Returns: (transfer full): the known recipes, by required skill
 */
gchar **
lf_professions_get_recipes(
	LfProfessions *self,
	const gchar   *profession
);

/* --- gathering --- */

/**
 * lf_professions_gather:
 * @self: an #LfProfessions
 * @node: a gather node id
 * @random: the stream to draw from
 * @error: return location for a #GError
 *
 * Gathers once from a node of kind @node: needs its profession at its
 * skill; every yield rolls its chance and count, a skill past the
 * node's adds units, and each unit stack rolls a tier (common, with
 * uncommon and rare chances growing with the skill).  The yields go to
 * the bag (through %LF_HOOK_PROFESSION_GATHERED) and the skill may
 * rise.
 *
 * Returns: the units gathered, -1 on error
 */
gint
lf_professions_gather(
	LfProfessions  *self,
	const gchar    *node,
	LfRandom       *random,
	GError        **error
);

/**
 * lf_professions_get_last_gather:
 * @self: an #LfProfessions
 *
 * Returns: (transfer none) (nullable): what the last gather yielded,
 *   "material tier count" per line
 */
const gchar *
lf_professions_get_last_gather(LfProfessions *self);

/**
 * lf_professions_add_node:
 * @self: an #LfProfessions
 * @node: a gather node id
 * @position: (array fixed-size=3): an engine position (the flat's base)
 *
 * Places a node in the active space (scripts, world data, tests).
 *
 * Returns: its index, -1 for an unknown node
 */
gint
lf_professions_add_node(
	LfProfessions *self,
	const gchar   *node,
	const gfloat  *position
);

/**
 * lf_professions_clear_nodes:
 * @self: an #LfProfessions
 *
 * Removes the placed nodes (their respawn timers stay).
 */
void
lf_professions_clear_nodes(LfProfessions *self);

/**
 * lf_professions_get_node_count:
 * @self: an #LfProfessions
 *
 * Returns: the nodes placed in the active space
 */
guint
lf_professions_get_node_count(LfProfessions *self);

/**
 * lf_professions_get_node:
 * @self: an #LfProfessions
 * @index: a node index
 * @out_node: (out) (optional) (transfer none): its node id
 * @position: (out caller-allocates) (array fixed-size=3) (optional): its
 *   position
 * @out_ready: (out) (optional): whether it can be gathered now
 * @out_respawn: (out) (optional): world seconds until it grows back
 *
 * Returns: %TRUE when @index exists
 */
gboolean
lf_professions_get_node(
	LfProfessions  *self,
	guint           index,
	const gchar   **out_node,
	gfloat         *position,
	gboolean       *out_ready,
	guint64        *out_respawn
);

/**
 * lf_professions_gather_node:
 * @self: an #LfProfessions
 * @index: a placed node
 * @random: the stream
 * @error: return location for a #GError
 *
 * lf_professions_gather() on a placed node that is ready; it then waits
 * its respawn time (world hours) before it can be gathered again.
 * %LF_ERROR_NOT_ALLOWED while it grows back.
 *
 * Returns: the units gathered, -1 on error
 */
gint
lf_professions_gather_node(
	LfProfessions  *self,
	guint           index,
	LfRandom       *random,
	GError        **error
);

/**
 * lf_professions_find_node:
 * @self: an #LfProfessions
 * @eye: (array fixed-size=3): the eye
 * @direction: (array fixed-size=3): the look direction
 *
 * The nearest ready node whose flat the ray passes within reach of.
 *
 * Returns: its index, -1 for none
 */
gint
lf_professions_find_node(
	LfProfessions *self,
	const gfloat  *eye,
	const gfloat  *direction
);

/**
 * lf_professions_skin:
 * @self: an #LfProfessions
 * @mobile: the slain foe's mobile id
 * @random: the stream
 * @error: return location for a #GError
 *
 * Skins a beast's corpse: lf_professions_gather() on the corpse node of
 * @mobile.  %LF_ERROR_NOT_FOUND when nothing skins it.
 *
 * Returns: the units gathered, -1 on error
 */
gint
lf_professions_skin(
	LfProfessions  *self,
	gint            mobile,
	LfRandom       *random,
	GError        **error
);

/**
 * lf_professions_translate:
 * @self: an #LfProfessions
 * @offset: (array fixed-size=3): the floating origin's shift
 *
 * Moves the placed nodes and stations with the exterior's origin.
 */
void
lf_professions_translate(
	LfProfessions *self,
	const gfloat  *offset
);

/* --- stations --- */

/**
 * lf_professions_set_building:
 * @self: an #LfProfessions
 * @building_type: the #LfBuildingType of the interior the player is in,
 *   -1 outside
 *
 * For professions without a session: the interior that holds stations
 * (attached ones read the world).
 */
void
lf_professions_set_building(
	LfProfessions *self,
	gint           building_type
);

/**
 * lf_professions_add_station:
 * @self: an #LfProfessions
 * @station: a station id
 * @position: (array fixed-size=3): an engine position
 *
 * Places a station in the active space (scripts, world data); the
 * player within %LF_PROFESSIONS_REACH can use it.
 *
 * Returns: %TRUE for a known station
 */
gboolean
lf_professions_add_station(
	LfProfessions *self,
	const gchar   *station,
	const gfloat  *position
);

/**
 * lf_professions_station_available:
 * @self: an #LfProfessions
 * @station: (nullable): a station id (%NULL: no station needed)
 *
 * Whether the player can use @station now: the interior's building type
 * holds it, a placed one is within reach, or professions.stations-
 * anywhere is on.
 *
 * Returns: %TRUE when available
 */
gboolean
lf_professions_station_available(
	LfProfessions *self,
	const gchar   *station
);

/* --- crafting --- */

/**
 * lf_professions_can_craft:
 * @self: an #LfProfessions
 * @recipe: a recipe id
 * @error: return location for a #GError
 *
 * The recipe is known, its skill reached, its station available and the
 * bag holds its reagents.  %LF_ERROR_NOT_ALLOWED says what is missing.
 *
 * Returns: %TRUE when it can be crafted now
 */
gboolean
lf_professions_can_craft(
	LfProfessions  *self,
	const gchar    *recipe,
	GError        **error
);

/**
 * lf_professions_get_masterwork_chance:
 * @self: an #LfProfessions
 * @recipe: a recipe id
 * @grade: the timing act's grade
 *
 * The masterwork odds per mille: the table's base plus per skill point
 * past the recipe's, plus the specialisation's bonus for its recipes,
 * capped; a perfect strike multiplies them, a miss makes none.
 *
 * Returns: per mille, 0 .. 1000
 */
gint
lf_professions_get_masterwork_chance(
	LfProfessions *self,
	const gchar   *recipe,
	LfTimingGrade  grade
);

/**
 * lf_professions_craft:
 * @self: an #LfProfessions
 * @recipe: a recipe id
 * @grade: the timing act's grade (%LF_TIMING_GRADE_NONE counts as good)
 * @player: (nullable): who receives an item product
 * @random: the stream
 * @out_item: (out) (optional) (transfer none) (nullable): the item made
 *   (the stack it joined), %NULL for a bag product
 * @error: return location for a #GError
 *
 * Crafts once: takes the reagents from the bag (the best tiers first),
 * rolls a masterwork, and makes the product at the reagents' average
 * tier (one less after a miss, one more for a masterwork, at most
 * legendary): materials go to the bag; items (weapons, armour,
 * clothing, arrows), potions and cut gems to @player's inventory, gear
 * tiered by #LfGear.  A specialist may double the product.  The skill
 * may rise.  Emits %LF_HOOK_PROFESSION_CRAFTED and
 * #LfProfessions::crafted.
 *
 * Returns: the product's #LfItemTier, %LF_ITEM_TIER_NONE on error
 */
LfItemTier
lf_professions_craft(
	LfProfessions  *self,
	const gchar    *recipe,
	LfTimingGrade   grade,
	LfEntity       *player,
	LfRandom       *random,
	LfItem        **out_item,
	GError        **error
);

/**
 * lf_professions_get_last_masterwork:
 * @self: an #LfProfessions
 *
 * Returns: whether the last craft was a masterwork
 */
gboolean
lf_professions_get_last_masterwork(LfProfessions *self);

/**
 * lf_professions_enchant_masterwork:
 * @self: an #LfProfessions
 * @item: the item the item maker just enchanted
 * @random: (nullable): the stream, %NULL for the session's
 *
 * Gaps (G10, professions.enchant-masterwork): the enchanter's craft
 * counts.  A masterwork roll at the character's enchanting skill (the
 * table's masterwork base and per-skill chance, past skill 10, capped like
 * a craft's) raises the item's tier one step (an unrolled item counts as
 * common); a legendary or artifact item is left.  Posts "Masterwork
 * enchanting" and fires %LF_HOOK_PROFESSION_CRAFTED (recipe "enchant").
 *
 * Returns: %TRUE when the roll raised the tier
 */
gboolean
lf_professions_enchant_masterwork(
	LfProfessions *self,
	LfItem        *item,
	LfRandom      *random
);

/**
 * lf_professions_begin_craft:
 * @self: an #LfProfessions
 * @recipe: a recipe id
 * @error: return location for a #GError
 *
 * Starts the station's timing act for @recipe (after
 * lf_professions_can_craft()); lf_professions_strike() or the act
 * running out finishes the craft.  With professions.timing-acts off the
 * craft finishes at once as good.  One craft at a time.
 *
 * Returns: %TRUE when started (or finished at once)
 */
gboolean
lf_professions_begin_craft(
	LfProfessions  *self,
	const gchar    *recipe,
	GError        **error
);

/**
 * lf_professions_get_craft_act:
 * @self: an #LfProfessions
 *
 * Returns: (transfer none) (nullable): the running craft's timing act
 */
LfTimingAct *
lf_professions_get_craft_act(LfProfessions *self);

/**
 * lf_professions_get_crafting:
 * @self: an #LfProfessions
 *
 * Returns: (transfer none) (nullable): the recipe of the running craft
 */
const gchar *
lf_professions_get_crafting(LfProfessions *self);

/**
 * lf_professions_strike:
 * @self: an #LfProfessions
 *
 * Strikes the running craft's timing act and finishes the craft.
 *
 * Returns: the grade, %LF_TIMING_GRADE_NONE without a running craft
 */
LfTimingGrade
lf_professions_strike(LfProfessions *self);

/**
 * lf_professions_cancel_craft:
 * @self: an #LfProfessions
 *
 * Abandons the running craft (nothing is taken).
 */
void
lf_professions_cancel_craft(LfProfessions *self);

/**
 * lf_professions_get_last_result:
 * @self: an #LfProfessions
 *
 * Returns: (transfer none) (nullable): the last finished craft as a
 *   sentence ("Iron Ingot (uncommon), masterwork!") or its error
 */
const gchar *
lf_professions_get_last_result(LfProfessions *self);

/**
 * lf_professions_update:
 * @self: an #LfProfessions
 * @delta: seconds
 *
 * Advances the running craft's timing act (a run-out finishes it as a
 * miss).  Attached professions do this every frame.
 */
void
lf_professions_update(
	LfProfessions *self,
	gdouble        delta
);

/* --- the bag --- */

/**
 * lf_professions_get_bag_weight:
 * @self: an #LfProfessions
 *
 * Returns: the bag's weight in kilograms, after professions.bag-weight
 *   (0 by default: the bag weighs nothing)
 */
gdouble
lf_professions_get_bag_weight(LfProfessions *self);

/**
 * lf_professions_eat:
 * @self: an #LfProfessions
 * @material: a food material in the bag
 * @player: who eats it
 * @error: return location for a #GError
 *
 * Eats one unit: restores its health and fatigue (a better tier more).
 *
 * Returns: %TRUE when eaten
 */
gboolean
lf_professions_eat(
	LfProfessions  *self,
	const gchar    *material,
	LfEntity       *player,
	GError        **error
);

/* --- skill-ups from the classic makers --- */

/**
 * lf_professions_note_practice:
 * @self: an #LfProfessions
 * @profession: a profession id
 * @difficulty: the skill the work counts as (its band's orange)
 * @random: the stream
 *
 * A skill-up roll for work done elsewhere (the potion maker brews for
 * alchemy, the item maker for enchanting).
 *
 * Returns: the points gained, 0 or 1
 */
guint
lf_professions_note_practice(
	LfProfessions *self,
	const gchar   *profession,
	guint          difficulty,
	LfRandom      *random
);

/* --- state --- */

/**
 * lf_professions_save_state:
 * @self: an #LfProfessions
 *
 * Returns: (transfer floating): the section's a{sv}: "state" (libregnum's
 *   `(ua(suu)as)` profession state), "specialisations" (a{ss}), "bag"
 *   (a(ssi)), "nodes" (a{st}: respawn times by node key), "bait" (s)
 */
GVariant *
lf_professions_save_state(LfProfessions *self);

/**
 * lf_professions_restore_state:
 * @self: an #LfProfessions
 * @state: a state from lf_professions_save_state()
 * @error: return location for a #GError
 *
 * Checks everything first (unknown professions or recipes, bad types):
 * bad data changes nothing.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_professions_restore_state(
	LfProfessions  *self,
	GVariant       *state,
	GError        **error
);

/**
 * lf_professions_reset:
 * @self: an #LfProfessions
 *
 * Forgets every profession, recipe, specialisation, the bag and the
 * node timers.
 */
void
lf_professions_reset(LfProfessions *self);

/**
 * lf_professions_get_bait:
 * @self: an #LfProfessions
 *
 * Returns: (transfer none) (nullable): the fishing bait chosen
 */
const gchar *
lf_professions_get_bait(LfProfessions *self);

/**
 * lf_professions_set_bait:
 * @self: an #LfProfessions
 * @bait: (nullable): a bait material, %NULL for none
 * @error: return location for a #GError
 *
 * Chooses the bait fishing uses (one unit per cast while the bag holds
 * it).
 *
 * Returns: %TRUE for a bait material or %NULL
 */
gboolean
lf_professions_set_bait(
	LfProfessions  *self,
	const gchar    *bait,
	GError        **error
);

/* --- M18 (U18.2): online professions --- */

/**
 * LfProfessionsGatherFunc:
 * @professions: the professions
 * @node: the gather node kind being gathered
 * @user_data: the data given to lf_professions_set_gather_handler()
 *
 * Takes a gather elsewhere (the online feature sends it to the realm,
 * whose server rolls the yield into the realm's materials).
 *
 * Returns: %TRUE when taken: nothing is rolled here
 */
typedef gboolean (*LfProfessionsGatherFunc) (LfProfessions *professions,
                                             const gchar   *node,
                                             gpointer       user_data);

/**
 * lf_professions_set_gather_handler:
 * @self: an #LfProfessions
 * @func: (nullable) (scope notified) (closure user_data) (destroy notify):
 *   the handler, %NULL to gather here again
 * @user_data: data for @func
 * @notify: (nullable): frees @user_data
 *
 * Every gather (a node, a corpse, lf_professions_gather()) asks @func
 * first; a taken gather yields 0 units here and sets the node's respawn
 * timer as usual.
 */
void
lf_professions_set_gather_handler(
	LfProfessions            *self,
	LfProfessionsGatherFunc   func,
	gpointer                  user_data,
	GDestroyNotify            notify
);

/**
 * lf_professions_get_gathering_position:
 * @self: an #LfProfessions
 * @out_position: (out caller-allocates) (array fixed-size=3): where the
 *   placed node stands
 *
 * For the gather handler (M18): the position of the placed node being
 * gathered while lf_professions_gather_node() runs.
 *
 * Returns: %FALSE outside a placed node's gather (a corpse,
 *   lf_professions_gather())
 */
gboolean
lf_professions_get_gathering_position(
	LfProfessions *self,
	gfloat        *out_position
);

/**
 * lf_professions_get_last_delegated:
 * @self: an #LfProfessions
 *
 * Returns: whether the last gather was taken by the gather handler
 */
gboolean
lf_professions_get_last_delegated(LfProfessions *self);

/**
 * lf_professions_set_stations_anywhere:
 * @self: an #LfProfessions
 * @anywhere: whether every station counts as at hand
 *
 * For professions without a session (the realm server, which has no
 * world): professions.stations-anywhere without a configuration.
 */
void
lf_professions_set_stations_anywhere(
	LfProfessions *self,
	gboolean       anywhere
);

/**
 * lf_professions_roll_craft:
 * @self: an #LfProfessions
 * @recipe: a recipe id
 * @grade: the timing act's grade (%LF_TIMING_GRADE_NONE counts as good)
 * @random: (nullable): the stream
 * @out_count: (out) (optional): the units made (a specialist may double)
 * @out_masterwork: (out) (optional): whether it was a masterwork
 * @error: return location for a #GError
 *
 * Decides a craft without making the item: the checks, rolls, reagents
 * taken from the bag, tier and skill-up of lf_professions_craft(); a
 * material product goes into the bag.  An item product is made later
 * where the item data is, with lf_professions_make_product() (the realm
 * server decides, the player's game makes it).  No hook is emitted.
 *
 * Returns: the product's #LfItemTier, %LF_ITEM_TIER_NONE on error
 */
LfItemTier
lf_professions_roll_craft(
	LfProfessions  *self,
	const gchar    *recipe,
	LfTimingGrade   grade,
	LfRandom       *random,
	gint           *out_count,
	gboolean       *out_masterwork,
	GError        **error
);

/**
 * lf_professions_make_product:
 * @self: an #LfProfessions (its item templates or session's)
 * @recipe: a recipe whose product is an item, potion or gem
 * @tier: the tier decided (poor .. legendary)
 * @count: the units, 1 .. 1000
 * @seed: the seed of the affix rolls
 * @error: return location for a #GError
 *
 * Makes a decided craft's item: the same seed gives the same item.
 *
 * Returns: (transfer full) (nullable): the item, not yet in any pack
 */
LfItem *
lf_professions_make_product(
	LfProfessions  *self,
	const gchar    *recipe,
	LfItemTier      tier,
	gint            count,
	guint64         seed,
	GError        **error
);

/**
 * lf_professions_exterior_spots:
 * @overworld: the overworld
 * @map_x: a map pixel X
 * @map_y: a map pixel Y
 *
 * The gaps unit G1 (U13.1): where gather nodes grow in a map pixel
 * outside: up to %LF_PROFESSIONS_NODES_PER_PIXEL points on the ground
 * of the pixel, off the water and off its town's blocks, drawn from a
 * stream of the pixel alone, so every game and the realm (which checks
 * gathers against them) find the same spots.  The pixel must be loaded.
 *
 * Returns: (transfer full) (element-type gfloat): x, y, z triples in the
 *   pixel's fixed frame (lf_overworld_get_pixel_frame_origin()); empty
 *   when the pixel is not loaded
 */
GArray *
lf_professions_exterior_spots(
	LfOverworld *overworld,
	gint         map_x,
	gint         map_y
);

/**
 * lf_professions_get_skinning_container:
 * @self: an #LfProfessions
 *
 * The gaps unit G1: while a body is skinned (the gather handler runs),
 * the container opened.
 *
 * Returns: (transfer none) (nullable): the container, %NULL otherwise
 */
LfContainer *
lf_professions_get_skinning_container(LfProfessions *self);

G_END_DECLS

#endif /* LF_PROFESSIONS_H */
