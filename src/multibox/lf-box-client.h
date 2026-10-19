/*
 * lf-box-client.h - a multibox client's end of the box channel
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M22 unit U22.3.  A client that `librefall --multibox N` started runs
 * with multibox.box = its number; its #LfBoxClient connects to the
 * launcher's #LfBoxController (`<group>.boxes.sock` in the private
 * multibox directory), says which box it is and which character it
 * plays, and hears its slot: the window's place and size, whether it is
 * the main box, its render scale and frame rate cap, its overlay label,
 * and its part in the key broadcast.  It sends `/box` commands and the
 * box key bindings to the controller.  It never blocks: the game calls
 * lf_box_client_iterate() every frame, and a launcher that is not there
 * (yet) is tried again every second.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_BOX_CLIENT_H
#define LF_BOX_CLIENT_H

#include <glib-object.h>

#include "lf-types.h"
#include "multibox/lf-box-layout.h"
#include "online/lf-multibox.h"

G_BEGIN_DECLS

#define LF_TYPE_BOX_CLIENT (lf_box_client_get_type())
G_DECLARE_FINAL_TYPE(LfBoxClient, lf_box_client, LF, BOX_CLIENT, GObject)

/**
 * lf_box_client_new:
 * @group: the launch's broadcast group (lf_multibox_group_is_valid())
 * @box: this client's box number, 1 .. %LF_MULTIBOX_MAX_CLIENTS
 * @runtime_dir: (nullable): the base directory, %NULL for the user's
 *   runtime directory
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the client (not connected yet);
 *   %NULL with %LF_ERROR_INVALID_DATA for a bad group or box
 */
LfBoxClient *
lf_box_client_new(
	const gchar  *group,
	guint         box,
	const gchar  *runtime_dir,
	GError      **error
);

/**
 * lf_box_client_iterate:
 * @self: an #LfBoxClient
 *
 * Never blocks: connects (again, once a second, while the launcher is
 * not there), sends what is queued, reads what arrived and emits the
 * signals for it.
 */
void
lf_box_client_iterate(LfBoxClient *self);

/**
 * lf_box_client_is_connected:
 * @self: an #LfBoxClient
 *
 * Returns: whether the launcher's controller is connected
 */
gboolean
lf_box_client_is_connected(LfBoxClient *self);

/**
 * lf_box_client_get_box:
 * @self: an #LfBoxClient
 *
 * Returns: the box number
 */
guint
lf_box_client_get_box(LfBoxClient *self);

/**
 * lf_box_client_set_name:
 * @self: an #LfBoxClient
 * @name: (nullable): the character played, %NULL without one
 *
 * Told to the controller now and after every reconnection.
 */
void
lf_box_client_set_name(
	LfBoxClient *self,
	const gchar *name
);

/**
 * lf_box_client_report_focus:
 * @self: an #LfBoxClient
 *
 * The client's window got the keyboard focus (the controller's
 * main-follows-focus where the compositor does not say so itself).
 */
void
lf_box_client_report_focus(LfBoxClient *self);

/**
 * lf_box_client_send_command:
 * @self: an #LfBoxClient
 * @line: a box command ("main 4", "lineup")
 *
 * Queues the command; the answer arrives as #LfBoxClient::reply with the
 * id returned.
 *
 * Returns: the command's id (1 ..), 0 when it cannot be sent (not
 *   connected, a line too long)
 */
guint
lf_box_client_send_command(
	LfBoxClient *self,
	const gchar *line
);

/* --- what the controller said --- */

/**
 * lf_box_client_has_slot:
 * @self: an #LfBoxClient
 *
 * Returns: whether a slot arrived
 */
gboolean
lf_box_client_has_slot(LfBoxClient *self);

/**
 * lf_box_client_get_slot_index:
 * @self: an #LfBoxClient
 *
 * Returns: the slot the box sits in, 0 for the main one
 */
guint
lf_box_client_get_slot_index(LfBoxClient *self);

/**
 * lf_box_client_is_main:
 * @self: an #LfBoxClient
 *
 * Returns: whether this box is the main character
 */
gboolean
lf_box_client_is_main(LfBoxClient *self);

/**
 * lf_box_client_get_frame:
 * @self: an #LfBoxClient
 * @frame: (out caller-allocates): the window's frame on the desktop
 *
 * Returns: %TRUE when the slot has a frame
 */
gboolean
lf_box_client_get_frame(
	LfBoxClient *self,
	LfBoxRect   *frame
);

/**
 * lf_box_client_get_places_itself:
 * @self: an #LfBoxClient
 *
 * Returns: whether the client must size (and move) its own window (no
 *   compositor protocol)
 */
gboolean
lf_box_client_get_places_itself(LfBoxClient *self);

/**
 * lf_box_client_get_scale:
 * @self: an #LfBoxClient
 *
 * Returns: the render scale of the slot (1 before a slot arrived)
 */
gdouble
lf_box_client_get_scale(LfBoxClient *self);

/**
 * lf_box_client_get_fps:
 * @self: an #LfBoxClient
 *
 * Returns: the frame rate cap of the slot, 0 for none
 */
gint
lf_box_client_get_fps(LfBoxClient *self);

/**
 * lf_box_client_get_label:
 * @self: an #LfBoxClient
 *
 * Returns: (transfer none): the overlay's text ("4 Name"; the box number
 *   before a slot arrived)
 */
const gchar *
lf_box_client_get_label(LfBoxClient *self);

/**
 * lf_box_client_get_broadcast:
 * @self: an #LfBoxClient
 * @on: (out) (optional): whether the key broadcast is on
 * @source: (out) (optional): whether this box's presses are the ones
 *   broadcast (the main box)
 * @round_robin: (out) (optional): whether presses go round robin
 *
 * Returns: (transfer none): the key groups switched off
 */
const gchar * const *
lf_box_client_get_broadcast(
	LfBoxClient *self,
	gboolean    *on,
	gboolean    *source,
	gboolean    *round_robin
);

/**
 * lf_box_client_apply_to_multibox:
 * @self: an #LfBoxClient
 * @multibox: the session's multiboxing (the online feature's)
 *
 * Hands the key broadcast's switches the controller sent to @multibox:
 * whether this box is the source (the main box), on / off, the key
 * groups switched off, round robin.  Nothing before a slot arrived.
 *
 * Returns: %TRUE when applied
 */
gboolean
lf_box_client_apply_to_multibox(
	LfBoxClient *self,
	LfMultibox  *multibox
);

/**
 * LfBoxClient::slot-changed:
 * @client: the #LfBoxClient
 *
 * A slot message arrived (the place, the main role, the scale, the
 * label).
 */

/**
 * LfBoxClient::broadcast-changed:
 * @client: the #LfBoxClient
 *
 * The key broadcast's switches arrived.
 */

/**
 * LfBoxClient::focus-requested:
 * @client: the #LfBoxClient
 *
 * The controller asks the window to raise itself (no compositor
 * protocol).
 */

/**
 * LfBoxClient::reply:
 * @client: the #LfBoxClient
 * @id: the command's id
 * @ok: whether it was done
 * @text: what the controller said
 *
 * The answer to lf_box_client_send_command().
 */

G_END_DECLS

#endif /* LF_BOX_CLIENT_H */
