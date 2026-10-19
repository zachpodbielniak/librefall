/*
 * lf-formula-hooks.h - the central formulas as transform hook points
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.7.  Daggerfall Unity lets mods replace FormulaHelper's
 * formulas through a global override table; librefall runs the result
 * of each central formula (the chance to hit, armour, an attack's
 * damage, skill gains, prices, the loot level and gold, encumbrance,
 * lock picking, the player's speed, fall damage) through a transform
 * hook point of the session's hook bus instead, so any number of mods
 * can adjust it in priority order.  See docs/rules/formula-hooks.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_FORMULA_HOOKS_H
#define LF_FORMULA_HOOKS_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "hooks/lf-hook-bus.h"
#include "hooks/lf-hook-event.h"

G_BEGIN_DECLS

/**
 * lf_formula_hooks_install:
 * @hooks: (nullable): the hook bus the formulas report to, %NULL for none
 *
 * Makes @hooks the bus the formula hook points are emitted on (a weak
 * pointer: the bus going away uninstalls it).  #LfSession installs its
 * own bus when it is created (the fallback outside any session's tick,
 * where the session created last wins) and pushes it for each of its
 * ticks (lf_formula_hooks_push()).  Without a bus the formulas are pure
 * and no hook fires.
 */
void
lf_formula_hooks_install(LfHookBus *hooks);

/**
 * lf_formula_hooks_uninstall:
 * @hooks: a hook bus
 *
 * Uninstalls @hooks when it is the installed bus (a session's dispose);
 * another installed bus stays.
 */
void
lf_formula_hooks_uninstall(LfHookBus *hooks);

/**
 * lf_formula_hooks_push:
 * @hooks: (nullable): the hook bus of the session about to run
 *
 * G7: makes @hooks the bus the formulas report to until the matching
 * lf_formula_hooks_pop(), whatever bus is installed.  A session pushes its
 * own bus for each tick, so several sessions in one process (a
 * multibox leader and its followers, a realm's room sessions, the tests)
 * each decide their formulas with their own mods.  %NULL leaves the bus as
 * it is.  Calls nest and must pair.
 */
void
lf_formula_hooks_push(LfHookBus *hooks);

/**
 * lf_formula_hooks_pop:
 *
 * Ends the innermost lf_formula_hooks_push().
 */
void
lf_formula_hooks_pop(void);

/**
 * lf_formula_hooks_get_bus:
 *
 * Returns: (transfer none) (nullable): the bus the formulas report to
 *   now: the innermost pushed one, else the installed one
 */
LfHookBus *
lf_formula_hooks_get_bus(void);

/**
 * lf_formula_hooks_begin:
 * @point: a formula hook point (%LF_HOOK_FORMULA_TO_HIT ..
 *   %LF_HOOK_FORMULA_FALL_DAMAGE, and since M11 U11.3
 *   %LF_HOOK_FORMULA_LOOT_MATERIAL and %LF_HOOK_FORMULA_CLIMB, U11.4
 *   %LF_HOOK_FORMULA_SPELL_COST and %LF_HOOK_FORMULA_SPELL_MAGNITUDE)
 *
 * Starts one formula report: an event for @point when a bus is installed
 * and has a handler on @point, else %NULL (the fast path: nothing is
 * allocated while no mod listens).  The caller adds the formula's inputs
 * as fields and ends it with lf_formula_hooks_finish_int() or
 * lf_formula_hooks_finish_double().
 *
 * Returns: (transfer full) (nullable): the event, %NULL when nobody
 *   listens
 */
LfHookEvent *
lf_formula_hooks_begin(LfHookPoint point);

/**
 * lf_formula_hooks_finish_int:
 * @event: (transfer full) (nullable): the event from
 *   lf_formula_hooks_begin()
 * @value: the formula's own result
 *
 * Stores @value as the field "value", emits the event and reads "value"
 * back (a handler may store an integer or a floating value; floating
 * values are rounded).  A %NULL @event returns @value unchanged.
 *
 * Returns: the value after every handler
 */
gint
lf_formula_hooks_finish_int(
	LfHookEvent *event,
	gint         value
);

/**
 * lf_formula_hooks_finish_double:
 * @event: (transfer full) (nullable): the event from
 *   lf_formula_hooks_begin()
 * @value: the formula's own result
 *
 * As lf_formula_hooks_finish_int() for a floating value; a non-finite
 * result from a handler is ignored (the formula's own value stays).
 *
 * Returns: the value after every handler
 */
gdouble
lf_formula_hooks_finish_double(
	LfHookEvent *event,
	gdouble      value
);

/**
 * lf_formula_hooks_is_formula:
 * @point: a hook point
 *
 * Returns: %TRUE for the formula hook points
 */
gboolean
lf_formula_hooks_is_formula(LfHookPoint point);

G_END_DECLS

#endif /* LF_FORMULA_HOOKS_H */
