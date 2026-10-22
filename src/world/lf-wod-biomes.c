/*
 * lf-wod-biomes.c - World of Daggerfall - Biomes: the climate map and tile sets
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Re-derived from the pack's data, not ported (the mod has no licence;
 * its code was not read).  The climate map has four colours; compared
 * with CLIMATE.PAK after Daggerfall Unity's coastal dilation (MIT,
 * TerrainHelper.DilateCoastalClimate, which lf-terrain-sampler.c ports),
 * orange covers subtropical pixels (11 852 of 12 127; the rest mountain
 * and swamp), aqua woodland pixels (all 6 228) and white one-pixel lines
 * through woodland, mountain woods and mountain pixels, where 46 of
 * World of Daggerfall's 67 bridges stand: rivers.  The tile sets replace
 * archives the classic terrain never draws (TEXTURE.003 is the desert's
 * winter slot, which deserts do not use; 004, 104 and 304 are the rain
 * sets).  docs/world/wod-terrain.org gives the evidence and which choices
 * are ours.
 */

#include "librefall.h"
#include "world/lf-wod-biomes-private.h"

#include <string.h>

#define MAP_W         (LF_MAP_PIXEL_WIDTH)
#define MAP_H         (LF_MAP_PIXEL_HEIGHT)

#define VFS_KEY          "lf-wod-biomes"
#define VFS_OVERLAYS_KEY "lf-wod-biomes-overlays"

/* the archives the pack's tiles replace */
#define ARCHIVE_SAND       (3)
#define ARCHIVE_SAVANNA    (4)
#define ARCHIVE_HIGHLAND   (104)
#define ARCHIVE_HEATH      (304)
#define N_ARCHIVES         (4)

struct _LfWodBiomes {
	GObject  parent_instance;
	guint8  *biomes;        /* LfWodBiome per map pixel, NULL without a map */
	guint8  *rivers;        /* compass bits per map pixel */
	guint    counts[LF_WOD_BIOME_COUNT];
	guint64  tiles[N_ARCHIVES];   /* bit per record replaced */
};

G_DEFINE_ENUM_TYPE(LfWodBiome, lf_wod_biome,
	G_DEFINE_ENUM_VALUE(LF_WOD_BIOME_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_WOD_BIOME_SAVANNA, "savanna"),
	G_DEFINE_ENUM_VALUE(LF_WOD_BIOME_HEATH, "heath"),
	G_DEFINE_ENUM_VALUE(LF_WOD_BIOME_RIVER, "river"))

G_DEFINE_FINAL_TYPE(LfWodBiomes, lf_wod_biomes, G_TYPE_OBJECT)

static void
lf_wod_biomes_finalize(GObject *object)
{
	LfWodBiomes *self;

	self = LF_WOD_BIOMES(object);
	g_free(self->biomes);
	g_free(self->rivers);
	G_OBJECT_CLASS(lf_wod_biomes_parent_class)->finalize(object);
}

static void
lf_wod_biomes_class_init(LfWodBiomesClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_wod_biomes_finalize;
}

static void
lf_wod_biomes_init(LfWodBiomes *self)
{
	(void)self;
}

LfWodBiomes *
lf_wod_biomes_new(void)
{
	return (LfWodBiomes *)g_object_new(LF_TYPE_WOD_BIOMES, NULL);
}

/* the slot of an archive the pack replaces, or -1 */
static gint
archive_slot(gint archive)
{
	switch (archive) {
	case ARCHIVE_SAND:
		return 0;
	case ARCHIVE_SAVANNA:
		return 1;
	case ARCHIVE_HIGHLAND:
		return 2;
	case ARCHIVE_HEATH:
		return 3;
	default:
		return -1;
	}
}

/* the biome of one RGBA pixel, -1 for a colour the map does not use */
static gint
biome_of(const guint8 *p)
{
	if (p[0] == 0 && p[1] == 0 && p[2] == 0)
		return LF_WOD_BIOME_NONE;
	if (p[0] == 255 && p[1] == 165 && p[2] == 0)
		return LF_WOD_BIOME_SAVANNA;
	if (p[0] == 1 && p[1] == 255 && p[2] == 226)
		return LF_WOD_BIOME_HEATH;
	if (p[0] == 255 && p[1] == 255 && p[2] == 255)
		return LF_WOD_BIOME_RIVER;
	return -1;
}

