/*
 * lf-test-mw.c - synthetic Morrowind data for the hermetic tests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Writers for the TES3 BSA, ESM, NIF 4.0.0.2, KF and DDS layouts the
 * readers in src/mw/ and libregnum's LrgDdsImage parse.  The values the
 * canned files carry are documented next to each writer; the tests
 * assert exactly those.
 */

#include <librefall.h>
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

#include "fixtures/lf-test-writer.h"
#include "fixtures/lf-test-mw.h"

/* --- BSA --- */

GBytes *
lf_test_mw_bsa(
	guint                n,
	const gchar * const *names,
	GBytes * const      *files
){
	GByteArray *b;
	GByteArray *name_block;
	guint32 *name_offsets;
	guint32 data_offset;
	guint i;

	/* the name block first, to know the hash table offset */
	name_block = g_byte_array_new();
	name_offsets = g_new(guint32, MAX(n, 1u));
	for (i = 0; i < n; i++) {
		g_autofree gchar *stored = g_strdelimit(g_ascii_strdown(names[i], -1), "/", '\\');

		name_offsets[i] = name_block->len;
		lf_tw_bytes(name_block, stored, strlen(stored) + 1);
	}

	b = g_byte_array_new();
	lf_tw_u32(b, 0x100);
	lf_tw_u32(b, n * 12 + name_block->len);  /* hash table, past the header */
	lf_tw_u32(b, n);
	data_offset = 0;
	for (i = 0; i < n; i++) {
		lf_tw_u32(b, (guint32)g_bytes_get_size(files[i]));
		lf_tw_u32(b, data_offset);
		data_offset += (guint32)g_bytes_get_size(files[i]);
	}
	for (i = 0; i < n; i++)
		lf_tw_u32(b, name_offsets[i]);
	lf_tw_bytes(b, name_block->data, name_block->len);
	for (i = 0; i < n; i++) {
		guint32 lo;
		guint32 hi;

		lf_mw_bsa_hash_name(names[i], &lo, &hi);
		lf_tw_u32(b, lo);
		lf_tw_u32(b, hi);
	}
	for (i = 0; i < n; i++)
		lf_tw_bytes(b, g_bytes_get_data(files[i], NULL), g_bytes_get_size(files[i]));

	g_free(name_offsets);
	g_byte_array_unref(name_block);
	return g_byte_array_free_to_bytes(b);
}

/* --- ESM --- */

struct _LfTestMwEsm {
	GByteArray *b;
	gsize       record;      /* offset of the open record's header, or 0 */
	gboolean    open;
	guint32     count;
	gsize       hedr_count;  /* offset of the HEDR record count */
};

static void
close_record(LfTestMwEsm *esm)
{
	if (!esm->open)
		return;
	lf_tw_patch_u32(esm->b, esm->record + 4, (guint32)(esm->b->len - esm->record - 16));
	esm->open = FALSE;
}

void
lf_test_mw_esm_record(
	LfTestMwEsm *esm,
	const gchar *type,
	guint32      flags
){
	close_record(esm);
	esm->record = esm->b->len;
	esm->open = TRUE;
	esm->count++;
	lf_tw_bytes(esm->b, type, 4);
	lf_tw_u32(esm->b, 0);
	lf_tw_u32(esm->b, 0);
	lf_tw_u32(esm->b, flags);
}

void
lf_test_mw_esm_sub(
	LfTestMwEsm *esm,
	const gchar *type,
	const void  *data,
	gsize        size
){
	lf_tw_bytes(esm->b, type, 4);
	lf_tw_u32(esm->b, (guint32)size);
	if (size > 0)
		lf_tw_bytes(esm->b, data, size);
}

void
lf_test_mw_esm_sub_string(
	LfTestMwEsm *esm,
	const gchar *type,
	const gchar *text
){
	lf_test_mw_esm_sub(esm, type, text, strlen(text) + 1);
}

void
lf_test_mw_esm_sub_fixed(
	LfTestMwEsm *esm,
	const gchar *type,
	const gchar *text,
	gsize        size
){
	g_autofree gchar *padded = g_malloc0(size);

	memcpy(padded, text, MIN(strlen(text), size));
	lf_test_mw_esm_sub(esm, type, padded, size);
}

LfTestMwEsm *
lf_test_mw_esm_new(
	guint32              file_type,
	const gchar         *author,
	const gchar         *description,
	const gchar * const *masters
){
	LfTestMwEsm *esm;
	GByteArray *hedr;
	guint i;

	esm = g_new0(LfTestMwEsm, 1);
	esm->b = g_byte_array_new();
	lf_test_mw_esm_record(esm, "TES3", 0);

	hedr = g_byte_array_new();
	lf_tw_f32(hedr, 1.3f);
	lf_tw_u32(hedr, file_type);
	lf_tw_fixed(hedr, author, 32);
	lf_tw_fixed(hedr, description, 256);
	lf_tw_u32(hedr, 0);
	lf_tw_bytes(esm->b, "HEDR", 4);
	lf_tw_u32(esm->b, hedr->len);
	esm->hedr_count = esm->b->len + hedr->len - 4;
	lf_tw_bytes(esm->b, hedr->data, hedr->len);
	g_byte_array_unref(hedr);

	for (i = 0; masters != NULL && masters[i] != NULL; i++) {
		guint8 size[8];

		memset(size, 0, sizeof size);
		lf_test_mw_esm_sub_string(esm, "MAST", masters[i]);
		lf_test_mw_esm_sub(esm, "DATA", size, sizeof size);
	}
	return esm;
}

GBytes *
lf_test_mw_esm_finish(LfTestMwEsm *esm)
{
	GBytes *bytes;

	close_record(esm);
	/* the header's count leaves out the TES3 record itself */
	lf_tw_patch_u32(esm->b, esm->hedr_count, esm->count - 1);
	bytes = g_byte_array_free_to_bytes(esm->b);
	g_free(esm);
	return bytes;
}

/*
 * lf_test_mw_esm_sample:
 *   RACE "Test Race": FNAM "Testling", skill 8 +5 (others -1), strength
 *     40/30, heights 1.1/0.9, weights 1.2/0.8, flags playable, spells
 *     "test_ability"
 *   BODY "b_test_head": head, skin, female flag, race "Test Race"
 *   ARMO "test_cuirass": type 1, weight 25, value 100, health 300,
 *     enchant 10, rating 15; parts cuirass (male "a_test_m", female
 *     "a_test_f") and left pauldron (male "a_test_lp")
 *   CLOT "test_shirt": type 2, weight 1, value 5, enchant 20; part
 *     cuirass (male "c_test_shirt")
 *   WEAP "test_dagger": defined twice, the second (value 30) wins:
 *     type 0, weight 3, health 400, speed 2.5, reach 1, chop 4-5,
 *     slash 3-6, thrust 7-8, flags 2
 *   CREA "test_crab": level 3, health 20, attacks 1-2 3-4 5-6, gold 7,
 *     scale 1.5, one item 2 x "test_meat"
 *   NPC_ "test_npc": female, race "Test Race", class "Guard", level 5,
 *     52-byte NPDT with strength 50, skill 0 = 30, health 60, gold 12
 *   NPC_ "test_auto": autocalculated (12-byte NPDT), level 9, gold 99
 *   STAT "test_static": MODL "s\\test.nif"
 *   MISC "test_deleted": a DELE subrecord
 */
