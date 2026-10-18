/*
 * lf-automap.h - discovery, markers and notes of the dungeon and interior automap
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 lane (automap, U8.3), after Daggerfall Unity's Automap (MIT,
 * Assets/Scripts/Game/Automap.cs): geometry is revealed by ray casts
 * from the player (below the head, along the view, and stepping down
 * along the view ray) a few times a second; what was revealed in an
 * earlier visit shows in grey until it is seen again; the entrance
 * beacon appears once the entrance is in sight; user notes mark
 * places.  The state of the most recent spaces is remembered and saved.
 * GPU-free and headless.  See docs/automap/automap.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_AUTOMAP_H
#define LF_AUTOMAP_H

#include <glib-object.h>

#include "lf-types.h"
#include "physics/lf-collision-world.h"
#include "session/lf-session.h"
#include "automap/lf-automap-geometry.h"

G_BEGIN_DECLS

/**
 * LF_AUTOMAP_SCAN_HZ:
 *
 * Discovery scans per second of lf_automap_step() (DFU
 * `scanRateGeometryDiscoveryInHertz`).
 */
#define LF_AUTOMAP_SCAN_HZ (5.0)

/**
 * LF_AUTOMAP_RAY_DOWN:
 *
 * Reach of the rays cast straight down (DFU `raycastDistanceDown`), m.
 */
#define LF_AUTOMAP_RAY_DOWN (3.0f)

/**
 * LF_AUTOMAP_RAY_VIEW:
 *
 * Reach of the rays cast along the view (DFU
 * `raycastDistanceViewDirection`), m.
 */
#define LF_AUTOMAP_RAY_VIEW (30.0f)

/**
 * LF_AUTOMAP_RAY_ROOM:
 *
 * Reach of the ring of rays around the player (M7): Daggerfall Unity
 * reveals a whole model (a room with its walls) once any part of it is
 * seen; librefall's segments are finer, so every scan also looks round
 * the room the player stands in, m.
 */
#define LF_AUTOMAP_RAY_ROOM (20.0f)

/**
 * LF_AUTOMAP_ROOM_RAYS:
 *
 * Directions of the ring around the player (every 22.5 degrees), cast
 * level and 25 degrees down.
 */
#define LF_AUTOMAP_ROOM_RAYS (16)

/**
 * LF_AUTOMAP_ENTRANCE_REVEAL:
 *
 * Distance within which an entrance in plain sight is discovered (DFU
 * `raycastDistanceEntranceMarkerReveal`), m.
 */
#define LF_AUTOMAP_ENTRANCE_REVEAL (100.0f)

/**
 * LF_AUTOMAP_DEFAULT_MEMORY:
 *
 * Spaces whose discovery is remembered by default (oldest forgotten
 * first; DFU `AutomapNumberOfDungeons` style limit).
 */
#define LF_AUTOMAP_DEFAULT_MEMORY (50u)

/**
 * LF_AUTOMAP_STATE_VERSION:
 *
 * Version of lf_automap_save_state()'s layout.
 */
#define LF_AUTOMAP_STATE_VERSION (1u)

#define LF_TYPE_AUTOMAP (lf_automap_get_type())

G_DECLARE_FINAL_TYPE(LfAutomap, lf_automap, LF, AUTOMAP, GObject)

/**
 * LfAutomap:
 *
 * What the player knows of the dungeons and interiors visited.  The
 * current space is set with lf_automap_set_space() (or followed
 * automatically after lf_automap_attach()); every space has a record,
 * keyed by lf_world_get_space_key(), holding:
 *
 * - the revealed segments of its #LfAutomapGeometry (a bit set; kept
 *   only while the geometry's triangle and segment counts match, so a
 *   changed data file starts over instead of revealing nonsense);
 * - the entrance position and whether it was discovered;
 * - the user notes (id, position, text).
 *
 * Segments seen since the space was last entered are "visited" (drawn
 * in colour); revealed ones from earlier visits are drawn grey (DFU
 * `visitedInThisRun`).
 *
 * The most recent lf_automap_get_memory_limit() records are kept; the
 * current one is never dropped.  lf_automap_save_state() /
 * lf_automap_restore_state() carry every record for save games.
 *
 * #LfAutomap::changed fires after anything visible changed (a reveal, a
 * note, a new space).
 */

