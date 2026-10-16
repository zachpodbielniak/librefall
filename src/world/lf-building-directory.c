/*
 * lf-building-directory.c - every building of a town: names, types, owners, hours
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0) skeleton: the boxed record, the key packing, the
 * object, the location it follows, an empty save state and the
 * automap name provider's fallback (type names, as without a provider)
 * are real; collecting and naming buildings and the door rules are
 * stubs ("M6 contract stub: U6.2 implements it").  U6.2 ports Daggerfall
 * Unity's BuildingDirectory here (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop).
 */

#include "librefall.h"

struct _LfBuildingDirectory {
	GObject     parent_instance;

	LfLocation *location;   /* owned, nullable */
};

static void lf_building_directory_name_provider_init(LfAutomapNameProviderInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(LfBuildingDirectory, lf_building_directory, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_AUTOMAP_NAME_PROVIDER,
	                      lf_building_directory_name_provider_init))

G_DEFINE_BOXED_TYPE(LfBuildingInfo, lf_building_info, lf_building_info_copy,
                    lf_building_info_free)

LfBuildingInfo *
lf_building_info_copy(const LfBuildingInfo *info)
{
	LfBuildingInfo *copy;

	g_return_val_if_fail(info != NULL, NULL);

	copy = g_new(LfBuildingInfo, 1);
	*copy = *info;
	copy->name = g_strdup(info->name);
	return copy;
}

void
lf_building_info_free(LfBuildingInfo *info)
{
	if (info == NULL)
		return;
	g_free(info->name);
	g_free(info);
}

static void
lf_building_directory_dispose(GObject *object)
{
	LfBuildingDirectory *self;

	self = LF_BUILDING_DIRECTORY(object);
	g_clear_pointer(&self->location, lf_location_unref);
	G_OBJECT_CLASS(lf_building_directory_parent_class)->dispose(object);
}

static void
lf_building_directory_class_init(LfBuildingDirectoryClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_building_directory_dispose;
}

static void
lf_building_directory_init(LfBuildingDirectory *self)
{
	(void)self;
}

/*
 * get_building_name (LfAutomapNameProvider):
 * Until U6.2 names buildings, the type name of every building that is
 * not a residence: what the town map shows without a provider.
 */
static gchar *
get_building_name(
	LfAutomapNameProvider           *provider,
	LfExteriorAutomap               *automap,
	const LfExteriorAutomapBuilding *building
){
	(void)provider;
	(void)automap;
	if (building == NULL || lf_exterior_automap_is_residence(building->building_type))
		return NULL;
	return g_strdup(lf_exterior_automap_type_name(building->building_type));
}

static void
lf_building_directory_name_provider_init(LfAutomapNameProviderInterface *iface)
{
	iface->get_building_name = get_building_name;
}

gint
lf_building_directory_make_key(
	guint block_x,
	guint block_y,
	guint record
){
	return (gint)((block_x << 16) + (block_y << 8) + record);
}

void
lf_building_directory_split_key(
	gint   key,
	guint *block_x,
	guint *block_y,
	guint *record
){
	if (block_x != NULL)
		*block_x = ((guint)key >> 16) & 0xffu;
	if (block_y != NULL)
		*block_y = ((guint)key >> 8) & 0xffu;
	if (record != NULL)
		*record = (guint)key & 0xffu;
}

LfBuildingDirectory *
lf_building_directory_new(void)
{
	return (LfBuildingDirectory *)g_object_new(LF_TYPE_BUILDING_DIRECTORY, NULL);
}

/*
 * lf_building_directory_set_location:
 * M6 contract stub: U6.2 implements it.  Remembers the town and leaves
 * the directory empty, so callers work unchanged once U6.2 lands.
 */
