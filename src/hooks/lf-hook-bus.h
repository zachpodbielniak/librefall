/*
 * lf-hook-bus.h - ordered, typed hook dispatch
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_HOOK_BUS_H
#define LF_HOOK_BUS_H

#include <glib-object.h>
#include "lf-types.h"
#include "lf-enums.h"
#include "hooks/lf-hook-event.h"

G_BEGIN_DECLS

#define LF_TYPE_HOOK_BUS (lf_hook_bus_get_type())

G_DECLARE_FINAL_TYPE(LfHookBus, lf_hook_bus, LF, HOOK_BUS, GObject)

/**
 * LF_HOOK_PRIORITY_DEFAULT:
 *
 * Default handler priority.  Lower priorities run first.
 */
#define LF_HOOK_PRIORITY_DEFAULT (0)

/**
 * LF_HOOK_PRIORITY_EARLY:
 *
 * Priority for handlers that must see an event before the defaults.
 */
#define LF_HOOK_PRIORITY_EARLY (-100)

/**
 * LF_HOOK_PRIORITY_LATE:
 *
 * Priority for handlers that must see an event after the defaults.
 */
#define LF_HOOK_PRIORITY_LATE (100)

/**
 * LfHookFunc:
 * @event: the event being emitted
 * @user_data: (closure): data passed at connect time
 *
 * A hook handler.  The return value matters only for
 * %LF_HOOK_REDUCTION_CONSUMABLE hooks, where %TRUE consumes the event
 * and stops dispatch; other hook kinds ignore it.  Decision hooks vote
 * with lf_hook_event_vote(); transform hooks replace the subject with
 * lf_hook_event_set_subject().
 *
 * Returns: %TRUE to consume a consumable event
 */
typedef gboolean (*LfHookFunc)(LfHookEvent *event, gpointer user_data);

/**
 * LfHookBus:
 *
 * Dispatches #LfHookEvent emissions to handlers registered by the C
 * configuration, built-in features and mods.
 *
 * Each #LfHookPoint keeps its handlers sorted by ascending priority;
 * handlers with equal priority run in connection order.  Emission
 * iterates a snapshot, so a handler may connect or disconnect handlers
 * (including itself) while running: disconnected handlers that have
 * not run yet are skipped, newly connected handlers run from the next
 * emission.  A handler's destroy notify runs once it is disconnected
 * and no emission still references it.
 *
 * The bus is not thread-safe; use it from the thread running the game
 * loop.
 */

/**
 * lf_hook_bus_new:
 *
 * Returns: (transfer full): a new, empty #LfHookBus
 */
LfHookBus *
lf_hook_bus_new(void);

/**
 * lf_hook_bus_get_default:
 *
 * Returns the process-wide bus used by the engine, the C config and
 * mods.  It is created on first use.
 *
 * Returns: (transfer none): the default #LfHookBus
 */
LfHookBus *
lf_hook_bus_get_default(void);

/**
 * lf_hook_point_get_reduction:
 * @point: a hook point
 *
 * Returns: how handlers of @point are combined
 */
LfHookReduction
lf_hook_point_get_reduction(LfHookPoint point);

/**
 * lf_hook_bus_connect:
 * @self: an #LfHookBus
 * @point: the hook point
 * @func: (scope notified) (closure user_data) (destroy destroy): the handler
 * @user_data: data passed to @func
 * @destroy: (nullable): frees @user_data once the handler is gone
 * @priority: ordering key; lower runs first
 *
 * Connects a handler without an owner tag.
 *
 * Returns: a handler id greater than zero
 */
guint
lf_hook_bus_connect(
	LfHookBus      *self,
	LfHookPoint     point,
	LfHookFunc      func,
	gpointer        user_data,
	GDestroyNotify  destroy,
	gint            priority
);

/**
 * lf_hook_bus_connect_full:
 * @self: an #LfHookBus
 * @point: the hook point
 * @owner: (nullable): a tag such as a mod id, used by
 *   lf_hook_bus_disconnect_owner()
 * @func: (scope notified) (closure user_data) (destroy destroy): the handler
 * @user_data: data passed to @func
 * @destroy: (nullable): frees @user_data once the handler is gone
 * @priority: ordering key; lower runs first
 *
 * Returns: a handler id greater than zero
 */
guint
lf_hook_bus_connect_full(
	LfHookBus      *self,
	LfHookPoint     point,
	const gchar    *owner,
	LfHookFunc      func,
	gpointer        user_data,
	GDestroyNotify  destroy,
	gint            priority
);

