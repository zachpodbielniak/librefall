/*
 * lf-activities-private.h - internals shared by src/activities
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.  M13 unit U13.9: the table
 * helpers over the built-in LfTables (GVariant a{sv} / av as
 * docs/rules/tables.org describes), the seeded mixing every roll uses,
 * and the hooks of the activities into the game window and the UI.
 */

#ifndef LF_ACTIVITIES_PRIVATE_H
#define LF_ACTIVITIES_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* the `data` node of a built-in table (transfer none, nullable) */
G_GNUC_INTERNAL GVariant *
lf_activities_table_data(const gchar *name);

/* a member of a mapping, unwrapped from its v boxes (transfer full, nullable) */
G_GNUC_INTERNAL GVariant *
lf_activities_table_member(
	GVariant    *mapping,
	const gchar *key
);

/* an integer member, @fallback when missing or not a number */
G_GNUC_INTERNAL gint64
lf_activities_table_int(
	GVariant    *mapping,
	const gchar *key,
	gint64       fallback
);

/* element @i of a sequence (transfer full, nullable) */
G_GNUC_INTERNAL GVariant *
lf_activities_table_element(
	GVariant *sequence,
	gsize     i
);

/* elements of a sequence, 0 for anything else */
G_GNUC_INTERNAL gsize
lf_activities_table_length(GVariant *sequence);

/* the strings of a sequence (transfer full, never NULL) */
G_GNUC_INTERNAL gchar **
lf_activities_table_strv(GVariant *sequence);

/* three values mixed into one seed (splitmix64 finaliser, chained) */
G_GNUC_INTERNAL guint64
lf_activities_mix(
	guint64 a,
	guint64 b,
	guint64 c
);

/* one string of @list, "" for an empty one (transfer none) */
G_GNUC_INTERNAL const gchar *
lf_activities_pick(
	gchar    **list,
	LfRandom  *random
);

/* a name from the epitaph table's own parts; with @surname "First Surname" */
G_GNUC_INTERNAL gchar *
lf_activities_invented_name(
	LfRandom *random,
	gboolean  surname
);

/* the save section of the activities */
#define LF_ACTIVITIES_HOOK_OWNER "activities"

G_END_DECLS

#endif /* LF_ACTIVITIES_PRIVATE_H */