GBytes *
lf_test_mw_esm_sample(void)
{
	LfTestMwEsm *esm;
	GByteArray *d;
	guint i;

	esm = lf_test_mw_esm_new(1, "librefall tests", "synthetic master", NULL);

	/* RACE */
	lf_test_mw_esm_record(esm, "RACE", 0);
	lf_test_mw_esm_sub_string(esm, "NAME", "Test Race");
	lf_test_mw_esm_sub_string(esm, "FNAM", "Testling");
	d = g_byte_array_new();
	for (i = 0; i < 7; i++) {
		lf_tw_i32(d, i == 0 ? 8 : -1);
		lf_tw_i32(d, i == 0 ? 5 : 0);
	}
	for (i = 0; i < 8; i++) {
		lf_tw_i32(d, i == 0 ? 40 : 35);
		lf_tw_i32(d, i == 0 ? 30 : 35);
	}
	lf_tw_f32(d, 1.1f);
	lf_tw_f32(d, 0.9f);
	lf_tw_f32(d, 1.2f);
	lf_tw_f32(d, 0.8f);
	lf_tw_u32(d, 1);
	lf_test_mw_esm_sub(esm, "RADT", d->data, d->len);
	g_byte_array_unref(d);
	lf_test_mw_esm_sub_fixed(esm, "NPCS", "test_ability", 32);
	lf_test_mw_esm_sub_string(esm, "DESC", "A race made for tests.");

	/* BODY */
	lf_test_mw_esm_record(esm, "BODY", 0);
	lf_test_mw_esm_sub_string(esm, "NAME", "b_test_head");
	lf_test_mw_esm_sub_string(esm, "MODL", "b\\b_test_head.nif");
	lf_test_mw_esm_sub_string(esm, "FNAM", "Test Race");
	{
		static const guint8 bydt[4] = { 0, 0, 1, 0 };

		lf_test_mw_esm_sub(esm, "BYDT", bydt, sizeof bydt);
	}

	/* ARMO */
	lf_test_mw_esm_record(esm, "ARMO", 0);
	lf_test_mw_esm_sub_string(esm, "NAME", "test_cuirass");
	lf_test_mw_esm_sub_string(esm, "MODL", "a\\test_cuirass_gnd.nif");
	lf_test_mw_esm_sub_string(esm, "FNAM", "Test Cuirass");
	d = g_byte_array_new();
	lf_tw_i32(d, 1);
	lf_tw_f32(d, 25.0f);
	lf_tw_i32(d, 100);
	lf_tw_i32(d, 300);
	lf_tw_i32(d, 10);
	lf_tw_i32(d, 15);
	lf_test_mw_esm_sub(esm, "AODT", d->data, d->len);
	g_byte_array_unref(d);
	lf_test_mw_esm_sub_string(esm, "ITEX", "a\\tx_test_cuirass.tga");
	{
		static const guint8 cuirass = 3;
		static const guint8 pauldron = 24;

		lf_test_mw_esm_sub(esm, "INDX", &cuirass, 1);
		lf_test_mw_esm_sub_string(esm, "BNAM", "a_test_m");
		lf_test_mw_esm_sub_string(esm, "CNAM", "a_test_f");
		lf_test_mw_esm_sub(esm, "INDX", &pauldron, 1);
		lf_test_mw_esm_sub_string(esm, "BNAM", "a_test_lp");
	}

	/* CLOT */
	lf_test_mw_esm_record(esm, "CLOT", 0);
	lf_test_mw_esm_sub_string(esm, "NAME", "test_shirt");
	d = g_byte_array_new();
	lf_tw_i32(d, 2);
	lf_tw_f32(d, 1.0f);
	lf_tw_u16(d, 5);
	lf_tw_u16(d, 20);
	lf_test_mw_esm_sub(esm, "CTDT", d->data, d->len);
	g_byte_array_unref(d);
	{
		static const guint8 cuirass = 3;

		lf_test_mw_esm_sub(esm, "INDX", &cuirass, 1);
		lf_test_mw_esm_sub_string(esm, "BNAM", "c_test_shirt");
	}

	/* WEAP, twice: the later definition wins */
	for (i = 0; i < 2; i++) {
		lf_test_mw_esm_record(esm, "WEAP", 0);
		lf_test_mw_esm_sub_string(esm, "NAME", "test_dagger");
		lf_test_mw_esm_sub_string(esm, "MODL", "w\\test_dagger.nif");
		d = g_byte_array_new();
		lf_tw_f32(d, 3.0f);
		lf_tw_i32(d, i == 0 ? 10 : 30);
		lf_tw_u16(d, 0);
		lf_tw_u16(d, 400);
		lf_tw_f32(d, 2.5f);
		lf_tw_f32(d, 1.0f);
		lf_tw_u16(d, 50);
		lf_tw_u8(d, 4);
		lf_tw_u8(d, 5);
		lf_tw_u8(d, 3);
		lf_tw_u8(d, 6);
		lf_tw_u8(d, 7);
		lf_tw_u8(d, 8);
		lf_tw_u32(d, 2);
		lf_test_mw_esm_sub(esm, "WPDT", d->data, d->len);
		g_byte_array_unref(d);
	}

	/* CREA */
	lf_test_mw_esm_record(esm, "CREA", 0);
	lf_test_mw_esm_sub_string(esm, "NAME", "test_crab");
	lf_test_mw_esm_sub_string(esm, "MODL", "r\\test_crab.nif");
	d = g_byte_array_new();
	lf_tw_i32(d, 0);   /* type */
	lf_tw_i32(d, 3);   /* level */
	for (i = 0; i < 8; i++)
		lf_tw_i32(d, 10 + (gint32)i);
	lf_tw_i32(d, 20);  /* health */
	lf_tw_i32(d, 0);
	lf_tw_i32(d, 50);
	lf_tw_i32(d, 0);   /* soul */
	lf_tw_i32(d, 30);
	lf_tw_i32(d, 5);
	lf_tw_i32(d, 5);
	for (i = 0; i < 6; i++)
		lf_tw_i32(d, (gint32)i + 1);
	lf_tw_i32(d, 7);   /* gold */
	lf_test_mw_esm_sub(esm, "NPDT", d->data, d->len);
	g_byte_array_unref(d);
	d = g_byte_array_new();
	lf_tw_u32(d, 0x8);
	lf_test_mw_esm_sub(esm, "FLAG", d->data, d->len);
	g_byte_array_unref(d);
	d = g_byte_array_new();
	lf_tw_f32(d, 1.5f);
	lf_test_mw_esm_sub(esm, "XSCL", d->data, d->len);
	g_byte_array_unref(d);
	d = g_byte_array_new();
	lf_tw_i32(d, 2);
	lf_tw_fixed(d, "test_meat", 32);
	lf_test_mw_esm_sub(esm, "NPCO", d->data, d->len);
	g_byte_array_unref(d);

	/* NPC_ with full statistics */
	lf_test_mw_esm_record(esm, "NPC_", 0);
	lf_test_mw_esm_sub_string(esm, "NAME", "test_npc");
	lf_test_mw_esm_sub_string(esm, "FNAM", "Testa");
	lf_test_mw_esm_sub_string(esm, "RNAM", "Test Race");
	lf_test_mw_esm_sub_string(esm, "CNAM", "Guard");
	lf_test_mw_esm_sub_string(esm, "BNAM", "b_test_head");
	lf_test_mw_esm_sub_string(esm, "KNAM", "b_test_hair");
	d = g_byte_array_new();
	lf_tw_i16(d, 5);
	for (i = 0; i < 8; i++)
		lf_tw_u8(d, i == 0 ? 50 : 40);
	for (i = 0; i < 27; i++)
		lf_tw_u8(d, i == 0 ? 30 : 10);
	lf_tw_u8(d, 0);
	lf_tw_u16(d, 60);
	lf_tw_u16(d, 70);
	lf_tw_u16(d, 80);
	lf_tw_u8(d, 50);
	lf_tw_u8(d, 1);
	lf_tw_u8(d, 2);
	lf_tw_u8(d, 0);
	lf_tw_i32(d, 12);
	lf_test_mw_esm_sub(esm, "NPDT", d->data, d->len);
	g_byte_array_unref(d);
	d = g_byte_array_new();
	lf_tw_u32(d, 0x1);
	lf_test_mw_esm_sub(esm, "FLAG", d->data, d->len);
	g_byte_array_unref(d);
	d = g_byte_array_new();
	lf_tw_i32(d, 1);
	lf_tw_fixed(d, "test_shirt", 32);
	lf_test_mw_esm_sub(esm, "NPCO", d->data, d->len);
	g_byte_array_unref(d);

	/* NPC_ autocalculated */
	lf_test_mw_esm_record(esm, "NPC_", 0);
	lf_test_mw_esm_sub_string(esm, "NAME", "test_auto");
	lf_test_mw_esm_sub_string(esm, "RNAM", "Test Race");
	d = g_byte_array_new();
	lf_tw_i16(d, 9);
	lf_tw_u8(d, 40);
	lf_tw_u8(d, 0);
	lf_tw_u8(d, 0);
	lf_tw_zeros(d, 3);
	lf_tw_i32(d, 99);
	lf_test_mw_esm_sub(esm, "NPDT", d->data, d->len);
	g_byte_array_unref(d);
	d = g_byte_array_new();
	lf_tw_u32(d, 0x10);
	lf_test_mw_esm_sub(esm, "FLAG", d->data, d->len);
	g_byte_array_unref(d);

	/* an untyped record and a deleted one */
	lf_test_mw_esm_record(esm, "STAT", 0);
	lf_test_mw_esm_sub_string(esm, "NAME", "test_static");
	lf_test_mw_esm_sub_string(esm, "MODL", "s\\test.nif");
	lf_test_mw_esm_record(esm, "MISC", 0);
	lf_test_mw_esm_sub_string(esm, "NAME", "test_deleted");
	{
		static const guint8 zero[4] = { 0, 0, 0, 0 };

		lf_test_mw_esm_sub(esm, "DELE", zero, sizeof zero);
	}
	return lf_test_mw_esm_finish(esm);
}

/* --- NIF --- */

#define NIF_HEADER "NetImmerse File Format, Version 4.0.0.2\n"

struct _LfTestMwNif {
	GByteArray *b;
	gint        count;
	gsize       count_offset;
};

static const gfloat identity_rotation[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };

LfTestMwNif *
lf_test_mw_nif_new(void)
{
	LfTestMwNif *nif;

	nif = g_new0(LfTestMwNif, 1);
	nif->b = g_byte_array_new();
	lf_tw_bytes(nif->b, NIF_HEADER, strlen(NIF_HEADER));
	lf_tw_u32(nif->b, 0x04000002);
	nif->count_offset = nif->b->len;
	lf_tw_u32(nif->b, 0);
	return nif;
}

void
lf_test_mw_nif_string(
	GByteArray  *b,
	const gchar *s
){
	lf_tw_u32(b, (guint32)strlen(s));
	lf_tw_bytes(b, s, strlen(s));
}

gint
lf_test_mw_nif_block(
	LfTestMwNif *nif,
	const gchar *type
){
	lf_test_mw_nif_string(nif->b, type);
	return nif->count++;
}

GByteArray *
lf_test_mw_nif_buffer(LfTestMwNif *nif)
{
	return nif->b;
}

