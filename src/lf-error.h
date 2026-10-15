/*
 * lf-error.h - librefall error domain
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ERROR_H
#define LF_ERROR_H

#include <glib-object.h>

G_BEGIN_DECLS

/**
 * LF_ERROR:
 *
 * Error domain for librefall.  Errors in this domain carry an
 * #LfError code.
 */
#define LF_ERROR (lf_error_quark())

/**
 * LfError:
 * @LF_ERROR_FAILED: generic failure
 * @LF_ERROR_NOT_FOUND: a file, record or symbol does not exist
 * @LF_ERROR_INVALID_DATA: input data is malformed or truncated
 * @LF_ERROR_IO: reading or writing a file failed
 * @LF_ERROR_CONFIG: a configuration value is invalid
 * @LF_ERROR_COMPILE: compiling a C configuration or script failed
 * @LF_ERROR_INSTALL_NOT_FOUND: no Daggerfall installation was found
 * @LF_ERROR_INSTALL_INCOMPLETE: a Daggerfall installation lacks required files
 * @LF_ERROR_UNSUPPORTED: the operation or data variant is not supported
 * @LF_ERROR_NOT_IMPLEMENTED: the function is declared by a milestone
 *   contract but its implementation has not landed yet
 * @LF_ERROR_UNKNOWN_VERSION: a data file is not a version librefall
 *   knows (e.g. a FALL.EXE neither in the version table nor matched by
 *   the validated signature scan); librefall refuses to guess
 * @LF_ERROR_INCOMPATIBLE: a save game was written by an incompatible
 *   format version, or for different game data
 * @LF_ERROR_NOT_ALLOWED: the game refuses the request in its current state
 *   (resting with enemies nearby, a rest hook denied it)
 * @LF_ERROR_CANCELLED: the player cancelled the operation (character
 *   creation, a video)
 *
 * Error codes for the %LF_ERROR domain.
 */
typedef enum {
	LF_ERROR_FAILED,
	LF_ERROR_NOT_FOUND,
	LF_ERROR_INVALID_DATA,
	LF_ERROR_IO,
	LF_ERROR_CONFIG,
	LF_ERROR_COMPILE,
	LF_ERROR_INSTALL_NOT_FOUND,
	LF_ERROR_INSTALL_INCOMPLETE,
	LF_ERROR_UNSUPPORTED,
	LF_ERROR_NOT_IMPLEMENTED,
	LF_ERROR_UNKNOWN_VERSION,
	LF_ERROR_INCOMPATIBLE,
	LF_ERROR_NOT_ALLOWED,
	LF_ERROR_CANCELLED
} LfError;

/**
 * lf_error_quark:
 *
 * Returns: the #GQuark for the %LF_ERROR domain
 */
GQuark
lf_error_quark(void);

G_END_DECLS

#endif /* LF_ERROR_H */
