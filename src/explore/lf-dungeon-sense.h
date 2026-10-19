/*
 * lf-dungeon-sense.h - the dungeon sense pulse and the lever echo
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.8.  The sense pulse (action sense-pulse, with
 * explore.sense-pulse) shows for a few seconds the doors, mechanisms and
 * items within reach, through walls, then waits its cooldown.  The lever
 * echo (explore.lever-echo) marks, when a lever or switch is used, what
 * its action chain moved, and says where.  Nothing is saved: a load or a
 * new space clears both (the cooldown stays).  See
 * docs/explore/dungeon-sense.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_DUNGEON_SENSE_H
#define LF_DUNGEON_SENSE_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "config/lf-config.h"

G_BEGIN_DECLS

/**
 * LfSenseKind:
 * @LF_SENSE_KIND_DOOR: a door (action doors and static doors)
 * @LF_SENSE_KIND_MECHANISM: an action object that is not worked by hand:
 *   a platform, a moving wall, a pad
 * @LF_SENSE_KIND_ITEM: a container with items (treasure, a body, a
 *   dropped pile)
 * @LF_SENSE_KIND_MOVED: the lever echo: an object a lever moved
 * @LF_SENSE_KIND_LEVER: an action object the player works by hand (a
 *   click: the levers and switches), told from the other mechanisms by
 *   its trigger (G7)
 *
 * What a sense mark shows.
 */
typedef enum {
	LF_SENSE_KIND_DOOR,
	LF_SENSE_KIND_MECHANISM,
	LF_SENSE_KIND_ITEM,
	LF_SENSE_KIND_MOVED,
	LF_SENSE_KIND_LEVER
} LfSenseKind;

GType lf_sense_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SENSE_KIND (lf_sense_kind_get_type())

/**
 * LfSenseMark:
 * @kind: what it is
 * @load_id: the scene object's or container's load id
 * @position: (array fixed-size=3): where it is, engine space (the
 *   object's centre)
 * @distance: metres from the player when it was found
 *
 * One mark.  Plain value type.
 */
typedef struct {
	LfSenseKind kind;
	guint64     load_id;
	gfloat      position[3];
	gfloat      distance;
} LfSenseMark;

GType lf_sense_mark_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SENSE_MARK (lf_sense_mark_get_type())

/**
 * lf_sense_mark_copy:
 * @self: a mark
 *
 * Returns: (transfer full): a copy
 */
LfSenseMark *
lf_sense_mark_copy(const LfSenseMark *self);

/**
 * lf_sense_mark_free:
 * @self: (transfer full): a mark
 */
void
lf_sense_mark_free(LfSenseMark *self);

#define LF_TYPE_DUNGEON_SENSE (lf_dungeon_sense_get_type())

G_DECLARE_FINAL_TYPE(LfDungeonSense, lf_dungeon_sense, LF, DUNGEON_SENSE, GObject)

/**
 * LfDungeonSense:
 *
 * The sense pulse and the lever echo of a session.  Signal
 * #LfDungeonSense::pulsed after a pulse, #LfDungeonSense::echoed when a
 * lever moved something.
 */

/**
 * lf_dungeon_sense_new:
 * @config: the configuration (explore.*)
 *
 * Returns: (transfer full): a sense with no marks and no cooldown
 */
LfDungeonSense *
lf_dungeon_sense_new(LfConfig *config);

/**
 * lf_dungeon_sense_attach:
 * @session: an #LfSession
 *
 * The session's sense (object data), created once: ticks on
 * post-update, echoes on action-triggered, clears on space-changed, load
 * and new-game.
 *
 * Returns: (transfer none): the sense
 */
LfDungeonSense *
lf_dungeon_sense_attach(LfSession *session);

/**
 * lf_dungeon_sense_get_for_session:
 * @session: an #LfSession
 *
 * Returns: (transfer none) (nullable): the session's sense
 */
