/*
 * lf-box-controller.h - ISBoxer style control of a multibox launch:
 *                       which box sits in which slot, the focus, the
 *                       key broadcast, the box channel
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M22 unit U22.3.  `librefall --multibox N` keeps running while its
 * clients play and hosts one #LfBoxController:
 *
 *   - the layout (lf-box-layout.h), chosen for the main output
 *     automatically or by name, solved into slots; slot 0 is the main
 *     character's;
 *   - the seating: which box sits in which slot.  lf_box_controller_set_main()
 *     swaps the main character with any box (the windows trade slots in
 *     one placement), lf_box_controller_swap() any two;
 *   - the placement through an #LfBoxPlacer (gowl, sway, or the clients
 *     sizing themselves), again when an output or a box window changes;
 *   - the focus: a box, the next or previous one, "focus follows main"
 *     and "main follows focus";
 *   - the key broadcast's switches: on / off, per key group, round
 *     robin, and the broadcast source following the main box;
 *   - the box channel: a Unix socket `<group>.boxes.sock` in the private
 *     multibox directory (lf_multibox_get_directory(), mode 0700, peers
 *     of the same user only) where each client (#LfBoxClient) says which
 *     box it is and its character's name, and hears its slot, render
 *     scale, frame rate cap, label and broadcast role; and where
 *     commands come in (`/box ...`, key bindings, `librefall
 *     --box-command`, librefallctl);
 *   - the seating saved to and restored from
 *     `<config>/multibox/<group>-slots.yaml`.
 *
 * Every command is also a line of text (lf_box_controller_run_command()):
 *
 *   main N | swap A B | focus N | next | previous | lineup |
 *   layout [NAME|auto] | layouts | broadcast on|off [GROUP] |
 *   round-robin on|off | focus-follows-main on|off |
 *   main-follows-focus on|off | label N TEXT | save | restore | status
 *
 * See docs/control/multibox-layouts.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_BOX_CONTROLLER_H
#define LF_BOX_CONTROLLER_H

#include <glib-object.h>

#include "lf-types.h"
#include "multibox/lf-box-layout.h"
#include "multibox/lf-box-placer.h"

G_BEGIN_DECLS

/**
 * LF_BOX_LABEL_MAX:
 * The longest box label, in bytes.
 */
#define LF_BOX_LABEL_MAX (48)

/**
 * LF_BOX_CHANNEL_LINE_MAX:
 * The longest line of the box channel, in bytes.
 */
#define LF_BOX_CHANNEL_LINE_MAX (4096)

/**
 * lf_box_controller_socket_path:
 * @group: the broadcast group (lf_multibox_group_is_valid())
 * @runtime_dir: (nullable): the base directory, %NULL for the user's
 *   runtime directory
 *
 * Returns: (transfer full): `<group>.boxes.sock` in the multibox
 *   directory
 */
gchar *
lf_box_controller_socket_path(
	const gchar *group,
	const gchar *runtime_dir
);

#define LF_TYPE_BOX_CONTROLLER (lf_box_controller_get_type())
G_DECLARE_FINAL_TYPE(LfBoxController, lf_box_controller, LF, BOX_CONTROLLER, GObject)

/**
 * lf_box_controller_new:
 * @group: the broadcast group of the launch (lf_multibox_group_is_valid())
 * @count: the boxes, 1 .. %LF_MULTIBOX_MAX_CLIENTS
 * @layouts: the layouts to choose from
 * @placer: how windows are placed
 *
 * Box i sits in slot i - 1 (box 1 is the main character) until told
 * otherwise or lf_box_controller_restore() reads a saved seating.
 *
 * Returns: (transfer full): the controller
 */
LfBoxController *
lf_box_controller_new(
	const gchar    *group,
	guint           count,
	LfBoxLayoutSet *layouts,
	LfBoxPlacer    *placer
);

/**
 * lf_box_controller_get_count:
 * @self: an #LfBoxController
 *
 * Returns: the boxes
 */
guint
lf_box_controller_get_count(LfBoxController *self);

/**
 * lf_box_controller_get_placer:
 * @self: an #LfBoxController
 *
 * Returns: (transfer none): the placer
 */
LfBoxPlacer *
lf_box_controller_get_placer(LfBoxController *self);

/* --- the layout --- */

