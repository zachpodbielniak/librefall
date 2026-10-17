/*
 * lf-block.c - decoded BLOCKS.BSA records (RMB city blocks, RDB dungeon blocks)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/API/BlocksFile.cs and
 * DFBlock.cs.  Copyright (C) 2009-2023 Daggerfall Workshop, MIT License.
 *
 * RMB record layout (all offsets relative to the record):
 *   0     u8 building count, u8 misc model count, u8 misc flat count
 *   3     32 block positions, 20 bytes each
 *   643   32 building data entries, 26 bytes each
 *   1475  32 x u32 section 2 (unknown)
 *   1603  32 x i32 building subrecord sizes
 *   1731  8-byte ground header, 256 tile bytes, 256 scenery bytes
 *   2251  64 x 64 automap bytes
 *   6347  char[13] name, 32 x char[13] other names
 *   6776  building subrecords (stepped by their sizes), each an exterior
 *         and an interior record set; then the misc models and flats
 * A record set is a 17-byte header (five u8 counts, six i16 unknowns)
 * followed by its models (66 bytes), flats (17), section 3 records (16),
 * people (17) and doors (19).
 *
 * RDB record layout:
 *   0     header: u32 unknown, u32 width, u32 height, u32 root offset,
 *         u32 unknown
 *   20    750 model references: char[5] id, char[3] description
 *   6020  750 x u32 model data (unknown)
 *   9020  object header (512 bytes), with the unknown list offset first
 *   9532  width x height i32 object root offsets, then the objects:
 *         linked lists of 25-byte objects (i32 next, i32 previous,
 *         3 x i32 position, u8 type, u32 resource offset) whose
 *         resources live at absolute offsets inside the record.
 *
 * Every count and offset is validated against the record before it is
 * used; anything DFU would throw on (and linked-list cycles, which
 * would hang DFU) becomes LF_ERROR_INVALID_DATA.
 */

#include "librefall.h"
#include "formats/lf-bin-reader-private.h"
#include "formats/lf-block-private.h"

#include <string.h>

#define RMB_POSITION_SIZE        (20)
#define RMB_BUILDING_SIZE        (26)
#define RMB_NAME_SIZE            (13)
#define RMB_PART_HEADER_SIZE     (17)
#define RMB_MODEL_RECORD_SIZE    (66)
#define RMB_FLAT_RECORD_SIZE     (17)
#define RMB_SECTION3_RECORD_SIZE (16)
#define RMB_PEOPLE_RECORD_SIZE   (17)
#define RMB_DOOR_RECORD_SIZE     (19)
#define RMB_AUTOMAP_GROUND_FLAT  (0xfb)

#define RDB_MODEL_ID_SIZE        (5)
#define RDB_DESCRIPTION_SIZE     (3)
#define RDB_DAGR_SIZE            (4)
#define RDB_OBJECT_SIZE          (25)
#define RDB_ROOT_OFFSET_SIZE     (4)

G_DEFINE_ENUM_TYPE(LfRmbBlockPart, lf_rmb_block_part,
	G_DEFINE_ENUM_VALUE(LF_RMB_BLOCK_PART_EXTERIOR, "exterior"),
	G_DEFINE_ENUM_VALUE(LF_RMB_BLOCK_PART_INTERIOR, "interior"))

G_DEFINE_ENUM_TYPE(LfRdbResourceType, lf_rdb_resource_type,
	G_DEFINE_ENUM_VALUE(LF_RDB_RESOURCE_TYPE_MODEL, "model"),
	G_DEFINE_ENUM_VALUE(LF_RDB_RESOURCE_TYPE_LIGHT, "light"),
	G_DEFINE_ENUM_VALUE(LF_RDB_RESOURCE_TYPE_FLAT, "flat"))

G_DEFINE_ENUM_TYPE(LfRdbType, lf_rdb_type,
	G_DEFINE_ENUM_VALUE(LF_RDB_TYPE_UNKNOWN, "unknown"),
	G_DEFINE_ENUM_VALUE(LF_RDB_TYPE_BORDER, "border"),
	G_DEFINE_ENUM_VALUE(LF_RDB_TYPE_NORMAL, "normal"),
	G_DEFINE_ENUM_VALUE(LF_RDB_TYPE_WET, "wet"),
	G_DEFINE_ENUM_VALUE(LF_RDB_TYPE_QUEST, "quest"),
	G_DEFINE_ENUM_VALUE(LF_RDB_TYPE_MAUSOLEUM, "mausoleum"),
	G_DEFINE_ENUM_VALUE(LF_RDB_TYPE_START, "start"))

/*
 * lf_rdb_type_from_name:
 * DFU GetRdbType: first letter B/W/S/M/N, case-sensitive.
 */
LfRdbType
lf_rdb_type_from_name(const gchar *block_name)
{
	g_return_val_if_fail(block_name != NULL, LF_RDB_TYPE_UNKNOWN);

	switch (block_name[0]) {
	case 'B':
		return LF_RDB_TYPE_BORDER;
	case 'W':
		return LF_RDB_TYPE_WET;
	case 'S':
		return LF_RDB_TYPE_QUEST;
	case 'M':
		return LF_RDB_TYPE_MAUSOLEUM;
	case 'N':
		return LF_RDB_TYPE_NORMAL;
	default:
		return LF_RDB_TYPE_UNKNOWN;
	}
}

/* ================================================================== */
/* RMB                                                                 */
/* ================================================================== */

/* the five record arrays of one exterior or interior record set */
/* RmbPart and struct _LfRmbBlock live in formats/lf-block-private.h */

G_DEFINE_BOXED_TYPE(LfRmbBlock, lf_rmb_block, lf_rmb_block_ref, lf_rmb_block_unref)

static void
rmb_part_init(RmbPart *part)
{
	part->models = g_array_new(FALSE, TRUE, sizeof(LfRmbModelRecord));
	part->flats = g_array_new(FALSE, TRUE, sizeof(LfRmbFlatRecord));
	part->section3 = g_array_new(FALSE, TRUE, sizeof(LfRmbSection3Record));
	part->people = g_array_new(FALSE, TRUE, sizeof(LfRmbPeopleRecord));
	part->doors = g_array_new(FALSE, TRUE, sizeof(LfRmbDoorRecord));
}

static void
rmb_part_clear(RmbPart *part)
{
	g_clear_pointer(&part->models, g_array_unref);
	g_clear_pointer(&part->flats, g_array_unref);
	g_clear_pointer(&part->section3, g_array_unref);
	g_clear_pointer(&part->people, g_array_unref);
	g_clear_pointer(&part->doors, g_array_unref);
}

