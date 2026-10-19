/*
 * lf-loot-system.h - the containers of the active space
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0); implemented by U3.4 (items).  Treasure placement
 * follows Daggerfall Unity's RDBLayout.AddRandomTreasure and fixed
 * treasure; corpses follow EnemyDeath (MIT).  See docs/items/loot.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_LOOT_SYSTEM_H
#define LF_LOOT_SYSTEM_H

#include <glib-object.h>

#include "lf-types.h"
#include "assets/lf-assets.h"
#include "items/lf-container.h"
#include "items/lf-loot-generator.h"
#include "loot/lf-loot-filter.h"

G_BEGIN_DECLS

/**
 * LF_LOOT_SYSTEM_REACH:
 *
 * How far the player reaches a container, in metres (DFU
 * `PlayerActivate.DefaultActivationDistance`, 128 DF units).
 */
#define LF_LOOT_SYSTEM_REACH (3.2f)

/**
 * LF_LOOT_SYSTEM_DROP_LOAD_ID_BASE:
 *
 * Containers of items the player dropped get load ids above this (a
 * counter that save games keep); spawned piles and corpses use the
 * load ids of their markers and enemies.
 */
#define LF_LOOT_SYSTEM_DROP_LOAD_ID_BASE (G_GUINT64_CONSTANT(0xFFFE000000000000))

#define LF_TYPE_LOOT_SYSTEM (lf_loot_system_get_type())

G_DECLARE_FINAL_TYPE(LfLootSystem, lf_loot_system, LF, LOOT_SYSTEM, GObject)

/**
 * LfLootSystem:
 *
 * Owns the #LfContainer objects of the active #LfWorld space and
 * remembers them per space key, like #LfEntityManager does for enemies:
 * on #LfWorld::space-changed the scene's treasure spawns become piles
 * (contents rolled once with lf_loot_generator_generate_treasure()),
 * known containers of a previous visit come back with what was left,
 * emptied piles stay gone.  lf_loot_system_add_corpse() turns a dead
 * enemy into a corpse container.
 *
 * Taking items: lf_loot_system_take() moves an item into the player's
 * inventory (gold becomes the player's gold), fires
 * %LF_HOOK_ITEM_PICKED_UP ("uid", "template", "group", "group-index",
 * "name", "count", "container-load-id"; subject: the item) and the
 * owner's %LF_HOOK_INVENTORY_CHANGED.
 *
 * Without item templates (no FALL.EXE) piles and corpses exist but
 * stay empty.
 *
 * Signals: #LfLootSystem::container-added (#LfContainer),
 * #LfLootSystem::container-removed (#LfContainer),
 * #LfLootSystem::remote-take.
 *
 * Remote containers (lf_container_set_remote(), the realm's in M17) are
 * neither saved nor remembered per space; lf_loot_system_take() of
 * their items emits #LfLootSystem::remote-take and moves nothing.
 */


/**
 * lf_loot_system_new:
 * @hooks: the hook bus
 * @world: (nullable): the world to follow; %NULL in unit tests
 * @templates: (nullable): item templates
 * @generator: (nullable): the loot generator
 * @random: the random source
 *
 * Returns: (transfer full): an empty loot system
 */
LfLootSystem *
lf_loot_system_new(
	LfHookBus           *hooks,
	LfWorld             *world,
	LfItemTemplateTable *templates,
	LfLootGenerator     *generator,
	LfRandom            *random
);

/**
 * lf_loot_system_set_player:
 * @self: an #LfLootSystem
 * @player: (nullable): who takes items (its level scales loot)
 */
void
lf_loot_system_set_player(
	LfLootSystem *self,
	LfPlayer     *player
);

/**
 * lf_loot_system_get_count:
 * @self: an #LfLootSystem
 *
 * Returns: containers in the active space
 */
guint
lf_loot_system_get_count(LfLootSystem *self);

/**
 * lf_loot_system_get_container:
 * @self: an #LfLootSystem
 * @index: an index
 *
 * Returns: (transfer none) (nullable): the container
 */
LfContainer *
lf_loot_system_get_container(
	LfLootSystem *self,
	guint         index
);

/**
 * lf_loot_system_find:
 * @self: an #LfLootSystem
 * @load_id: a container load id
 *
 * Returns: (transfer none) (nullable): the container
 */
LfContainer *
lf_loot_system_find(
	LfLootSystem *self,
	guint64       load_id
);

/**
 * lf_loot_system_add:
 * @self: an #LfLootSystem
 * @container: a container; a reference is kept
 */
void
lf_loot_system_add(
	LfLootSystem *self,
	LfContainer  *container
);