GBytes *
lf_test_mw_nif_finish(
	LfTestMwNif  *nif,
	guint         n_roots,
	const gint32 *roots
){
	GBytes *bytes;

	lf_test_mw_nif_refs(nif->b, n_roots, roots);
	lf_tw_patch_u32(nif->b, nif->count_offset, (guint32)nif->count);
	bytes = g_byte_array_free_to_bytes(nif->b);
	g_free(nif);
	return bytes;
}

void
lf_test_mw_nif_refs(
	GByteArray   *b,
	guint         n,
	const gint32 *refs
){
	guint i;

	lf_tw_u32(b, n);
	for (i = 0; i < n; i++)
		lf_tw_i32(b, refs[i]);
}

static void
object_net(
	GByteArray  *b,
	const gchar *name,
	gint32       extra,
	gint32       controller
){
	lf_test_mw_nif_string(b, name);
	lf_tw_i32(b, extra);
	lf_tw_i32(b, controller);
}

void
lf_test_mw_nif_av(
	GByteArray   *b,
	const gchar  *name,
	gint32        extra,
	gint32        controller,
	guint16       flags,
	const gfloat *translation,
	const gfloat *rotation,
	gfloat        scale,
	guint         n_props,
	const gint32 *props
){
	guint i;

	object_net(b, name, extra, controller);
	lf_tw_u16(b, flags);
	for (i = 0; i < 3; i++)
		lf_tw_f32(b, translation != NULL ? translation[i] : 0.0f);
	for (i = 0; i < 9; i++)
		lf_tw_f32(b, rotation != NULL ? rotation[i] : identity_rotation[i]);
	lf_tw_f32(b, scale);
	lf_tw_zeros(b, 12);              /* velocity */
	lf_test_mw_nif_refs(b, n_props, props);
	lf_tw_u32(b, 0);                 /* no bounding volume */
}

static void
node(
	LfTestMwNif  *nif,
	const gchar  *type,
	const gchar  *name,
	guint16       flags,
	const gfloat *translation,
	const gfloat *rotation,
	guint         n_props,
	const gint32 *props,
	guint         n_children,
	const gint32 *children
){
	lf_test_mw_nif_block(nif, type);
	lf_test_mw_nif_av(nif->b, name, -1, -1, flags, translation, rotation, 1.0f, n_props, props);
	lf_test_mw_nif_refs(nif->b, n_children, children);
	lf_tw_u32(nif->b, 0);  /* effects */
}

static void
shape(
	LfTestMwNif  *nif,
	const gchar  *type,
	const gchar  *name,
	guint16       flags,
	guint         n_props,
	const gint32 *props,
	gint32        data,
	gint32        skin
){
	lf_test_mw_nif_block(nif, type);
	lf_test_mw_nif_av(nif->b, name, -1, -1, flags, NULL, NULL, 1.0f, n_props, props);
	lf_tw_i32(nif->b, data);
	lf_tw_i32(nif->b, skin);
}

void
lf_test_mw_nif_geometry_data(
	GByteArray   *b,
	guint16       n_vertices,
	const gfloat *vertices,
	const gfloat *normals,
	const gfloat *colors,
	const gfloat *uvs
){
	guint i;

	lf_tw_u16(b, n_vertices);
	lf_tw_u32(b, vertices != NULL);
	for (i = 0; vertices != NULL && i < (guint)n_vertices * 3; i++)
		lf_tw_f32(b, vertices[i]);
	lf_tw_u32(b, normals != NULL);
	for (i = 0; normals != NULL && i < (guint)n_vertices * 3; i++)
		lf_tw_f32(b, normals[i]);
	for (i = 0; i < 3; i++)
		lf_tw_f32(b, 0.5f);          /* center */
	lf_tw_f32(b, 1.0f);              /* radius */
	lf_tw_u32(b, colors != NULL);
	for (i = 0; colors != NULL && i < (guint)n_vertices * 4; i++)
		lf_tw_f32(b, colors[i]);
	lf_tw_u16(b, uvs != NULL ? 1 : 0);
	lf_tw_u32(b, uvs != NULL);
	for (i = 0; uvs != NULL && i < (guint)n_vertices * 2; i++)
		lf_tw_f32(b, uvs[i]);
}

static void
tex_desc(
	GByteArray *b,
	gint32      source
){
	lf_tw_i32(b, source);
	lf_tw_u32(b, 3);   /* wrap both */
	lf_tw_u32(b, 2);   /* trilinear */
	lf_tw_u32(b, 0);   /* UV set */
	lf_tw_i16(b, 0);
	lf_tw_i16(b, -75);
	lf_tw_u16(b, 0);
}

void
lf_test_mw_nif_time_controller(
	GByteArray *b,
	gint32      next,
	guint16     flags,
	gfloat      start,
	gfloat      stop,
	gint32      target
){
	lf_tw_i32(b, next);
	lf_tw_u16(b, flags);
	lf_tw_f32(b, 1.0f);
	lf_tw_f32(b, 0.0f);
	lf_tw_f32(b, start);
	lf_tw_f32(b, stop);
	lf_tw_i32(b, target);
}

GBytes *
lf_test_mw_nif_quad(void)
{
	static const gfloat vertices[12] = { 0, 0, 0,  1, 0, 0,  1, 1, 0,  0, 1, 0 };
	static const gfloat normals[12] = { 0, 0, 1,  0, 0, 1,  0, 0, 1,  0, 0, 1 };
	static const gfloat colors[16] = { 1, 0, 0, 1,  0, 1, 0, 1,  0, 0, 1, 1,  1, 1, 1, 0.5f };
	static const gfloat uvs[8] = { 0, 0,  1, 0,  1, 1,  0, 1 };
	static const gfloat root_translation[3] = { 10, 0, 0 };
	/* 90 degrees about Z, row by row: x' = -y, y' = x */
	static const gfloat root_rotation[9] = { 0, -1, 0,  1, 0, 0,  0, 0, 1 };
	static const gint32 root_props[3] = { 1, 2, 3 };
	static const gint32 root_children[4] = { 4, 6, 8, 9 };
	static const gint32 strip_props[1] = { 12 };
	static const gint32 collision_children[1] = { 11 };
	static const gint32 roots[1] = { 0 };
	LfTestMwNif *nif;
	GByteArray *b;
	guint i;

	nif = lf_test_mw_nif_new();
	b = nif->b;

	/* 0 */
	node(nif, "NiNode", "Scene Root", 0, root_translation, root_rotation, 3, root_props,
	     4, root_children);

	/* 1: base texture from block 10; six more slots absent */
	lf_test_mw_nif_block(nif, "NiTexturingProperty");
	object_net(b, "", -1, -1);
	lf_tw_u16(b, 0);
	lf_tw_u32(b, 2);   /* modulate */
	lf_tw_u32(b, 7);
	lf_tw_u32(b, 1);
	tex_desc(b, 10);
	for (i = 0; i < 5; i++)
		lf_tw_u32(b, 0);
	lf_tw_u32(b, 0);   /* decal 0 */

	/* 2 */
	lf_test_mw_nif_block(nif, "NiMaterialProperty");
	object_net(b, "Material", -1, -1);
	lf_tw_u16(b, 1);
	for (i = 0; i < 3; i++)
		lf_tw_f32(b, 0.5f);             /* ambient */
	lf_tw_f32(b, 1.0f);
	lf_tw_f32(b, 0.5f);
	lf_tw_f32(b, 0.25f);                /* diffuse */
	for (i = 0; i < 6; i++)
		lf_tw_f32(b, 0.0f);             /* specular, emissive */
	lf_tw_f32(b, 10.0f);                /* glossiness */
	lf_tw_f32(b, 0.75f);                /* alpha */

	/* 3: blend (src 6, dst 7) and alpha test (function 6, 128) */
	lf_test_mw_nif_block(nif, "NiAlphaProperty");
	object_net(b, "", -1, -1);
	lf_tw_u16(b, 0x1 | (6 << 1) | (7 << 5) | 0x200 | (6 << 10));
	lf_tw_u8(b, 128);

	/* 4, 5: the quad */
	shape(nif, "NiTriShape", "Quad", 0, 0, NULL, 5, -1);
	lf_test_mw_nif_block(nif, "NiTriShapeData");
	lf_test_mw_nif_geometry_data(b, 4, vertices, normals, colors, uvs);
	lf_tw_u16(b, 2);
	lf_tw_u32(b, 6);
	lf_tw_u16(b, 0);
	lf_tw_u16(b, 1);
	lf_tw_u16(b, 2);
	lf_tw_u16(b, 0);
	lf_tw_u16(b, 2);
	lf_tw_u16(b, 3);
	lf_tw_u16(b, 1);   /* one match group */
	lf_tw_u16(b, 2);
	lf_tw_u16(b, 0);
	lf_tw_u16(b, 3);

	/* 6, 7: the same quad as one strip 0 1 3 2, plus a degenerate join */
	shape(nif, "NiTriStrips", "Strip", 0, 1, strip_props, 7, -1);
	lf_test_mw_nif_block(nif, "NiTriStripsData");
	lf_test_mw_nif_geometry_data(b, 4, vertices, NULL, NULL, NULL);
	lf_tw_u16(b, 2);
	lf_tw_u16(b, 1);
	lf_tw_u16(b, 5);
	lf_tw_u16(b, 0);
	lf_tw_u16(b, 1);
	lf_tw_u16(b, 3);
	lf_tw_u16(b, 2);
	lf_tw_u16(b, 2);

	/* 8: hidden; 9, 11: collision */
	shape(nif, "NiTriShape", "Hidden", 1, 0, NULL, 5, -1);
	node(nif, "RootCollisionNode", "Collision", 0, NULL, NULL, 0, NULL, 1, collision_children);

	/* 10 */
	lf_test_mw_nif_block(nif, "NiSourceTexture");
	object_net(b, "", -1, -1);
	lf_tw_u8(b, 1);
	lf_test_mw_nif_string(b, "tx_test.tga");
	lf_tw_u32(b, 5);
	lf_tw_u32(b, 2);
	lf_tw_u32(b, 3);
	lf_tw_u8(b, 1);

	/* 11 */
	shape(nif, "NiTriShape", "CollisionShape", 0, 0, NULL, 5, -1);

	/* 12: depth test without depth writes, for the strip only */
	lf_test_mw_nif_block(nif, "NiZBufferProperty");
	object_net(b, "", -1, -1);
	lf_tw_u16(b, 0x1);

	return lf_test_mw_nif_finish(nif, 1, roots);
}

