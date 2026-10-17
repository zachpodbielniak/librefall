/*
 * lf-map-pins.h - the player's own named pins on the travel map and the
 * automaps
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.8.  A pin marks a location of the world map (placed on the
 * travel map) or a spot (placed where the player stands: in a dungeon,
 * an interior or outside).  Pins are the character's (save section
 * "map-pins", version 1).  One pin may be chosen: it is shown as a
 * beacon and a compass mark like the quest waypoint.  See
 * docs/explore/map-pins.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MAP_PINS_H
#define LF_MAP_PINS_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"

G_BEGIN_DECLS

/**
 * LF_MAP_PINS_SAVE_SECTION:
 *
 * The save section of the character's pins (version 1).
 */
#define LF_MAP_PINS_SAVE_SECTION "map-pins"

/**
 * LF_MAP_PINS_MAX:
 *
 * The most pins a character keeps.
 */
#define LF_MAP_PINS_MAX (100)

/**
 * LF_MAP_PIN_NAME_MAX:
 *
 * The longest pin name, in characters.
 */
#define LF_MAP_PIN_NAME_MAX (40)

/**
 * LfMapPin:
 * @id: the pin's id, from 1, never reused by the character
 * @name: its name
 * @map_x: the world map pixel of its location (-1 unknown)
 * @map_y: the world map pixel's Y
 * @space: (nullable): %NULL for a pin on a location of the travel map;
 *   "exterior" for a spot outside (@position holds Daggerfall world X,
 *   the height and world Z); a space key of lf_world_get_space_key()
 *   ("dungeon:...", "interior:...") for a spot inside (@position is the
 *   engine position there)
 * @has_position: whether @position is set (spots only)
 * @position: (array fixed-size=3): the spot
 *
 * One pin.  Reference counted; pins handed out are copies.
 */
typedef struct {
	/*< private >*/
	gint     ref_count;
	/*< public >*/
	guint    id;
	gchar   *name;
	gint     map_x;
	gint     map_y;
	gchar   *space;
	gboolean has_position;
	gdouble  position[3];
} LfMapPin;

GType lf_map_pin_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MAP_PIN (lf_map_pin_get_type())

/**
 * lf_map_pin_ref:
 * @self: a pin
 *
 * Returns: (transfer full): @self
 */
LfMapPin *
lf_map_pin_ref(LfMapPin *self);

/**
 * lf_map_pin_unref:
 * @self: (transfer full): a pin
 */
void
lf_map_pin_unref(LfMapPin *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfMapPin, lf_map_pin_unref)

#define LF_TYPE_MAP_PINS (lf_map_pins_get_type())

G_DECLARE_FINAL_TYPE(LfMapPins, lf_map_pins, LF, MAP_PINS, GObject)

/**
 * LfMapPins:
 *
 * A character's pins.  Signal #LfMapPins::changed after every change
 * (added, removed, renamed, chosen, restored, cleared).
 */

/**
 * lf_map_pins_new:
 *
 * Returns: (transfer full): no pins
 */
LfMapPins *
lf_map_pins_new(void);

/**
 * lf_map_pins_attach:
 * @session: an #LfSession
 *
 * The session's pins (object data), created once: registers the save
 * section and clears them on a new game.
 *
 * Returns: (transfer none): the pins
 */
LfMapPins *
lf_map_pins_attach(LfSession *session);

/**
 * lf_map_pins_get_for_session:
 * @session: an #LfSession
 *
 * Returns: (transfer none) (nullable): the session's pins
 */
LfMapPins *
lf_map_pins_get_for_session(LfSession *session);

/**
 * lf_map_pins_add:
 * @self: the pins
 * @name: the name (trimmed, at most %LF_MAP_PIN_NAME_MAX characters)
 * @map_x: world map pixel X (-1 unknown)
 * @map_y: world map pixel Y
 * @space: (nullable): see #LfMapPin
 * @position: (array fixed-size=3) (nullable): the spot, for a @space
 * @error: return location for a #GError
 *
 * Adds a pin.  %LF_ERROR_INVALID_DATA for an empty name, a spot
 * without a position, a location pin without a map pixel;
 * %LF_ERROR_NOT_ALLOWED past %LF_MAP_PINS_MAX.
 *
 * Returns: the new pin's id, 0 on error
 */
guint
lf_map_pins_add(
	LfMapPins    *self,
	const gchar  *name,
	gint          map_x,
	gint          map_y,
	const gchar  *space,
	const gdouble *position,
	GError      **error
);

/**
 * lf_map_pins_add_here:
 * @self: the pins
 * @session: the session (the player's space and spot)
 * @name: (nullable): the name, %NULL for "Pin N"
 * @error: return location for a #GError
 *
 * A pin where the player stands.  %LF_ERROR_NOT_ALLOWED before the
 * world is loaded.
 *
 * Returns: the new pin's id, 0 on error
 */
guint
lf_map_pins_add_here(
	LfMapPins    *self,
	LfSession    *session,
	const gchar  *name,
	GError      **error
);

/**
 * lf_map_pins_remove:
 * @self: the pins
 * @id: a pin's id
 *
 * Removes it (and unchooses it).
 *
 * Returns: %TRUE when it existed
 */