/**
 * lf_box_controller_set_layout:
 * @self: an #LfBoxController
 * @name: (nullable): a layout's name, %NULL or "auto" to choose by the
 *   main output's resolution and aspect ratio
 * @error: return location for a #GError
 *
 * Takes the layout and lines the boxes up in it.
 *
 * Returns: %TRUE when it took; %FALSE with %LF_ERROR_NOT_FOUND for an
 *   unknown name, or the errors of lf_box_controller_lineup()
 */
gboolean
lf_box_controller_set_layout(
	LfBoxController  *self,
	const gchar      *name,
	GError          **error
);

/**
 * lf_box_controller_get_layout:
 * @self: an #LfBoxController
 *
 * Returns: (transfer none) (nullable): the layout of the last line-up
 */
LfBoxLayout *
lf_box_controller_get_layout(LfBoxController *self);

/**
 * lf_box_controller_set_output:
 * @self: an #LfBoxController
 * @name: (nullable): the output the main window goes on, %NULL or "" for
 *   the focused one (multibox.output)
 */
void
lf_box_controller_set_output(
	LfBoxController *self,
	const gchar     *name
);

/**
 * lf_box_controller_lineup:
 * @self: an #LfBoxController
 * @error: return location for a #GError
 *
 * "Line them up": reads the outputs, chooses or keeps the layout, solves
 * it for the boxes, places every open box window in its slot and tells
 * every connected client its slot.
 *
 * Returns: %TRUE when placed; %FALSE with the errors of the placer or of
 *   lf_box_layout_solve() (%LF_ERROR_NOT_FOUND when no layout fits)
 */
gboolean
lf_box_controller_lineup(
	LfBoxController  *self,
	GError          **error
);

/**
 * lf_box_controller_get_slot:
 * @self: an #LfBoxController
 * @box: a box (1 ..)
 *
 * Returns: (transfer none) (nullable): where the box sits after the last
 *   line-up
 */
const LfBoxSlot *
lf_box_controller_get_slot(
	LfBoxController *self,
	guint            box
);

/* --- the seating --- */

/**
 * lf_box_controller_get_box_in_slot:
 * @self: an #LfBoxController
 * @slot: a slot, 0 for the main one
 *
 * Returns: the box sitting there (1 ..), 0 for no such slot
 */
guint
lf_box_controller_get_box_in_slot(
	LfBoxController *self,
	guint            slot
);

/**
 * lf_box_controller_get_slot_of_box:
 * @self: an #LfBoxController
 * @box: a box (1 ..)
 *
 * Returns: its slot, or G_MAXUINT for no such box
 */
guint
lf_box_controller_get_slot_of_box(
	LfBoxController *self,
	guint            box
);

/**
 * lf_box_controller_get_main:
 * @self: an #LfBoxController
 *
 * Returns: the box in the main slot
 */
guint
lf_box_controller_get_main(LfBoxController *self);

/**
 * lf_box_controller_set_main:
 * @self: an #LfBoxController
 * @box: a box (1 ..)
 * @error: return location for a #GError
 *
 * "Make box N main": @box and the main box trade slots, the windows move
 * at once (lf_box_controller_lineup() with the layout kept), the focus
 * follows when focus-follows-main is on, and the broadcast source moves
 * to it.
 *
 * Returns: %TRUE when done (also when it was main already);
 *   %FALSE with %LF_ERROR_INVALID_DATA for no such box
 */
gboolean
lf_box_controller_set_main(
	LfBoxController  *self,
	guint             box,
	GError          **error
);

/**
 * lf_box_controller_swap:
 * @self: an #LfBoxController
 * @a: a box
 * @b: another box
 * @error: return location for a #GError
 *
 * Two boxes trade slots (either may be the main one).
 *
 * Returns: %TRUE when done; %FALSE with %LF_ERROR_INVALID_DATA
 */
gboolean
lf_box_controller_swap(
	LfBoxController  *self,
	guint             a,
	guint             b,
	GError          **error
);

/* --- the focus --- */

/**
 * lf_box_controller_focus:
 * @self: an #LfBoxController
 * @box: a box
 * @error: return location for a #GError
 *
 * Gives the box's window the keyboard focus: through the placer, or,
 * without a compositor protocol, by asking the client to raise itself.
 * With main-follows-focus the box becomes main first.
 *
 * Returns: %TRUE when asked; %FALSE with %LF_ERROR_INVALID_DATA for no
 *   such box, %LF_ERROR_NOT_FOUND when its window is not open
 */
gboolean
lf_box_controller_focus(
	LfBoxController  *self,
	guint             box,
	GError          **error
);