LfRmbBlock *
lf_rmb_block_ref(LfRmbBlock *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_rmb_block_unref(LfRmbBlock *self)
{
	guint i;

	g_return_if_fail(self != NULL);
	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;

	/* parts is allocated with exactly 2 entries per subrecord */
	if (self->parts != NULL) {
		for (i = 0; i < self->subrecords->len * 2; i++)
			rmb_part_clear(&self->parts[i]);
		g_free(self->parts);
	}
	g_array_unref(self->subrecords);
	g_array_unref(self->misc_models);
	g_array_unref(self->misc_flats);
	for (i = 0; i < LF_RMB_MAX_SUBRECORDS; i++)
		g_free(self->other_names[i]);
	g_free(self->fld_name);
	g_free(self->name);
	g_free(self);
}

static LfRmbBlock *
rmb_block_new(const gchar *name)
{
	LfRmbBlock *self;

	self = g_new0(LfRmbBlock, 1);
	self->ref_count = 1;
	self->name = g_strdup(name != NULL ? name : "RMB");
	self->subrecords = g_array_new(FALSE, TRUE, sizeof(LfRmbSubRecord));
	self->misc_models = g_array_new(FALSE, TRUE, sizeof(LfRmbModelRecord));
	self->misc_flats = g_array_new(FALSE, TRUE, sizeof(LfRmbFlatRecord));
	return self;
}

/*
 * need:
 * Fails with a truncation error unless @count records of @size bytes
 * fit in what is left of the record.  Called before every allocation
 * so a hostile count can never size an array beyond the input.
 */
static gboolean
need(
	LfBinReader  *r,
	gsize         count,
	gsize         size,
	const gchar  *block,
	const gchar  *what,
	GError      **error
){
	if (count > lf_bin_reader_remaining(r) / size) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: %" G_GSIZE_FORMAT " %s records of %" G_GSIZE_FORMAT
		            " bytes overrun the record at offset %" G_GSIZE_FORMAT,
		            block, count, what, size, lf_bin_reader_tell(r));
		return FALSE;
	}
	return TRUE;
}

/*
 * read_model_records:
 * DFU ReadRmbModelRecords.  The model id is objectId1 * 100 + objectId2;
 * DFU formats it and parses it back as UInt32, which throws for a
 * negative id, so a negative id is invalid data here.  Scales are not
 * stored on disk (zero), and only the Y rotation is.
 */
static gboolean
read_model_records(
	LfBinReader  *r,
	guint         count,
	GArray       *out,
	const gchar  *block,
	GError      **error
){
	guint i;

	if (!need(r, count, RMB_MODEL_RECORD_SIZE, block, "model", error))
		return FALSE;

	g_array_set_size(out, count);
	for (i = 0; i < count; i++) {
		LfRmbModelRecord *rec;
		gint32 id;

		rec = &g_array_index(out, LfRmbModelRecord, i);
		rec->object_id1 = lf_bin_reader_i16(r);
		rec->object_id2 = lf_bin_reader_u8(r);
		id = (gint32)rec->object_id1 * 100 + (gint32)rec->object_id2;
		if (id < 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s: negative model id %d", block, id);
			return FALSE;
		}
		rec->model_id_num = (guint32)id;
		rec->object_type = lf_bin_reader_u8(r);
		rec->unknown1 = lf_bin_reader_u32(r);
		rec->unknown2 = lf_bin_reader_u32(r);
		rec->unknown3 = lf_bin_reader_u32(r);
		rec->null_value1 = (guint64)lf_bin_reader_u32(r);
		rec->null_value1 |= (guint64)lf_bin_reader_u32(r) << 32;
		rec->x_pos1 = lf_bin_reader_i32(r);
		rec->y_pos1 = lf_bin_reader_i32(r);
		rec->z_pos1 = lf_bin_reader_i32(r);
		rec->x_pos = lf_bin_reader_i32(r);
		rec->y_pos = lf_bin_reader_i32(r);
		rec->z_pos = lf_bin_reader_i32(r);
		rec->null_value2 = lf_bin_reader_u32(r);
		rec->x_rotation = 0;
		rec->y_rotation = lf_bin_reader_i16(r);
		rec->z_rotation = 0;
		rec->unknown4 = lf_bin_reader_u16(r);
		rec->null_value3 = lf_bin_reader_u32(r);
		rec->unknown5 = lf_bin_reader_u32(r);
		rec->null_value4 = lf_bin_reader_u16(r);
	}
	return lf_bin_reader_check(r, block, error);
}

/* DFU ReadRmbFlatObjectRecords: texture word is archive << 7 | record */
static gboolean
read_flat_records(
	LfBinReader  *r,
	guint         count,
	GArray       *out,
	const gchar  *block,
	GError      **error
){
	guint i;

	if (!need(r, count, RMB_FLAT_RECORD_SIZE, block, "flat", error))
		return FALSE;

	g_array_set_size(out, count);
	for (i = 0; i < count; i++) {
		LfRmbFlatRecord *rec;

		rec = &g_array_index(out, LfRmbFlatRecord, i);
		rec->position = (gint64)lf_bin_reader_tell(r);
		rec->x_pos = lf_bin_reader_i32(r);
		rec->y_pos = lf_bin_reader_i32(r);
		rec->z_pos = lf_bin_reader_i32(r);
		rec->texture_bitfield = lf_bin_reader_u16(r);
		rec->texture_archive = (gint)(rec->texture_bitfield >> 7);
		rec->texture_record = (gint)(rec->texture_bitfield & 0x7f);
		rec->faction_id = lf_bin_reader_i16(r);
		rec->flags = lf_bin_reader_u8(r);
	}
	return lf_bin_reader_check(r, block, error);
}

/*
 * read_part:
 * DFU ReadRmbBlockSubRecord: one exterior or interior record set.
 */
static gboolean
read_part(
	LfBinReader       *r,
	LfRmbBlockHeader  *header,
	RmbPart           *part,
	const gchar       *block,
	GError           **error
){
	guint i;

	header->position = (gint64)lf_bin_reader_tell(r);
	header->num_3d_object_records = lf_bin_reader_u8(r);
	header->num_flat_object_records = lf_bin_reader_u8(r);
	header->num_section3_records = lf_bin_reader_u8(r);
	header->num_people_records = lf_bin_reader_u8(r);
	header->num_door_records = lf_bin_reader_u8(r);
	header->unknown1 = lf_bin_reader_i16(r);
	header->unknown2 = lf_bin_reader_i16(r);
	header->unknown3 = lf_bin_reader_i16(r);
	header->unknown4 = lf_bin_reader_i16(r);
	header->unknown5 = lf_bin_reader_i16(r);
	header->unknown6 = lf_bin_reader_i16(r);
	if (!lf_bin_reader_check(r, block, error))
		return FALSE;

	if (!read_model_records(r, header->num_3d_object_records, part->models, block, error))
		return FALSE;
	if (!read_flat_records(r, header->num_flat_object_records, part->flats, block, error))
		return FALSE;

	/* section 3 records */
	if (!need(r, header->num_section3_records, RMB_SECTION3_RECORD_SIZE, block, "section 3", error))
		return FALSE;
	g_array_set_size(part->section3, header->num_section3_records);
	for (i = 0; i < header->num_section3_records; i++) {
		LfRmbSection3Record *rec;

		rec = &g_array_index(part->section3, LfRmbSection3Record, i);
		rec->x_pos = lf_bin_reader_i32(r);
		rec->y_pos = lf_bin_reader_i32(r);
		rec->z_pos = lf_bin_reader_i32(r);
		rec->unknown1 = lf_bin_reader_u8(r);
		rec->unknown2 = lf_bin_reader_u8(r);
		rec->unknown3 = lf_bin_reader_i16(r);
	}

	/* people records: same layout as flats */
	if (!need(r, header->num_people_records, RMB_PEOPLE_RECORD_SIZE, block, "people", error))
		return FALSE;
	g_array_set_size(part->people, header->num_people_records);
	for (i = 0; i < header->num_people_records; i++) {
		LfRmbPeopleRecord *rec;

		rec = &g_array_index(part->people, LfRmbPeopleRecord, i);
		rec->position = (gint64)lf_bin_reader_tell(r);
		rec->x_pos = lf_bin_reader_i32(r);
		rec->y_pos = lf_bin_reader_i32(r);
		rec->z_pos = lf_bin_reader_i32(r);
		rec->texture_bitfield = lf_bin_reader_u16(r);
		rec->texture_archive = (gint)(rec->texture_bitfield >> 7);
		rec->texture_record = (gint)(rec->texture_bitfield & 0x7f);
		rec->faction_id = lf_bin_reader_i16(r);
		rec->flags = lf_bin_reader_u8(r);
	}

	/* door records */
	if (!need(r, header->num_door_records, RMB_DOOR_RECORD_SIZE, block, "door", error))
		return FALSE;
	g_array_set_size(part->doors, header->num_door_records);
	for (i = 0; i < header->num_door_records; i++) {
		LfRmbDoorRecord *rec;

		rec = &g_array_index(part->doors, LfRmbDoorRecord, i);
		rec->position = (gint32)lf_bin_reader_tell(r);
		rec->x_pos = lf_bin_reader_i32(r);
		rec->y_pos = lf_bin_reader_i32(r);
		rec->z_pos = lf_bin_reader_i32(r);
		rec->y_rotation = lf_bin_reader_i16(r);
		rec->open_rotation = lf_bin_reader_i16(r);
		rec->door_model_index = lf_bin_reader_u8(r);
		rec->unknown = lf_bin_reader_u8(r);
		rec->null_value1 = lf_bin_reader_u8(r);
	}

	return lf_bin_reader_check(r, block, error);
}

