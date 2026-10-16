/*
 * lf-npc.c - a person of a town: shopkeepers, guild members, townsfolk, guards
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0): the record is real (every unit codes against it);
 * U6.3 (m6-npcs) fills it from Daggerfall Unity's StaticNPC and
 * MobilePersonNPC rules (MIT License, Copyright (C) 2009-2023 Daggerfall
 * Workshop) in #LfNpcManager and may add behaviour here.
 */

#include "librefall.h"

struct _LfNpc {
	GObject         parent_instance;

	LfNpcKind       kind;
	guint64         load_id;
	gchar          *name;
	gint            faction_id;
	LfRace          race;
	LfMobileGender  gender;
	gint            archive;     /* -1: no billboard */
	gint            record;
	gint            face;        /* -1: no portrait */
	gfloat          position[3];
	gint            building_key;
	LfNpcService    service;
	gboolean        dead;
	guint64         quest_uid;   /* 0: not a quest person */
	guint           quest_resource;
};

G_DEFINE_FINAL_TYPE(LfNpc, lf_npc, G_TYPE_OBJECT)

static void
lf_npc_finalize(GObject *object)
{
	LfNpc *self;

	self = LF_NPC(object);
	g_free(self->name);
	G_OBJECT_CLASS(lf_npc_parent_class)->finalize(object);
}

static void
lf_npc_class_init(LfNpcClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_npc_finalize;
}

static void
lf_npc_init(LfNpc *self)
{
	self->race = LF_RACE_BRETON;
	self->gender = LF_MOBILE_GENDER_MALE;
	self->archive = -1;
	self->record = -1;
	self->face = -1;
	self->building_key = LF_BUILDING_KEY_NONE;
	self->service = LF_NPC_SERVICE_TALK;
}

LfNpc *
lf_npc_new(
	LfNpcKind kind,
	guint64   load_id
){
	LfNpc *self;

	self = (LfNpc *)g_object_new(LF_TYPE_NPC, NULL);
	self->kind = kind;
	self->load_id = load_id;
	if (kind == LF_NPC_KIND_GUARD)
		self->service = LF_NPC_SERVICE_NONE;
	return self;
}

LfNpcKind
lf_npc_get_kind(LfNpc *self)
{
	g_return_val_if_fail(LF_IS_NPC(self), LF_NPC_KIND_STATIC);

	return self->kind;
}

guint64
lf_npc_get_load_id(LfNpc *self)
{
	g_return_val_if_fail(LF_IS_NPC(self), 0);

	return self->load_id;
}

const gchar *
lf_npc_get_name(LfNpc *self)
{
	g_return_val_if_fail(LF_IS_NPC(self), NULL);

	return self->name;
}

void
lf_npc_set_name(
	LfNpc       *self,
	const gchar *name
){
	g_return_if_fail(LF_IS_NPC(self));

	g_free(self->name);
	self->name = g_strdup(name);
}

gint
lf_npc_get_faction_id(LfNpc *self)
{
	g_return_val_if_fail(LF_IS_NPC(self), 0);

	return self->faction_id;
}

void
lf_npc_set_faction_id(
	LfNpc *self,
	gint   faction_id
){
	g_return_if_fail(LF_IS_NPC(self));

	self->faction_id = faction_id;
}

LfRace
lf_npc_get_race(LfNpc *self)
{
	g_return_val_if_fail(LF_IS_NPC(self), LF_RACE_BRETON);

	return self->race;
}

LfMobileGender
lf_npc_get_gender(LfNpc *self)
{
	g_return_val_if_fail(LF_IS_NPC(self), LF_MOBILE_GENDER_MALE);

	return self->gender;
}

void
lf_npc_set_appearance(
	LfNpc          *self,
	LfRace          race,
	LfMobileGender  gender,
	gint            archive,
	gint            record,
	gint            face
){
	g_return_if_fail(LF_IS_NPC(self));

	self->race = race;
	self->gender = gender;
	self->archive = archive;
	self->record = record;
	self->face = face;
}

gboolean
lf_npc_get_flat(
	LfNpc *self,
	gint  *archive,
	gint  *record
){
	g_return_val_if_fail(LF_IS_NPC(self), FALSE);

	if (archive != NULL)
		*archive = self->archive;
	if (record != NULL)
		*record = self->record;
	return self->archive >= 0 && self->record >= 0;
}

gint
lf_npc_get_face(LfNpc *self)
{
	g_return_val_if_fail(LF_IS_NPC(self), -1);

	return self->face;
}

void
lf_npc_get_position(
	LfNpc  *self,
	gfloat *out
){
	g_return_if_fail(LF_IS_NPC(self));
	g_return_if_fail(out != NULL);

	out[0] = self->position[0];
	out[1] = self->position[1];
	out[2] = self->position[2];
}

void
lf_npc_set_position(
	LfNpc        *self,
	const gfloat *position
){
	g_return_if_fail(LF_IS_NPC(self));
	g_return_if_fail(position != NULL);

	self->position[0] = position[0];
	self->position[1] = position[1];
	self->position[2] = position[2];
}

gint
lf_npc_get_building_key(LfNpc *self)
{
	g_return_val_if_fail(LF_IS_NPC(self), LF_BUILDING_KEY_NONE);

	return self->building_key;
}

void
lf_npc_set_building_key(
	LfNpc *self,
	gint   key
){
	g_return_if_fail(LF_IS_NPC(self));

	self->building_key = key;
}

LfNpcService
lf_npc_get_service(LfNpc *self)
{
	g_return_val_if_fail(LF_IS_NPC(self), LF_NPC_SERVICE_NONE);

	return self->dead ? LF_NPC_SERVICE_NONE : self->service;
}

void
lf_npc_set_service(
	LfNpc        *self,
	LfNpcService  service
){
	g_return_if_fail(LF_IS_NPC(self));

	self->service = service;
}

gboolean
lf_npc_is_dead(LfNpc *self)
{
	g_return_val_if_fail(LF_IS_NPC(self), FALSE);

	return self->dead;
}

void
lf_npc_kill(LfNpc *self)
{
	g_return_if_fail(LF_IS_NPC(self));

	self->dead = TRUE;
}

void
lf_npc_set_quest_person(
	LfNpc   *self,
	guint64  uid,
	guint    resource
){
	g_return_if_fail(LF_IS_NPC(self));

	self->quest_uid = uid;
	self->quest_resource = uid != 0 ? resource : 0;
}

gboolean
lf_npc_get_quest_person(
	LfNpc   *self,
	guint64 *uid,
	guint   *resource
){
	g_return_val_if_fail(LF_IS_NPC(self), FALSE);

	if (uid != NULL)
		*uid = self->quest_uid;
	if (resource != NULL)
		*resource = self->quest_resource;
	return self->quest_uid != 0;
}
