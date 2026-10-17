/*
 * lf-mw-records.c - typed views of Morrowind records
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Field layouts follow the public TES3 record descriptions (UESP,
 * "Morrowind Mod:Mod File Format/<record>").  Each parser checks the
 * record type and the size of its fixed data subrecord (RADT, BYDT,
 * AODT, CTDT, WPDT, NPDT) before reading, and reads through a bounds
 * checked cursor, so a short or corrupted record is an error, never an
 * out-of-bounds read.
 */

#include "librefall.h"
#include "formats/lf-bin-reader-private.h"

#include <string.h>

G_DEFINE_ENUM_TYPE(LfMwBodyPartKind, lf_mw_body_part_kind,
	G_DEFINE_ENUM_VALUE(LF_MW_BODY_PART_KIND_SKIN, "skin"),
	G_DEFINE_ENUM_VALUE(LF_MW_BODY_PART_KIND_CLOTHING, "clothing"),
	G_DEFINE_ENUM_VALUE(LF_MW_BODY_PART_KIND_ARMOR, "armor"))

G_DEFINE_ENUM_TYPE(LfMwBodyPartIndex, lf_mw_body_part_index,
	G_DEFINE_ENUM_VALUE(LF_MW_BODY_PART_HEAD, "head"),
	G_DEFINE_ENUM_VALUE(LF_MW_BODY_PART_HAIR, "hair"),
	G_DEFINE_ENUM_VALUE(LF_MW_BODY_PART_NECK, "neck"),
	G_DEFINE_ENUM_VALUE(LF_MW_BODY_PART_CHEST, "chest"),
	G_DEFINE_ENUM_VALUE(LF_MW_BODY_PART_GROIN, "groin"),
	G_DEFINE_ENUM_VALUE(LF_MW_BODY_PART_HAND, "hand"),
	G_DEFINE_ENUM_VALUE(LF_MW_BODY_PART_WRIST, "wrist"),
	G_DEFINE_ENUM_VALUE(LF_MW_BODY_PART_FOREARM, "forearm"),
	G_DEFINE_ENUM_VALUE(LF_MW_BODY_PART_UPPER_ARM, "upper-arm"),
	G_DEFINE_ENUM_VALUE(LF_MW_BODY_PART_FOOT, "foot"),
	G_DEFINE_ENUM_VALUE(LF_MW_BODY_PART_ANKLE, "ankle"),
	G_DEFINE_ENUM_VALUE(LF_MW_BODY_PART_KNEE, "knee"),
	G_DEFINE_ENUM_VALUE(LF_MW_BODY_PART_UPPER_LEG, "upper-leg"),
	G_DEFINE_ENUM_VALUE(LF_MW_BODY_PART_CLAVICLE, "clavicle"),
	G_DEFINE_ENUM_VALUE(LF_MW_BODY_PART_TAIL, "tail"))