/**
 * lf_hook_bus_connect_by_name:
 * @self: an #LfHookBus
 * @hook_name: a hook point nick such as "location-enter"
 * @owner: (nullable): an owner tag
 * @func: (scope notified) (closure user_data) (destroy destroy): the handler
 * @user_data: data passed to @func
 * @destroy: (nullable): frees @user_data once the handler is gone
 * @priority: ordering key; lower runs first
 * @error: return location for a #GError
 *
 * Connects by hook name, the form scripts and YAML use.  On failure
 * @destroy is called on @user_data so ownership is always taken.
 *
 * Returns: a handler id, or 0 with @error set when @hook_name is unknown
 */
guint
lf_hook_bus_connect_by_name(
	LfHookBus      *self,
	const gchar    *hook_name,
	const gchar    *owner,
	LfHookFunc      func,
	gpointer        user_data,
	GDestroyNotify  destroy,
	gint            priority,
	GError        **error
);

/**
 * lf_hook_bus_set_default_owner:
 * @self: an #LfHookBus
 * @owner: (nullable): the owner tag applied to handlers connected
 *   without one, or %NULL for none
 *
 * Scopes ownership while third-party code runs: the engine sets
 * "c-config" around `lf_config_init()` and the mod id around a mod's
 * entry point, so all their handlers can be removed together even when
 * they never pass an owner themselves.
 */
void
lf_hook_bus_set_default_owner(
	LfHookBus   *self,
	const gchar *owner
);

/**
 * lf_hook_bus_get_default_owner:
 * @self: an #LfHookBus
 *
 * Lets code that scopes ownership restore the previous tag afterwards.
 *
 * Returns: (transfer none) (nullable): the current default owner tag
 */
const gchar *
lf_hook_bus_get_default_owner(LfHookBus *self);

/**
 * lf_hook_bus_disconnect:
 * @self: an #LfHookBus
 * @handler_id: an id returned by a connect call
 *
 * Returns: %TRUE when a handler was removed
 */
gboolean
lf_hook_bus_disconnect(
	LfHookBus *self,
	guint      handler_id
);

/**
 * lf_hook_bus_disconnect_owner:
 * @self: an #LfHookBus
 * @owner: the owner tag
 *
 * Removes every handler connected with @owner, e.g. when a mod is
 * unloaded.
 *
 * Returns: the number of handlers removed
 */
guint
lf_hook_bus_disconnect_owner(
	LfHookBus   *self,
	const gchar *owner
);

/**
 * LfHookBudgetFunc:
 * @bus: the #LfHookBus that ran the handler
 * @owner: (nullable): the handler's owner (a mod id, "c-config", ...)
 * @point: the hook point it handled
 * @elapsed_us: how long the handler took, in microseconds
 * @user_data: the data given to lf_hook_bus_set_budget_func()
 *
 * Told after every handler ran (the gaps unit): the realm's server mods
 * keep their hook handlers to a time budget with it.
 */
typedef void (*LfHookBudgetFunc)(
	LfHookBus   *bus,
	const gchar *owner,
	LfHookPoint  point,
	gint64       elapsed_us,
	gpointer     user_data
);

/**
 * lf_hook_bus_set_budget_func:
 * @self: an #LfHookBus
 * @func: (nullable) (scope notified) (closure user_data): told how long
 *   each handler took, %NULL to stop
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data when replaced or the bus goes
 *
 * Times every handler from now on (two clock reads per handler; nothing
 * is timed without a function).
 */
void
lf_hook_bus_set_budget_func(
	LfHookBus        *self,
	LfHookBudgetFunc  func,
	gpointer          user_data,
	GDestroyNotify    destroy
);

/**
 * lf_hook_bus_get_handler_count:
 * @self: an #LfHookBus
 * @point: the hook point
 *
 * Returns: the number of handlers connected to @point
 */
guint
lf_hook_bus_get_handler_count(
	LfHookBus   *self,
	LfHookPoint  point
);

/**
 * lf_hook_bus_emit:
 * @self: an #LfHookBus
 * @event: the event; its point selects the handlers
 *
 * Runs the handlers of the event's hook point according to its
 * #LfHookReduction.  For decision hooks the combined vote is stored on
 * @event (see lf_hook_event_get_decision()).
 *
 * Returns: for consumable hooks, %TRUE when a handler consumed the
 *   event; for decision hooks, %FALSE when any handler denied; %TRUE
 *   otherwise
 */
gboolean
lf_hook_bus_emit(
	LfHookBus   *self,
	LfHookEvent *event
);

/**
 * lf_hook_bus_emit_simple:
 * @self: an #LfHookBus
 * @point: a hook point
 *
 * Emits a field-less event on @point.  Convenience for broadcast hooks
 * such as %LF_HOOK_STARTUP.
 *
 * Returns: as lf_hook_bus_emit()
 */
gboolean
lf_hook_bus_emit_simple(
	LfHookBus   *self,
	LfHookPoint  point
);

G_END_DECLS

#endif /* LF_HOOK_BUS_H */