GBytes *
lf_test_mw_nif_skinned(void)
{
	static const gfloat vertices[9] = { 0, 0, 10,  0, 0, 15,  0, 0, 20 };
	static const gfloat up10[3] = { 0, 0, 10 };
	static const gint32 root_children[2] = { 1, 3 };
	static const gint32 a_children[1] = { 2 };
	static const gint32 bones[2] = { 1, 2 };
	static const gint32 roots[1] = { 0 };
	LfTestMwNif *nif;
	GByteArray *b;
	guint i;

	nif = lf_test_mw_nif_new();
	b = nif->b;

	node(nif, "NiNode", "Bip01", 0, NULL, NULL, 0, NULL, 2, root_children);   /* 0 */
	node(nif, "NiNode", "Bone A", 0, up10, NULL, 0, NULL, 1, a_children);     /* 1 */
	node(nif, "NiNode", "Bone B", 0, up10, NULL, 0, NULL, 0, NULL);           /* 2 */
	shape(nif, "NiTriShape", "Skin", 0, 0, NULL, 4, 5);                       /* 3 */

	lf_test_mw_nif_block(nif, "NiTriShapeData");                              /* 4 */
	lf_test_mw_nif_geometry_data(b, 3, vertices, NULL, NULL, NULL);
	lf_tw_u16(b, 1);
	lf_tw_u32(b, 3);
	lf_tw_u16(b, 0);
	lf_tw_u16(b, 1);
	lf_tw_u16(b, 2);
	lf_tw_u16(b, 0);

	lf_test_mw_nif_block(nif, "NiSkinInstance");                              /* 5 */
	lf_tw_i32(b, 6);
	lf_tw_i32(b, 0);
	lf_test_mw_nif_refs(b, 2, bones);

	/* 6: identity overall transform; each bone's offset is the inverse
	 * of its bind pose (translation -10 and -20) */
	lf_test_mw_nif_block(nif, "NiSkinData");
	for (i = 0; i < 9; i++)
		lf_tw_f32(b, identity_rotation[i]);
	for (i = 0; i < 3; i++)
		lf_tw_f32(b, 0.0f);
	lf_tw_f32(b, 1.0f);
	lf_tw_u32(b, 2);
	lf_tw_i32(b, -1);
	for (i = 0; i < 2; i++) {
		guint k;

		for (k = 0; k < 9; k++)
			lf_tw_f32(b, identity_rotation[k]);
		lf_tw_f32(b, 0.0f);
		lf_tw_f32(b, 0.0f);
		lf_tw_f32(b, i == 0 ? -10.0f : -20.0f);
		lf_tw_f32(b, 1.0f);
		lf_tw_zeros(b, 16);            /* bounding sphere */
		lf_tw_u16(b, 2);
		lf_tw_u16(b, i == 0 ? 0 : 1);
		lf_tw_f32(b, i == 0 ? 1.0f : 0.5f);
		lf_tw_u16(b, i == 0 ? 1 : 2);
		lf_tw_f32(b, i == 0 ? 0.5f : 1.0f);
	}
	return lf_test_mw_nif_finish(nif, 1, roots);
}

static void
key_group_header(
	GByteArray *b,
	guint32     n,
	guint32     type
){
	lf_tw_u32(b, n);
	if (n > 0)
		lf_tw_u32(b, type);
}

GBytes *
lf_test_mw_nif_effects(void)
{
	static const gfloat vertices[12] = { 0, 0, 0,  1, 0, 0,  1, 1, 0,  0, 1, 0 };
	static const gfloat uvs[8] = { 0, 0,  1, 0,  1, 1,  0, 1 };
	static const gfloat up5[3] = { 0, 0, 5 };
	static const gint32 root_children[3] = { 1, 7, 12 };
	static const gint32 scroll_props[1] = { 2 };
	static const gint32 roots[1] = { 0 };
	LfTestMwNif *nif;
	GByteArray *b;
	guint i;

	nif = lf_test_mw_nif_new();
	b = nif->b;

	/* 0 */
	node(nif, "NiNode", "Scene Root", 0, NULL, NULL, 0, NULL, 3, root_children);

	/* 1: the shape, its controllers from 3 */
	lf_test_mw_nif_block(nif, "NiTriShape");
	lf_test_mw_nif_av(b, "Scroll", -1, 3, 0, NULL, NULL, 1.0f, 1, scroll_props);
	lf_tw_i32(b, 4);
	lf_tw_i32(b, -1);

	/* 2: the material, its alpha controller 5 */
	lf_test_mw_nif_block(nif, "NiMaterialProperty");
	object_net(b, "Material", -1, 5);
	lf_tw_u16(b, 1);
	for (i = 0; i < 12; i++)
		lf_tw_f32(b, 1.0f);            /* ambient, diffuse, specular, emissive */
	lf_tw_f32(b, 10.0f);
	lf_tw_f32(b, 1.0f);

	/* 3: UV scroll, looping 0 .. 1, data 8; next the visibility 6 */
	lf_test_mw_nif_block(nif, "NiUVController");
	lf_test_mw_nif_time_controller(b, 6, 0x8, 0.0f, 1.0f, 1);
	lf_tw_u16(b, 0);
	lf_tw_i32(b, 8);

	/* 4: the quad's data */
	lf_test_mw_nif_block(nif, "NiTriShapeData");
	lf_test_mw_nif_geometry_data(b, 4, vertices, NULL, NULL, uvs);
	lf_tw_u16(b, 2);
	lf_tw_u32(b, 6);
	lf_tw_u16(b, 0);
	lf_tw_u16(b, 1);
	lf_tw_u16(b, 2);
	lf_tw_u16(b, 0);
	lf_tw_u16(b, 2);
	lf_tw_u16(b, 3);
	lf_tw_u16(b, 0);

	/* 5: alpha 1 -> 0 over 0 .. 2, clamped, data 9 */
	lf_test_mw_nif_block(nif, "NiAlphaController");
	lf_test_mw_nif_time_controller(b, -1, 0x8 | (2 << 1), 0.0f, 2.0f, 2);
	lf_tw_i32(b, 9);

	/* 6: visibility looping 0 .. 2, data 11; next the morph 10 */
	lf_test_mw_nif_block(nif, "NiVisController");
	lf_test_mw_nif_time_controller(b, 10, 0x8, 0.0f, 2.0f, 1);
	lf_tw_i32(b, 11);

	/* 7: the particles, controller 13, data 14 */
	lf_test_mw_nif_block(nif, "NiAutoNormalParticles");
	lf_test_mw_nif_av(b, "Sparks", -1, 13, 0, NULL, NULL, 1.0f, 0, NULL);
	lf_tw_i32(b, 14);
	lf_tw_i32(b, -1);

	/* 8: u offset 0 -> 1 linear; the other three groups empty */
	lf_test_mw_nif_block(nif, "NiUVData");
	lf_tw_u32(b, 2);
	lf_tw_u32(b, 1);
	lf_tw_f32(b, 0.0f);
	lf_tw_f32(b, 0.0f);
	lf_tw_f32(b, 1.0f);
	lf_tw_f32(b, 1.0f);
	for (i = 0; i < 3; i++)
		lf_tw_u32(b, 0);

	/* 9: 1 -> 0 linear over 0 .. 2 */
	lf_test_mw_nif_block(nif, "NiFloatData");
	lf_tw_u32(b, 2);
	lf_tw_u32(b, 1);
	lf_tw_f32(b, 0.0f);
	lf_tw_f32(b, 1.0f);
	lf_tw_f32(b, 2.0f);
	lf_tw_f32(b, 0.0f);

	/* 10: the morph, clamped 0 .. 1, data 15 */
	lf_test_mw_nif_block(nif, "NiGeomMorpherController");
	lf_test_mw_nif_time_controller(b, -1, 0x8 | (2 << 1), 0.0f, 1.0f, 1);
	lf_tw_i32(b, 15);
	lf_tw_u8(b, 0);

	/* 11: shown at 0, hidden at 1 */
	lf_test_mw_nif_block(nif, "NiVisData");
	lf_tw_u32(b, 2);
	lf_tw_f32(b, 0.0f);
	lf_tw_u8(b, 1);
	lf_tw_f32(b, 1.0f);
	lf_tw_u8(b, 0);

	/* 12: the emitter, 5 up */
	node(nif, "NiNode", "Emitter", 0, up5, NULL, 0, NULL, 0, NULL);

	/* 13: the particle system controller (clamped 0 .. 10), emitting 0 .. 5 */
	lf_test_mw_nif_block(nif, "NiParticleSystemController");
	lf_test_mw_nif_time_controller(b, -1, 0x8 | (2 << 1), 0.0f, 10.0f, 7);
	lf_tw_f32(b, 10.0f);               /* speed */
	lf_tw_f32(b, 0.0f);
	lf_tw_f32(b, 0.0f);                /* declination: straight up */
	lf_tw_f32(b, 0.0f);
	lf_tw_f32(b, 0.0f);                /* planar angle */
	lf_tw_f32(b, 0.0f);
	lf_tw_f32(b, 0.0f);                /* initial normal */
	lf_tw_f32(b, 0.0f);
	lf_tw_f32(b, 1.0f);
	for (i = 0; i < 4; i++)
		lf_tw_f32(b, 1.0f);            /* initial colour */
	lf_tw_f32(b, 2.0f);                /* initial size */
	lf_tw_f32(b, 0.0f);                /* emit start */
	lf_tw_f32(b, 5.0f);                /* emit stop */
	lf_tw_u8(b, 0);
	lf_tw_f32(b, 8.0f);                /* birth rate */
	lf_tw_f32(b, 1.0f);                /* lifetime */
	lf_tw_f32(b, 0.0f);
	lf_tw_u8(b, 1);                    /* use the birth rate */
	lf_tw_u8(b, 0);
	for (i = 0; i < 3; i++)
		lf_tw_f32(b, 0.0f);            /* a point emitter */
	lf_tw_i32(b, 12);
	lf_tw_zeros(b, 2 + 4 + 2 + 4 + 4);
	lf_tw_u16(b, 4);                   /* particle records */
	lf_tw_u16(b, 0);
	lf_tw_zeros(b, 4 * 40);
	lf_tw_i32(b, -1);
	lf_tw_i32(b, 16);                  /* the first modifier */
	lf_tw_i32(b, -1);
	lf_tw_u8(b, 0);

	/* 14: the particles' data (4 records at the origin) */
	lf_test_mw_nif_block(nif, "NiAutoNormalParticlesData");
	lf_test_mw_nif_geometry_data(b, 4, NULL, NULL, NULL, NULL);
	lf_tw_u16(b, 4);
	lf_tw_f32(b, 1.0f);
	lf_tw_u16(b, 0);
	lf_tw_u32(b, 0);

	/* 15: two targets: the base, then every vertex z + 1 */
	lf_test_mw_nif_block(nif, "NiMorphData");
	lf_tw_u32(b, 2);
	lf_tw_u32(b, 4);
	lf_tw_u8(b, 1);
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 1);
	for (i = 0; i < 12; i++)
		lf_tw_f32(b, vertices[i]);
	lf_tw_u32(b, 2);
	lf_tw_u32(b, 1);
	lf_tw_f32(b, 0.0f);
	lf_tw_f32(b, 0.0f);
	lf_tw_f32(b, 1.0f);
	lf_tw_f32(b, 1.0f);
	for (i = 0; i < 4; i++) {
		lf_tw_f32(b, 0.0f);
		lf_tw_f32(b, 0.0f);
		lf_tw_f32(b, 1.0f);
	}

	/* 16: planar gravity, force 2 along -Z; next 17 */
	lf_test_mw_nif_block(nif, "NiGravity");
	lf_tw_i32(b, 17);
	lf_tw_i32(b, 13);
	lf_tw_f32(b, 0.0f);
	lf_tw_f32(b, 2.0f);
	lf_tw_u32(b, 1);
	for (i = 0; i < 3; i++)
		lf_tw_f32(b, 0.0f);
	lf_tw_f32(b, 0.0f);
	lf_tw_f32(b, 0.0f);
	lf_tw_f32(b, -1.0f);

	/* 17: grow and fade, half a second each; next 18 */
	lf_test_mw_nif_block(nif, "NiParticleGrowFade");
	lf_tw_i32(b, 18);
	lf_tw_i32(b, 13);
	lf_tw_f32(b, 0.5f);
	lf_tw_f32(b, 0.5f);

	/* 18: the colour modifier, data 19 */
	lf_test_mw_nif_block(nif, "NiParticleColorModifier");
	lf_tw_i32(b, -1);
	lf_tw_i32(b, 13);
	lf_tw_i32(b, 19);

	/* 19: opaque red -> clear blue over the particle's life */
	lf_test_mw_nif_block(nif, "NiColorData");
	lf_tw_u32(b, 2);
	lf_tw_u32(b, 1);
	lf_tw_f32(b, 0.0f);
	lf_tw_f32(b, 1.0f);
	lf_tw_f32(b, 0.0f);
	lf_tw_f32(b, 0.0f);
	lf_tw_f32(b, 1.0f);
	lf_tw_f32(b, 1.0f);
	lf_tw_f32(b, 0.0f);
	lf_tw_f32(b, 0.0f);
	lf_tw_f32(b, 1.0f);
	lf_tw_f32(b, 0.0f);

	return lf_test_mw_nif_finish(nif, 1, roots);
}

