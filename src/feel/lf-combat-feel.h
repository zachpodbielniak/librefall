/*
 * lf-combat-feel.h - combat feel: respawn, arrows, hands, hits, wallet, supplies
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M11 unit U11.5 (docs/combat/feel.org).  #LfCombatFeel is object data
 * of a session (lf_combat_feel_attach()) and holds the combat-feel
 * options' rules, all off by default so a plain run stays Daggerfall:
 *
 * - death.mode respawn: the death screen's click brings the player back
 *   at the last temple, town or dungeon entrance instead of the title,
 *   with a gold loss, a durability loss on what is worn and a temporary
 *   attribute penalty (%LF_HOOK_PLAYER_RESPAWN);
 * - arrows.recovery: an arrow that lands in a foe stays in its body only
 *   by a chance, one that misses sticks in the world as a pile the
 *   player picks up, by another (%LF_HOOK_ARROW_LANDED); arrows.fletching
 *   makes arrows of wood (a staff or a torch) and feathers;
 * - combat.readied-hands, combat.both-hands, combat.hit-flash,
 *   combat.impact-sprays: the casting hands held up while a spell is
 *   ready, the off-hand weapon drawn when dual wielding, a struck foe's
 *   flash and a spray of blood, dust or sparks;
 * - wallet.enabled: a purse that holds wallet.capacity gold, the rest
 *   sent to the region's bank (or dropped), gold weighing
 *   wallet.gold-per-kilogram;
 * - supply.quick-heal: bandages and healing potions used with one key
 *   and a shared cooldown, on the action bars too; supply.repair-kits:
 *   a flask of oil mends the worn equipment in the field.
 *
 * What it keeps across saves (the respawn point, the penalty's clock,
 * the cooldown) is the save section "combat" (version 1); stuck arrows
 * are loot piles of the space they fell in (section "loot").
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_COMBAT_FEEL_H
#define LF_COMBAT_FEEL_H

#include <glib-object.h>

#include "lf-types.h"
#include "items/lf-item.h"
#include "items/lf-container.h"

G_BEGIN_DECLS

/**
 * LF_COMBAT_FEEL_SAVE_SECTION:
 * The save section of #LfCombatFeel.
 */
#define LF_COMBAT_FEEL_SAVE_SECTION "combat"

/**
 * LF_COMBAT_FEEL_HOOK_OWNER:
 * The owner tag of the hook handlers #LfCombatFeel connects.
 */
#define LF_COMBAT_FEEL_HOOK_OWNER "combat-feel"

/**
 * LF_COMBAT_FEEL_STUCK_ARROWS_NAME:
 * The name of a pile of stuck arrows (what the loot window shows).
 */
#define LF_COMBAT_FEEL_STUCK_ARROWS_NAME "Stuck arrows"

/**
 * LF_COMBAT_FEEL_STUCK_MERGE:
 * Metres within which a stuck arrow joins a pile already there.
 */
#define LF_COMBAT_FEEL_STUCK_MERGE (1.0f)

/**
 * LF_COMBAT_FEEL_FLASH_SECONDS:
 * How long a struck foe flashes.
 */
#define LF_COMBAT_FEEL_FLASH_SECONDS (0.18f)

/**
 * LF_COMBAT_FEEL_STAFF_ARROWS:
 * Arrows fletched from one staff.
 */
#define LF_COMBAT_FEEL_STAFF_ARROWS (12)

/**
 * LF_COMBAT_FEEL_TORCH_ARROWS:
 * Arrows fletched from one torch.
 */
#define LF_COMBAT_FEEL_TORCH_ARROWS (3)

/**
 * LF_COMBAT_FEEL_STAFF_TIMBER:
 * Rough timber one staff gives the materials bag when the professions
 * are on (lf_combat_feel_fletch()).
 */
#define LF_COMBAT_FEEL_STAFF_TIMBER (3)

/**
 * LF_COMBAT_FEEL_TORCH_TIMBER:
 * Rough timber one torch gives the materials bag when the professions
 * are on.
 */
#define LF_COMBAT_FEEL_TORCH_TIMBER (1)

/**
 * LF_COMBAT_FEEL_FEATHER_BONUS:
 * Extra arrows a feather adds to one piece of wood.
 */
#define LF_COMBAT_FEEL_FEATHER_BONUS (3)

