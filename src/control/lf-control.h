/*
 * lf-control.h - the game's command layer and control socket
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M22 unit U22.1.  #LfControl is how an agent, a script or a person at a
 * shell plays the game without the keyboard: a registry of named,
 * typed commands (libregnum's #LrgCommandRegistry) that observe the
 * game (status, nearby, inventory, quests, messages ...), act in it
 * (walk-to, attack, loot, talk, buy, travel, save ...) and control it
 * (pause, time-scale, screenshot, quit, autoplay, window), an event
 * stream (messages, combat, quest, death, level-up, location ...), and
 * the control socket that serves both (#LrgControlServer:
 * `$XDG_RUNTIME_DIR/librefall/<instance>.sock`, a text dialect and
 * JSON-RPC 2.0, owner only, an optional token).  The same commands run
 * in a windowed game and in `librefall --headless`; the MCP bridge
 * (U22.2) serves the same registry.  See docs/control/.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_CONTROL_H
#define LF_CONTROL_H

#include <glib-object.h>
#include <libregnum.h>

#include "lf-types.h"
#include "config/lf-config.h"
#include "hooks/lf-hook-bus.h"
#include "session/lf-session.h"

G_BEGIN_DECLS

/**
 * LF_CONTROL_APP:
 *
 * The directory name of the control sockets under `$XDG_RUNTIME_DIR`.
 */
#define LF_CONTROL_APP "librefall"

/**
 * LF_CONTROL_MESSAGE_LOG:
 *
 * How many message lines the control layer keeps for `messages`.
 */
#define LF_CONTROL_MESSAGE_LOG (512)

/**
 * LF_CONTROL_NEARBY_RADIUS:
 *
 * Metres within which `nearby` and `status` list entities by default.
 */
#define LF_CONTROL_NEARBY_RADIUS (30.0)

#define LF_TYPE_CONTROL (lf_control_get_type())

G_DECLARE_FINAL_TYPE(LfControl, lf_control, LF, CONTROL, GObject)

/**
 * lf_control_new:
 * @config: the configuration (kept)
 * @hooks: the hook bus (kept)
 *
 * A control layer with every game command registered and no session
 * yet (commands that need one answer "no game is running").
 *
 * Returns: (transfer full): the control layer
 */
LfControl *
lf_control_new(
	LfConfig  *config,
	LfHookBus *hooks
);

/**
 * lf_control_get_default:
 *
 * Returns: (transfer none) (nullable): the process's control layer, the
 *   one lf_control_set_default() named (the game's own)
 */
LfControl *
lf_control_get_default(void);

/**
 * lf_control_set_default:
 * @control: (nullable): the process's control layer
 *
 * Names the control layer other parts (the MCP bridge) find with
 * lf_control_get_default().  Not referenced.
 */
void
lf_control_set_default(LfControl *control);

/**
 * lf_control_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): the control layer attached to
 *   @session with lf_control_set_session()
 */
LfControl *
lf_control_get_for_session(LfSession *session);

/**
 * lf_control_get_registry: (skip)
 * @self: an #LfControl
 *
 * The commands and the event stream.  The MCP bridge serves it as
 * tools; lrg_command_registry_invoke() runs a command as the socket
 * does.
 *
 * Returns: (transfer none): the registry
 */
LrgCommandRegistry *
lf_control_get_registry(LfControl *self);

/**
 * lf_control_set_session:
 * @self: an #LfControl
 * @session: (nullable): the game to control (referenced), %NULL to
 *   detach
 *
 * Attaches the control layer: its per-tick driver (walks, attacks,
 * autoplay) on %LF_HOOK_PRE_UPDATE, the events from the session's
 * hooks and messages, and lf_control_get_for_session().
 */
void
lf_control_set_session(
	LfControl *self,
	LfSession *session
);

/**
 * lf_control_get_session:
 * @self: an #LfControl
 *
 * Returns: (transfer none) (nullable): the session
 */
LfSession *
lf_control_get_session(LfControl *self);

/**
 * lf_control_set_game:
 * @self: an #LfControl
 * @game: (nullable): the windowed game (not referenced; cleared when it
 *   goes), %NULL headless
 *
 * A windowed game adds screenshots and the window commands, and polls
 * the socket every drawn frame.
 */
void
lf_control_set_game(
	LfControl *self,
	LfGame    *game
);

/**
 * lf_control_get_game:
 * @self: an #LfControl
 *
 * Returns: (transfer none) (nullable): the windowed game
 */
LfGame *
lf_control_get_game(LfControl *self);

/**
 * lf_control_set_mod_host:
 * @self: an #LfControl
 * @mods: (nullable): the mod host that runs `run-script` and script
 *   autoplay behaviours (referenced); %NULL makes one when needed
 */
void
lf_control_set_mod_host(
	LfControl *self,
	LfModHost *mods
);

/**
 * lf_control_set_headless:
 * @self: an #LfControl
 * @headless: %TRUE in a `--headless` game
 *
 * What `status` and `window.info` report.
 */
void
lf_control_set_headless(
	LfControl *self,
	gboolean   headless
);