GBytes *
lf_test_mw_kf(void)
{
	static const gint32 roots[1] = { 0 };
	LfTestMwNif *nif;
	GByteArray *b;
	gfloat s45;

	nif = lf_test_mw_nif_new();
	b = nif->b;
	s45 = (gfloat)sin(G_PI / 4.0);

	/* 0 */
	lf_test_mw_nif_block(nif, "NiSequenceStreamHelper");
	object_net(b, "test anim", 1, 4);

	/* 1 */
	lf_test_mw_nif_block(nif, "NiTextKeyExtraData");
	lf_tw_i32(b, 2);
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 3);
	lf_tw_f32(b, 0.0f);
	lf_test_mw_nif_string(b, "Idle: Start");
	lf_tw_f32(b, 2.0f);
	lf_test_mw_nif_string(b, "Idle: Stop\r\nWalk: Start");
	lf_tw_f32(b, 4.0f);
	lf_test_mw_nif_string(b, "Walk: Stop");

	/* 2, 3 */
	lf_test_mw_nif_block(nif, "NiStringExtraData");
	lf_tw_i32(b, 3);
	lf_tw_u32(b, 10);
	lf_test_mw_nif_string(b, "Bone A");
	lf_test_mw_nif_block(nif, "NiStringExtraData");
	lf_tw_i32(b, -1);
	lf_tw_u32(b, 10);
	lf_test_mw_nif_string(b, "Bone B");

	/* 4, 5 */
	lf_test_mw_nif_block(nif, "NiKeyframeController");
	lf_test_mw_nif_time_controller(b, 5, 0x8, 0.0f, 4.0f, -1);
	lf_tw_i32(b, 6);
	lf_test_mw_nif_block(nif, "NiKeyframeController");
	lf_test_mw_nif_time_controller(b, -1, 0x8, 0.0f, 4.0f, -1);
	lf_tw_i32(b, 7);

	/* 6: Bone A, linear everything */
	lf_test_mw_nif_block(nif, "NiKeyframeData");
	lf_tw_u32(b, 2);
	lf_tw_u32(b, 1);
	lf_tw_f32(b, 0.0f);
	lf_tw_f32(b, 1.0f);
	lf_tw_zeros(b, 12);
	lf_tw_f32(b, 2.0f);
	lf_tw_f32(b, s45);
	lf_tw_f32(b, 0.0f);
	lf_tw_f32(b, 0.0f);
	lf_tw_f32(b, s45);
	key_group_header(b, 2, 1);
	lf_tw_f32(b, 0.0f);
	lf_tw_zeros(b, 12);
	lf_tw_f32(b, 2.0f);
	lf_tw_f32(b, 10.0f);
	lf_tw_f32(b, 0.0f);
	lf_tw_f32(b, 0.0f);
	key_group_header(b, 2, 1);
	lf_tw_f32(b, 0.0f);
	lf_tw_f32(b, 1.0f);
	lf_tw_f32(b, 2.0f);
	lf_tw_f32(b, 2.0f);

	/* 7: Bone B, no rotation, quadratic translation with flat
	 * tangents, constant scale */
	lf_test_mw_nif_block(nif, "NiKeyframeData");
	lf_tw_u32(b, 0);
	key_group_header(b, 2, 2);
	lf_tw_f32(b, 0.0f);
	lf_tw_zeros(b, 12 * 3);
	lf_tw_f32(b, 4.0f);
	lf_tw_f32(b, 0.0f);
	lf_tw_f32(b, 0.0f);
	lf_tw_f32(b, 8.0f);
	lf_tw_zeros(b, 12 * 2);
	key_group_header(b, 2, 5);
	lf_tw_f32(b, 0.0f);
	lf_tw_f32(b, 1.0f);
	lf_tw_f32(b, 3.0f);
	lf_tw_f32(b, 3.0f);

	return lf_test_mw_nif_finish(nif, 1, roots);
}

/* --- DDS --- */