/**
 * LfDeathMode:
 * @LF_DEATH_MODE_CLASSIC: Daggerfall's: the death screen, then the title
 *   (or the load window)
 * @LF_DEATH_MODE_RESPAWN: back at the respawn point with a penalty
 * @LF_DEATH_MODE_SPIRIT: WoW style (M21 U21.6, #LfSpirit): release the
 *   spirit, run back as a ghost; never applies with activities.permadeath
 *
 * What a death leads to (option `death.mode`).
 */
typedef enum {
	LF_DEATH_MODE_CLASSIC = 0,
	LF_DEATH_MODE_RESPAWN,
	LF_DEATH_MODE_SPIRIT
} LfDeathMode;

GType lf_death_mode_get_type(void) G_GNUC_CONST;
#define LF_TYPE_DEATH_MODE (lf_death_mode_get_type())

/**
 * LfRespawnKind:
 * @LF_RESPAWN_KIND_NONE: no point yet: the arrival of the space the
 *   player died in
 * @LF_RESPAWN_KIND_TOWN: a town: where the player came into it (the
 *   pixel's arrival for a point saved before the gaps pass G1)
 * @LF_RESPAWN_KIND_TEMPLE: inside a temple, at its enter marker
 * @LF_RESPAWN_KIND_DUNGEON: a dungeon's entrance (where the player came in)
 *
 * The kind of a respawn point.  The nicks are saved.
 */
typedef enum {
	LF_RESPAWN_KIND_NONE = 0,
	LF_RESPAWN_KIND_TOWN,
	LF_RESPAWN_KIND_TEMPLE,
	LF_RESPAWN_KIND_DUNGEON
} LfRespawnKind;

GType lf_respawn_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_RESPAWN_KIND (lf_respawn_kind_get_type())

/**
 * LfImpactKind:
 * @LF_IMPACT_KIND_BLOOD: red blood (blood index 0)
 * @LF_IMPACT_KIND_DUST: bone dust (skeletons; blood index 1)
 * @LF_IMPACT_KIND_SPARKS: sparks (atronachs and constructs; blood index 2)
 * @LF_IMPACT_KIND_FLAME: embers rising (a champion's fire aura)
 * @LF_IMPACT_KIND_WARD: a pale blue shimmer (a champion's raised shield)
 *
 * The spray a hit throws (combat.impact-sprays).
 */
typedef enum {
	LF_IMPACT_KIND_BLOOD = 0,
	LF_IMPACT_KIND_DUST,
	LF_IMPACT_KIND_SPARKS,
	LF_IMPACT_KIND_FLAME,
	LF_IMPACT_KIND_WARD
} LfImpactKind;

GType lf_impact_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_IMPACT_KIND (lf_impact_kind_get_type())

/**
 * LfSupplyKind:
 * @LF_SUPPLY_KIND_NONE: not a supply
 * @LF_SUPPLY_KIND_BANDAGE: a bandage (useless items 2, index 2)
 * @LF_SUPPLY_KIND_HEALING_POTION: a potion that restores health
 * @LF_SUPPLY_KIND_REPAIR_KIT: a flask of oil (useless items 2, index 3)
 *
 * What a carried item is to the healing supply and the repair kits.
 */
typedef enum {
	LF_SUPPLY_KIND_NONE = 0,
	LF_SUPPLY_KIND_BANDAGE,
	LF_SUPPLY_KIND_HEALING_POTION,
	LF_SUPPLY_KIND_REPAIR_KIT
} LfSupplyKind;

GType lf_supply_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SUPPLY_KIND (lf_supply_kind_get_type())

/**
 * LfRespawnPoint:
 * @kind: what the point is
 * @map_x: its world map pixel X
 * @map_y: its world map pixel Y
 * @block_x: a temple's RMB block column
 * @block_y: a temple's RMB block row
 * @record: a temple's building record in its block
 * @feet: (array fixed-size=3): the feet position in its space (a temple
 *   or a dungeon); a town's (the gaps pass G1): where the player came in,
 *   in its map pixel's fixed frame (lf_overworld_get_pixel_frame_origin()),
 *   all zero for a point of an older save (the pixel's arrival)
 * @yaw: the heading there, degrees
 *
 * Where the player comes back after a death (death.mode respawn).
 */
