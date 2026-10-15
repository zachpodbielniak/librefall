/*
 * lf-tables.h - provenance-tagged numeric tables (data/tables/NAME.yaml)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0), implemented by U3.2 (rules).  The build embeds
 * every data/tables/NAME.yaml into the library (rules.mk); see
 * docs/rules/tables.org for the file format.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_TABLES_H
#define LF_TABLES_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

#define LF_TYPE_TABLES (lf_tables_get_type())

G_DECLARE_FINAL_TYPE(LfTables, lf_tables, LF, TABLES, GObject)

/**
 * LfTables:
 *
 * Small numeric tables gameplay rules need but no Daggerfall file
 * holds in a readable form (enemy statistics, loot chances, item group
 * layout, known FALL.EXE versions).  Each table is one YAML file:
 *
 * |[
 * provenance:
 *   source: "Daggerfall Unity EnemyBasics.cs (MobileEnemy table)"
 *   license: "MIT, Copyright (c) Daggerfall Workshop"
 *   notes: "numbers only; names come from MONSTER.BSA"
 * data:
 *   ...
 * ]|
 *
 * `provenance.source` and `provenance.license` are mandatory; a table
 * without them, or holding prose taken from the game, is rejected in
 * review and by the loader (no Bethesda text in the repository).  The
 * table's name is its file name without `.yaml` ("enemies").
 *
 * YAML maps to #GVariant: mappings become `a{sv}`, sequences `av`,
 * integers `x`, floats `d`, booleans `b`, strings `s`, null `mv`.
 * Plain scalars are typed by the YAML 1.2 core schema; quoted and block
 * scalars are always strings (quote "12" to keep it text).  Strings
 * inside `data` are identifiers: one line, at most 80 bytes.  Mapping
 * keys are unique and never contain '/', the lookup path separator.
 */

/**
 * lf_tables_new:
 *
 * Returns: (transfer full): an empty set of tables
 */
LfTables *
lf_tables_new(void);

/**
 * lf_tables_new_builtin:
 * @error: return location for a #GError
 *
 * Every table compiled into the library from data/tables/.
 *
 * Returns: (transfer full) (nullable): the tables, or %NULL with
 *   %LF_ERROR_INVALID_DATA (a broken table is a build defect)
 */
LfTables *
lf_tables_new_builtin(GError **error);

/**
 * lf_tables_get_default:
 *
 * The built-in tables, loaded once for the process.  A broken built-in
 * table is a programming error (critical) and yields an empty set.
 *
 * Returns: (transfer none): the shared built-in tables
 */
LfTables *
lf_tables_get_default(void);

/**
 * lf_tables_load_data:
 * @self: an #LfTables
 * @name: the table name
 * @yaml: the YAML text
 * @error: return location for a #GError
 *
 * Adds or replaces one table.  Nothing changes on failure.
 *
 * Returns: %TRUE on success; %LF_ERROR_INVALID_DATA for bad YAML or a
 *   missing provenance
 */
gboolean
lf_tables_load_data(
	LfTables     *self,
	const gchar  *name,
	const gchar  *yaml,
	GError      **error
);

/**
 * lf_tables_load_directory:
 * @self: an #LfTables
 * @path: a directory of `*.yaml` tables (mods, tests)
 * @error: return location for a #GError
 *
 * Adds or replaces every table of @path; all files are validated before
 * any is applied.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_tables_load_directory(
	LfTables     *self,
	const gchar  *path,
	GError      **error
);

/**
 * lf_tables_has_table:
 * @self: an #LfTables
 * @name: a table name
 *
 * Returns: %TRUE when the table exists
 */
gboolean
lf_tables_has_table(
	LfTables    *self,
	const gchar *name
);

/**
 * lf_tables_get_names:
 * @self: an #LfTables
 *
 * Returns: (transfer full) (array zero-terminated=1): sorted table names
 */
gchar **
lf_tables_get_names(LfTables *self);

/**
 * lf_tables_get_provenance:
 * @self: an #LfTables
 * @name: a table name
 *
 * Returns: (transfer none) (nullable): `provenance.source`, or %NULL
 *   for an unknown table
 */
const gchar *
lf_tables_get_provenance(
	LfTables    *self,
	const gchar *name
);

/**
 * lf_tables_get_data:
 * @self: an #LfTables
 * @name: a table name
 *
 * Returns: (transfer none) (nullable): the table's `data` node, or %NULL
 */
GVariant *
lf_tables_get_data(
	LfTables    *self,
	const gchar *name
);

/**
 * lf_tables_lookup:
 * @self: an #LfTables
 * @name: a table name
 * @path: a '/'-separated path below `data`; mapping keys by name,
 *   sequence elements by decimal index ("enemies/0/min-damage")
 *
 * Returns: (transfer full) (nullable): the node, or %NULL when any part
 *   of the path is missing
 */
GVariant *
lf_tables_lookup(
	LfTables    *self,
	const gchar *name,
	const gchar *path
);

/**
 * lf_tables_lookup_int:
 * @self: an #LfTables
 * @name: a table name
 * @path: a path as for lf_tables_lookup()
 * @out_value: (out): the integer
 *
 * Returns: %TRUE when the node exists and is an integer
 */
gboolean
lf_tables_lookup_int(
	LfTables    *self,
	const gchar *name,
	const gchar *path,
	gint64      *out_value
);

/**
 * lf_tables_lookup_double:
 * @self: an #LfTables
 * @name: a table name
 * @path: a path as for lf_tables_lookup()
 * @out_value: (out): the number (integers convert)
 *
 * Returns: %TRUE when the node exists and is a number
 */
gboolean
lf_tables_lookup_double(
	LfTables    *self,
	const gchar *name,
	const gchar *path,
	gdouble     *out_value
);

/**
 * lf_tables_lookup_string:
 * @self: an #LfTables
 * @name: a table name
 * @path: a path as for lf_tables_lookup()
 *
 * Returns: (transfer full) (nullable): the string, or %NULL
 */
gchar *
lf_tables_lookup_string(
	LfTables    *self,
	const gchar *name,
	const gchar *path
);

G_END_DECLS

#endif /* LF_TABLES_H */