LfDungeonSense *
lf_dungeon_sense_get_for_session(LfSession *session);

/**
 * lf_dungeon_sense_collect:
 * @session: an #LfSession
 * @radius: metres
 *
 * Everything a pulse would find around the player: the doors and action
 * objects of the active scene, the containers holding items; nearest
 * first.  Nothing outside (an exterior or before the world).
 *
 * Returns: (transfer full) (element-type LfSenseMark): the marks
 */
GPtrArray *
lf_dungeon_sense_collect(
	LfSession *session,
	gfloat     radius
);

/**
 * lf_dungeon_sense_pulse:
 * @self: the sense
 * @session: the session
 * @error: return location for a #GError
 *
 * The pulse: lf_dungeon_sense_collect() within explore.sense-radius,
 * shown for explore.sense-seconds, then explore.sense-cooldown seconds
 * before the next.  %LF_ERROR_NOT_ALLOWED (with the reason the HUD
 * says) when explore.sense-pulse is off, outside, or while cooling down.
 *
 * Returns: %TRUE when it pulsed (even when it found nothing)
 */
gboolean
lf_dungeon_sense_pulse(
	LfDungeonSense  *self,
	LfSession       *session,
	GError         **error
);

/**
 * lf_dungeon_sense_update:
 * @self: the sense
 * @session: (nullable): the session (the echo follows moving objects)
 * @delta: seconds of game time
 *
 * Runs the reveal, the echo and the cooldown down.
 */
void
lf_dungeon_sense_update(
	LfDungeonSense *self,
	LfSession      *session,
	gdouble         delta
);

/**
 * lf_dungeon_sense_get_marks:
 * @self: the sense
 *
 * Returns: (transfer full) (element-type LfSenseMark): the pulse's marks
 *   while it shows, else none
 */
GPtrArray *
lf_dungeon_sense_get_marks(LfDungeonSense *self);

/**
 * lf_dungeon_sense_get_reveal_left:
 * @self: the sense
 *
 * Returns: seconds the pulse's marks still show
 */
gdouble
lf_dungeon_sense_get_reveal_left(LfDungeonSense *self);

/**
 * lf_dungeon_sense_get_cooldown_left:
 * @self: the sense
 *
 * Returns: seconds before the next pulse
 */
gdouble
lf_dungeon_sense_get_cooldown_left(LfDungeonSense *self);

/**
 * lf_dungeon_sense_echo:
 * @self: the sense
 * @session: the session
 * @load_id: the scene object a lever's chain moved
 *
 * Adds an echo mark on that object (what action-triggered does for the
 * links after the first, with explore.lever-echo).
 *
 * Returns: %TRUE when the object exists (a repeated object is renewed)
 */
gboolean
lf_dungeon_sense_echo(
	LfDungeonSense *self,
	LfSession      *session,
	guint64         load_id
);

/**
 * lf_dungeon_sense_get_echoes:
 * @self: the sense
 *
 * Returns: (transfer full) (element-type LfSenseMark): the echo marks
 *   still shown (their positions follow the moving objects)
 */
GPtrArray *
lf_dungeon_sense_get_echoes(LfDungeonSense *self);

/**
 * lf_dungeon_sense_describe_echo:
 * @self: the sense
 * @session: the session
 *
 * The echo's message: "Something moved 12 m to the north." for the
 * nearest echo, %NULL without one.
 *
 * Returns: (transfer full) (nullable): the text
 */
gchar *
lf_dungeon_sense_describe_echo(
	LfDungeonSense *self,
	LfSession      *session
);

/**
 * lf_dungeon_sense_clear:
 * @self: the sense
 * @cooldown: whether the cooldown goes too (a new game)
 *
 * Forgets the marks and echoes.
 */
void
lf_dungeon_sense_clear(
	LfDungeonSense *self,
	gboolean        cooldown
);

G_END_DECLS

#endif /* LF_DUNGEON_SENSE_H */
