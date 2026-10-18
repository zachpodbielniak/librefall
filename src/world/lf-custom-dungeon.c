/*
 * lf-custom-dungeon.c - a dungeon laid out from RDB blocks by the game
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.4.  A plain record: the blocks (each name its own
 * allocation, kept in a parallel pointer array so the LfDungeonBlock
 * array can point into them however it grows), the roster and the
 * per-marker overrides.  See docs/world/custom-dungeons.org.
 */

#include "librefall.h"

#include <string.h>

struct _LfCustomDungeon {
	gint        ref_count;
	gchar      *tag;
	GArray     *blocks;     /* LfDungeonBlock, names point into names */
	GPtrArray  *names;      /* gchar *, owned, parallel to blocks */
	GArray     *roster;     /* gint mobile ids */
	GHashTable *overrides;  /* guint64 * load id -> GINT_TO_POINTER(mobile id + 1) */
};

G_DEFINE_BOXED_TYPE(LfCustomDungeon, lf_custom_dungeon, lf_custom_dungeon_ref, lf_custom_dungeon_unref)

/* a tag is a space-key word: letters, digits, '-' and '_' */
static gboolean
tag_is_valid(const gchar *tag)
{
	const gchar *p;

	if (tag == NULL || *tag == '\0' || strlen(tag) > 64)
		return FALSE;
	for (p = tag; *p != '\0'; p++) {
		if (!g_ascii_isalnum(*p) && *p != '-' && *p != '_')
			return FALSE;
	}
	return TRUE;
}

LfCustomDungeon *
lf_custom_dungeon_new(const gchar *tag)
{
	LfCustomDungeon *self;

	if (!tag_is_valid(tag))
		return NULL;
	self = g_new0(LfCustomDungeon, 1);
	self->ref_count = 1;
	self->tag = g_strdup(tag);
	self->blocks = g_array_new(FALSE, TRUE, sizeof(LfDungeonBlock));
	self->names = g_ptr_array_new_with_free_func(g_free);
	self->roster = g_array_new(FALSE, FALSE, sizeof(gint));
	self->overrides = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	return self;
}

