/*
 * lf-script-api-m6-private.h - helpers shared by the M6 script modules
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.  M6 contract (U6.0): the npc,
 * talk, society, economy and crime modules (lf-script-api-<area>.c)
 * share the session lookup and the player's region.
 */

#ifndef LF_SCRIPT_API_M6_PRIVATE_H
#define LF_SCRIPT_API_M6_PRIVATE_H

#include "scripting/lf-script-api-private.h"

G_BEGIN_DECLS

/* the session after an arity check, or NULL with @error set */
G_GNUC_INTERNAL LfSession *
lf_script_m6_session(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	GError      **error
);

/* the region of the player's location, -1 in the wilderness */
G_GNUC_INTERNAL gint
lf_script_m6_player_region(LfSession *session);

/* a whole number argument */
G_GNUC_INTERNAL gboolean
lf_script_m6_require_int(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	gint          *out,
	GError       **error
);

G_END_DECLS

#endif /* LF_SCRIPT_API_M6_PRIVATE_H */