/*
 * build_rivers:
 * The compass bits of every river pixel: each side neighbour that is a
 * river, and each diagonal one that no shared side neighbour already
 * joins (so a staircase does not grow triangles).  Symmetric, so the
 * lines meet at the pixels' shared edges and corners.
 */
static guint8 *
build_rivers(const guint8 *biomes)
{
	/* N NE E SE S SW W NW, map y growing south */
	static const gint DX[8] = { 0, 1, 1, 1, 0, -1, -1, -1 };
	static const gint DY[8] = { -1, -1, 0, 1, 1, 1, 0, -1 };
	static const guint8 BIT[8] = {
		LF_ROAD_DIR_N, LF_ROAD_DIR_NE, LF_ROAD_DIR_E, LF_ROAD_DIR_SE,
		LF_ROAD_DIR_S, LF_ROAD_DIR_SW, LF_ROAD_DIR_W, LF_ROAD_DIR_NW
	};
	guint8 *rivers;
	gint x;
	gint y;

	rivers = g_new0(guint8, (gsize)MAP_W * MAP_H);
#define RIVER(a, b) ((a) >= 0 && (a) < MAP_W && (b) >= 0 && (b) < MAP_H && \
                     biomes[(gsize)(b) * MAP_W + (gsize)(a)] == LF_WOD_BIOME_RIVER)
	for (y = 0; y < MAP_H; y++) {
		for (x = 0; x < MAP_W; x++) {
			guint8 mask;
			guint d;

			if (!RIVER(x, y))
				continue;
			mask = 0;
			for (d = 0; d < 8; d++) {
				gint nx;
				gint ny;

				nx = x + DX[d];
				ny = y + DY[d];
				if (!RIVER(nx, ny))
					continue;
				/* a diagonal only where neither shared side is river */
				if (DX[d] != 0 && DY[d] != 0 && (RIVER(x + DX[d], y) || RIVER(x, y + DY[d])))
					continue;
				mask |= BIT[d];
			}
			rivers[(gsize)y * MAP_W + x] = mask;
		}
	}
#undef RIVER
	return rivers;
}

gboolean
lf_wod_biomes_set_climate_map(
	LfWodBiomes  *self,
	guint         width,
	guint         height,
	GBytes       *rgba,
	GError      **error
){
	g_autofree guint8 *biomes = NULL;
	const guint8 *data;
	guint counts[LF_WOD_BIOME_COUNT];
	gsize n;
	gsize i;

	g_return_val_if_fail(LF_IS_WOD_BIOMES(self), FALSE);
	g_return_val_if_fail(rgba != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (width != MAP_W || height != MAP_H) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "climate map: %u x %u is not the world map's %d x %d", width, height, MAP_W, MAP_H);
		return FALSE;
	}
	data = (const guint8 *)g_bytes_get_data(rgba, &n);
	if (data == NULL || n != (gsize)MAP_W * MAP_H * 4) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "climate map: %" G_GSIZE_FORMAT " bytes for %d x %d RGBA pixels", n, MAP_W, MAP_H);
		return FALSE;
	}

	/* --- staged --- */
	memset(counts, 0, sizeof(counts));
	biomes = g_new(guint8, (gsize)MAP_W * MAP_H);
	for (i = 0; i < (gsize)MAP_W * MAP_H; i++) {
		gint biome;

		biome = biome_of(data + i * 4);
		if (biome < 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "climate map: pixel %" G_GSIZE_FORMAT ",%" G_GSIZE_FORMAT
			            " has the unknown colour %u,%u,%u", i % MAP_W, i / MAP_W,
			            data[i * 4], data[i * 4 + 1], data[i * 4 + 2]);
			return FALSE;
		}
		biomes[i] = (guint8)biome;
		counts[biome]++;
	}

	/* --- applied --- */
	g_free(self->biomes);
	g_free(self->rivers);
	self->biomes = (guint8 *)g_steal_pointer(&biomes);
	self->rivers = build_rivers(self->biomes);
	memcpy(self->counts, counts, sizeof(counts));
	return TRUE;
}

gboolean
lf_wod_biomes_has_climate_map(LfWodBiomes *self)
{
	g_return_val_if_fail(LF_IS_WOD_BIOMES(self), FALSE);
	return self->biomes != NULL;
}

