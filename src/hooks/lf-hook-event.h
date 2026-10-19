/*
 * lf-hook-event.h - payload passed to hook handlers
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_HOOK_EVENT_H
#define LF_HOOK_EVENT_H

#include <glib-object.h>
#include "lf-types.h"
#include "lf-enums.h"

G_BEGIN_DECLS

#define LF_TYPE_HOOK_EVENT (lf_hook_event_get_type())

G_DECLARE_FINAL_TYPE(LfHookEvent, lf_hook_event, LF, HOOK_EVENT, GObject)

/**
 * LfHookEvent:
 *
 * The payload handed to every handler of one hook emission.
 *
 * An event carries named fields (strings, integers, doubles, booleans
 * and objects), an optional subject object that transform hooks may
 * replace, and the decision cast on decision hooks.  Field names are
 * kebab-case and documented per hook point in docs/hooks/reference.org,
 * e.g. "location-name" on %LF_HOOK_LOCATION_ENTER.
 *
 * Events are created by the emitter, passed borrowed to handlers, and
 * read back by the emitter after lf_hook_bus_emit() returns.
 */

/**
 * lf_hook_event_new:
 * @point: the hook point this event is emitted on
 *
 * Returns: (transfer full): a new, empty #LfHookEvent
 */
LfHookEvent *
lf_hook_event_new(LfHookPoint point);

/**
 * lf_hook_event_get_point:
 * @self: an #LfHookEvent
 *
 * Returns: the hook point the event belongs to
 */
LfHookPoint
lf_hook_event_get_point(LfHookEvent *self);

/**
 * lf_hook_event_set_string:
 * @self: an #LfHookEvent
 * @key: the field name
 * @value: (nullable): the value; %NULL removes the field
 *
 * Sets a string field, replacing any field of the same name.
 */
void
lf_hook_event_set_string(
	LfHookEvent *self,
	const gchar *key,
	const gchar *value
);

/**
 * lf_hook_event_get_string:
 * @self: an #LfHookEvent
 * @key: the field name
 *
 * Returns: (transfer none) (nullable): the string, or %NULL when the
 *   field is absent or not a string
 */
const gchar *
lf_hook_event_get_string(
	LfHookEvent *self,
	const gchar *key
);

/**
 * lf_hook_event_set_int:
 * @self: an #LfHookEvent
 * @key: the field name
 * @value: the value
 *
 * Sets a 64-bit integer field.
 */
void
lf_hook_event_set_int(
	LfHookEvent *self,
	const gchar *key,
	gint64       value
);

/**
 * lf_hook_event_get_int:
 * @self: an #LfHookEvent
 * @key: the field name
 * @default_value: returned when the field is absent or not an integer
 *
 * Returns: the integer value or @default_value
 */
gint64
lf_hook_event_get_int(
	LfHookEvent *self,
	const gchar *key,
	gint64       default_value
);

/**
 * lf_hook_event_set_double:
 * @self: an #LfHookEvent
 * @key: the field name
 * @value: the value
 *
 * Sets a floating point field.
 */
void
lf_hook_event_set_double(
	LfHookEvent *self,
	const gchar *key,
	gdouble      value
);

/**
 * lf_hook_event_get_double:
 * @self: an #LfHookEvent
 * @key: the field name
 * @default_value: returned when the field is absent or not numeric
 *
 * Integer fields are converted to double.
 *
 * Returns: the value or @default_value
 */
gdouble
lf_hook_event_get_double(
	LfHookEvent *self,
	const gchar *key,
	gdouble      default_value
);

/**
 * lf_hook_event_set_boolean:
 * @self: an #LfHookEvent
 * @key: the field name
 * @value: the value
 *
 * Sets a boolean field.
 */
void
lf_hook_event_set_boolean(
	LfHookEvent *self,
	const gchar *key,
	gboolean     value
);

