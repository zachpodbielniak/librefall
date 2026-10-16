/*
 * lf-ui-events.h - the typed UI event catalogue and the hook bridge
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M10 U10.3.  Every UI event name librefall fires is listed once, with
 * its typed fields and where it comes from; LfUiEventBridge turns the
 * hook-bus hooks of the catalogue into UI events on an LfUiManager.
 * See docs/ui/events.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_UI_EVENTS_H
#define LF_UI_EVENTS_H

#include <glib-object.h>
#include "lf-types.h"
#include "lf-enums.h"
#include "hooks/lf-hook-bus.h"
#include "hooks/lf-hook-event.h"
#include "ui/lf-ui-manager.h"

G_BEGIN_DECLS

/**
 * LfUiEventSource:
 * @LF_UI_EVENT_SOURCE_BUILTIN: fired directly by built-in code (the
 *   game, the HUD, the built-in windows)
 * @LF_UI_EVENT_SOURCE_HOOK: a hook-bus hook that #LfUiEventBridge turns
 *   into the UI event, copying the hook's fields
 * @LF_UI_EVENT_SOURCE_BRIDGE: computed by #LfUiEventBridge from session
 *   state it watches (the player's vitals and gold)
 * @LF_UI_EVENT_SOURCE_ADDON_HOST: fired by #LfUiAddonHost (addon
 *   lifecycle, saved variables)
 *
 * Where a catalogued UI event comes from.
 */
typedef enum {
	LF_UI_EVENT_SOURCE_BUILTIN,
	LF_UI_EVENT_SOURCE_HOOK,
	LF_UI_EVENT_SOURCE_BRIDGE,
	LF_UI_EVENT_SOURCE_ADDON_HOST
} LfUiEventSource;

GType lf_ui_event_source_get_type(void) G_GNUC_CONST;
#define LF_TYPE_UI_EVENT_SOURCE (lf_ui_event_source_get_type())

/**
 * LF_UI_EVENT_ADDON_LOADED:
 *
 * Fired by #LfUiAddonHost once an addon's scripts ran and its frames
 * exist (field "addon").
 */
#define LF_UI_EVENT_ADDON_LOADED "ADDON_LOADED"

/**
 * LF_UI_EVENT_ADDON_UNLOADED:
 *
 * Fired by #LfUiAddonHost before an addon's frames are destroyed
 * (field "addon").
 */
#define LF_UI_EVENT_ADDON_UNLOADED "ADDON_UNLOADED"

/**
 * LF_UI_EVENT_SAVED_VARIABLES_LOADED:
 *
 * Fired by #LfUiAddonHost after a save game restored the character
 * scope saved variables (field "scope", "character").
 */
#define LF_UI_EVENT_SAVED_VARIABLES_LOADED "SAVED_VARIABLES_LOADED"

/**
 * LF_UI_EVENT_PLAYER_VITALS_CHANGED:
 *
 * Fired by #LfUiEventBridge when the player's health, fatigue or
 * magicka (or their maxima) changed since the last poll.
 */
#define LF_UI_EVENT_PLAYER_VITALS_CHANGED "PLAYER_VITALS_CHANGED"

/**
 * LF_UI_EVENT_PLAYER_GOLD_CHANGED:
 *
 * Fired by #LfUiEventBridge when the player's gold changed since the
 * last poll (field "gold").
 */
#define LF_UI_EVENT_PLAYER_GOLD_CHANGED "PLAYER_GOLD_CHANGED"

/**
 * lf_ui_events_list:
 *
 * Every catalogued UI event name in catalogue order.
 *
 * Returns: (transfer full) (array zero-terminated=1): the names
 */
gchar **
lf_ui_events_list(void);

/**
 * lf_ui_events_is_known:
 * @event: a UI event name
 *
 * Returns: %TRUE when @event is in the catalogue
 */
gboolean
lf_ui_events_is_known(const gchar *event);

/**
 * lf_ui_events_get_source:
 * @event: a catalogued UI event name
 *
 * Returns: where @event comes from (%LF_UI_EVENT_SOURCE_BUILTIN for
 *   unknown names)
 */
LfUiEventSource
lf_ui_events_get_source(const gchar *event);