G_DEFINE_ENUM_TYPE(LfMwPartSlot, lf_mw_part_slot,
	G_DEFINE_ENUM_VALUE(LF_MW_PART_SLOT_HEAD, "head"),
	G_DEFINE_ENUM_VALUE(LF_MW_PART_SLOT_HAIR, "hair"),
	G_DEFINE_ENUM_VALUE(LF_MW_PART_SLOT_NECK, "neck"),
	G_DEFINE_ENUM_VALUE(LF_MW_PART_SLOT_CUIRASS, "cuirass"),
	G_DEFINE_ENUM_VALUE(LF_MW_PART_SLOT_GROIN, "groin"),
	G_DEFINE_ENUM_VALUE(LF_MW_PART_SLOT_SKIRT, "skirt"),
	G_DEFINE_ENUM_VALUE(LF_MW_PART_SLOT_RIGHT_HAND, "right-hand"),
	G_DEFINE_ENUM_VALUE(LF_MW_PART_SLOT_LEFT_HAND, "left-hand"),
	G_DEFINE_ENUM_VALUE(LF_MW_PART_SLOT_RIGHT_WRIST, "right-wrist"),
	G_DEFINE_ENUM_VALUE(LF_MW_PART_SLOT_LEFT_WRIST, "left-wrist"),
	G_DEFINE_ENUM_VALUE(LF_MW_PART_SLOT_SHIELD, "shield"),
	G_DEFINE_ENUM_VALUE(LF_MW_PART_SLOT_RIGHT_FOREARM, "right-forearm"),
	G_DEFINE_ENUM_VALUE(LF_MW_PART_SLOT_LEFT_FOREARM, "left-forearm"),
	G_DEFINE_ENUM_VALUE(LF_MW_PART_SLOT_RIGHT_UPPER_ARM, "right-upper-arm"),
	G_DEFINE_ENUM_VALUE(LF_MW_PART_SLOT_LEFT_UPPER_ARM, "left-upper-arm"),
	G_DEFINE_ENUM_VALUE(LF_MW_PART_SLOT_RIGHT_FOOT, "right-foot"),
	G_DEFINE_ENUM_VALUE(LF_MW_PART_SLOT_LEFT_FOOT, "left-foot"),
	G_DEFINE_ENUM_VALUE(LF_MW_PART_SLOT_RIGHT_ANKLE, "right-ankle"),
	G_DEFINE_ENUM_VALUE(LF_MW_PART_SLOT_LEFT_ANKLE, "left-ankle"),
	G_DEFINE_ENUM_VALUE(LF_MW_PART_SLOT_RIGHT_KNEE, "right-knee"),
	G_DEFINE_ENUM_VALUE(LF_MW_PART_SLOT_LEFT_KNEE, "left-knee"),
	G_DEFINE_ENUM_VALUE(LF_MW_PART_SLOT_RIGHT_UPPER_LEG, "right-upper-leg"),
	G_DEFINE_ENUM_VALUE(LF_MW_PART_SLOT_LEFT_UPPER_LEG, "left-upper-leg"),
	G_DEFINE_ENUM_VALUE(LF_MW_PART_SLOT_RIGHT_PAULDRON, "right-pauldron"),
	G_DEFINE_ENUM_VALUE(LF_MW_PART_SLOT_LEFT_PAULDRON, "left-pauldron"),
	G_DEFINE_ENUM_VALUE(LF_MW_PART_SLOT_WEAPON, "weapon"),
	G_DEFINE_ENUM_VALUE(LF_MW_PART_SLOT_TAIL, "tail"))

/* --- shared helpers --- */

static gboolean
check_type(
	LfMwRecord   *record,
	const gchar  *type,
	GError      **error
){
	if (strcmp(lf_mw_record_get_type_name(record), type) == 0)
		return TRUE;
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
	            "expected a %s record, got %s", type, lf_mw_record_get_type_name(record));
	return FALSE;
}

/*
 * fixed_data:
 * The data subrecord @sub of @record, at least @min_size bytes, or NULL
 * with an error naming the record.
 */
static GBytes *
fixed_data(
	LfMwRecord   *record,
	const gchar  *sub,
	gsize         min_size,
	GError      **error
){
	GBytes *bytes;

	bytes = lf_mw_record_get_data(record, sub);
	if (bytes == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s \"%s\" has no %s", lf_mw_record_get_type_name(record),
		            lf_mw_record_get_id(record) != NULL ? lf_mw_record_get_id(record) : "?", sub);
		return NULL;
	}
	if (g_bytes_get_size(bytes) < min_size) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s \"%s\": %s is %" G_GSIZE_FORMAT " bytes, expected %" G_GSIZE_FORMAT,
		            lf_mw_record_get_type_name(record),
		            lf_mw_record_get_id(record) != NULL ? lf_mw_record_get_id(record) : "?",
		            sub, g_bytes_get_size(bytes), min_size);
		g_bytes_unref(bytes);
		return NULL;
	}
	return bytes;
}

static void
reader_for(
	LfBinReader *r,
	GBytes      *bytes
){
	gsize size;
	const guint8 *data;

	data = (const guint8 *)g_bytes_get_data(bytes, &size);
	lf_bin_reader_init(r, data, size);
}

