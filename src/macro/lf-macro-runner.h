/*
 * lf-macro-runner.h - running macros and script tasks in a session
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.3.  The session's runner of macros (World of Warcraft
 * style, see #LfMacroProgram) and of every script task: it owns the
 * session's #LrgScriptScheduler, which runs macros and the coroutines
 * any script starts with `lf.spawn()` a little each frame on a time and
 * instruction budget (`macros.frame-budget-ms`,
 * `macros.instruction-budget`), so a loop never takes the main thread.
 * It owns the macro runtimes (a Lua context with the JIT off, created
 * on first use; Python, PyGObject, Gjs and crispy C ones when a macro
 * names them), the slash commands (built in, and registered by mods
 * through `lf.slash.register`), the macro target, the modifier keys the
 * conditions see, and the book of macros (#LfUserMacroBook) with the
 * account's macros file.  Any key the player presses (a bound action
 * other than the modifiers) and `/stop` cancel running macros.  Object
 * data of the session (lf_macro_runner_attach()); the character's
 * macros are its save section "macros".  See docs/ui/macros.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MACRO_RUNNER_H
#define LF_MACRO_RUNNER_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"
#include "entity/lf-entity.h"
#include "macro/lf-user-macro.h"
#include "macro/lf-macro-program.h"

G_BEGIN_DECLS

/**
 * LF_MACRO_RUNNER_OWNER:
 *
 * The owner tag of macro tasks and of the hook handlers macro code
 * connects.
 */
#define LF_MACRO_RUNNER_OWNER "macros"

/**
 * LF_MACRO_RUNNER_MAX_DEPTH:
 *
 * How deep `/macro` may nest macros.
 */
#define LF_MACRO_RUNNER_MAX_DEPTH (4)

/**
 * LF_MACRO_RUNNER_LINES_PER_FRAME:
 *
 * Command lines one macro runs per frame at most (the rest the next
 * frame), so a long macro never holds a frame.
 */
#define LF_MACRO_RUNNER_LINES_PER_FRAME (32)

/**
 * LF_MACRO_RUNNER_TARGET_RANGE:
 *
 * Metres within which `/target` and `/targetenemy` look for a foe.
 */
#define LF_MACRO_RUNNER_TARGET_RANGE (25.0)

#define LF_TYPE_MACRO_RUNNER (lf_macro_runner_get_type())

G_DECLARE_FINAL_TYPE(LfMacroRunner, lf_macro_runner, LF, MACRO_RUNNER, GObject)

/**
 * LfSlashCommandFunc:
 * @runner: the runner
 * @command: the command's name, lower case, without the slash
 * @argument: the chosen alternative's argument ("" for none)
 * @user_data: (closure): the data given at registration
 * @error: return location for a #GError
 *
 * A slash command.  It may start tasks of its own; the macro goes on
 * with its next line when it returns.
 *
 * Returns: %FALSE with @error set when it failed (the macro stops)
 */
typedef gboolean (*LfSlashCommandFunc)(LfMacroRunner  *runner,
                                       const gchar    *command,
                                       const gchar    *argument,
                                       gpointer        user_data,
                                       GError        **error);

/**
 * lf_macro_runner_attach:
 * @session: a session
 *
 * Creates the session's runner (once): its scheduler, the book, the
 * save section "macros", the account's macros from the configuration
 * directory, the input hook that cancels macros, and the per-frame
 * update on %LF_HOOK_PRE_UPDATE.
 *
 * Returns: (transfer none): the runner
 */
LfMacroRunner *
lf_macro_runner_attach(LfSession *session);

/**
 * lf_macro_runner_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): the runner lf_macro_runner_attach()
 *   made
 */
LfMacroRunner *
lf_macro_runner_get_for_session(LfSession *session);

/**
 * lf_macro_runner_get_session:
 * @self: an #LfMacroRunner
 *
 * Returns: (transfer none) (nullable): the session
 */
LfSession *
lf_macro_runner_get_session(LfMacroRunner *self);

/**
 * lf_macro_runner_get_scheduler:
 * @self: an #LfMacroRunner
 *
 * Returns: (transfer none) (type GObject.Object): the session's
 *   #LrgScriptScheduler
 */
gpointer
lf_macro_runner_get_scheduler(LfMacroRunner *self);

