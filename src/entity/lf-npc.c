/*
 * lf-npc.c - a person of a town: shopkeepers, guild members, townsfolk, guards
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0): the record is real (every unit codes against it);
 * U6.3 (m6-npcs) fills it from Daggerfall Unity's StaticNPC and
 * MobilePersonNPC rules (MIT License, Copyright (C) 2009-2023 Daggerfall
 * Workshop) in #LfNpcManager.  The second half of this file holds those
 * rules (lf-npc-private.h): name seeds, races and genders of StaticNPC,
 * RDBLayout.IsNPCFlat, TextureReader.IsChildNPCTexture, the default
 * service of PlayerActivate.StaticNPCClick, the closed-building rule of
 * DaggerfallInterior.AddPeople and the townsfolk textures and faces of
 * MobilePersonBillboard and MobilePersonNPC.
 */

#include "librefall.h"
#include "entity/lf-npc-private.h"

#include <math.h>
#include <string.h>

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

/* ------------------------------------------------------------------ */
/* rules (lf-npc-private.h)                                            */
/* ------------------------------------------------------------------ */

/* RDBLayout.NPCFlatArchives */
gboolean
lf_npc_is_people_archive(gint archive)
{
	switch (archive) {
	case 334:
	case 346:
	case 357:
	case 175:
	case 176:
	case 177:
	case 178:
	case 179:
	case 180:
	case 181:
	case 182:
	case 183:
	case 184:
		return TRUE;
	default:
		return FALSE;
	}
}

/* TextureReader.IsChildNPCTexture: the child records of the people archives */
gboolean
lf_npc_is_child_texture(
	gint archive,
	gint record
){
	static const gint temple_people[] = { 3 };
	static const gint medium_common[] = { 4, 5, 6, 18, 36, 37, 38, 42, 43, 52, 53 };
	static const gint flat_people2[] = { 15 };
	static const gint test_big_flats[] = { 4, 5, 6, 7, 19, 37, 38, 39, 43, 44, 53, 54 };
	static const gint kludge_town[] = { 3 };
	static const gint daggerfall_people[] = { 2, 3, 6, 9, 12 };
	static const gint wayrest_people[] = { 2, 3, 12, 15, 16, 18 };
	static const gint sentinel_people[] = { 5, 6, 7, 8 };
	const gint *list;
	guint n;
	guint i;

	switch (archive) {
	case 181:
		list = temple_people;
		n = G_N_ELEMENTS(temple_people);
		break;
	case 182:
		list = medium_common;
		n = G_N_ELEMENTS(medium_common);
		break;
	case 184:
		list = flat_people2;
		n = G_N_ELEMENTS(flat_people2);
		break;
	case 186:
		list = test_big_flats;
		n = G_N_ELEMENTS(test_big_flats);
		break;
	case 197:
		list = kludge_town;
		n = G_N_ELEMENTS(kludge_town);
		break;
	case 334:
		list = daggerfall_people;
		n = G_N_ELEMENTS(daggerfall_people);
		break;
	case 346:
		list = wayrest_people;
		n = G_N_ELEMENTS(wayrest_people);
		break;
	case 357:
		list = sentinel_people;
		n = G_N_ELEMENTS(sentinel_people);
		break;
	default:
		return FALSE;
	}
	for (i = 0; i < n; i++) {
		if (list[i] == record)
			return TRUE;
	}
	return FALSE;
}

/* StaticNPC.GetPositionHash (C#: shifts bind tighter than xor) */
gint
lf_npc_position_hash(
	gint x,
	gint y,
	gint z
){
	return (gint)((guint)x ^ ((guint)y << 2) ^ (guint)(z >> 2));
}

/* StaticNPC.SetLayoutData: (int)position ^ (buildingKey + locationIndex) */
gint
lf_npc_name_seed(
	gint64 position,
	gint   building_key,
	gint   location_index
){
	gint key;

	key = building_key == LF_BUILDING_KEY_NONE ? 0 : building_key;
	return (gint)((guint32)position ^ (guint32)(key + location_index));
}

