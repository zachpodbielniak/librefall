/*
 * lf-gear.h - gear tiers: rolling, the codex, drought protection, services
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M11 unit U11.1 (docs/items/tiers.org).  #LfGear rolls gear tiers on
 * the loot a session generates (with loot.tiers on), keeps the
 * character's loot codex, drought counter, salvaged materials and
 * magicka essence (save section "gear"), runs the item services (hone,
 * scry, lift a curse, salvage, reforge, disenchant, sockets, the junk
 * filter) and folds the worn gear's attribute and skill affixes and gear
 * set bonuses into the player's live values.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_GEAR_H
#define LF_GEAR_H

#include <glib-object.h>
#include "lf-types.h"
#include "lf-enums.h"
#include "items/lf-item-tier.h"
#include "gear/lf-gear-table.h"
#include "professions/lf-materials-bag.h"

G_BEGIN_DECLS

/**
 * LF_GEAR_SAVE_SECTION:
 *
 * The save section of the character's gear state (version 1).
 */
#define LF_GEAR_SAVE_SECTION "gear"

#define LF_TYPE_GEAR (lf_gear_get_type())
G_DECLARE_FINAL_TYPE(LfGear, lf_gear, LF, GEAR, GObject)

/**
 * lf_gear_new:
 * @table: (nullable): the gear table (%NULL: lf_gear_table_get_default())
 *
 * A gear state without a session (tools and tests): enabled, no hooks.
 *
 * Returns: (transfer full): the gear state
 */
LfGear *
lf_gear_new(LfGearTable *table);

/**
 * lf_gear_attach:
 * @session: an #LfSession
 *
 * The session's gear state (object data, made once): rolls tiers on
 * %LF_HOOK_LOOT_GENERATED while loot.tiers is on, registers the save
 * section %LF_GEAR_SAVE_SECTION, records picked-up tiers in the codex,
 * folds worn affixes into the player's live values at every magic round
 * and inventory change, and forgets everything at a new game.
 *
 * Returns: (transfer none): the gear state
 */
LfGear *
lf_gear_attach(LfSession *session);

/**
 * lf_gear_get_for_session:
 * @session: an #LfSession
 *
 * Returns: (transfer none) (nullable): the session's gear state
 */
LfGear *
lf_gear_get_for_session(LfSession *session);

/**
 * lf_gear_get_table:
 * @self: an #LfGear
 *
 * Returns: (transfer none): the table it rolls from
 */
LfGearTable *
lf_gear_get_table(LfGear *self);

/**
 * lf_gear_is_enabled:
 * @self: an #LfGear
 *
 * Returns: %TRUE when tiers roll (attached: the option loot.tiers)
 */
gboolean
lf_gear_is_enabled(LfGear *self);

/**
 * lf_gear_set_enabled:
 * @self: an #LfGear
 * @enabled: roll tiers
 *
 * For a gear state without a session; an attached one follows
 * loot.tiers.
 */
void
lf_gear_set_enabled(
	LfGear   *self,
	gboolean  enabled
);

/* --- rolling --- */

/**
 * lf_gear_roll_tier:
 * @self: an #LfGear
 * @source_level: the source's level (the foe's, or the dungeon's grade)
 * @source: where the roll comes from
 * @theme: (nullable): a creature theme id (its multiplier)
 * @luck: the player's live Luck (50 is neutral)
 * @random: the stream to draw from
 *
 * Draws a tier (docs/items/tiers.org, "The roll") and updates the
 * drought counter: a roll below uncommon counts, an uncommon or better
 * resets it.
 *
 * Returns: a tier from %LF_ITEM_TIER_POOR to %LF_ITEM_TIER_LEGENDARY
 */
LfItemTier
lf_gear_roll_tier(
	LfGear       *self,
	gint          source_level,
	LfGearSource  source,
	const gchar  *theme,
	gint          luck,
	LfRandom     *random
);

/**
 * lf_gear_get_tier_threshold:
 * @self: an #LfGear
 * @tier: %LF_ITEM_TIER_UNCOMMON .. %LF_ITEM_TIER_LEGENDARY
 * @source_level: the source level
 * @source: the source
 * @theme: (nullable): a theme id
 * @luck: the player's Luck
 *
 * Returns: the nested threshold per mille the next roll uses for @tier
 *   (with the current drought bonus)
 */