/* a fixed-size, NUL-padded Windows-1252 name as UTF-8 */
static gchar *
fixed_text(
	LfBinReader *r,
	gsize        size
){
	g_autofree gchar *raw = NULL;
	gchar *converted;

	raw = lf_bin_reader_fixed_string(r, size);
	if (raw == NULL)
		return NULL;
	converted = g_convert(raw, -1, "UTF-8", "WINDOWS-1252", NULL, NULL, NULL);
	return converted != NULL ? converted : g_utf8_make_valid(raw, -1);
}

static gchar *
id_of(LfMwRecord *record)
{
	return g_strdup(lf_mw_record_get_id(record));
}

/*
 * read_parts:
 * The INDX / BNAM / CNAM list of armour and clothing: every INDX starts
 * an entry, the BNAM and CNAM right after it name its male and female
 * body parts.
 */
static LfMwPartRef *
read_parts(
	LfMwRecord *record,
	guint      *out_count
){
	GArray *parts;
	guint i;

	parts = g_array_new(FALSE, TRUE, sizeof(LfMwPartRef));
	for (i = 0; i < lf_mw_record_get_subrecord_count(record); i++) {
		const gchar *type;
		g_autoptr(GBytes) data = NULL;
		const guint8 *bytes;
		gsize size;

		type = lf_mw_record_get_subrecord_type(record, i);
		data = lf_mw_record_get_subrecord_data(record, i);
		bytes = (const guint8 *)g_bytes_get_data(data, &size);
		if (strcmp(type, "INDX") == 0 && size >= 1) {
			LfMwPartRef ref;

			memset(&ref, 0, sizeof ref);
			ref.slot = (LfMwPartSlot)MIN(bytes[0], (guint8)LF_MW_PART_SLOT_TAIL);
			g_array_append_val(parts, ref);
		} else if (parts->len > 0 && (strcmp(type, "BNAM") == 0 || strcmp(type, "CNAM") == 0)) {
			LfMwPartRef *last;
			LfBinReader r;
			gchar **slot;

			last = &g_array_index(parts, LfMwPartRef, parts->len - 1);
			slot = type[0] == 'B' ? &last->male : &last->female;
			lf_bin_reader_init(&r, bytes, size);
			g_free(*slot);
			*slot = fixed_text(&r, size);
		}
	}
	*out_count = parts->len;
	return (LfMwPartRef *)g_array_free(parts, parts->len == 0);
}

static void
free_parts(
	LfMwPartRef *parts,
	guint        n
){
	guint i;

	for (i = 0; i < n; i++) {
		g_free(parts[i].male);
		g_free(parts[i].female);
	}
	g_free(parts);
}

/* every NPCO entry: a 32-bit count and a 32-byte item id */
static LfMwInventoryItem *
read_items(
	LfMwRecord *record,
	guint      *out_count
){
	GArray *items;
	guint i;

	items = g_array_new(FALSE, TRUE, sizeof(LfMwInventoryItem));
	for (i = 0; i < lf_mw_record_get_subrecord_count(record); i++) {
		g_autoptr(GBytes) data = NULL;
		LfBinReader r;
		LfMwInventoryItem item;

		if (strcmp(lf_mw_record_get_subrecord_type(record, i), "NPCO") != 0)
			continue;
		data = lf_mw_record_get_subrecord_data(record, i);
		if (g_bytes_get_size(data) < 36)
			continue;
		reader_for(&r, data);
		item.count = lf_bin_reader_i32(&r);
		item.id = fixed_text(&r, 32);
		g_array_append_val(items, item);
	}
	*out_count = items->len;
	return (LfMwInventoryItem *)g_array_free(items, items->len == 0);
}

static void
free_items(
	LfMwInventoryItem *items,
	guint              n
){
	guint i;

	for (i = 0; i < n; i++)
		g_free(items[i].id);
	g_free(items);
}

