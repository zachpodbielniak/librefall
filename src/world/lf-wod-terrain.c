/*
 * lf-wod-terrain.c - World of Daggerfall - Terrain's generated relief
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Re-derived, not ported: World of Daggerfall - Terrain carries no
 * licence, so its C# and shaders were not read.  What is used here is
 * the pack's own data (the "interesting_terrains" ini and the raster
 * maps), the bundle's description and published algorithms:
 *
 * - gradient noise with analytic derivatives (Ken Perlin's improved
 *   noise interpolant; the derivative form as Inigo Quilez describes it
 *   in "value noise derivatives" / "gradient noise derivatives");
 * - Giliam de Carpentier's Swiss turbulence (ridged noise whose octaves
 *   are warped and damped by the summed derivatives) and Jordan
 *   turbulence (squared noise with separate warp and damping sums), from
 *   his "Scape" procedural terrain articles (2009);
 * - Inigo Quilez's derivative-damped fractal noise ("terrain" fbm in which
 *   each octave is divided by 1 + |sum of the derivatives|^2, which keeps
 *   slopes smooth and leaves sharp crests).
 *
 * How the ini's sections and the maps combine is ours, chosen from the
 * ini's comments and what the maps hold; docs/world/wod-terrain.org
 * gives the evidence for every choice.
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

/* metres between two heightmap samples (6.4): the generators' unit is the
 * metre, Daggerfall Unity's world unit */
#define SAMPLE_METRES  ((gdouble)LF_TERRAIN_SIZE / (gdouble)(HDIM - 1))

/* octaves above these frequencies (cycles per metre) are dropped: the
 * large generators keep features of 100 m and more (each octave of a
 * fractal sum adds as much slope as the one before, so the ini's 12 to 16
 * octaves would make every slope a cliff; the bumps give the small
 * detail), the bumps stop at the full grid's Nyquist */
#define COARSE_NYQUIST (0.01)
#define FULL_NYQUIST   (0.5 / SAMPLE_METRES)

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

/* the slope map's land values (mean about 0.17, mountains up to 0.96)
 * stretched to a 0 .. 1 steepness */
#define SLOPE_GAIN    (2.2f)

/* metres of relief per metre of an ini section's maxHeight at full
 * weight; the ini's heights (3131 m mountains, 5000 m faults) are
 * scaled into Daggerfall's 1924 m terrain (1539 units x scale 1.25) */
#define RELIEF_SCALE  (0.15f)

/* the normalized height above which peaks are compressed instead of
 * clipped flat */
#define SOFT_TOP      (0.6f)

struct _LfWodTerrain {
	GObject         parent_instance;
	GHashTable     *generators;   /* name -> LfWodGenerator */
	guint16        *maps[LF_WOD_TERRAIN_MAP_COUNT];   /* 0 .. 65535, smoothed */
	guint16        *port_green;   /* the port map's green channel */
	guint           widths[LF_WOD_TERRAIN_MAP_COUNT];
	guint           heights[LF_WOD_TERRAIN_MAP_COUNT];
	gboolean        height_blank; /* the base heightmap holds no data */