LfCustomDungeon *
lf_custom_dungeon_ref(LfCustomDungeon *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_custom_dungeon_unref(LfCustomDungeon *self)
{
	if (self == NULL)
		return;
	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_free(self->tag);
	g_array_unref(self->blocks);
	g_ptr_array_unref(self->names);
	g_array_unref(self->roster);
	g_hash_table_unref(self->overrides);
	g_free(self);
}

const gchar *
lf_custom_dungeon_get_tag(LfCustomDungeon *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->tag;
}

gint
lf_custom_dungeon_find_block(
	LfCustomDungeon *self,
	gint             x,
	gint             z
){
	guint i;

	g_return_val_if_fail(self != NULL, -1);
	for (i = 0; i < self->blocks->len; i++) {
		const LfDungeonBlock *block;

		block = &g_array_index(self->blocks, LfDungeonBlock, i);
		if (block->x == x && block->z == z)
			return (gint)i;
	}
	return -1;
}

/* whether a starting block exists */
static gboolean
has_start(LfCustomDungeon *self)
{
	guint i;

	for (i = 0; i < self->blocks->len; i++) {
		if (g_array_index(self->blocks, LfDungeonBlock, i).is_starting_block)
			return TRUE;
	}
	return FALSE;
}

gboolean
lf_custom_dungeon_add_block(
	LfCustomDungeon *self,
	gint             x,
	gint             z,
	gboolean         starting,
	const gchar     *block_name
){
	LfDungeonBlock block;
	gchar *name;
	guint i;

	g_return_val_if_fail(self != NULL, FALSE);

	/* the grid stores signed bytes, like MAPS.BSA's own layouts */
	if (block_name == NULL || *block_name == '\0' || x < G_MININT8 || x > G_MAXINT8 ||
	    z < G_MININT8 || z > G_MAXINT8)
		return FALSE;
	if (self->blocks->len >= LF_CUSTOM_DUNGEON_MAX_BLOCKS || lf_custom_dungeon_find_block(self, x, z) >= 0)
		return FALSE;
	if (starting && has_start(self))
		return FALSE;

	name = g_ascii_strup(block_name, -1);
	memset(&block, 0, sizeof(block));
	block.x = (gint8)x;
	block.z = (gint8)z;
	block.is_starting_block = starting;
	block.block_name = name;
	g_ptr_array_add(self->names, name);
	g_array_append_val(self->blocks, block);
	/* the array may have moved: the names did not (each is its own allocation) */
	for (i = 0; i < self->blocks->len; i++)
		g_array_index(self->blocks, LfDungeonBlock, i).block_name =
			(const gchar *)g_ptr_array_index(self->names, i);
	return TRUE;
}

const LfDungeonBlock *
lf_custom_dungeon_get_blocks(
	LfCustomDungeon *self,
	guint           *n_blocks
){
	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(n_blocks != NULL, NULL);

	*n_blocks = self->blocks->len;
	return self->blocks->len > 0 ? (const LfDungeonBlock *)self->blocks->data : NULL;
}

void
lf_custom_dungeon_add_roster(
	LfCustomDungeon *self,
	gint             mobile_id
){
	g_return_if_fail(self != NULL);
	if (mobile_id < 0)
		return;
	g_array_append_val(self->roster, mobile_id);
}

const gint *
lf_custom_dungeon_get_roster(
	LfCustomDungeon *self,
	guint           *n_mobiles
){
	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(n_mobiles != NULL, NULL);

	*n_mobiles = self->roster->len;
	return self->roster->len > 0 ? (const gint *)self->roster->data : NULL;
}

void
lf_custom_dungeon_set_override(
	LfCustomDungeon *self,
	guint64          load_id,
	gint             mobile_id
){
	guint64 *key;

	g_return_if_fail(self != NULL);

	if (mobile_id < 0) {
		g_hash_table_remove(self->overrides, &load_id);
		return;
	}
	key = g_new(guint64, 1);
	*key = load_id;
	g_hash_table_replace(self->overrides, key, GINT_TO_POINTER(mobile_id + 1));
}

gint
lf_custom_dungeon_pick_enemy(
	LfCustomDungeon *self,
	guint64          load_id
){
	gpointer value;
	guint64 mixed;

	g_return_val_if_fail(self != NULL, -1);

	value = g_hash_table_lookup(self->overrides, &load_id);
	if (value != NULL)
		return GPOINTER_TO_INT(value) - 1;
	if (self->roster->len == 0)
		return -1;
	/* splitmix64's finaliser: neighbouring markers spread over the roster */
	mixed = load_id + G_GUINT64_CONSTANT(0x9E3779B97F4A7C15);
	mixed = (mixed ^ (mixed >> 30)) * G_GUINT64_CONSTANT(0xBF58476D1CE4E5B9);
	mixed = (mixed ^ (mixed >> 27)) * G_GUINT64_CONSTANT(0x94D049BB133111EB);
	mixed ^= mixed >> 31;
	return g_array_index(self->roster, gint, (guint)(mixed % self->roster->len));
}

gboolean
lf_custom_dungeon_validate(
	LfCustomDungeon  *self,
	LfBlocksFile     *blocks,
	GError          **error
){
	guint starts;
	guint i;

	g_return_val_if_fail(self != NULL, FALSE);

	if (self->blocks->len == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "custom dungeon %s has no blocks", self->tag);
		return FALSE;
	}
	starts = 0;
	for (i = 0; i < self->blocks->len; i++) {
		const LfDungeonBlock *block;
		guint index;

		block = &g_array_index(self->blocks, LfDungeonBlock, i);
		if (block->is_starting_block)
			starts++;
		if (blocks == NULL)
			continue;
		if (!lf_blocks_file_find_block(blocks, block->block_name, &index)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "custom dungeon %s: block %s not found in BLOCKS.BSA",
			            self->tag, block->block_name);
			return FALSE;
		}
		if (lf_blocks_file_get_block_type(blocks, index) != LF_BLOCK_TYPE_RDB) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "custom dungeon %s: %s is not a dungeon block",
			            self->tag, block->block_name);
			return FALSE;
		}
	}
	if (starts != 1) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "custom dungeon %s has %u starting blocks (one is needed)", self->tag, starts);
		return FALSE;
	}
	return TRUE;
}

