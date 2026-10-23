/*
 * lf-wod-terrain.c - World of Daggerfall - Terrain's generated relief
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Behaviour reference only: World of Daggerfall - Terrain carries no
 * licence.  Its repository (github.com/drcarademono/wod-terrain) was
 * read for what the height does, and nothing from it was copied.
 * librefall's own code follows that behaviour: the deriv map's blue
 * channel is the land height, the added terms are perlinDune, an
 * 8-octave 6.5 m bump and jordanFolded scaled by the noise image, the
 * road map smooths that extra, and the port map and a location fade
 * shape the result.  The noise itself is the published algorithms
 * already used here (Ken Perlin's improved interpolant, Giliam de
 * Carpentier's Jordan turbulence).  docs/world/wod-terrain.org records
 * each choice, including the 1924 m soft cap and the classic shore.
 */

#include "librefall.h"
#include "world/lf-wod-terrain-private.h"
#include "world/lf-wod-rivers-private.h"

#include <math.h>
#include <string.h>

#define HDIM          (LF_TERRAIN_HEIGHTMAP_DIM)
#define N_HEIGHTS     ((gsize)HDIM * HDIM)
#define MAP_W         (LF_MAP_PIXEL_WIDTH)
#define MAP_H         (LF_MAP_PIXEL_HEIGHT)

#define VFS_KEY          "lf-wod-terrain"
#define VFS_OVERLAYS_KEY "lf-wod-terrain-overlays"

/* the large generators run on every second sample and are interpolated
 * between (both pixel edges, 0 and 128, are on that grid) */
#define COARSE_STEP   (4)
#define COARSE_DIM    ((HDIM - 1) / COARSE_STEP + 1)

/* one heightmap vertex, in metres: the ini's frequencies are cycles per
 * vertex, not per metre */
#define VERTEX_METRES ((gdouble)LF_TERRAIN_SIZE / (gdouble)(HDIM - 1))

/* relief fades in above the beach line over this many height units, so
 * water, beaches and the coastline stay classic */
#define COAST_FADE    (80.0f)

/* our roads and tracks: no relief within ROAD_CLEAR samples of their
 * centre line, full relief ROAD_FADE samples further out */
#define ROAD_CLEAR    (2.5f)
#define ROAD_FADE     (10.0f)

/* the climate map's rivers: a valley floor RIVER_CLEAR samples either
 * side of the water, the relief back in full RIVER_FADE samples further */
#define RIVER_CLEAR   (4.0f)
#define RIVER_FADE    (28.0f)

/* the wod-bridges unit: World of Daggerfall's bridges stand in the same
 * valleys: no relief within BRIDGE_CLEAR samples of a bridge's corridor
 * (its span and deck), full relief BRIDGE_FADE samples further out */
#define BRIDGE_CLEAR  (4.0f)
#define BRIDGE_FADE   (28.0f)

/* the most river segments and bridges one pixel's relief looks at */
#define MAX_RIVER_SEGMENTS (512)
#define MAX_BRIDGES        (32)

/* texels of the box blur run twice over the world maps on load: their
 * texels are blocky per map pixel, and the relief must not show it */
#define MAP_BLUR      (2)

/* the deriv map's blue byte, scaled as the pack's land weight:
 * saturate((B * 12 - 27.2) / 2308.5).  12 is the classic base plus
 * noise scale, 27.2 the scaled ocean, 2308.5 the 1539 * 1.5 prefab
 * range the weight is normalised by */
#define DERIV_BYTE_SCALE (12.0)
#define DERIV_OCEAN      (27.2)
#define DERIV_RANGE      (2308.5)

/* the land weight lerps the base between these metres */
#define BASE_MIN_M       (99.0)
#define BASE_MAX_M       (800.0)

/* flatness bumps: 8 octaves, 6.5 m.  The first octave's frequency is
 * the ini's perlinBump frequency (cycles per vertex) */
#define BUMP_OCTAVES     (8)
#define BUMP_METRES      (6.5)

/* the port map.  Red pulls toward 105 m.  Green adds a tenth of the
 * pack's 5000 m range.  Blue sets the engine's ocean, not 0 m */
#define PORT_LEVEL_M     (105.0)
#define PORT_RANGE_M     (5000.0)
#define PORT_GREEN_GAIN  (0.1)

/* a location flattens across this many vertices; the search is this
 * many map pixels.  The Perlin wiggle of the edge is ours */
#define LOC_SEARCH       (16)
#define LOC_FADE_VERTS   (64.0)
#define LOC_WIGGLE_VERTS (8.0)
#define MAX_PADS         (24)
#define MAX_REGIONS      (16)

/* the normalized height above which peaks are compressed instead of
 * clipped flat.  A crest near 2.3 km rounds into the 1924 m cap */
#define SOFT_TOP         (0.6f)

struct _LfWodTerrain {
	GObject         parent_instance;
	GHashTable     *generators;   /* name -> LfWodGenerator */
	guint16        *maps[LF_WOD_TERRAIN_MAP_COUNT];   /* 0 .. 65535, smoothed */
	guint16        *deriv_blue;   /* the deriv map's blue channel: the land */
	guint16        *port_green;   /* the port map's green channel */
	guint16        *port_blue;    /* the port map's blue channel */
	guint           widths[LF_WOD_TERRAIN_MAP_COUNT];
	guint           heights[LF_WOD_TERRAIN_MAP_COUNT];
	gboolean        height_blank; /* the biome heightmap holds no data */

	/* resolved once complete (pointers into the table) */
	const LfWodGenerator *g_mountain;   /* swissFolded: required, not added */
	const LfWodGenerator *g_hills;      /* jordanFolded */
	const LfWodGenerator *g_bump;       /* perlinBump: its frequency */
	const LfWodGenerator *g_dune;       /* perlinDune, optional */
	const LfWodGenerator *g_color;      /* colorVar */
};

G_DEFINE_ENUM_TYPE(LfWodTerrainMap, lf_wod_terrain_map,
	G_DEFINE_ENUM_VALUE(LF_WOD_TERRAIN_MAP_HEIGHT, "height"),
	G_DEFINE_ENUM_VALUE(LF_WOD_TERRAIN_MAP_ROAD, "road"),
	G_DEFINE_ENUM_VALUE(LF_WOD_TERRAIN_MAP_PORT, "port"),
	G_DEFINE_ENUM_VALUE(LF_WOD_TERRAIN_MAP_DERIV, "deriv"),
	G_DEFINE_ENUM_VALUE(LF_WOD_TERRAIN_MAP_NOISE, "noise"))

G_DEFINE_FINAL_TYPE(LfWodTerrain, lf_wod_terrain, G_TYPE_OBJECT)

/* the bundle's asset names of the maps, in LfWodTerrainMap order */
static const gchar *const MAP_NAMES[LF_WOD_TERRAIN_MAP_COUNT] = {
	"daggerfall_heightmap",
	"daggerfall_road_map",
	"daggerfall_port_map",
	"daggerfall_deriv_map",
	"tileable_noise"
};

/* ================================================================== */
/* Noise                                                                */

/* 256 unit gradients round the circle, built once */
static gdouble gradients[256][2];

static gpointer
init_gradients(gpointer data)
{
	guint i;

	(void)data;
	for (i = 0; i < 256; i++) {
		gdouble a;

		a = (gdouble)i * (2.0 * G_PI / 256.0);
		gradients[i][0] = cos(a);
		gradients[i][1] = sin(a);
	}
	return NULL;
}

/* a lattice point's gradient: an integer hash of the point and the seed */
static const gdouble *
gradient_at(
	gint64  ix,
	gint64  iy,
	guint32 seed
){
	guint32 h;

	h = (guint32)ix * 0x8da6b343u ^ (guint32)iy * 0xd8163841u ^ seed * 0xcb1ab31fu;
	h ^= h >> 15;
	h *= 0x2c1b3c6du;
	h ^= h >> 12;
	h *= 0x297a2d39u;
	h ^= h >> 15;
	return gradients[h & 255u];
}