/* the ref/unref pair and boxed type of one record struct */
#define LF_MW_DEFINE_RECORD_BOXED(TypeName, type_name, free_body) \
	G_DEFINE_BOXED_TYPE(TypeName, type_name, type_name##_ref, type_name##_unref) \
	TypeName * \
	type_name##_ref(TypeName *self) \
	{ \
		g_return_val_if_fail(self != NULL, NULL); \
		g_atomic_int_inc(&self->ref_count); \
		return self; \
	} \
	void \
	type_name##_unref(TypeName *self) \
	{ \
		g_return_if_fail(self != NULL); \
		if (!g_atomic_int_dec_and_test(&self->ref_count)) \
			return; \
		free_body \
		g_free(self); \
	}

/* --- RACE --- */

LF_MW_DEFINE_RECORD_BOXED(LfMwRace, lf_mw_race,
	g_free(self->id); g_free(self->name); g_free(self->description);
	g_strfreev(self->spells);)

LfMwRace *
lf_mw_race_new_from_record(
	LfMwRecord  *record,
	GError     **error
){
	g_autoptr(GBytes) radt = NULL;
	g_autoptr(GStrvBuilder) spells = NULL;
	LfBinReader r;
	LfMwRace *self;
	guint i;

	g_return_val_if_fail(record != NULL, NULL);

	if (!check_type(record, "RACE", error))
		return NULL;
	radt = fixed_data(record, "RADT", 140, error);
	if (radt == NULL)
		return NULL;

	self = g_new0(LfMwRace, 1);
	self->ref_count = 1;
	self->id = id_of(record);
	self->name = lf_mw_record_dup_string(record, "FNAM");
	self->description = lf_mw_record_dup_string(record, "DESC");

	/* seven (skill, bonus) pairs, eight (male, female) attributes,
	 * heights and weights (male, female), flags */
	reader_for(&r, radt);
	for (i = 0; i < 7; i++) {
		self->skill_ids[i] = lf_bin_reader_i32(&r);
		self->skill_bonuses[i] = lf_bin_reader_i32(&r);
	}
	for (i = 0; i < 8; i++) {
		self->attributes_male[i] = lf_bin_reader_i32(&r);
		self->attributes_female[i] = lf_bin_reader_i32(&r);
	}
	self->height_male = lf_bin_reader_f32(&r);
	self->height_female = lf_bin_reader_f32(&r);
	self->weight_male = lf_bin_reader_f32(&r);
	self->weight_female = lf_bin_reader_f32(&r);
	self->flags = lf_bin_reader_u32(&r);

	spells = g_strv_builder_new();
	for (i = 0; i < lf_mw_record_get_subrecord_count(record); i++) {
		g_autoptr(GBytes) data = NULL;
		g_autofree gchar *spell = NULL;
		LfBinReader s;

		if (strcmp(lf_mw_record_get_subrecord_type(record, i), "NPCS") != 0)
			continue;
		data = lf_mw_record_get_subrecord_data(record, i);
		reader_for(&s, data);
		spell = fixed_text(&s, g_bytes_get_size(data));
		if (spell != NULL && spell[0] != '\0')
			g_strv_builder_add(spells, spell);
	}
	self->spells = g_strv_builder_end(spells);
	return self;
}

/* --- BODY --- */

LF_MW_DEFINE_RECORD_BOXED(LfMwBodyPart, lf_mw_body_part,
	g_free(self->id); g_free(self->model); g_free(self->race);)

LfMwBodyPart *
lf_mw_body_part_new_from_record(
	LfMwRecord  *record,
	GError     **error
){
	g_autoptr(GBytes) bydt = NULL;
	const guint8 *b;
	LfMwBodyPart *self;

	g_return_val_if_fail(record != NULL, NULL);

	if (!check_type(record, "BODY", error))
		return NULL;
	bydt = fixed_data(record, "BYDT", 4, error);
	if (bydt == NULL)
		return NULL;
	b = (const guint8 *)g_bytes_get_data(bydt, NULL);
	if (b[0] > LF_MW_BODY_PART_TAIL || b[3] > LF_MW_BODY_PART_KIND_ARMOR) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "BODY \"%s\": part %u / type %u out of range",
		            lf_mw_record_get_id(record) != NULL ? lf_mw_record_get_id(record) : "?",
		            b[0], b[3]);
		return NULL;
	}

	self = g_new0(LfMwBodyPart, 1);
	self->ref_count = 1;
	self->id = id_of(record);
	self->model = lf_mw_record_dup_string(record, "MODL");
	self->race = lf_mw_record_dup_string(record, "FNAM");
	self->part = (LfMwBodyPartIndex)b[0];
	self->vampire = b[1] != 0;
	self->flags = b[2];
	self->kind = (LfMwBodyPartKind)b[3];
	return self;
}