/**
 * lf_macro_runner_should_yield:
 * @self: an #LfMacroRunner
 *
 * G7: the cooperative interrupt point of the runtimes the scheduler
 * cannot suspend.  Lua and Python /run code is preempted by the frame
 * budget; Gjs and crispy C code runs to its end at once (SpiderMonkey
 * and compiled C have no suspend point librefall can reach, see
 * docs/ui/macros.org).  While such code runs, this turns %TRUE once the
 * frame's budget (macros.frame-budget-ms) is spent, so a loop that asks
 * can end or hand the rest of its work to an lf.spawn() step task.
 * Script code asks through lf.macro.should_yield(); crispy C may call
 * this directly.
 *
 * Returns: %TRUE when the code running at once should give the frame back
 */
gboolean
lf_macro_runner_should_yield(LfMacroRunner *self);

/**
 * lf_macro_runner_get_book:
 * @self: an #LfMacroRunner
 *
 * Returns: (transfer none): the macros
 */
LfUserMacroBook *
lf_macro_runner_get_book(LfMacroRunner *self);

/**
 * lf_macro_runner_update:
 * @self: an #LfMacroRunner
 * @delta: seconds of this frame
 *
 * One frame of every task (the session's pre-update does it).
 */
void
lf_macro_runner_update(
	LfMacroRunner *self,
	gdouble        delta
);

/* --- running --- */

/**
 * lf_macro_runner_run:
 * @self: an #LfMacroRunner
 * @macro: a macro id or name
 * @error: return location for a #GError
 *
 * Starts a macro as a task (it runs from the next frame).  A body that
 * does not parse is refused.
 *
 * Returns: the task's id, 0 with %LF_ERROR_NOT_FOUND or
 *   %LF_ERROR_INVALID_DATA
 */
guint
lf_macro_runner_run(
	LfMacroRunner  *self,
	const gchar    *macro,
	GError        **error
);

/**
 * lf_macro_runner_run_text:
 * @self: an #LfMacroRunner
 * @name: a name for logs and the macro-finished hook
 * @body: a macro body
 * @runtime: (nullable): the runtime of its `/run` lines (%NULL: a
 *   `#runtime` directive, else Lua)
 * @error: return location for a #GError
 *
 * Starts a body that is no saved macro (a typed command, a script's).
 *
 * Returns: the task's id, 0 with %LF_ERROR_INVALID_DATA
 */
guint
lf_macro_runner_run_text(
	LfMacroRunner  *self,
	const gchar    *name,
	const gchar    *body,
	const gchar    *runtime,
	GError        **error
);

/**
 * lf_macro_runner_is_running:
 * @self: an #LfMacroRunner
 * @macro: a macro id
 *
 * Returns: %TRUE while a run of the macro is not done
 */
gboolean
lf_macro_runner_is_running(
	LfMacroRunner *self,
	const gchar   *macro
);

/**
 * lf_macro_runner_get_running_count:
 * @self: an #LfMacroRunner
 *
 * Returns: macro runs and their `/run` tasks not done
 */
guint
lf_macro_runner_get_running_count(LfMacroRunner *self);

/**
 * lf_macro_runner_stop:
 * @self: an #LfMacroRunner
 * @macro: (nullable): a macro id, %NULL for every macro
 *
 * `/stop`: cancels the runs (each gets its grace frame, so
 * `while not lf.cancelled()` loops end cleanly) and their `/run` tasks.
 *
 * Returns: the tasks cancelled
 */
guint
lf_macro_runner_stop(
	LfMacroRunner *self,
	const gchar   *macro
);

/**
 * lf_macro_runner_cancel_on_input:
 * @self: an #LfMacroRunner
 * @action: the input action pressed
 *
 * What a key press does to running macros: every run stops, unless
 * @action is a modifier ("run", "sneak", "slide": Shift, Control, Alt
 * by default) or the action bar key of a slot holding a running macro
 * (the slot itself toggles it).  The runner calls it for every pressed
 * %LF_HOOK_INPUT_ACTION.
 *
 * Returns: the tasks cancelled
 */
guint
lf_macro_runner_cancel_on_input(
	LfMacroRunner *self,
	const gchar   *action
);

/**
 * lf_macro_runner_execute:
 * @self: an #LfMacroRunner
 * @line: one command line ("/say hello", "/cast [combat] Fireball")
 * @error: return location for a #GError
 *
 * Runs one line now (a typed command): its conditions are checked, the
 * command runs; a `/run` line starts a task.
 *
 * Returns: %TRUE when the command ran (or no alternative applied)
 */