/*
 * noised:
 * Gradient noise and its analytic derivative at (x, y): the quintic
 * interpolant 6t^5 - 15t^4 + 10t^3 and its derivative 30t^2(t - 1)^2.
 * The value lies within about -0.71 .. 0.71; it is scaled by sqrt(2) to
 * reach about -1 .. 1, the derivatives with it.
 */
static void
noised(
	gdouble  x,
	gdouble  y,
	guint32  seed,
	gdouble *out
){
	const gdouble *ga;
	const gdouble *gb;
	const gdouble *gc;
	const gdouble *gd;
	gdouble fx;
	gdouble fy;
	gdouble ux;
	gdouble uy;
	gdouble dux;
	gdouble duy;
	gdouble va;
	gdouble vb;
	gdouble vc;
	gdouble vd;
	gdouble k;
	gint64 ix;
	gint64 iy;

	ix = (gint64)floor(x);
	iy = (gint64)floor(y);
	fx = x - (gdouble)ix;
	fy = y - (gdouble)iy;
	ux = fx * fx * fx * (fx * (fx * 6.0 - 15.0) + 10.0);
	uy = fy * fy * fy * (fy * (fy * 6.0 - 15.0) + 10.0);
	dux = 30.0 * fx * fx * (fx * (fx - 2.0) + 1.0);
	duy = 30.0 * fy * fy * (fy * (fy - 2.0) + 1.0);

	ga = gradient_at(ix, iy, seed);
	gb = gradient_at(ix + 1, iy, seed);
	gc = gradient_at(ix, iy + 1, seed);
	gd = gradient_at(ix + 1, iy + 1, seed);
	va = ga[0] * fx + ga[1] * fy;
	vb = gb[0] * (fx - 1.0) + gb[1] * fy;
	vc = gc[0] * fx + gc[1] * (fy - 1.0);
	vd = gd[0] * (fx - 1.0) + gd[1] * (fy - 1.0);
	k = va - vb - vc + vd;

	out[0] = va + ux * (vb - va) + uy * (vc - va) + ux * uy * k;
	out[1] = ga[0] + ux * (gb[0] - ga[0]) + uy * (gc[0] - ga[0]) +
	         ux * uy * (ga[0] - gb[0] - gc[0] + gd[0]) + dux * (uy * k + (vb - va));
	out[2] = ga[1] + ux * (gb[1] - ga[1]) + uy * (gc[1] - ga[1]) +
	         ux * uy * (ga[1] - gb[1] - gc[1] + gd[1]) + duy * (ux * k + (vc - va));
	out[0] *= G_SQRT2;
	out[1] *= G_SQRT2;
	out[2] *= G_SQRT2;
}

/* the sum of the octaves' amplitudes (normalises a sum to about 0 .. 1) */
static gdouble
amplitude_sum(
	const LfWodGenerator *g,
	gint                  octaves,
	gdouble               first,
	gdouble               later
){
	gdouble a;
	gdouble sum;
	gint i;

	sum = 0.0;
	a = g->amplitude;
	for (i = 0; i < octaves; i++) {
		sum += a;
		a *= i == 0 ? first : later;
	}
	return sum > 0.0 ? sum : 1.0;
}

/*
 * fbm:
 * Plain fractal sum of gradient noise, normalised to 0 .. 1 (the
 * perlin* sections).  Positions are heightmap vertices (one vertex is
 * VERTEX_METRES); the section's frequency is cycles per vertex.
 */
static gdouble
fbm(
	const LfWodGenerator *g,
	gint                  octaves,
	gdouble               x,
	gdouble               y,
	guint32               seed
){
	gdouble n[3];
	gdouble f;
	gdouble a;
	gdouble sum;
	gint i;

	f = g->frequency;
	a = g->amplitude;
	sum = 0.0;
	for (i = 0; i < octaves; i++) {
		noised(x * f + g->offset[0], y * f + g->offset[1], seed + (guint32)i, n);
		sum += a * n[0];
		f *= g->lacunarity;
		a *= g->persistence;
	}
	return CLAMP(0.5 + 0.5 * sum / amplitude_sum(g, octaves, g->persistence, g->persistence),
	             0.0, 1.0);
}

/*
 * jordan:
 * de Carpentier's Jordan turbulence: squared noise (n * n, with its
 * derivative n * dn); the first octave sets a warp (warp0) and a damping
 * (damp0) sum; later octaves are warped by the warp sum (warp each) and
 * damped by 1 - damp_scale / (1 + |damping sum|^2).  The second octave's
 * gain is persistence1.  Normalised to about 0 .. 1.
 */
static gdouble
jordan(
	const LfWodGenerator *g,
	gint                  octaves,
	gdouble               x,
	gdouble               y,
	guint32               seed
){
	gdouble n[3];
	gdouble f;
	gdouble a;
	gdouble damped;
	gdouble sum;
	gdouble wx;
	gdouble wy;
	gdouble mx;
	gdouble my;
	gdouble gain1;
	gdouble px;
	gdouble py;
	gint i;

	gain1 = g->persistence1 > 0.0 ? g->persistence1 : g->persistence;
	px = x * g->frequency + g->offset[0];
	py = y * g->frequency + g->offset[1];
	noised(px, py, seed, n);
	sum = g->amplitude * n[0] * n[0];
	/* the warp is in vertices, like the position; the noise space is the
	 * position times the frequency */
	wx = g->warp0 * n[0] * n[1];
	wy = g->warp0 * n[0] * n[2];
	mx = g->damp0 * n[0] * n[1];
	my = g->damp0 * n[0] * n[2];
	a = g->amplitude * gain1;
	f = g->frequency * g->lacunarity;
	damped = a * g->persistence;
	for (i = 1; i < octaves; i++) {
		noised((x + wx) * f + g->offset[0], (y + wy) * f + g->offset[1], seed + (guint32)i, n);
		sum += damped * n[0] * n[0];
		wx += g->warp * n[0] * n[1];
		wy += g->warp * n[0] * n[2];
		mx += g->damp * n[0] * n[1];
		my += g->damp * n[0] * n[2];
		f *= g->lacunarity;
		a *= g->persistence;
		damped = a * (1.0 - g->damp_scale / (1.0 + mx * mx + my * my));
	}
	/* squared noise averages about a third of its amplitude */
	return CLAMP(sum * 2.0 / amplitude_sum(g, octaves, gain1, g->persistence), 0.0, 1.0);
}

static gdouble
smooth01(gdouble t)
{
	t = CLAMP(t, 0.0, 1.0);
	return t * t * (3.0 - 2.0 * t);
}

static gdouble
smoothstep_d(
	gdouble e0,
	gdouble e1,
	gdouble x
){
	return smooth01((x - e0) / (e1 - e0));
}

/* ================================================================== */
/* LfWodTerrain                                                         */

static void
lf_wod_terrain_finalize(GObject *object)
{
	LfWodTerrain *self;
	guint i;

	self = LF_WOD_TERRAIN(object);
	g_hash_table_unref(self->generators);
	for (i = 0; i < LF_WOD_TERRAIN_MAP_COUNT; i++)
		g_free(self->maps[i]);
	g_free(self->deriv_blue);
	g_free(self->port_green);
	g_free(self->port_blue);
	G_OBJECT_CLASS(lf_wod_terrain_parent_class)->finalize(object);
}

static void
lf_wod_terrain_class_init(LfWodTerrainClass *klass)
{
	static GOnce once = G_ONCE_INIT;

	G_OBJECT_CLASS(klass)->finalize = lf_wod_terrain_finalize;
	g_once(&once, init_gradients, NULL);
}

static void
lf_wod_terrain_init(LfWodTerrain *self)
{
	self->generators = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
}