/*
 * read_fld_header:
 * DFU ReadRmbFldHeader plus the ground tile and scenery decoders.  The
 * header is fixed size, so one truncation check at the end suffices
 * (the reader returns zeros after the first short read).
 */
static gboolean
read_fld_header(
	LfBinReader  *r,
	LfRmbBlock   *self,
	GError      **error
){
	const guint8 *p;
	guint i;
	guint x;
	guint y;

	self->num_block_data_records = lf_bin_reader_u8(r);
	self->num_misc_3d_object_records = lf_bin_reader_u8(r);
	self->num_misc_flat_object_records = lf_bin_reader_u8(r);

	for (i = 0; i < LF_RMB_MAX_SUBRECORDS; i++) {
		LfRmbBlockPosition *pos;

		pos = &self->block_positions[i];
		pos->unknown1 = lf_bin_reader_u32(r);
		pos->unknown2 = lf_bin_reader_u32(r);
		pos->x_pos = lf_bin_reader_i32(r);
		pos->z_pos = lf_bin_reader_i32(r);
		pos->y_rotation = lf_bin_reader_i32(r);
	}

	for (i = 0; i < LF_RMB_MAX_SUBRECORDS; i++) {
		LfRmbBuildingData *bd;

		bd = &self->building_data[i];
		bd->name_seed = lf_bin_reader_u16(r);
		bd->service_time_limit = lf_bin_reader_u32(r);
		bd->unknown = lf_bin_reader_u16(r);
		bd->unknown2 = lf_bin_reader_u16(r);
		bd->unknown3 = lf_bin_reader_u32(r);
		bd->unknown4 = lf_bin_reader_u32(r);
		bd->faction_id = lf_bin_reader_u16(r);
		bd->sector = lf_bin_reader_i16(r);
		bd->location_id = lf_bin_reader_u16(r);
		bd->building_type = lf_bin_reader_u8(r);
		bd->quality = lf_bin_reader_u8(r);
	}

	for (i = 0; i < LF_RMB_MAX_SUBRECORDS; i++)
		self->section2_unknown_data[i] = lf_bin_reader_u32(r);
	for (i = 0; i < LF_RMB_MAX_SUBRECORDS; i++)
		self->block_data_sizes[i] = lf_bin_reader_i32(r);

	p = lf_bin_reader_bytes(r, LF_RMB_GROUND_HEADER_SIZE);
	if (p != NULL)
		memcpy(self->ground_header, p, LF_RMB_GROUND_HEADER_SIZE);

	/* ground tiles: low 6 bits record, 0x40 rotated, 0x80 flipped */
	for (y = 0; y < LF_RMB_TILES_PER_BLOCK; y++) {
		for (x = 0; x < LF_RMB_TILES_PER_BLOCK; x++) {
			LfRmbGroundTile *tile;
			guint8 bits;

			bits = lf_bin_reader_u8(r);
			tile = &self->ground_tiles[y * LF_RMB_TILES_PER_BLOCK + x];
			tile->tile_bitfield = bits;
			tile->texture_record = (gint32)(bits & 0x3f);
			tile->is_rotated = (bits & 0x40) == 0x40;
			tile->is_flipped = (bits & 0x80) == 0x80;
		}
	}

	/* scenery: 0xff means none; otherwise record = byte / 4 - 1 */
	for (y = 0; y < LF_RMB_TILES_PER_BLOCK; y++) {
		for (x = 0; x < LF_RMB_TILES_PER_BLOCK; x++) {
			LfRmbGroundScenery *cell;
			guint8 bits;

			bits = lf_bin_reader_u8(r);
			cell = &self->ground_scenery[y * LF_RMB_TILES_PER_BLOCK + x];
			cell->tile_bitfield = bits;
			if (bits < 255) {
				cell->unknown1 = (gint32)(bits & 0x03);
				cell->texture_record = (gint32)(bits / 0x04) - 1;
			} else {
				cell->unknown1 = 0;
				cell->texture_record = -1;
			}
		}
	}

	p = lf_bin_reader_bytes(r, RMB_AUTOMAP_BYTES);
	if (p != NULL)
		memcpy(self->automap, p, RMB_AUTOMAP_BYTES);

	self->fld_name = lf_bin_reader_fixed_string(r, RMB_NAME_SIZE);
	for (i = 0; i < LF_RMB_MAX_SUBRECORDS; i++)
		self->other_names[i] = lf_bin_reader_fixed_string(r, RMB_NAME_SIZE);

	return lf_bin_reader_check(r, self->name, error);
}

/*
 * read_subrecords:
 * DFU ReadRmbBlockData.  Each building is read from where the previous
 * one started plus its declared size, which skips padding.  DFU indexes
 * the 32-entry header tables by building, so more than 32 buildings is
 * invalid; a negative size or one that steps past the record is
 * rejected up front (DFU would throw on the seek or the next read).
 */
static gboolean
read_subrecords(
	LfBinReader  *r,
	LfRmbBlock   *self,
	GError      **error
){
	gsize position;
	guint count;
	guint i;

	count = self->num_block_data_records;
	if (count > LF_RMB_MAX_SUBRECORDS) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: %u building subrecords exceed the %d-entry header tables",
		            self->name, count, LF_RMB_MAX_SUBRECORDS);
		return FALSE;
	}

	g_array_set_size(self->subrecords, count);
	self->parts = g_new0(RmbPart, (gsize)count * 2);
	for (i = 0; i < count * 2; i++)
		rmb_part_init(&self->parts[i]);

	position = lf_bin_reader_tell(r);
	for (i = 0; i < count; i++) {
		LfRmbSubRecord *sub;
		gint32 size;

		sub = &g_array_index(self->subrecords, LfRmbSubRecord, i);
		sub->x_pos = self->block_positions[i].x_pos;
		sub->z_pos = self->block_positions[i].z_pos;
		sub->y_rotation = self->block_positions[i].y_rotation;

		if (!read_part(r, &sub->exterior_header, &self->parts[2 * i],
		               self->name, error))
			return FALSE;
		if (!read_part(r, &sub->interior_header, &self->parts[2 * i + 1],
		               self->name, error))
			return FALSE;

		size = self->block_data_sizes[i];
		if (size < 0 || (gsize)size > r->length - position) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s: building %u size %d overruns the record",
			            self->name, i, size);
			return FALSE;
		}
		position += (gsize)size;
		lf_bin_reader_seek(r, position);
	}
	return TRUE;
}