typedef struct {
	LfRespawnKind kind;
	gint          map_x;
	gint          map_y;
	gint          block_x;
	gint          block_y;
	gint          record;
	gfloat        feet[3];
	gfloat        yaw;
} LfRespawnPoint;

#define LF_TYPE_COMBAT_FEEL (lf_combat_feel_get_type())
G_DECLARE_FINAL_TYPE(LfCombatFeel, lf_combat_feel, LF, COMBAT_FEEL, GObject)

/**
 * LfCombatFeel:
 *
 * The combat-feel rules of a session (object data, see
 * lf_combat_feel_attach()).  Signals: #LfCombatFeel::respawned after a
 * respawn, #LfCombatFeel::impact for every spray thrown.
 */

/**
 * lf_combat_feel_attach:
 * @session: a session
 *
 * Creates the session's combat feel once (later calls return it): the
 * hook handlers (space changes for the respawn point, hits for the flash
 * and sprays, the player's death, the magic round for the penalty, the
 * post-update tick for the wallet and the clocks, new game and load) and
 * the save section "combat".
 *
 * Returns: (transfer none): the session's combat feel
 */
LfCombatFeel *
lf_combat_feel_attach(LfSession *session);

/**
 * lf_combat_feel_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): the combat feel attached to it
 */
LfCombatFeel *
lf_combat_feel_get_for_session(LfSession *session);

/**
 * lf_combat_feel_get_session:
 * @self: an #LfCombatFeel
 *
 * Returns: (transfer none) (nullable): its session
 */
LfSession *
lf_combat_feel_get_session(LfCombatFeel *self);

/**
 * lf_combat_feel_reset:
 * @self: an #LfCombatFeel
 *
 * Forgets the respawn point, the penalty and the cooldown (a new game).
 */
void
lf_combat_feel_reset(LfCombatFeel *self);

/* --- respawn ------------------------------------------------------ */

/**
 * lf_combat_feel_get_death_mode:
 * @self: an #LfCombatFeel
 *
 * Returns: `death.mode`
 */
LfDeathMode
lf_combat_feel_get_death_mode(LfCombatFeel *self);

/**
 * lf_combat_feel_get_respawn_point:
 * @self: an #LfCombatFeel
 * @out: (out caller-allocates): the point
 *
 * The point is the last of: a dungeon entered (its entrance), a temple
 * entered (its enter marker), a town arrived in.
 *
 * Returns: %TRUE when there is one (@out is filled with
 *   %LF_RESPAWN_KIND_NONE otherwise)
 */
gboolean
lf_combat_feel_get_respawn_point(
	LfCombatFeel   *self,
	LfRespawnPoint *out
);

/**
 * lf_combat_feel_set_respawn_point:
 * @self: an #LfCombatFeel
 * @point: (nullable): the new point, %NULL to forget it
 *
 * Sets the point (scripts, tests); its kind must not be out of range.
 */
void
lf_combat_feel_set_respawn_point(
	LfCombatFeel         *self,
	const LfRespawnPoint *point
);

/**
 * lf_combat_feel_note_space:
 * @self: an #LfCombatFeel
 *
 * Takes the respawn point from the world's active space (what the
 * space-changed hook does): a dungeon's arrival, a temple's arrival, a
 * town's map pixel; anything else keeps the old point.
 *
 * Returns: %TRUE when the point changed
 */
gboolean
lf_combat_feel_note_space(LfCombatFeel *self);

/**
 * lf_combat_feel_gold_loss:
 * @gold: gold carried
 * @percent: `death.gold-loss`
 *
 * Returns: the gold a respawn takes (rounded down, never more than @gold)
 */
gint
lf_combat_feel_gold_loss(
	gint gold,
	gint percent
);

/**
 * lf_combat_feel_condition_loss:
 * @max_condition: a piece's maximum condition
 * @percent: `death.durability-loss`
 *
 * Returns: the condition a respawn takes from a worn piece (at least 1
 *   when @percent is above 0 and the piece has any condition)
 */
gint
lf_combat_feel_condition_loss(
	gint max_condition,
	gint percent
);