GVariant *
lf_custom_dungeon_to_variant(LfCustomDungeon *self)
{
	GVariantBuilder blocks;
	GVariantBuilder roster;
	GVariantBuilder overrides;
	GVariantDict dict;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	guint i;

	g_return_val_if_fail(self != NULL, NULL);

	g_variant_builder_init(&blocks, G_VARIANT_TYPE("a(iibs)"));
	for (i = 0; i < self->blocks->len; i++) {
		const LfDungeonBlock *block;

		block = &g_array_index(self->blocks, LfDungeonBlock, i);
		g_variant_builder_add(&blocks, "(iibs)", (gint32)block->x, (gint32)block->z,
		                      block->is_starting_block, block->block_name);
	}
	g_variant_builder_init(&roster, G_VARIANT_TYPE("ai"));
	for (i = 0; i < self->roster->len; i++)
		g_variant_builder_add(&roster, "i", (gint32)g_array_index(self->roster, gint, i));
	g_variant_builder_init(&overrides, G_VARIANT_TYPE("a(ti)"));
	g_hash_table_iter_init(&iter, self->overrides);
	while (g_hash_table_iter_next(&iter, &key, &value))
		g_variant_builder_add(&overrides, "(ti)", *(guint64 *)key, (gint32)(GPOINTER_TO_INT(value) - 1));

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "tag", "s", self->tag);
	g_variant_dict_insert_value(&dict, "blocks", g_variant_builder_end(&blocks));
	g_variant_dict_insert_value(&dict, "roster", g_variant_builder_end(&roster));
	g_variant_dict_insert_value(&dict, "overrides", g_variant_builder_end(&overrides));
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

LfCustomDungeon *
lf_custom_dungeon_new_from_variant(
	GVariant  *state,
	GError   **error
){
	g_autoptr(LfCustomDungeon) self = NULL;
	g_autoptr(GVariant) blocks = NULL;
	g_autoptr(GVariant) roster = NULL;
	g_autoptr(GVariant) overrides = NULL;
	GVariantIter iter;
	const gchar *tag;
	const gchar *name;
	gint32 x;
	gint32 z;
	gint32 mobile;
	gboolean starting;
	guint64 load_id;

	g_return_val_if_fail(state != NULL, NULL);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT) ||
	    !g_variant_lookup(state, "tag", "&s", &tag)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "custom dungeon state: no \"tag\"");
		return NULL;
	}
	self = lf_custom_dungeon_new(tag);
	if (self == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "custom dungeon state: bad tag \"%s\"", tag);
		return NULL;
	}
	blocks = g_variant_lookup_value(state, "blocks", G_VARIANT_TYPE("a(iibs)"));
	roster = g_variant_lookup_value(state, "roster", G_VARIANT_TYPE("ai"));
	overrides = g_variant_lookup_value(state, "overrides", G_VARIANT_TYPE("a(ti)"));
	if (blocks == NULL || roster == NULL || overrides == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "custom dungeon state %s: \"blocks\", \"roster\" or \"overrides\" missing or mistyped", tag);
		return NULL;
	}
	g_variant_iter_init(&iter, blocks);
	while (g_variant_iter_next(&iter, "(iib&s)", &x, &z, &starting, &name)) {
		if (!lf_custom_dungeon_add_block(self, x, z, starting, name)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "custom dungeon state %s: block %s at (%d, %d) does not fit", tag, name, x, z);
			return NULL;
		}
	}
	g_variant_iter_init(&iter, roster);
	while (g_variant_iter_next(&iter, "i", &mobile))
		lf_custom_dungeon_add_roster(self, mobile);
	g_variant_iter_init(&iter, overrides);
	while (g_variant_iter_next(&iter, "(ti)", &load_id, &mobile))
		lf_custom_dungeon_set_override(self, load_id, mobile);
	if (!lf_custom_dungeon_validate(self, NULL, error))
		return NULL;
	return (LfCustomDungeon *)g_steal_pointer(&self);
}

/* --- M19 (U19.3): the short text form a realm sends its players --- */