GBytes *
lf_test_mw_dds_dxt1(
	guint   width,
	guint   height,
	guint   mips,
	guint16 rgb565
){
	GByteArray *b;
	guint level;
	guint w;
	guint h;

	b = g_byte_array_new();
	lf_tw_bytes(b, "DDS ", 4);
	lf_tw_u32(b, 124);
	lf_tw_u32(b, 0x1007u | (mips > 1 ? 0x20000u : 0));
	lf_tw_u32(b, height);
	lf_tw_u32(b, width);
	lf_tw_u32(b, 0);
	lf_tw_u32(b, 0);
	lf_tw_u32(b, mips);
	lf_tw_zeros(b, 44);
	lf_tw_u32(b, 32);
	lf_tw_u32(b, 0x4);
	lf_tw_bytes(b, "DXT1", 4);
	lf_tw_zeros(b, 20);
	lf_tw_u32(b, 0x1000);
	lf_tw_zeros(b, 16);

	w = width;
	h = height;
	for (level = 0; level < MAX(mips, 1u); level++) {
		guint blocks = ((w + 3) / 4) * ((h + 3) / 4);
		guint k;

		for (k = 0; k < blocks; k++) {
			lf_tw_u16(b, rgb565);
			lf_tw_u16(b, 0);
			lf_tw_u32(b, 0);
		}
		w = MAX(w / 2, 1u);
		h = MAX(h / 2, 1u);
	}
	return g_byte_array_free_to_bytes(b);
}

/* --- install trees --- */

static void
write_bytes(
	const gchar *path,
	GBytes      *bytes
){
	g_assert_true(g_file_set_contents(path, g_bytes_get_data(bytes, NULL),
	                                  (gssize)g_bytes_get_size(bytes), NULL));
}

void
lf_test_mw_write_install(
	const gchar *root,
	gboolean     with_tribunal
){
	g_autofree gchar *data = g_build_filename(root, "Data Files", NULL);
	g_autofree gchar *path = NULL;
	g_autoptr(GBytes) esm = NULL;
	g_autoptr(GBytes) bsa = NULL;
	GString *ini;

	g_assert_cmpint(g_mkdir_with_parents(data, 0700), ==, 0);

	esm = lf_test_mw_esm_sample();
	path = g_build_filename(data, "Morrowind.esm", NULL);
	write_bytes(path, esm);
	g_clear_pointer(&path, g_free);

	{
		static const gchar * const names[2] = { "meshes/test/quad.nif", "textures/tx_test.dds" };
		GBytes *files[2];

		files[0] = lf_test_mw_nif_quad();
		files[1] = lf_test_mw_dds_dxt1(4, 4, 1, 0xf800);  /* red */
		bsa = lf_test_mw_bsa(2, names, files);
		g_bytes_unref(files[0]);
		g_bytes_unref(files[1]);
	}
	path = g_build_filename(data, "Morrowind.bsa", NULL);
	write_bytes(path, bsa);
	g_clear_pointer(&path, g_free);

	/* like the shipped launcher, the add-on may be listed first */
	ini = g_string_new("[General]\r\nAnything=1\r\n[Game Files]\r\n");
	g_string_append(ini, with_tribunal ? "GameFile0=Tribunal.esm\r\nGameFile1=Morrowind.esm\r\n"
	                                   : "GameFile0=Morrowind.esm\r\n");
	if (with_tribunal) {
		static const gchar * const masters[2] = { "Morrowind.esm", NULL };
		static const gchar * const names[1] = { "textures/tx_test.dds" };
		LfTestMwEsm *trib;
		g_autoptr(GBytes) trib_esm = NULL;
		g_autoptr(GBytes) trib_bsa = NULL;
		GBytes *files[1];

		trib = lf_test_mw_esm_new(1, "librefall tests", "synthetic add-on", masters);
		lf_test_mw_esm_record(trib, "STAT", 0);
		lf_test_mw_esm_sub_string(trib, "NAME", "test_static");
		lf_test_mw_esm_sub_string(trib, "MODL", "s\\test_tribunal.nif");
		trib_esm = lf_test_mw_esm_finish(trib);
		path = g_build_filename(data, "Tribunal.esm", NULL);
		write_bytes(path, trib_esm);
		g_clear_pointer(&path, g_free);

		files[0] = lf_test_mw_dds_dxt1(4, 4, 1, 0x001f);  /* blue */
		trib_bsa = lf_test_mw_bsa(1, names, files);
		g_bytes_unref(files[0]);
		path = g_build_filename(data, "Tribunal.bsa", NULL);
		write_bytes(path, trib_bsa);
		g_clear_pointer(&path, g_free);

		g_string_append(ini, "[Archives]\r\nArchive 0=Tribunal.bsa\r\n");
	}
	path = g_build_filename(root, "Morrowind.ini", NULL);
	g_assert_true(g_file_set_contents(path, ini->str, (gssize)ini->len, NULL));
	g_string_free(ini, TRUE);
}

/* --- M14 bodies --- */

GBytes *
lf_test_mw_nif_biped(void)
{
	static const gfloat at_pelvis[3] = { 0, 0, 80 };
	static const gfloat at_spine[3] = { 0, 0, 20 };
	static const gfloat at_r_upper[3] = { 10, 0, 0 };
	static const gfloat at_l_upper[3] = { -10, 0, 0 };
	static const gfloat down20[3] = { 0, 0, -20 };
	static const gfloat at_weapon[3] = { 0, 1, -2 };
	static const gint32 root_children[1] = { 1 };
	static const gint32 pelvis_children[1] = { 2 };
	static const gint32 spine_children[3] = { 3, 4, 10 };
	static const gint32 r_upper_children[1] = { 5 };
	static const gint32 r_fore_children[2] = { 6, 7 };
	static const gint32 r_hand_children[2] = { 8, 9 };
	static const gint32 l_upper_children[1] = { 11 };
	static const gint32 l_fore_children[2] = { 12, 13 };
	static const gint32 l_hand_children[1] = { 14 };
	static const gint32 roots[1] = { 0 };
	LfTestMwNif *nif;

	nif = lf_test_mw_nif_new();
	node(nif, "NiNode", "Bip01", 0, NULL, NULL, 0, NULL, 1, root_children);                    /* 0 */
	node(nif, "NiNode", "Bip01 Pelvis", 0, at_pelvis, NULL, 0, NULL, 1, pelvis_children);      /* 1 */
	node(nif, "NiNode", "Bip01 Spine2", 0, at_spine, NULL, 0, NULL, 3, spine_children);        /* 2 */
	node(nif, "NiNode", "Chest", 0, NULL, NULL, 0, NULL, 0, NULL);                             /* 3 */
	node(nif, "NiNode", "Bip01 R UpperArm", 0, at_r_upper, NULL, 0, NULL, 1, r_upper_children); /* 4 */
	node(nif, "NiNode", "Bip01 R Forearm", 0, down20, NULL, 0, NULL, 2, r_fore_children);      /* 5 */
	node(nif, "NiNode", "Right Forearm", 0, NULL, NULL, 0, NULL, 0, NULL);                     /* 6 */
	node(nif, "NiNode", "Bip01 R Hand", 0, down20, NULL, 0, NULL, 2, r_hand_children);         /* 7 */
	node(nif, "NiNode", "Right Hand", 0, NULL, NULL, 0, NULL, 0, NULL);                        /* 8 */
	node(nif, "NiNode", "Weapon Bone", 0, at_weapon, NULL, 0, NULL, 0, NULL);                  /* 9 */
	node(nif, "NiNode", "Bip01 L UpperArm", 0, at_l_upper, NULL, 0, NULL, 1, l_upper_children); /* 10 */
	node(nif, "NiNode", "Bip01 L Forearm", 0, down20, NULL, 0, NULL, 2, l_fore_children);      /* 11 */
	node(nif, "NiNode", "Left Forearm", 0, NULL, NULL, 0, NULL, 0, NULL);                      /* 12 */
	node(nif, "NiNode", "Bip01 L Hand", 0, down20, NULL, 0, NULL, 1, l_hand_children);         /* 13 */
	node(nif, "NiNode", "Left Hand", 0, NULL, NULL, 0, NULL, 0, NULL);                         /* 14 */
	return lf_test_mw_nif_finish(nif, 1, roots);
}

/* a NiSourceTexture naming an external file */
static void
source_texture(
	LfTestMwNif *nif,
	const gchar *file
){
	GByteArray *b = nif->b;

	lf_test_mw_nif_block(nif, "NiSourceTexture");
	object_net(b, "", -1, -1);
	lf_tw_u8(b, 1);
	lf_test_mw_nif_string(b, file);
	lf_tw_u32(b, 5);
	lf_tw_u32(b, 2);
	lf_tw_u32(b, 3);
	lf_tw_u8(b, 1);
}

/* a texturing property whose base slot is @source */
static void
texturing(
	LfTestMwNif *nif,
	gint32       source
){
	GByteArray *b = nif->b;
	guint i;

	lf_test_mw_nif_block(nif, "NiTexturingProperty");
	object_net(b, "", -1, -1);
	lf_tw_u16(b, 0);
	lf_tw_u32(b, 2);
	lf_tw_u32(b, 7);
	lf_tw_u32(b, 1);
	tex_desc(b, source);
	for (i = 0; i < 5; i++)
		lf_tw_u32(b, 0);
	lf_tw_u32(b, 0);
}

/* NiTriShapeData of one triangle */
static void
triangle_data(
	LfTestMwNif  *nif,
	const gfloat *vertices
){
	static const gfloat normals[9] = { 0, -1, 0,  0, -1, 0,  0, -1, 0 };
	static const gfloat uvs[6] = { 0, 0,  1, 0,  0, 1 };
	GByteArray *b = nif->b;

	lf_test_mw_nif_block(nif, "NiTriShapeData");
	lf_test_mw_nif_geometry_data(b, 3, vertices, normals, NULL, uvs);
	lf_tw_u16(b, 1);
	lf_tw_u32(b, 3);
	lf_tw_u16(b, 0);
	lf_tw_u16(b, 1);
	lf_tw_u16(b, 2);
	lf_tw_u16(b, 0);
}