/**
 * lf_combat_feel_wear_worn:
 * @self: an #LfCombatFeel
 * @percent: the percent of its maximum condition every worn piece loses
 *
 * The durability loss of a death (the respawn's, and #LfSpirit's
 * resurrection at a spirit healer): every worn piece loses @percent of
 * its maximum condition (at least 1 when @percent is above 0), worn down
 * and never broken by it.
 *
 * Returns: how many pieces lost condition
 */
gint
lf_combat_feel_wear_worn(
	LfCombatFeel *self,
	gint          percent
);

/**
 * lf_combat_feel_start_debuff:
 * @self: an #LfCombatFeel
 * @seconds: how long it lasts (0 clears it)
 * @attributes: the points every attribute loses meanwhile (0 .. 50)
 *
 * Starts the timed attribute penalty: the respawn's, and #LfSpirit's
 * resurrection sickness.  It follows its clock, survives magic rounds
 * and is saved in the "combat" section; see
 * lf_combat_feel_get_debuff_remaining().
 */
void
lf_combat_feel_start_debuff(
	LfCombatFeel *self,
	gint          seconds,
	gint          attributes
);

/**
 * lf_combat_feel_respawn:
 * @self: an #LfCombatFeel
 * @error: return location for a #GError
 *
 * Brings the dead player back (death.mode respawn): %LF_HOOK_PLAYER_RESPAWN
 * (a transform: "kind", "gold-loss", "durability-loss" (percent),
 * "debuff-seconds", "debuff-attributes", "health" (percent) read back;
 * "cancel" true refuses), then the gold loss, the worn pieces' condition
 * loss, the player alive at "health" percent of the maximum health, at
 * the respawn point (another space is entered as travel would), the
 * penalty started, #LfCombatFeel::respawned and a message line.
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_ALLOWED when the player is
 *   alive, the mode is classic or a hook cancelled; a world error when
 *   the point cannot be entered (the player stays dead)
 */
gboolean
lf_combat_feel_respawn(
	LfCombatFeel  *self,
	GError       **error
);

/**
 * lf_combat_feel_get_debuff_remaining:
 * @self: an #LfCombatFeel
 * @out_attributes: (out) (optional): the attribute penalty while it runs
 *
 * Returns: seconds left on the respawn penalty, 0 for none
 */
gdouble
lf_combat_feel_get_debuff_remaining(
	LfCombatFeel *self,
	gint         *out_attributes
);

/* --- arrows -------------------------------------------------------- */

/**
 * lf_combat_feel_land_arrow:
 * @self: an #LfCombatFeel
 * @target: (nullable): the foe hit, %NULL for a miss into the world
 * @point: (array fixed-size=3): where the arrow landed
 *
 * The landing of one of the player's arrows (#LfMelee calls it):
 * %LF_HOOK_ARROW_LANDED (a transform: "hit", "x", "y", "z",
 * "target-load-id", "recover" read back).  Classically an arrow that
 * hits is recovered (it goes into the body) and one that misses is lost;
 * with arrows.recovery a hit is recovered by arrows.hit-recovery percent
 * and a miss sticks by arrows.miss-recovery percent (seeded draws of the
 * session's random source).  A recovered miss joins or makes a pile of
 * stuck arrows (lf_combat_feel_stick_arrow()).
 *
 * Returns: %TRUE when the arrow is recovered (for a hit: the caller puts
 *   it into the body)
 */
gboolean
lf_combat_feel_land_arrow(
	LfCombatFeel *self,
	LfEntity     *target,
	const gfloat *point
);

/**
 * lf_combat_feel_stick_arrow:
 * @self: an #LfCombatFeel
 * @point: (array fixed-size=3): where it stuck
 *
 * Adds one arrow to the pile of stuck arrows within
 * %LF_COMBAT_FEEL_STUCK_MERGE metres, or makes a new pile (a dropped-loot
 * container named %LF_COMBAT_FEEL_STUCK_ARROWS_NAME, saved with the
 * space's loot).
 *
 * Returns: (transfer none) (nullable): the pile, %NULL without the item
 *   templates or the loot system
 */
LfContainer *
lf_combat_feel_stick_arrow(
	LfCombatFeel *self,
	const gfloat *point
);

/**
 * lf_combat_feel_fletch_yield:
 * @item: a carried item
 *
 * Returns: the arrows one @item makes as wood (a staff
 *   %LF_COMBAT_FEEL_STAFF_ARROWS, a torch %LF_COMBAT_FEEL_TORCH_ARROWS),
 *   0 for anything else
 */
