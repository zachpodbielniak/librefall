/*
 * lf-society-private.h - helpers shared by the society and building code (U6.2)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.  The factions, guilds, the guild
 * window and the building directory share:
 *
 * - typed lookups into data/tables/guilds.yaml and buildings.yaml;
 * - the FALL.EXE name pool (LfSocietyNamePool): the run of
 *   NUL-terminated strings of the user's FALL.EXE that holds the
 *   building name words, rank titles and deity descriptions, found by a
 *   length fingerprint and read by ordinal (buildings.yaml name-pool);
 * - the classic holiday calendar (FormulaHelper.GetHolidayId);
 * - TEXT.RSC records as message lines with a macro context (the guild
 *   messages), cached per session.
 *
 * Daggerfall Unity (MIT License, Copyright (C) 2009-2023 Daggerfall
 * Workshop) is the reference for every rule; see docs/society/.
 */

#ifndef LF_SOCIETY_PRIVATE_H
#define LF_SOCIETY_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* --- tables --- */

/* an integer of a built-in table (@tables NULL: the default set), @fallback when absent */
G_GNUC_INTERNAL gint
lf_society_table_int(
	LfTables    *tables,
	const gchar *table,
	const gchar *path,
	gint         fallback
);

/* a boolean of a built-in table, @fallback when absent */
G_GNUC_INTERNAL gboolean
lf_society_table_bool(
	LfTables    *tables,
	const gchar *table,
	const gchar *path,
	gboolean     fallback
);

/* an integer sequence of a table (gint elements); empty when absent */
G_GNUC_INTERNAL GArray *
lf_society_table_ints(
	LfTables    *tables,
	const gchar *table,
	const gchar *path
);

/* a sequence of LfSkill nicks (LfSkill elements); unknown nicks are skipped */
G_GNUC_INTERNAL GArray *
lf_society_table_skills(
	LfTables    *tables,
	const gchar *table,
	const gchar *path
);

/* the node at @path (transfer full), NULL when absent */
G_GNUC_INTERNAL GVariant *
lf_society_table_node(
	LfTables    *tables,
	const gchar *table,
	const gchar *path
);

/* an integer member of an a{sv} node, @fallback when absent */
G_GNUC_INTERNAL gint
lf_society_variant_int(
	GVariant    *dict,
	const gchar *key,
	gint         fallback
);

/* a string member of an a{sv} node (transfer none), NULL when absent */
G_GNUC_INTERNAL const gchar *
lf_society_variant_string(
	GVariant    *dict,
	const gchar *key
);

/* --- the FALL.EXE name pool --- */

typedef struct _LfSocietyNamePool LfSocietyNamePool;

/*
 * lf_society_name_pool_new:
 * Finds the pool of @exe (a whole FALL.EXE) with buildings.yaml's
 * fingerprint, picks the first variant whose checks hold and reads its
 * name lists.  Returns NULL (and logs at debug level) when no run or
 * no variant matches; the callers then name things by type.
 */
G_GNUC_INTERNAL LfSocietyNamePool *
lf_society_name_pool_new(
	GBytes   *exe,
	LfTables *tables
);

/* lf_society_name_pool_new() on the FALL.EXE of @vfs (lf_items_file_find()), NULL without one */
G_GNUC_INTERNAL LfSocietyNamePool *
lf_society_name_pool_new_for_vfs(
	LfVfs    *vfs,
	LfTables *tables
);

G_GNUC_INTERNAL LfSocietyNamePool *
lf_society_name_pool_ref(LfSocietyNamePool *pool);

G_GNUC_INTERNAL void
lf_society_name_pool_unref(LfSocietyNamePool *pool);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfSocietyNamePool, lf_society_name_pool_unref)

/* the matched variant's name ("1.07.213") */
G_GNUC_INTERNAL const gchar *
lf_society_name_pool_get_variant(LfSocietyNamePool *pool);

/* the string at @ordinal (transfer none), NULL outside the read range */
G_GNUC_INTERNAL const gchar *
lf_society_name_pool_get(
	LfSocietyNamePool *pool,
	gint               ordinal
);

/* a name list of the variant ("taverns-a"), borrowed strings; NULL when unknown */
G_GNUC_INTERNAL GPtrArray *
lf_society_name_pool_get_list(
	LfSocietyNamePool *pool,
	const gchar       *list
);

/* --- the calendar --- */

/*
 * lf_society_holiday_id:
 * FormulaHelper.GetHolidayId: the DFLocation.Holidays value (1 .. 53)
 * celebrated on the classic minute @minutes by region @region (0-based),
 * 0 for an ordinary day.
 */
G_GNUC_INTERNAL gint
lf_society_holiday_id(
	guint32 minutes,
	gint    region
);

/* a holiday id of buildings.yaml's holidays ("suns-rest"), -1 when unknown */
G_GNUC_INTERNAL gint
lf_society_holiday_named(const gchar *name);

/* the player's current region index (the world's location), -1 without one */
G_GNUC_INTERNAL gint
lf_society_current_region(LfSession *session);

/* --- TEXT.RSC messages --- */

/* the session's TEXT.RSC (cached on the session), NULL without one */
G_GNUC_INTERNAL LfTextRsc *
lf_society_text_rsc(LfSession *session);

/*
 * lf_society_text_lines:
 * TEXT.RSC record @id as message lines: one subrecord (a random one of
 * the alternatives when @random_variant, drawn from the session's
 * random source; else the first), "<ce>" before centred lines, every
 * macro of @context replaced, then the session's macros (lf_macros_*).
 * NULL when the session has no TEXT.RSC or the record is missing.
 */
G_GNUC_INTERNAL gchar **
lf_society_text_lines(
	LfSession      *session,
	guint           id,
	gboolean        random_variant,
	LfMacroContext *context
);

/* lf_society_text_lines() or, without the record, the single line @fallback */
G_GNUC_INTERNAL gchar **
lf_society_text_or(
	LfSession      *session,
	guint           id,
	gboolean        random_variant,
	LfMacroContext *context,
	const gchar    *fallback
);

/* posts every line of @lines (without "<ce>") to the HUD through the session */
G_GNUC_INTERNAL void
lf_society_post_lines(
	LfSession          *session,
	const gchar *const *lines
);

/* replaces the macros @context knows ("%a", "%god"); others stay */
G_GNUC_INTERNAL gchar *
lf_society_expand_known(
	const gchar    *text,
	LfMacroContext *context
);

/* --- the player --- */

/* the permanent value of a skill (live value minus the effects' modifier) */
G_GNUC_INTERNAL gint
lf_society_permanent_skill(
	LfEntity *entity,
	LfSkill   skill
);

/* the classic minute of the session's clock, 0 without one */
G_GNUC_INTERNAL guint32
lf_society_classic_now(LfSession *session);

G_END_DECLS

#endif /* LF_SOCIETY_PRIVATE_H */
