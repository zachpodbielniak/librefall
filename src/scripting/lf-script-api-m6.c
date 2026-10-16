/*
 * lf-script-api-m6.c - helpers shared by the M6 script modules
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0); declared in lf-script-api-m6-private.h.  Not an
 * area module (no host function table).
 */

#include "librefall.h"
#include "scripting/lf-script-api-m6-private.h"

#include <math.h>

LfSession *
lf_script_m6_session(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	GError      **error
){
	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	return lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
}

gint
lf_script_m6_player_region(LfSession *session)
{
	LfWorld *world;
	LfLocation *location;

	world = lf_session_get_world(session);
	location = world != NULL ? lf_world_get_location(world) : NULL;
	return location != NULL ? (gint)lf_location_get_region_index(location) : -1;
}

gboolean
lf_script_m6_require_int(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	gint          *out,
	GError       **error
){
	gdouble number;

	if (!lf_script_require_number(name, args, index, &number, error))
		return FALSE;
	if (!isfinite(number) || number < (gdouble)G_MININT || number > (gdouble)G_MAXINT) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: argument %u out of range",
		            name, index + 1);
		return FALSE;
	}
	*out = (gint)number;
	return TRUE;
}
