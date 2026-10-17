/*
 * lf-dump-mw-kf.c - lf-dump: inspect a Morrowind KF animation
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One lf-dump subcommand; registered in tools/lf-dump.h (M9 U9.4).
 */

#include "lf-dump.h"

gint
lf_dump_cmd_mw_kf(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfMwNif) nif = NULL;
	g_autoptr(LfMwAnimation) anim = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *label = NULL;
	g_auto(GStrv) groups = NULL;
	guint i;

	bytes = lf_dump_mw_load(opts, path, &label);
	if (bytes == NULL)
		return LF_DUMP_EXIT_ERROR;
	nif = lf_mw_nif_new_from_bytes(bytes, label, &error);
	if (nif == NULL) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}
	anim = lf_mw_animation_new_from_nif(nif, &error);
	if (anim == NULL) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}

	g_print("%s: %s, %.3f .. %.3f s, %u tracks, %u text keys\n", label,
	        lf_mw_animation_is_sequence(anim) ? "KF sequence" : "NIF controllers",
	        (gdouble)lf_mw_animation_get_start_time(anim),
	        (gdouble)lf_mw_animation_get_stop_time(anim),
	        lf_mw_animation_get_track_count(anim), lf_mw_animation_get_text_key_count(anim));

	groups = lf_mw_animation_get_group_names(anim);
	for (i = 0; groups[i] != NULL; i++) {
		gfloat start = 0.0f;
		gfloat stop = 0.0f;

		if (lf_mw_animation_find_group(anim, groups[i], &start, &stop))
			g_print("  group %-20s %8.3f .. %8.3f s\n", groups[i], (gdouble)start, (gdouble)stop);
		else
			g_print("  group %-20s %8.3f .. (no stop)\n", groups[i], (gdouble)start);
	}
	for (i = 0; i < lf_mw_animation_get_track_count(anim); i++) {
		guint rot;
		guint trans;
		guint scale;

		lf_mw_animation_get_track_keys(anim, i, &rot, &trans, &scale);
		g_print("  track %-24s %4u rotation (%s), %4u translation, %4u scale keys\n",
		        lf_mw_animation_get_track_name(anim, i) != NULL ? lf_mw_animation_get_track_name(anim, i) : "",
		        rot, lf_enum_to_nick(LF_TYPE_MW_KEY_TYPE,
		                             (gint)lf_mw_animation_get_track_rotation_type(anim, i)),
		        trans, scale);
	}
	return LF_DUMP_EXIT_OK;
}
