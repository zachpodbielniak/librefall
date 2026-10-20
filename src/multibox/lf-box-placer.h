/*
 * lf-box-placer.h - how the box windows are put in their slots: gowl's
 *                   IPC, sway's swaymsg, or no compositor protocol
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M22 unit U22.3.  Wayland gives a client no say over where its window
 * goes, so the box controller asks the compositor through an
 * #LfBoxPlacer:
 *
 *   - #LfBoxPlacerGowl: gowl's wire protocol (lf-gowl-client.h): the
 *     outputs and their usable areas, every box window floated at its
 *     slot with `window.set_geometry` (not `layout.apply`, whose output
 *     hit-test sends windows onto a disabled panel that shares the
 *     origin), a window on the wrong output sent with
 *     `window.send_to_monitor`, put on the output's tags, focused; it
 *     follows gowl's events (a box window opening again, closing, being
 *     moved away, the outputs changing, the focus moving);
 *   - #LfBoxPlacerSway: sway (and i3) through `swaymsg`: the outputs,
 *     `[pid=N] floating enable, move absolute position X Y, resize set W
 *     H`, `focus`; no events;
 *   - #LfBoxPlacerNone: no protocol (GNOME/Mutter, KDE, X11 without a
 *     window manager we speak): the outputs as configured
 *     (multibox.screen), nothing placed; the controller has each client
 *     size (and, where the system allows, as on X11, move) its own
 *     window instead.
 *
 * Box windows are found by the process id the launcher started (a
 * native Wayland window's pid is the client's) and by their title,
 * which starts with `librefall-box-N ` (an XWayland window's pid may be
 * the X server's).  raylib's GLFW resets its window hints when it opens
 * a window, so the Wayland app id cannot carry the box number.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_BOX_PLACER_H
#define LF_BOX_PLACER_H

#include <glib-object.h>

#include "lf-types.h"
#include "multibox/lf-box-layout.h"
#include "multibox/lf-gowl-client.h"

G_BEGIN_DECLS

/**
 * LF_BOX_TITLE_PREFIX:
 * Box window titles start with this, the box number and a space
 * ("librefall-box-4 - Name").
 */
#define LF_BOX_TITLE_PREFIX "librefall-box-"

/**
 * lf_box_title_box:
 * @title: (nullable): a window title
 *
 * Returns: the box number a title of a box window names (1 ..), 0 for
 *   any other title
 */
guint
lf_box_title_box(const gchar *title);

/**
 * LfBoxPlacement:
 * @box: the box (1 ..)
 * @pid: the box's process, 0 when unknown
 * @slot: where it goes
 *
 * One box window and its slot, as the controller hands them to a placer.
 */
typedef struct {
	guint      box;
	GPid       pid;
	LfBoxSlot  slot;
} LfBoxPlacement;

GType lf_box_placement_get_type(void) G_GNUC_CONST;
#define LF_TYPE_BOX_PLACEMENT (lf_box_placement_get_type())

/**
 * lf_box_placement_new:
 * @box: the box (1 ..)
 * @pid: its process, 0 when unknown
 * @slot: its slot (copied)
 *
 * Returns: (transfer full): a new placement
 */
LfBoxPlacement *
lf_box_placement_new(
	guint            box,
	GPid             pid,
	const LfBoxSlot *slot
);

/**
 * lf_box_placement_copy:
 * @placement: a placement
 *
 * Returns: (transfer full): a copy
 */
LfBoxPlacement *
lf_box_placement_copy(const LfBoxPlacement *placement);

/**
 * lf_box_placement_free:
 * @placement: (nullable): a placement
 */
void
lf_box_placement_free(LfBoxPlacement *placement);

/* ------------------------------------------------------------------ */
/* The interface                                                      */

#define LF_TYPE_BOX_PLACER (lf_box_placer_get_type())
G_DECLARE_INTERFACE(LfBoxPlacer, lf_box_placer, LF, BOX_PLACER, GObject)

/**
 * LfBoxPlacerInterface:
 * @parent_iface: the parent interface
 * @get_name: the backend's name ("gowl", "sway", "none")
 * @list_outputs: the outputs, the focused one marked
 * @place: puts the windows of @placements in their slots (a window not
 *   open yet is placed when it appears, where the backend sees that)
 * @focus: gives one box window the keyboard focus
 * @get_positions_windows: whether the compositor places the windows
 *   (FALSE: the clients size themselves)
 * @spawn: starts a box's client through the compositor so its window
 *   opens floating at its slot (%NULL: the backend cannot)
 *
 * The placement backends.
 */
struct _LfBoxPlacerInterface {
	GTypeInterface parent_iface;

