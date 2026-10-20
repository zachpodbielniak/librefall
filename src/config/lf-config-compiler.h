/*
 * lf-config-compiler.h - compile and load the C configuration
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_CONFIG_COMPILER_H
#define LF_CONFIG_COMPILER_H

#include <glib-object.h>
#include <gmodule.h>    /* G_MODULE_EXPORT for C configurations */
#include "lf-types.h"

G_BEGIN_DECLS

#define LF_TYPE_CONFIG_COMPILER (lf_config_compiler_get_type())

G_DECLARE_FINAL_TYPE(LfConfigCompiler, lf_config_compiler, LF, CONFIG_COMPILER, GObject)

/**
 * LF_CONFIG_INIT_SYMBOL:
 *
 * Name of the entry point a C configuration must export:
 *
 * |[<!-- language="C" -->
 * G_MODULE_EXPORT gboolean
 * lf_config_init(LfConfig *config, LfHookBus *hooks);
 * ]|
 */
#define LF_CONFIG_INIT_SYMBOL "lf_config_init"

/**
 * LF_CONFIG_OWNER:
 *
 * Owner tag given to hook handlers the C configuration connects, so a
 * failed configuration can be rolled back with
 * lf_hook_bus_disconnect_owner().
 */
#define LF_CONFIG_OWNER "c-config"

/**
 * LfConfigCompiler:
 *
 * Compiles a user-written C configuration (`config.c`) to a shared
 * object with crispy and runs its `lf_config_init()` entry point.
 *
 * Compiled objects are cached in `$XDG_CACHE_HOME/librefall/config`
 * keyed by a SHA256 of the source, the compiler version and the flags,
 * so unchanged configurations load without invoking gcc.  A
 * `#define CRISPY_PARAMS "..."` line in the source adds compiler flags;
 * it is shell-expanded, so `$(pkg-config --cflags --libs foo)` works.
 *
 * The C configuration is trusted local code running with the
 * process's privileges; never load one from an untrusted source.
 */

/**
 * lf_config_compiler_new:
 * @error: return location for a #GError
 *
 * Probes gcc via crispy.
 *
 * Returns: (transfer full) (nullable): a compiler, or %NULL when gcc
 *   is unavailable
 */
LfConfigCompiler *
lf_config_compiler_new(GError **error);

/**
 * lf_config_compiler_find_source:
 * @explicit_path: (nullable): a path given with `--c-config`
 *
 * Search order: @explicit_path (a leading ~/ is the home directory),
 * `$XDG_CONFIG_HOME/librefall/config.c`,
 * `SYSCONFDIR/librefall/config.c`, `DATADIR/librefall/config.c`, then
 * `data/config.c` in the source tree (development builds).
 *
 * Returns: (transfer full) (nullable): the first existing file, or %NULL
 */
gchar *
lf_config_compiler_find_source(const gchar *explicit_path);

/**
 * lf_config_compiler_compile:
 * @self: an #LfConfigCompiler
 * @source_path: the C configuration source
 * @force: recompile even when a cached object is valid
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the path of the compiled shared
 *   object, or %NULL with @error set (%LF_ERROR_COMPILE carries gcc's
 *   diagnostics)
 */
gchar *
lf_config_compiler_compile(
	LfConfigCompiler  *self,
	const gchar       *source_path,
	gboolean           force,
	GError           **error
);

/**
 * lf_config_compiler_load:
 * @self: an #LfConfigCompiler
 * @so_path: a shared object from lf_config_compiler_compile()
 * @config: the configuration to customize
 * @hooks: the hook bus to register handlers on
 * @error: return location for a #GError
 *
 * Opens the object, makes it resident (it may register types and
 * callbacks that must outlive any handle) and calls
 * `lf_config_init(config, hooks)`.  If the entry point is missing or
 * returns %FALSE, @config is restored to its previous state and every
 * handler the configuration connected is removed.
 *
 * Returns: %TRUE when the configuration applied
 */
gboolean
lf_config_compiler_load(
	LfConfigCompiler  *self,
	const gchar       *so_path,
	LfConfig          *config,
	LfHookBus         *hooks,
	GError           **error
);

G_END_DECLS

#endif /* LF_CONFIG_COMPILER_H */