LfWodBiome
lf_wod_biomes_get_biome(
	LfWodBiomes *self,
	gint         map_x,
	gint         map_y
){
	g_return_val_if_fail(LF_IS_WOD_BIOMES(self), LF_WOD_BIOME_NONE);

	if (self->biomes == NULL || map_x < 0 || map_x >= MAP_W || map_y < 0 || map_y >= MAP_H)
		return LF_WOD_BIOME_NONE;
	return (LfWodBiome)self->biomes[(gsize)map_y * MAP_W + map_x];
}

guint
lf_wod_biomes_get_biome_count(
	LfWodBiomes *self,
	LfWodBiome   biome
){
	g_return_val_if_fail(LF_IS_WOD_BIOMES(self), 0);
	g_return_val_if_fail((guint)biome < LF_WOD_BIOME_COUNT, 0);
	return self->counts[biome];
}

void
lf_wod_biomes_add_tile(
	LfWodBiomes *self,
	gint         archive,
	gint         record
){
	gint slot;

	g_return_if_fail(LF_IS_WOD_BIOMES(self));

	slot = archive_slot(archive);
	if (slot < 0 || record < 0 || record >= LF_WOD_BIOMES_TILE_RECORDS)
		return;
	self->tiles[slot] |= G_GUINT64_CONSTANT(1) << record;
}

guint
lf_wod_biomes_get_tile_count(
	LfWodBiomes *self,
	gint         archive
){
	guint64 bits;
	guint n;
	gint slot;

	g_return_val_if_fail(LF_IS_WOD_BIOMES(self), 0);

	slot = archive_slot(archive);
	if (slot < 0)
		return 0;
	n = 0;
	for (bits = self->tiles[slot]; bits != 0; bits &= bits - 1)
		n++;
	return n;
}

gint
lf_wod_biomes_get_climate(
	LfWodBiomes *self,
	gint         map_x,
	gint         map_y,
	gint         world_climate
){
	g_return_val_if_fail(LF_IS_WOD_BIOMES(self), world_climate);

	if (world_climate == LF_CLIMATE_OCEAN || world_climate < 0)
		return world_climate;
	switch (lf_wod_biomes_get_biome(self, map_x, map_y)) {
	case LF_WOD_BIOME_SAVANNA:
		return LF_CLIMATE_SUBTROPICAL;
	case LF_WOD_BIOME_HEATH:
		return LF_CLIMATE_WOODLANDS;
	case LF_WOD_BIOME_RIVER:
	case LF_WOD_BIOME_NONE:
	default:
		return world_climate;
	}
}

gint
lf_wod_biomes_get_ground_archive(
	LfWodBiomes *self,
	gint         map_x,
	gint         map_y,
	gint         world_climate,
	gboolean     winter
){
	gint archive;
	gint snow;

	g_return_val_if_fail(LF_IS_WOD_BIOMES(self), -1);

	/* the set and its winter archive (-1: the set itself all year) */
	archive = -1;
	snow = -1;
	switch (lf_wod_biomes_get_biome(self, map_x, map_y)) {
	case LF_WOD_BIOME_SAVANNA:
		archive = ARCHIVE_SAVANNA;
		break;
	case LF_WOD_BIOME_HEATH:
		archive = ARCHIVE_HEATH;
		snow = ARCHIVE_HEATH - 1;
		break;
	case LF_WOD_BIOME_RIVER:
	case LF_WOD_BIOME_NONE:
	default:
		if (world_climate == LF_CLIMATE_DESERT2) {
			archive = ARCHIVE_SAND;
		} else if (world_climate == LF_CLIMATE_MOUNTAIN_WOODS) {
			archive = ARCHIVE_HIGHLAND;
			snow = ARCHIVE_HIGHLAND - 1;
		}
		break;
	}
	/* only a set a mounted bundle replaces (the classic archive behind
	 * it is a rain or unused set) */
	if (archive < 0 || lf_wod_biomes_get_tile_count(self, archive) == 0)
		return -1;
	if (winter && snow >= 0)
		return snow;
	return archive;
}

guint8
lf_wod_biomes_get_river_mask(
	LfWodBiomes *self,
	gint         map_x,
	gint         map_y
){
	g_return_val_if_fail(LF_IS_WOD_BIOMES(self), 0);

	if (self->rivers == NULL || map_x < 0 || map_x >= MAP_W || map_y < 0 || map_y >= MAP_H)
		return 0;
	return self->rivers[(gsize)map_y * MAP_W + map_x];
}