/* --- ARMO --- */

LF_MW_DEFINE_RECORD_BOXED(LfMwArmor, lf_mw_armor,
	g_free(self->id); g_free(self->name); g_free(self->model); g_free(self->icon);
	g_free(self->script); g_free(self->enchantment); free_parts(self->parts, self->n_parts);)

LfMwArmor *
lf_mw_armor_new_from_record(
	LfMwRecord  *record,
	GError     **error
){
	g_autoptr(GBytes) aodt = NULL;
	LfBinReader r;
	LfMwArmor *self;

	g_return_val_if_fail(record != NULL, NULL);

	if (!check_type(record, "ARMO", error))
		return NULL;
	aodt = fixed_data(record, "AODT", 24, error);
	if (aodt == NULL)
		return NULL;

	self = g_new0(LfMwArmor, 1);
	self->ref_count = 1;
	self->id = id_of(record);
	self->name = lf_mw_record_dup_string(record, "FNAM");
	self->model = lf_mw_record_dup_string(record, "MODL");
	self->icon = lf_mw_record_dup_string(record, "ITEX");
	self->script = lf_mw_record_dup_string(record, "SCRI");
	self->enchantment = lf_mw_record_dup_string(record, "ENAM");

	reader_for(&r, aodt);
	self->type = lf_bin_reader_i32(&r);
	self->weight = lf_bin_reader_f32(&r);
	self->value = lf_bin_reader_i32(&r);
	self->health = lf_bin_reader_i32(&r);
	self->enchant_points = lf_bin_reader_i32(&r);
	self->armor_rating = lf_bin_reader_i32(&r);
	self->parts = read_parts(record, &self->n_parts);
	return self;
}

/* --- CLOT --- */

LF_MW_DEFINE_RECORD_BOXED(LfMwClothing, lf_mw_clothing,
	g_free(self->id); g_free(self->name); g_free(self->model); g_free(self->icon);
	g_free(self->script); g_free(self->enchantment); free_parts(self->parts, self->n_parts);)

LfMwClothing *
lf_mw_clothing_new_from_record(
	LfMwRecord  *record,
	GError     **error
){
	g_autoptr(GBytes) ctdt = NULL;
	LfBinReader r;
	LfMwClothing *self;

	g_return_val_if_fail(record != NULL, NULL);

	if (!check_type(record, "CLOT", error))
		return NULL;
	ctdt = fixed_data(record, "CTDT", 12, error);
	if (ctdt == NULL)
		return NULL;

	self = g_new0(LfMwClothing, 1);
	self->ref_count = 1;
	self->id = id_of(record);
	self->name = lf_mw_record_dup_string(record, "FNAM");
	self->model = lf_mw_record_dup_string(record, "MODL");
	self->icon = lf_mw_record_dup_string(record, "ITEX");
	self->script = lf_mw_record_dup_string(record, "SCRI");
	self->enchantment = lf_mw_record_dup_string(record, "ENAM");

	reader_for(&r, ctdt);
	self->type = lf_bin_reader_i32(&r);
	self->weight = lf_bin_reader_f32(&r);
	self->value = lf_bin_reader_u16(&r);
	self->enchant_points = lf_bin_reader_u16(&r);
	self->parts = read_parts(record, &self->n_parts);
	return self;
}

/* --- WEAP --- */

LF_MW_DEFINE_RECORD_BOXED(LfMwWeapon, lf_mw_weapon,
	g_free(self->id); g_free(self->name); g_free(self->model); g_free(self->icon);
	g_free(self->script); g_free(self->enchantment);)

