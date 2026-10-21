/*
 * lf-thief-gear.h - five tools a fence sells when the thief rules are on
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M23 (U23.5). Re-derived. The tools are ordinary items. They are not
 * the fence's stolen-goods list. See docs/crime/skulduggery.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_THIEF_GEAR_H
#define LF_THIEF_GEAR_H

#include <glib-object.h>

#include "lf-types.h"
#include "crime/lf-crime-formulas.h"

G_BEGIN_DECLS

/**
 * LF_THIEF_GEAR_COUNT:
 *
 * How many tools the fence adds when rules.skulduggery is on.
 */
#define LF_THIEF_GEAR_COUNT (5)

/**
 * LfThiefGearKind:
 * @LF_THIEF_GEAR_LOCKPICKS: lockpicks, a Lockpicking bonus
 * @LF_THIEF_GEAR_GUILD_MARK: a guild mark, a Pickpocket bonus
 * @LF_THIEF_GEAR_BRACELET: a bracelet, a Pickpocket bonus
 * @LF_THIEF_GEAR_HOOK_AND_ROPE: a hook and rope, a Stealth bonus
 * @LF_THIEF_GEAR_PEBBLES: pebbles, a Stealth bonus
 *
 * The five tools. Not a #GEnum: scripts do not name it.
 */
typedef enum {
	LF_THIEF_GEAR_LOCKPICKS = 0,
	LF_THIEF_GEAR_GUILD_MARK,
	LF_THIEF_GEAR_BRACELET,
	LF_THIEF_GEAR_HOOK_AND_ROPE,
	LF_THIEF_GEAR_PEBBLES
} LfThiefGearKind;

#define LF_TYPE_THIEF_GEAR (lf_thief_gear_get_type())

G_DECLARE_FINAL_TYPE(LfThiefGear, lf_thief_gear, LF, THIEF_GEAR, GObject)

/**
 * lf_thief_gear_attach:
 * @session: a session whose gameplay objects exist
 *
 * Attaches the binder (once). The option is read on each check.
 *
 * Returns: (transfer none): the session's object
 */
LfThiefGear *
lf_thief_gear_attach(LfSession *session);

/**
 * lf_thief_gear_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): the object, or %NULL before attach
 */
LfThiefGear *
lf_thief_gear_get_for_session(LfSession *session);

/**
 * lf_thief_gear_option_on:
 * @session: (nullable): a session
 *
 * Returns: %TRUE when rules.skulduggery is on
 */
gboolean
lf_thief_gear_option_on(LfSession *session);

/**
 * lf_thief_gear_trains_while_sneaking:
 * @session: (nullable): a session
 *
 * Returns: %TRUE when a sneaking minute should tally Stealth with no enemy near
 */
gboolean
lf_thief_gear_trains_while_sneaking(LfSession *session);

/**
 * lf_thief_gear_should_train_stealth:
 * @session: (nullable): a session
 * @sneaking: the motor is sneaking
 * @enemy_near: an enemy is inside the classic rest range
 *
 * The progression block: on and sneaking, or the classic enemy-near check.
 * One of the two, never both.
 *
 * Returns: %TRUE when this minute tallies Stealth
 */
gboolean
lf_thief_gear_should_train_stealth(
	LfSession *session,
	gboolean   sneaking,
	gboolean   enemy_near
);

/**
 * lf_thief_gear_fill_context:
 * @session: (nullable): a session
 * @player: (nullable): the player
 * @ctx: (out caller-allocates): the context
 *
 * Fills @ctx from the live player. @ctx->on is false when the option is off.
 */
void
lf_thief_gear_fill_context(
	LfSession          *session,
	LfEntity           *player,
	LfCrimeSkillContext *ctx
);

/**
 * lf_thief_gear_stealth_chance:
 * @entity: (nullable): the target (the player)
 * @distance_df: distance in classic DF units
 * @skill: live Stealth
 *
 * The chance EnemySenses uses. No session on the entity, or the option
 * off: lf_crime_stealth_chance(). On: the resolved formula.
 *
 * Returns: the chance
 */
gint
lf_thief_gear_stealth_chance(
	LfEntity *entity,
	gint      distance_df,
	gint      skill
);

/**
 * lf_thief_gear_container_allowed:
 * @player: the player
 * @item: the item being taken
 * @roll: 1 .. 100 to use that roll; 0 draws one
 *
 * A container take. The option off returns %TRUE and draws nothing.
 * On, a pickpocket roll by the item's weight; a miss refuses the take.
 *
 * Returns: %TRUE when the item may move
 */
gboolean
lf_thief_gear_container_allowed(
	LfEntity *player,
	LfItem   *item,
	gint      roll
);

/**
 * lf_thief_gear_make:
 * @kind: which tool
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): a new tool
 */
LfItem *
lf_thief_gear_make(
	LfThiefGearKind   kind,
	GError          **error
);

/**
 * lf_thief_gear_name:
 * @kind: which tool
 *
 * Returns: (transfer none): the item name
 */
const gchar *
lf_thief_gear_name(LfThiefGearKind kind);

/**
 * lf_thief_gear_price:
 * @kind: which tool
 *
 * Returns: the gold a fence asks
 */
gint
lf_thief_gear_price(LfThiefGearKind kind);

/**
 * lf_thief_gear_wear:
 * @player: the player
 * @item: a tool from lf_thief_gear_make()
 *
 * These are miscellaneous items, so the equip table refuses them.
 * Wearing one here is what the formulas count. The bonus lasts until
 * the player is freed.
 *
 * Returns: %TRUE when @item is one of the five
 */
gboolean
lf_thief_gear_wear(
	LfEntity *player,
	LfItem   *item
);

G_END_DECLS

#endif /* LF_THIEF_GEAR_H */