LfWodTerrain *
lf_wod_terrain_new(void)
{
	return (LfWodTerrain *)g_object_new(LF_TYPE_WOD_TERRAIN, NULL);
}

/* resolves the sections the relief uses (NULL when absent) */
static void
resolve_generators(LfWodTerrain *self)
{
	self->g_mountain = (const LfWodGenerator *)g_hash_table_lookup(self->generators, "swissFolded");
	self->g_hills = (const LfWodGenerator *)g_hash_table_lookup(self->generators, "jordanFolded");
	self->g_bump = (const LfWodGenerator *)g_hash_table_lookup(self->generators, "perlinBump");
	self->g_dune = (const LfWodGenerator *)g_hash_table_lookup(self->generators, "perlinDune");
	self->g_color = (const LfWodGenerator *)g_hash_table_lookup(self->generators, "colorVar");
}

/* one "key=value" into @g; FALSE when the value does not read */
static gboolean
set_key(
	LfWodGenerator *g,
	const gchar    *key,
	const gchar    *value
){
	gchar *end;
	gdouble v;

	if (g_strcmp0(key, "offset") == 0) {
		g_auto(GStrv) parts = NULL;
		gdouble a;
		gdouble b;

		parts = g_strsplit(value, ",", -1);
		if (g_strv_length(parts) != 2)
			return FALSE;
		a = g_ascii_strtod(g_strstrip(parts[0]), &end);
		if (end == parts[0] || *end != '\0' || !isfinite(a))
			return FALSE;
		b = g_ascii_strtod(g_strstrip(parts[1]), &end);
		if (end == parts[1] || *end != '\0' || !isfinite(b))
			return FALSE;
		g->offset[0] = a;
		g->offset[1] = b;
		return TRUE;
	}

	v = g_ascii_strtod(value, &end);
	if (end == value || *end != '\0' || !isfinite(v))
		return FALSE;
	if (g_strcmp0(key, "octaves") == 0) {
		if (v < 1.0 || v > (gdouble)LF_WOD_TERRAIN_MAX_OCTAVES || v != floor(v))
			return FALSE;
		g->octaves = (gint)v;
	} else if (g_strcmp0(key, "frequency") == 0) {
		if (v < 0.0)
			return FALSE;
		g->frequency = v;
	} else if (g_strcmp0(key, "amplitude") == 0) {
		g->amplitude = v;
	} else if (g_strcmp0(key, "lacunarity") == 0) {
		if (v <= 0.0)
			return FALSE;
		g->lacunarity = v;
	} else if (g_strcmp0(key, "persistence") == 0) {
		g->persistence = v;
	} else if (g_strcmp0(key, "persistence1") == 0) {
		g->persistence1 = v;
	} else if (g_strcmp0(key, "ridgeOffset") == 0) {
		g->ridge_offset = v;
	} else if (g_strcmp0(key, "warp") == 0) {
		g->warp = v;
	} else if (g_strcmp0(key, "warp0") == 0) {
		g->warp0 = v;
	} else if (g_strcmp0(key, "damp0") == 0) {
		g->damp0 = v;
	} else if (g_strcmp0(key, "damp") == 0) {
		g->damp = v;
	} else if (g_strcmp0(key, "damp_scale") == 0) {
		g->damp_scale = v;
	} else if (g_strcmp0(key, "maxHeight") == 0) {
		if (v < 0.0)
			return FALSE;
		g->max_height = v;
	}
	/* an unknown key is kept out quietly: a later pack may add some */
	return TRUE;
}

/* a section's defaults before its keys */
static LfWodGenerator *
generator_new(void)
{
	LfWodGenerator *g;

	g = g_new0(LfWodGenerator, 1);
	g->octaves = 1;
	g->amplitude = 1.0;
	g->lacunarity = 2.0;
	g->persistence = 0.5;
	return g;
}

gboolean
lf_wod_terrain_load_generators(
	LfWodTerrain  *self,
	const gchar   *text,
	gssize         length,
	GError       **error
){
	g_autoptr(GHashTable) staged = NULL;
	g_autofree gchar *copy = NULL;
	g_auto(GStrv) lines = NULL;
	LfWodGenerator *current;
	guint i;

	g_return_val_if_fail(LF_IS_WOD_TERRAIN(self), FALSE);
	g_return_val_if_fail(text != NULL || length == 0, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	copy = length < 0 ? g_strdup(text) : g_strndup(text, (gsize)length);
	/* a UTF-8 byte order mark */
	if ((guchar)copy[0] == 0xef && (guchar)copy[1] == 0xbb && (guchar)copy[2] == 0xbf)
		memmove(copy, copy + 3, strlen(copy + 3) + 1);
	if (!g_utf8_validate(copy, -1, NULL)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "generator ini: not UTF-8 text");
		return FALSE;
	}

	/* --- staged: nothing changes until every line read --- */
	staged = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	current = NULL;
	lines = g_strsplit_set(copy, "\r\n", -1);
	for (i = 0; lines[i] != NULL; i++) {
		gchar *line;
		gchar *eq;

		line = g_strstrip(lines[i]);
		if (line[0] == '\0' || line[0] == ';' || line[0] == '#')
			continue;
		if (line[0] == '[') {
			gsize n;
			gchar *name;

			n = strlen(line);
			if (n < 3 || line[n - 1] != ']') {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "generator ini: line %u: a section name needs [ and ]", i + 1);
				return FALSE;
			}
			name = g_strstrip(g_strndup(line + 1, n - 2));
			if (name[0] == '\0' || g_hash_table_contains(staged, name)) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "generator ini: line %u: %s section [%s]", i + 1,
				            name[0] == '\0' ? "an empty" : "a duplicate", name);
				g_free(name);
				return FALSE;
			}
			if (g_hash_table_size(staged) >= LF_WOD_TERRAIN_MAX_GENERATORS) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "generator ini: more than %d sections", LF_WOD_TERRAIN_MAX_GENERATORS);
				g_free(name);
				return FALSE;
			}
			current = generator_new();
			g_hash_table_insert(staged, name, current);
			continue;
		}
		eq = strchr(line, '=');
		if (eq == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "generator ini: line %u is neither a section nor key=value", i + 1);
			return FALSE;
		}
		if (current == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "generator ini: line %u: a key outside any section", i + 1);
			return FALSE;
		}
		*eq = '\0';
		if (!set_key(current, g_strstrip(line), g_strstrip(eq + 1))) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "generator ini: line %u: %s=%s does not read", i + 1, line, eq + 1);
			return FALSE;
		}
	}
	if (g_hash_table_size(staged) == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "generator ini: no section");
		return FALSE;
	}

	/* --- applied --- */
	g_hash_table_unref(self->generators);
	self->generators = (GHashTable *)g_steal_pointer(&staged);
	resolve_generators(self);
	return TRUE;
}

/* one pass of a box blur of radius MAP_BLUR along rows (@stride 1) or
 * columns (@stride @width), edges clamped */
static void
box_pass(
	const gfloat *in,
	gfloat       *out,
	guint         width,
	guint         height,
	gboolean      rows
){
	guint lines;
	guint length;
	guint line;

	lines = rows ? height : width;
	length = rows ? width : height;
	for (line = 0; line < lines; line++) {
		guint k;

		for (k = 0; k < length; k++) {
			gfloat sum;
			gint d;

			sum = 0.0f;
			for (d = -MAP_BLUR; d <= MAP_BLUR; d++) {
				gint j;

				j = CLAMP((gint)k + d, 0, (gint)length - 1);
				sum += rows ? in[(gsize)line * width + (gsize)j] : in[(gsize)j * width + line];
			}
			sum /= (gfloat)(2 * MAP_BLUR + 1);
			if (rows)
				out[(gsize)line * width + k] = sum;
			else
				out[(gsize)k * width + line] = sum;
		}
	}
}

/* one channel of RGBA pixels as 16-bit values, smoothed (twice a box
 * blur each way: a tent) for the world maps */