LfRmbBlock *
lf_rmb_block_new_from_bytes(
	GBytes       *bytes,
	const gchar  *name,
	GError      **error
){
	g_autoptr(LfRmbBlock) self = NULL;
	LfBinReader r;
	const guint8 *data;
	gsize length;

	g_return_val_if_fail(bytes != NULL, NULL);

	self = rmb_block_new(name);
	data = (const guint8 *)g_bytes_get_data(bytes, &length);
	lf_bin_reader_init(&r, data, length);

	if (!read_fld_header(&r, self, error))
		return NULL;
	if (!read_subrecords(&r, self, error))
		return NULL;
	if (!read_model_records(&r, self->num_misc_3d_object_records,
	                        self->misc_models, self->name, error))
		return NULL;
	if (!read_flat_records(&r, self->num_misc_flat_object_records,
	                       self->misc_flats, self->name, error))
		return NULL;

	return (LfRmbBlock *)g_steal_pointer(&self);
}

const gchar *
lf_rmb_block_get_name(LfRmbBlock *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->name;
}

const gchar *
lf_rmb_block_get_fld_name(LfRmbBlock *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->fld_name;
}

const gchar *
lf_rmb_block_get_other_name(
	LfRmbBlock *self,
	guint       index
){
	g_return_val_if_fail(self != NULL, NULL);
	if (index >= LF_RMB_MAX_SUBRECORDS)
		return NULL;
	return self->other_names[index];
}

const LfRmbBlockPosition *
lf_rmb_block_get_block_positions(
	LfRmbBlock *self,
	guint      *n_positions
){
	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(n_positions != NULL, NULL);
	*n_positions = LF_RMB_MAX_SUBRECORDS;
	return self->block_positions;
}

const LfRmbBuildingData *
lf_rmb_block_get_building_data(
	LfRmbBlock *self,
	guint      *n_buildings
){
	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(n_buildings != NULL, NULL);
	*n_buildings = LF_RMB_MAX_SUBRECORDS;
	return self->building_data;
}

const guint32 *
lf_rmb_block_get_section2_unknown_data(
	LfRmbBlock *self,
	guint      *n_values
){
	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(n_values != NULL, NULL);
	*n_values = LF_RMB_MAX_SUBRECORDS;
	return self->section2_unknown_data;
}

const gint32 *
lf_rmb_block_get_block_data_sizes(
	LfRmbBlock *self,
	guint      *n_sizes
){
	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(n_sizes != NULL, NULL);
	*n_sizes = LF_RMB_MAX_SUBRECORDS;
	return self->block_data_sizes;
}

const guint8 *
lf_rmb_block_get_ground_header(LfRmbBlock *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->ground_header;
}

const LfRmbGroundTile *
lf_rmb_block_get_ground_tiles(
	LfRmbBlock *self,
	guint      *n_tiles
){
	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(n_tiles != NULL, NULL);
	*n_tiles = RMB_TILE_COUNT;
	return self->ground_tiles;
}

const LfRmbGroundScenery *
lf_rmb_block_get_ground_scenery(
	LfRmbBlock *self,
	guint      *n_cells
){
	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(n_cells != NULL, NULL);
	*n_cells = RMB_TILE_COUNT;
	return self->ground_scenery;
}

const guint8 *
lf_rmb_block_get_automap(
	LfRmbBlock *self,
	guint      *n_bytes
){
	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(n_bytes != NULL, NULL);
	*n_bytes = RMB_AUTOMAP_BYTES;
	return self->automap;
}

/* DFU GetBlockAutoMap: optionally blank ground flat pixels (0xfb) */
guint8 *
lf_rmb_block_copy_automap(
	LfRmbBlock *self,
	gboolean    remove_ground_flats,
	guint      *n_bytes
){
	guint8 *copy;
	guint i;

	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(n_bytes != NULL, NULL);

	copy = (guint8 *)g_memdup2(self->automap, RMB_AUTOMAP_BYTES);
	if (remove_ground_flats) {
		for (i = 0; i < RMB_AUTOMAP_BYTES; i++) {
			if (copy[i] == RMB_AUTOMAP_GROUND_FLAT)
				copy[i] = 0x00;
		}
	}
	*n_bytes = RMB_AUTOMAP_BYTES;
	return copy;
}

const LfRmbSubRecord *
lf_rmb_block_get_subrecords(
	LfRmbBlock *self,
	guint      *n_subrecords
){
	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(n_subrecords != NULL, NULL);
	*n_subrecords = self->subrecords->len;
	if (self->subrecords->len == 0)
		return NULL;
	return (const LfRmbSubRecord *)self->subrecords->data;
}

/* returns the record set of (subrecord, part), or NULL when out of range */
static RmbPart *
rmb_part_at(
	LfRmbBlock     *self,
	guint           subrecord,
	LfRmbBlockPart  part
){
	if (subrecord >= self->subrecords->len)
		return NULL;
	if (part != LF_RMB_BLOCK_PART_EXTERIOR && part != LF_RMB_BLOCK_PART_INTERIOR)
		return NULL;
	return &self->parts[2 * subrecord + (guint)part];
}

/* hands out a GArray's storage, NULL for an empty or missing array */
static gconstpointer
array_out(
	GArray *array,
	guint  *n_out
){
	if (array == NULL || array->len == 0) {
		*n_out = 0;
		return NULL;
	}
	*n_out = array->len;
	return array->data;
}

const LfRmbModelRecord *
lf_rmb_block_get_models(
	LfRmbBlock     *self,
	guint           subrecord,
	LfRmbBlockPart  part,
	guint          *n_records
){
	RmbPart *p;

	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(n_records != NULL, NULL);
	p = rmb_part_at(self, subrecord, part);
	return (const LfRmbModelRecord *)array_out(p != NULL ? p->models : NULL, n_records);
}

const LfRmbFlatRecord *
lf_rmb_block_get_flats(
	LfRmbBlock     *self,
	guint           subrecord,
	LfRmbBlockPart  part,
	guint          *n_records
){
	RmbPart *p;

	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(n_records != NULL, NULL);
	p = rmb_part_at(self, subrecord, part);
	return (const LfRmbFlatRecord *)array_out(p != NULL ? p->flats : NULL, n_records);
}

const LfRmbSection3Record *
lf_rmb_block_get_section3(
	LfRmbBlock     *self,
	guint           subrecord,
	LfRmbBlockPart  part,
	guint          *n_records
){
	RmbPart *p;

	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(n_records != NULL, NULL);
	p = rmb_part_at(self, subrecord, part);
	return (const LfRmbSection3Record *)array_out(p != NULL ? p->section3 : NULL, n_records);
}

const LfRmbPeopleRecord *
lf_rmb_block_get_people(
	LfRmbBlock     *self,
	guint           subrecord,
	LfRmbBlockPart  part,
	guint          *n_records
){
	RmbPart *p;

	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(n_records != NULL, NULL);
	p = rmb_part_at(self, subrecord, part);
	return (const LfRmbPeopleRecord *)array_out(p != NULL ? p->people : NULL, n_records);
}

const LfRmbDoorRecord *
lf_rmb_block_get_doors(
	LfRmbBlock     *self,
	guint           subrecord,
	LfRmbBlockPart  part,
	guint          *n_records
){
	RmbPart *p;

	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(n_records != NULL, NULL);
	p = rmb_part_at(self, subrecord, part);
	return (const LfRmbDoorRecord *)array_out(p != NULL ? p->doors : NULL, n_records);
}

