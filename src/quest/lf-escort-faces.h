/*
 * lf-escort-faces.h - the faces of the people a quest has follow the player
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 parity unit (U7.3).  Daggerfall Unity's EscortingNPCFacePanel
 * (HUDEscortingNPCFaces.cs, MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop): the quest actions "add face" and "drop face"
 * show the escorted person's portrait on the HUD until the quest drops
 * it or ends.  See docs/quests/escort-faces.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ESCORT_FACES_H
#define LF_ESCORT_FACES_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_ESCORT_FACES_SAVE_SECTION:
 *
 * The save section of the faces ("faces").
 */
#define LF_ESCORT_FACES_SAVE_SECTION "escort-faces"

/**
 * LF_ESCORT_FACES_SHOWN:
 *
 * EscortingNPCFacePanel.maxFaces: faces shown at once (more are kept).
 */
#define LF_ESCORT_FACES_SHOWN (3)

#define LF_TYPE_ESCORT_FACES (lf_escort_faces_get_type())

G_DECLARE_FINAL_TYPE(LfEscortFaces, lf_escort_faces, LF, ESCORT_FACES, GObject)

/**
 * LfEscortFaces:
 *
 * One per #LfSession (lf_escort_faces_attach()).  It performs the
 * %LF_HOOK_QUEST_REQUEST requests "face:add" and "face:drop" (value:
 * the Person resource) late, after every other handler saw them: the
 * placed person's portrait is remembered as a UI texture source (an
 * individual's FACES.CIF face, else the race's head CIF as DFU's
 * generic faces), dropped again by "face:drop", by the quest's end
 * (%LF_HOOK_QUEST_ENDED) or by a new game.  Saved as section
 * %LF_ESCORT_FACES_SAVE_SECTION.  The HUD extras draw them
 * ("HudEscortFace0" ..).
 *
 * Signals: #LfEscortFaces::changed.
 */

/**
 * LfEscortFaces::changed:
 * @faces: the #LfEscortFaces
 *
 * A face came or went.
 */

/**
 * lf_escort_faces_attach:
 * @session: an #LfSession
 *
 * Creates the session's faces once (later calls return them) with
 * their hooks and save section.
 *
 * Returns: (transfer none): the session's faces
 */
LfEscortFaces *
lf_escort_faces_attach(LfSession *session);

/**
 * lf_escort_faces_get_for_session:
 * @session: an #LfSession
 *
 * Returns: (transfer none) (nullable): the faces of @session
 */
LfEscortFaces *
lf_escort_faces_get_for_session(LfSession *session);

/**
 * lf_escort_faces_add:
 * @self: an #LfEscortFaces
 * @uid: the quest run
 * @resource: the Person resource
 * @source: the portrait's UI texture source ("cif:FACES.CIF/12/0")
 *
 * Adds a face (a face already shown for the same person is replaced).
 */
void
lf_escort_faces_add(
	LfEscortFaces *self,
	guint64        uid,
	guint          resource,
	const gchar   *source
);

/**
 * lf_escort_faces_drop:
 * @self: an #LfEscortFaces
 * @uid: the quest run
 * @resource: the Person resource, or -1 for every face of the run
 *
 * Returns: %TRUE when a face went
 */
gboolean
lf_escort_faces_drop(
	LfEscortFaces *self,
	guint64        uid,
	gint           resource
);

/**
 * lf_escort_faces_get_count:
 * @self: an #LfEscortFaces
 *
 * Returns: the faces kept
 */
guint
lf_escort_faces_get_count(LfEscortFaces *self);

/**
 * lf_escort_faces_get_source:
 * @self: an #LfEscortFaces
 * @index: a face, oldest first
 *
 * Returns: (transfer none) (nullable): its texture source
 */
const gchar *
lf_escort_faces_get_source(
	LfEscortFaces *self,
	guint          index
);

/**
 * lf_escort_faces_clear:
 * @self: an #LfEscortFaces
 */
void
lf_escort_faces_clear(LfEscortFaces *self);

/**
 * lf_escort_faces_save_state:
 * @self: an #LfEscortFaces
 *
 * Returns: (transfer full): `a{sv}`: "version" (`u`, 1), "faces"
 *   (`a(tus)`: uid, resource, source)
 */
GVariant *
lf_escort_faces_save_state(LfEscortFaces *self);

/**
 * lf_escort_faces_restore_state:
 * @self: an #LfEscortFaces
 * @state: a state from lf_escort_faces_save_state()
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success; %LF_ERROR_INVALID_DATA (nothing changes)
 */
gboolean
lf_escort_faces_restore_state(
	LfEscortFaces  *self,
	GVariant       *state,
	GError        **error
);

G_END_DECLS

#endif /* LF_ESCORT_FACES_H */