LfMwWeapon *
lf_mw_weapon_new_from_record(
	LfMwRecord  *record,
	GError     **error
){
	g_autoptr(GBytes) wpdt = NULL;
	LfBinReader r;
	LfMwWeapon *self;

	g_return_val_if_fail(record != NULL, NULL);

	if (!check_type(record, "WEAP", error))
		return NULL;
	wpdt = fixed_data(record, "WPDT", 32, error);
	if (wpdt == NULL)
		return NULL;

	self = g_new0(LfMwWeapon, 1);
	self->ref_count = 1;
	self->id = id_of(record);
	self->name = lf_mw_record_dup_string(record, "FNAM");
	self->model = lf_mw_record_dup_string(record, "MODL");
	self->icon = lf_mw_record_dup_string(record, "ITEX");
	self->script = lf_mw_record_dup_string(record, "SCRI");
	self->enchantment = lf_mw_record_dup_string(record, "ENAM");

	reader_for(&r, wpdt);
	self->weight = lf_bin_reader_f32(&r);
	self->value = lf_bin_reader_i32(&r);
	self->type = lf_bin_reader_u16(&r);
	self->health = lf_bin_reader_u16(&r);
	self->speed = lf_bin_reader_f32(&r);
	self->reach = lf_bin_reader_f32(&r);
	self->enchant_points = lf_bin_reader_u16(&r);
	self->chop[0] = lf_bin_reader_u8(&r);
	self->chop[1] = lf_bin_reader_u8(&r);
	self->slash[0] = lf_bin_reader_u8(&r);
	self->slash[1] = lf_bin_reader_u8(&r);
	self->thrust[0] = lf_bin_reader_u8(&r);
	self->thrust[1] = lf_bin_reader_u8(&r);
	self->flags = lf_bin_reader_u32(&r);
	return self;
}

/* --- CREA --- */

LF_MW_DEFINE_RECORD_BOXED(LfMwCreature, lf_mw_creature,
	g_free(self->id); g_free(self->name); g_free(self->model); g_free(self->script);
	g_free(self->sound_gen); free_items(self->items, self->n_items);)

static guint32
flag_word(LfMwRecord *record)
{
	g_autoptr(GBytes) flag = NULL;
	LfBinReader r;

	flag = lf_mw_record_get_data(record, "FLAG");
	if (flag == NULL)
		return 0;
	reader_for(&r, flag);
	return lf_bin_reader_u32(&r);
}

LfMwCreature *
lf_mw_creature_new_from_record(
	LfMwRecord  *record,
	GError     **error
){
	g_autoptr(GBytes) npdt = NULL;
	g_autoptr(GBytes) xscl = NULL;
	LfBinReader r;
	LfMwCreature *self;
	guint i;

	g_return_val_if_fail(record != NULL, NULL);

	if (!check_type(record, "CREA", error))
		return NULL;
	npdt = fixed_data(record, "NPDT", 96, error);
	if (npdt == NULL)
		return NULL;

	self = g_new0(LfMwCreature, 1);
	self->ref_count = 1;
	self->id = id_of(record);
	self->name = lf_mw_record_dup_string(record, "FNAM");
	self->model = lf_mw_record_dup_string(record, "MODL");
	self->script = lf_mw_record_dup_string(record, "SCRI");
	self->sound_gen = lf_mw_record_dup_string(record, "CNAM");

	reader_for(&r, npdt);
	self->type = lf_bin_reader_i32(&r);
	self->level = lf_bin_reader_i32(&r);
	for (i = 0; i < 8; i++)
		self->attributes[i] = lf_bin_reader_i32(&r);
	self->health = lf_bin_reader_i32(&r);
	self->magicka = lf_bin_reader_i32(&r);
	self->fatigue = lf_bin_reader_i32(&r);
	self->soul = lf_bin_reader_i32(&r);
	self->combat = lf_bin_reader_i32(&r);
	self->magic = lf_bin_reader_i32(&r);
	self->stealth = lf_bin_reader_i32(&r);
	for (i = 0; i < 6; i++)
		self->attacks[i] = lf_bin_reader_i32(&r);
	self->gold = lf_bin_reader_i32(&r);
	self->flags = flag_word(record);

	self->scale = 1.0f;
	xscl = lf_mw_record_get_data(record, "XSCL");
	if (xscl != NULL && g_bytes_get_size(xscl) >= 4) {
		LfBinReader s;

		reader_for(&s, xscl);
		self->scale = lf_bin_reader_f32(&s);
	}
	self->items = read_items(record, &self->n_items);
	return self;
}