const LfRmbModelRecord *
lf_rmb_block_get_misc_models(
	LfRmbBlock *self,
	guint      *n_records
){
	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(n_records != NULL, NULL);
	return (const LfRmbModelRecord *)array_out(self->misc_models, n_records);
}

const LfRmbFlatRecord *
lf_rmb_block_get_misc_flats(
	LfRmbBlock *self,
	guint      *n_records
){
	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(n_records != NULL, NULL);
	return (const LfRmbFlatRecord *)array_out(self->misc_flats, n_records);
}

/* ================================================================== */
/* RDB                                                                 */
/* ================================================================== */

/* RdbRoot and struct _LfRdbBlock live in formats/lf-block-private.h */

G_DEFINE_BOXED_TYPE(LfRdbBlock, lf_rdb_block, lf_rdb_block_ref, lf_rdb_block_unref)

LfRdbBlock *
lf_rdb_block_ref(LfRdbBlock *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_rdb_block_unref(LfRdbBlock *self)
{
	guint i;

	g_return_if_fail(self != NULL);
	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;

	for (i = 0; i < self->n_roots; i++)
		g_clear_pointer(&self->roots[i].objects, g_array_unref);
	g_free(self->roots);
	g_array_unref(self->unknown_objects);
	g_free(self->name);
	g_free(self);
}

/*
 * parse_model_id:
 * DFU reads the 5-byte id as a string, trims trailing NULs and runs
 * UInt32.TryParse (leading/trailing white space, optional sign) which
 * yields 0 on failure.  A '-' sign can only ever produce 0, so it is
 * treated as failure; the result is the same.
 */
static guint32
parse_model_id(
	const guint8 *p,
	gsize         n
){
	guint64 value;
	gsize i;
	gboolean digits;

	while (n > 0 && p[n - 1] == '\0')
		n--;

	i = 0;
	while (i < n && (p[i] == ' ' || (p[i] >= 0x09 && p[i] <= 0x0d)))
		i++;
	if (i < n && p[i] == '+')
		i++;

	value = 0;
	digits = FALSE;
	while (i < n && p[i] >= '0' && p[i] <= '9') {
		value = value * 10 + (guint64)(p[i] - '0');
		if (value > G_MAXUINT32)
			return 0;
		digits = TRUE;
		i++;
	}
	while (i < n && (p[i] == ' ' || (p[i] >= 0x09 && p[i] <= 0x0d)))
		i++;

	if (!digits || i != n)
		return 0;
	return (guint32)value;
}

/* copies a NUL-padded field into @dest (size @n + 1), stopping at NUL */
static void
copy_fixed(
	gchar        *dest,
	const guint8 *src,
	gsize         n
){
	gsize len;

	memset(dest, 0, n + 1);
	if (src == NULL)
		return;
	len = 0;
	while (len < n && src[len] != '\0')
		len++;
	memcpy(dest, src, len);
}

/*
 * read_fixed_sections:
 * DFU ReadRdbHeader, ReadRdbModelReferenceList, ReadRdbModelDataList and
 * ReadRdbObjectSectionHeader: everything up to the object root list.
 */
static gboolean
read_fixed_sections(
	LfBinReader  *r,
	LfRdbBlock   *self,
	GError      **error
){
	const guint8 *p;
	guint i;

	self->header.unknown1 = lf_bin_reader_u32(r);
	self->header.width = lf_bin_reader_u32(r);
	self->header.height = lf_bin_reader_u32(r);
	self->header.object_root_offset = lf_bin_reader_u32(r);
	self->header.unknown2 = lf_bin_reader_u32(r);

	for (i = 0; i < LF_RDB_MODEL_REFERENCE_COUNT; i++) {
		LfRdbModelReference *ref;

		ref = &self->model_references[i];
		p = lf_bin_reader_bytes(r, RDB_MODEL_ID_SIZE);
		copy_fixed(ref->model_id, p, RDB_MODEL_ID_SIZE);
		ref->model_id_num = p != NULL ? parse_model_id(p, RDB_MODEL_ID_SIZE) : 0;
		p = lf_bin_reader_bytes(r, RDB_DESCRIPTION_SIZE);
		copy_fixed(ref->description, p, RDB_DESCRIPTION_SIZE);
	}

	for (i = 0; i < LF_RDB_MODEL_REFERENCE_COUNT; i++)
		self->model_data[i] = lf_bin_reader_u32(r);

	self->object_header.unknown_offset = lf_bin_reader_u32(r);
	self->object_header.unknown1 = lf_bin_reader_u32(r);
	self->object_header.unknown2 = lf_bin_reader_u32(r);
	self->object_header.unknown3 = lf_bin_reader_u32(r);
	self->object_header.length = lf_bin_reader_u32(r);
	p = lf_bin_reader_bytes(r, sizeof(self->object_header.unknown4));
	if (p != NULL)
		memcpy(self->object_header.unknown4, p, sizeof(self->object_header.unknown4));
	p = lf_bin_reader_bytes(r, RDB_DAGR_SIZE);
	copy_fixed(self->object_header.dagr, p, RDB_DAGR_SIZE);
	p = lf_bin_reader_bytes(r, sizeof(self->object_header.unknown5));
	if (p != NULL)
		memcpy(self->object_header.unknown5, p, sizeof(self->object_header.unknown5));

	return lf_bin_reader_check(r, self->name, error);
}

/*
 * read_unknown_list:
 * DFU ReadRdbUnknownLinkedList.  The first entry's index sizes the list
 * (it counts down); DFU throws when the index is negative or the list
 * holds more entries than that, which also bounds the walk so a cycle
 * cannot loop forever.  The terminating entry (next < 0) is not stored.
 * The reader position is restored afterwards.
 */
static gboolean
read_unknown_list(
	LfBinReader  *r,
	LfRdbBlock   *self,
	GError      **error
){
	gsize saved;
	gsize offset;
	gint32 capacity;
	gboolean first;

	saved = lf_bin_reader_tell(r);
	offset = (gsize)self->object_header.unknown_offset;
	capacity = 0;
	first = TRUE;

	while (TRUE) {
		LfRdbUnknownObject obj;

		if (!lf_bin_reader_seek(r, offset))
			return lf_bin_reader_check(r, self->name, error);
		obj.position = (gint32)offset;
		obj.next = lf_bin_reader_i32(r);
		obj.index = (gint32)lf_bin_reader_i16(r);
		obj.unknown_offset = (guint32)lf_bin_reader_i32(r);
		if (!lf_bin_reader_check(r, self->name, error))
			return FALSE;

		if (first) {
			if (obj.index < 0) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "%s: unknown object list has negative length %d",
				            self->name, obj.index);
				return FALSE;
			}
			capacity = obj.index;
			first = FALSE;
		}

		if (obj.next < 0)
			break;

		if ((gint32)self->unknown_objects->len >= capacity) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s: unknown object list exceeds its length %d",
			            self->name, capacity);
			return FALSE;
		}
		g_array_append_val(self->unknown_objects, obj);
		offset = (gsize)obj.next;
	}

	lf_bin_reader_seek(r, saved);
	return TRUE;
}

/*
 * read_object_chain:
 * DFU CountRdbObjects + the first loop of ReadRdbObjects, merged: walk
 * the root's linked list from @root_offset, reading each 25-byte object.
 * Offsets already visited mean a cycle (DFU would hang); they are
 * rejected, which also bounds the list by the record size.
 */