	const gchar *(*get_name)              (LfBoxPlacer  *self);
	GPtrArray   *(*list_outputs)          (LfBoxPlacer  *self,
	                                       GError      **error);
	gboolean     (*place)                 (LfBoxPlacer  *self,
	                                       GPtrArray    *placements,
	                                       GError      **error);
	gboolean     (*focus)                 (LfBoxPlacer  *self,
	                                       guint         box,
	                                       GPid          pid,
	                                       GError      **error);
	gboolean     (*get_positions_windows) (LfBoxPlacer  *self);
	gboolean     (*spawn)                 (LfBoxPlacer          *self,
	                                       const gchar * const  *argv,
	                                       const LfBoxSlot      *slot,
	                                       GPid                 *pid,
	                                       GError              **error);
};

/**
 * lf_box_placer_get_name:
 * @self: an #LfBoxPlacer
 *
 * Returns: (transfer none): the backend's name
 */
const gchar *
lf_box_placer_get_name(LfBoxPlacer *self);

/**
 * lf_box_placer_list_outputs:
 * @self: an #LfBoxPlacer
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (element-type LfBoxOutput) (nullable): the
 *   enabled outputs in the compositor's order; %NULL with the error
 */
GPtrArray *
lf_box_placer_list_outputs(
	LfBoxPlacer  *self,
	GError      **error
);

/**
 * lf_box_placer_place:
 * @self: an #LfBoxPlacer
 * @placements: (element-type LfBoxPlacement): the boxes and their slots
 * @error: return location for a #GError
 *
 * Returns: %TRUE when the windows that exist were placed
 */
gboolean
lf_box_placer_place(
	LfBoxPlacer  *self,
	GPtrArray    *placements,
	GError      **error
);

/**
 * lf_box_placer_focus:
 * @self: an #LfBoxPlacer
 * @box: the box
 * @pid: its process, 0 when unknown
 * @error: return location for a #GError
 *
 * Returns: %TRUE when the compositor focused it; %FALSE with
 *   %LF_ERROR_UNSUPPORTED when the backend cannot (#LfBoxPlacerNone: the
 *   client asks for the focus itself), %LF_ERROR_NOT_FOUND when its
 *   window is not open
 */
gboolean
lf_box_placer_focus(
	LfBoxPlacer  *self,
	guint         box,
	GPid          pid,
	GError      **error
);

/**
 * lf_box_placer_get_positions_windows:
 * @self: an #LfBoxPlacer
 *
 * Returns: whether the compositor places the windows
 */
gboolean
lf_box_placer_get_positions_windows(LfBoxPlacer *self);

/**
 * lf_box_placer_spawn:
 * @self: an #LfBoxPlacer
 * @argv: (array zero-terminated=1): the client's command line
 * @slot: where its window goes
 * @pid: (out): the process started
 * @error: return location for a #GError
 *
 * M22 (U22.3 follow-up): starts a box's client through the compositor
 * (gowl's `spawn`: the compositor matches the first window to the pid
 * it started and opens it floating at the slot, on the slot's output,
 * so there is no tiled first frame).  The process is not the caller's
 * child; it runs with the caller's environment and working directory.
 *
 * Returns: %TRUE when started; %FALSE with %LF_ERROR_UNSUPPORTED when
 *   the backend cannot (the caller starts it itself), or the
 *   compositor's error
 */
gboolean
lf_box_placer_spawn(
	LfBoxPlacer          *self,
	const gchar * const  *argv,
	const LfBoxSlot      *slot,
	GPid                 *pid,
	GError              **error
);

/**
 * LfBoxPlacer::changed:
 * @placer: the #LfBoxPlacer
 *
 * Something the slots depend on changed: an output appeared, went or
 * changed size, a box window opened (again) or was moved out of its
 * slot.  The controller lines the boxes up again.
 */

/**
 * LfBoxPlacer::focused:
 * @placer: the #LfBoxPlacer
 * @box: the box whose window has the focus now, 0 for another window
 *
 * The keyboard focus moved (the backends that see it).
 */

/**
 * lf_box_placer_emit_changed:
 * @self: an #LfBoxPlacer
 *
 * For implementations: emits #LfBoxPlacer::changed.
 */
void
lf_box_placer_emit_changed(LfBoxPlacer *self);

/**
 * lf_box_placer_emit_focused:
 * @self: an #LfBoxPlacer
 * @box: the box focused, 0 for none of them
 *
 * For implementations: emits #LfBoxPlacer::focused.
 */
void
lf_box_placer_emit_focused(
	LfBoxPlacer *self,
	guint        box
);

/**
 * lf_box_placer_detect:
 * @mode: "auto", "gowl", "sway" or "none" (multibox.placement)
 * @screen: (nullable): "WIDTHxHEIGHT" for #LfBoxPlacerNone, %NULL or ""
 *   for 1920x1080
 * @error: return location for a #GError
 *
 * The backend for this desktop: with "auto", gowl when its socket
 * answers, else sway when `$SWAYSOCK` is set and `swaymsg` is on the
 * path, else none.  A named backend that is not there is an error.
 *
 * Returns: (transfer full) (nullable): the placer; %NULL with
 *   %LF_ERROR_INVALID_DATA for a bad mode or screen, %LF_ERROR_IO for a
 *   named compositor that does not answer
 */