gint
lf_gear_get_tier_threshold(
	LfGear       *self,
	LfItemTier    tier,
	gint          source_level,
	LfGearSource  source,
	const gchar  *theme,
	gint          luck
);

/**
 * lf_gear_is_eligible:
 * @self: an #LfGear
 * @item: an item
 *
 * Returns: %TRUE for a weapon (not an arrow), armour, jewellery or
 *   clothing that never rolled, is not a quest item, an artifact or
 *   enchanted
 */
gboolean
lf_gear_is_eligible(
	LfGear *self,
	LfItem *item
);

/**
 * lf_gear_apply_tier:
 * @self: an #LfGear
 * @item: an eligible item
 * @tier: the tier
 * @item_level: the item level, 1 .. 100
 * @random: the stream to draw from
 *
 * Makes @item a piece of @tier: the item level, the tier's worth (and a
 * poor piece's wear), affixes drawn from the pool of its group, its name,
 * sockets, a gear set for an epic piece, maybe a curse; a legendary tier
 * takes a record of its group (an epic when there is none).  Rare and
 * better pieces are unidentified until scried.  Records the tier in the
 * codex and emits #LfGear::item-rolled.
 *
 * Returns: %TRUE when @item was eligible
 */
gboolean
lf_gear_apply_tier(
	LfGear     *self,
	LfItem     *item,
	LfItemTier  tier,
	gint        item_level,
	LfRandom   *random
);

/**
 * lf_gear_roll_item:
 * @self: an #LfGear
 * @item: an item
 * @source_level: the source level
 * @source: the source
 * @theme: (nullable): a theme id
 * @luck: the player's Luck
 * @random: the stream
 *
 * lf_gear_roll_tier(), the item level (the source level plus the tier's
 * offset, through %LF_HOOK_FORMULA_LOOT_LEVEL), %LF_HOOK_LOOT_TIER, then
 * lf_gear_apply_tier().  An enchanted item becomes rare without affixes.
 *
 * Returns: %TRUE when @item took a tier
 */
gboolean
lf_gear_roll_item(
	LfGear       *self,
	LfItem       *item,
	gint          source_level,
	LfGearSource  source,
	const gchar  *theme,
	gint          luck,
	LfRandom     *random
);

/**
 * lf_gear_roll_collection:
 * @self: an #LfGear
 * @items: the items of a pile or a body
 * @source_level: the source level
 * @source: the source
 * @theme: (nullable): a theme id (a theme without tiers rolls nothing)
 * @luck: the player's Luck
 * @random: the stream
 *
 * Returns: the number of items that took a tier
 */
guint
lf_gear_roll_collection(
	LfGear           *self,
	LfItemCollection *items,
	gint              source_level,
	LfGearSource      source,
	const gchar      *theme,
	gint              luck,
	LfRandom         *random
);

/**
 * lf_gear_add_theme_drops:
 * @self: an #LfGear
 * @templates: the item templates
 * @items: where the drops go
 * @theme: a theme id
 * @item_level: the level a signature legendary is made at
 * @random: the stream
 *
 * The creature theme's own drop table: every drop at its chance, then
 * the theme's signature legendary at its chance.
 *
 * Returns: the number of items added
 */
guint
lf_gear_add_theme_drops(
	LfGear              *self,
	LfItemTemplateTable *templates,
	LfItemCollection    *items,
	const gchar         *theme,
	gint                 item_level,
	LfRandom            *random
);

/**
 * lf_gear_create_legendary:
 * @self: an #LfGear
 * @templates: the item templates
 * @id: a legendary record's id
 * @item_level: its item level
 * @error: return location for a #GError
 *
 * A legendary's signature drop: its record's base made legendary.
 *
 * Returns: (transfer full) (nullable): the item; %LF_ERROR_NOT_FOUND for
 *   an unknown record
 */
LfItem *
lf_gear_create_legendary(
	LfGear               *self,
	LfItemTemplateTable  *templates,
	const gchar          *id,
	gint                  item_level,
	GError              **error
);

/* --- drought protection --- */

/**
 * lf_gear_get_drought:
 * @self: an #LfGear
 *
 * Returns: rolls in a row below uncommon
 */
guint
lf_gear_get_drought(LfGear *self);

/**
 * lf_gear_set_drought:
 * @self: an #LfGear
 * @count: the counter
 */
void
lf_gear_set_drought(
	LfGear *self,
	guint   count
);

/**
 * lf_gear_get_drought_bonus:
 * @self: an #LfGear
 *
 * Returns: the per mille the counter adds to the uncommon threshold
 */
