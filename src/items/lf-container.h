/*
 * lf-container.h - a lootable container: treasure pile, corpse, drop
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0); implemented by U3.4 (items).  Ports Daggerfall
 * Unity's DaggerfallLoot (MIT).  See docs/items/containers.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_CONTAINER_H
#define LF_CONTAINER_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "items/lf-item-collection.h"

G_BEGIN_DECLS

#define LF_TYPE_CONTAINER (lf_container_get_type())

G_DECLARE_FINAL_TYPE(LfContainer, lf_container, LF, CONTAINER, GObject)

/**
 * LfContainer:
 *
 * Items lying in the world: a treasure pile (a TEXTURE.216 billboard), a
 * corpse (the dead #LfEnemy's billboard), or items the player dropped.
 * It has a stable load id (the spawn's, the enemy's, or a dynamic one),
 * an engine position, a billboard texture and an #LfItemCollection.  An
 * empty treasure pile or drop disappears (DFU removes empty piles); a
 * corpse stays.  #LfLootSystem owns the containers of the active space.
 */

/**
 * lf_container_new:
 * @kind: what it is
 * @load_id: its stable id
 * @position: (array fixed-size=3): engine position (bottom centre)
 *
 * Returns: (transfer full): an empty container
 */
LfContainer *
lf_container_new(
	LfContainerKind  kind,
	guint64          load_id,
	const gfloat    *position
);

/**
 * lf_container_get_kind:
 * @self: an #LfContainer
 *
 * Returns: what it is
 */
LfContainerKind
lf_container_get_kind(LfContainer *self);

/**
 * lf_container_get_load_id:
 * @self: an #LfContainer
 *
 * Returns: its stable id
 */
guint64
lf_container_get_load_id(LfContainer *self);

/**
 * lf_container_get_position:
 * @self: an #LfContainer
 * @out_position: (out caller-allocates) (array fixed-size=3): engine position
 */
void
lf_container_get_position(
	LfContainer *self,
	gfloat      *out_position
);

/**
 * lf_container_set_position:
 * @self: an #LfContainer
 * @position: (array fixed-size=3): engine position
 */
void
lf_container_set_position(
	LfContainer  *self,
	const gfloat *position
);

/**
 * lf_container_get_items:
 * @self: an #LfContainer
 *
 * Returns: (transfer none): its items
 */
LfItemCollection *
lf_container_get_items(LfContainer *self);

/**
 * lf_container_set_remote:
 * @self: an #LfContainer
 * @remote: whether another authority (the realm, M17) holds it
 *
 * A remote container is drawn and opened like any other, but it is
 * never saved or remembered with its space, and taking from it is a
 * request (#LfLootSystem::remote-take) instead of a move.
 */
void
lf_container_set_remote(
	LfContainer *self,
	gboolean     remote
);

/**
 * lf_container_get_remote:
 * @self: an #LfContainer
 *
 * Returns: whether another authority holds it
 */
gboolean
lf_container_get_remote(LfContainer *self);

/**
 * lf_container_get_name:
 * @self: an #LfContainer
 *
 * Returns: (transfer none) (nullable): what the loot window shows
 *   ("Rat" for its corpse), %NULL for a plain pile
 */
const gchar *
lf_container_get_name(LfContainer *self);

/**
 * lf_container_set_name:
 * @self: an #LfContainer
 * @name: (nullable): a display name
 */
void
lf_container_set_name(
	LfContainer *self,
	const gchar *name
);

/**
 * lf_container_get_texture:
 * @self: an #LfContainer
 * @out_archive: (out): billboard archive (-1 when an entity draws it)
 * @out_record: (out): billboard record
 */
void
lf_container_get_texture(
	LfContainer *self,
	gint        *out_archive,
	gint        *out_record
);

/**
 * lf_container_set_texture:
 * @self: an #LfContainer
 * @archive: billboard archive, -1 for none
 * @record: billboard record
 */
void
lf_container_set_texture(
	LfContainer *self,
	gint         archive,
	gint         record
);

/**
 * lf_container_get_entity:
 * @self: an #LfContainer
 *
 * Returns: (transfer none) (nullable): the corpse's entity
 */
LfEntity *
lf_container_get_entity(LfContainer *self);

/**
 * lf_container_set_entity:
 * @self: an #LfContainer
 * @entity: (nullable): the corpse's entity (weak reference)
 */
void
lf_container_set_entity(
	LfContainer *self,
	LfEntity    *entity
);

/**
 * lf_container_is_generated:
 * @self: an #LfContainer
 *
 * Returns: %TRUE once its random contents were rolled (they are rolled
 *   once, on first opening or creation, and then saved)
 */
gboolean
lf_container_is_generated(LfContainer *self);

/**
 * lf_container_set_generated:
 * @self: an #LfContainer
 * @generated: the flag
 */
void
lf_container_set_generated(
	LfContainer *self,
	gboolean     generated
);

/**
 * lf_container_save_state:
 * @self: an #LfContainer
 *
 * Returns: (transfer full): `a{sv}` with "kind", "load-id", "position",
 *   "name", "archive", "record", "generated", "items"
 */
GVariant *
lf_container_save_state(LfContainer *self);

/**
 * lf_container_new_from_state:
 * @templates: (nullable): the item templates; %NULL restores only
 *   containers without items (a session without FALL.EXE)
 * @state: a state from lf_container_save_state()
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the container, or %NULL with
 *   %LF_ERROR_INVALID_DATA
 */
LfContainer *
lf_container_new_from_state(
	LfItemTemplateTable  *templates,
	GVariant             *state,
	GError              **error
);

G_END_DECLS

#endif /* LF_CONTAINER_H */