/**
 * lf_control_is_headless:
 * @self: an #LfControl
 *
 * Returns: %TRUE in a `--headless` game
 */
gboolean
lf_control_is_headless(LfControl *self);

/**
 * lf_control_instance_name:
 * @config: the configuration
 * @profile: (nullable): the `--profile` name
 *
 * The instance's name: `control.instance` when set, else the profile,
 * else `pid-<pid>`.
 *
 * Returns: (transfer full): the name
 */
gchar *
lf_control_instance_name(
	LfConfig    *config,
	const gchar *profile
);

/**
 * lf_control_socket_path:
 * @instance: an instance name
 *
 * Returns: (transfer full): `$XDG_RUNTIME_DIR/librefall/<instance>.sock`
 */
gchar *
lf_control_socket_path(const gchar *instance);

/**
 * lf_control_listen:
 * @self: an #LfControl
 * @instance: the instance's name (lf_control_instance_name())
 * @error: return location for a #GError
 *
 * Opens the control socket for @instance with the `control.token`
 * from the configuration.  Call it before the sandbox locks in (the
 * socket file is created now; connections are accepted later).
 *
 * Returns: %TRUE when listening
 */
gboolean
lf_control_listen(
	LfControl    *self,
	const gchar  *instance,
	GError      **error
);

/**
 * lf_control_get_socket_path:
 * @self: an #LfControl
 *
 * Returns: (transfer none) (nullable): the socket while listening
 */
const gchar *
lf_control_get_socket_path(LfControl *self);

/**
 * lf_control_get_instance:
 * @self: an #LfControl
 *
 * Returns: (transfer none) (nullable): the instance's name while
 *   listening
 */
const gchar *
lf_control_get_instance(LfControl *self);

/**
 * lf_control_poll:
 * @self: an #LfControl
 *
 * Serves the socket once (accept, read, run, reply) without blocking,
 * after the thread's default main context's ready work (at most 64
 * dispatches: the MCP server's transports live there, M22 U22.2).
 * The headless loop calls it every frame; a windowed game every drawn
 * frame (lf_control_set_game()).
 *
 * Returns: the requests handled
 */
guint
lf_control_poll(LfControl *self);

/**
 * lf_control_run_headless:
 * @self: an #LfControl with a session
 * @frames: frames to run; 0 runs until the game quits
 * @error: return location for a #GError
 *
 * The `--headless` loop: real time, one frame per tick length (the
 * session's fixed dt; 1/60 s when it has none, which it then gets), the
 * socket served and the default main context's ready sources dispatched
 * every frame, lf_session_set_time_scale() running more
 * ticks per frame, a paused session only answering.  A frame that ran
 * late is not caught up beyond a second.
 *
 * Returns: %TRUE when the loop ended (frames done or quit); %FALSE with
 *   %LF_ERROR_NOT_ALLOWED without a session
 */
gboolean
lf_control_run_headless(
	LfControl  *self,
	guint       frames,
	GError    **error
);

/**
 * lf_control_close:
 * @self: an #LfControl
 *
 * Stops autoplay, cancels pending calls and closes the socket.
 */
void
lf_control_close(LfControl *self);

/**
 * lf_control_call_sync: (skip)
 * @self: an #LfControl
 * @name: a command
 * @params: (nullable): its parameters
 * @error: return location for a #GError
 *
 * Runs a command that completes at once (tests, scripts).
 *
 * Returns: (transfer full) (nullable): the result
 */
JsonNode *
lf_control_call_sync(
	LfControl    *self,
	const gchar  *name,
	JsonObject   *params,
	GError      **error
);

/**
 * lf_control_run_line:
 * @self: an #LfControl
 * @line: a text command ("walk-to 12 0 4.5")
 * @error: return location for a #GError
 *
 * Runs a text command that completes at once and returns its result as
 * one line of JSON (the `lf.control.run()` script function).
 *
 * Returns: (transfer full) (nullable): the result as JSON
 */
gchar *
lf_control_run_line(
	LfControl    *self,
	const gchar  *line,
	GError      **error
);

/**
 * lf_control_publish: (skip)
 * @self: an #LfControl
 * @topic: an event topic
 * @data: (nullable): its payload (not kept)
 *
 * Publishes an event to the subscribers (the socket, the MCP bridge).
 */
void
lf_control_publish(
	LfControl   *self,
	const gchar *topic,
	JsonNode    *data
);

/**
 * lf_control_get_message_seq:
 * @self: an #LfControl
 *
 * Returns: the number of message lines logged so far (the cursor after
 *   the last one)
 */
guint64
lf_control_get_message_seq(LfControl *self);

/**
 * lf_control_generate_reference:
 * @self: an #LfControl
 *
 * The command reference as org-mode (docs/control/commands.org,
 * `make regen`): every command with its group, help, parameters and
 * example, and every event topic.
 *
 * Returns: (transfer full): the org text
 */
gchar *
lf_control_generate_reference(LfControl *self);

G_END_DECLS

#endif /* LF_CONTROL_H */
