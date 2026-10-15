/*
 * lf-config-compiler-private.h - crispy compile helpers shared in-library
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.
 */

#ifndef LF_CONFIG_COMPILER_PRIVATE_H
#define LF_CONFIG_COMPILER_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/*
 * Compiler flags that let runtime-compiled C (the C configuration, crispy
 * mods) include <librefall/librefall.h>: pkg-config's librefall-1 when
 * installed, otherwise the development tree.  Free with g_free().
 */
gchar *
lf_config_compiler_get_include_flags(void);

G_END_DECLS

#endif /* LF_CONFIG_COMPILER_PRIVATE_H */