LfBoxPlacer *
lf_box_placer_detect(
	const gchar  *mode,
	const gchar  *screen,
	GError      **error
);

/* ------------------------------------------------------------------ */
/* gowl                                                               */

#define LF_TYPE_BOX_PLACER_GOWL (lf_box_placer_gowl_get_type())
G_DECLARE_FINAL_TYPE(LfBoxPlacerGowl, lf_box_placer_gowl, LF, BOX_PLACER_GOWL, GObject)

/**
 * lf_box_placer_gowl_new:
 * @client: a gowl client
 * @error: return location for a #GError
 *
 * Connects @client (calls and the window, monitor and focus events).
 *
 * Returns: (transfer full) (nullable): the placer; %NULL when gowl does
 *   not answer
 */
LfBoxPlacerGowl *
lf_box_placer_gowl_new(
	LfGowlClient  *client,
	GError       **error
);

/**
 * lf_box_placer_gowl_set_tag:
 * @self: an #LfBoxPlacerGowl
 * @tag: the tag (1 .. 31) the box windows go on, 0 for the tags their
 *   output shows (multibox.tag)
 */
void
lf_box_placer_gowl_set_tag(
	LfBoxPlacerGowl *self,
	guint            tag
);

/**
 * lf_box_placer_gowl_set_keep_placed:
 * @self: an #LfBoxPlacerGowl
 * @keep: put a box window that was moved out of its slot back
 *   (multibox.keep-placed)
 */
void
lf_box_placer_gowl_set_keep_placed(
	LfBoxPlacerGowl *self,
	gboolean         keep
);

/**
 * lf_box_placer_gowl_get_window:
 * @self: an #LfBoxPlacerGowl
 * @box: a box
 *
 * Returns: the gowl window id of the box's window, 0 when none is known
 */
gint64
lf_box_placer_gowl_get_window(
	LfBoxPlacerGowl *self,
	guint            box
);

/**
 * lf_box_placer_gowl_get_client:
 * @self: an #LfBoxPlacerGowl
 *
 * Returns: (transfer none): the gowl client
 */
LfGowlClient *
lf_box_placer_gowl_get_client(LfBoxPlacerGowl *self);

/* ------------------------------------------------------------------ */
/* sway                                                               */

#define LF_TYPE_BOX_PLACER_SWAY (lf_box_placer_sway_get_type())
G_DECLARE_FINAL_TYPE(LfBoxPlacerSway, lf_box_placer_sway, LF, BOX_PLACER_SWAY, GObject)

/**
 * lf_box_placer_sway_new:
 * @program: (nullable): the `swaymsg` to run, %NULL for the one on the
 *   path (tests give a stand-in)
 *
 * Returns: (transfer full): the placer
 */
LfBoxPlacerSway *
lf_box_placer_sway_new(const gchar *program);

/**
 * lf_box_placer_sway_build_command:
 * @placements: (element-type LfBoxPlacement): boxes and slots
 *
 * The sway command that places them: for each box with a pid
 * `[pid=N] floating enable, move absolute position X Y, resize set W H`,
 * else the same with `[title="^librefall-box-N "]`, joined by `; `.
 *
 * Returns: (transfer full): the command
 */
gchar *
lf_box_placer_sway_build_command(GPtrArray *placements);

/* ------------------------------------------------------------------ */
/* none                                                               */

#define LF_TYPE_BOX_PLACER_NONE (lf_box_placer_none_get_type())
G_DECLARE_FINAL_TYPE(LfBoxPlacerNone, lf_box_placer_none, LF, BOX_PLACER_NONE, GObject)

/**
 * lf_box_placer_none_new:
 * @outputs: (element-type LfBoxOutput): the outputs to lay out on
 *   (copied); the first is focused
 *
 * Returns: (transfer full): the placer
 */
LfBoxPlacerNone *
lf_box_placer_none_new(GPtrArray *outputs);

/**
 * lf_box_parse_screen:
 * @screen: (nullable): "WIDTHxHEIGHT", or several joined by `,` for
 *   outputs side by side ("2560x2880,1920x1080"); %NULL or "" for
 *   1920x1080
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (element-type LfBoxOutput) (nullable): the
 *   outputs ("screen-1", ...), left to right; %NULL with
 *   %LF_ERROR_INVALID_DATA
 */
GPtrArray *
lf_box_parse_screen(
	const gchar  *screen,
	GError      **error
);

G_END_DECLS

#endif /* LF_BOX_PLACER_H */