/* NiSkinData: identity overall transform, one bone whose offset is the
 * inverse of a bind at @bind (a translation), every vertex weight 1 */
static void
one_bone_skin_data(
	LfTestMwNif  *nif,
	const gfloat *bind
){
	GByteArray *b = nif->b;
	guint i;

	lf_test_mw_nif_block(nif, "NiSkinData");
	for (i = 0; i < 9; i++)
		lf_tw_f32(b, identity_rotation[i]);
	for (i = 0; i < 3; i++)
		lf_tw_f32(b, 0.0f);
	lf_tw_f32(b, 1.0f);
	lf_tw_u32(b, 1);
	lf_tw_i32(b, -1);
	for (i = 0; i < 9; i++)
		lf_tw_f32(b, identity_rotation[i]);
	lf_tw_f32(b, -bind[0]);
	lf_tw_f32(b, -bind[1]);
	lf_tw_f32(b, -bind[2]);
	lf_tw_f32(b, 1.0f);
	lf_tw_zeros(b, 16);
	lf_tw_u16(b, 3);
	for (i = 0; i < 3; i++) {
		lf_tw_u16(b, (guint16)i);
		lf_tw_f32(b, 1.0f);
	}
}

GBytes *
lf_test_mw_nif_skins(void)
{
	static const gfloat at_spine[3] = { 0, 0, 100 };
	static const gfloat hand_from_spine[3] = { 10, 0, -40 };
	static const gfloat hand_bind[3] = { 10, 0, 60 };
	static const gfloat chest[9] = { -2, 0, 98,  2, 0, 98,  0, 0, 102 };
	static const gfloat hand[9] = { 9, 0, 59,  11, 0, 59,  10, 0, 61 };
	static const gint32 root_children[3] = { 1, 3, 7 };
	static const gint32 spine_children[1] = { 2 };
	static const gint32 props[1] = { 11 };
	static const gint32 chest_bones[1] = { 1 };
	static const gint32 hand_bones[1] = { 2 };
	static const gint32 roots[1] = { 0 };
	LfTestMwNif *nif;
	GByteArray *b;

	nif = lf_test_mw_nif_new();
	b = nif->b;
	node(nif, "NiNode", "Bip01", 0, NULL, NULL, 0, NULL, 3, root_children);            /* 0 */
	node(nif, "NiNode", "Bip01 Spine2", 0, at_spine, NULL, 0, NULL, 1, spine_children); /* 1 */
	node(nif, "NiNode", "Bip01 R Hand", 0, hand_from_spine, NULL, 0, NULL, 0, NULL);    /* 2 */

	shape(nif, "NiTriShape", "Tri Chest", 0, 1, props, 4, 5);                          /* 3 */
	triangle_data(nif, chest);                                                          /* 4 */
	lf_test_mw_nif_block(nif, "NiSkinInstance");                                        /* 5 */
	lf_tw_i32(b, 6);
	lf_tw_i32(b, 0);
	lf_test_mw_nif_refs(b, 1, chest_bones);
	one_bone_skin_data(nif, at_spine);                                                  /* 6 */

	shape(nif, "NiTriShape", "Tri Right Hand 0", 0, 1, props, 8, 9);                   /* 7 */
	triangle_data(nif, hand);                                                           /* 8 */
	lf_test_mw_nif_block(nif, "NiSkinInstance");                                        /* 9 */
	lf_tw_i32(b, 10);
	lf_tw_i32(b, 0);
	lf_test_mw_nif_refs(b, 1, hand_bones);
	one_bone_skin_data(nif, hand_bind);                                                 /* 10 */

	texturing(nif, 12);                                                                 /* 11 */
	source_texture(nif, "tx_test_skin.tga");                                            /* 12 */
	return lf_test_mw_nif_finish(nif, 1, roots);
}

GBytes *
lf_test_mw_nif_rigid(const gchar *name)
{
	static const gfloat vertices[9] = { 1, 0, 0,  2, 0, 0,  1, 0, 1 };
	static const gint32 root_children[1] = { 1 };
	static const gint32 props[1] = { 3 };
	static const gint32 roots[1] = { 0 };
	LfTestMwNif *nif;

	nif = lf_test_mw_nif_new();
	node(nif, "NiNode", "Root", 0, NULL, NULL, 0, NULL, 1, root_children);  /* 0 */
	shape(nif, "NiTriShape", name, 0, 1, props, 2, -1);                     /* 1 */
	triangle_data(nif, vertices);                                           /* 2 */
	texturing(nif, 4);                                                      /* 3 */
	source_texture(nif, "tx_test_part.tga");                                /* 4 */
	return lf_test_mw_nif_finish(nif, 1, roots);
}

GBytes *
lf_test_mw_nif_bow(void)
{
	static const gfloat vertices[9] = { 0, -10, 0,  0, 10, 0,  -1, 0, 0 };
	static const gfloat arrow_at[3] = { 0, 5, 0 };
	static const gint32 root_children[2] = { 1, 2 };
	static const gint32 props[1] = { 4 };
	static const gint32 roots[1] = { 0 };
	LfTestMwNif *nif;

	nif = lf_test_mw_nif_new();
	node(nif, "NiNode", "Bone01", 0, NULL, NULL, 0, NULL, 2, root_children);   /* 0 */
	node(nif, "NiNode", "ArrowBone", 0, arrow_at, NULL, 0, NULL, 0, NULL);     /* 1 */
	shape(nif, "NiTriShape", "W_Test_Bow", 0, 1, props, 3, -1);                /* 2 */
	triangle_data(nif, vertices);                                              /* 3 */
	texturing(nif, 5);                                                         /* 4 */
	source_texture(nif, "tx_test_part.tga");                                   /* 5 */
	return lf_test_mw_nif_finish(nif, 1, roots);
}

GBytes *
lf_test_mw_nif_effect(void)
{
	static const gint32 props[1] = { 1 };
	static const gint32 roots[1] = { 0 };
	LfTestMwNif *nif;

	nif = lf_test_mw_nif_new();
	node(nif, "NiNode", "Root", 0, NULL, NULL, 1, props, 0, NULL);  /* 0 */
	texturing(nif, 2);                                              /* 1 */
	source_texture(nif, "tx_test_glow.tga");                        /* 2 */
	return lf_test_mw_nif_finish(nif, 1, roots);
}

GBytes *
lf_test_mw_kf_biped(void)
{
	static const struct {
		gfloat       time;
		const gchar *text;
	} keys[] = {
		{ 0.0f, "Idle: Start" },
		{ 1.0f, "Idle: Stop\r\nWalkForward: Start" },
		{ 2.0f, "WalkForward: Stop\r\nWalkForward1h: Start" },
		{ 3.0f, "WalkForward1h: Stop\r\nIdle1h: Start" },
		{ 4.0f, "Idle1h: Stop\r\nWeaponOneHand: Chop Start" },
		{ 4.5f, "WeaponOneHand: Chop Hit" },
		{ 5.0f, "WeaponOneHand: Chop Small Follow Stop\r\nSlash Start" },
		{ 5.5f, "WeaponOneHand: Slash Hit" },
		{ 6.0f, "WeaponOneHand: Slash Small Follow Stop" },
		{ 7.0f, "SpellCast: Target Start" },
		{ 7.5f, "SpellCast: Target Release" },
		{ 8.0f, "SpellCast: Target Stop\r\nJump: Start" },
		{ 9.0f, "Jump: Stop" },
		/* gaps G8: the held weapon, a bow's shot, the shield's block */
		{ 10.0f, "WeaponOneHand: Equip Start" },
		{ 10.5f, "WeaponOneHand: Equip Stop" },
		{ 11.0f, "BowAndArrow: Shoot Start" },
		{ 11.25f, "BowAndArrow: Shoot Attach" },
		{ 11.75f, "BowAndArrow: Shoot Release" },
		{ 12.0f, "BowAndArrow: Shoot Follow Stop" },
		{ 13.0f, "Shield: Block Start" },
		{ 14.0f, "Shield: Block Stop" }
	};
	static const gint32 roots[1] = { 0 };
	LfTestMwNif *nif;
	GByteArray *b;
	gfloat s45;
	guint i;

	nif = lf_test_mw_nif_new();
	b = nif->b;
	s45 = (gfloat)sin(G_PI / 4.0);

	/* 0 */
	lf_test_mw_nif_block(nif, "NiSequenceStreamHelper");
	object_net(b, "biped anim", 1, 4);

	/* 1 */
	lf_test_mw_nif_block(nif, "NiTextKeyExtraData");
	lf_tw_i32(b, 2);
	lf_tw_u32(b, 0);
	lf_tw_u32(b, G_N_ELEMENTS(keys));
	for (i = 0; i < G_N_ELEMENTS(keys); i++) {
		lf_tw_f32(b, keys[i].time);
		lf_test_mw_nif_string(b, keys[i].text);
	}

	/* 2, 3 */
	lf_test_mw_nif_block(nif, "NiStringExtraData");
	lf_tw_i32(b, 3);
	lf_tw_u32(b, 10);
	lf_test_mw_nif_string(b, "Bip01");
	lf_test_mw_nif_block(nif, "NiStringExtraData");
	lf_tw_i32(b, -1);
	lf_tw_u32(b, 10);
	lf_test_mw_nif_string(b, "Bip01 R UpperArm");

	/* 4, 5 */
	lf_test_mw_nif_block(nif, "NiKeyframeController");
	lf_test_mw_nif_time_controller(b, 5, 0x8, 0.0f, 9.0f, -1);
	lf_tw_i32(b, 6);
	lf_test_mw_nif_block(nif, "NiKeyframeController");
	lf_test_mw_nif_time_controller(b, -1, 0x8, 0.0f, 9.0f, -1);
	lf_tw_i32(b, 7);

	/* 6: Bip01, a constant translation off to the side (root motion) */
	lf_test_mw_nif_block(nif, "NiKeyframeData");
	lf_tw_u32(b, 0);
	key_group_header(b, 1, 1);
	lf_tw_f32(b, 0.0f);
	lf_tw_f32(b, 5.0f);
	lf_tw_f32(b, 0.0f);
	lf_tw_f32(b, 0.0f);
	key_group_header(b, 0, 0);

	/* 7: the right upper arm: 0 -> 90 degrees about X -> 0 */
	lf_test_mw_nif_block(nif, "NiKeyframeData");
	lf_tw_u32(b, 3);
	lf_tw_u32(b, 1);
	lf_tw_f32(b, 0.0f);
	lf_tw_f32(b, 1.0f);
	lf_tw_zeros(b, 12);
	lf_tw_f32(b, 4.5f);
	lf_tw_f32(b, s45);
	lf_tw_f32(b, s45);
	lf_tw_f32(b, 0.0f);
	lf_tw_f32(b, 0.0f);
	lf_tw_f32(b, 9.0f);
	lf_tw_f32(b, 1.0f);
	lf_tw_zeros(b, 12);
	key_group_header(b, 0, 0);
	key_group_header(b, 0, 0);

	return lf_test_mw_nif_finish(nif, 1, roots);
}

