/*
 * lf-install.h - a candidate Daggerfall installation
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_INSTALL_H
#define LF_INSTALL_H

#include <glib-object.h>
#include "lf-types.h"
#include "lf-enums.h"

G_BEGIN_DECLS

#define LF_TYPE_INSTALL (lf_install_get_type())

/**
 * LfInstall:
 *
 * One candidate Daggerfall installation: where it came from, the path
 * that was examined, the ARENA2 directory found below it, and whether
 * that directory holds every file librefall needs.
 *
 * A reference-counted boxed type; copies share the same data.
 */

GType
lf_install_get_type(void) G_GNUC_CONST;

/**
 * lf_install_new:
 * @source: where the candidate came from
 * @path: the path to examine (install root, DAGGER or ARENA2)
 * @detail: (nullable): human-readable origin, e.g. the Steam library
 *
 * Examines @path immediately: descends known layouts
 * (`ARENA2`, `DAGGER/ARENA2`, `DF/DAGGER/ARENA2`) with case-insensitive
 * names and validates the ARENA2 directory it finds.
 *
 * Returns: (transfer full): a new #LfInstall
 */
LfInstall *
lf_install_new(
	LfInstallSource  source,
	const gchar     *path,
	const gchar     *detail
);

/**
 * lf_install_ref:
 * @self: an #LfInstall
 *
 * Returns: (transfer full): @self with an added reference
 */
LfInstall *
lf_install_ref(LfInstall *self);

/**
 * lf_install_unref:
 * @self: an #LfInstall
 *
 * Drops a reference; frees @self when it was the last.
 */
void
lf_install_unref(LfInstall *self);

/**
 * lf_install_get_source:
 * @self: an #LfInstall
 *
 * Returns: where the candidate came from
 */
LfInstallSource
lf_install_get_source(LfInstall *self);

/**
 * lf_install_get_path:
 * @self: an #LfInstall
 *
 * Returns: (transfer none): the examined path
 */
const gchar *
lf_install_get_path(LfInstall *self);

/**
 * lf_install_get_detail:
 * @self: an #LfInstall
 *
 * Returns: (transfer none) (nullable): the human-readable origin
 */
const gchar *
lf_install_get_detail(LfInstall *self);

/**
 * lf_install_get_arena2_path:
 * @self: an #LfInstall
 *
 * Returns: (transfer none) (nullable): the ARENA2 directory, or %NULL
 *   when none was found
 */
const gchar *
lf_install_get_arena2_path(LfInstall *self);

/**
 * lf_install_get_status:
 * @self: an #LfInstall
 *
 * Returns: the validation result
 */
LfInstallStatus
lf_install_get_status(LfInstall *self);

/**
 * lf_install_get_missing:
 * @self: an #LfInstall
 *
 * Returns: (transfer none) (array zero-terminated=1): descriptions of
 *   missing required files; empty unless the status is
 *   %LF_INSTALL_STATUS_INCOMPLETE
 */
const gchar * const *
lf_install_get_missing(LfInstall *self);

/**
 * lf_install_is_valid:
 * @self: an #LfInstall
 *
 * Returns: %TRUE when the status is %LF_INSTALL_STATUS_VALID
 */
gboolean
lf_install_is_valid(LfInstall *self);

/**
 * lf_install_describe:
 * @self: an #LfInstall
 *
 * Returns: (transfer full): a one-line summary such as
 *   "steam: valid  /home/me/.local/share/Steam/.../ARENA2"
 */
gchar *
lf_install_describe(LfInstall *self);

/**
 * lf_install_find_arena2:
 * @path: an install root, DAGGER directory or ARENA2 directory
 *
 * Returns: (transfer full) (nullable): the ARENA2 directory at or below
 *   @path, or %NULL.  A directory counts as ARENA2 when it contains any
 *   of ARCH3D.BSA, BLOCKS.BSA or MAPS.BSA.
 */
gchar *
lf_install_find_arena2(const gchar *path);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfInstall, lf_install_unref)

G_END_DECLS

#endif /* LF_INSTALL_H */