static guint16 *
channel_new(
	const guint8 *rgba,
	guint         channel,
	guint         width,
	guint         height,
	gboolean      smooth
){
	g_autofree gfloat *a = NULL;
	g_autofree gfloat *b = NULL;
	guint16 *out;
	gsize count;
	gsize i;

	count = (gsize)width * height;
	a = g_new(gfloat, count);
	for (i = 0; i < count; i++)
		a[i] = (gfloat)rgba[i * 4 + channel] * (65535.0f / 255.0f);
	if (smooth) {
		guint pass;

		b = g_new(gfloat, count);
		for (pass = 0; pass < 2; pass++) {
			box_pass(a, b, width, height, TRUE);
			box_pass(b, a, width, height, FALSE);
		}
	}
	out = g_new(guint16, count);
	for (i = 0; i < count; i++)
		out[i] = (guint16)CLAMP(a[i] + 0.5f, 0.0f, 65535.0f);
	return out;
}

static gboolean
is_world_map(LfWodTerrainMap map)
{
	return map != LF_WOD_TERRAIN_MAP_NOISE;
}

gboolean
lf_wod_terrain_set_map(
	LfWodTerrain     *self,
	LfWodTerrainMap   map,
	guint             width,
	guint             height,
	GBytes           *rgba,
	GError          **error
){
	const guint8 *data;
	guint16 *red;
	guint16 *green;
	guint16 *blue;
	gsize n;
	gsize count;
	gsize i;
	gboolean blank;

	g_return_val_if_fail(LF_IS_WOD_TERRAIN(self), FALSE);
	g_return_val_if_fail((guint)map < LF_WOD_TERRAIN_MAP_COUNT, FALSE);
	g_return_val_if_fail(rgba != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (width == 0 || height == 0 ||
	    (is_world_map(map) && (width != height * 2 || width < 100))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: %u x %u is not a %s", MAP_NAMES[map], width, height,
		            is_world_map(map) ? "2 : 1 world map of 100 x 50 or more" : "noise image");
		return FALSE;
	}
	data = (const guint8 *)g_bytes_get_data(rgba, &n);
	count = (gsize)width * height;
	if (data == NULL || n != count * 4) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: %" G_GSIZE_FORMAT " bytes for %u x %u RGBA pixels", MAP_NAMES[map], n,
		            width, height);
		return FALSE;
	}

	blank = TRUE;
	for (i = 0; i < count; i++)
		if (data[i * 4] != 0 || data[i * 4 + 1] != 0 || data[i * 4 + 2] != 0)
			blank = FALSE;
	red = channel_new(data, 0, width, height, is_world_map(map));
	green = NULL;
	blue = NULL;
	if (map == LF_WOD_TERRAIN_MAP_PORT) {
		green = channel_new(data, 1, width, height, TRUE);
		blue = channel_new(data, 2, width, height, TRUE);
	} else if (map == LF_WOD_TERRAIN_MAP_DERIV) {
		blue = channel_new(data, 2, width, height, TRUE);
	}
	g_free(self->maps[map]);
	self->maps[map] = red;
	self->widths[map] = width;
	self->heights[map] = height;
	if (map == LF_WOD_TERRAIN_MAP_PORT) {
		g_free(self->port_green);
		g_free(self->port_blue);
		self->port_green = green;
		self->port_blue = blue;
	}
	if (map == LF_WOD_TERRAIN_MAP_DERIV) {
		g_free(self->deriv_blue);
		self->deriv_blue = blue;
	}
	if (map == LF_WOD_TERRAIN_MAP_HEIGHT)
		self->height_blank = blank;
	return TRUE;
}

gboolean
lf_wod_terrain_has_map(
	LfWodTerrain    *self,
	LfWodTerrainMap  map
){
	g_return_val_if_fail(LF_IS_WOD_TERRAIN(self), FALSE);
	g_return_val_if_fail((guint)map < LF_WOD_TERRAIN_MAP_COUNT, FALSE);
	return self->maps[map] != NULL;
}

/* bilinear between texel centres of a one-channel world map, 0 .. 1 */
static gfloat
sample_channel(
	const guint16 *channel,
	guint         width,
	guint         height,
	gdouble       map_x,
	gdouble       map_y
){
	gdouble tx;
	gdouble ty;
	gdouble fx;
	gdouble fy;
	gint x0;
	gint y0;
	gint x1;
	gint y1;
	gdouble v;

	tx = map_x * (gdouble)width / (gdouble)MAP_W - 0.5;
	ty = map_y * (gdouble)height / (gdouble)MAP_H - 0.5;
	x0 = (gint)floor(tx);
	y0 = (gint)floor(ty);
	fx = tx - (gdouble)x0;
	fy = ty - (gdouble)y0;
	x1 = CLAMP(x0 + 1, 0, (gint)width - 1);
	y1 = CLAMP(y0 + 1, 0, (gint)height - 1);
	x0 = CLAMP(x0, 0, (gint)width - 1);
	y0 = CLAMP(y0, 0, (gint)height - 1);
#define T(x, y) ((gdouble)channel[(gsize)(y) * width + (gsize)(x)])
	v = (T(x0, y0) * (1.0 - fx) + T(x1, y0) * fx) * (1.0 - fy) +
	    (T(x0, y1) * (1.0 - fx) + T(x1, y1) * fx) * fy;
#undef T
	return (gfloat)(v / 65535.0);
}

gfloat
lf_wod_terrain_sample_map(
	LfWodTerrain    *self,
	LfWodTerrainMap  map,
	gdouble          map_x,
	gdouble          map_y
){
	g_return_val_if_fail(LF_IS_WOD_TERRAIN(self), 0.0f);
	g_return_val_if_fail((guint)map < LF_WOD_TERRAIN_MAP_COUNT, 0.0f);

	if (self->maps[map] == NULL)
		return map == LF_WOD_TERRAIN_MAP_PORT ? 0.0f : 1.0f;
	if (map == LF_WOD_TERRAIN_MAP_NOISE) {
		guint x;
		guint y;

		/* the tiling image: wrapped, nearest texel */
		x = (guint)((gint64)floor(map_x) % (gint64)self->widths[map] + self->widths[map]) %
		    self->widths[map];
		y = (guint)((gint64)floor(map_y) % (gint64)self->heights[map] + self->heights[map]) %
		    self->heights[map];
		return (gfloat)self->maps[map][(gsize)y * self->widths[map] + x] / 65535.0f;
	}
	return sample_channel(self->maps[map], self->widths[map], self->heights[map], map_x, map_y);
}

gboolean
lf_wod_terrain_get_generator(
	LfWodTerrain   *self,
	const gchar    *name,
	LfWodGenerator *out_generator
){
	const LfWodGenerator *g;

	g_return_val_if_fail(LF_IS_WOD_TERRAIN(self), FALSE);
	g_return_val_if_fail(name != NULL, FALSE);

	g = (const LfWodGenerator *)g_hash_table_lookup(self->generators, name);
	if (g == NULL)
		return FALSE;
	if (out_generator != NULL)
		*out_generator = *g;
	return TRUE;
}

guint
lf_wod_terrain_get_generator_count(LfWodTerrain *self)
{
	g_return_val_if_fail(LF_IS_WOD_TERRAIN(self), 0);
	return g_hash_table_size(self->generators);
}

gboolean
lf_wod_terrain_is_complete(LfWodTerrain *self)
{
	g_return_val_if_fail(LF_IS_WOD_TERRAIN(self), FALSE);
	return self->g_mountain != NULL && self->g_hills != NULL && self->g_bump != NULL &&
	       self->maps[LF_WOD_TERRAIN_MAP_DERIV] != NULL;
}

/* ================================================================== */
/* Loading from the bundles                                             */