gboolean
lf_macro_runner_execute(
	LfMacroRunner  *self,
	const gchar    *line,
	GError        **error
);

/* --- what conditions see --- */

/**
 * lf_macro_runner_set_modifiers:
 * @self: an #LfMacroRunner
 * @modifiers: %LF_MACRO_MOD_SHIFT | %LF_MACRO_MOD_CTRL | %LF_MACRO_MOD_ALT
 *
 * The modifier keys held (the game sets them every frame).
 */
void
lf_macro_runner_set_modifiers(
	LfMacroRunner *self,
	guint          modifiers
);

/**
 * lf_macro_runner_get_modifiers:
 * @self: an #LfMacroRunner
 *
 * Returns: the modifier keys held
 */
guint
lf_macro_runner_get_modifiers(LfMacroRunner *self);

/**
 * lf_macro_runner_get_state:
 * @self: an #LfMacroRunner
 * @out_state: (out caller-allocates): the conditions' view now
 *
 * Combat (a living hostile foe within 25 m), the modifiers, indoors,
 * dungeon, swimming, sneaking, riding, casting, the player's death and
 * the target's; the group's fields from the provider of
 * lf_macro_runner_set_units() (M16).
 */
void
lf_macro_runner_get_state(
	LfMacroRunner *self,
	LfMacroState  *out_state
);

/**
 * lf_macro_runner_get_target:
 * @self: an #LfMacroRunner
 *
 * Returns: (transfer none) (nullable): the macro target (`/target`)
 */
LfEntity *
lf_macro_runner_get_target(LfMacroRunner *self);

/**
 * lf_macro_runner_set_target:
 * @self: an #LfMacroRunner
 * @target: (nullable): the new target
 */
void
lf_macro_runner_set_target(
	LfMacroRunner *self,
	LfEntity      *target
);

/**
 * LfMacroStateFunc:
 * @state: (inout): the conditions' view, filled by the runner so far
 * @user_data: (closure): the data given with the function
 *
 * Adds what the runner cannot see itself to the conditions' view (M16:
 * the player's group, following, a member as the target).
 */
typedef void (*LfMacroStateFunc)(LfMacroState *state,
                                 gpointer      user_data);

/**
 * lf_macro_runner_set_units: (skip)
 * @self: an #LfMacroRunner
 * @state_func: (nullable): fills the group's fields of #LfMacroState
 * @unit_func: (nullable): resolves named units ("@Brienne"); with
 *   `select` it also makes the unit the target (`/target Brienne`)
 * @user_data: data for both functions
 * @destroy: (nullable): frees @user_data when replaced or when the
 *   runner goes
 *
 * M16 (U16.4): the provider of the group's conditions (the online
 * feature's #LfMultibox).  One at a time; %NULL functions remove it.
 */
void
lf_macro_runner_set_units(
	LfMacroRunner    *self,
	LfMacroStateFunc  state_func,
	LfMacroUnitFunc   unit_func,
	gpointer          user_data,
	GDestroyNotify    destroy
);

/**
 * lf_macro_runner_resolve_unit:
 * @self: an #LfMacroRunner
 * @unit: (nullable): a unit name ("Brienne", "party2")
 * @select: also make it the target
 * @out_state: (out caller-allocates) (optional): what it is
 *
 * Asks the provider of lf_macro_runner_set_units() about a named unit.
 *
 * Returns: %TRUE when the provider knows @unit
 */
gboolean
lf_macro_runner_resolve_unit(
	LfMacroRunner    *self,
	const gchar      *unit,
	gboolean          select,
	LfMacroUnitState *out_state
);

/**
 * LfMacroRunner::target-changed:
 * @runner: the #LfMacroRunner
 * @target: (nullable): the new macro target
 *
 * lf_macro_runner_set_target() was called (`/target`, `/cleartarget`,
 * `/assist`, a script).  Emitted even when the target stays the same.
 */

/* --- slash commands --- */

/**
 * lf_macro_runner_register_command:
 * @self: an #LfMacroRunner
 * @name: the command (letters, digits, "-" and "_"; without the slash)
 * @help: (nullable): one line for `/help`
 * @owner: (nullable): who registered it (a mod id)
 * @func: (scope notified) (closure user_data) (destroy destroy): the command
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success; %LF_ERROR_INVALID_DATA for a bad name,
 *   %LF_ERROR_NOT_ALLOWED for a built-in or taken one
 */