LfMobileGender
lf_npc_gender_from_flags(guint flags)
{
	return (flags & LF_NPC_FLAG_FEMALE) != 0 ? LF_MOBILE_GENDER_FEMALE : LF_MOBILE_GENDER_MALE;
}

LfMobileGender
lf_npc_gender_from_flats_cfg(
	const gchar    *gender,
	LfMobileGender  fallback
){
	if (gender == NULL || gender[0] == '\0')
		return fallback;
	return strchr(gender, '2') != NULL ? LF_MOBILE_GENDER_FEMALE : LF_MOBILE_GENDER_MALE;
}

/* FactionFile.FactionRaces: 0 Nord, 1 Khajiit, 2 Redguard, 3 Breton, 4 Argonian,
 * 5 Wood Elf, 6 High Elf, 7 Dark Elf; anything else has no playable race */
LfRace
lf_npc_race_from_faction_race(gint faction_race)
{
	switch (faction_race) {
	case 0:
		return LF_RACE_NORD;
	case 1:
		return LF_RACE_KHAJIIT;
	case 2:
		return LF_RACE_REDGUARD;
	case 3:
		return LF_RACE_BRETON;
	case 4:
		return LF_RACE_ARGONIAN;
	case 5:
		return LF_RACE_WOOD_ELF;
	case 6:
		return LF_RACE_HIGH_ELF;
	case 7:
		return LF_RACE_DARK_ELF;
	default:
		return LF_RACE_NONE;
	}
}

/* MapsFile.RegionRaces is 0 (Breton) or 1 (Redguard); Races counts from 1 */
LfRace
lf_npc_region_race(gint region)
{
	gint race;

	race = region >= 0 ? lf_maps_file_get_region_race((guint)region) : -1;
	return race == 1 ? LF_RACE_REDGUARD : LF_RACE_BRETON;
}

LfNameBank
lf_npc_region_name_bank(gint region)
{
	gint race;

	race = region >= 0 ? lf_maps_file_get_region_race((guint)region) : -1;
	return race == 1 ? LF_NAME_BANK_REDGUARD : LF_NAME_BANK_BRETON;
}

LfRace
lf_npc_race_for_faction(
	const LfFactionData *faction,
	gint                 region
){
	LfRace race;

	race = faction != NULL && faction->id != 0 ? lf_npc_race_from_faction_race(faction->race)
	                                            : LF_RACE_NONE;
	return race != LF_RACE_NONE ? race : lf_npc_region_race(region);
}

/* RMBLayout.IsShop */
gboolean
lf_npc_building_is_shop(gint building_type)
{
	switch (building_type) {
	case LF_BUILDING_TYPE_ALCHEMIST:
	case LF_BUILDING_TYPE_ARMORER:
	case LF_BUILDING_TYPE_BOOKSELLER:
	case LF_BUILDING_TYPE_CLOTHING_STORE:
	case LF_BUILDING_TYPE_FURNITURE_STORE:
	case LF_BUILDING_TYPE_GEM_STORE:
	case LF_BUILDING_TYPE_GENERAL_STORE:
	case LF_BUILDING_TYPE_PAWN_SHOP:
	case LF_BUILDING_TYPE_WEAPON_SMITH:
		return TRUE;
	default:
		return FALSE;
	}
}

/* Temple.Divines: Arkay 21, Zenithar 22, Mara 24, Akatosh 26, Julianos 27,
 * Dibella 29, Stendarr 33, Kynareth 35 */
gboolean
lf_npc_faction_is_divine(gint faction_id)
{
	switch (faction_id) {
	case 21:
	case 22:
	case 24:
	case 26:
	case 27:
	case 29:
	case 33:
	case 35:
		return TRUE;
	default:
		return FALSE;
	}
}

/*
 * lf_npc_default_service:
 * PlayerActivate.StaticNPCClick, reduced to the service a click offers.
 * A person whose faction is unknown talks.
 */