/* --- NPC_ --- */

LF_MW_DEFINE_RECORD_BOXED(LfMwNpc, lf_mw_npc,
	g_free(self->id); g_free(self->name); g_free(self->model); g_free(self->race);
	g_free(self->class_id); g_free(self->faction); g_free(self->head); g_free(self->hair);
	g_free(self->script); free_items(self->items, self->n_items);)

LfMwNpc *
lf_mw_npc_new_from_record(
	LfMwRecord  *record,
	GError     **error
){
	g_autoptr(GBytes) npdt = NULL;
	LfBinReader r;
	LfMwNpc *self;
	gsize size;
	guint i;

	g_return_val_if_fail(record != NULL, NULL);

	if (!check_type(record, "NPC_", error))
		return NULL;
	npdt = fixed_data(record, "NPDT", 12, error);
	if (npdt == NULL)
		return NULL;
	size = g_bytes_get_size(npdt);
	if (size != 12 && size < 52) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "NPC_ \"%s\": NPDT is %" G_GSIZE_FORMAT " bytes, expected 12 or 52",
		            lf_mw_record_get_id(record) != NULL ? lf_mw_record_get_id(record) : "?",
		            size);
		return NULL;
	}

	self = g_new0(LfMwNpc, 1);
	self->ref_count = 1;
	self->id = id_of(record);
	self->name = lf_mw_record_dup_string(record, "FNAM");
	self->model = lf_mw_record_dup_string(record, "MODL");
	self->race = lf_mw_record_dup_string(record, "RNAM");
	self->class_id = lf_mw_record_dup_string(record, "CNAM");
	self->faction = lf_mw_record_dup_string(record, "ANAM");
	self->head = lf_mw_record_dup_string(record, "BNAM");
	self->hair = lf_mw_record_dup_string(record, "KNAM");
	self->script = lf_mw_record_dup_string(record, "SCRI");
	self->flags = flag_word(record);

	reader_for(&r, npdt);
	self->level = lf_bin_reader_i16(&r);
	if (size == 12) {
		/* autocalculated: level, disposition, reputation, rank, 3 unused, gold */
		self->autocalc = TRUE;
		self->disposition = lf_bin_reader_u8(&r);
		self->reputation = lf_bin_reader_u8(&r);
		self->rank = lf_bin_reader_u8(&r);
		lf_bin_reader_skip(&r, 3);
		self->gold = lf_bin_reader_i32(&r);
	} else {
		/* level, 8 attributes, 27 skills, 1 unused, health, magicka,
		 * fatigue, disposition, reputation, rank, 1 unused, gold */
		for (i = 0; i < 8; i++)
			self->attributes[i] = lf_bin_reader_u8(&r);
		for (i = 0; i < 27; i++)
			self->skills[i] = lf_bin_reader_u8(&r);
		lf_bin_reader_skip(&r, 1);
		self->health = lf_bin_reader_u16(&r);
		self->magicka = lf_bin_reader_u16(&r);
		self->fatigue = lf_bin_reader_u16(&r);
		self->disposition = lf_bin_reader_u8(&r);
		self->reputation = lf_bin_reader_u8(&r);
		self->rank = lf_bin_reader_u8(&r);
		lf_bin_reader_skip(&r, 1);
		self->gold = lf_bin_reader_i32(&r);
	}
	self->items = read_items(record, &self->n_items);
	return self;
}

gboolean
lf_mw_npc_is_female(LfMwNpc *self)
{
	g_return_val_if_fail(self != NULL, FALSE);
	return (self->flags & LF_MW_NPC_FEMALE) != 0;
}