/* the map an asset name is, or -1 */
static gint
map_for_name(const gchar *name)
{
	guint i;

	for (i = 0; i < LF_WOD_TERRAIN_MAP_COUNT; i++)
		if (g_strcmp0(name, MAP_NAMES[i]) == 0)
			return (gint)i;
	return -1;
}

gint
lf_wod_terrain_load_dfmod(
	LfWodTerrain  *self,
	LfDfmod       *mod,
	GError       **error
){
	GPtrArray *assets;
	gint read;
	guint i;

	g_return_val_if_fail(LF_IS_WOD_TERRAIN(self), -1);
	g_return_val_if_fail(LF_IS_DFMOD(mod), -1);
	g_return_val_if_fail(error == NULL || *error == NULL, -1);

	assets = lf_dfmod_get_assets(mod);
	read = 0;
	for (i = 0; i < assets->len; i++) {
		g_autoptr(GBytes) bytes = NULL;
		g_autoptr(GError) failure = NULL;
		LfDfmodAsset *asset;
		const gchar *name;
		gint map;

		asset = (LfDfmodAsset *)g_ptr_array_index(assets, i);
		name = lf_dfmod_asset_get_name(asset);
		if (name == NULL)
			continue;

		if (lf_dfmod_asset_get_kind(asset) == LF_DFMOD_ASSET_TEXT &&
		    g_strcmp0(name, "interesting_terrains") == 0) {
			const gchar *data;
			gsize n;

			bytes = lf_dfmod_load_bytes(mod, asset, &failure);
			if (bytes == NULL) {
				g_propagate_prefixed_error(error, (GError *)g_steal_pointer(&failure), "%s: ",
				                           lf_dfmod_get_name(mod));
				return -1;
			}
			data = (const gchar *)g_bytes_get_data(bytes, &n);
			if (!lf_wod_terrain_load_generators(self, data != NULL ? data : "", (gssize)n,
			                                    &failure)) {
				g_propagate_prefixed_error(error, (GError *)g_steal_pointer(&failure), "%s: ",
				                           lf_dfmod_get_name(mod));
				return -1;
			}
			read++;
			continue;
		}

		map = map_for_name(name);
		if (map < 0 || lf_dfmod_asset_get_kind(asset) != LF_DFMOD_ASSET_TEXTURE)
			continue;
		{
			guint width;
			guint height;

			bytes = lf_dfmod_decode_texture(mod, asset, &width, &height, &failure);
			if (bytes == NULL ||
			    !lf_wod_terrain_set_map(self, (LfWodTerrainMap)map, width, height, bytes, &failure)) {
				g_propagate_prefixed_error(error, (GError *)g_steal_pointer(&failure), "%s: ",
				                           lf_dfmod_get_name(mod));
				return -1;
			}
		}
		read++;
	}
	return read;
}

LfWodTerrain *
lf_wod_terrain_get_for_vfs(LfVfs *vfs)
{
	g_autoptr(GPtrArray) sources = NULL;
	g_autoptr(LfWodTerrain) terrain = NULL;
	LfWodTerrain *cached;
	gint64 start;
	guint overlays;
	guint read;
	guint i;

	g_return_val_if_fail(LF_IS_VFS(vfs), NULL);

	/* cached until a bundle is mounted or unmounted */
	overlays = lf_vfs_get_overlay_count(vfs);
	cached = (LfWodTerrain *)g_object_get_data(G_OBJECT(vfs), VFS_KEY);
	if (GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(vfs), VFS_OVERLAYS_KEY)) == overlays + 1)
		return cached != NULL && lf_wod_terrain_is_complete(cached) ? cached : NULL;

	start = g_get_monotonic_time();
	terrain = lf_wod_terrain_new();
	sources = lf_vfs_get_sources(vfs);
	read = 0;
	/* the bundle that wins is listed first: read it last */
	for (i = sources->len; i > 0; i--) {
		g_autoptr(GError) error = NULL;
		GObject *source;
		gint n;

		source = (GObject *)g_ptr_array_index(sources, i - 1);
		if (!LF_IS_DFMOD(source))
			continue;
		n = lf_wod_terrain_load_dfmod(terrain, LF_DFMOD(source), &error);
		if (n < 0) {
			g_message("wod-terrain: %s; the classic terrain stays", error->message);
			g_clear_object(&terrain);
			break;
		}
		read += (guint)n;
	}
	if (terrain != NULL && read > 0 && !lf_wod_terrain_is_complete(terrain)) {
		g_message("wod-terrain: the mounted bundles hold %u terrain asset(s) but not the "
		          "generators and the slope map it needs; the classic terrain stays", read);
		g_clear_object(&terrain);
	}
	if (terrain != NULL && read > 0) {
		g_autoptr(GString) names = g_string_new(NULL);
		guint m;

		for (m = 0; m < LF_WOD_TERRAIN_MAP_COUNT; m++)
			if (terrain->maps[m] != NULL)
				g_string_append_printf(names, "%s%s", names->len > 0 ? ", " : "", MAP_NAMES[m]);
		g_message("wod-terrain: %u generator(s); maps %s%s; %.2f s",
		          lf_wod_terrain_get_generator_count(terrain), names->str,
		          terrain->maps[LF_WOD_TERRAIN_MAP_HEIGHT] != NULL && terrain->height_blank ?
		          " (the biome heightmap is blank: mountain weights are zero)" : "",
		          (gdouble)(g_get_monotonic_time() - start) / 1e6);
	}

	g_object_set_data_full(G_OBJECT(vfs), VFS_KEY,
	                       terrain != NULL && read > 0 ? g_object_ref(terrain) : NULL,
	                       g_object_unref);
	g_object_set_data(G_OBJECT(vfs), VFS_OVERLAYS_KEY, GUINT_TO_POINTER(overlays + 1));
	return terrain != NULL && read > 0 ? (LfWodTerrain *)g_object_get_data(G_OBJECT(vfs), VFS_KEY) : NULL;
}

/* ================================================================== */
/* The relief                                                           */

/*
 * road_distance:
 * The distance in samples from world sample position (wx, wy) to the
 * nearest road or track line of the 3 x 3 map pixels round (map_x,
 * map_y): the lines run from a pixel's middle to the edge or corner each
 * compass bit names, as the painter lays them, so the distance is the
 * same seen from either side of a pixel edge.  G_MAXFLOAT when none.
 */
typedef struct {
	gdouble x0;
	gdouble y0;
	gdouble x1;
	gdouble y1;
} Segment;

static guint
collect_segments(
	LfRoadNetwork *roads,
	gint           map_x,
	gint           map_y,
	Segment       *out,
	guint          max
){
	static const gint DX[8] = { 0, 1, 1, 1, 0, -1, -1, -1 };
	static const gint DY[8] = { -1, -1, 0, 1, 1, 1, 0, -1 };
	static const guint8 BIT[8] = {
		LF_ROAD_DIR_N, LF_ROAD_DIR_NE, LF_ROAD_DIR_E, LF_ROAD_DIR_SE,
		LF_ROAD_DIR_S, LF_ROAD_DIR_SW, LF_ROAD_DIR_W, LF_ROAD_DIR_NW
	};
	guint n;
	gint px;
	gint py;

	n = 0;
	for (py = map_y - 1; py <= map_y + 1; py++) {
		for (px = map_x - 1; px <= map_x + 1; px++) {
			guint8 mask;
			gdouble cx;
			gdouble cy;
			guint d;

			if (px < 0 || px >= MAP_W || py < 0 || py >= MAP_H)
				continue;
			mask = (guint8)(lf_road_network_get_mask(roads, px, py, LF_ROAD_KIND_ROAD) |
			                lf_road_network_get_mask(roads, px, py, LF_ROAD_KIND_TRACK));
			if (mask == 0)
				continue;
			/* the pixel's middle in world samples (y north) */
			cx = (gdouble)px * 128.0 + 64.0;
			cy = (gdouble)(MAP_H - py) * 128.0 + 64.0;
			for (d = 0; d < 8 && n < max; d++) {
				if ((mask & BIT[d]) == 0)
					continue;
				out[n].x0 = cx;
				out[n].y0 = cy;
				out[n].x1 = cx + (gdouble)DX[d] * 64.0;
				out[n].y1 = cy - (gdouble)DY[d] * 64.0;
				n++;
			}
		}
	}
	return n;
}