/**
 * lf_loot_system_add_corpse:
 * @self: an #LfLootSystem
 * @enemy: a dead enemy
 *
 * Creates its corpse container at its position with its load id, rolls
 * its loot (lf_loot_generator_generate_for_enemy()), moves its inventory
 * in, and sets lf_enemy_set_corpse().  An enemy that already has a
 * corpse returns it; a corpse restored from a previous visit or a save
 * (same load id) is linked to @enemy and returned instead of a new one.
 *
 * Returns: (transfer none): the corpse container
 */
LfContainer *
lf_loot_system_add_corpse(
	LfLootSystem *self,
	LfEnemy      *enemy
);

/**
 * lf_loot_system_drop:
 * @self: an #LfLootSystem
 * @item: an item of the player's inventory
 * @position: (array fixed-size=3): where to drop it
 *
 * Moves @item into a new dropped-loot container (DFU drop).
 *
 * Returns: (transfer none) (nullable): the container
 */
LfContainer *
lf_loot_system_drop(
	LfLootSystem *self,
	LfItem       *item,
	const gfloat *position
);

/**
 * lf_loot_system_pick:
 * @self: an #LfLootSystem
 * @origin: (array fixed-size=3): ray start (the eye)
 * @direction: (array fixed-size=3): unit direction
 * @max_distance: ray length in metres
 * @out_distance: (out) (optional): distance to the container
 *
 * The nearest container whose billboard box the ray hits (activation).
 *
 * Returns: (transfer none) (nullable): the container
 */
LfContainer *
lf_loot_system_pick(
	LfLootSystem *self,
	const gfloat *origin,
	const gfloat *direction,
	gfloat        max_distance,
	gfloat       *out_distance
);

/**
 * lf_loot_system_remove:
 * @self: an #LfLootSystem
 * @container: a container of the active space
 *
 * Removes @container (#LfLootSystem::container-removed); an emptied
 * treasure pile stays gone from its space, a remote one leaves no trace.
 */
void
lf_loot_system_remove(
	LfLootSystem *self,
	LfContainer  *container
);

/**
 * lf_loot_system_take:
 * @self: an #LfLootSystem
 * @container: a container
 * @item: an item of @container
 *
 * Returns: %TRUE when the player took @item (fails without a player or
 *   when @item is not in @container)
 */
gboolean
lf_loot_system_take(
	LfLootSystem *self,
	LfContainer  *container,
	LfItem       *item
);

/**
 * lf_loot_system_take_all:
 * @self: an #LfLootSystem
 * @container: a container
 *
 * Takes the container's items.  With the loot filter on (M21, U21.4),
 * items the filter hides or leaves stay in the container (quest items
 * and gold are never among them); without it, everything is taken.
 *
 * Returns: stacks taken
 */
guint
lf_loot_system_take_all(
	LfLootSystem *self,
	LfContainer  *container
);

/**
 * lf_loot_system_translate:
 * @self: an #LfLootSystem
 * @offset: (array fixed-size=3): floating origin shift
 */
void
lf_loot_system_translate(
	LfLootSystem *self,
	const gfloat *offset
);

/**
 * lf_loot_system_clear:
 * @self: an #LfLootSystem
 *
 * Drops every container and every remembered space.
 */
void
lf_loot_system_clear(LfLootSystem *self);

/**
 * lf_loot_system_save_state:
 * @self: an #LfLootSystem
 *
 * Returns: (transfer full): `a{sv}` with "spaces" (space key -> `av` of
 *   lf_container_save_state()) and "removed" (space key -> `at` of
 *   emptied pile load ids)
 */
GVariant *
lf_loot_system_save_state(LfLootSystem *self);

/**
 * lf_loot_system_restore_state:
 * @self: an #LfLootSystem
 * @state: a state from lf_loot_system_save_state()
 * @error: return location for a #GError
 *
 * Replaces every remembered space and rebuilds the active one.
 *
 * Returns: %TRUE on success; nothing changes on error
 */
gboolean
lf_loot_system_restore_state(
	LfLootSystem  *self,
	GVariant      *state,
	GError       **error
);

/**
 * lf_loot_system_draw:
 * @self: an #LfLootSystem
 * @assets: the asset store
 * @eye: (array fixed-size=3): the camera
 *
 * Presentation only: draws treasure piles and drops (corpses are drawn
 * by their entity's billboard).
 */
void
lf_loot_system_draw(
	LfLootSystem *self,
	LfAssets     *assets,
	const gfloat *eye
);

/**
 * lf_loot_system_release_gpu:
 * @self: an #LfLootSystem
 *
 * Presentation only: drops GPU data.
 */
void
lf_loot_system_release_gpu(LfLootSystem *self);

/* --- M11 (U11.5): stuck arrows and the wallet --- */

/**
 * lf_loot_system_add_pile:
 * @self: an #LfLootSystem
 * @item: what the pile holds (moved in, referenced)
 * @position: (array fixed-size=3): where it lies
 * @name: (nullable): its name in the loot window
 *
 * A new dropped-loot pile of the active space holding @item, with a load
 * id of the drops' range (a pile of stuck arrows, a dropped purse).
 *
 * Returns: (transfer none): the pile
 */
