/*
 * lf-hud.h - the session's modern HUD models
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.4.  LfHud is the model side of the HUD pieces of U8.4,
 * attached to a session as object data: it follows the crosshair (the
 * world tooltip, the quick-loot plaque's container, the target frame's
 * foe), the damage (hit numbers, the flash, the target hit last), the
 * pickups (the feed), runs the interaction mode wheel and holds the HUD
 * layout.  The UI (lf-ui-hud-pieces.h) only draws it; headless sessions
 * and scripts use it as they are.  See docs/ui/hud-pieces.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_HUD_H
#define LF_HUD_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"
#include "hud/lf-world-tooltip.h"
#include "hud/lf-quick-loot.h"
#include "hud/lf-target-frame.h"
#include "hud/lf-pickup-feed.h"
#include "hud/lf-hit-numbers.h"
#include "hud/lf-interaction-wheel.h"
#include "hud/lf-hud-layout.h"

G_BEGIN_DECLS

/**
 * LF_HUD_HOOK_OWNER:
 *
 * The owner tag of the HUD's hook handlers.
 */
#define LF_HUD_HOOK_OWNER "hud"

#define LF_TYPE_HUD (lf_hud_get_type())

G_DECLARE_FINAL_TYPE(LfHud, lf_hud, LF, HUD, GObject)

/**
 * LfHud:
 *
 * Every tick (%LF_HOOK_POST_UPDATE) lf_hud_update() ages the numbers,
 * the flash and the feed and, while `ui.world-tooltips`,
 * `ui.quick-loot` or `ui.target-frame` (or `ui.modern-hud`) is on, looks
 * along lf_session_get_player_ray():
 *
 * - the world tooltip (lf_world_tooltip_resolve() in the activation's
 *   mode); when it changes, %LF_HOOK_WORLD_TOOLTIP (transform) runs with
 *   "kind", "title", "action", "detail", "load-id", "distance",
 *   "in-reach", "mode": handlers may rewrite "title", "action" and
 *   "detail" or set "hide"; the result is lf_hud_get_tooltip();
 * - the quick-loot plaque shows the corpse or pile the tooltip names
 *   while it is within reach;
 * - the target frame follows the foe the tooltip names.
 *
 * %LF_HOOK_DAMAGE_APPLIED feeds the target frame (the player's hits),
 * the hit numbers (`ui.hit-numbers`: the player's hits) and the flash
 * (`ui.damage-flash`: hits on the player); %LF_HOOK_ITEM_PICKED_UP feeds
 * the pickup feed (`ui.pickup-feed`).  A change of space, a load and a
 * new game clear them.  The layout is the account's file
 * (`hud-layout.yaml` in the active profile's configuration directory,
 * `$XDG_CONFIG_HOME/librefall/hud-layout.yaml` for the default profile),
 * read when attached.
 *
 * Signals: #LfHud::tooltip-changed.
 */

/**
 * LfHud::tooltip-changed:
 * @self: the HUD
 */

/**
 * lf_hud_attach:
 * @session: a session
 *
 * Creates the session's HUD models (once; lf_session_new() calls it).
 *
 * Returns: (transfer none): the HUD
 */
LfHud *
lf_hud_attach(LfSession *session);

/**
 * lf_hud_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): the HUD lf_hud_attach() made
 */
LfHud *
lf_hud_get_for_session(LfSession *session);

/**
 * lf_hud_update:
 * @self: an #LfHud
 * @delta: seconds since the last update
 *
 * One tick (the post-update handler calls it; tests call it directly).
 */
void
lf_hud_update(
	LfHud   *self,
	gdouble  delta
);

/**
 * lf_hud_look:
 * @self: an #LfHud
 *
 * Looks along the player's ray now (the tooltip, the plaque, the target
 * frame), whatever the options say.
 */
void
lf_hud_look(LfHud *self);

/**
 * lf_hud_get_tooltip:
 * @self: an #LfHud
 *
 * Returns: (transfer none) (nullable): the world tooltip after
 *   %LF_HOOK_WORLD_TOOLTIP, %NULL for nothing or hidden
 */
const LfWorldTooltip *
lf_hud_get_tooltip(LfHud *self);

/**
 * lf_hud_get_layout:
 * @self: an #LfHud
 *
 * Returns: (transfer none): the HUD layout
 */
LfHudLayout *
lf_hud_get_layout(LfHud *self);

/**
 * lf_hud_get_quick_loot:
 * @self: an #LfHud
 *
 * Returns: (transfer none): the quick-loot plaque
 */
LfQuickLoot *
lf_hud_get_quick_loot(LfHud *self);

/**
 * lf_hud_get_target_frame:
 * @self: an #LfHud
 *
 * Returns: (transfer none): the target frame
 */
LfTargetFrame *
lf_hud_get_target_frame(LfHud *self);

/**
 * lf_hud_get_pickup_feed:
 * @self: an #LfHud
 *
 * Returns: (transfer none): the pickup feed
 */
LfPickupFeed *
lf_hud_get_pickup_feed(LfHud *self);

/**
 * lf_hud_get_hit_numbers:
 * @self: an #LfHud
 *
 * Returns: (transfer none): the hit numbers and the damage flash
 */
LfHitNumbers *
lf_hud_get_hit_numbers(LfHud *self);

/**
 * lf_hud_get_interaction_wheel:
 * @self: an #LfHud
 *
 * Returns: (transfer none): the interaction mode wheel
 */
LfInteractionWheel *
lf_hud_get_interaction_wheel(LfHud *self);

/**
 * lf_hud_is_enabled:
 * @self: an #LfHud
 * @key: a piece's option, e.g. "ui-quick-loot"
 *
 * Returns: lf_config_get_hud_piece() of the session's configuration
 */
gboolean
lf_hud_is_enabled(
	LfHud       *self,
	const gchar *key
);

/**
 * lf_hud_open_wheel:
 * @self: an #LfHud
 *
 * Opens the interaction mode wheel on the activation's mode.
 *
 * Returns: %FALSE without an activation
 */
gboolean
lf_hud_open_wheel(LfHud *self);

/**
 * lf_hud_close_wheel:
 * @self: an #LfHud
 * @apply: %TRUE to set the selected mode
 *
 * Closes the wheel; with @apply the activation's mode becomes the one
 * selected and the session posts a message naming it ("Steal mode.").
 *
 * Returns: %TRUE when a mode was set
 */
gboolean
lf_hud_close_wheel(
	LfHud    *self,
	gboolean  apply
);

G_END_DECLS

#endif /* LF_HUD_H */