gint
lf_gear_get_drought_bonus(LfGear *self);

/* --- the loot codex --- */

/**
 * lf_gear_codex_record:
 * @self: an #LfGear
 * @item: an item the player has seen
 *
 * Counts its tier and remembers a legendary; emits
 * #LfGear::codex-changed.  Untiered items are not recorded.
 */
void
lf_gear_codex_record(
	LfGear *self,
	LfItem *item
);

/**
 * lf_gear_codex_get_seen:
 * @self: an #LfGear
 * @tier: a tier
 *
 * Returns: how many pieces of @tier the player has found
 */
guint
lf_gear_codex_get_seen(
	LfGear     *self,
	LfItemTier  tier
);

/**
 * lf_gear_codex_has_legendary:
 * @self: an #LfGear
 * @id: a legendary id
 *
 * Returns: %TRUE when the player found it
 */
gboolean
lf_gear_codex_has_legendary(
	LfGear      *self,
	const gchar *id
);

/**
 * lf_gear_codex_get_legendaries:
 * @self: an #LfGear
 *
 * Returns: (transfer full): the legendaries found, in the order found
 */
gchar **
lf_gear_codex_get_legendaries(LfGear *self);

/* --- materials and essence (the materials bag of M13 takes them over) --- */

/**
 * lf_gear_get_material:
 * @self: an #LfGear
 * @name: a material name ("scrap-metal", "gem-dust", "cloth-scraps")
 *
 * Returns: the count held
 */
gint
lf_gear_get_material(
	LfGear      *self,
	const gchar *name
);

/**
 * lf_gear_add_material:
 * @self: an #LfGear
 * @name: a material name
 * @delta: the change (the count never goes below 0)
 */
void
lf_gear_add_material(
	LfGear      *self,
	const gchar *name,
	gint         delta
);

/**
 * lf_gear_get_material_names:
 * @self: an #LfGear
 *
 * Returns: (transfer full): the materials held, sorted
 */
gchar **
lf_gear_get_material_names(LfGear *self);

/**
 * lf_gear_set_materials_bag:
 * @self: an #LfGear
 * @bag: (nullable): the materials bag (M13)
 *
 * Hands the materials over to @bag (lf_professions_attach() does it):
 * what was salvaged so far moves into it, salvage adds to it at the
 * salvaged piece's tier, reforging takes from it, the material getters
 * read it, and the gear section saves no materials of its own any more
 * (old saves' materials load into the bag).
 */
void
lf_gear_set_materials_bag(
	LfGear         *self,
	LfMaterialsBag *bag
);

/**
 * lf_gear_get_materials_bag:
 * @self: an #LfGear
 *
 * Returns: (transfer none) (nullable): the materials bag, %NULL before
 *   one is handed over
 */
LfMaterialsBag *
lf_gear_get_materials_bag(LfGear *self);

/**
 * lf_gear_get_essence:
 * @self: an #LfGear
 *
 * Returns: the magicka essence held
 */
gint
lf_gear_get_essence(LfGear *self);

/**
 * lf_gear_add_essence:
 * @self: an #LfGear
 * @delta: the change (never below 0)
 */
void
lf_gear_add_essence(
	LfGear *self,
	gint    delta
);

/* --- services --- */

/**
 * lf_gear_get_hone_cost:
 * @self: an #LfGear
 * @item: a weapon
 *
 * Returns: the gold the next hone costs, -1 when @item cannot be honed
 *   (not a tiered weapon, or at its tier's limit)
 */
gint
lf_gear_get_hone_cost(
	LfGear *self,
	LfItem *item
);

/**
 * lf_gear_hone:
 * @self: an #LfGear
 * @player: the payer (an entity carrying @item)
 * @item: a weapon
 * @error: return location for a #GError
 *
 * Pays and adds a hone (a point of damage at every hit).
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_ALLOWED with the reason
 */
gboolean
lf_gear_hone(
	LfGear    *self,
	LfEntity  *player,
	LfItem    *item,
	GError   **error
);

/**
 * lf_gear_get_scry_cost:
 * @self: an #LfGear
 * @item: an item
 *
 * Returns: the gold scrying costs, -1 when @item is already known
 */
gint
lf_gear_get_scry_cost(
	LfGear *self,
	LfItem *item
);