gint
lf_combat_feel_fletch_yield(LfItem *item);

/**
 * lf_combat_feel_is_feather:
 * @item: a carried item
 *
 * Returns: %TRUE for an ingredient whose name holds "feather"
 */
gboolean
lf_combat_feel_is_feather(LfItem *item);

/**
 * lf_combat_feel_fletch:
 * @self: an #LfCombatFeel
 * @error: return location for a #GError
 *
 * Fletching (arrows.fletching): one piece of wood the player carries
 * (not worn, not a quest item; staffs before torches) becomes arrows, a
 * feather adding %LF_COMBAT_FEEL_FEATHER_BONUS (one feather used).  The
 * arrows join the player's stack.  With the professions on
 * (professions.enabled) arrows have one source, the fletching
 * profession: the wood becomes %LF_COMBAT_FEEL_STAFF_TIMBER (staff) or
 * %LF_COMBAT_FEEL_TORCH_TIMBER (torch) rough timber and a feather
 * %LF_COMBAT_FEEL_FEATHER_BONUS feathers in the materials bag, and the
 * arrows are made at a fletcher's bench.
 *
 * Returns: the arrows made (the materials stored with the professions
 *   on), 0 with %LF_ERROR_NOT_ALLOWED (option off, no
 *   wood, no templates)
 */
gint
lf_combat_feel_fletch(
	LfCombatFeel  *self,
	GError       **error
);

/* --- hits ---------------------------------------------------------- */

/**
 * lf_combat_feel_impact_for_blood:
 * @blood_index: a monster's blood index
 *
 * Returns: the spray of that blood
 */
LfImpactKind
lf_combat_feel_impact_for_blood(gint blood_index);

/**
 * lf_combat_feel_hit:
 * @self: an #LfCombatFeel
 * @target: the entity struck
 * @amount: the damage applied
 *
 * What a landed hit shows (the damage hook calls it): with
 * combat.hit-flash an enemy's billboard flashes, with
 * combat.impact-sprays a spray of its blood bursts at its centre
 * (#LfCombatFeel::impact).  Nothing for 0 damage or the player.
 */
void
lf_combat_feel_hit(
	LfCombatFeel *self,
	LfEntity     *target,
	gint          amount
);

/**
 * lf_combat_feel_hit_from:
 * @self: an #LfCombatFeel
 * @target: the entity struck
 * @amount: the damage applied
 * @attacker: (nullable): who struck, %NULL when nobody
 *
 * lf_combat_feel_hit() that also tells #LfCombatFeel::impact the level
 * direction from @attacker to @target (the blood decals fly that way).
 */
void
lf_combat_feel_hit_from(
	LfCombatFeel *self,
	LfEntity     *target,
	gint          amount,
	LfEntity     *attacker
);

/**
 * lf_combat_feel_spray_from:
 * @self: an #LfCombatFeel
 * @kind: the spray
 * @point: (array fixed-size=3): its centre
 * @direction: (array fixed-size=3) (nullable): the level direction it
 *   flies, handed to #LfCombatFeel::impact
 *
 * lf_combat_feel_spray() with a direction for the signal's listeners.
 */
void
lf_combat_feel_spray_from(
	LfCombatFeel *self,
	LfImpactKind  kind,
	const gfloat *point,
	const gfloat *direction
);

/**
 * lf_combat_feel_spray:
 * @self: an #LfCombatFeel
 * @kind: the spray
 * @point: (array fixed-size=3): its centre
 *
 * Bursts a spray (particles of libregnum's particle system).
 */
void
lf_combat_feel_spray(
	LfCombatFeel *self,
	LfImpactKind  kind,
	const gfloat *point
);

/**
 * lf_combat_feel_get_spray_particles:
 * @self: an #LfCombatFeel
 * @kind: a spray
 *
 * Returns: the live particles of @kind
 */
guint
lf_combat_feel_get_spray_particles(
	LfCombatFeel *self,
	LfImpactKind  kind
);

/**
 * lf_combat_feel_update_sprays:
 * @self: an #LfCombatFeel
 * @delta: seconds
 *
 * Ages the sprays (the session's post-update does it).
 */