/**
 * LfAutomap::changed:
 * @automap: the #LfAutomap
 *
 * The visible state changed; renderers redraw.
 */

/**
 * lf_automap_new:
 *
 * Returns: (transfer full): an automap without a space
 */
LfAutomap *
lf_automap_new(void);

/**
 * lf_automap_set_space:
 * @self: an #LfAutomap
 * @space_key: (nullable): the record key (lf_world_get_space_key());
 *   %NULL for a space without an automap (the exterior)
 * @geometry: (nullable): the space's geometry; %NULL with a key keeps
 *   the record but nothing can be revealed
 * @entrance: (array fixed-size=3) (nullable): where the space was
 *   entered, engine space; ignored when the record has one already
 *
 * Makes @space_key current: its record is created or recalled (made
 * most recent), the visited set starts empty, and nothing is discovered
 * until the next scan.
 */
void
lf_automap_set_space(
	LfAutomap         *self,
	const gchar       *space_key,
	LfAutomapGeometry *geometry,
	const gfloat      *entrance
);

/**
 * lf_automap_get_space_key:
 * @self: an #LfAutomap
 *
 * Returns: (transfer none) (nullable): the current space, %NULL outside
 */
const gchar *
lf_automap_get_space_key(LfAutomap *self);

/**
 * lf_automap_get_geometry:
 * @self: an #LfAutomap
 *
 * Returns: (transfer none) (nullable): the current space's geometry
 */
LfAutomapGeometry *
lf_automap_get_geometry(LfAutomap *self);

/**
 * lf_automap_scan:
 * @self: an #LfAutomap
 * @eye: (array fixed-size=3): the player's eye position, engine space
 * @yaw: view heading in degrees (#LfSession convention: the view
 *   direction is (sin yaw cos pitch, sin pitch, cos yaw cos pitch))
 * @pitch: view pitch in degrees, positive up
 * @occluders: (nullable): the full collision world; a hit nearer than
 *   the automap geometry's (a closed door, an object) stops the ray
 *
 * One discovery pass (DFU CheckForNewlyDiscoveredMeshes): a ray down
 * from the eye (%LF_AUTOMAP_RAY_DOWN); a fan of view rays (the view
 * direction and 30 and 15 degrees either side, level, 15 down and 10
 * up; %LF_AUTOMAP_RAY_VIEW) each followed by rays down every metre up
 * to its hit; a ring of %LF_AUTOMAP_ROOM_RAYS directions all round,
 * level and 25 degrees down (%LF_AUTOMAP_RAY_ROOM: the room the player
 * stands in, as DFU reveals whole models).  Every segment hit is
 * revealed and visited.  An entrance
 * within %LF_AUTOMAP_ENTRANCE_REVEAL with nothing in between is
 * discovered.
 *
 * Returns: the number of segments newly revealed
 */
guint
lf_automap_scan(
	LfAutomap        *self,
	const gfloat     *eye,
	gfloat            yaw,
	gfloat            pitch,
	LfCollisionWorld *occluders
);

/**
 * lf_automap_step:
 * @self: an #LfAutomap
 * @delta: seconds since the last step
 * @eye: (array fixed-size=3): the player's eye position
 * @yaw: view heading, degrees
 * @pitch: view pitch, degrees
 * @occluders: (nullable): as lf_automap_scan()
 *
 * Accumulates time and scans %LF_AUTOMAP_SCAN_HZ times per second (the
 * first step after lf_automap_set_space() scans at once).
 *
 * Returns: the number of segments newly revealed
 */
guint
lf_automap_step(
	LfAutomap        *self,
	gdouble           delta,
	const gfloat     *eye,
	gfloat            yaw,
	gfloat            pitch,
	LfCollisionWorld *occluders
);