static gdouble
segment_distance(
	const Segment *s,
	gdouble        x,
	gdouble        y
){
	gdouble vx;
	gdouble vy;
	gdouble t;
	gdouble dx;
	gdouble dy;

	vx = s->x1 - s->x0;
	vy = s->y1 - s->y0;
	t = ((x - s->x0) * vx + (y - s->y0) * vy) / (vx * vx + vy * vy);
	t = CLAMP(t, 0.0, 1.0);
	dx = x - (s->x0 + vx * t);
	dy = y - (s->y0 + vy * t);
	return sqrt(dx * dx + dy * dy);
}

/*
 * Masks:
 * The roads, rivers and bridges near one pixel.  The added noise is
 * held back along them; the base height is not.
 */
typedef struct {
	Segment        roads[72];
	guint          n_roads;
	Segment       *rivers;          /* MAX_RIVER_SEGMENTS, owned */
	guint          n_rivers;
	const LfWodBridge *bridges[MAX_BRIDGES];
	guint          n_bridges;
} Masks;

static void
gather_masks(
	LfRoadNetwork *roads,
	LfWodRivers   *rivers,
	gint           map_x,
	gint           map_y,
	Masks         *m
){
	memset(m, 0, sizeof(*m));
	if (roads != NULL)
		m->n_roads = collect_segments(roads, map_x, map_y, m->roads, G_N_ELEMENTS(m->roads));
	/* the network's rivers (smoothed, routed under the bridges) within
	 * the valley's reach, and the bridges standing in them */
	if (rivers != NULL) {
		m->rivers = g_new(Segment, MAX_RIVER_SEGMENTS);
		m->n_rivers = lf_wod_rivers_collect_segments(rivers, map_x, map_y,
		                                             (gdouble)(RIVER_CLEAR + RIVER_FADE),
		                                             (gdouble *)m->rivers, MAX_RIVER_SEGMENTS);
		m->n_bridges = lf_wod_rivers_collect_bridges(rivers, map_x, map_y, m->bridges, MAX_BRIDGES);
	}
}

/* the deriv map's blue channel as a 0 .. 1 land weight */
static gdouble
deriv_land(
	LfWodTerrain *self,
	gdouble       map_x,
	gdouble       map_y
){
	gdouble b;
	gdouble h;

	if (self->deriv_blue == NULL)
		return 0.0;
	b = (gdouble)sample_channel(self->deriv_blue, self->widths[LF_WOD_TERRAIN_MAP_DERIV],
	                            self->heights[LF_WOD_TERRAIN_MAP_DERIV], map_x, map_y);
	h = (b * 255.0 * DERIV_BYTE_SCALE - DERIV_OCEAN) / DERIV_RANGE;
	return CLAMP(h, 0.0, 1.0);
}

/* the biome heightmap's red, 0 when that map is blank or absent */
static gdouble
mountain_weight(
	LfWodTerrain *self,
	gdouble       map_x,
	gdouble       map_y
){
	if (self->height_blank || self->maps[LF_WOD_TERRAIN_MAP_HEIGHT] == NULL)
		return 0.0;
	return (gdouble)sample_channel(self->maps[LF_WOD_TERRAIN_MAP_HEIGHT],
	                               self->widths[LF_WOD_TERRAIN_MAP_HEIGHT],
	                               self->heights[LF_WOD_TERRAIN_MAP_HEIGHT], map_x, map_y);
}

/* lerp(99 m, 800 m, land) */
static gdouble
base_metres(
	gdouble land
){
	return BASE_MIN_M + (BASE_MAX_M - BASE_MIN_M) * land;
}

/* the noise image at the colorVar frequency: jordan's scale, 1 when
 * the image or the section is absent */
static gdouble
color_alpha(
	LfWodTerrain *self,
	gdouble       vx,
	gdouble       vy
){
	if (self->g_color == NULL || self->maps[LF_WOD_TERRAIN_MAP_NOISE] == NULL)
		return 1.0;
	return (gdouble)lf_wod_terrain_sample_map(self, LF_WOD_TERRAIN_MAP_NOISE,
	                                          vx * self->g_color->frequency,
	                                          vy * self->g_color->frequency);
}

/* saturate(1.3 - R).  An absent road map does not smooth. */
static gdouble
road_smooth(
	LfWodTerrain *self,
	gdouble       map_x,
	gdouble       map_y
){
	gdouble r;

	if (self->maps[LF_WOD_TERRAIN_MAP_ROAD] == NULL)
		return 1.0;
	r = (gdouble)sample_channel(self->maps[LF_WOD_TERRAIN_MAP_ROAD],
	                            self->widths[LF_WOD_TERRAIN_MAP_ROAD],
	                            self->heights[LF_WOD_TERRAIN_MAP_ROAD], map_x, map_y);
	return CLAMP(1.3 - r, 0.0, 1.0);
}

/*
 * apply_port:
 * Red pulls the height toward 105 m by the map's own weight (no second
 * radial falloff: the edge is the map's).  Green adds a tenth of the
 * pack's 5000 m range.  Blue, when set, is sea level on this engine's
 * ocean, and it wins over red and green.
 */
static gdouble
apply_port(
	LfWodTerrain *self,
	gdouble       map_x,
	gdouble       map_y,
	gdouble       metres,
	gdouble       ocean_m
){
	gdouble r;
	gdouble g;
	gdouble b;

	if (self->maps[LF_WOD_TERRAIN_MAP_PORT] == NULL || self->port_green == NULL ||
	    self->port_blue == NULL)
		return metres;
	r = (gdouble)sample_channel(self->maps[LF_WOD_TERRAIN_MAP_PORT],
	                            self->widths[LF_WOD_TERRAIN_MAP_PORT],
	                            self->heights[LF_WOD_TERRAIN_MAP_PORT], map_x, map_y);
	g = (gdouble)sample_channel(self->port_green, self->widths[LF_WOD_TERRAIN_MAP_PORT],
	                            self->heights[LF_WOD_TERRAIN_MAP_PORT], map_x, map_y);
	b = (gdouble)sample_channel(self->port_blue, self->widths[LF_WOD_TERRAIN_MAP_PORT],
	                            self->heights[LF_WOD_TERRAIN_MAP_PORT], map_x, map_y);
	if (b > 0.0)
		return ocean_m;
	metres = metres * (1.0 - r) + PORT_LEVEL_M * r;
	metres += PORT_RANGE_M * PORT_GREEN_GAIN * g;
	return metres;
}

/* blue, when set, is sea level on the finished sample: the classic mix
 * and the location pad must not lift it back up */
static gboolean
port_forces_sea(
	LfWodTerrain *self,
	gdouble       map_x,
	gdouble       map_y
){
	if (self->port_blue == NULL)
		return FALSE;
	return sample_channel(self->port_blue, self->widths[LF_WOD_TERRAIN_MAP_PORT],
	                      self->heights[LF_WOD_TERRAIN_MAP_PORT], map_x, map_y) > 0.0f;
}

/* one location's footprint in world vertices (y grows north) and the
 * pad it flattens to */
typedef struct {
	gdouble x0;
	gdouble y0;
	gdouble x1;
	gdouble y1;
	gdouble pad_m;
	gint    map_x;
	gint    map_y;
} LocPad;

/* the window can hold more locations than the pad list.  Keep the ones
 * closest to this pixel, so the town under the sample is not dropped
 * for one at the edge of the search */