/**
 * lf_gear_scry:
 * @self: an #LfGear
 * @player: the payer
 * @item: an unidentified item
 * @error: return location for a #GError
 *
 * Pays and identifies @item (name, affixes, powers, a curse).
 *
 * Returns: %TRUE on success
 */
gboolean
lf_gear_scry(
	LfGear    *self,
	LfEntity  *player,
	LfItem    *item,
	GError   **error
);

/**
 * lf_gear_get_lift_curse_cost:
 * @self: an #LfGear
 * @item: an item
 *
 * Returns: the gold a temple asks, -1 when @item is not cursed
 */
gint
lf_gear_get_lift_curse_cost(
	LfGear *self,
	LfItem *item
);

/**
 * lf_gear_lift_curse:
 * @self: an #LfGear
 * @player: the payer
 * @item: a cursed item
 * @error: return location for a #GError
 *
 * Pays, removes the curse's affixes and renames the piece.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_gear_lift_curse(
	LfGear    *self,
	LfEntity  *player,
	LfItem    *item,
	GError   **error
);

/**
 * lf_gear_salvage:
 * @self: an #LfGear
 * @player: the owner
 * @item: a tiered, unlocked item the player carries and does not wear
 * @error: return location for a #GError
 *
 * Breaks @item into its group's material (the tier's count).
 *
 * Returns: the material count gained, -1 on error
 */
gint
lf_gear_salvage(
	LfGear    *self,
	LfEntity  *player,
	LfItem    *item,
	GError   **error
);

/**
 * lf_gear_reforge:
 * @self: an #LfGear
 * @player: the payer
 * @item: an uncommon, rare or epic item
 * @random: the stream
 * @error: return location for a #GError
 *
 * Pays gold and scrap and rolls the item's affixes again (the tier,
 * item level, sockets, gems, set and hones stay; a curse goes too).
 *
 * Returns: %TRUE on success
 */
gboolean
lf_gear_reforge(
	LfGear    *self,
	LfEntity  *player,
	LfItem    *item,
	LfRandom  *random,
	GError   **error
);

/**
 * lf_gear_disenchant:
 * @self: an #LfGear
 * @player: the owner
 * @item: a tiered, unlocked item the player carries and does not wear
 * @error: return location for a #GError
 *
 * Destroys @item for magicka essence: the tier's essence times
 * (10 + item level) / 10.
 *
 * Returns: the essence gained, -1 on error
 */
gint
lf_gear_disenchant(
	LfGear    *self,
	LfEntity  *player,
	LfItem    *item,
	GError   **error
);

/**
 * lf_gear_socket_gem:
 * @self: an #LfGear
 * @player: the payer and owner of @gem
 * @item: an item with an empty socket @socket
 * @socket: the socket
 * @gem: a gem the player carries (one is taken from its stack)
 * @error: return location for a #GError
 *
 * Pays and sets the gem: its bonus (the weapon one for weapons) becomes
 * an affix of source "gem:<id>".
 *
 * Returns: %TRUE on success
 */
gboolean
lf_gear_socket_gem(
	LfGear    *self,
	LfEntity  *player,
	LfItem    *item,
	guint      socket,
	LfItem    *gem,
	GError   **error
);

/**
 * lf_gear_collect_junk:
 * @self: an #LfGear
 * @player: the owner
 *
 * The junk filter: what "sell all junk" sells (lf_item_is_junk(), not
 * worn, not locked).
 *
 * Returns: (transfer full) (element-type LfItem): the items
 */
GPtrArray *
lf_gear_collect_junk(
	LfGear   *self,
	LfEntity *player
);

/**
 * lf_gear_can_part_with:
 * @item: an item
 * @error: return location for a #GError
 *
 * The item lock: selling, dropping, salvaging and disenchanting ask it.
 *
 * Returns: %TRUE unless @item is locked (%LF_ERROR_NOT_ALLOWED)
 */
gboolean
lf_gear_can_part_with(
	LfItem  *item,
	GError **error
);

/**
 * lf_gear_service_available:
 * @self: an #LfGear
 * @service: "lock", "junk", "socket", "reforge", "salvage", "disenchant"
 *   (anywhere), "hone" (in a weapon smith's or an armorer's), "scry" (in a
 *   guild hall), "lift-curse" (in a temple), "sell-junk" (in a shop)
 *
 * Where the windows offer a service.  A gear state without a session
 * offers everything; the C and script calls do not ask.
 *
 * Returns: %TRUE when the player's place offers @service
 */