void
lf_combat_feel_update_sprays(
	LfCombatFeel *self,
	gfloat        delta
);

/**
 * lf_combat_feel_get_foe_arrow_count:
 * @self: an #LfCombatFeel
 *
 * Returns: how many recovered arrows are drawn in living foes right now
 *   (entries of dead foes go at the next draw)
 */
guint
lf_combat_feel_get_foe_arrow_count(LfCombatFeel *self);

/**
 * lf_combat_feel_draw:
 * @self: an #LfCombatFeel
 * @eye: (array fixed-size=3): the camera
 *
 * Draws the sprays (the 3D pass, after the actors).
 */
void
lf_combat_feel_draw(
	LfCombatFeel *self,
	const gfloat *eye
);

/**
 * lf_combat_feel_release_gpu:
 * @self: an #LfCombatFeel
 */
void
lf_combat_feel_release_gpu(LfCombatFeel *self);

/* --- the wallet ---------------------------------------------------- */

/**
 * lf_combat_feel_get_wallet_capacity:
 * @self: an #LfCombatFeel
 *
 * Returns: the gold the purse holds, -1 without the wallet
 */
gint
lf_combat_feel_get_wallet_capacity(LfCombatFeel *self);

/**
 * lf_combat_feel_get_wallet_room:
 * @self: an #LfCombatFeel
 *
 * Returns: the gold the purse still takes (0 when full), -1 without the
 *   wallet
 */
gint
lf_combat_feel_get_wallet_room(LfCombatFeel *self);

/**
 * lf_combat_feel_enforce_wallet:
 * @self: an #LfCombatFeel
 * @out_banked: (out) (optional): how much went to the bank
 *
 * Gold above the capacity leaves the purse: into the account of the
 * region the player is in (wallet.overflow-to-bank) or else onto the
 * ground at the player's feet as a pile; a message line says so.  The
 * post-update tick does it; gold taken from piles never goes above the
 * capacity (the loot system's gold limit).
 *
 * Returns: the gold that left the purse
 */
gint
lf_combat_feel_enforce_wallet(
	LfCombatFeel *self,
	gint         *out_banked
);

/* --- healing supply and repair kits --------------------------------- */

/**
 * lf_combat_feel_supply_kind:
 * @self: an #LfCombatFeel
 * @item: a carried item
 *
 * Returns: what @item is to the supply (also with the options off)
 */
LfSupplyKind
lf_combat_feel_supply_kind(
	LfCombatFeel *self,
	LfItem       *item
);

/**
 * lf_combat_feel_item_is_usable:
 * @self: an #LfCombatFeel
 * @item: a carried item
 *
 * Returns: %TRUE for a bandage with supply.quick-heal or a repair kit
 *   with supply.repair-kits (what lf_combat_feel_use_item() takes)
 */
gboolean
lf_combat_feel_item_is_usable(
	LfCombatFeel *self,
	LfItem       *item
);

/**
 * lf_combat_feel_bandage_heal:
 * @max_health: the player's maximum health
 * @percent: `supply.bandage-heal`
 * @medical: the player's Medical skill
 *
 * Returns: the health one bandage restores: @percent plus a tenth of
 *   @medical percent of @max_health, at least 1
 */
gint
lf_combat_feel_bandage_heal(
	gint max_health,
	gint percent,
	gint medical
);

/**
 * lf_combat_feel_repair_amount:
 * @max_condition: a piece's maximum condition
 * @percent: `supply.repair-amount`
 *
 * Returns: the condition one repair kit restores (at least 1)
 */
gint
lf_combat_feel_repair_amount(
	gint max_condition,
	gint percent
);

/**
 * lf_combat_feel_get_cooldown:
 * @self: an #LfCombatFeel
 * @out_duration: (out) (optional): the full cooldown
 *
 * Returns: seconds left before the next bandage or quick-healing potion
 */
gdouble
lf_combat_feel_get_cooldown(
	LfCombatFeel *self,
	gdouble      *out_duration
);

/**
 * lf_combat_feel_get_item_cooldown:
 * @self: an #LfCombatFeel
 * @item: a carried item
 * @out_duration: (out) (optional): the full cooldown
 *
 * The cooldown an action bar slot of @item shows: the supply's for a
 * bandage or a healing potion with supply.quick-heal, 0 otherwise.
 *
 * Returns: seconds left
 */
