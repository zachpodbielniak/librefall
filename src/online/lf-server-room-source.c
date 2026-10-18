/*
 * lf-server-room-source.c - the room source interface and the plan
 * source
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M17 unit U17.1.
 */

#include "librefall.h"

G_DEFINE_INTERFACE(LfServerRoomSource, lf_server_room_source, G_TYPE_OBJECT)

static void
lf_server_room_source_default_init(LfServerRoomSourceInterface *iface)
{
	(void)iface;
}

GVariant *
lf_server_room_source_build_plan(
	LfServerRoomSource  *self,
	const gchar         *key,
	GError             **error
){
	LfServerRoomSourceInterface *iface;

	g_return_val_if_fail(LF_IS_SERVER_ROOM_SOURCE(self), NULL);
	g_return_val_if_fail(key != NULL, NULL);

	iface = LF_SERVER_ROOM_SOURCE_GET_IFACE(self);
	if (iface->build_plan == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "the room source builds no plans");
		return NULL;
	}
	return iface->build_plan(self, key, error);
}

/* ------------------------------------------------------------------ */
/* LfServerPlanSource                                                 */

struct _LfServerPlanSource {
	GObject     parent_instance;
	GHashTable *plans;   /* room key -> GVariant a{sv} */
};

static void lf_server_plan_source_iface_init(LfServerRoomSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(LfServerPlanSource, lf_server_plan_source, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_SERVER_ROOM_SOURCE, lf_server_plan_source_iface_init))

/* a room nobody planned is empty: a plan without anything */
static GVariant *
plan_source_build_plan(
	LfServerRoomSource  *source,
	const gchar         *key,
	GError             **error
){
	LfServerPlanSource *self;
	GVariant *plan;

	(void)error;
	self = LF_SERVER_PLAN_SOURCE(source);
	plan = (GVariant *)g_hash_table_lookup(self->plans, key);
	if (plan != NULL)
		return g_variant_ref(plan);
	/* U19.1: an instance without a plan of its own is the room it copies */
	if (lf_online_room_key_get_instance(key) != NULL) {
		g_autofree gchar *base = lf_online_room_key_get_base(key);

		plan = base != NULL ? (GVariant *)g_hash_table_lookup(self->plans, base) : NULL;
		if (plan != NULL)
			return g_variant_ref(plan);
	}
	return g_variant_ref_sink(g_variant_new_array(G_VARIANT_TYPE("{sv}"), NULL, 0));
}

static void
lf_server_plan_source_iface_init(LfServerRoomSourceInterface *iface)
{
	iface->build_plan = plan_source_build_plan;
}

static void
lf_server_plan_source_finalize(GObject *object)
{
	LfServerPlanSource *self;

	self = LF_SERVER_PLAN_SOURCE(object);
	g_clear_pointer(&self->plans, g_hash_table_unref);
	G_OBJECT_CLASS(lf_server_plan_source_parent_class)->finalize(object);
}

static void
lf_server_plan_source_class_init(LfServerPlanSourceClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_server_plan_source_finalize;
}

static void
lf_server_plan_source_init(LfServerPlanSource *self)
{
	self->plans = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                    (GDestroyNotify)g_variant_unref);
}

LfServerPlanSource *
lf_server_plan_source_new(void)
{
	return (LfServerPlanSource *)g_object_new(LF_TYPE_SERVER_PLAN_SOURCE, NULL);
}

gboolean
lf_server_plan_source_set_plan(
	LfServerPlanSource  *self,
	const gchar         *key,
	GVariant            *plan,
	GError             **error
){
	g_autoptr(GVariant) owned = NULL;

	g_return_val_if_fail(LF_IS_SERVER_PLAN_SOURCE(self), FALSE);

	owned = plan != NULL ? g_variant_ref_sink(plan) : NULL;
	if (key == NULL || !lf_online_room_key_parse(key, NULL, NULL, NULL)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not a room key: %s",
		            key != NULL ? key : "(null)");
		return FALSE;
	}
	if (owned == NULL) {
		g_hash_table_remove(self->plans, key);
		return TRUE;
	}
	if (!g_variant_is_of_type(owned, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "a room plan is an a{sv}");
		return FALSE;
	}
	g_hash_table_replace(self->plans, g_strdup(key), g_variant_ref(owned));
	return TRUE;
}
