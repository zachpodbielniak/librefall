/*
 * lf-rumor-mill.c - the rumours townsfolk tell when asked for news
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0) skeleton: the object is real, the mill is a stub
 * ("M6 contract stub: U6.4 implements it").  U6.4 ports Daggerfall
 * Unity's TalkManager rumour mill here (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop).
 */

#include "librefall.h"

struct _LfRumorMill {
	GObject parent_instance;
};

G_DEFINE_FINAL_TYPE(LfRumorMill, lf_rumor_mill, G_TYPE_OBJECT)

static void
lf_rumor_mill_class_init(LfRumorMillClass *klass)
{
	(void)klass;
}

static void
lf_rumor_mill_init(LfRumorMill *self)
{
	(void)self;
}

LfRumorMill *
lf_rumor_mill_new(void)
{
	return (LfRumorMill *)g_object_new(LF_TYPE_RUMOR_MILL, NULL);
}

/* M6 contract stub: U6.4 implements it */
guint
lf_rumor_mill_add_records(
	LfRumorMill *self,
	LfRumorFile *rumors
){
	g_return_val_if_fail(LF_IS_RUMOR_MILL(self), 0);

	(void)rumors;
	return 0;
}

/* M6 contract stub: U6.4 implements it */
void
lf_rumor_mill_add_quest_rumor(
	LfRumorMill        *self,
	guint64             uid,
	const gchar *const *lines
){
	g_return_if_fail(LF_IS_RUMOR_MILL(self));

	(void)uid;
	(void)lines;
}

/* M6 contract stub: U6.4 implements it */
guint
lf_rumor_mill_remove_quest(
	LfRumorMill *self,
	guint64      uid
){
	g_return_val_if_fail(LF_IS_RUMOR_MILL(self), 0);

	(void)uid;
	return 0;
}

/* M6 contract stub: U6.4 implements it */
guint
lf_rumor_mill_get_count(LfRumorMill *self)
{
	g_return_val_if_fail(LF_IS_RUMOR_MILL(self), 0);

	return 0;
}

/* M6 contract stub: U6.4 implements it */
gchar *
lf_rumor_mill_pick(
	LfRumorMill *self,
	LfRandom    *random,
	gint         region,
	gint         quest_weight
){
	g_return_val_if_fail(LF_IS_RUMOR_MILL(self), NULL);

	(void)random;
	(void)region;
	(void)quest_weight;
	return NULL;
}

/* M6 contract stub: U6.4 implements it (an empty, valid state) */
GVariant *
lf_rumor_mill_save_state(LfRumorMill *self)
{
	GVariantBuilder builder;

	g_return_val_if_fail(LF_IS_RUMOR_MILL(self), NULL);

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version",
	                      g_variant_new_uint32(LF_RUMOR_MILL_STATE_VERSION));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* M6 contract stub: U6.4 implements it (accepts any vardict) */
gboolean
lf_rumor_mill_restore_state(
	LfRumorMill  *self,
	GVariant     *state,
	GError      **error
){
	g_return_val_if_fail(LF_IS_RUMOR_MILL(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf_rumor_mill_restore_state: state is not a{sv}");
		return FALSE;
	}
	return TRUE;
}
