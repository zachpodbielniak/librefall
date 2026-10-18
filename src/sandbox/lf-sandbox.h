/*
 * lf-sandbox.h - --sandbox: the game's and the server's sandbox policy
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Tooling lane.  librefall's policy on top of libregnum's LrgSandbox (Landlock,
 * seccomp, no_new_privs): which paths the game may read, the only two
 * places it may write (the save directory and the saved-variables
 * directories of the scripting runtime), no programs started, no network
 * unless online play needs it.  Applied after the mods are loaded (their
 * crispy C code is compiled before the lock) and before the window opens.
 * An optional bubblewrap layer re-executes the game inside bwrap first.
 * See docs/sandbox/sandbox.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SANDBOX_H
#define LF_SANDBOX_H

#include <glib-object.h>
#include <libregnum.h>

#include "lf-types.h"
#include "config/lf-config.h"
#include "online/lf-server.h"

G_BEGIN_DECLS

/**
 * LF_SANDBOX_OUTER_ENV:
 *
 * The environment variable a bubblewrap re-execution sets (to "bwrap"),
 * so the process inside does not wrap itself again.
 */
#define LF_SANDBOX_OUTER_ENV "LIBREFALL_SANDBOX_OUTER"

/**
 * LfSandboxBubblewrap:
 * @LF_SANDBOX_BUBBLEWRAP_NEVER: no outer layer (the in-process sandbox only)
 * @LF_SANDBOX_BUBBLEWRAP_AUTO: re-execute inside bubblewrap when `bwrap` is
 *   installed and works, else continue with the in-process sandbox
 * @LF_SANDBOX_BUBBLEWRAP_ALWAYS: re-execute inside bubblewrap; refuse to
 *   start without it
 *
 * `sandbox.bubblewrap`.  Nicks: "never", "auto", "always".
 */
typedef enum {
	LF_SANDBOX_BUBBLEWRAP_NEVER,
	LF_SANDBOX_BUBBLEWRAP_AUTO,
	LF_SANDBOX_BUBBLEWRAP_ALWAYS
} LfSandboxBubblewrap;

GType lf_sandbox_bubblewrap_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SANDBOX_BUBBLEWRAP (lf_sandbox_bubblewrap_get_type())

/**
 * lf_sandbox_get_saved_variables_dir:
 *
 * The root of the scripting runtime's saved variables for the active
 * profile: `$XDG_DATA_HOME/librefall/saved-variables` (the default
 * profile) or `.../librefall/profiles/NAME/saved-variables`.  One of the
 * two places a sandboxed game may write.
 *
 * Returns: (transfer full): the directory (not created)
 */
gchar *
lf_sandbox_get_saved_variables_dir(void);

/**
 * lf_sandbox_get_mod_saved_variables_dir:
 * @mod_id: a mod id (letters, digits, `.`, `_` and `-`)
 * @error: (nullable): return location for an error
 *
 * The directory where the mod @mod_id keeps its own files
 * (`<saved-variables>/mods/<mod_id>`), created (mode 0700) when missing.
 * Scripts reach it as `lf.mod.saved_variables_dir()`.
 *
 * Returns: (transfer full) (nullable): the directory, %NULL with
 *   %LF_ERROR_INVALID_DATA for an id that is not a plain name, or
 *   %LF_ERROR_IO when it cannot be created
 */
gchar *
lf_sandbox_get_mod_saved_variables_dir(
	const gchar  *mod_id,
	GError      **error
);

/**
 * lf_sandbox_get_addon_variables_dir:
 *
 * Where UI addons keep their account saved variables (M10:
 * `<profile config dir>/addons`); the sandbox leaves it writable.
 *
 * Returns: (transfer full): the directory
 */
gchar *
lf_sandbox_get_addon_variables_dir(void);

/**
 * lf_sandbox_new_game_policy: (skip)
 * @config: the configuration (saves.dir, the mod and data paths,
 *   sandbox.write-paths, sandbox.require-landlock)
 * @arena2: (nullable): the Daggerfall data directory (read-only)
 * @network: the network the game needs (%LRG_SANDBOX_NETWORK_NONE
 *   offline; online play: %LRG_SANDBOX_NETWORK_CLIENT)
 * @port: the server port allowed with %LRG_SANDBOX_NETWORK_CLIENT (0: any)
 *
 * Builds (does not apply) the game's sandbox: the system and data paths
 * read-only, the display, sound and session sockets, the GPU, sound and
 * input devices, and read-write only the save directory, the saved
 * variables, the addon variables, `/dev/shm` and `sandbox.write-paths`.
 * The writable directories are created when missing.
 *
 * Returns: (transfer full): the policy
 */