/* a RACE with RADT flags @flags */
static void
esm_race(
	LfTestMwEsm *esm,
	const gchar *id,
	guint32      flags
){
	GByteArray *d;
	guint i;

	lf_test_mw_esm_record(esm, "RACE", 0);
	lf_test_mw_esm_sub_string(esm, "NAME", id);
	lf_test_mw_esm_sub_string(esm, "FNAM", id);
	d = g_byte_array_new();
	for (i = 0; i < 7; i++) {
		lf_tw_i32(d, -1);
		lf_tw_i32(d, 0);
	}
	for (i = 0; i < 16; i++)
		lf_tw_i32(d, 40);
	lf_tw_f32(d, 1.0f);
	lf_tw_f32(d, 1.0f);
	lf_tw_f32(d, 1.0f);
	lf_tw_f32(d, 1.0f);
	lf_tw_u32(d, flags);
	lf_test_mw_esm_sub(esm, "RADT", d->data, d->len);
	g_byte_array_unref(d);
}

/* a BODY: part index, vampire, flags, kind */
static void
esm_body(
	LfTestMwEsm *esm,
	const gchar *id,
	const gchar *model,
	const gchar *race,
	guint8       part,
	guint8       vampire,
	guint8       flags,
	guint8       kind
){
	guint8 bydt[4];

	bydt[0] = part;
	bydt[1] = vampire;
	bydt[2] = flags;
	bydt[3] = kind;
	lf_test_mw_esm_record(esm, "BODY", 0);
	lf_test_mw_esm_sub_string(esm, "NAME", id);
	lf_test_mw_esm_sub_string(esm, "MODL", model);
	lf_test_mw_esm_sub_string(esm, "FNAM", race);
	lf_test_mw_esm_sub(esm, "BYDT", bydt, sizeof bydt);
}

/* an ARMO of AODT @type putting @body on @n_slots slots */
static void
esm_armor(
	LfTestMwEsm  *esm,
	const gchar  *id,
	gint          type,
	guint         n_slots,
	const guint8 *slots,
	const gchar  *body
){
	GByteArray *d;
	guint i;

	lf_test_mw_esm_record(esm, "ARMO", 0);
	lf_test_mw_esm_sub_string(esm, "NAME", id);
	lf_test_mw_esm_sub_string(esm, "MODL", "a\\test_gnd.nif");
	d = g_byte_array_new();
	lf_tw_i32(d, type);
	lf_tw_f32(d, 10.0f);
	lf_tw_i32(d, 10);
	lf_tw_i32(d, 100);
	lf_tw_i32(d, 0);
	lf_tw_i32(d, 5);
	lf_test_mw_esm_sub(esm, "AODT", d->data, d->len);
	g_byte_array_unref(d);
	for (i = 0; i < n_slots; i++) {
		lf_test_mw_esm_sub(esm, "INDX", &slots[i], 1);
		lf_test_mw_esm_sub_string(esm, "BNAM", body);
	}
}

GBytes *
lf_test_mw_esm_bodies(void)
{
	static const guint8 chest_slot[1] = { 3 };
	static const guint8 head_slot[1] = { 0 };
	static const guint8 feet_slots[2] = { 15, 16 };
	LfTestMwEsm *esm;
	GByteArray *d;

	esm = lf_test_mw_esm_new(1, "librefall tests", "synthetic bodies", NULL);
	esm_race(esm, "Breton", 1);
	esm_race(esm, "Khajiit", 3);

	/* skin: part 3 chest, 5 hand, 7 forearm, 0 head, 1 hair, 9 foot */
	esm_body(esm, "b_n_breton_m_chest", "b\\test_skins.nif", "Breton", 3, 0, 0, 0);
	esm_body(esm, "b_n_breton_m_hand", "b\\test_skins.nif", "Breton", 5, 0, 0, 0);
	esm_body(esm, "b_n_breton_m_hand.1st", "b\\test_hand.1st.nif", "Breton", 5, 0, 0, 0);
	esm_body(esm, "b_n_breton_m_forearm", "b\\test_forearm.nif", "Breton", 7, 0, 0, 0);
	esm_body(esm, "b_n_breton_m_head_01", "b\\test_head_01.nif", "Breton", 0, 0, 0, 0);
	esm_body(esm, "b_n_breton_m_head_02", "b\\test_head_02.nif", "Breton", 0, 0, 0, 0);
	esm_body(esm, "b_v_breton_m_head_01", "b\\test_vampire.nif", "Breton", 0, 1, 0, 0);
	esm_body(esm, "b_n_breton_m_hair_01", "b\\test_hair.nif", "Breton", 1, 0, 0, 0);
	esm_body(esm, "b_n_breton_f_chest", "b\\test_female_skins.nif", "Breton", 3, 0, 1, 0);
	esm_body(esm, "b_n_khajiit_m_foot", "b\\test_forearm.nif", "Khajiit", 9, 0, 0, 0);
	esm_body(esm, "b_n_khajiit_m_chest", "b\\test_skins.nif", "Khajiit", 3, 0, 0, 0);

	/* worn parts: kind 2 armour, 1 clothing */
	esm_body(esm, "a_test_cuirass", "a\\test_cuirass.nif", "", 3, 0, 0, 2);
	esm_body(esm, "a_test_helm", "a\\test_helm.nif", "", 0, 0, 0, 2);
	esm_body(esm, "a_test_boot", "a\\test_boot.nif", "", 9, 0, 0, 2);
	esm_body(esm, "c_test_shirt", "c\\test_shirt.nif", "", 3, 0, 0, 1);

	esm_armor(esm, "test_cuirass", 1, 1, chest_slot, "a_test_cuirass");
	esm_armor(esm, "test_helm", 0, 1, head_slot, "a_test_helm");
	esm_armor(esm, "test_boots", 5, 2, feet_slots, "a_test_boot");

	lf_test_mw_esm_record(esm, "CLOT", 0);
	lf_test_mw_esm_sub_string(esm, "NAME", "test_shirt");
	d = g_byte_array_new();
	lf_tw_i32(d, 2);
	lf_tw_f32(d, 1.0f);
	lf_tw_u16(d, 5);
	lf_tw_u16(d, 20);
	lf_test_mw_esm_sub(esm, "CTDT", d->data, d->len);
	g_byte_array_unref(d);
	lf_test_mw_esm_sub(esm, "INDX", &chest_slot[0], 1);
	lf_test_mw_esm_sub_string(esm, "BNAM", "c_test_shirt");

	lf_test_mw_esm_record(esm, "WEAP", 0);
	lf_test_mw_esm_sub_string(esm, "NAME", "iron longsword");
	lf_test_mw_esm_sub_string(esm, "MODL", "w\\test_sword.nif");
	d = g_byte_array_new();
	lf_tw_f32(d, 20.0f);
	lf_tw_i32(d, 50);
	lf_tw_u16(d, 1);
	lf_tw_u16(d, 800);
	lf_tw_f32(d, 1.0f);
	lf_tw_f32(d, 1.0f);
	lf_tw_u16(d, 50);
	lf_tw_u8(d, 1);
	lf_tw_u8(d, 10);
	lf_tw_u8(d, 1);
	lf_tw_u8(d, 12);
	lf_tw_u8(d, 1);
	lf_tw_u8(d, 9);
	lf_tw_u32(d, 0);
	lf_test_mw_esm_sub(esm, "WPDT", d->data, d->len);
	g_byte_array_unref(d);

	return lf_test_mw_esm_finish(esm);
}