LfContainer *
lf_loot_system_add_pile(
	LfLootSystem *self,
	LfItem       *item,
	const gfloat *position,
	const gchar  *name
);

/**
 * lf_loot_system_set_gold_limit:
 * @self: an #LfLootSystem
 * @limit: the most gold the player may carry after a take, -1 for none
 *
 * The wallet (wallet.enabled): lf_loot_system_take() of gold takes only
 * what fits under @limit and leaves the rest in the container; with no
 * room left it refuses.
 */
void
lf_loot_system_set_gold_limit(
	LfLootSystem *self,
	gint          limit
);

/**
 * lf_loot_system_get_gold_limit:
 * @self: an #LfLootSystem
 *
 * Returns: the gold limit, -1 for none
 */
gint
lf_loot_system_get_gold_limit(LfLootSystem *self);

/**
 * lf_loot_system_forget_space:
 * @self: an #LfLootSystem
 * @space_key: a space key (lf_world_get_space_key())
 *
 * M12 (U12.5): forgets the records kept for @space_key, so the next
 * visit starts as the first (a delve run's instance).  The active
 * space is never forgotten.
 *
 * Returns: %TRUE when records were dropped
 */
gboolean
lf_loot_system_forget_space(
	LfLootSystem *self,
	const gchar *space_key
);

/* --- M21 (U21.4): the loot filter --- */

/**
 * lf_loot_system_get_filter:
 * @self: an #LfLootSystem
 *
 * The loot filter every container of corpses and treasure piles is
 * looted through; created disabled (the classic game), on the loot
 * system's hook bus, with the player's career deciding "usable".
 *
 * Returns: (transfer none): the filter
 */
LfLootFilter *
lf_loot_system_get_filter(LfLootSystem *self);

/**
 * lf_loot_system_filter_active:
 * @self: an #LfLootSystem
 * @container: a container
 *
 * Returns: whether the filter is on and acts on @container's kind
 *   (lf_loot_filter_applies_to())
 */
gboolean
lf_loot_system_filter_active(
	LfLootSystem *self,
	LfContainer  *container
);

/**
 * lf_loot_system_get_decision:
 * @self: an #LfLootSystem
 * @container: a container
 * @item: an item of @container
 *
 * Returns: (transfer full): what the filter does with @item in
 *   @container; always "show" when the filter is off or does not act on
 *   the container's kind
 */
LfLootDecision *
lf_loot_system_get_decision(
	LfLootSystem *self,
	LfContainer  *container,
	LfItem       *item
);

/**
 * lf_loot_system_get_visible_items:
 * @self: an #LfLootSystem
 * @container: a container
 *
 * The items the loot window and the quick-loot plaque list: all of them
 * unless the filter hides some and "show hidden" is off.  Hidden items
 * stay in the container and can still be taken.
 *
 * Returns: (transfer container) (element-type LfItem): the items in the
 *   container's order
 */
GPtrArray *
lf_loot_system_get_visible_items(
	LfLootSystem *self,
	LfContainer  *container
);

/**
 * lf_loot_system_count_hidden:
 * @self: an #LfLootSystem
 * @container: a container
 *
 * Returns: how many of @container's items the filter hides (whatever
 *   "show hidden" says)
 */
guint
lf_loot_system_count_hidden(
	LfLootSystem *self,
	LfContainer  *container
);

/**
 * lf_loot_system_take_everything:
 * @self: an #LfLootSystem
 * @container: a container
 *
 * Takes every item whatever the filter says (hidden ones on demand).
 *
 * Returns: stacks taken
 */
guint
lf_loot_system_take_everything(
	LfLootSystem *self,
	LfContainer  *container
);

/**
 * lf_loot_system_set_auto_take:
 * @self: an #LfLootSystem
 * @auto_take: whether %LF_LOOT_ACTION_TAKE items are taken when a
 *   container opens (loot.filter-auto-take; the default); without it they
 *   are only taken by "take all"
 */
void
lf_loot_system_set_auto_take(
	LfLootSystem *self,
	gboolean      auto_take
);

/**
 * lf_loot_system_apply_open:
 * @self: an #LfLootSystem
 * @container: a container that was just opened
 * @out_sound: (out) (optional): the DAGGER.SND clip of the first rule with
 *   a sound that matched an item (before the taking), -1 for none
 *
 * Takes what the filter says to take on opening (%LF_LOOT_ACTION_TAKE).
 * Does nothing when the filter is off or does not act on the container.
 * #LfSession calls it when a container opens.
 *
 * Returns: stacks taken
 */
guint
lf_loot_system_apply_open(
	LfLootSystem *self,
	LfContainer  *container,
	gint         *out_sound
);

G_END_DECLS

#endif /* LF_LOOT_SYSTEM_H */
