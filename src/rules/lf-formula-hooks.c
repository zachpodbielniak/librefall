/*
 * lf-formula-hooks.c - the central formulas as transform hook points
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.7.  One weak pointer to the bus the formulas report to.
 * The formulas run on the main thread (the session's tick, its UI), so
 * the pointer needs no lock; worker threads (streaming, baking) run no
 * formula.
 */

#include "librefall.h"

#include <math.h>

/* the installed bus (weak pointer), NULL without one */
static LfHookBus *formula_bus = NULL;

/*
 * G7: the buses of the sessions running right now.  A session that ticks
 * pushes its own for the length of the tick, so with several sessions in
 * one process each one's formulas report to its own mods; outside any tick
 * the installed bus is the fallback.  Plain pointers: a bus outlives the
 * tick that pushed it.
 */
#define SCOPE_MAX (8)
static LfHookBus *scope_stack[SCOPE_MAX];
static guint scope_depth = 0;

/* the bus the formulas report to now */
static LfHookBus *
current_bus(void)
{
	if (scope_depth > 0 && scope_depth <= SCOPE_MAX && scope_stack[scope_depth - 1] != NULL)
		return scope_stack[scope_depth - 1];
	return formula_bus;
}

void
lf_formula_hooks_push(LfHookBus *hooks)
{
	if (scope_depth < SCOPE_MAX)
		scope_stack[scope_depth] = hooks;
	scope_depth++;
}

void
lf_formula_hooks_pop(void)
{
	g_return_if_fail(scope_depth > 0);
	scope_depth--;
}

/*
 * lf_formula_hooks_install:
 * Replaces the installed bus; the previous one's weak pointer is
 * removed first so its finalization cannot clear the new one.
 */
void
lf_formula_hooks_install(LfHookBus *hooks)
{
	g_return_if_fail(hooks == NULL || LF_IS_HOOK_BUS(hooks));

	if (formula_bus == hooks)
		return;
	if (formula_bus != NULL)
		g_object_remove_weak_pointer(G_OBJECT(formula_bus), (gpointer *)&formula_bus);
	formula_bus = hooks;
	if (formula_bus != NULL)
		g_object_add_weak_pointer(G_OBJECT(formula_bus), (gpointer *)&formula_bus);
}

/* lf_formula_hooks_uninstall: only the installed bus is removed */
void
lf_formula_hooks_uninstall(LfHookBus *hooks)
{
	g_return_if_fail(LF_IS_HOOK_BUS(hooks));

	if (formula_bus == hooks)
		lf_formula_hooks_install(NULL);
}

LfHookBus *
lf_formula_hooks_get_bus(void)
{
	return current_bus();
}

gboolean
lf_formula_hooks_is_formula(LfHookPoint point)
{
	/* M11 appended formulas after the M8 range: U11.3 the loot material
	 * and climbing, U11.4 a spell's cost and an effect's magnitude */
	return (point >= LF_HOOK_FORMULA_TO_HIT && point <= LF_HOOK_FORMULA_FALL_DAMAGE) ||
	       point == LF_HOOK_FORMULA_LOOT_MATERIAL || point == LF_HOOK_FORMULA_CLIMB ||
	       point == LF_HOOK_FORMULA_SPELL_COST || point == LF_HOOK_FORMULA_SPELL_MAGNITUDE;
}

/*
 * lf_formula_hooks_begin:
 * Nothing is allocated unless a handler is connected: the formulas run
 * many times a frame (the motor's speed every step).
 */
LfHookEvent *
lf_formula_hooks_begin(LfHookPoint point)
{
	LfHookBus *bus;

	g_return_val_if_fail(lf_formula_hooks_is_formula(point), NULL);

	bus = current_bus();
	if (bus == NULL || lf_hook_bus_get_handler_count(bus, point) == 0)
		return NULL;
	return lf_hook_event_new(point);
}

/* emits @event on the installed bus (it may have gone since begin) */
static void
emit(LfHookEvent *event)
{
	LfHookBus *bus;

	bus = current_bus();
	if (bus != NULL)
		lf_hook_bus_emit(bus, event);
}

gint
lf_formula_hooks_finish_int(
	LfHookEvent *event,
	gint         value
){
	g_autoptr(LfHookEvent) owned = NULL;
	gdouble result;

	if (event == NULL)
		return value;
	owned = event;

	lf_hook_event_set_int(owned, "value", (gint64)value);
	emit(owned);

	/* integer or floating, whichever the last handler stored */
	result = lf_hook_event_get_double(owned, "value", (gdouble)value);
	if (!isfinite(result))
		return value;
	result = floor(result + 0.5);
	if (result > (gdouble)G_MAXINT)
		return G_MAXINT;
	if (result < (gdouble)G_MININT)
		return G_MININT;
	return (gint)result;
}

gdouble
lf_formula_hooks_finish_double(
	LfHookEvent *event,
	gdouble      value
){
	g_autoptr(LfHookEvent) owned = NULL;
	gdouble result;

	if (event == NULL)
		return value;
	owned = event;

	lf_hook_event_set_double(owned, "value", value);
	emit(owned);

	result = lf_hook_event_get_double(owned, "value", value);
	return isfinite(result) ? result : value;
}