LfNpcService
lf_npc_default_service(
	const LfFactionData *faction,
	gboolean             has_guild_services,
	gint                 building_type,
	const LfFactionData *building_faction
){
	gint building_group;
	gint building_faction_id;

	if (faction == NULL)
		return LF_NPC_SERVICE_TALK;

	building_group = building_faction != NULL ? building_faction->ggroup : LF_GUILD_GROUP_NONE;
	building_faction_id = building_faction != NULL ? building_faction->id : 0;

	/* --- guild services --- */
	if (has_guild_services) {
		if (building_group == LF_GUILD_GROUP_NONE) {
			/* a holy order member outside a divine temple, or the
			 * spymaster outside a faction building, only talks */
			if ((faction->ggroup == LF_GUILD_GROUP_HOLY_ORDER &&
			     !lf_npc_faction_is_divine(building_faction_id)) ||
			    (faction->id == LF_NPC_FACTION_TG_SPYMASTER && building_faction_id == 0))
				return LF_NPC_SERVICE_TALK;
		}
		return LF_NPC_SERVICE_GUILD;
	}

	/* --- merchants: by the building they stand in --- */
	if (faction->sgroup == LF_SOCIAL_GROUP_MERCHANTS) {
		if (lf_npc_building_is_shop(building_type))
			return LF_NPC_SERVICE_MERCHANT;
		if (building_type == LF_BUILDING_TYPE_BANK)
			return LF_NPC_SERVICE_BANK;
		if (building_type == LF_BUILDING_TYPE_TAVERN)
			return LF_NPC_SERVICE_TAVERN;
		return LF_NPC_SERVICE_TALK;
	}

	/* --- witches covens: their own service popup (the guild window) --- */
	if (faction->type == LF_FACTION_TYPE_WITCHES_COVEN)
		return LF_NPC_SERVICE_GUILD;

	return LF_NPC_SERVICE_TALK;
}

/* DaggerfallInterior.AddPeople's closed-building rule */
gboolean
lf_npc_people_hidden(
	gint     building_type,
	gboolean open,
	gboolean hall_access_anytime,
	gboolean member_of_house_faction,
	gint     building_faction_id
){
	gboolean tg_db_house;

	if (open)
		return FALSE;
	if (lf_npc_building_is_shop(building_type))
		return TRUE;
	if (building_type < 0 || building_type > LF_BUILDING_TYPE_HOUSE4)
		return FALSE;
	if (building_type == LF_BUILDING_TYPE_GUILD_HALL && hall_access_anytime)
		return FALSE;
	tg_db_house = building_type == LF_BUILDING_TYPE_HOUSE2 && building_faction_id != 0 &&
	              member_of_house_faction;
	return !tg_db_house;
}

/* --- townsfolk --- */

LfRace
lf_npc_mobile_display_race(LfRace race)
{
	return (race == LF_RACE_REDGUARD || race == LF_RACE_NORD) ? race : LF_RACE_BRETON;
}

/* PopulationManager.GetEntityRace: Redguard and Nord climates, else Breton */
LfRace
lf_npc_mobile_population_race(gint climate_people)
{
	switch (climate_people) {
	case 0:
		return LF_RACE_NORD;
	case 2:
		return LF_RACE_REDGUARD;
	default:
		return LF_RACE_BRETON;
	}
}

/* MobilePersonBillboard's texture tables, per race, gender and outfit */
gint
lf_npc_mobile_archive(
	LfRace          race,
	LfMobileGender  gender,
	gint            variant,
	gboolean        guard
){
	static const gint male_redguard[LF_NPC_OUTFIT_VARIANTS] = { 381, 382, 383, 384 };
	static const gint female_redguard[LF_NPC_OUTFIT_VARIANTS] = { 395, 396, 397, 398 };
	static const gint male_nord[LF_NPC_OUTFIT_VARIANTS] = { 387, 388, 389, 390 };
	static const gint female_nord[LF_NPC_OUTFIT_VARIANTS] = { 392, 393, 451, 452 };
	static const gint male_breton[LF_NPC_OUTFIT_VARIANTS] = { 385, 386, 391, 394 };
	static const gint female_breton[LF_NPC_OUTFIT_VARIANTS] = { 453, 454, 455, 456 };
	const gint *table;
	gboolean female;

	if (guard)
		return LF_NPC_GUARD_ARCHIVE;
	female = gender == LF_MOBILE_GENDER_FEMALE;
	switch (lf_npc_mobile_display_race(race)) {
	case LF_RACE_REDGUARD:
		table = female ? female_redguard : male_redguard;
		break;
	case LF_RACE_NORD:
		table = female ? female_nord : male_nord;
		break;
	default:
		table = female ? female_breton : male_breton;
		break;
	}
	return table[CLAMP(variant, 0, LF_NPC_OUTFIT_VARIANTS - 1)];
}