LrgSandbox *
lf_sandbox_new_game_policy(
	LfConfig          *config,
	const gchar       *arena2,
	LrgSandboxNetwork  network,
	guint16            port
);

/**
 * lf_sandbox_new_server_policy: (skip)
 * @port: the listen port (the only port the server may bind)
 * @state_dir: the server's state directory (its store, read-write)
 * @read_paths: (nullable) (array zero-terminated=1): extra read-only
 *   paths (the configuration, ARENA2, the server mods)
 * @require_landlock: fail without Landlock
 *
 * Builds the policy `librefall-server --sandbox` applies once its listen
 * socket is bound and its certificate, key and store are open: the
 * system read-only, @read_paths read-only, @state_dir read-write,
 * %LRG_SANDBOX_NETWORK_SERVER with only @port, no programs.
 *
 * Returns: (transfer full): the policy
 */
LrgSandbox *
lf_sandbox_new_server_policy(
	guint16              port,
	const gchar         *state_dir,
	const gchar * const *read_paths,
	gboolean             require_landlock
);

/**
 * lf_sandbox_new_server_policy_for: (skip)
 * @server: a started #LfServer (its listen port is bound, its store open)
 * @config_file: (nullable): the server's YAML configuration, kept
 *   readable
 * @require_landlock: fail without Landlock
 *
 * The policy of `librefall-server --sandbox` for @server (M16): the
 * listen port (lf_server_get_port()) is the only port it binds; the
 * directory of a SQLite store (the database, its journal and WAL) is the
 * only writable place, and for a PostgreSQL or in-memory store an empty
 * state directory ($XDG_STATE_HOME/librefall-server) stands in; the
 * configuration file and the server mods' directory (`mods-dir`) stay
 * readable; no programs.  See lf_sandbox_new_server_policy().
 *
 * Returns: (transfer full): the policy (not applied)
 */
LrgSandbox *
lf_sandbox_new_server_policy_for(
	LfServer    *server,
	const gchar *config_file,
	gboolean     require_landlock
);

/**
 * lf_sandbox_get_server_state_dir:
 * @server: an #LfServer
 *
 * Returns: (transfer full): the directory `librefall-server --sandbox`
 *   leaves writable for @server: a SQLite store's directory, else
 *   $XDG_STATE_HOME/librefall-server
 */
gchar *
lf_sandbox_get_server_state_dir(LfServer *server);

/**
 * lf_sandbox_apply: (skip)
 * @sandbox: a policy from lf_sandbox_new_game_policy() or
 *   lf_sandbox_new_server_policy()
 * @error: (nullable): return location for an error
 *
 * Applies @sandbox to the process (irreversible) and remembers that the
 * process is sandboxed (lf_sandbox_is_active()).
 *
 * Returns: %TRUE when the sandbox is in place; %FALSE with
 *   %LF_ERROR_UNSUPPORTED (no Landlock and sandbox.require-landlock, an
 *   unsupported platform) or %LF_ERROR_IO
 */
gboolean
lf_sandbox_apply(
	LrgSandbox  *sandbox,
	GError     **error
);

/**
 * lf_sandbox_is_active:
 *
 * Returns: whether this process applied the sandbox (`--sandbox`)
 */
gboolean
lf_sandbox_is_active(void);

/**
 * lf_sandbox_build_bwrap_argv: (skip)
 * @sandbox: the policy the process will apply inside
 * @bwrap: the bubblewrap program
 * @argv: (array zero-terminated=1): the command line to run inside
 *
 * The bubblewrap command line for the outer layer: libregnum's
 * lrg_sandbox_build_bwrap_argv() plus `--setenv LIBREFALL_SANDBOX_OUTER
 * bwrap`, so the process inside does not wrap itself again.
 *
 * Returns: (transfer full) (array zero-terminated=1): the command line
 */
gchar **
lf_sandbox_build_bwrap_argv(
	LrgSandbox          *sandbox,
	const gchar         *bwrap,
	const gchar * const *argv
);

G_END_DECLS

#endif /* LF_SANDBOX_H */