static gboolean
read_object_chain(
	LfBinReader  *r,
	LfRdbBlock   *self,
	gint32        root_offset,
	GArray       *objects,
	GError      **error
){
	g_autoptr(GHashTable) visited = NULL;
	gint32 offset;
	gint index;

	visited = g_hash_table_new(g_direct_hash, g_direct_equal);
	offset = root_offset;
	index = 0;

	while (TRUE) {
		LfRdbObject obj;

		if (g_hash_table_contains(visited, GINT_TO_POINTER(offset))) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s: object list loops back to offset %d",
			            self->name, offset);
			return FALSE;
		}
		g_hash_table_add(visited, GINT_TO_POINTER(offset));

		memset(&obj, 0, sizeof(obj));
		lf_bin_reader_seek(r, (gsize)offset);
		obj.position = offset;
		obj.next = lf_bin_reader_i32(r);
		obj.previous = lf_bin_reader_i32(r);
		obj.index = index;
		obj.x_pos = lf_bin_reader_i32(r);
		obj.y_pos = lf_bin_reader_i32(r);
		obj.z_pos = lf_bin_reader_i32(r);
		obj.type = (LfRdbResourceType)lf_bin_reader_u8(r);
		obj.resource_offset = lf_bin_reader_u32(r);
		obj.resources.model_resource.action_resource.previous_object_offset = -1;
		obj.resources.model_resource.action_resource.next_object_index = -1;
		if (!lf_bin_reader_check(r, self->name, error))
			return FALSE;

		g_array_append_val(objects, obj);
		if (obj.next < 0)
			break;
		offset = obj.next;
		index++;
	}
	return TRUE;
}

/*
 * read_model_resource:
 * DFU ReadRdbModelResource + ReadRdbModelActionRecords.  When the action
 * targets another object of the same root, the target's index is stored
 * here and this object's position is stored as the target's previous
 * object offset (first match wins, as in DFU).  Fields are assigned one
 * by one so a link set earlier by another object survives.
 */
static gboolean
read_model_resource(
	LfBinReader  *r,
	LfRdbBlock   *self,
	GArray       *objects,
	guint         i,
	GError      **error
){
	LfRdbObject *obj;
	LfRdbModelResource *model;
	LfRdbActionResource *action;
	guint j;

	obj = &g_array_index(objects, LfRdbObject, i);
	model = &obj->resources.model_resource;

	lf_bin_reader_seek(r, (gsize)obj->resource_offset);
	model->x_rotation = lf_bin_reader_i32(r);
	model->y_rotation = lf_bin_reader_i32(r);
	model->z_rotation = lf_bin_reader_i32(r);
	model->model_index = lf_bin_reader_u16(r);
	model->trigger_flag_starting_lock = lf_bin_reader_u32(r);
	model->sound_index = lf_bin_reader_u8(r);
	model->action_offset = lf_bin_reader_i32(r);
	if (!lf_bin_reader_check(r, self->name, error))
		return FALSE;

	if (model->action_offset <= 0)
		return TRUE;

	action = &model->action_resource;
	lf_bin_reader_seek(r, (gsize)model->action_offset);
	action->position = (gint64)model->action_offset;
	action->axis = lf_bin_reader_u8(r);
	action->duration = lf_bin_reader_u16(r);
	action->magnitude = lf_bin_reader_u16(r);
	action->next_object_offset = lf_bin_reader_i32(r);
	action->flags = (gint)lf_bin_reader_u8(r);
	if (!lf_bin_reader_check(r, self->name, error))
		return FALSE;

	if (action->next_object_offset < 0)
		return TRUE;

	for (j = 0; j < objects->len; j++) {
		LfRdbObject *target;

		target = &g_array_index(objects, LfRdbObject, j);
		if (target->position == action->next_object_offset) {
			action->next_object_index = (gint32)j;
			target->resources.model_resource.action_resource.previous_object_offset = obj->position;
			break;
		}
	}
	return TRUE;
}

/* DFU ReadRdbFlatResource */
static gboolean
read_flat_resource(
	LfBinReader  *r,
	LfRdbBlock   *self,
	LfRdbObject  *obj,
	GError      **error
){
	LfRdbFlatResource *flat;

	flat = &obj->resources.flat_resource;
	lf_bin_reader_seek(r, (gsize)obj->resource_offset);
	flat->position = (gint64)obj->resource_offset;
	flat->texture_bitfield = lf_bin_reader_u16(r);
	flat->texture_archive = (gint)(flat->texture_bitfield >> 7);
	flat->texture_record = (gint)(flat->texture_bitfield & 0x7f);
	flat->flags = lf_bin_reader_u16(r);
	flat->magnitude = lf_bin_reader_u8(r);
	flat->sound_index = lf_bin_reader_u8(r);
	flat->faction_or_mobile_id = (guint16)(flat->magnitude | (guint16)(flat->sound_index << 8));
	flat->next_object_offset = lf_bin_reader_i32(r);
	flat->action = lf_bin_reader_u8(r);
	return lf_bin_reader_check(r, self->name, error);
}

/* DFU ReadRdbLightResource */
static gboolean
read_light_resource(
	LfBinReader  *r,
	LfRdbBlock   *self,
	LfRdbObject  *obj,
	GError      **error
){
	LfRdbLightResource *light;

	light = &obj->resources.light_resource;
	lf_bin_reader_seek(r, (gsize)obj->resource_offset);
	light->unknown1 = lf_bin_reader_u32(r);
	light->unknown2 = lf_bin_reader_u32(r);
	light->radius = lf_bin_reader_u16(r);
	return lf_bin_reader_check(r, self->name, error);
}

/*
 * read_roots:
 * DFU ReadRdbObjectSectionRootList + ReadRdbObjectLists.  The root list
 * must start exactly at the header's root offset (DFU throws otherwise),
 * and width x height offsets must fit in the record before allocating.
 */
static gboolean
read_roots(
	LfBinReader  *r,
	LfRdbBlock   *self,
	GError      **error
){
	guint64 n_roots;
	guint i;

	if (lf_bin_reader_tell(r) != (gsize)self->header.object_root_offset) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: object root list at %" G_GSIZE_FORMAT
		            " does not match header offset %u",
		            self->name, lf_bin_reader_tell(r), self->header.object_root_offset);
		return FALSE;
	}

	n_roots = (guint64)self->header.width * (guint64)self->header.height;
	if (n_roots > (guint64)(lf_bin_reader_remaining(r) / RDB_ROOT_OFFSET_SIZE)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: %u x %u object roots overrun the record",
		            self->name, self->header.width, self->header.height);
		return FALSE;
	}

	self->n_roots = (guint)n_roots;
	self->roots = g_new0(RdbRoot, self->n_roots);
	for (i = 0; i < self->n_roots; i++)
		self->roots[i].root_offset = lf_bin_reader_i32(r);
	if (!lf_bin_reader_check(r, self->name, error))
		return FALSE;

	for (i = 0; i < self->n_roots; i++) {
		GArray *objects;
		guint j;

		if (self->roots[i].root_offset < 0)
			continue;

		objects = g_array_new(FALSE, TRUE, sizeof(LfRdbObject));
		self->roots[i].objects = objects;
		if (!read_object_chain(r, self, self->roots[i].root_offset, objects, error))
			return FALSE;

		for (j = 0; j < objects->len; j++) {
			LfRdbObject *obj;
			gboolean ok;

			obj = &g_array_index(objects, LfRdbObject, j);
			switch (obj->type) {
			case LF_RDB_RESOURCE_TYPE_MODEL:
				ok = read_model_resource(r, self, objects, j, error);
				break;
			case LF_RDB_RESOURCE_TYPE_FLAT:
				ok = read_flat_resource(r, self, obj, error);
				break;
			case LF_RDB_RESOURCE_TYPE_LIGHT:
				ok = read_light_resource(r, self, obj, error);
				break;
			default:
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "%s: unknown RDB resource type %u at offset %d",
				            self->name, (guint)obj->type, obj->position);
				ok = FALSE;
				break;
			}
			if (!ok)
				return FALSE;
		}
	}
	return TRUE;
}