/**
 * lf_hook_event_get_boolean:
 * @self: an #LfHookEvent
 * @key: the field name
 * @default_value: returned when the field is absent or not a boolean
 *
 * Returns: the value or @default_value
 */
gboolean
lf_hook_event_get_boolean(
	LfHookEvent *self,
	const gchar *key,
	gboolean     default_value
);

/**
 * lf_hook_event_set_object:
 * @self: an #LfHookEvent
 * @key: the field name
 * @object: (nullable) (type GObject.Object): the object; %NULL removes the field
 *
 * Sets an object field.  The event holds a reference.
 */
void
lf_hook_event_set_object(
	LfHookEvent *self,
	const gchar *key,
	gpointer     object
);

/**
 * lf_hook_event_list_object_keys:
 * @self: an #LfHookEvent
 *
 * The fields that hold objects (the gaps unit: the online client sends
 * an entity's or an item's facts with a rule, which a #GVariant of the
 * event cannot carry).
 *
 * Returns: (transfer full) (array zero-terminated=1): the field names,
 *   sorted
 */
gchar **
lf_hook_event_list_object_keys(LfHookEvent *self);

/**
 * lf_hook_event_get_object:
 * @self: an #LfHookEvent
 * @key: the field name
 *
 * Returns: (transfer none) (nullable) (type GObject.Object): the object
 */
gpointer
lf_hook_event_get_object(
	LfHookEvent *self,
	const gchar *key
);

/**
 * lf_hook_event_has_field:
 * @self: an #LfHookEvent
 * @key: the field name
 *
 * Returns: %TRUE when a field named @key is set
 */
gboolean
lf_hook_event_has_field(
	LfHookEvent *self,
	const gchar *key
);

/**
 * lf_hook_event_list_fields:
 * @self: an #LfHookEvent
 *
 * Returns: (transfer full) (array zero-terminated=1): the field names,
 *   sorted.  Free with g_strfreev().
 */
gchar **
lf_hook_event_list_fields(LfHookEvent *self);

/**
 * lf_hook_event_set_subject:
 * @self: an #LfHookEvent
 * @subject: (nullable) (type GObject.Object): the new subject
 *
 * Sets the subject of a transform hook: the asset being loaded.  A
 * transform handler replaces the asset by setting a new subject; the
 * next handler and finally the emitter see the replacement.
 */
void
lf_hook_event_set_subject(
	LfHookEvent *self,
	gpointer     subject
);

/**
 * lf_hook_event_get_subject:
 * @self: an #LfHookEvent
 *
 * Returns: (transfer none) (nullable) (type GObject.Object): the subject
 */
gpointer
lf_hook_event_get_subject(LfHookEvent *self);

/**
 * lf_hook_event_vote:
 * @self: an #LfHookEvent
 * @decision: the handler's vote
 *
 * Casts the current handler's vote on a decision hook.  Calling it on
 * other hook kinds has no effect on the outcome.
 */
void
lf_hook_event_vote(
	LfHookEvent    *self,
	LfHookDecision  decision
);

/**
 * lf_hook_event_get_decision:
 * @self: an #LfHookEvent
 *
 * After emission, the combined outcome of every vote: any deny wins,
 * otherwise any allow, otherwise %LF_HOOK_DECISION_NO_OPINION.
 *
 * Returns: the combined decision
 */
LfHookDecision
lf_hook_event_get_decision(LfHookEvent *self);

/**
 * lf_hook_event_to_variant:
 * @self: an #LfHookEvent
 *
 * Serializes the scalar fields into an "a{sv}" dictionary for script
 * bridges.  Object fields and the subject are omitted; the "hook" key
 * holds the hook point nick.
 *
 * Returns: (transfer full): a floating-free #GVariant of type a{sv}
 */
GVariant *
lf_hook_event_to_variant(LfHookEvent *self);

G_END_DECLS

#endif /* LF_HOOK_EVENT_H */