const guint8 *
lf_wod_biomes_get_river_masks(LfWodBiomes *self)
{
	g_return_val_if_fail(LF_IS_WOD_BIOMES(self), NULL);
	return self->rivers;
}

guint
lf_wod_biomes_apply_climate(
	LfWodBiomes *self,
	LfMapsFile  *maps
){
	LfPakFile *pak;
	guint changed;
	gint x;
	gint y;

	g_return_val_if_fail(LF_IS_WOD_BIOMES(self), 0);
	g_return_val_if_fail(LF_IS_MAPS_FILE(maps), 0);

	pak = lf_maps_file_get_climate_pak(maps);
	if (pak == NULL || self->biomes == NULL)
		return 0;
	changed = 0;
	for (y = 0; y < MAP_H; y++) {
		for (x = 0; x < MAP_W; x++) {
			gint before;
			gint after;

			before = lf_maps_file_get_climate_index(maps, x, y);
			after = lf_wod_biomes_get_climate(self, x, y, before);
			if (after == before || after < 0 || after > 255)
				continue;
			/* MapsFile.GetClimateIndex reads column x + 1 */
			if (lf_pak_file_set_value(pak, x + 1, y, (guint8)after))
				changed++;
		}
	}
	return changed;
}

/* "AAA_R-0": a ground tile texture of one of the four archives */
static gboolean
parse_tile_name(
	const gchar *name,
	gint        *archive,
	gint        *record
){
	gchar *end;
	guint64 a;
	guint64 r;

	if (!g_ascii_isdigit(name[0]))
		return FALSE;
	a = g_ascii_strtoull(name, &end, 10);
	if (*end != '_' || !g_ascii_isdigit(end[1]))
		return FALSE;
	r = g_ascii_strtoull(end + 1, &end, 10);
	if (g_strcmp0(end, "-0") != 0 || a > 1000 || r > 1000)
		return FALSE;
	*archive = (gint)a;
	*record = (gint)r;
	return archive_slot(*archive) >= 0;
}

gint
lf_wod_biomes_load_dfmod(
	LfWodBiomes  *self,
	LfDfmod      *mod,
	GError      **error
){
	GPtrArray *assets;
	gint read;
	guint i;

	g_return_val_if_fail(LF_IS_WOD_BIOMES(self), -1);
	g_return_val_if_fail(LF_IS_DFMOD(mod), -1);
	g_return_val_if_fail(error == NULL || *error == NULL, -1);

	assets = lf_dfmod_get_assets(mod);
	read = 0;
	for (i = 0; i < assets->len; i++) {
		LfDfmodAsset *asset;
		const gchar *name;
		gint archive;
		gint record;

		asset = (LfDfmodAsset *)g_ptr_array_index(assets, i);
		if (lf_dfmod_asset_get_kind(asset) != LF_DFMOD_ASSET_TEXTURE)
			continue;
		name = lf_dfmod_asset_get_name(asset);
		if (name == NULL)
			continue;
		if (g_strcmp0(name, "climate_map") == 0) {
			g_autoptr(GBytes) bytes = NULL;
			g_autoptr(GError) failure = NULL;
			guint width;
			guint height;

			bytes = lf_dfmod_decode_texture(mod, asset, &width, &height, &failure);
			if (bytes == NULL ||
			    !lf_wod_biomes_set_climate_map(self, width, height, bytes, &failure)) {
				g_propagate_prefixed_error(error, (GError *)g_steal_pointer(&failure), "%s: ",
				                           lf_dfmod_get_name(mod));
				return -1;
			}
			read++;
			continue;
		}
		if (parse_tile_name(name, &archive, &record) && record < LF_WOD_BIOMES_TILE_RECORDS) {
			lf_wod_biomes_add_tile(self, archive, record);
			read++;
		}
	}
	return read;
}

/* folds a name to lower-case letters and digits ("World of Daggerfall" ->
 * "worldofdaggerfall"), as the pack checks match names */
static gchar *
fold_name(const gchar *name)
{
	GString *out;
	const gchar *p;

	out = g_string_new(NULL);
	for (p = name; *p != '\0'; p++)
		if (g_ascii_isalnum(*p))
			g_string_append_c(out, g_ascii_tolower(*p));
	return g_string_free(out, FALSE);
}