/* --- DFU FixRdbData --- */

/* object @index of root @root, or NULL when either does not exist */
static LfRdbObject *
fix_object(
	LfRdbBlock *self,
	guint       root,
	guint       index
){
	GArray *objects;

	if (root >= self->n_roots)
		return NULL;
	objects = self->roots[root].objects;
	if (objects == NULL || index >= objects->len)
		return NULL;
	return &g_array_index(objects, LfRdbObject, index);
}

/*
 * fix_append_model:
 * Appends a model object the way DFU's fixes do: a default-initialised
 * RdbObject (all zero, including the action link fields) with index,
 * position, model index and Y rotation set.
 */
static void
fix_append_model(
	LfRdbBlock *self,
	guint       root,
	gint32      x,
	gint32      y,
	gint32      z,
	guint16     model_index,
	gint32      y_rotation
){
	GArray *objects;
	LfRdbObject obj;

	objects = self->roots[root].objects;
	memset(&obj, 0, sizeof(obj));
	obj.index = (gint)objects->len;
	obj.x_pos = x;
	obj.y_pos = y;
	obj.z_pos = z;
	obj.type = LF_RDB_RESOURCE_TYPE_MODEL;
	obj.resources.model_resource.model_index = model_index;
	obj.resources.model_resource.y_rotation = y_rotation;
	g_array_append_val(objects, obj);
}

/* N0000071: connect the western dead end with a long corridor model */
static gboolean
fix_n0000071(LfRdbBlock *self)
{
	LfRdbObject *a;
	LfRdbObject *b;

	a = fix_object(self, 4, 18);
	b = fix_object(self, 5, 8);
	if (a == NULL || b == NULL)
		return FALSE;
	a->resources.model_resource.model_index = 10;
	a->x_pos = 640;
	b->resources.model_resource.model_index = 11;
	return TRUE;
}

/* N0000022 / N0000023: remove a bad door (root 2 becomes empty) */
static gboolean
fix_remove_bad_door(LfRdbBlock *self)
{
	if (self->n_roots <= 2)
		return FALSE;
	g_clear_pointer(&self->roots[2].objects, g_array_unref);
	return TRUE;
}

/* N0000035: correct door height */
static gboolean
fix_n0000035(LfRdbBlock *self)
{
	LfRdbObject *a;

	a = fix_object(self, 0, 36);
	if (a == NULL)
		return FALSE;
	a->y_pos = -300;
	return TRUE;
}

/* N0000052: correct lever placement */
static gboolean
fix_n0000052(LfRdbBlock *self)
{
	LfRdbObject *a;

	a = fix_object(self, 0, 24);
	if (a == NULL)
		return FALSE;
	a->x_pos = 543;
	return TRUE;
}

/*
 * W0000009: put a brick wall door model in the first unused model
 * reference, swap a corner near the original exit for a model with a
 * door, move the exit and start marker there, and seal the door with
 * a wall for when the block is not the starting one.
 */
static gboolean
fix_w0000009(LfRdbBlock *self)
{
	LfRdbObject *obj;
	guint16 wall_model_index;
	gint32 x;
	gint32 y;
	gint32 z;
	guint i;

	if (fix_object(self, 5, 39) == NULL || fix_object(self, 8, 0) == NULL ||
	    fix_object(self, 4, 5) == NULL)
		return FALSE;

	wall_model_index = 0;
	for (i = 0; i < LF_RDB_MODEL_REFERENCE_COUNT; i++) {
		LfRdbModelReference *ref;

		ref = &self->model_references[i];
		if (ref->model_id_num == 0) {
			memset(ref, 0, sizeof(*ref));
			g_strlcpy(ref->model_id, "72100", sizeof(ref->model_id));
			ref->model_id_num = 72100;
			g_strlcpy(ref->description, "DOR", sizeof(ref->description));
			wall_model_index = (guint16)i;
			break;
		}
	}

	obj = fix_object(self, 5, 39);
	obj->x_pos += 64;
	obj->z_pos -= 64;
	x = obj->x_pos;
	y = obj->y_pos;
	z = obj->z_pos;
	obj->resources.model_resource.model_index = 35;
	obj->resources.model_resource.y_rotation = -512;

	obj = fix_object(self, 8, 0);
	obj->x_pos = x;
	obj->z_pos = z + 126;

	obj = fix_object(self, 4, 5);
	obj->x_pos = x;
	obj->z_pos = z;

	fix_append_model(self, 8, x, y, z + 128, wall_model_index, -512);
	return TRUE;
}

/* W0000018: two corners become T junctions joined by a corridor */
static gboolean
fix_w0000018(LfRdbBlock *self)
{
	LfRdbObject *a;
	LfRdbObject *b;
	LfRdbObject *door;

	a = fix_object(self, 4, 38);
	b = fix_object(self, 5, 40);
	door = fix_object(self, 2, 0);
	if (a == NULL || b == NULL || door == NULL || fix_object(self, 6, 0) == NULL)
		return FALSE;

	a->resources.model_resource.model_index = 10;
	a->resources.model_resource.y_rotation = -512;
	b->resources.model_resource.model_index = 10;
	b->resources.model_resource.y_rotation = -2560;
	door->resources.model_resource.model_index = 23;
	fix_append_model(self, 6, 1152, -1792, 1920, 11, -512);
	return TRUE;
}

/* W0000020: open the lower western dead end and add a joining stair */
static gboolean
fix_w0000020(LfRdbBlock *self)
{
	LfRdbObject *a;
	LfRdbObject *b;

	a = fix_object(self, 4, 15);
	b = fix_object(self, 5, 34);
	if (a == NULL || b == NULL)
		return FALSE;

	a->resources.model_resource.model_index = 5;
	b->resources.model_resource.model_index = 7;
	b->resources.model_resource.y_rotation = -512;
	fix_append_model(self, 5, 1152, -384, 1408, 4, 512);
	return TRUE;
}

typedef struct {
	gint          index;
	const gchar  *name;
	gboolean    (*apply)(LfRdbBlock *self);
} RdbFix;

/* DFU keys these by BLOCKS.BSA index; the name is checked too */
static const RdbFix rdb_fixes[] = {
	{ 945,  "N0000022.RDB", fix_remove_bad_door },
	{ 946,  "N0000023.RDB", fix_remove_bad_door },
	{ 958,  "N0000035.RDB", fix_n0000035 },
	{ 975,  "N0000052.RDB", fix_n0000052 },
	{ 994,  "N0000071.RDB", fix_n0000071 },
	{ 1025, "W0000009.RDB", fix_w0000009 },
	{ 1034, "W0000018.RDB", fix_w0000018 },
	{ 1036, "W0000020.RDB", fix_w0000020 }
};

static void
apply_fixes(
	LfRdbBlock *self,
	gint        bsa_index
){
	guint i;

	if (bsa_index < 0)
		return;

	for (i = 0; i < G_N_ELEMENTS(rdb_fixes); i++) {
		if (rdb_fixes[i].index != bsa_index ||
		    g_ascii_strcasecmp(rdb_fixes[i].name, self->name) != 0)
			continue;
		if (!rdb_fixes[i].apply(self))
			g_debug("%s: DFU block fix skipped, objects missing", self->name);
		return;
	}
}