gboolean
lf_map_pins_remove(
	LfMapPins *self,
	guint      id
);

/**
 * lf_map_pins_rename:
 * @self: the pins
 * @id: a pin's id
 * @name: the new name
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success (%LF_ERROR_NOT_FOUND, %LF_ERROR_INVALID_DATA)
 */
gboolean
lf_map_pins_rename(
	LfMapPins    *self,
	guint         id,
	const gchar  *name,
	GError      **error
);

/**
 * lf_map_pins_find_location:
 * @self: the pins
 * @map_x: world map pixel X
 * @map_y: world map pixel Y
 *
 * Returns: the id of the location pin on that pixel, 0 when none
 */
guint
lf_map_pins_find_location(
	LfMapPins *self,
	gint       map_x,
	gint       map_y
);

/**
 * lf_map_pins_toggle_location:
 * @self: the pins
 * @map_x: world map pixel X
 * @map_y: world map pixel Y
 * @name: the location's name, for a new pin
 *
 * The travel map's pin click: removes the location's pin, or adds one.
 *
 * Returns: the new pin's id, 0 when one was removed (or none could be
 *   added)
 */
guint
lf_map_pins_toggle_location(
	LfMapPins   *self,
	gint         map_x,
	gint         map_y,
	const gchar *name
);

/**
 * lf_map_pins_find_near:
 * @self: the pins
 * @session: the session (the player's space)
 * @radius: metres
 *
 * Returns: the id of the nearest spot pin of the player's space within
 *   @radius of the player, 0 when none
 */
guint
lf_map_pins_find_near(
	LfMapPins *self,
	LfSession *session,
	gfloat     radius
);

/**
 * lf_map_pins_get:
 * @self: the pins
 * @id: a pin's id
 *
 * Returns: (transfer full) (nullable): a copy of the pin
 */
LfMapPin *
lf_map_pins_get(
	LfMapPins *self,
	guint      id
);

/**
 * lf_map_pins_list:
 * @self: the pins
 *
 * Returns: (transfer full) (element-type LfMapPin): copies of every pin,
 *   oldest first
 */
GPtrArray *
lf_map_pins_list(LfMapPins *self);

/**
 * lf_map_pins_get_count:
 * @self: the pins
 *
 * Returns: the number of pins
 */
guint
lf_map_pins_get_count(LfMapPins *self);

/**
 * lf_map_pins_set_chosen:
 * @self: the pins
 * @id: a pin's id, 0 for none
 *
 * Chooses the pin shown as a beacon and on the compass.
 *
 * Returns: %TRUE when @id is 0 or a pin
 */
gboolean
lf_map_pins_set_chosen(
	LfMapPins *self,
	guint      id
);

/**
 * lf_map_pins_get_chosen:
 * @self: the pins
 *
 * Returns: the chosen pin's id, 0 when none
 */
guint
lf_map_pins_get_chosen(LfMapPins *self);

/**
 * lf_map_pins_clear:
 * @self: the pins
 *
 * Removes every pin (a new game).  Ids start again from 1.
 */
void
lf_map_pins_clear(LfMapPins *self);

/**
 * lf_map_pins_resolve:
 * @self: the pins
 * @session: the session
 * @id: a pin's id
 * @out_position: (out caller-allocates) (array fixed-size=3): the engine
 *   position
 *
 * Where the pin is in the space the player is in: a spot pin of this
 * space at its spot (an outside spot converted from world coordinates);
 * outside, a location pin at its location's middle (or start marker).
 *
 * Returns: %TRUE when the pin is in reach of this space
 */
gboolean
lf_map_pins_resolve(
	LfMapPins *self,
	LfSession *session,
	guint      id,
	gfloat    *out_position
);

/**
 * lf_map_pins_get_space_points:
 * @self: the pins
 * @session: the session
 * @n_floats: (out): the number of floats (three per pin)
 *
 * The engine positions of the spot pins of the player's space (for the
 * dungeon and interior automap).
 *
 * Returns: (transfer full) (array length=n_floats) (nullable): the
 *   positions, %NULL when none
 */
gfloat *
lf_map_pins_get_space_points(
	LfMapPins *self,
	LfSession *session,
	guint     *n_floats
);

/**
 * lf_map_pins_save_state:
 * @self: the pins
 *
 * The section's state: an a{sv} with "next-id" (u), "chosen" (u) and
 * "pins" (a(usiisbddd): id, name, map x, map y, space ("" for a
 * location pin), has position, the position).
 *
 * Returns: (transfer floating): the state
 */
GVariant *
lf_map_pins_save_state(LfMapPins *self);

/**
 * lf_map_pins_restore_state:
 * @self: the pins
 * @state: a state of lf_map_pins_save_state()
 * @error: return location for a #GError
 *
 * Replaces the pins; %LF_ERROR_INVALID_DATA (nothing changed) for a
 * state of the wrong type, duplicate or zero ids or empty names.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_map_pins_restore_state(
	LfMapPins  *self,
	GVariant   *state,
	GError    **error
);

G_END_DECLS

#endif /* LF_MAP_PINS_H */