gchar *
lf_custom_dungeon_to_text(LfCustomDungeon *self)
{
	GString *text;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	guint i;

	g_return_val_if_fail(self != NULL, NULL);

	/* TAG|x,z,s,NAME;...|mobile,...|load=mobile,...  (names hold no separators) */
	text = g_string_new(self->tag);
	g_string_append_c(text, '|');
	for (i = 0; i < self->blocks->len; i++) {
		const LfDungeonBlock *block;

		block = &g_array_index(self->blocks, LfDungeonBlock, i);
		g_string_append_printf(text, "%s%d,%d,%d,%s", i > 0 ? ";" : "", block->x, block->z,
		                       block->is_starting_block ? 1 : 0, block->block_name);
	}
	g_string_append_c(text, '|');
	for (i = 0; i < self->roster->len; i++)
		g_string_append_printf(text, "%s%d", i > 0 ? "," : "", g_array_index(self->roster, gint, i));
	g_string_append_c(text, '|');
	i = 0;
	g_hash_table_iter_init(&iter, self->overrides);
	while (g_hash_table_iter_next(&iter, &key, &value))
		g_string_append_printf(text, "%s%" G_GUINT64_FORMAT "=%d", i++ > 0 ? "," : "", *(guint64 *)key,
		                       GPOINTER_TO_INT(value) - 1);
	return g_string_free(text, FALSE);
}

/* one whole decimal number of @text (an optional sign, digits, nothing else) */
static gboolean
text_number(
	const gchar *text,
	gint64      *out
){
	gchar *end;

	if (text == NULL || text[0] == '\0')
		return FALSE;
	*out = g_ascii_strtoll(text, &end, 10);
	return *end == '\0' && *out > -G_MAXINT32 && *out < G_MAXINT32;
}

LfCustomDungeon *
lf_custom_dungeon_new_from_text(
	const gchar  *text,
	GError      **error
){
	g_autoptr(LfCustomDungeon) self = NULL;
	g_auto(GStrv) parts = NULL;
	g_auto(GStrv) blocks = NULL;
	g_auto(GStrv) roster = NULL;
	g_auto(GStrv) overrides = NULL;
	guint i;

	g_return_val_if_fail(text != NULL, NULL);

	parts = g_strsplit(text, "|", -1);
	if (g_strv_length(parts) != 4 || (self = lf_custom_dungeon_new(parts[0])) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "custom dungeon text: not TAG|BLOCKS|ROSTER|OVERRIDES");
		return NULL;
	}
	blocks = g_strsplit(parts[1], ";", -1);
	for (i = 0; blocks[i] != NULL; i++) {
		g_auto(GStrv) f = NULL;
		gint64 x;
		gint64 z;
		gint64 starting;

		f = g_strsplit(blocks[i], ",", -1);
		if (g_strv_length(f) != 4 || !text_number(f[0], &x) || !text_number(f[1], &z) ||
		    !text_number(f[2], &starting) || (starting != 0 && starting != 1) || x < -128 || x > 127 ||
		    z < -128 || z > 127 || !lf_custom_dungeon_add_block(self, (gint)x, (gint)z, starting == 1, f[3])) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "custom dungeon text: block \"%s\" does not fit",
			            blocks[i]);
			return NULL;
		}
	}
	roster = g_strsplit(parts[2], ",", -1);
	for (i = 0; parts[2][0] != '\0' && roster[i] != NULL; i++) {
		gint64 mobile;

		if (!text_number(roster[i], &mobile) || mobile < 0 || mobile > 0xffff) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "custom dungeon text: roster \"%s\"", roster[i]);
			return NULL;
		}
		lf_custom_dungeon_add_roster(self, (gint)mobile);
	}
	overrides = g_strsplit(parts[3], ",", -1);
	for (i = 0; parts[3][0] != '\0' && overrides[i] != NULL; i++) {
		gchar *equals;
		gchar *end;
		guint64 load_id;
		gint64 mobile;

		equals = strchr(overrides[i], '=');
		if (equals == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "custom dungeon text: override \"%s\"",
			            overrides[i]);
			return NULL;
		}
		*equals = '\0';
		load_id = g_ascii_strtoull(overrides[i], &end, 10);
		if (overrides[i][0] == '\0' || *end != '\0' || !text_number(equals + 1, &mobile) || mobile < -1 ||
		    mobile > 0xffff) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "custom dungeon text: override of \"%s\"",
			            overrides[i]);
			return NULL;
		}
		lf_custom_dungeon_set_override(self, load_id, (gint)mobile);
	}
	if (!lf_custom_dungeon_validate(self, NULL, error))
		return NULL;
	return (LfCustomDungeon *)g_steal_pointer(&self);
}