/**
 * lf_automap_attach:
 * @self: an #LfAutomap
 * @session: the session to follow (weak)
 *
 * Follows #LfWorld::space-changed of the session's world: dungeons and
 * interiors get lf_automap_geometry_new_from_scene() of the new scene
 * with the arrival point as the entrance; the exterior clears the
 * space.  The current space is picked up at once.  Attaching again
 * replaces the previous session.
 */
void
lf_automap_attach(
	LfAutomap *self,
	LfSession *session
);

/**
 * lf_automap_update:
 * @self: an #LfAutomap
 * @session: the session (usually the attached one)
 * @delta: seconds since the last update
 *
 * lf_automap_step() with the player's eye, look and the world's
 * collision; nothing while the player is dead.  The session (or, until
 * it does, the presentation) calls this every tick.
 *
 * Returns: the number of segments newly revealed
 */
guint
lf_automap_update(
	LfAutomap *self,
	LfSession *session,
	gdouble    delta
);

/**
 * lf_automap_is_revealed:
 * @self: an #LfAutomap
 * @segment: a segment of the current geometry
 *
 * Returns: %TRUE when the segment was ever revealed
 */
gboolean
lf_automap_is_revealed(
	LfAutomap *self,
	guint      segment
);

/**
 * lf_automap_is_visited:
 * @self: an #LfAutomap
 * @segment: a segment of the current geometry
 *
 * Returns: %TRUE when the segment was seen since the space was entered
 */
gboolean
lf_automap_is_visited(
	LfAutomap *self,
	guint      segment
);

/**
 * lf_automap_reveal_segment:
 * @self: an #LfAutomap
 * @segment: a segment of the current geometry
 *
 * Reveals and visits one segment (scripts, quests).
 *
 * Returns: %TRUE when it was not revealed before
 */
gboolean
lf_automap_reveal_segment(
	LfAutomap *self,
	guint      segment
);

/**
 * lf_automap_get_revealed_count:
 * @self: an #LfAutomap
 *
 * Returns: revealed segments of the current space
 */
guint
lf_automap_get_revealed_count(LfAutomap *self);

/**
 * lf_automap_reveal_all:
 * @self: an #LfAutomap
 *
 * Reveals every segment and the entrance (`debug.reveal-automap`, DFU's
 * `revealautomap` console command).
 */
void
lf_automap_reveal_all(LfAutomap *self);

/**
 * lf_automap_hide_all:
 * @self: an #LfAutomap
 *
 * Forgets the discovery of the current space (notes stay).
 */
void
lf_automap_hide_all(LfAutomap *self);

/**
 * lf_automap_get_entrance:
 * @self: an #LfAutomap
 * @position: (out caller-allocates) (array fixed-size=3) (optional):
 *   the entrance, engine space
 * @discovered: (out) (optional): whether it was discovered
 *
 * Returns: %TRUE when the current space has an entrance
 */
gboolean
lf_automap_get_entrance(
	LfAutomap *self,
	gfloat    *position,
	gboolean  *discovered
);

/**
 * lf_automap_add_note:
 * @self: an #LfAutomap
 * @position: (array fixed-size=3): where, engine space
 * @text: (nullable): the note, %NULL or "" for a plain marker
 *
 * DFU's user note markers (TryToAddOrEditUserNoteMarker...).
 *
 * Returns: the note's id (> 0, unique in the space), 0 without a space
 */
guint
lf_automap_add_note(
	LfAutomap    *self,
	const gfloat *position,
	const gchar  *text
);

/**
 * lf_automap_edit_note:
 * @self: an #LfAutomap
 * @id: a note id of the current space
 * @text: (nullable): the new text
 *
 * Returns: %TRUE when the note exists
 */
gboolean
lf_automap_edit_note(
	LfAutomap   *self,
	guint        id,
	const gchar *text
);