/**
 * lf_ui_events_get_fields:
 * @event: a catalogued UI event name
 *
 * The typed fields of @event besides "event", as a comma-separated list
 * of `name:type` pairs, types being `string`, `int`, `double`, `bool`
 * and `object` (e.g. `"window:string"`); an empty string for events
 * without fields.
 *
 * Returns: (transfer none) (nullable): the field list, or %NULL for an
 *   unknown event
 */
const gchar *
lf_ui_events_get_fields(const gchar *event);

/**
 * lf_ui_events_get_description:
 * @event: a catalogued UI event name
 *
 * Returns: (transfer none) (nullable): one line on when @event fires,
 *   or %NULL for an unknown event
 */
const gchar *
lf_ui_events_get_description(const gchar *event);

/**
 * lf_ui_events_get_hook:
 * @event: a catalogued UI event name
 * @out_point: (out) (optional): the hook it is bridged from
 *
 * Returns: %TRUE when @event has %LF_UI_EVENT_SOURCE_HOOK or is fired
 *   by built-in code in response to one hook (then @out_point is set)
 */
gboolean
lf_ui_events_get_hook(
	const gchar *event,
	LfHookPoint *out_point
);

/**
 * lf_ui_events_for_hook:
 * @point: a hook point
 *
 * Returns: (transfer none) (nullable): the UI event @point becomes, or
 *   %NULL when no catalogued event comes from it
 */
const gchar *
lf_ui_events_for_hook(LfHookPoint point);

/**
 * lf_ui_events_validate:
 * @event: a UI event name
 * @args: (nullable): the argument bag about to be fired
 * @error: return location for a #GError
 *
 * Checks a bag against the catalogue before an addon fires a catalogued
 * event: every field of @args other than "event" must be one of the
 * event's fields and hold its type.  Events outside the catalogue (an
 * addon's own events) always pass; a catalogued name with an empty or
 * missing bag passes too.
 *
 * Returns: %TRUE when @args fits, %FALSE with %LF_ERROR_INVALID_DATA
 */
gboolean
lf_ui_events_validate(
	const gchar  *event,
	LfHookEvent  *args,
	GError      **error
);

/* --- the bridge --- */

#define LF_TYPE_UI_EVENT_BRIDGE (lf_ui_event_bridge_get_type())

G_DECLARE_FINAL_TYPE(LfUiEventBridge, lf_ui_event_bridge, LF, UI_EVENT_BRIDGE, GObject)

/**
 * LfUiEventBridge:
 *
 * Connects to every hook of the catalogue (%LF_UI_EVENT_SOURCE_HOOK) at
 * %LF_HOOK_PRIORITY_LATE and fires the matching UI event on its manager
 * with the hook's fields; it never consumes, votes or changes a hook.
 * With a session it also polls the player after every tick
 * (%LF_HOOK_POST_UPDATE) for %LF_UI_EVENT_PLAYER_VITALS_CHANGED and
 * %LF_UI_EVENT_PLAYER_GOLD_CHANGED.  Disposing it disconnects
 * everything.
 */

/**
 * lf_ui_event_bridge_new:
 * @ui: the UI manager the events go to
 * @hooks: the hook bus to listen on
 *
 * Returns: (transfer full): a new bridge, already connected
 */
LfUiEventBridge *
lf_ui_event_bridge_new(
	LfUiManager *ui,
	LfHookBus   *hooks
);

/**
 * lf_ui_event_bridge_set_session:
 * @self: an #LfUiEventBridge
 * @session: (nullable): the session whose player is watched (weak)
 *
 * Starts (or stops, with %NULL) the vitals and gold polling.  The
 * first poll after a change of session only records the values.
 */
void
lf_ui_event_bridge_set_session(
	LfUiEventBridge *self,
	LfSession       *session
);

/**
 * lf_ui_event_bridge_poll:
 * @self: an #LfUiEventBridge
 *
 * Compares the player's vitals and gold with the last poll and fires
 * the bridge events for what changed.  Runs after every session tick;
 * a windowed game may also call it while the simulation is held.
 *
 * Returns: the number of UI events fired
 */
guint
lf_ui_event_bridge_poll(LfUiEventBridge *self);

/**
 * lf_ui_event_bridge_get_fired_count:
 * @self: an #LfUiEventBridge
 *
 * Returns: UI events the bridge fired since it was created
 */
guint
lf_ui_event_bridge_get_fired_count(LfUiEventBridge *self);

G_END_DECLS

#endif /* LF_UI_EVENTS_H */