/**
 * lf_box_controller_focus_step:
 * @self: an #LfBoxController
 * @step: +1 for the next box, -1 for the previous one (by box number,
 *   wrapping)
 * @error: return location for a #GError
 *
 * Returns: %TRUE when focused; the errors of lf_box_controller_focus()
 */
gboolean
lf_box_controller_focus_step(
	LfBoxController  *self,
	gint              step,
	GError          **error
);

/**
 * lf_box_controller_get_focused:
 * @self: an #LfBoxController
 *
 * Returns: the box whose window has the focus as last seen (the main box
 *   before anything was seen), 0 for another window
 */
guint
lf_box_controller_get_focused(LfBoxController *self);

/**
 * lf_box_controller_set_focus_follows_main:
 * @self: an #LfBoxController
 * @on: focus the new main box when the main box changes (default on)
 */
void
lf_box_controller_set_focus_follows_main(
	LfBoxController *self,
	gboolean         on
);

/**
 * lf_box_controller_set_main_follows_focus:
 * @self: an #LfBoxController
 * @on: a box whose window gets the focus (a click, the compositor's
 *   keys) becomes main (default off)
 */
void
lf_box_controller_set_main_follows_focus(
	LfBoxController *self,
	gboolean         on
);

/* --- the key broadcast --- */

/**
 * lf_box_controller_set_broadcast:
 * @self: an #LfBoxController
 * @group: (nullable): a key group (multibox.key-groups), %NULL for the
 *   whole broadcast
 * @on: on or off
 * @error: return location for a #GError
 *
 * Switches the key broadcast (or one key group of it) in every client.
 *
 * Returns: %TRUE; %FALSE with %LF_ERROR_INVALID_DATA for a bad group name
 */
gboolean
lf_box_controller_set_broadcast(
	LfBoxController  *self,
	const gchar      *group,
	gboolean          on,
	GError          **error
);

/**
 * lf_box_controller_get_broadcast:
 * @self: an #LfBoxController
 *
 * Returns: whether the broadcast is on
 */
gboolean
lf_box_controller_get_broadcast(LfBoxController *self);

/**
 * lf_box_controller_get_disabled_groups:
 * @self: an #LfBoxController
 *
 * Returns: (transfer full): the key groups switched off, sorted
 */
GStrv
lf_box_controller_get_disabled_groups(LfBoxController *self);

/**
 * lf_box_controller_set_round_robin:
 * @self: an #LfBoxController
 * @on: each broadcast press goes to the next box in turn instead of all
 *   of them (held keys still go to all)
 */
void
lf_box_controller_set_round_robin(
	LfBoxController *self,
	gboolean         on
);

/**
 * lf_box_controller_get_round_robin:
 * @self: an #LfBoxController
 *
 * Returns: whether presses go round robin
 */
gboolean
lf_box_controller_get_round_robin(LfBoxController *self);

/* --- the boxes --- */

/**
 * lf_box_controller_set_box_pid:
 * @self: an #LfBoxController
 * @box: a box
 * @pid: the process the launcher started for it, 0 when it ended
 */
void
lf_box_controller_set_box_pid(
	LfBoxController *self,
	guint            box,
	GPid             pid
);

/**
 * lf_box_controller_set_box_name:
 * @self: an #LfBoxController
 * @box: a box
 * @name: (nullable): its character's name, %NULL when none is loaded
 */
void
lf_box_controller_set_box_name(
	LfBoxController *self,
	guint            box,
	const gchar     *name
);

/**
 * lf_box_controller_get_box_name:
 * @self: an #LfBoxController
 * @box: a box
 *
 * Returns: (transfer none) (nullable): its character's name
 */
const gchar *
lf_box_controller_get_box_name(
	LfBoxController *self,
	guint            box
);

/**
 * lf_box_controller_set_label:
 * @self: an #LfBoxController
 * @box: a box
 * @label: (nullable): the text its overlay shows after the box number,
 *   %NULL or "" for the character's name
 * @error: return location for a #GError
 *
 * Returns: %TRUE; %FALSE with %LF_ERROR_INVALID_DATA for no such box or
 *   a label longer than %LF_BOX_LABEL_MAX or not UTF-8
 */
gboolean
lf_box_controller_set_label(
	LfBoxController  *self,
	guint             box,
	const gchar      *label,
	GError          **error
);

/**
 * lf_box_controller_get_label:
 * @self: an #LfBoxController
 * @box: a box
 *
 * Returns: (transfer full): what its overlay shows ("4 Name", "4")
 */
gchar *
lf_box_controller_get_label(
	LfBoxController *self,
	guint            box
);

/* --- saving the seating --- */

