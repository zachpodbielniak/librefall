/*
 * lf-hook-event-private.h - LfHookEvent internals used by LfHookBus
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.
 */

#ifndef LF_HOOK_EVENT_PRIVATE_H
#define LF_HOOK_EVENT_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* clear the current handler's vote before it runs */
void
lf_hook_event_begin_handler(LfHookEvent *self);

/* read back the vote the handler cast (NO_OPINION if none) */
LfHookDecision
lf_hook_event_end_handler(LfHookEvent *self);

/* store the combined outcome once every handler has voted */
void
lf_hook_event_set_decision(
	LfHookEvent    *self,
	LfHookDecision  decision
);

/* borrow a field's stored value (string, gint64, gdouble, gboolean or
 * object), or NULL when absent; used by script bridges to copy fields
 * without knowing their type */
const GValue *
lf_hook_event_peek_field(
	LfHookEvent *self,
	const gchar *key
);

G_END_DECLS

#endif /* LF_HOOK_EVENT_PRIVATE_H */