gboolean
lf_gear_service_available(
	LfGear      *self,
	const gchar *service
);

/* --- the fold --- */

/**
 * lf_gear_compute_mods:
 * @self: an #LfGear
 * @entity: an entity
 * @out_stats: (array fixed-size=8) (out caller-allocates): attribute
 *   modifiers
 * @out_skills: (array fixed-size=35) (out caller-allocates): skill
 *   modifiers
 *
 * The attribute and skill affixes of everything @entity wears plus the
 * bonuses of its gear sets.
 */
void
lf_gear_compute_mods(
	LfGear   *self,
	LfEntity *entity,
	gint     *out_stats,
	gint     *out_skills
);

/**
 * lf_gear_compute_resistances:
 * @self: an #LfGear
 * @entity: an entity
 * @out_resist: (array fixed-size=5) (out caller-allocates): resistance
 *   modifiers, one per #LfResistElement
 *
 * The resistance affixes (%LF_AFFIX_KIND_RESISTANCE) of everything
 * @entity wears plus the resistance bonuses of its gear sets.
 */
void
lf_gear_compute_resistances(
	LfGear   *self,
	LfEntity *entity,
	gint     *out_resist
);

/**
 * lf_gear_apply_mods:
 * @self: an #LfGear
 * @entity: an entity
 *
 * Merges the change of lf_gear_compute_mods() since the last call into
 * the entity's direct modifiers (lf_effect_manager_merge_direct_stat_mods());
 * the next effect update shows it.
 */
void
lf_gear_apply_mods(
	LfGear   *self,
	LfEntity *entity
);

/**
 * lf_gear_count_set_pieces:
 * @self: an #LfGear
 * @entity: an entity
 * @set_id: a gear set id
 *
 * Returns: how many pieces of the set @entity wears
 */
guint
lf_gear_count_set_pieces(
	LfGear      *self,
	LfEntity    *entity,
	const gchar *set_id
);

/**
 * lf_gear_get_set_bonus_count:
 * @self: an #LfGear
 * @set_id: a gear set id
 *
 * Returns: how many bonus tiers the set has (0 for an unknown set)
 */
guint
lf_gear_get_set_bonus_count(
	LfGear      *self,
	const gchar *set_id
);

/**
 * lf_gear_describe_set_bonus:
 * @self: an #LfGear
 * @set_id: a gear set id
 * @index: the bonus tier, 0 .. lf_gear_get_set_bonus_count() - 1,
 *   ordered by the pieces they need
 * @out_pieces: (out) (optional): the pieces the tier needs
 *
 * One set bonus as a line, "+4 Strength" or "+10 Fire resistance", the
 * pieces left to the caller (the tooltip shows "(2) +4 Strength" and
 * colours the tiers the worn pieces reach).
 *
 * Returns: (transfer full) (nullable): the line, %NULL for an unknown
 *   set or tier
 */
gchar *
lf_gear_describe_set_bonus(
	LfGear      *self,
	const gchar *set_id,
	guint        index,
	gint        *out_pieces
);

/**
 * lf_gear_describe_item:
 * @self: an #LfGear
 * @item: an item
 *
 * The tier's lines for an item's tooltip: the tier (and "Cursed"),
 * item level, every shown affix, sockets, the set, hones, the lock; an
 * unidentified piece only its tier and "Unidentified".
 *
 * Returns: (transfer full): the lines, one per line, "" for an untiered
 *   item
 */
gchar *
lf_gear_describe_item(
	LfGear *self,
	LfItem *item
);

/* --- state --- */

/**
 * lf_gear_save_state:
 * @self: an #LfGear
 *
 * Returns: (transfer floating): the section's a{sv}: "drought" (u),
 *   "codex-tiers" (au), "codex-legendaries" (as), "materials" (a{si}),
 *   "essence" (i)
 */
GVariant *
lf_gear_save_state(LfGear *self);

/**
 * lf_gear_restore_state:
 * @self: an #LfGear
 * @state: a state from lf_gear_save_state()
 * @error: return location for a #GError
 *
 * Checks everything first: bad data changes nothing.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_gear_restore_state(
	LfGear    *self,
	GVariant  *state,
	GError   **error
);

/**
 * lf_gear_reset:
 * @self: an #LfGear
 *
 * Forgets the codex, the drought counter, materials and essence.
 */
void
lf_gear_reset(LfGear *self);

G_END_DECLS

#endif /* LF_GEAR_H */