/* MobilePersonNPC's face record tables plus the face variant */
gint
lf_npc_mobile_face(
	LfRace          race,
	LfMobileGender  gender,
	gint            variant,
	gint            face_variant
){
	static const gint male_redguard[LF_NPC_OUTFIT_VARIANTS] = { 336, 312, 336, 312 };
	static const gint female_redguard[LF_NPC_OUTFIT_VARIANTS] = { 144, 144, 120, 96 };
	static const gint male_nord[LF_NPC_OUTFIT_VARIANTS] = { 240, 264, 168, 192 };
	static const gint female_nord[LF_NPC_OUTFIT_VARIANTS] = { 72, 0, 48, 0 };
	static const gint male_breton[LF_NPC_OUTFIT_VARIANTS] = { 192, 216, 288, 240 };
	static const gint female_breton[LF_NPC_OUTFIT_VARIANTS] = { 72, 72, 24, 72 };
	const gint *table;
	gboolean female;

	female = gender == LF_MOBILE_GENDER_FEMALE;
	switch (lf_npc_mobile_display_race(race)) {
	case LF_RACE_REDGUARD:
		table = female ? female_redguard : male_redguard;
		break;
	case LF_RACE_NORD:
		table = female ? female_nord : male_nord;
		break;
	default:
		table = female ? female_breton : male_breton;
		break;
	}
	return table[CLAMP(variant, 0, LF_NPC_OUTFIT_VARIANTS - 1)] +
	       CLAMP(face_variant, 0, LF_NPC_FACE_VARIANTS - 1);
}

/* MobilePersonBillboard.MoveAnims: five records, three mirrored */
void
lf_npc_mobile_view(
	gint      orientation,
	gint     *record,
	gboolean *flip
){
	static const gint records[8] = { 0, 1, 2, 3, 4, 3, 2, 1 };
	static const gboolean flips[8] = { FALSE, FALSE, FALSE, FALSE, FALSE, TRUE, TRUE, TRUE };
	gint o;

	o = ((orientation % 8) + 8) % 8;
	if (record != NULL)
		*record = records[o];
	if (flip != NULL)
		*flip = flips[o];
}

/*
 * lf_npc_view_orientation:
 * As LfMobileBillboard: the signed angle between the person's heading
 * and the direction to the viewer, in eighths, counted the way the
 * sprite records are stored.
 */
gint
lf_npc_view_orientation(
	const gfloat *position,
	gfloat        yaw,
	const gfloat *viewer
){
	gfloat rad;
	gfloat forward_x;
	gfloat forward_z;
	gfloat dx;
	gfloat dz;
	gfloat along;
	gfloat right;
	gfloat angle;
	gint orientation;

	g_return_val_if_fail(position != NULL && viewer != NULL, 0);

	rad = yaw * (gfloat)G_PI / 180.0f;
	forward_x = sinf(rad);
	forward_z = cosf(rad);
	dx = viewer[0] - position[0];
	dz = viewer[2] - position[2];
	along = dx * forward_x + dz * forward_z;
	right = dx * -forward_z + dz * forward_x;
	angle = (dx == 0.0f && dz == 0.0f) ? 0.0f : atan2f(right, along) * 180.0f / (gfloat)G_PI;
	orientation = -(gint)lroundf(angle / 45.0f);
	return ((orientation % 8) + 8) % 8;
}
