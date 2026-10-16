/*
 * lf-npc.h - a person of a town: shopkeepers, guild members, townsfolk, guards
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0); implemented by U6.3 (m6-npcs), porting Daggerfall
 * Unity's StaticNPC (NPCData, the name and face from the faction and
 * the building) and the person data of MobilePersonNPC (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop).  See
 * docs/entity/npcs.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_NPC_H
#define LF_NPC_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"

G_BEGIN_DECLS

#define LF_TYPE_NPC (lf_npc_get_type())

G_DECLARE_FINAL_TYPE(LfNpc, lf_npc, LF, NPC, GObject)

/**
 * LfNpc:
 *
 * One person the player can click: a static NPC placed by an RMB
 * block's or an interior's people flats (shopkeepers, guild members,
 * nobles, quest givers), a mobile townsperson (#LfMobileNpc holds its
 * walk), or a quest person placed in a building by the quest machine.
 * It carries the person's identity (name, race, gender, faction, the
 * billboard flat), where it is (space key, building, engine position)
 * and a stable load id for saves and scripts.  Persons are not
 * #LfEntity combatants; a guard is an #LfEnemy (lf_npc_manager_spawn_guards()).
 *
 * #LfNpcManager owns the NPCs of the active space; the quest machine
 * may keep a quest person alive between visits (U6.7).
 */

/**
 * lf_npc_new:
 * @kind: static, mobile or guard
 * @load_id: a stable id (lf_scene_object_make_load_id() of the flat, or
 *   a quest person's id)
 *
 * Returns: (transfer full): a nameless person of faction 0
 */
LfNpc *
lf_npc_new(
	LfNpcKind kind,
	guint64   load_id
);

/**
 * lf_npc_get_kind:
 * @self: an #LfNpc
 *
 * Returns: the kind
 */
LfNpcKind
lf_npc_get_kind(LfNpc *self);

/**
 * lf_npc_get_load_id:
 * @self: an #LfNpc
 *
 * Returns: the stable id
 */
guint64
lf_npc_get_load_id(LfNpc *self);

/**
 * lf_npc_get_name:
 * @self: an #LfNpc
 *
 * Returns: (transfer none) (nullable): the person's name
 */
const gchar *
lf_npc_get_name(LfNpc *self);

/**
 * lf_npc_set_name:
 * @self: an #LfNpc
 * @name: (nullable): the name
 */
void
lf_npc_set_name(
	LfNpc       *self,
	const gchar *name
);

/**
 * lf_npc_get_faction_id:
 * @self: an #LfNpc
 *
 * Returns: the person's faction (FACTION.TXT id), 0 for none
 */
gint
lf_npc_get_faction_id(LfNpc *self);

/**
 * lf_npc_set_faction_id:
 * @self: an #LfNpc
 * @faction_id: the faction
 */
void
lf_npc_set_faction_id(
	LfNpc *self,
	gint   faction_id
);

/**
 * lf_npc_get_race:
 * @self: an #LfNpc
 *
 * Returns: the person's race
 */
LfRace
lf_npc_get_race(LfNpc *self);

/**
 * lf_npc_get_gender:
 * @self: an #LfNpc
 *
 * Returns: the person's gender
 */
LfMobileGender
lf_npc_get_gender(LfNpc *self);

/**
 * lf_npc_set_appearance:
 * @self: an #LfNpc
 * @race: the race
 * @gender: the gender
 * @archive: the billboard's TEXTURE archive
 * @record: the billboard's record
 * @face: the face index of the talk window's portrait, -1 for none
 */
void
lf_npc_set_appearance(
	LfNpc          *self,
	LfRace          race,
	LfMobileGender  gender,
	gint            archive,
	gint            record,
	gint            face
);

/**
 * lf_npc_get_flat:
 * @self: an #LfNpc
 * @archive: (out) (optional): the TEXTURE archive
 * @record: (out) (optional): the record
 *
 * Returns: %TRUE when the person has a billboard
 */
gboolean
lf_npc_get_flat(
	LfNpc *self,
	gint  *archive,
	gint  *record
);

/**
 * lf_npc_get_face:
 * @self: an #LfNpc
 *
 * Returns: the portrait index of the talk window, -1 for none
 */
gint
lf_npc_get_face(LfNpc *self);

/**
 * lf_npc_get_position:
 * @self: an #LfNpc
 * @out: (out caller-allocates) (array fixed-size=3): feet, engine space
 */
void
lf_npc_get_position(
	LfNpc  *self,
	gfloat *out
);

/**
 * lf_npc_set_position:
 * @self: an #LfNpc
 * @position: (array fixed-size=3): feet, engine space
 */
void
lf_npc_set_position(
	LfNpc        *self,
	const gfloat *position
);

/**
 * lf_npc_get_building_key:
 * @self: an #LfNpc
 *
 * Returns: the packed key of the building the person is in
 *   (lf_building_directory_make_key()), %LF_BUILDING_KEY_NONE outside
 */
gint
lf_npc_get_building_key(LfNpc *self);

/**
 * lf_npc_set_building_key:
 * @self: an #LfNpc
 * @key: a packed building key or %LF_BUILDING_KEY_NONE
 */
void
lf_npc_set_building_key(
	LfNpc *self,
	gint   key
);

/**
 * lf_npc_get_service:
 * @self: an #LfNpc
 *
 * What clicking the person offers by default: the owner of a shop
 * trades, a guild member serves, a banker banks, an innkeeper rents
 * rooms, everyone else talks (set by #LfNpcManager from the building
 * and the faction).
 *
 * Returns: the service
 */
LfNpcService
lf_npc_get_service(LfNpc *self);

/**
 * lf_npc_set_service:
 * @self: an #LfNpc
 * @service: the service
 */
void
lf_npc_set_service(
	LfNpc        *self,
	LfNpcService  service
);

/**
 * lf_npc_is_dead:
 * @self: an #LfNpc
 *
 * Returns: %TRUE once the person was killed (mobile townsfolk can be)
 */
gboolean
lf_npc_is_dead(LfNpc *self);

/**
 * lf_npc_kill:
 * @self: an #LfNpc
 *
 * Marks the person dead (the manager removes the billboard; the crime
 * system decides whether it was murder).
 */
void
lf_npc_kill(LfNpc *self);

/**
 * lf_npc_set_quest_person:
 * @self: an #LfNpc
 * @uid: the quest run, 0 to clear
 * @resource: the Person resource index in the quest
 *
 * Marks the person as a quest's Person resource (U6.7).
 */
void
lf_npc_set_quest_person(
	LfNpc   *self,
	guint64  uid,
	guint    resource
);

/**
 * lf_npc_get_quest_person:
 * @self: an #LfNpc
 * @uid: (out) (optional): the quest run
 * @resource: (out) (optional): the resource index
 *
 * Returns: %TRUE when the person is a quest's Person
 */
gboolean
lf_npc_get_quest_person(
	LfNpc   *self,
	guint64 *uid,
	guint   *resource
);

G_END_DECLS

#endif /* LF_NPC_H */
