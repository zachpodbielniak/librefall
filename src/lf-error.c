/*
 * lf-error.c - librefall error domain and version query
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "librefall.h"

G_DEFINE_QUARK(lf-error-quark, lf_error)

/*
 * lf_get_version:
 *
 * Returns the runtime version of the library.
 *
 * Returns: (transfer none): the version string
 */
const gchar *
lf_get_version(void)
{
	return LF_VERSION_STRING;
}