LfRdbBlock *
lf_rdb_block_new_from_bytes(
	GBytes       *bytes,
	const gchar  *name,
	gint          bsa_index,
	GError      **error
){
	g_autoptr(LfRdbBlock) self = NULL;
	LfBinReader r;
	const guint8 *data;
	gsize length;

	g_return_val_if_fail(bytes != NULL, NULL);

	self = g_new0(LfRdbBlock, 1);
	self->ref_count = 1;
	self->name = g_strdup(name != NULL ? name : "RDB");
	self->unknown_objects = g_array_new(FALSE, TRUE, sizeof(LfRdbUnknownObject));

	data = (const guint8 *)g_bytes_get_data(bytes, &length);
	lf_bin_reader_init(&r, data, length);

	if (!read_fixed_sections(&r, self, error))
		return NULL;
	if (!read_unknown_list(&r, self, error))
		return NULL;
	if (!read_roots(&r, self, error))
		return NULL;

	apply_fixes(self, bsa_index);
	return (LfRdbBlock *)g_steal_pointer(&self);
}

const gchar *
lf_rdb_block_get_name(LfRdbBlock *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->name;
}

const LfRdbBlockHeader *
lf_rdb_block_get_header(LfRdbBlock *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return &self->header;
}

const LfRdbObjectHeader *
lf_rdb_block_get_object_header(LfRdbBlock *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return &self->object_header;
}

const LfRdbModelReference *
lf_rdb_block_get_model_references(
	LfRdbBlock *self,
	guint      *n_references
){
	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(n_references != NULL, NULL);
	*n_references = LF_RDB_MODEL_REFERENCE_COUNT;
	return self->model_references;
}

const guint32 *
lf_rdb_block_get_model_data(
	LfRdbBlock *self,
	guint      *n_values
){
	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(n_values != NULL, NULL);
	*n_values = LF_RDB_MODEL_REFERENCE_COUNT;
	return self->model_data;
}

const LfRdbUnknownObject *
lf_rdb_block_get_unknown_objects(
	LfRdbBlock *self,
	guint      *n_objects
){
	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(n_objects != NULL, NULL);
	return (const LfRdbUnknownObject *)array_out(self->unknown_objects, n_objects);
}

guint
lf_rdb_block_get_root_count(LfRdbBlock *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->n_roots;
}

gint32
lf_rdb_block_get_root_offset(
	LfRdbBlock *self,
	guint       root
){
	g_return_val_if_fail(self != NULL, -1);
	if (root >= self->n_roots)
		return -1;
	return self->roots[root].root_offset;
}

const LfRdbObject *
lf_rdb_block_get_objects(
	LfRdbBlock *self,
	guint       root,
	guint      *n_objects
){
	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(n_objects != NULL, NULL);
	if (root >= self->n_roots) {
		*n_objects = 0;
		return NULL;
	}
	return (const LfRdbObject *)array_out(self->roots[root].objects, n_objects);
}

/* ================================================================== */
/* Private constructors (formats/lf-block-private.h, M9 U9.5)          */
/* ================================================================== */

LfRmbBlock *
lf_rmb_block_new_empty(const gchar *name)
{
	return rmb_block_new(name);
}

void
lf_rmb_block_set_subrecord_count(
	LfRmbBlock *self,
	guint       count
){
	guint i;

	g_return_if_fail(self != NULL);
	g_return_if_fail(self->subrecords->len == 0 && self->parts == NULL);
	g_return_if_fail(count <= LF_RMB_MAX_SUBRECORDS);

	if (count == 0)
		return;
	g_array_set_size(self->subrecords, count);
	self->parts = g_new0(RmbPart, (gsize)count * 2);
	for (i = 0; i < count * 2; i++)
		rmb_part_init(&self->parts[i]);
}

RmbPart *
lf_rmb_block_get_part(
	LfRmbBlock     *self,
	guint           subrecord,
	LfRmbBlockPart  part
){
	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(subrecord < self->subrecords->len, NULL);
	return &self->parts[2 * subrecord + (guint)part];
}

/* a copy of @src (the same element size), or an empty array like it */
static GArray *
copy_array(GArray *src)
{
	GArray *dst;
	guint size;

	size = g_array_get_element_size(src);
	dst = g_array_sized_new(FALSE, TRUE, size, src->len);
	if (src->len > 0)
		g_array_append_vals(dst, src->data, src->len);
	return dst;
}

void
lf_rmb_part_copy_into(
	RmbPart       *dst,
	const RmbPart *src
){
	g_return_if_fail(dst != NULL && src != NULL);

	rmb_part_clear(dst);
	dst->models = copy_array(src->models);
	dst->flats = copy_array(src->flats);
	dst->section3 = copy_array(src->section3);
	dst->people = copy_array(src->people);
	dst->doors = copy_array(src->doors);
}

LfRmbBlock *
lf_rmb_block_copy(
	LfRmbBlock  *src,
	const gchar *name
){
	LfRmbBlock *self;
	guint i;

	g_return_val_if_fail(src != NULL, NULL);

	self = rmb_block_new(name != NULL ? name : src->name);

	/* the fixed header tables are plain values */
	self->num_block_data_records = src->num_block_data_records;
	self->num_misc_3d_object_records = src->num_misc_3d_object_records;
	self->num_misc_flat_object_records = src->num_misc_flat_object_records;
	memcpy(self->block_positions, src->block_positions, sizeof(self->block_positions));
	memcpy(self->building_data, src->building_data, sizeof(self->building_data));
	memcpy(self->section2_unknown_data, src->section2_unknown_data, sizeof(self->section2_unknown_data));
	memcpy(self->block_data_sizes, src->block_data_sizes, sizeof(self->block_data_sizes));
	memcpy(self->ground_header, src->ground_header, sizeof(self->ground_header));
	memcpy(self->ground_tiles, src->ground_tiles, sizeof(self->ground_tiles));
	memcpy(self->ground_scenery, src->ground_scenery, sizeof(self->ground_scenery));
	memcpy(self->automap, src->automap, sizeof(self->automap));
	self->fld_name = g_strdup(src->fld_name);
	for (i = 0; i < LF_RMB_MAX_SUBRECORDS; i++)
		self->other_names[i] = g_strdup(src->other_names[i]);

	/* the subrecords and their record sets */
	lf_rmb_block_set_subrecord_count(self, src->subrecords->len);
	for (i = 0; i < src->subrecords->len; i++) {
		g_array_index(self->subrecords, LfRmbSubRecord, i) =
			g_array_index(src->subrecords, LfRmbSubRecord, i);
		lf_rmb_part_copy_into(&self->parts[2 * i], &src->parts[2 * i]);
		lf_rmb_part_copy_into(&self->parts[2 * i + 1], &src->parts[2 * i + 1]);
	}

	g_array_unref(self->misc_models);
	g_array_unref(self->misc_flats);
	self->misc_models = copy_array(src->misc_models);
	self->misc_flats = copy_array(src->misc_flats);
	return self;
}

LfRdbBlock *
lf_rdb_block_new_empty(const gchar *name)
{
	LfRdbBlock *self;

	self = g_new0(LfRdbBlock, 1);
	self->ref_count = 1;
	self->name = g_strdup(name != NULL ? name : "RDB");
	self->unknown_objects = g_array_new(FALSE, TRUE, sizeof(LfRdbUnknownObject));
	return self;
}