/**
 * lf_automap_remove_note:
 * @self: an #LfAutomap
 * @id: a note id of the current space
 *
 * Returns: %TRUE when a note was removed
 */
gboolean
lf_automap_remove_note(
	LfAutomap *self,
	guint      id
);

/**
 * lf_automap_get_note_count:
 * @self: an #LfAutomap
 *
 * Returns: notes of the current space
 */
guint
lf_automap_get_note_count(LfAutomap *self);

/**
 * lf_automap_get_note:
 * @self: an #LfAutomap
 * @index: 0 .. lf_automap_get_note_count() - 1, in creation order
 * @out_id: (out) (optional): its id
 * @out_position: (out caller-allocates) (array fixed-size=3) (optional):
 *   its position
 *
 * Returns: (transfer none) (nullable): its text ("" for a marker), or
 *   %NULL for an index out of range
 */
const gchar *
lf_automap_get_note(
	LfAutomap *self,
	guint      index,
	guint     *out_id,
	gfloat    *out_position
);

/**
 * lf_automap_find_note:
 * @self: an #LfAutomap
 * @position: (array fixed-size=3): a point, engine space
 * @radius: search radius, m
 *
 * Returns: the id of the nearest note within @radius, 0 for none
 */
guint
lf_automap_find_note(
	LfAutomap    *self,
	const gfloat *position,
	gfloat        radius
);

/**
 * lf_automap_get_memory_limit:
 * @self: an #LfAutomap
 *
 * Returns: how many space records are kept
 */
guint
lf_automap_get_memory_limit(LfAutomap *self);

/**
 * lf_automap_set_memory_limit:
 * @self: an #LfAutomap
 * @limit: records kept, at least 1; the oldest are dropped at once
 */
void
lf_automap_set_memory_limit(
	LfAutomap *self,
	guint      limit
);

/**
 * lf_automap_get_record_count:
 * @self: an #LfAutomap
 *
 * Returns: space records held
 */
guint
lf_automap_get_record_count(LfAutomap *self);

/**
 * lf_automap_has_record:
 * @self: an #LfAutomap
 * @space_key: a space key
 *
 * Returns: %TRUE when the space is remembered
 */
gboolean
lf_automap_has_record(
	LfAutomap   *self,
	const gchar *space_key
);

/**
 * lf_automap_save_state:
 * @self: an #LfAutomap
 *
 * Every record for a save game: `a{sv}` with "version" (u,
 * %LF_AUTOMAP_STATE_VERSION), "memory-limit" (u) and "spaces"
 * (`a(suuaybb(ddd)ua(uddds))`: key, triangle count, segment count,
 * revealed bit set, has entrance, entrance discovered, entrance x y z,
 * next note id, notes as id x y z text), oldest record first.  See
 * docs/automap/automap.org.
 *
 * Returns: (transfer full): the state (not floating)
 */
GVariant *
lf_automap_save_state(LfAutomap *self);

/**
 * lf_automap_restore_state:
 * @self: an #LfAutomap
 * @state: a state from lf_automap_save_state()
 * @error: return location for a #GError
 *
 * Replaces every record.  The current space keeps its geometry and
 * recalls its record from @state (or starts a fresh one).  Fails with
 * %LF_ERROR_INVALID_DATA (wrong type, unknown version, a bit set of the
 * wrong length, a non-finite position) leaving the automap unchanged.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_automap_restore_state(
	LfAutomap  *self,
	GVariant   *state,
	GError    **error
);

/**
 * lf_automap_forget_space:
 * @self: an #LfAutomap
 * @space_key: a space key (lf_world_get_space_key())
 *
 * M12 (U12.5): forgets the records kept for @space_key, so the next
 * visit starts as the first (a delve run's instance).  The active
 * space is never forgotten.
 *
 * Returns: %TRUE when records were dropped
 */
gboolean
lf_automap_forget_space(
	LfAutomap *self,
	const gchar *space_key
);

G_END_DECLS

#endif /* LF_AUTOMAP_H */