	/* resolved once complete (pointers into the table) */
	const LfWodGenerator *g_mountain;   /* swissFolded */
	const LfWodGenerator *g_hills;      /* jordanFolded */
	const LfWodGenerator *g_bump;       /* perlinBump */
	const LfWodGenerator *g_sharp;      /* iqMountain */
	const LfWodGenerator *g_faults;     /* swissFaults */
	const LfWodGenerator *g_dunes;      /* swissDune */
	const LfWodGenerator *g_mnt_var;    /* mntVar */
	const LfWodGenerator *g_color;      /* colorVar */
	const LfWodGenerator *g_mnt_base;   /* mountainBase */
	const LfWodGenerator *g_hill_base;  /* hillBase */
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

/* the octaves of @g that stay under @nyquist cycles per sample (at least 1) */
static gint
usable_octaves(
	const LfWodGenerator *g,
	gdouble               nyquist
){
	gdouble f;
	gint n;

	f = g->frequency;
	for (n = 0; n < g->octaves; n++) {
		if (n > 0 && f > nyquist)
			break;
		f *= g->lacunarity;
	}
	return MAX(n, 1);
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
 * perlin* sections and the masks).  Positions are in samples; the
 * section's offset moves the noise space.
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
 * swiss:
 * de Carpentier's Swiss turbulence: each octave adds ridge_offset - |n|
 * (folded, ridged noise) at a position warped by the derivatives summed
 * so far, and the next octave's amplitude is damped by the sum reached
 * (so valleys stay smooth and crests get the detail).  Normalised to
 * about 0 .. 1.
 */
static gdouble
swiss(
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
	gdouble dx;
	gdouble dy;
	gdouble ridge;
	gint i;

	ridge = g->ridge_offset != 0.0 ? g->ridge_offset : 1.0;
	f = g->frequency;
	a = g->amplitude;
	sum = 0.0;
	dx = 0.0;
	dy = 0.0;
	for (i = 0; i < octaves; i++) {
		noised((x + g->warp * dx) * f + g->offset[0], (y + g->warp * dy) * f + g->offset[1],
		       seed + (guint32)i, n);
		sum += a * (ridge - fabs(n[0]));
		dx += a * n[1] * -n[0];
		dy += a * n[2] * -n[0];
		f *= g->lacunarity;
		a *= g->persistence * CLAMP(sum, 0.0, 1.0);
	}
	return CLAMP(sum / (ridge * amplitude_sum(g, octaves, g->persistence, g->persistence)), 0.0, 1.0);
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
	/* the warp is in samples, like the position; the noise space is the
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

/*
 * eroded:
 * Quilez's derivative-damped fractal noise: each octave is divided by
 * 1 + |derivative sum|^2 and the domain turns between octaves (the
 * rotation (0.8, -0.6; 0.6, 0.8)), so slopes stay smooth and crests
 * stay sharp; the section's warp displaces by the derivative sum.
 * Normalised to about 0 .. 1.
 */
static gdouble
eroded(
	const LfWodGenerator *g,
	gint                  octaves,
	gdouble               x,
	gdouble               y,
	guint32               seed
){
	gdouble n[3];
	gdouble px;
	gdouble py;
	gdouble a;
	gdouble sum;
	gdouble dx;
	gdouble dy;
	gint i;

	px = x * g->frequency + g->offset[0];
	py = y * g->frequency + g->offset[1];
	a = g->amplitude;
	sum = 0.0;
	dx = 0.0;
	dy = 0.0;
	for (i = 0; i < octaves; i++) {
		gdouble qx;

		noised(px + g->warp * dx * 0.1, py + g->warp * dy * 0.1, seed + (guint32)i, n);
		dx += n[1];
		dy += n[2];
		sum += a * n[0] / (1.0 + dx * dx + dy * dy);
		a *= g->persistence;
		qx = (0.8 * px - 0.6 * py) * g->lacunarity;
		py = (0.6 * px + 0.8 * py) * g->lacunarity;
		px = qx;
	}
	return CLAMP(0.5 + sum / amplitude_sum(g, octaves, g->persistence, g->persistence), 0.0, 1.0);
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
/* Climate weights                                                      */

/*
 * ClimateWeights:
 * What each climate asks of the generators (our reading of the ini's
 * comments: mountains for montane regions, hills for woodland hills,
 * dunes for deserts, a gentler relief for the swamps).
 */
typedef struct {
	gfloat mountain;   /* swissFolded / swissFaults */
	gfloat hills;      /* jordanFolded */
	gfloat dunes;      /* swissDune */
	gfloat damp;       /* overall relief factor */
} ClimateWeights;

static void
climate_weights(
	gint            climate,
	ClimateWeights *w
){
	w->mountain = 0.0f;
	w->hills = 0.0f;
	w->dunes = 0.0f;
	w->damp = 1.0f;
	switch (climate) {
	case LF_CLIMATE_MOUNTAIN:
		w->mountain = 1.0f;
		w->hills = 0.3f;
		break;
	case LF_CLIMATE_MOUNTAIN_WOODS:
		w->mountain = 0.65f;
		w->hills = 0.6f;
		break;
	case LF_CLIMATE_WOODLANDS:
	case LF_CLIMATE_HAUNTED_WOODLANDS:
		w->hills = 0.7f;
		break;
	case LF_CLIMATE_RAINFOREST:
		w->hills = 0.5f;
		break;
	case LF_CLIMATE_SUBTROPICAL:
		w->hills = 0.35f;
		w->dunes = 0.4f;
		break;
	case LF_CLIMATE_DESERT:
	case LF_CLIMATE_DESERT2:
		w->hills = 0.15f;
		w->dunes = 1.0f;
		break;
	case LF_CLIMATE_SWAMP:
		w->hills = 0.15f;
		w->damp = 0.35f;
		break;
	case LF_CLIMATE_OCEAN:
	default:
		w->damp = climate == LF_CLIMATE_OCEAN ? 0.0f : 1.0f;
		if (climate != LF_CLIMATE_OCEAN)
			w->hills = 0.5f;
		break;
	}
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
	g_free(self->port_green);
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
	self->g_sharp = (const LfWodGenerator *)g_hash_table_lookup(self->generators, "iqMountain");
	self->g_faults = (const LfWodGenerator *)g_hash_table_lookup(self->generators, "swissFaults");
	self->g_dunes = (const LfWodGenerator *)g_hash_table_lookup(self->generators, "swissDune");
	self->g_mnt_var = (const LfWodGenerator *)g_hash_table_lookup(self->generators, "mntVar");
	self->g_color = (const LfWodGenerator *)g_hash_table_lookup(self->generators, "colorVar");
	self->g_mnt_base = (const LfWodGenerator *)g_hash_table_lookup(self->generators, "mountainBase");
	self->g_hill_base = (const LfWodGenerator *)g_hash_table_lookup(self->generators, "hillBase");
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
	green = map == LF_WOD_TERRAIN_MAP_PORT ? channel_new(data, 1, width, height, TRUE) : NULL;
	g_free(self->maps[map]);
	self->maps[map] = red;
	self->widths[map] = width;
	self->heights[map] = height;
	if (map == LF_WOD_TERRAIN_MAP_PORT) {
		g_free(self->port_green);
		self->port_green = green;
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
		          " (the base heightmap is blank: the classic heights are the base)" : "",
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
 * The per-pixel inputs of the relief, gathered once: the climate
 * weights of the 3 x 3 pixels (for the bilinear blend between pixel
 * centres), the road lines, the river lines and the bridges near.
 */
typedef struct {
	ClimateWeights climate[3][3];   /* [y - map_y + 1][x - map_x + 1] */
	Segment        roads[72];
	guint          n_roads;
	Segment       *rivers;          /* MAX_RIVER_SEGMENTS, owned */
	guint          n_rivers;
	const LfWodBridge *bridges[MAX_BRIDGES];
	guint          n_bridges;
	gboolean       any_mountain;
	gboolean       any_dunes;
	gboolean       any_land;
} Masks;

static void
gather_masks(
	LfMapsFile    *maps,
	LfRoadNetwork *roads,
	LfWodRivers   *rivers,
	gint           map_x,
	gint           map_y,
	Masks         *m
){
	gint dx;
	gint dy;

	memset(m, 0, sizeof(*m));
	for (dy = -1; dy <= 1; dy++) {
		for (dx = -1; dx <= 1; dx++) {
			gint climate;
			ClimateWeights *w;

			climate = lf_maps_file_get_climate_index(maps, CLAMP(map_x + dx, 0, MAP_W - 1),
			                                         CLAMP(map_y + dy, 0, MAP_H - 1));
			w = &m->climate[dy + 1][dx + 1];
			climate_weights(climate, w);
			if (w->mountain > 0.0f)
				m->any_mountain = TRUE;
			if (w->dunes > 0.0f)
				m->any_dunes = TRUE;
			if (w->damp > 0.0f)
				m->any_land = TRUE;
		}
	}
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

/* the climate weights at a continuous map position, bilinear between the
 * centres of the surrounding pixels (world-continuous) */
static void
blend_climate(
	const Masks    *m,
	gint            map_x,
	gint            map_y,
	gdouble         mx,
	gdouble         my,
	ClimateWeights *out
){
	const ClimateWeights *w00;
	const ClimateWeights *w10;
	const ClimateWeights *w01;
	const ClimateWeights *w11;
	gdouble cx;
	gdouble cy;
	gdouble fx;
	gdouble fy;
	gint ix;
	gint iy;

	cx = mx - 0.5;
	cy = my - 0.5;
	ix = (gint)floor(cx);
	iy = (gint)floor(cy);
	fx = cx - (gdouble)ix;
	fy = cy - (gdouble)iy;
	ix = CLAMP(ix - map_x + 1, 0, 1);
	iy = CLAMP(iy - map_y + 1, 0, 1);
	w00 = &m->climate[iy][ix];
	w10 = &m->climate[iy][ix + 1];
	w01 = &m->climate[iy + 1][ix];
	w11 = &m->climate[iy + 1][ix + 1];
#define BL(f) ((gfloat)((w00->f * (1.0 - fx) + w10->f * fx) * (1.0 - fy) + \
                        (w01->f * (1.0 - fx) + w11->f * fx) * fy))
	out->mountain = BL(mountain);
	out->hills = BL(hills);
	out->dunes = BL(dunes);
	out->damp = BL(damp);
#undef BL
}

/*
 * large_relief:
 * The relief of the large generators at one world sample position, in
 * metres, before the gates (coast, roads, ports) are applied:
 *
 * - mountains: swissFolded where the climate is montane, alternating
 *   with the cliffs and canyons of swissFaults where the mntVar mask is
 *   high ("Mask used to alternate between mountains and cliffs");
 * - hills: jordanFolded where the climate is wooded or hilly, plus where
 *   hillBase is high ("Add occasional hills to non-woodland hills
 *   regions");
 * - occasional mountains: iqMountain where mountainBase is high outside
 *   the montane climates ("Add occasional mountains to non-montane
 *   regions", "Occasional sharp hills");
 * - dunes: swissDune in the deserts ("Dunes for deserts").
 *
 * Each is weighted by the steepness the slope map gives the place, so
 * the relief follows the pack's own relief and its roads (dark in the
 * slope map) stay level.
 */
static gdouble
large_relief(
	LfWodTerrain         *self,
	const Masks          *m,
	const ClimateWeights *w,
	gfloat                slope,
	gfloat                feature,
	gdouble               wx,
	gdouble               wy,
	const gint           *octaves
){
	gdouble relief;
	gdouble steep;

	relief = 0.0;
	steep = (gdouble)slope;

	/* mountains and cliffs */
	if (m->any_mountain && w->mountain > 0.0f) {
		gdouble mnt;
		gdouble weight;

		/* squared: narrow crests over wide valleys, not a maze of ridges */
		mnt = swiss(self->g_mountain, octaves[0], wx, wy, 11u);
		mnt = mnt * mnt * mnt;
		if (self->g_faults != NULL && self->g_mnt_var != NULL) {
			gdouble sel;

			sel = smoothstep_d(0.5, 0.7, fbm(self->g_mnt_var, octaves[1], wx, wy, 23u));
			if (sel > 0.0) {
				gdouble faults;

				faults = swiss(self->g_faults, octaves[2], wx, wy, 31u);
				mnt = mnt * (1.0 - sel) + (mnt * 0.7 + faults * faults * faults * 0.3) * sel;
			}
		}
		weight = (gdouble)w->mountain * (0.3 + 0.7 * steep);
		/* massifs and passes: the broad mountainBase noise (10 km) lifts
		 * some stretches of a range and lowers others, so the crests do
		 * not run at one height everywhere */
		if (self->g_mnt_base != NULL)
			weight *= 0.3 + 0.7 * smoothstep_d(0.3, 0.7, fbm(self->g_mnt_base, octaves[5], wx, wy, 13u));
		relief += mnt * self->g_mountain->max_height * weight;
	}

	/* hills, and occasional hills elsewhere */
	{
		gdouble hill_weight;

		hill_weight = (gdouble)w->hills;
		if (self->g_hill_base != NULL && w->damp > 0.0f)
			hill_weight = MAX(hill_weight, 0.6 * smoothstep_d(0.55, 0.75,
			                  fbm(self->g_hill_base, octaves[3], wx, wy, 41u)));
		if (hill_weight > 0.0) {
			gdouble hills;
			gdouble variation;

			hills = jordan(self->g_hills, octaves[4], wx, wy, 53u);
			variation = 1.0;
			if (self->g_color != NULL && self->maps[LF_WOD_TERRAIN_MAP_NOISE] != NULL) {
				/* "colorVar": the tiling noise image, read at its frequency */
				variation = 0.7 + 0.6 * (gdouble)lf_wod_terrain_sample_map(self,
				                  LF_WOD_TERRAIN_MAP_NOISE,
				                  wx * self->g_color->frequency * 128.0,
				                  wy * self->g_color->frequency * 128.0);
			}
			relief += hills * self->g_hills->max_height * hill_weight * (0.25 + 0.75 * steep) *
			          variation;
		}
	}

	/* sharp hills and mountains: where the road map is dark (its spots
	 * and the Wrothgarian area), and occasionally outside the montane
	 * climates where mountainBase is high */
	if (self->g_sharp != NULL && w->damp > 0.0f) {
		gdouble base;

		base = (gdouble)feature;
		if (self->g_mnt_base != NULL && w->mountain < 1.0f)
			base = MAX(base, smoothstep_d(0.6, 0.8, fbm(self->g_mnt_base, octaves[5], wx, wy, 61u)) *
			                 (1.0 - (gdouble)w->mountain));
		if (base > 0.0) {
			gdouble sharp;

			sharp = eroded(self->g_sharp, octaves[6], wx, wy, 67u);
			sharp = smoothstep_d(0.4, 1.0, sharp);
			relief += sharp * self->g_sharp->max_height * 0.35 * base;
		}
	}

	/* dunes */
	if (m->any_dunes && w->dunes > 0.0f && self->g_dunes != NULL)
		relief += swiss(self->g_dunes, octaves[7], wx, wy, 71u) * self->g_dunes->max_height *
		          (gdouble)w->dunes;

	return relief * (gdouble)w->damp;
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
	Masks masks;
	gint octaves[8];
	gint bump_octaves;
	gdouble bump_metres;
	gdouble units;
	gint cx;
	gint cy;
	gint x;
	gint y;

	g_return_if_fail(LF_IS_WOD_TERRAIN(self));
	g_return_if_fail(lf_wod_terrain_is_complete(self));
	g_return_if_fail(LF_IS_MAPS_FILE(maps));
	g_return_if_fail(raw != NULL && heights != NULL);

	gather_masks(maps, roads, rivers, map_x, map_y, &masks);
	/* metres to height units (normalized * LF_TERRAIN_MAX_HEIGHT) */
	units = (gdouble)RELIEF_SCALE / (gdouble)MAX(terrain_scale, 0.01f);

	octaves[0] = usable_octaves(self->g_mountain, COARSE_NYQUIST);
	octaves[1] = self->g_mnt_var != NULL ? usable_octaves(self->g_mnt_var, COARSE_NYQUIST) : 1;
	octaves[2] = self->g_faults != NULL ? usable_octaves(self->g_faults, COARSE_NYQUIST) : 1;
	octaves[3] = self->g_hill_base != NULL ? usable_octaves(self->g_hill_base, COARSE_NYQUIST) : 1;
	octaves[4] = usable_octaves(self->g_hills, COARSE_NYQUIST);
	octaves[5] = self->g_mnt_base != NULL ? usable_octaves(self->g_mnt_base, COARSE_NYQUIST) : 1;
	octaves[6] = self->g_sharp != NULL ? usable_octaves(self->g_sharp, COARSE_NYQUIST) : 1;
	octaves[7] = self->g_dunes != NULL ? usable_octaves(self->g_dunes, COARSE_NYQUIST) : 1;
	bump_octaves = usable_octaves(self->g_bump, FULL_NYQUIST);
	/* bumps finer than the grid alias into a moire: their first octave
	 * is slowed to 80 % of the grid's Nyquist (the ini's 12.5 m bumps
	 * become 16 m ones) */
	bump_metres = SAMPLE_METRES;
	if (self->g_bump->frequency > FULL_NYQUIST * 0.8)
		bump_metres *= FULL_NYQUIST * 0.8 / self->g_bump->frequency;

	/* --- the large generators on the coarse grid, gated --- */
	coarse = g_new0(gfloat, (gsize)COARSE_DIM * COARSE_DIM);
	if (masks.any_land) {
		for (cy = 0; cy < COARSE_DIM; cy++) {
			for (cx = 0; cx < COARSE_DIM; cx++) {
				ClimateWeights w;
				gdouble wx;
				gdouble wy;
				gdouble mx;
				gdouble my;
				gdouble gate;
				gfloat slope;
				gfloat feature;
				gfloat r;
				gint sx;
				gint sy;

				sx = cx * COARSE_STEP;
				sy = cy * COARSE_STEP;
				/* the coast: no relief at sea or on the beach */
				r = raw[(gsize)sy * HDIM + sx];
				gate = smooth01(((gdouble)r - (gdouble)LF_TERRAIN_BEACH_ELEVATION) / COAST_FADE);
				if (gate <= 0.0)
					continue;

				/* world samples (the road and river lines) and metres (the noise) */
				wx = (gdouble)map_x * 128.0 + (gdouble)sx;
				wy = (gdouble)(MAP_H - map_y) * 128.0 + (gdouble)sy;
				mx = (gdouble)map_x + (gdouble)sx / 128.0;
				my = (gdouble)map_y + 1.0 - (gdouble)sy / 128.0;

				/* the port map keeps the harbours' coast */
				if (self->maps[LF_WOD_TERRAIN_MAP_PORT] != NULL) {
					gdouble port;
					gdouble green;

					port = (gdouble)sample_channel(self->maps[LF_WOD_TERRAIN_MAP_PORT],
					                               self->widths[LF_WOD_TERRAIN_MAP_PORT],
					                               self->heights[LF_WOD_TERRAIN_MAP_PORT], mx, my);
					green = (gdouble)sample_channel(self->port_green,
					                                self->widths[LF_WOD_TERRAIN_MAP_PORT],
					                                self->heights[LF_WOD_TERRAIN_MAP_PORT], mx, my);
					gate *= (1.0 - MIN(1.0, port * 255.0 / 215.0)) * (1.0 - green);
				}
				/* our roads and tracks stay level */
				if (masks.n_roads > 0) {
					gdouble nearest;
					guint k;

					nearest = G_MAXDOUBLE;
					for (k = 0; k < masks.n_roads; k++)
						nearest = MIN(nearest, segment_distance(&masks.roads[k], wx, wy));
					gate *= smoothstep_d(ROAD_CLEAR, ROAD_CLEAR + ROAD_FADE, nearest);
				}
				/* the climate map's rivers run in valleys */
				if (masks.n_rivers > 0) {
					gdouble nearest;
					guint k;

					nearest = G_MAXDOUBLE;
					for (k = 0; k < masks.n_rivers; k++)
						nearest = MIN(nearest, segment_distance(&masks.rivers[k], wx, wy));
					gate *= smoothstep_d(RIVER_CLEAR, RIVER_CLEAR + RIVER_FADE, nearest);
				}
				/* and so do World of Daggerfall's bridges over them */
				if (masks.n_bridges > 0) {
					gdouble nearest;
					guint k;

					nearest = G_MAXDOUBLE;
					for (k = 0; k < masks.n_bridges; k++)
						nearest = MIN(nearest, lf_wod_rivers_corridor_distance(masks.bridges[k],
						                                                       lf_wod_rivers_all_parts(masks.bridges[k]),
						                                                       wx, wy));
					gate *= smoothstep_d(BRIDGE_CLEAR, BRIDGE_CLEAR + BRIDGE_FADE, nearest);
				}
				if (gate <= 0.0)
					continue;

				slope = lf_wod_terrain_sample_map(self, LF_WOD_TERRAIN_MAP_DERIV, mx, my);
				slope = CLAMP(slope * SLOPE_GAIN, 0.0f, 1.0f);
				blend_climate(&masks, map_x, map_y, mx, my, &w);
				/* the road map's dark spots and areas raise features */
				feature = 1.0f - lf_wod_terrain_sample_map(self, LF_WOD_TERRAIN_MAP_ROAD, mx, my);
				coarse[(gsize)cy * COARSE_DIM + cx] =
					(gfloat)(large_relief(self, &masks, &w, slope, feature, wx * SAMPLE_METRES,
					                      wy * SAMPLE_METRES, octaves) * gate * units);
			}
		}
	}

	/* --- every sample: the interpolated relief, the bumps, the clamp --- */
	for (y = 0; y < HDIM; y++) {
		for (x = 0; x < HDIM; x++) {
			gfloat r;
			gdouble h;
			gdouble relief;
			gdouble land;
			gint x0;
			gint y0;
			gdouble fx;
			gdouble fy;
			gsize i;

			i = (gsize)y * HDIM + x;
			r = raw[i];
			x0 = MIN(x / COARSE_STEP, COARSE_DIM - 2);
			y0 = MIN(y / COARSE_STEP, COARSE_DIM - 2);
			fx = (gdouble)(x - x0 * COARSE_STEP) / (gdouble)COARSE_STEP;
			fy = (gdouble)(y - y0 * COARSE_STEP) / (gdouble)COARSE_STEP;
#define C(a, b) ((gdouble)coarse[(gsize)(b) * COARSE_DIM + (gsize)(a)])
			relief = (C(x0, y0) * (1.0 - fx) + C(x0 + 1, y0) * fx) * (1.0 - fy) +
			         (C(x0, y0 + 1) * (1.0 - fx) + C(x0 + 1, y0 + 1) * fx) * fy;
#undef C
			/* "Flatness-preventing terrain bumps" on all the land */
			land = smooth01(((gdouble)r - (gdouble)LF_TERRAIN_BEACH_ELEVATION) / COAST_FADE);
			if (land > 0.0 && masks.any_land)
				relief += (fbm(self->g_bump, bump_octaves,
				               ((gdouble)map_x * 128.0 + (gdouble)x) * bump_metres,
				               ((gdouble)(MAP_H - map_y) * 128.0 + (gdouble)y) * bump_metres, 97u) - 0.5) *
				          2.0 * self->g_bump->max_height * land / (gdouble)MAX(terrain_scale, 0.01f);

			h = (gdouble)r + relief;
			if (h < (gdouble)LF_TERRAIN_OCEAN_ELEVATION)
				h = (gdouble)LF_TERRAIN_OCEAN_ELEVATION;
			h /= (gdouble)LF_TERRAIN_MAX_HEIGHT;
			/* peaks are compressed into the top instead of clipped flat */
			if (h > SOFT_TOP)
				h = SOFT_TOP + (1.0 - SOFT_TOP) * tanh((h - SOFT_TOP) / (1.0 - SOFT_TOP));
			heights[i] = (gfloat)CLAMP(h, 0.0, 1.0);
		}
	}
	g_free(masks.rivers);
}