/* the mod's own name, folded: its manifest title, else its file name */
static gboolean
mod_is(
	LfDfmod     *mod,
	const gchar *folded
){
	g_autofree gchar *title = NULL;
	g_autofree gchar *name = NULL;

	if (lf_dfmod_get_title(mod) != NULL)
		title = fold_name(lf_dfmod_get_title(mod));
	if (lf_dfmod_get_name(mod) != NULL)
		name = fold_name(lf_dfmod_get_name(mod));
	return (title != NULL && strstr(title, folded) != NULL) ||
	       (name != NULL && strstr(name, folded) != NULL);
}

LfWodBiomes *
lf_wod_biomes_get_for_vfs(LfVfs *vfs)
{
	g_autoptr(GPtrArray) sources = NULL;
	g_autoptr(LfWodBiomes) biomes = NULL;
	LfWodBiomes *cached;
	gboolean expanded_textures;
	guint overlays;
	guint read;
	guint i;

	g_return_val_if_fail(LF_IS_VFS(vfs), NULL);

	overlays = lf_vfs_get_overlay_count(vfs);
	cached = (LfWodBiomes *)g_object_get_data(G_OBJECT(vfs), VFS_KEY);
	if (GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(vfs), VFS_OVERLAYS_KEY)) == overlays + 1)
		return cached;

	biomes = lf_wod_biomes_new();
	sources = lf_vfs_get_sources(vfs);
	read = 0;
	expanded_textures = FALSE;
	/* the bundle that wins is listed first: read it last */
	for (i = sources->len; i > 0; i--) {
		g_autoptr(GError) error = NULL;
		GObject *source;
		gint n;

		source = (GObject *)g_ptr_array_index(sources, i - 1);
		if (!LF_IS_DFMOD(source))
			continue;
		if (mod_is(LF_DFMOD(source), "daggerfallexpandedtextures"))
			expanded_textures = TRUE;
		n = lf_wod_biomes_load_dfmod(biomes, LF_DFMOD(source), &error);
		if (n < 0) {
			g_message("wod-biomes: %s; the classic climates stay", error->message);
			g_clear_object(&biomes);
			break;
		}
		read += (guint)n;
	}
	if (biomes != NULL && !lf_wod_biomes_has_climate_map(biomes))
		g_clear_object(&biomes);
	if (biomes != NULL && !expanded_textures) {
		g_message("wod-biomes: World of Daggerfall - Biomes needs Daggerfall Expanded Textures, "
		          "which is not mounted; the classic climates stay");
		g_clear_object(&biomes);
	}
	if (biomes != NULL)
		g_message("wod-biomes: climate map with %u savanna, %u heath and %u river pixel(s); "
		          "%u + %u + %u + %u tiles for archives 003, 004, 104, 304",
		          biomes->counts[LF_WOD_BIOME_SAVANNA], biomes->counts[LF_WOD_BIOME_HEATH],
		          biomes->counts[LF_WOD_BIOME_RIVER],
		          lf_wod_biomes_get_tile_count(biomes, ARCHIVE_SAND),
		          lf_wod_biomes_get_tile_count(biomes, ARCHIVE_SAVANNA),
		          lf_wod_biomes_get_tile_count(biomes, ARCHIVE_HIGHLAND),
		          lf_wod_biomes_get_tile_count(biomes, ARCHIVE_HEATH));

	g_object_set_data_full(G_OBJECT(vfs), VFS_KEY,
	                       biomes != NULL ? g_object_ref(biomes) : NULL, g_object_unref);
	g_object_set_data(G_OBJECT(vfs), VFS_OVERLAYS_KEY, GUINT_TO_POINTER(overlays + 1));
	(void)read;
	return (LfWodBiomes *)g_object_get_data(G_OBJECT(vfs), VFS_KEY);
}

guint
lf_wod_biomes_apply_for_vfs(
	LfVfs      *vfs,
	LfMapsFile *maps
){
	LfWodBiomes *biomes;
	guint changed;

	g_return_val_if_fail(LF_IS_VFS(vfs), 0);
	g_return_val_if_fail(LF_IS_MAPS_FILE(maps), 0);

	biomes = lf_wod_biomes_get_for_vfs(vfs);
	if (biomes == NULL)
		return 0;
	changed = lf_wod_biomes_apply_climate(biomes, maps);
	if (changed > 0)
		g_message("wod-biomes: the climate map changed the climate of %u map pixel(s)", changed);
	return changed;
}