gboolean
lf_building_directory_set_location(
	LfBuildingDirectory  *self,
	LfLocation           *location,
	LfBlocksFile         *blocks,
	LfFactionTable       *factions,
	GError              **error
){
	g_return_val_if_fail(LF_IS_BUILDING_DIRECTORY(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	(void)blocks;
	(void)factions;
	if (location == self->location)
		return TRUE;
	g_clear_pointer(&self->location, lf_location_unref);
	if (location != NULL)
		self->location = lf_location_ref(location);
	return TRUE;
}

LfLocation *
lf_building_directory_get_location(LfBuildingDirectory *self)
{
	g_return_val_if_fail(LF_IS_BUILDING_DIRECTORY(self), NULL);

	return self->location;
}

/* M6 contract stub: U6.2 implements it */
GPtrArray *
lf_building_directory_find_by_type(
	LfBuildingDirectory *self,
	LfBuildingType       building_type
){
	g_return_val_if_fail(LF_IS_BUILDING_DIRECTORY(self), NULL);

	(void)building_type;
	return g_ptr_array_new();
}

/* M6 contract stub: U6.2 implements it */
gint
lf_building_directory_find_by_name(
	LfBuildingDirectory *self,
	const gchar         *name
){
	g_return_val_if_fail(LF_IS_BUILDING_DIRECTORY(self), LF_BUILDING_KEY_NONE);

	(void)name;
	return LF_BUILDING_KEY_NONE;
}

/* M6 contract stub: U6.2 implements it (an empty, valid state) */
GVariant *
lf_building_directory_save_state(LfBuildingDirectory *self)
{
	GVariantBuilder builder;

	g_return_val_if_fail(LF_IS_BUILDING_DIRECTORY(self), NULL);

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version",
	                      g_variant_new_uint32(LF_BUILDING_DIRECTORY_STATE_VERSION));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* M6 contract stub: U6.2 implements it (accepts any vardict) */
gboolean
lf_building_directory_restore_state(
	LfBuildingDirectory  *self,
	GVariant             *state,
	GError              **error
){
	g_return_val_if_fail(LF_IS_BUILDING_DIRECTORY(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "buildings: state is not a{sv}");
		return FALSE;
	}
	return TRUE;
}

/* M6 contract stub: U6.2 implements it */
gboolean
lf_building_directory_get_hours(
	LfBuildingType  building_type,
	gint           *open_hour,
	gint           *close_hour
){
	(void)building_type;
	(void)open_hour;
	(void)close_hour;
	return FALSE;
}

/* M6 contract stub: U6.2 implements it */
guint
lf_building_directory_get_count(LfBuildingDirectory *self)
{
	g_return_val_if_fail(LF_IS_BUILDING_DIRECTORY(self), 0);

	return 0;
}

/* M6 contract stub: U6.2 implements it */
const LfBuildingInfo *
lf_building_directory_get_building(
	LfBuildingDirectory *self,
	guint                index
){
	g_return_val_if_fail(LF_IS_BUILDING_DIRECTORY(self), NULL);

	(void)index;
	return NULL;
}

/* M6 contract stub: U6.2 implements it */
const LfBuildingInfo *
lf_building_directory_lookup(
	LfBuildingDirectory *self,
	gint                 key
){
	g_return_val_if_fail(LF_IS_BUILDING_DIRECTORY(self), NULL);

	(void)key;
	return NULL;
}

/* M6 contract stub: U6.2 implements it */
gboolean
lf_building_directory_is_open(
	LfBuildingDirectory *self,
	gint                 key,
	LfWorldTime         *clock
){
	g_return_val_if_fail(LF_IS_BUILDING_DIRECTORY(self), FALSE);

	(void)key;
	(void)clock;
	return FALSE;
}

/* M6 contract stub: U6.2 implements it */
gboolean
lf_building_directory_is_door_locked(
	LfBuildingDirectory *self,
	LfHookBus           *hooks,
	gint                 key,
	LfWorldTime         *clock
){
	g_return_val_if_fail(LF_IS_BUILDING_DIRECTORY(self), FALSE);

	(void)hooks;
	(void)key;
	(void)clock;
	return FALSE;
}

/* M6 contract stub: U6.2 implements it */
void
lf_building_directory_mark_discovered(
	LfBuildingDirectory *self,
	gint                 key
){
	g_return_if_fail(LF_IS_BUILDING_DIRECTORY(self));

	(void)key;
}

/* M6 contract stub: U6.2 implements it */
gboolean
lf_building_directory_is_discovered(
	LfBuildingDirectory *self,
	gint                 key
){
	g_return_val_if_fail(LF_IS_BUILDING_DIRECTORY(self), FALSE);

	(void)key;
	return FALSE;
}

/* M6 contract stub: U6.2 implements it */
void
lf_building_directory_translate(
	LfBuildingDirectory *self,
	const gfloat        *offset
){
	g_return_if_fail(LF_IS_BUILDING_DIRECTORY(self));

	(void)offset;
}
