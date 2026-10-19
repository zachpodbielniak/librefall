/*
 * lf-server-crafting-world.c - the realm's knowledge of gather spots and
 * stations: the interface and the data-given world
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M18 integration of unit U18.2 (docs/online/crafting.org, "Where").
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

G_DEFINE_INTERFACE(LfServerCraftingWorld, lf_server_crafting_world, G_TYPE_OBJECT)

static void
lf_server_crafting_world_default_init(LfServerCraftingWorldInterface *iface)
{
	(void)iface;
}

GVariant *
lf_server_crafting_world_describe_room(
	LfServerCraftingWorld  *self,
	const gchar            *key,
	GError                **error
){
	LfServerCraftingWorldInterface *iface;

	g_return_val_if_fail(LF_IS_SERVER_CRAFTING_WORLD(self), NULL);
	g_return_val_if_fail(key != NULL, NULL);

	iface = LF_SERVER_CRAFTING_WORLD_GET_IFACE(self);
	if (iface->describe_room == NULL)
		return NULL;
	return iface->describe_room(self, key, error);
}

/* the most gather spots one room may name */
#define MAX_SPOTS (4096)

gboolean
lf_server_crafting_description_check(
	GVariant  *description,
	GError   **error
){
	g_autoptr(GVariant) spots = NULL;
	g_autoptr(GVariant) stations = NULL;
	const gchar *place;
	gint32 building;

	g_return_val_if_fail(description != NULL, FALSE);

	/* every field typed and in range: the world is data, never trusted */
	if (!g_variant_is_of_type(description, G_VARIANT_TYPE_VARDICT) ||
	    !g_variant_lookup(description, "place", "&s", &place) ||
	    (g_strcmp0(place, "dungeon") != 0 && g_strcmp0(place, "exterior") != 0 &&
	     g_strcmp0(place, "interior") != 0) ||
	    !g_variant_lookup(description, "building", "i", &building) || building < -1 ||
	    building > 255) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "a room description has a place (dungeon, exterior, interior) and a building");
		return FALSE;
	}
	spots = g_variant_lookup_value(description, "spots", NULL);
	if (spots != NULL) {
		GVariantIter iter;
		gdouble x;
		gdouble y;
		gdouble z;

		if (!g_variant_is_of_type(spots, G_VARIANT_TYPE("a(ddd)")) ||
		    g_variant_n_children(spots) > MAX_SPOTS) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "a room's spots are at most %d (ddd)",
			            MAX_SPOTS);
			return FALSE;
		}
		g_variant_iter_init(&iter, spots);
		while (g_variant_iter_next(&iter, "(ddd)", &x, &y, &z)) {
			if (!isfinite(x) || !isfinite(y) || !isfinite(z)) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "a room's spot is not finite");
				return FALSE;
			}
		}
	}
	/* the gaps unit: stations standing in the room (a mod's, placed by a
	 * script), "stations" a(sddd): the station's id and where it stands */
	stations = g_variant_lookup_value(description, "stations", NULL);
	if (stations != NULL) {
		GVariantIter iter;
		const gchar *id;
		gdouble x;
		gdouble y;
		gdouble z;

		if (!g_variant_is_of_type(stations, G_VARIANT_TYPE("a(sddd)")) ||
		    g_variant_n_children(stations) > LF_SERVER_CRAFTING_MAX_STATIONS) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "a room's stations are at most %d (sddd)",
			            LF_SERVER_CRAFTING_MAX_STATIONS);
			return FALSE;
		}
		g_variant_iter_init(&iter, stations);
		while (g_variant_iter_next(&iter, "(&sddd)", &id, &x, &y, &z)) {
			if (id[0] == '\0' || strlen(id) > 64 || !isfinite(x) || !isfinite(y) || !isfinite(z)) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "a room's station is malformed");
				return FALSE;
			}
		}
	}
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* LfServerCraftingPlaces                                             */

struct _LfServerCraftingPlaces {
	GObject     parent_instance;
	GHashTable *rooms;     /* key -> GVariant description */
};

static void lf_server_crafting_places_iface_init(LfServerCraftingWorldInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(LfServerCraftingPlaces, lf_server_crafting_places, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_SERVER_CRAFTING_WORLD, lf_server_crafting_places_iface_init))

static GVariant *
places_describe_room(
	LfServerCraftingWorld  *world,
	const gchar            *key,
	GError                **error
){
	GVariant *description;

	(void)error;
	description = (GVariant *)g_hash_table_lookup(LF_SERVER_CRAFTING_PLACES(world)->rooms, key);
	return description != NULL ? g_variant_ref(description) : NULL;
}

static void
lf_server_crafting_places_iface_init(LfServerCraftingWorldInterface *iface)
{
	iface->describe_room = places_describe_room;
}

static void
lf_server_crafting_places_finalize(GObject *object)
{
	g_clear_pointer(&LF_SERVER_CRAFTING_PLACES(object)->rooms, g_hash_table_unref);
	G_OBJECT_CLASS(lf_server_crafting_places_parent_class)->finalize(object);
}

static void
lf_server_crafting_places_class_init(LfServerCraftingPlacesClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_server_crafting_places_finalize;
}

static void
lf_server_crafting_places_init(LfServerCraftingPlaces *self)
{
	self->rooms = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                    (GDestroyNotify)g_variant_unref);
}

LfServerCraftingPlaces *
lf_server_crafting_places_new(void)
{
	return (LfServerCraftingPlaces *)g_object_new(LF_TYPE_SERVER_CRAFTING_PLACES, NULL);
}

gboolean
lf_server_crafting_places_set_room(
	LfServerCraftingPlaces  *self,
	const gchar             *key,
	GVariant                *description,
	GError                 **error
){
	g_autoptr(GVariant) owned = NULL;

	g_return_val_if_fail(LF_IS_SERVER_CRAFTING_PLACES(self), FALSE);

	owned = description != NULL ? g_variant_ref_sink(description) : NULL;
	if (key == NULL || !lf_online_room_key_parse(key, NULL, NULL, NULL)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not a room key");
		return FALSE;
	}
	if (owned == NULL) {
		g_hash_table_remove(self->rooms, key);
		return TRUE;
	}
	if (!lf_server_crafting_description_check(owned, error))
		return FALSE;
	g_hash_table_replace(self->rooms, g_strdup(key), g_steal_pointer(&owned));
	return TRUE;
}