gboolean
lf_macro_runner_register_command(
	LfMacroRunner       *self,
	const gchar         *name,
	const gchar         *help,
	const gchar         *owner,
	LfSlashCommandFunc   func,
	gpointer             user_data,
	GDestroyNotify       destroy,
	GError             **error
);

/**
 * lf_macro_runner_override_command:
 * @self: an #LfMacroRunner
 * @name: a built-in command (e.g. "say")
 * @help: (nullable): one line for `/help`
 * @owner: (nullable): who overrides it (a feature or mod id)
 * @func: (scope notified) (closure user_data) (destroy destroy): the command
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 * @error: return location for a #GError
 *
 * Takes a built-in command's place until unregistered (by name or
 * owner), when the built-in comes back: the online feature sends /say
 * and /s to the room's chat while it is active (M16 U16.2).
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_ALLOWED for a name that is
 *   not a built-in or is overridden already
 */
gboolean
lf_macro_runner_override_command(
	LfMacroRunner       *self,
	const gchar         *name,
	const gchar         *help,
	const gchar         *owner,
	LfSlashCommandFunc   func,
	gpointer             user_data,
	GDestroyNotify       destroy,
	GError             **error
);

/**
 * lf_macro_runner_unregister_command:
 * @self: an #LfMacroRunner
 * @name: a registered command
 *
 * Returns: %TRUE when it was registered (built-ins stay)
 */
gboolean
lf_macro_runner_unregister_command(
	LfMacroRunner *self,
	const gchar   *name
);

/**
 * lf_macro_runner_unregister_owner:
 * @self: an #LfMacroRunner
 * @owner: an owner tag
 *
 * Removes @owner's commands and cancels its tasks (a mod unloading).
 *
 * Returns: the commands removed
 */
guint
lf_macro_runner_unregister_owner(
	LfMacroRunner *self,
	const gchar   *owner
);

/**
 * lf_macro_runner_has_command:
 * @self: an #LfMacroRunner
 * @name: a command
 *
 * Returns: %TRUE for a built-in or registered command
 */
gboolean
lf_macro_runner_has_command(
	LfMacroRunner *self,
	const gchar   *name
);

/**
 * lf_macro_runner_list_commands:
 * @self: an #LfMacroRunner
 *
 * Returns: (transfer full): every command name, sorted
 */
gchar **
lf_macro_runner_list_commands(LfMacroRunner *self);

/* --- runtimes --- */

/**
 * lf_macro_runner_runtime_is_available:
 * @self: an #LfMacroRunner
 * @runtime: a runtime name (lf_user_macro_runtime_is_known())
 *
 * Returns: %TRUE when this build has the runtime's backend
 */
gboolean
lf_macro_runner_runtime_is_available(
	LfMacroRunner *self,
	const gchar   *runtime
);

/**
 * lf_macro_runner_get_runtime:
 * @self: an #LfMacroRunner
 * @runtime: a runtime name
 * @error: return location for a #GError
 *
 * The runtime's context, created on first use with the lf.* API (owner
 * %LF_MACRO_RUNNER_OWNER).
 *
 * Returns: (transfer none) (nullable) (type GObject.Object): the
 *   `LrgScripting` context; %NULL with %LF_ERROR_UNSUPPORTED
 */
gpointer
lf_macro_runner_get_runtime(
	LfMacroRunner  *self,
	const gchar    *runtime,
	GError        **error
);

/* --- the account's macros --- */

/**
 * lf_macro_runner_get_account_path:
 * @self: an #LfMacroRunner
 *
 * Returns: (transfer none): the account macros file
 *   (`macros.yaml` of the active profile's configuration directory,
 *   $XDG_CONFIG_HOME/librefall/macros.yaml for the default profile,
 *   unless set)
 */
const gchar *
lf_macro_runner_get_account_path(LfMacroRunner *self);

/**
 * lf_macro_runner_set_account_path:
 * @self: an #LfMacroRunner
 * @path: another account macros file (profiles)
 * @error: return location for a #GError
 *
 * Reads the account's macros from @path (they are written back there
 * after every change of an account macro).
 *
 * Returns: %TRUE when the file was read (or is missing)
 */
gboolean
lf_macro_runner_set_account_path(
	LfMacroRunner  *self,
	const gchar    *path,
	GError        **error
);

G_END_DECLS

#endif /* LF_MACRO_RUNNER_H */