static void
keep_pad(
	LocPad       *out,
	guint        *n,
	guint         max_out,
	gint          here_x,
	gint          here_y,
	const LocPad *pad
){
	guint worst;
	gint worst_d;
	guint k;
	gint dist;

	dist = MAX(ABS(pad->map_x - here_x), ABS(pad->map_y - here_y));
	if (*n < max_out) {
		out[*n] = *pad;
		(*n)++;
		return;
	}
	worst = 0;
	worst_d = -1;
	for (k = 0; k < *n; k++) {
		gint d;

		d = MAX(ABS(out[k].map_x - here_x), ABS(out[k].map_y - here_y));
		if (d > worst_d) {
			worst_d = d;
			worst = k;
		}
	}
	if (dist < worst_d)
		out[worst] = *pad;
}

static gdouble
rect_distance(
	const LocPad *pad,
	gdouble       x,
	gdouble       y
){
	gdouble dx;
	gdouble dy;

	dx = 0.0;
	dy = 0.0;
	if (x < pad->x0)
		dx = pad->x0 - x;
	else if (x > pad->x1)
		dx = x - pad->x1;
	if (y < pad->y0)
		dy = pad->y0 - y;
	else if (y > pad->y1)
		dy = y - pad->y1;
	return sqrt(dx * dx + dy * dy);
}

/* locations within LOC_SEARCH map pixels, by walking the regions the
 * politic map names in that window (one pass each, not a scan of every
 * region per pixel) */
static guint
collect_pads(
	LfWodTerrain *self,
	LfMapsFile   *maps,
	gint          map_x,
	gint          map_y,
	gdouble       ocean_m,
	LocPad       *out,
	guint         max_out
){
	gint regions[MAX_REGIONS];
	guint n_regions;
	guint n;
	gint dy;
	gint dx;
	guint r;

	n_regions = 0;
	n = 0;
	for (dy = -LOC_SEARCH; dy <= LOC_SEARCH; dy++) {
		for (dx = -LOC_SEARCH; dx <= LOC_SEARCH; dx++) {
			gint region;
			guint k;
			gboolean seen;

			region = lf_maps_file_get_region_for_map_pixel(maps, map_x + dx, map_y + dy);
			if (region < 0)
				continue;
			seen = FALSE;
			for (k = 0; k < n_regions; k++)
				if (regions[k] == region)
					seen = TRUE;
			if (seen || n_regions >= MAX_REGIONS)
				continue;
			regions[n_regions++] = region;
		}
	}

	for (r = 0; r < n_regions; r++) {
		g_autoptr(LfRegion) region = NULL;
		const LfLocationSummary *summaries;
		guint n_locations;
		guint i;

		region = lf_maps_file_get_region(maps, (guint)regions[r], NULL);
		if (region == NULL)
			continue;
		summaries = lf_region_get_locations(region, &n_locations);
		for (i = 0; i < n_locations; i++) {
			g_autoptr(LfLocation) location = NULL;
			LocPad pad;
			gint lx;
			gint ly;
			guint blocks_w;
			guint blocks_h;
			gdouble tiles_w;
			gdouble tiles_h;
			gdouble land;

			lx = summaries[i].map_pixel_x;
			ly = summaries[i].map_pixel_y;
			if (ABS(lx - map_x) > LOC_SEARCH || ABS(ly - map_y) > LOC_SEARCH)
				continue;
			location = lf_maps_file_get_location(maps, (guint)regions[r], i, NULL);
			if (location == NULL)
				continue;
			blocks_w = lf_location_get_width(location);
			blocks_h = lf_location_get_height(location);
			if (blocks_w == 0 || blocks_h == 0)
				continue;
			tiles_w = (gdouble)blocks_w * (gdouble)LF_RMB_TILES_PER_BLOCK;
			tiles_h = (gdouble)blocks_h * (gdouble)LF_RMB_TILES_PER_BLOCK;
			/* centred in the location's map pixel; y = 0 of a pixel is
			 * its south edge, and world y grows north */
			pad.x0 = (gdouble)lx * 128.0 + (128.0 - tiles_w) / 2.0;
			pad.y0 = (gdouble)(MAP_H - ly) * 128.0 + (128.0 - tiles_h) / 2.0;
			pad.x1 = pad.x0 + tiles_w;
			pad.y1 = pad.y0 + tiles_h;
			pad.map_x = lx;
			pad.map_y = ly;
			land = deriv_land(self, (gdouble)lx + 0.5, (gdouble)ly + 0.5);
			pad.pad_m = apply_port(self, (gdouble)lx + 0.5, (gdouble)ly + 0.5,
			                       base_metres(land), ocean_m);
			keep_pad(out, &n, max_out, map_x, map_y, &pad);
		}
	}
	return n;
}

/* distance outside the strongest pad, after a Perlin wiggle, as a
 * 0 .. 1 flatten weight.  Only the inner half of the 64-vertex fade
 * flattens; the outer half is the transition. */
static gdouble
location_weight(
	const LocPad *pads,
	guint         n_pads,
	gdouble       vx,
	gdouble       vy,
	gdouble      *out_pad_m
){
	gdouble best;
	gdouble nse[3];
	const LocPad *winner;
	guint i;

	best = 0.0;
	winner = NULL;
	noised(vx * 0.07, vy * 0.07, 17u, nse);
	for (i = 0; i < n_pads; i++) {
		gdouble dist;
		gdouble fade;
		gdouble w;
		gboolean take;

		dist = rect_distance(&pads[i], vx, vy) + nse[0] * LOC_WIGGLE_VERTS;
		if (dist < 0.0)
			dist = 0.0;
		fade = 1.0 - smooth01(dist / LOC_FADE_VERTS);
		w = CLAMP((fade - 0.5) / 0.5, 0.0, 1.0);
		/* two towns the same distance out (a vertex on the corner
		 * between them): the list order depends on which pixel asked,
		 * so the tie goes to the southern one, then the western, and
		 * both sides of a shared vertex pick the same pad */
		take = w > best + 1e-12;
		if (!take && winner != NULL && fabs(w - best) <= 1e-12) {
			if (pads[i].map_y != winner->map_y)
				take = pads[i].map_y < winner->map_y;
			else if (pads[i].map_x != winner->map_x)
				take = pads[i].map_x < winner->map_x;
			else if (pads[i].y0 != winner->y0)
				take = pads[i].y0 < winner->y0;
			else
				take = pads[i].x0 < winner->x0;
		}
		if (take) {
			best = w;
			winner = &pads[i];
			*out_pad_m = pads[i].pad_m;
		}
	}
	return best;
}

/* the large terms on the coarse grid: jordanFolded * colorVar, and
 * perlinDune * land * (1 - mountain).  Positions are vertices. */
static gdouble
coarse_extra(
	LfWodTerrain *self,
	gdouble       vx,
	gdouble       vy,
	gdouble       map_x,
	gdouble       map_y
){
	gdouble extra;
	gdouble land;
	gdouble mountain;

	extra = 0.0;
	land = deriv_land(self, map_x, map_y);
	if (self->g_hills != NULL)
		extra += jordan(self->g_hills, self->g_hills->octaves, vx, vy, 53u) *
		         color_alpha(self, vx, vy) * self->g_hills->max_height;
	if (self->g_dune != NULL && land > 0.0) {
		mountain = mountain_weight(self, map_x, map_y);
		extra += (fbm(self->g_dune, self->g_dune->octaves, vx, vy, 71u) - 0.5) * 2.0 *
		         self->g_dune->max_height * land * (1.0 - mountain);
	}
	return extra;
}

/* 8 octaves of 6.5 m, signed, fading with the land weight.  The first
 * octave uses perlinBump's frequency. */