gdouble
lf_combat_feel_get_item_cooldown(
	LfCombatFeel *self,
	LfItem       *item,
	gdouble      *out_duration
);

/**
 * lf_combat_feel_use_item:
 * @self: an #LfCombatFeel
 * @item: a carried item
 * @out_handled: (out): whether the supply took the use
 * @error: return location for a #GError
 *
 * The supply's part of using an item (the inventory window and the
 * action bars ask it first): with supply.quick-heal a bandage is applied
 * and a healing potion drunk under the cooldown; with supply.repair-kits
 * a flask of oil mends the most worn equipped piece.  Anything else is
 * not handled (*@out_handled %FALSE) and goes the classic way.
 *
 * Returns: what was done ("bandage", "drink", "repair"), %NULL when not
 *   handled or refused (%LF_ERROR_NOT_ALLOWED with the reason: the
 *   cooldown, full health, nothing to mend)
 */
const gchar *
lf_combat_feel_use_item(
	LfCombatFeel  *self,
	LfItem        *item,
	gboolean      *out_handled,
	GError       **error
);

/**
 * lf_combat_feel_quick_heal:
 * @self: an #LfCombatFeel
 * @error: return location for a #GError
 *
 * The quick-heal action (supply.quick-heal): the first healing potion
 * carried, else a bandage, under the cooldown.  The item is offered to
 * %LF_HOOK_ITEM_USED first, as every use is: a mod that consumes it
 * (Roleplay & Realism's bandage) uses it instead of the supply, and the
 * cooldown still starts.
 *
 * Returns: "drink", "bandage" or "mod" (a mod used it); %NULL with %LF_ERROR_NOT_ALLOWED (off,
 *   cooling down, full health) or %LF_ERROR_NOT_FOUND (nothing to use)
 */
const gchar *
lf_combat_feel_quick_heal(
	LfCombatFeel  *self,
	GError       **error
);

/**
 * lf_combat_feel_repair:
 * @self: an #LfCombatFeel
 * @kit: a repair kit the player carries
 * @target: (nullable): the piece to mend, %NULL for the most worn
 *   equipped one
 * @error: return location for a #GError
 *
 * Uses one repair kit (supply.repair-kits) on @target:
 * lf_combat_feel_repair_amount() of its maximum condition, up to it.
 *
 * Returns: the condition restored, 0 with %LF_ERROR_NOT_ALLOWED (off, not
 *   a kit, nothing worn, already whole)
 */
gint
lf_combat_feel_repair(
	LfCombatFeel  *self,
	LfItem        *kit,
	LfItem        *target,
	GError       **error
);

/**
 * lf_combat_feel_create_supply:
 * @self: an #LfCombatFeel
 * @kind: %LF_SUPPLY_KIND_BANDAGE or %LF_SUPPLY_KIND_REPAIR_KIT
 * @count: the stack
 *
 * Returns: (transfer full) (nullable): a new stack of @kind (a repair kit
 *   is a flask of oil named "Repair kit"), %NULL without the templates
 */
LfItem *
lf_combat_feel_create_supply(
	LfCombatFeel *self,
	LfSupplyKind  kind,
	gint          count
);

/* --- save ---------------------------------------------------------- */

/**
 * lf_combat_feel_save_state:
 * @self: an #LfCombatFeel
 *
 * Returns: (transfer full): `a{sv}`: "respawn" (the point: "kind" nick,
 *   "map-x", "map-y", "block-x", "block-y", "record", "x", "y", "z",
 *   "yaw"), "debuff-seconds", "debuff-attributes", "cooldown",
 *   "cooldown-duration"
 */
GVariant *
lf_combat_feel_save_state(LfCombatFeel *self);

/**
 * lf_combat_feel_restore_state:
 * @self: an #LfCombatFeel
 * @state: a state of lf_combat_feel_save_state()
 * @error: return location for a #GError
 *
 * Everything is checked before anything changes.
 *
 * Returns: %TRUE on success; %LF_ERROR_INVALID_DATA for a broken state
 */
gboolean
lf_combat_feel_restore_state(
	LfCombatFeel  *self,
	GVariant      *state,
	GError       **error
);

G_END_DECLS

#endif /* LF_COMBAT_FEEL_H */