/**
 * lf_box_controller_save:
 * @self: an #LfBoxController
 * @path: (nullable): the file, %NULL for
 *   `<config>/multibox/<group>-slots.yaml`
 * @error: return location for a #GError
 *
 * Writes the layout's name, which box sits in which slot, and each box's
 * character name and label.
 *
 * Returns: %TRUE when written
 */
gboolean
lf_box_controller_save(
	LfBoxController  *self,
	const gchar      *path,
	GError          **error
);

/**
 * lf_box_controller_restore:
 * @self: an #LfBoxController
 * @path: (nullable): the file, %NULL for the default
 * @error: return location for a #GError
 *
 * Reads a saved seating: a box is seated by its character's name when
 * that is known and saved, else by its number; boxes the file does not
 * name keep the free slots in order.  A layout name that no longer
 * exists falls back to automatic.  Nothing changes on any error.
 *
 * Returns: %TRUE when restored; %FALSE with %LF_ERROR_NOT_FOUND for no
 *   saved seating, %LF_ERROR_INVALID_DATA for a damaged one
 */
gboolean
lf_box_controller_restore(
	LfBoxController  *self,
	const gchar      *path,
	GError          **error
);

/* --- commands and the channel --- */

/**
 * lf_box_controller_run_command:
 * @self: an #LfBoxController
 * @line: a command (see the header comment), with or without `/box `
 * @reply: (out) (optional) (transfer full): what it did, or the status
 * @error: return location for a #GError
 *
 * Returns: %TRUE when done; %FALSE with %LF_ERROR_INVALID_DATA for an
 *   unknown or malformed command, or the command's own error
 */
gboolean
lf_box_controller_run_command(
	LfBoxController  *self,
	const gchar      *line,
	gchar           **reply,
	GError          **error
);

/**
 * lf_box_controller_describe:
 * @self: an #LfBoxController
 *
 * Returns: (transfer full): the status as YAML: placer, layout, outputs,
 *   each slot's box, name, frame, scale and fps, the focus, the
 *   broadcast's switches
 */
gchar *
lf_box_controller_describe(LfBoxController *self);

/**
 * lf_box_controller_listen:
 * @self: an #LfBoxController
 * @runtime_dir: (nullable): the base directory, %NULL for the user's
 *   runtime directory (tests give a temporary one)
 * @error: return location for a #GError
 *
 * Opens the box channel in the thread-default main context (a stale
 * socket of a launcher that died is replaced).
 *
 * Returns: %TRUE when listening; the errors of
 *   lf_multibox_ensure_directory(), %LF_ERROR_NOT_ALLOWED when another
 *   launcher of the group listens, %LF_ERROR_IO
 */
gboolean
lf_box_controller_listen(
	LfBoxController  *self,
	const gchar      *runtime_dir,
	GError          **error
);

/**
 * lf_box_controller_get_socket_path:
 * @self: an #LfBoxController
 *
 * Returns: (transfer none) (nullable): the channel's socket while
 *   listening
 */
const gchar *
lf_box_controller_get_socket_path(LfBoxController *self);

/**
 * lf_box_controller_get_connected:
 * @self: an #LfBoxController
 *
 * Returns: how many boxes are connected to the channel
 */
guint
lf_box_controller_get_connected(LfBoxController *self);

/**
 * lf_box_controller_close:
 * @self: an #LfBoxController
 *
 * Closes the channel (its socket file goes) and every connection.
 */
void
lf_box_controller_close(LfBoxController *self);

/**
 * lf_box_send_command:
 * @group: the group of a running launch
 * @runtime_dir: (nullable): its base directory, %NULL for the user's
 *   runtime directory
 * @line: a command
 * @reply: (out) (optional) (transfer full): the controller's answer
 * @error: return location for a #GError
 *
 * Sends one command to a running launch's controller and waits (at most
 * three seconds) for its answer: what `librefall --box-command` does.
 *
 * Returns: %TRUE when the controller did it; %FALSE with %LF_ERROR_IO
 *   when no launch of @group listens, or the controller's refusal
 *   (%LF_ERROR_FAILED with its message)
 */
gboolean
lf_box_send_command(
	const gchar  *group,
	const gchar  *runtime_dir,
	const gchar  *line,
	gchar       **reply,
	GError      **error
);

/**
 * LfBoxController::changed:
 * @controller: the #LfBoxController
 *
 * The seating, the layout, the focus or the broadcast switches changed.
 */

G_END_DECLS

#endif /* LF_BOX_CONTROLLER_H */