static gdouble
bump_extra(
	LfWodTerrain *self,
	gdouble       vx,
	gdouble       vy,
	gdouble       land
){
	LfWodGenerator b;

	if (self->g_bump == NULL || land <= 0.0)
		return 0.0;
	b = *self->g_bump;
	b.octaves = BUMP_OCTAVES;
	b.amplitude = 1.0;
	if (b.lacunarity <= 0.0)
		b.lacunarity = 2.0;
	if (b.persistence <= 0.0)
		b.persistence = 0.5;
	return (fbm(&b, BUMP_OCTAVES, vx, vy, 97u) - 0.5) * 2.0 * BUMP_METRES * land;
}

/* how far @metres is held back by generated roads, rivers and bridges */
static gdouble
hold_back(
	const Masks *m,
	gdouble      vx,
	gdouble      vy
){
	gdouble gate;
	gdouble nearest;
	guint k;

	gate = 1.0;
	if (m->n_roads > 0) {
		nearest = G_MAXDOUBLE;
		for (k = 0; k < m->n_roads; k++)
			nearest = MIN(nearest, segment_distance(&m->roads[k], vx, vy));
		gate *= smoothstep_d(ROAD_CLEAR, ROAD_CLEAR + ROAD_FADE, nearest);
	}
	if (m->n_rivers > 0) {
		nearest = G_MAXDOUBLE;
		for (k = 0; k < m->n_rivers; k++)
			nearest = MIN(nearest, segment_distance(&m->rivers[k], vx, vy));
		gate *= smoothstep_d(RIVER_CLEAR, RIVER_CLEAR + RIVER_FADE, nearest);
	}
	if (m->n_bridges > 0) {
		nearest = G_MAXDOUBLE;
		for (k = 0; k < m->n_bridges; k++)
			nearest = MIN(nearest, lf_wod_rivers_corridor_distance(m->bridges[k],
			                                                       lf_wod_rivers_all_parts(m->bridges[k]),
			                                                       vx, vy));
		gate *= smoothstep_d(BRIDGE_CLEAR, BRIDGE_CLEAR + BRIDGE_FADE, nearest);
	}
	return gate;
}

static gdouble
finish_height(
	gdouble metres,
	gdouble terrain_scale
){
	gdouble span;
	gdouble h;
	gdouble ocean;

	span = (gdouble)LF_TERRAIN_MAX_HEIGHT * (gdouble)MAX(terrain_scale, 0.01f);
	h = metres / span;
	ocean = (gdouble)LF_TERRAIN_OCEAN_ELEVATION / (gdouble)LF_TERRAIN_MAX_HEIGHT;
	if (h < ocean)
		h = ocean;
	/* peaks above 0.6 of the range round into the 1924 m cap */
	if (h > (gdouble)SOFT_TOP)
		h = (gdouble)SOFT_TOP + (1.0 - (gdouble)SOFT_TOP) *
		    tanh((h - (gdouble)SOFT_TOP) / (1.0 - (gdouble)SOFT_TOP));
	return CLAMP(h, 0.0, 1.0);
}

void
lf_wod_terrain_shape(
	LfWodTerrain  *self,
	LfMapsFile    *maps,
	LfRoadNetwork *roads,
	LfWodRivers   *rivers,
	gint           map_x,
	gint           map_y,
	gfloat         terrain_scale,
	const gfloat  *raw,
	gfloat        *heights
){
	g_autofree gfloat *coarse = NULL;
	LocPad pads[MAX_PADS];
	Masks masks;
	gdouble ocean_m;
	gdouble scale;
	guint n_pads;
	gint cx;
	gint cy;
	gint x;
	gint y;

	g_return_if_fail(LF_IS_WOD_TERRAIN(self));
	g_return_if_fail(lf_wod_terrain_is_complete(self));
	g_return_if_fail(LF_IS_MAPS_FILE(maps));
	g_return_if_fail(raw != NULL && heights != NULL);

	gather_masks(roads, rivers, map_x, map_y, &masks);
	scale = (gdouble)MAX(terrain_scale, 0.01f);
	ocean_m = (gdouble)LF_TERRAIN_OCEAN_ELEVATION * scale;
	n_pads = collect_pads(self, maps, map_x, map_y, ocean_m, pads, MAX_PADS);

	/* jordan and the dunes on every fourth vertex */
	coarse = g_new0(gfloat, (gsize)COARSE_DIM * COARSE_DIM);
	for (cy = 0; cy < COARSE_DIM; cy++) {
		for (cx = 0; cx < COARSE_DIM; cx++) {
			gint sx;
			gint sy;
			gdouble vx;
			gdouble vy;
			gdouble mx;
			gdouble my;

			sx = cx * COARSE_STEP;
			sy = cy * COARSE_STEP;
			vx = (gdouble)map_x * 128.0 + (gdouble)sx;
			vy = (gdouble)(MAP_H - map_y) * 128.0 + (gdouble)sy;
			mx = (gdouble)map_x + (gdouble)sx / 128.0;
			my = (gdouble)map_y + 1.0 - (gdouble)sy / 128.0;
			coarse[(gsize)cy * COARSE_DIM + cx] =
				(gfloat)coarse_extra(self, vx, vy, mx, my);
		}
	}

	for (y = 0; y < HDIM; y++) {
		for (x = 0; x < HDIM; x++) {
			gdouble vx;
			gdouble vy;
			gdouble mx;
			gdouble my;
			gdouble land;
			gdouble coast;
			gdouble blend;
			gdouble extra;
			gdouble published;
			gdouble classic_m;
			gdouble metres;
			gdouble pad_m;
			gdouble loc;
			gint x0;
			gint y0;
			gdouble fx;
			gdouble fy;
			gsize i;

			i = (gsize)y * HDIM + x;
			vx = (gdouble)map_x * 128.0 + (gdouble)x;
			vy = (gdouble)(MAP_H - map_y) * 128.0 + (gdouble)y;
			mx = (gdouble)map_x + (gdouble)x / 128.0;
			my = (gdouble)map_y + 1.0 - (gdouble)y / 128.0;
			land = deriv_land(self, mx, my);
			coast = smooth01(((gdouble)raw[i] - (gdouble)LF_TERRAIN_BEACH_ELEVATION) / COAST_FADE);
			/* sea and the beach stay the classic height: a zero land
			 * weight would otherwise sit at the 99 m floor, above the
			 * water */
			blend = land * coast;
			classic_m = (gdouble)raw[i] * scale;

			x0 = MIN(x / COARSE_STEP, COARSE_DIM - 2);
			y0 = MIN(y / COARSE_STEP, COARSE_DIM - 2);
			fx = (gdouble)(x - x0 * COARSE_STEP) / (gdouble)COARSE_STEP;
			fy = (gdouble)(y - y0 * COARSE_STEP) / (gdouble)COARSE_STEP;
#define C(a, b) ((gdouble)coarse[(gsize)(b) * COARSE_DIM + (gsize)(a)])
			extra = (C(x0, y0) * (1.0 - fx) + C(x0 + 1, y0) * fx) * (1.0 - fy) +
			        (C(x0, y0 + 1) * (1.0 - fx) + C(x0 + 1, y0 + 1) * fx) * fy;
#undef C
			extra += bump_extra(self, vx, vy, land);
			extra *= road_smooth(self, mx, my);
			extra *= hold_back(&masks, vx, vy);

			published = apply_port(self, mx, my, base_metres(land) + extra, ocean_m);
			metres = classic_m * (1.0 - blend) + published * blend;
			/* a location's pad, only where the sample has already left
			 * the classic shore.  pad_m is written when the weight is
			 * above zero; the zero keeps the compiler quiet */
			pad_m = 0.0;
			loc = 0.0;
			if (blend > 0.0 && n_pads > 0) {
				loc = location_weight(pads, n_pads, vx, vy, &pad_m);
				if (loc > 0.0)
					metres = metres * (1.0 - loc) + pad_m * loc;
			}
			/* a sea-level mark wins over the classic height and the pad */
			if (port_forces_sea(self, mx, my))
				metres = ocean_m;
			heights[i] = (gfloat)finish_height(metres, terrain_scale);
		}
	}
	g_free(masks.rivers);
}
