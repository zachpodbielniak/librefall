/*
 * test-wod-locations.c - World of Daggerfall's locations (headless)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Synthetic data only: location prefab documents and placement lists
 * written here in Location Loader's format, a bundle from
 * fixtures/lf-test-dfmod carrying them (and one Unity prefab), and the
 * synthetic overworld of fixtures/lf-test-world.  Covers every object
 * type of a prefab, the placement transform (map pixel and terrain
 * position, rotation, scale, sink), the flattening and nature clearance,
 * instantiation into a streamed pixel's scene and its release when the
 * pixel streams out, and malformed documents and rows (a GError or a
 * skipped row, never a crash).  See docs/world/wod-locations.org.
 */

#include <librefall.h>
#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-dfmod.h"
#include "fixtures/lf-test-world.h"
#include "fixtures/lf-test-blocks.h"
#include "world/lf-wod-locations-private.h"
#include "world/lf-terrain-rivers-private.h"

#include <math.h>
#include <string.h>

#define EPS (1e-3f)

/* ------------------------------------------------------------------ */
/* documents                                                          */
/* ------------------------------------------------------------------ */

/* one object of each type, two that are left out, an unknown element */
static const gchar EVERY_TYPE[] =
	"\xef\xbb\xbf<locationPrefab>\n"
	"\t<height>4</height>\n"
	"\t<width>6</width>\n"
	"\t<object><type>0</type><objectID>0</objectID><name>1000</name>"
	"<posX>1</posX><posY>0</posY><posZ>2</posZ><scaleX>1</scaleX><scaleY>1</scaleY><scaleZ>1</scaleZ>"
	"<rotW>2</rotW><rotX>0</rotX><rotY>0</rotY><rotZ>0</rotZ></object>\n"
	"\t<object><type>1</type><objectID>1</objectID><name>210.3</name>"
	"<posX>0</posX><posY>0</posY><posZ>0</posZ><scaleX>2</scaleX><scaleY>2</scaleY><scaleZ>2</scaleZ></object>\n"
	"\t<object><type>2</type><objectID>2</objectID><name>199.16</name><extraData>{\"EnemyId\":5,\"TeamOverride\":13}</extraData>"
	"<posX>3</posX><posY>0</posY><posZ>0</posZ><scaleX>1</scaleX><scaleY>1</scaleY><scaleZ>1</scaleZ></object>\n"
	"\t<object><type>3</type><objectID>3</objectID><name>WOD_Inner</name>"
	"<posX>0</posX><posY>0</posY><posZ>-3</posZ><scaleX>1</scaleX><scaleY>1</scaleY><scaleZ>1</scaleZ></object>\n"
	"\t<object><type>4</type><objectID>4</objectID><name>WOD_TestRock</name><extraData>{ \"meta\": { \"type\": \"iceberg\", \"target\": 2 } }</extraData>"
	"<posX>-2</posX><posY>0</posY><posZ>0</posZ><scaleX>1</scaleX><scaleY>1</scaleY><scaleZ>1</scaleZ>"
	"<rotW>0.7071068</rotW><rotX>0</rotX><rotY>0.7071068</rotY><rotZ>0</rotZ></object>\n"
	"\t<object><type>5</type><objectID>5</objectID><name>@BLOCK@</name>"
	"<posX>-51.2</posX><posY>0.1</posY><posZ>-51.2</posZ><scaleX>1</scaleX><scaleY>1</scaleY><scaleZ>1</scaleZ>"
	"<groundPlane>false</groundPlane></object>\n"
	"\t<object><objectID>6</objectID><name>1000</name></object>\n"
	"\t<object><type>1</type><objectID>7</objectID><name>not-a-flat</name></object>\n"
	"\t<object>\n\t</object>\n"
	"\t<editorNote>ignored</editorNote>\n"
	"</locationPrefab>\n";

static const gchar INNER[] =
	"<locationPrefab><height>1</height><width>1</width>"
	"<object><type>0</type><objectID>0</objectID><name>1000</name>"
	"<posX>0</posX><posY>1</posY><posZ>0</posZ><scaleX>1</scaleX><scaleY>1</scaleY><scaleZ>1</scaleZ></object>"
	"<object><type>2</type><objectID>1</objectID><name>199.19</name>"
	"<posX>0</posX><posY>0</posY><posZ>0</posZ><scaleX>1</scaleX><scaleY>1</scaleY><scaleZ>1</scaleZ></object>"
	"</locationPrefab>";

/* a rock cluster: one model, a 10 x 10 footprint */
static const gchar ROCKS[] =
	"<locationPrefab><height>10</height><width>10</width>"
	"<object><type>0</type><objectID>0</objectID><name>1000</name>"
	"<posX>0</posX><posY>0</posY><posZ>0</posZ><scaleX>1</scaleX><scaleY>1</scaleY><scaleZ>1</scaleZ></object>"
	"</locationPrefab>";

/* a prefab naming itself and one naming nothing that exists */
static const gchar LOOP[] =
	"<locationPrefab><height>1</height><width>1</width>"
	"<object><type>3</type><objectID>0</objectID><name>WOD_Loop</name>"
	"<posX>0</posX><posY>0</posY><posZ>0</posZ><scaleX>1</scaleX><scaleY>1</scaleY><scaleZ>1</scaleZ></object>"
	"<object><type>4</type><objectID>1</objectID><name>No_Such_Prefab</name>"
	"<posX>0</posX><posY>0</posY><posZ>0</posZ><scaleX>1</scaleX><scaleY>1</scaleY><scaleZ>1</scaleZ></object>"
	"<object><type>0</type><objectID>2</objectID><name>4242</name>"
	"<posX>0</posX><posY>0</posY><posZ>0</posZ><scaleX>1</scaleX><scaleY>1</scaleY><scaleZ>1</scaleZ></object>"
	"</locationPrefab>";

/* the two header layouts: Locations (no rotation) and Rocks (every column) */
static const gchar LOCATIONS_CSV[] =
	"name,type,prefab,worldX,worldY,terrainX,terrainY,locationID,gisX,gisY\r\n"
	"WOD_Camp,0,WOD_Every,50,50,64,64,1,50.5,-50.5\r\n"
	"WOD_Camp,0,WOD_Every,100,200,64,64,2,100.5,-200.5\r\n"
	"\r\n";

static const gchar ROCKS_CSV[] =
	"name,type,prefab,rotYaxis,worldX,worldY,terrainX,terrainY,region,gisX,gisY,climate,altitude,sink,scale\n"
	"Rocks,1,WOD_Rocks,90,50,50,20,30,Test,50.1,-50.7,4,5.0,0.5,2\n"
	"Rocks,1,WOD_Rocks,,51,50,128,0,Test,52,-51,,,,\n"
	"Rocks,1,WOD_Rocks,0,1000,50,20,30,Test,0,0,1,,0.5,1\n"
	"Rocks,1,WOD_Rocks,0,50,50,129,30,Test,0,0,1,,0.5,1\n"
	"Rocks,1,WOD_Rocks,0,50,50,20,30,Test,0,0,1,,0.5,-1\n"
	"Rocks,one,WOD_Rocks,0,50,50,20,30,Test,0,0,1,,0.5,1\n"
	"Rocks,1,,0,50,50,20,30,Test,0,0,1,,0.5,1\n"
	"Dock,2,WOD_Rocks,0,100,200,64,10,Test,0,0,1,,,\n"
	"Odd,7,WOD_Missing,0,52,50,64,64,Test,0,0,1,,,\n";

/* ------------------------------------------------------------------ */
/* parsing                                                            */
/* ------------------------------------------------------------------ */

static void
test_prefab_every_type(void)
{
	g_autoptr(LfWodLocations) index = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GString) xml = NULL;
	const LfWodObject *o;
	gint width;
	gint height;
	guint n;

	index = lf_wod_locations_new();
	xml = g_string_new(EVERY_TYPE);
	g_string_replace(xml, "@BLOCK@", "TESTBLOCK.RMB", 1);
	g_assert_true(lf_wod_locations_add_prefab(index, "WOD_Every", xml->str, -1, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_wod_locations_get_prefab_count(index), ==, 1);

	/* any case */
	o = lf_wod_locations_get_prefab(index, "wod_every", &width, &height, &n);
	g_assert_nonnull(o);
	g_assert_cmpint(width, ==, 6);
	g_assert_cmpint(height, ==, 4);
	/* three left out: no type, a bad flat name, an empty object */
	g_assert_cmpuint(n, ==, 6);
	g_assert_cmpuint(lf_wod_locations_get_skipped_object_count(index), ==, 3);

	g_assert_cmpint(o[0].kind, ==, LF_WOD_OBJECT_MODEL);
	g_assert_cmpint(o[0].record_a, ==, 1000);
	g_assert_cmpfloat_with_epsilon(o[0].position[2], 2.0f, EPS);
	/* a quaternion of length 2 is normalised */
	g_assert_cmpfloat_with_epsilon(o[0].rotation[3], 1.0f, EPS);

	g_assert_cmpint(o[1].kind, ==, LF_WOD_OBJECT_BILLBOARD);
	g_assert_cmpint(o[1].record_a, ==, 210);
	g_assert_cmpint(o[1].record_b, ==, 3);
	g_assert_cmpfloat_with_epsilon(o[1].scale[1], 2.0f, EPS);
	/* no rotation given: the identity */
	g_assert_cmpfloat_with_epsilon(o[1].rotation[3], 1.0f, EPS);

	g_assert_cmpint(o[2].kind, ==, LF_WOD_OBJECT_EDITOR);
	g_assert_cmpint(o[2].record_a, ==, 199);
	g_assert_cmpint(o[2].record_b, ==, 16);
	g_assert_cmpint(o[2].enemy_id, ==, 5);
	g_assert_cmpint(o[2].team, ==, 13);

	g_assert_cmpint(o[3].kind, ==, LF_WOD_OBJECT_LOCATION);
	g_assert_cmpstr(o[3].name, ==, "WOD_Inner");

	g_assert_cmpint(o[4].kind, ==, LF_WOD_OBJECT_PREFAB);
	g_assert_cmpstr(o[4].name, ==, "WOD_TestRock");
	/* extra data without an enemy leaves the defaults */
	g_assert_cmpint(o[4].enemy_id, ==, -1);
	g_assert_cmpfloat_with_epsilon(o[4].rotation[1], 0.7071068f, EPS);

	g_assert_cmpint(o[5].kind, ==, LF_WOD_OBJECT_BLOCK);
	g_assert_cmpstr(o[5].name, ==, "TESTBLOCK.RMB");
	g_assert_false(o[5].ground_plane);

	g_assert_cmpuint(lf_wod_locations_get_object_count(index, LF_WOD_OBJECT_MODEL), ==, 1);
	g_assert_cmpuint(lf_wod_locations_get_object_count(index, LF_WOD_OBJECT_BLOCK), ==, 1);
}

static void
test_prefab_malformed(void)
{
	static const gchar *const bad[] = {
		"",
		"not xml at all",
		"<locationPrefab><height>1</height><width>1</width>",            /* truncated */
		"<somethingElse><height>1</height><width>1</width></somethingElse>",
		"<locationPrefab><height>1</height></locationPrefab>",           /* no width */
		"<locationPrefab><height>x</height><width>1</width></locationPrefab>",
		"<locationPrefab><height>1</height><width>1</width><object></locationPrefab>",
		"<locationPrefab><height>1</height><width>-3</width></locationPrefab>"
	};
	g_autoptr(LfWodLocations) index = NULL;
	guint i;
	guint n;

	index = lf_wod_locations_new();
	for (i = 0; i < G_N_ELEMENTS(bad); i++) {
		g_autoptr(GError) error = NULL;

		g_assert_false(lf_wod_locations_add_prefab(index, "Bad", bad[i], -1, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
	/* nothing was kept */
	g_assert_cmpuint(lf_wod_locations_get_prefab_count(index), ==, 0);
	g_assert_null(lf_wod_locations_get_prefab(index, "Bad", NULL, NULL, &n));

	/* a bad number leaves only that object out */
	{
		g_autoptr(GError) error = NULL;

		g_assert_true(lf_wod_locations_add_prefab(index, "Half",
			"<locationPrefab><height>1</height><width>1</width>"
			"<object><type>0</type><name>1000</name><posX>abc</posX></object>"
			"<object><type>0</type><name>1000</name><posX>1e3</posX></object>"
			"<object><type>9</type><name>1000</name></object>"
			"<object><type>0</type><name>0</name></object>"
			"</locationPrefab>", -1, &error));
		g_assert_no_error(error);
		g_assert_nonnull(lf_wod_locations_get_prefab(index, "Half", NULL, NULL, &n));
		g_assert_cmpuint(n, ==, 1);
		g_assert_cmpuint(lf_wod_locations_get_skipped_object_count(index), ==, 3);
	}
}

static void
test_placements(void)
{
	g_autoptr(LfWodLocations) index = NULL;
	g_autoptr(GError) error = NULL;
	const LfWodPlacement *p;
	guint rows;
	guint n;

	index = lf_wod_locations_new();
	g_assert_true(lf_wod_locations_add_prefab(index, "WOD_Rocks", ROCKS, -1, &error));
	g_assert_true(lf_wod_locations_add_placements(index, "Test_Rocks.csv", ROCKS_CSV, -1, &rows, &error));
	g_assert_no_error(error);
	/* bad map pixel, terrain 129, negative scale, bad type, no prefab */
	g_assert_cmpuint(rows, ==, 4);
	g_assert_cmpuint(lf_wod_locations_get_skipped_count(index), ==, 5);
	g_assert_true(lf_wod_locations_add_placements(index, "Test_Locations.csv", LOCATIONS_CSV, -1, &rows,
	                                              &error));
	g_assert_cmpuint(rows, ==, 2);
	g_assert_cmpuint(lf_wod_locations_get_list_count(index), ==, 2);
	g_assert_cmpuint(lf_wod_locations_get_placement_count(index), ==, 6);
	g_assert_cmpuint(lf_wod_locations_get_pixel_count(index), ==, 4);
	/* WOD_Every and WOD_Missing are not loaded */
	g_assert_cmpuint(lf_wod_locations_get_unresolved_count(index), ==, 3);

	/* a pixel keeps its rows in list order: the rocks list came first */
	p = lf_wod_locations_get_placements(index, 50, 50, &n);
	g_assert_cmpuint(n, ==, 2);
	g_assert_cmpstr(p[0].prefab, ==, "WOD_Rocks");
	g_assert_cmpint(p[0].kind, ==, LF_WOD_PLACEMENT_OVERLAPPING);
	g_assert_cmpfloat_with_epsilon(p[0].rotation, 90.0f, EPS);
	g_assert_cmpfloat_with_epsilon(p[0].scale, 2.0f, EPS);
	g_assert_cmpfloat_with_epsilon(p[0].sink, 0.5f, EPS);
	g_assert_cmpfloat_with_epsilon(p[0].altitude, 5.0f, EPS);
	g_assert_cmpint(p[0].climate, ==, 4);
	g_assert_cmpstr(p[0].source, ==, "Test_Rocks.csv");
	g_assert_cmpstr(p[1].prefab, ==, "WOD_Every");
	g_assert_cmpint(p[1].kind, ==, LF_WOD_PLACEMENT_GROUND);
	g_assert_cmpfloat_with_epsilon(p[1].rotation, 0.0f, EPS);

	/* empty optional columns take their defaults; 128 is the pixel's edge */
	p = lf_wod_locations_get_placements(index, 51, 50, &n);
	g_assert_cmpuint(n, ==, 1);
	g_assert_cmpint(p[0].terrain_x, ==, 128);
	g_assert_cmpfloat_with_epsilon(p[0].scale, 1.0f, EPS);
	g_assert_cmpfloat_with_epsilon(p[0].sink, 0.0f, EPS);
	g_assert_true(isnan(p[0].altitude));
	g_assert_cmpint(p[0].climate, ==, -1);

	/* a type the data does not define is a ground location */
	p = lf_wod_locations_get_placements(index, 52, 50, &n);
	g_assert_cmpuint(n, ==, 1);
	g_assert_cmpint(p[0].csv_type, ==, 7);
	g_assert_cmpint(p[0].kind, ==, LF_WOD_PLACEMENT_GROUND);
	p = lf_wod_locations_get_placements(index, 100, 200, &n);
	g_assert_cmpuint(n, ==, 2);
	g_assert_cmpint(p[0].kind, ==, LF_WOD_PLACEMENT_PORT);

	g_assert_null(lf_wod_locations_get_placements(index, 49, 50, &n));
	g_assert_cmpuint(n, ==, 0);
	g_assert_null(lf_wod_locations_get_placements(index, -1, 9999, &n));
	g_assert_cmpuint(lf_wod_locations_get_all_placements(index, &n) != NULL, ==, TRUE);
	g_assert_cmpuint(n, ==, 6);
}

static void
test_placements_malformed(void)
{
	static const gchar *const bad[] = {
		"",
		"name,type,worldX,worldY,terrainX,terrainY\n",             /* no prefab column */
		"just some text\nwith lines\n"
	};
	g_autoptr(LfWodLocations) index = NULL;
	guint i;

	index = lf_wod_locations_new();
	for (i = 0; i < G_N_ELEMENTS(bad); i++) {
		g_autoptr(GError) error = NULL;

		g_assert_false(lf_wod_locations_add_placements(index, "Bad.csv", bad[i], -1, NULL, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
	g_assert_cmpuint(lf_wod_locations_get_placement_count(index), ==, 0);
	g_assert_cmpuint(lf_wod_locations_get_list_count(index), ==, 0);

	/* rows that are short, have quotes, or stray fields */
	{
		g_autoptr(GError) error = NULL;
		const LfWodPlacement *p;
		guint rows;
		guint n;

		g_assert_true(lf_wod_locations_add_placements(index, "Odd.csv",
			"name,type,prefab,worldX,worldY,terrainX,terrainY\n"
			"\"Camp, North\",0,\"WOD_Camp\",1,2,3,4,extra,fields\n"
			"Short,0,WOD_Camp,1\n"
			"Float,0.0,WOD_Camp,1.0,2,3,4\n", -1, &rows, &error));
		g_assert_no_error(error);
		g_assert_cmpuint(rows, ==, 2);
		g_assert_cmpuint(lf_wod_locations_get_skipped_count(index), ==, 1);
		p = lf_wod_locations_get_placements(index, 1, 2, &n);
		g_assert_cmpuint(n, ==, 2);
		g_assert_cmpstr(p[0].name, ==, "Camp, North");
	}
}

/* ------------------------------------------------------------------ */
/* the placement transform                                            */
/* ------------------------------------------------------------------ */

static void
test_placement_matrix(void)
{
	LfWodPlacement p;
	LfTransform unity;
	LfTransform engine;
	const gfloat x_axis[3] = { 1.0f, 0.0f, 0.0f };
	const gfloat origin[3] = { 0.0f, 0.0f, 0.0f };
	gfloat out[3];

	memset(&p, 0, sizeof(p));
	p.terrain_x = 10;
	p.terrain_y = 20;
	p.rotation = 90.0f;
	p.scale = 2.0f;
	p.sink = 0.5f;

	lf_wod_locations_placement_matrix(&p, 3.0f, &unity);
	/* the origin: the tile corner, the ground less the sink, Z north */
	lf_transform_apply(&unity, origin, out);
	g_assert_cmpfloat_with_epsilon(out[0], 10.0f * LF_TERRAIN_TILE_SIZE, EPS);
	g_assert_cmpfloat_with_epsilon(out[1], 2.5f, EPS);
	g_assert_cmpfloat_with_epsilon(out[2], 20.0f * LF_TERRAIN_TILE_SIZE, EPS);
	/* Quaternion.Euler(0, 90, 0) turns +X to -Z (Unity is left-handed),
	 * then the scale doubles it */
	lf_transform_apply(&unity, x_axis, out);
	g_assert_cmpfloat_with_epsilon(out[0], 10.0f * LF_TERRAIN_TILE_SIZE, EPS);
	g_assert_cmpfloat_with_epsilon(out[2], 20.0f * LF_TERRAIN_TILE_SIZE - 2.0f, EPS);

	/* in engine space north is -Z: the pixel frame's (x, y, -z) */
	lf_transform_from_unity(&unity, &engine);
	lf_transform_apply(&engine, origin, out);
	g_assert_cmpfloat_with_epsilon(out[0], 10.0f * LF_TERRAIN_TILE_SIZE, EPS);
	g_assert_cmpfloat_with_epsilon(out[2], -20.0f * LF_TERRAIN_TILE_SIZE, EPS);
	lf_transform_apply(&engine, x_axis, out);
	g_assert_cmpfloat_with_epsilon(out[2], -20.0f * LF_TERRAIN_TILE_SIZE + 2.0f, EPS);
}

/* ------------------------------------------------------------------ */
/* flattening and clearance                                           */
/* ------------------------------------------------------------------ */

#define HD (LF_TERRAIN_HEIGHTMAP_DIM)

static void
test_shape_terrain(void)
{
	g_autoptr(LfWodLocations) index = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gfloat *heights = NULL;
	g_autofree gfloat *before = NULL;
	g_autofree gfloat *river = NULL;
	LfTerrainRect classic;
	gdouble sum;
	guint count;
	gint x;
	gint y;

	index = lf_wod_locations_new();
	/* a 4 x 4 camp in the middle, one at the edge, rocks, one over a town */
	g_assert_true(lf_wod_locations_add_prefab(index, "Camp",
		"<locationPrefab><height>4</height><width>4</width></locationPrefab>", -1, &error));
	g_assert_true(lf_wod_locations_add_prefab(index, "Rocks", ROCKS, -1, &error));
	g_assert_true(lf_wod_locations_add_placements(index, "T.csv",
		"name,type,prefab,worldX,worldY,terrainX,terrainY\n"
		"a,0,Camp,5,5,64,64\n"
		"b,0,Camp,5,5,3,64\n"
		"c,1,Rocks,5,5,30,30\n"
		"d,0,Camp,6,5,64,64\n", -1, NULL, &error));
	g_assert_no_error(error);

	/* a slope rising east */
	heights = g_new(gfloat, HD * HD);
	for (y = 0; y < HD; y++)
		for (x = 0; x < HD; x++)
			heights[y * HD + x] = (gfloat)x / 1000.0f;
	before = (gfloat *)g_memdup2(heights, sizeof(gfloat) * HD * HD);
	/* a river level everywhere, above the ground */
	river = g_new(gfloat, HD * HD);
	for (x = 0; x < HD * HD; x++)
		river[x] = 1.0f;

	/* queried once (sorted) before the workers flatten */
	(void)lf_wod_locations_get_placement_count(index);
	g_assert_cmpuint(lf_wod_locations_flatten_ground(index, 5, 5, heights, NULL, river, NULL, NULL), ==, 1);

	/* inside the footprint (62 .. 66): the average of the samples there */
	sum = 0.0;
	count = 0;
	for (y = 62; y <= 66; y++)
		for (x = 62; x <= 66; x++) {
			sum += before[y * HD + x];
			count++;
		}
	for (y = 62; y <= 66; y++)
		for (x = 62; x <= 66; x++)
			g_assert_cmpfloat_with_epsilon(heights[y * HD + x], (gfloat)(sum / count), 1e-6f);
	/* past the band, untouched; inside it, between */
	g_assert_cmpfloat(heights[64 * HD + 70], ==, before[64 * HD + 70]);
	g_assert_cmpfloat(heights[64 * HD + 67], <, before[64 * HD + 67]);
	g_assert_cmpfloat(heights[64 * HD + 67], >, (gfloat)(sum / count));
	/* no river water on the flattened ground, kept elsewhere */
	g_assert_true(isnan(river[64 * HD + 64]));
	g_assert_true(isnan(river[64 * HD + 67]));
	g_assert_cmpfloat(river[64 * HD + 70], ==, 1.0f);
	/* the camp at the edge and the rocks: not flattened */
	g_assert_cmpfloat(heights[64 * HD + 3], ==, before[64 * HD + 3]);
	g_assert_cmpfloat(heights[30 * HD + 30], ==, before[30 * HD + 30]);
	for (y = 0; y < HD; y++) {
		g_assert_cmpfloat(heights[y * HD + 0], ==, before[y * HD + 0]);
		g_assert_cmpfloat(heights[y * HD + HD - 1], ==, before[y * HD + HD - 1]);
	}

	/* over a town's rectangle the camp is not built, so not flattened */
	memcpy(heights, before, sizeof(gfloat) * HD * HD);
	classic.x_min = 40.0f;
	classic.x_max = 63.0f;
	classic.y_min = 40.0f;
	classic.y_max = 88.0f;
	g_assert_cmpuint(lf_wod_locations_flatten_ground(index, 6, 5, heights, NULL, NULL, &classic, NULL), ==, 0);
	g_assert_cmpmem(heights, sizeof(gfloat) * HD * HD, before, sizeof(gfloat) * HD * HD);
	/* nowhere near: built */
	classic.x_max = 50.0f;
	g_assert_cmpuint(lf_wod_locations_flatten_ground(index, 6, 5, heights, before, NULL, &classic, NULL), ==, 1);
	/* the classic heights get the same target */
	g_assert_cmpfloat_with_epsilon(before[64 * HD + 64], heights[64 * HD + 64], 1e-6f);
	/* out of the map: nothing */
	g_assert_cmpuint(lf_wod_locations_flatten_ground(index, -1, 5, heights, NULL, NULL, NULL, NULL), ==, 0);
}

/* ------------------------------------------------------------------ */
/* a bundle carrying the data, and the streamed overworld             */
/* ------------------------------------------------------------------ */

#define MAX_ASSETS (24)

typedef struct {
	LfTestDfmodAsset a[MAX_ASSETS];
	guint            n;
	GPtrArray       *keep;    /* GBytes the assets point at */
} Bundle;

static guint
add(
	Bundle          *b,
	LfTestDfmodKind  kind,
	const gchar     *name
){
	g_assert_cmpuint(b->n, <, MAX_ASSETS);
	memset(&b->a[b->n], 0, sizeof(b->a[b->n]));
	b->a[b->n].kind = kind;
	b->a[b->n].name = name;
	return b->n++;
}

static void
add_text(
	Bundle      *b,
	const gchar *name,
	const gchar *container,
	const gchar *text
){
	GBytes *bytes;
	guint i;

	bytes = g_bytes_new(text, strlen(text));
	g_ptr_array_add(b->keep, bytes);
	i = add(b, LF_TEST_DFMOD_TEXT, name);
	b->a[i].container = container;
	b->a[i].data = bytes;
}

/* one 1 m square floor, two triangles, Unity winding */
static const gfloat QUAD_POS[] = {
	-0.5f, 0.0f, -0.5f,   0.5f, 0.0f, -0.5f,   0.5f, 0.0f, 0.5f,   -0.5f, 0.0f, 0.5f
};
static const guint32 QUAD_IDX[] = { 0, 3, 2,  0, 2, 1 };
static const guint QUAD_ONE[] = { 6 };

/* the prefab "WOD_TestRock": a GameObject drawing the quad in a colour */
static void
add_rock_prefab(Bundle *b)
{
	guint go;
	guint t;
	guint mesh;
	guint mat;
	guint f;
	guint r;

	go = add(b, LF_TEST_DFMOD_GAME_OBJECT, "WOD_TestRock");
	t = add(b, LF_TEST_DFMOD_TRANSFORM, "");
	b->a[go].refs[b->a[go].n_refs++] = LF_TEST_DFMOD_REF(t);
	b->a[go].container = "assets/game/mods/wod/prefabs/WOD_TestRock.prefab";
	b->a[t].owner = LF_TEST_DFMOD_REF(go);
	b->a[t].v[6] = 1.0f;                  /* rotation w */
	b->a[t].v[7] = 1.0f;
	b->a[t].v[8] = 1.0f;
	b->a[t].v[9] = 1.0f;

	mesh = add(b, LF_TEST_DFMOD_MESH, "rock");
	b->a[mesh].positions = QUAD_POS;
	b->a[mesh].n_vertices = 4;
	b->a[mesh].indices = QUAD_IDX;
	b->a[mesh].submesh_counts = QUAD_ONE;
	b->a[mesh].n_submeshes = 1;

	mat = add(b, LF_TEST_DFMOD_MATERIAL, "grey");
	b->a[mat].v[0] = 0.5f;
	b->a[mat].v[1] = 0.5f;
	b->a[mat].v[2] = 0.5f;
	b->a[mat].v[3] = 1.0f;

	f = add(b, LF_TEST_DFMOD_MESH_FILTER, "");
	b->a[f].owner = LF_TEST_DFMOD_REF(go);
	b->a[f].refs[0] = LF_TEST_DFMOD_REF(mesh);
	b->a[f].n_refs = 1;
	b->a[go].refs[b->a[go].n_refs++] = LF_TEST_DFMOD_REF(f);
	r = add(b, LF_TEST_DFMOD_MESH_RENDERER, "");
	b->a[r].owner = LF_TEST_DFMOD_REF(go);
	b->a[r].refs[0] = LF_TEST_DFMOD_REF(mat);
	b->a[r].n_refs = 1;
	b->a[go].refs[b->a[go].n_refs++] = LF_TEST_DFMOD_REF(r);
}

typedef struct {
	gchar        *root;
	gchar        *arena2;
	LfConfig     *config;
	LfVfs        *vfs;
	LfHookBus    *hooks;
	LfAssets     *assets;
	LfWoodsFile  *woods;
	LfMapsFile   *maps;
	LfBlocksFile *blocks;
	gchar        *every;   /* EVERY_TYPE naming a real block */
} Fixture;

static void
fixture_setup(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *woods = NULL;
	g_autofree gchar *maps = NULL;
	g_autofree gchar *blocks = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GString) xml = NULL;

	(void)data;
	f->root = g_dir_make_tmp("lf-wod-locations-XXXXXX", NULL);
	f->arena2 = lf_tl_make_overworld(f->root);
	f->config = lf_config_new();
	g_object_set(f->config, "world-view-distance", 1, NULL);
	f->vfs = lf_vfs_new(f->arena2);
	f->hooks = lf_hook_bus_new();
	f->assets = lf_assets_new(f->vfs, f->hooks);
	woods = g_build_filename(f->arena2, "WOODS.WLD", NULL);
	maps = g_build_filename(f->arena2, "MAPS.BSA", NULL);
	blocks = g_build_filename(f->arena2, "BLOCKS.BSA", NULL);
	f->woods = lf_woods_file_new_from_file(woods, &error);
	g_assert_no_error(error);
	f->maps = lf_maps_file_new_from_file(maps, &error);
	g_assert_no_error(error);
	f->blocks = lf_blocks_file_new_from_file(blocks, &error);
	g_assert_no_error(error);

	/* the first RMB block of the synthetic BLOCKS.BSA */
	{
		guint i;

		for (i = 0; lf_blocks_file_get_block_type(f->blocks, i) != LF_BLOCK_TYPE_RMB; i++)
			g_assert_cmpuint(i, <, lf_blocks_file_get_count(f->blocks));
		xml = g_string_new(EVERY_TYPE);
		g_string_replace(xml, "@BLOCK@", lf_blocks_file_get_block_name(f->blocks, i), 1);
	}
	f->every = g_string_free(g_steal_pointer(&xml), FALSE);
}

static void
fixture_teardown(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->blocks);
	g_clear_object(&f->maps);
	g_clear_object(&f->woods);
	g_clear_object(&f->assets);
	g_clear_object(&f->hooks);
	g_clear_object(&f->vfs);
	g_clear_object(&f->config);
	lf_td_rm_rf(f->root);
	g_free(f->root);
	g_free(f->arena2);
	g_free(f->every);
}

/* the bundle with the prefabs, the lists, a broken prefab and list, the rock */
static void
mount_bundle(Fixture *f)
{
	g_autoptr(LfDfmod) mod = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	Bundle b;

	memset(&b, 0, sizeof(b));
	b.keep = g_ptr_array_new_with_free_func((GDestroyNotify)g_bytes_unref);
	add_text(&b, "WOD_Every", "assets/game/mods/wod/locations/WOD_Every.txt", f->every);
	add_text(&b, "WOD_Inner", "assets/game/mods/wod/locations/WOD_Inner.txt", INNER);
	add_text(&b, "WOD_Rocks", "assets/game/mods/wod/locations/WOD_Rocks.txt", ROCKS);
	add_text(&b, "WOD_Loop", "assets/game/mods/wod/locations/WOD_Loop.txt", LOOP);
	add_text(&b, "WOD_Broken", "assets/game/mods/wod/locations/WOD_Broken.txt", "<locationPrefab><width>");
	add_text(&b, "Notes", "assets/game/mods/wod/Notes.txt", "just a note, not a prefab");
	add_text(&b, "Test_Locations", "assets/game/mods/wod/locations/Test_Locations.csv", LOCATIONS_CSV);
	add_text(&b, "Test_Rocks", "assets/game/mods/wod/locations/Test_Rocks.csv", ROCKS_CSV);
	add_text(&b, "Test_Loop", "assets/game/mods/wod/locations/Test_Loop.csv",
	         "name,type,prefab,worldX,worldY,terrainX,terrainY\nLoop,0,WOD_Loop,60,60,64,64\n");
	add_text(&b, "Other", "assets/game/mods/wod/locations/Other.csv", "a,b,c\n1,2,3\n");
	add_rock_prefab(&b);

	bytes = lf_test_dfmod_build(NULL, b.a, b.n);
	g_ptr_array_unref(b.keep);
	mod = lf_dfmod_new_from_bytes(bytes, "wod-test", &error);
	g_assert_no_error(error);
	lf_vfs_add_source(f->vfs, LF_VFS_SOURCE(mod), LF_DFMOD_OWNER_PREFIX "wod-test");
}

static void
test_vfs_index(
	Fixture       *f,
	gconstpointer  data
){
	LfWodLocations *index;
	const LfWodObject *o;
	guint n;

	(void)data;
	/* no bundle: no index */
	g_assert_null(lf_wod_locations_get_for_vfs(f->vfs));

	mount_bundle(f);
	index = lf_wod_locations_get_for_vfs(f->vfs);
	g_assert_nonnull(index);
	/* cached while the overlays stay */
	g_assert_true(lf_wod_locations_get_for_vfs(f->vfs) == index);
	/* the broken prefab, the note and the other CSV are not read */
	g_assert_cmpuint(lf_wod_locations_get_prefab_count(index), ==, 4);
	g_assert_cmpuint(lf_wod_locations_get_list_count(index), ==, 3);
	g_assert_cmpuint(lf_wod_locations_get_placement_count(index), ==, 7);
	g_assert_cmpuint(lf_wod_locations_get_unresolved_count(index), ==, 1);
	o = lf_wod_locations_get_prefab(index, "WOD_Every", NULL, NULL, &n);
	g_assert_nonnull(o);
	g_assert_cmpuint(n, ==, 6);
}

/* the pixel scene's static triangles */
static guint
triangles(LfScene *scene)
{
	return lf_collision_geometry_get_triangle_count(lf_scene_get_collision_geometry(scene));
}

static void
test_streaming(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfOverworld) bare = NULL;
	g_autoptr(LfOverworld) overworld = NULL;
	g_autoptr(GError) error = NULL;
	LfScene *scene;
	LfScene *plain;
	LfWodStats stats;
	gfloat start[3];
	gfloat pos[3];
	gfloat origin[3];
	guint i;
	guint n_nature;

	(void)data;
	/* the same pixel without the pack, for comparison */
	bare = lf_overworld_new(f->config, f->hooks, f->assets, f->woods, f->maps, f->blocks);
	g_assert_null(lf_overworld_get_wod_locations(bare));
	g_assert_true(lf_overworld_start_at_map_pixel(bare, 50, 50, start, &error));
	g_assert_no_error(error);
	plain = lf_overworld_get_pixel_scene(bare, 50, 50);
	g_assert_nonnull(plain);
	g_assert_cmpuint(triangles(plain), ==, 0);
	g_assert_cmpuint(lf_scene_get_spawn_count(plain), ==, 0);

	mount_bundle(f);
	overworld = lf_overworld_new(f->config, f->hooks, f->assets, f->woods, f->maps, f->blocks);
	g_assert_nonnull(lf_overworld_get_wod_locations(overworld));
	g_assert_true(lf_overworld_start_at_map_pixel(overworld, 50, 50, start, &error));
	g_assert_no_error(error);

	/* pixel (50, 50): the rocks and the camp of every type */
	g_assert_cmpuint(lf_overworld_get_wod_location_count(overworld), ==, 2);
	lf_overworld_get_wod_stats(overworld, &stats);
	g_assert_cmpuint(stats.locations, ==, 2);
	g_assert_cmpuint(stats.missing, ==, 0);
	/* models: the camp's, the inner prefab's, the rocks' */
	g_assert_cmpuint(stats.objects[LF_WOD_OBJECT_MODEL], ==, 3);
	g_assert_cmpuint(stats.objects[LF_WOD_OBJECT_BILLBOARD], ==, 1);
	g_assert_cmpuint(stats.objects[LF_WOD_OBJECT_EDITOR], ==, 2);
	g_assert_cmpuint(stats.objects[LF_WOD_OBJECT_LOCATION], ==, 1);
	g_assert_cmpuint(stats.objects[LF_WOD_OBJECT_PREFAB], ==, 1);
	g_assert_cmpuint(stats.objects[LF_WOD_OBJECT_BLOCK], ==, 1);
	g_assert_cmpuint(stats.spawns, ==, 2);

	scene = lf_overworld_get_pixel_scene(overworld, 50, 50);
	g_assert_nonnull(scene);
	/* drawn and collided: models, the prefab, the block's building */
	g_assert_cmpuint(triangles(scene), >, 0);
	/* the enemy (mobile 5) and the inner prefab's treasure */
	g_assert_cmpuint(lf_scene_get_spawn_count(scene), ==, 2);
	g_assert_cmpint(lf_scene_get_spawn(scene, 0)->kind, ==, LF_SPAWN_KIND_FIXED_ENEMY);
	g_assert_cmpuint(lf_scene_get_spawn(scene, 0)->faction_or_mobile_id, ==, 5);
	g_assert_cmpint(lf_scene_get_spawn(scene, 1)->kind, ==, LF_SPAWN_KIND_RANDOM_TREASURE);
	/* the decorative block has no doors to enter */
	for (i = 0; i < lf_scene_get_object_count(scene); i++)
		g_assert_cmpint(lf_scene_object_get_kind(lf_scene_get_object(scene, i)), !=,
		                LF_SCENE_OBJECT_KIND_STATIC_DOOR);
	/* the light flat, twice its size, with its light */
	g_assert_cmpuint(lf_scene_get_light_count(scene), >=, 1);
	g_assert_cmpuint(lf_scene_get_marker_count(scene, LF_SCENE_MARKER_LIGHT), >=, 1);

	/* the camp's enemy marker: object (3, 0, 0) of a camp at tile (64, 64)
	 * on the ground, in the scene (pixel origin, no location) */
	{
		const LfSceneSpawn *s;
		gfloat ground;

		s = lf_scene_get_spawn(scene, 0);
		g_assert_cmpfloat_with_epsilon(s->position[0], 64.0f * LF_TERRAIN_TILE_SIZE + 3.0f, 1e-2f);
		g_assert_cmpfloat_with_epsilon(s->position[2], -64.0f * LF_TERRAIN_TILE_SIZE, 1e-2f);
		g_assert_true(lf_overworld_get_pixel_scene_origin(overworld, 50, 50, origin));
		g_assert_true(lf_overworld_get_ground_height(overworld, s->position[0] + origin[0],
		                                             s->position[2] + origin[2], &ground));
		g_assert_cmpfloat_with_epsilon(s->position[1] + origin[1], ground, 0.05f);
	}

	/* no nature inside the camp's footprint (6 x 4 tiles around 64, 64) */
	n_nature = 0;
	for (i = 0; i < lf_scene_get_flat_count(scene); i++) {
		guint archive;
		gfloat at[3];

		lf_scene_get_flat(scene, i, &archive, NULL, at);
		if (archive != 504)
			continue;
		n_nature++;
		g_assert_false(at[0] > 61.0f * LF_TERRAIN_TILE_SIZE && at[0] < 67.0f * LF_TERRAIN_TILE_SIZE &&
		               -at[2] > 62.0f * LF_TERRAIN_TILE_SIZE && -at[2] < 66.0f * LF_TERRAIN_TILE_SIZE);
	}
	g_assert_cmpuint(n_nature, >, 0);

	/* the 3 x 3 around it streams in: (51, 50)'s rocks on its west edge */
	lf_overworld_update(overworld, start, 0.0, NULL);
	lf_overworld_load_pending(overworld);
	g_assert_cmpuint(lf_overworld_get_loaded_count(overworld), ==, 9);
	g_assert_cmpuint(lf_overworld_get_wod_location_count(overworld), ==, 3);

	/* walking three pixels east streams (50, 50) and (51, 50) out and
	 * frees their locations with their scenes */
	memcpy(pos, start, sizeof(pos));
	for (i = 0; i < 3; i++) {
		gfloat offset[3];

		pos[0] += LF_TERRAIN_SIZE;
		memset(offset, 0, sizeof(offset));
		lf_overworld_update(overworld, pos, 0.0, offset);
		lf_overworld_load_pending(overworld);
		pos[0] += offset[0];
		pos[2] += offset[2];
	}
	g_assert_false(lf_overworld_is_pixel_loaded(overworld, 50, 50));
	g_assert_false(lf_overworld_is_pixel_loaded(overworld, 51, 50));
	g_assert_true(lf_overworld_is_pixel_loaded(overworld, 53, 50));
	g_assert_cmpuint(lf_overworld_get_wod_location_count(overworld), ==, 0);

	/* and back: built again the same way */
	g_assert_true(lf_overworld_start_at_map_pixel(overworld, 50, 50, start, &error));
	g_assert_cmpuint(lf_overworld_get_wod_location_count(overworld), ==, 2);
	scene = lf_overworld_get_pixel_scene(overworld, 50, 50);
	g_assert_cmpuint(lf_scene_get_spawn_count(scene), ==, 2);
}

static void
test_overlap_and_missing(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfOverworld) overworld = NULL;
	g_autoptr(GError) error = NULL;
	LfWodStats stats;
	gfloat start[3];

	(void)data;
	mount_bundle(f);
	overworld = lf_overworld_new(f->config, f->hooks, f->assets, f->woods, f->maps, f->blocks);

	/* Sentinel Docks' pixel: the camp would overlap the town (left out),
	 * the dock stands beside it */
	g_assert_true(lf_overworld_start_at_map_pixel(overworld, 100, 200, start, &error));
	g_assert_no_error(error);
	lf_overworld_get_wod_stats(overworld, &stats);
	g_assert_cmpuint(stats.overlap, ==, 1);
	g_assert_cmpuint(stats.locations, ==, 1);
	g_assert_cmpuint(lf_overworld_get_wod_location_count(overworld), ==, 1);
	/* the port stands at the sea's level, not on the terrain */
	{
		LfWodLocations *index;
		const LfWodPlacement *p;
		guint n;

		index = lf_overworld_get_wod_locations(overworld);
		p = lf_wod_locations_get_placements(index, 100, 200, &n);
		g_assert_cmpuint(n, ==, 2);
		/* the bundle lists Test_Locations first */
		g_assert_cmpint(p[0].kind, ==, LF_WOD_PLACEMENT_GROUND);
		g_assert_cmpint(p[1].kind, ==, LF_WOD_PLACEMENT_PORT);
	}

	/* a pixel whose prefab nests itself and names what is missing: the
	 * pixel still loads, the missing pieces are counted */
	g_assert_true(lf_overworld_start_at_map_pixel(overworld, 60, 60, start, &error));
	g_assert_no_error(error);
	g_assert_true(lf_overworld_is_pixel_loaded(overworld, 60, 60));
	lf_overworld_get_wod_stats(overworld, &stats);
	g_assert_cmpuint(stats.missing, ==, 2);
	g_assert_cmpuint(stats.objects[LF_WOD_OBJECT_LOCATION], ==, 0);

	/* a placement with no prefab in the bundle: counted, not built */
	g_assert_true(lf_overworld_start_at_map_pixel(overworld, 52, 50, start, &error));
	lf_overworld_get_wod_stats(overworld, &stats);
	g_assert_cmpuint(stats.unresolved, ==, 1);
}

/* ------------------------------------------------------------------ */
/* the pack-gaps unit: librefall's roads                              */
/* ------------------------------------------------------------------ */

static void
test_roads(void)
{
	g_autoptr(LfWodLocations) index = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree guint8 *ribbon = NULL;
	g_autofree guint8 *full = NULL;
	const LfWodPlacement *list;
	LfWodPlacement out;
	LfTerrainRect town;
	gfloat x0;
	gint x;
	gint y;
	guint n;
	guint i;

	index = lf_wod_locations_new();
	/* a 4 x 4 camp and 10 x 10 rocks on a north-south road, a dock and a
	 * bridge on it, a camp clear of it */
	g_assert_true(lf_wod_locations_add_prefab(index, "Camp",
		"<locationPrefab><height>4</height><width>4</width></locationPrefab>", -1, &error));
	g_assert_true(lf_wod_locations_add_prefab(index, "Rocks", ROCKS, -1, &error));
	g_assert_true(lf_wod_locations_add_placements(index, "T.csv",
		"name,type,prefab,worldX,worldY,terrainX,terrainY\n"
		"a,0,Camp,5,5,64,64\n"
		"b,1,Rocks,5,5,64,30\n"
		"c,2,Rocks,5,5,64,100\n"
		"d,3,Rocks,5,5,64,110\n"
		"e,0,Camp,5,5,20,20\n", -1, NULL, &error));
	g_assert_no_error(error);
	list = lf_wod_locations_get_placements(index, 5, 5, &n);
	g_assert_cmpuint(n, ==, 5);

	/* the ribbon: tiles 63 .. 64 down the pixel */
	ribbon = g_new0(guint8, LF_TERRAIN_TILEMAP_DIM * LF_TERRAIN_TILEMAP_DIM);
	for (y = 0; y < LF_TERRAIN_TILEMAP_DIM; y++)
		for (x = 63; x <= 64; x++)
			ribbon[y * LF_TERRAIN_TILEMAP_DIM + x] = 46;

	for (i = 0; i < n; i++) {
		const LfWodPlacement *p = &list[i];
		LfWodRoadFit fit;

		fit = lf_wod_locations_fit_roads(index, p, ribbon, NULL, &out);
		if (p->kind == LF_WOD_PLACEMENT_PORT || p->kind == LF_WOD_PLACEMENT_BRIDGE ||
		    p->terrain_x == 20) {
			/* docks and bridges belong there; the far camp is clear */
			g_assert_cmpint(fit, ==, LF_WOD_ROAD_CLEAR);
			g_assert_cmpint(out.terrain_x, ==, p->terrain_x);
			continue;
		}
		g_assert_cmpint(fit, ==, LF_WOD_ROAD_MOVED);
		/* the nearest spot clear of the road (a camp of its margin too),
		 * east first */
		g_assert_cmpint(out.terrain_y, ==, p->terrain_y);
		if (p->kind == LF_WOD_PLACEMENT_GROUND) {
			x0 = (gfloat)out.terrain_x - 2.0f;
			g_assert_cmpfloat(x0, ==, 64.0f + 1.0f + (gfloat)LF_WOD_LOCATIONS_ROAD_MARGIN);
		} else {
			x0 = (gfloat)out.terrain_x - 5.0f;
			g_assert_cmpfloat(x0, ==, 65.0f);
		}
		g_assert_cmpint(lf_wod_locations_fit_roads(index, &out, ribbon, NULL, &out), ==,
		                LF_WOD_ROAD_CLEAR);
	}

	/* no ribbon: nothing moves */
	g_assert_cmpint(lf_wod_locations_fit_roads(index, &list[0], NULL, NULL, &out), ==, LF_WOD_ROAD_CLEAR);

	/* a town east of the road: the camp goes west instead */
	town.x_min = 66.0f;
	town.x_max = 100.0f;
	town.y_min = 0.0f;
	town.y_max = 127.0f;
	for (i = 0; i < n; i++) {
		if (list[i].kind != LF_WOD_PLACEMENT_GROUND || list[i].terrain_x != 64)
			continue;
		g_assert_cmpint(lf_wod_locations_fit_roads(index, &list[i], ribbon, &town, &out), ==,
		                LF_WOD_ROAD_MOVED);
		g_assert_cmpint(out.terrain_x, <, 64);
	}

	/* roads everywhere: no spot within reach, the placements dropped */
	full = g_malloc(LF_TERRAIN_TILEMAP_DIM * LF_TERRAIN_TILEMAP_DIM);
	memset(full, 46, LF_TERRAIN_TILEMAP_DIM * LF_TERRAIN_TILEMAP_DIM);
	for (i = 0; i < n; i++) {
		if (list[i].kind != LF_WOD_PLACEMENT_GROUND && list[i].kind != LF_WOD_PLACEMENT_OVERLAPPING)
			continue;
		g_assert_cmpint(lf_wod_locations_fit_roads(index, &list[i], full, NULL, &out), ==,
		                LF_WOD_ROAD_DROPPED);
	}

	/* no network, no ribbon */
	g_assert_null(lf_wod_locations_road_ribbon(NULL, 5, 5));
}

/* the wod-docks unit: a pier 2 tiles wide running 10 tiles out of the
 * landing (local north), a boat beside its tip: the extent measured from a
 * real prefab would give cells like these */
static void
pier_extent(
	LfWodLocations *index,
	const gchar    *prefab
){
	guint8 mask[4 * 13];
	gint x;
	gint y;

	/* cells x -1 .. 2, y -2 .. 10: the pier x 0 .. 1, the boat x 2 at
	 * y 7 .. 9, the landing x -1 .. 1 at y -2 .. 0 */
	memset(mask, 0, sizeof(mask));
	for (y = 0; y < 13; y++) {
		for (x = 0; x < 4; x++) {
			gint lx = x - 1;
			gint ly = y - 2;

			if ((lx >= 0 && lx <= 1) || (ly <= 0 && lx >= -1 && lx <= 1) || (lx == 2 && ly >= 7 && ly <= 9))
				mask[y * 4 + x] = 1;
		}
	}
	lf_wod_locations_set_extent(index, prefab, -1, -2, 4, 13, mask);
}

/* the sample (x, y) a local point of a dock at (@px, @py) turned @yaw
 * lands on (Unity's Y turn: (x, y) to (x cos + y sin, -x sin + y cos)) */
static void
turned(
	gint    px,
	gint    py,
	gfloat  yaw,
	gfloat  lx,
	gfloat  ly,
	gint   *x,
	gint   *y
){
	gfloat c;
	gfloat s;

	c = cosf(yaw * (gfloat)G_PI / 180.0f);
	s = sinf(yaw * (gfloat)G_PI / 180.0f);
	*x = px + (gint)lroundf(lx * c + ly * s);
	*y = py + (gint)lroundf(-lx * s + ly * c);
}

/* the sea south of row 30, the land rising to @top metres over it at row 64 */
static void
coast(
	gfloat *heights,
	gfloat  top
){
	const gfloat ocean = LF_TERRAIN_OCEAN_ELEVATION / LF_TERRAIN_MAX_HEIGHT;
	const gfloat metre = 1.0f / (LF_TERRAIN_MAX_HEIGHT * LF_TERRAIN_DEFAULT_SCALE);
	gint x;
	gint y;

	for (y = 0; y < HD; y++)
		for (x = 0; x < HD; x++)
			heights[y * HD + x] = y < 30 ? ocean : ocean + (gfloat)(y - 30) / 34.0f * top * metre;
}

/* the pack-gaps and wod-docks units: docks dug into a harbour where the
 * sea is near, a pond of their own inland, either one under everything
 * the dock covers (its extent: landing, pier, boat), turned as placed */
static void
test_shape_docks(void)
{
	static const gfloat YAWS[3] = { 0.0f, 180.0f, 90.0f };
	g_autoptr(LfWodLocations) index = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gfloat *heights = NULL;
	g_autofree gfloat *inland = NULL;
	const gfloat ocean = LF_TERRAIN_OCEAN_ELEVATION / LF_TERRAIN_MAX_HEIGHT;
	const gfloat metre = 1.0f / (LF_TERRAIN_MAX_HEIGHT * LF_TERRAIN_DEFAULT_SCALE);
	gfloat *river;
	guint8 *pond;
	guint k;
	gint x;
	gint y;

	index = lf_wod_locations_new();
	g_assert_true(lf_wod_locations_add_prefab(index, "Dock",
		"<locationPrefab><height>4</height><width>4</width></locationPrefab>", -1, &error));
	g_assert_true(lf_wod_locations_add_prefab(index, "Pier",
		"<locationPrefab><height>1</height><width>1</width></locationPrefab>", -1, &error));
	g_assert_true(lf_wod_locations_add_placements(index, "Docks.csv",
		"name,type,prefab,rotYaxis,worldX,worldY,terrainX,terrainY\n"
		"a,2,Dock,0,7,5,64,64\n"
		"b,2,Dock,0,8,5,64,64\n"
		"p0,2,Pier,0,20,5,64,64\n"
		"p180,2,Pier,180,21,5,64,64\n"
		"p90,2,Pier,90,22,5,64,64\n"
		"inland,2,Pier,0,23,5,64,64\n"
		"town,2,Pier,0,24,5,64,64\n", -1, NULL, &error));
	g_assert_no_error(error);
	(void)lf_wod_locations_get_placement_count(index);
	heights = g_new(gfloat, HD * HD);
	inland = g_new(gfloat, HD * HD);

	/* --- the footprint alone (no extent measured): as before --- */
	coast(heights, 10.0f);
	river = NULL;
	g_assert_cmpuint(lf_wod_locations_shape_terrain(index, 7, 5, heights, NULL, &river, NULL, NULL, NULL, NULL,
	                                                NULL), ==, 1);
	/* dug just under the sea's level, the band sloping up, the sea kept */
	g_assert_cmpfloat(heights[64 * HD + 64], <, ocean);
	g_assert_cmpfloat(heights[62 * HD + 62], <, ocean);
	g_assert_cmpfloat(heights[64 * HD + 70], >, heights[64 * HD + 66]);
	g_assert_cmpfloat_with_epsilon(heights[10 * HD + 10], ocean, 1e-7f);
	g_assert_null(river);

	/* --- the extent: the whole pier and its boat dug, turned as the
	 * placement says (0: the pier runs north; 180: south; 90: east) --- */
	pier_extent(index, "Pier");
	for (k = 0; k < G_N_ELEMENTS(YAWS); k++) {
		gint tx;
		gint ty;
		gint bx;
		gint by;
		gint ax;
		gint ay;

		coast(heights, 10.0f);
		river = NULL;
		g_assert_cmpuint(lf_wod_locations_shape_terrain(index, 20 + (gint)k, 5, heights, NULL, &river, NULL, NULL,
		                                                NULL, NULL, NULL), ==, 1);
		/* the pier's tip, the boat, and the far side of the landing */
		turned(64, 64, YAWS[k], 0.5f, 10.0f, &tx, &ty);
		turned(64, 64, YAWS[k], 2.5f, 8.0f, &bx, &by);
		turned(64, 64, YAWS[k], 0.5f, -12.0f, &ax, &ay);
		g_test_message("yaw %.0f: tip (%d, %d) %.2f m, boat (%d, %d) %.2f m, behind (%d, %d) %.2f m", YAWS[k],
		               tx, ty, (heights[ty * HD + tx] - ocean) / metre, bx, by,
		               (heights[by * HD + bx] - ocean) / metre, ax, ay, (heights[ay * HD + ax] - ocean) / metre);
		g_assert_cmpfloat(heights[ty * HD + tx], <, ocean);
		g_assert_cmpfloat(heights[by * HD + bx], <, ocean);
		/* 12 tiles behind the landing is past the band: untouched */
		g_assert_cmpfloat(heights[ay * HD + ax], >, ocean);
		g_assert_null(river);
	}
	/* north at 0: the tip at (64, 74); south at 180: at (64, 54) */
	coast(heights, 10.0f);
	river = NULL;
	(void)lf_wod_locations_shape_terrain(index, 20, 5, heights, NULL, &river, NULL, NULL, NULL, NULL, NULL);
	g_assert_cmpfloat(heights[74 * HD + 64], <, ocean);
	g_assert_cmpfloat(heights[51 * HD + 64], >, ocean);

	/* --- inland at 500 m, a dip under the landing: a pond of its own,
	 * its water over everything the dock covers, the river water and the
	 * water tiles made for it (no river beds needed) --- */
	for (x = 0; x < HD * HD; x++)
		inland[x] = ocean + 500.0f * metre;
	inland[63 * HD + 64] = ocean + 495.0f * metre;
	river = NULL;
	pond = NULL;
	g_assert_cmpuint(lf_wod_locations_shape_terrain(index, 23, 5, inland, NULL, &river, &pond, NULL, NULL, NULL,
	                                                NULL), ==, 1);
	g_assert_nonnull(river);
	g_assert_nonnull(pond);
	for (y = 62; y <= 74; y++) {
		/* the pier and the landing: water at the dip's level over dug ground */
		g_assert_cmpfloat_with_epsilon(river[y * HD + 64], ocean + 495.0f * metre, 1e-6f);
		g_assert_cmpfloat(inland[y * HD + 64], <, river[y * HD + 64]);
		g_assert_cmpuint(pond[y * HD + 64], ==, 1);
	}
	/* the boat */
	g_assert_cmpfloat(inland[72 * HD + 66], <, river[72 * HD + 66]);
	/* far away: dry and untouched */
	g_assert_true(isnan(river[10 * HD + 10]));
	g_assert_cmpuint(pond[10 * HD + 10], ==, 0);
	g_assert_cmpfloat(inland[10 * HD + 10], ==, ocean + 500.0f * metre);
	g_free(river);
	g_free(pond);

	/* with river water already there (the river beds): its level kept
	 * where it is lower than the ground the dock covers */
	for (x = 0; x < HD * HD; x++)
		inland[x] = ocean + 500.0f * metre;
	river = g_new(gfloat, HD * HD);
	for (x = 0; x < HD * HD; x++)
		river[x] = NAN;
	river[70 * HD + 64] = ocean + 498.0f * metre;
	g_assert_cmpuint(lf_wod_locations_shape_terrain(index, 23, 5, inland, NULL, &river, NULL, NULL, NULL, NULL,
	                                                NULL), ==, 1);
	g_assert_cmpfloat_with_epsilon(river[64 * HD + 64], ocean + 498.0f * metre, 1e-6f);
	g_assert_cmpfloat(inland[64 * HD + 64], <, river[64 * HD + 64]);
	g_free(river);

	/* --- at a town's edge (the landing on the town's ground, the pier
	 * out over ground falling away north): the water at the town's
	 * ground, the town left alone, a bank raised where the ground beside
	 * the basin is lower than the water, nothing beyond it --- */
	{
		LfTerrainRect town;
		const gfloat top = ocean + 300.0f * metre;

		town.x_min = 50.0f;
		town.x_max = 78.0f;
		town.y_min = 40.0f;
		town.y_max = 64.0f;
		for (y = 0; y < HD; y++)
			for (x = 0; x < HD; x++)
				inland[y * HD + x] = y <= 64 ? top : top - (gfloat)(y - 64) * 0.5f * metre;
		river = NULL;
		pond = NULL;
		g_assert_cmpuint(lf_wod_locations_shape_terrain(index, 24, 5, inland, NULL, &river, &pond, &town, NULL,
		                                                NULL, NULL), ==, 1);
		/* the town's samples as they were */
		for (y = 40; y <= 64; y++)
			for (x = 50; x <= 78; x++)
				g_assert_cmpfloat(inland[y * HD + x], ==, top);
		/* the pier and its boat over water at the town's ground */
		for (y = 65; y <= 74; y++) {
			g_assert_cmpfloat_with_epsilon(river[y * HD + 64], top, 1e-6f);
			g_assert_cmpfloat(inland[y * HD + 64], <, top);
			g_assert_cmpuint(pond[y * HD + 64], ==, 1);
		}
		g_assert_cmpfloat(inland[72 * HD + 66], <, river[72 * HD + 66]);
		/* the bank north of the tip: raised just over the water, its outer
		 * side sloping back down to the ground, dry */
		g_assert_cmpfloat(inland[76 * HD + 64], >, top);
		g_assert_cmpfloat(inland[76 * HD + 64], <, top + metre);
		g_assert_cmpfloat(inland[80 * HD + 64], <, inland[76 * HD + 64]);
		g_assert_cmpfloat(inland[80 * HD + 64], >=, top - 16.0f * 0.5f * metre);
		g_assert_true(isnan(river[80 * HD + 64]));
		/* far away: the ground as it was */
		g_assert_cmpfloat(inland[120 * HD + 64], ==, top - 56.0f * 0.5f * metre);
		g_assert_true(isnan(river[120 * HD + 64]));
		g_free(river);
		g_free(pond);
	}

	/* the sea south of row 30 again, the land rising steeply to 200 m at
	 * the dock: too high for a harbour, so it moves to the coast (the
	 * nearest tile within 3 m of the sea, south) and is dug there */
	for (y = 0; y < HD; y++)
		for (x = 0; x < HD; x++)
			heights[y * HD + x] = y < 30 ? ocean : ocean + (gfloat)(y - 30) * 6.0f * metre;
	river = NULL;
	g_assert_cmpuint(lf_wod_locations_shape_terrain(index, 7, 5, heights, NULL, &river, NULL, NULL, NULL, NULL,
	                                                NULL), ==, 1);
	g_assert_cmpfloat_with_epsilon(heights[64 * HD + 64], ocean + 34.0f * 6.0f * metre, 1e-6f);
	g_assert_cmpfloat(heights[30 * HD + 64], <, ocean);
	g_assert_cmpfloat(heights[31 * HD + 64], <, ocean);
}

/* --- a basin across a pixel's edge: the plans as the sampler gives them --- */

typedef struct {
	LfWodLocations *index;
	gfloat         *south;   /* the dock's pixel (30, 6), before any dock */
	gint            asked;
} EdgeWorld;

/* inland ground at 300 m, a gentle slope east, the same in both pixels
 * (global sample row: the south pixel's rows 0 .. 128, then 128 ..) */
static void
edge_ground(
	gfloat *heights,
	gint    row0
){
	const gfloat ocean = LF_TERRAIN_OCEAN_ELEVATION / LF_TERRAIN_MAX_HEIGHT;
	const gfloat metre = 1.0f / (LF_TERRAIN_MAX_HEIGHT * LF_TERRAIN_DEFAULT_SCALE);
	gint x;
	gint y;

	for (y = 0; y < HD; y++)
		for (x = 0; x < HD; x++)
			heights[y * HD + x] = ocean + (300.0f + (gfloat)x * 0.05f + (gfloat)(y + row0) * 0.02f) * metre;
}

static gboolean
edge_plan(
	gpointer       user_data,
	guint          placement,
	LfWodDockPlan *out
){
	EdgeWorld *w;
	g_autoptr(GArray) plans = NULL;
	guint i;

	w = (EdgeWorld *)user_data;
	w->asked++;
	plans = g_array_new(FALSE, FALSE, sizeof(LfWodDockPlan));
	(void)lf_wod_locations_plan_docks(w->index, 30, 6, w->south, NULL, NULL, NULL, plans);
	for (i = 0; i < plans->len; i++) {
		if (g_array_index(plans, LfWodDockPlan, i).placement != placement)
			continue;
		*out = g_array_index(plans, LfWodDockPlan, i);
		return TRUE;
	}
	return FALSE;
}

static void
test_dock_edge(void)
{
	g_autoptr(LfWodLocations) index = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gfloat *south = NULL;
	g_autofree gfloat *north = NULL;
	g_autofree gfloat *base = NULL;
	g_autofree gfloat *river_s = NULL;
	g_autofree gfloat *river_n = NULL;
	LfWodDockNeighbours nb;
	EdgeWorld world;
	gint x;

	/* the dock near the north edge of pixel (30, 6), its pier running
	 * north into pixel (30, 5) */
	index = lf_wod_locations_new();
	g_assert_true(lf_wod_locations_add_prefab(index, "Pier",
		"<locationPrefab><height>1</height><width>1</width></locationPrefab>", -1, &error));
	g_assert_true(lf_wod_locations_add_placements(index, "Docks.csv",
		"name,type,prefab,rotYaxis,worldX,worldY,terrainX,terrainY\n"
		"edge,2,Pier,0,30,6,64,124\n", -1, NULL, &error));
	g_assert_no_error(error);
	(void)lf_wod_locations_get_placement_count(index);
	pier_extent(index, "Pier");

	south = g_new(gfloat, HD * HD);
	north = g_new(gfloat, HD * HD);
	edge_ground(south, 0);
	edge_ground(north, LF_TERRAIN_TILEMAP_DIM);
	/* the two pixels share their edge row */
	for (x = 0; x < HD; x++)
		g_assert_cmpfloat(south[(HD - 1) * HD + x], ==, north[x]);
	base = (gfloat *)g_memdup2(south, sizeof(gfloat) * HD * HD);
	world.index = index;
	world.south = base;
	world.asked = 0;
	nb.plan = edge_plan;
	nb.rect = NULL;
	nb.user_data = &world;

	/* the dock's own pixel digs its part, the neighbour the rest */
	g_assert_cmpuint(lf_wod_locations_shape_docks(index, 30, 6, south, NULL, &river_s, NULL, NULL, NULL, &nb),
	                 ==, 1);
	g_assert_cmpuint(lf_wod_locations_shape_docks(index, 30, 5, north, NULL, &river_n, NULL, NULL, NULL, &nb),
	                 ==, 0);
	g_assert_cmpint(world.asked, >=, 1);
	g_assert_nonnull(river_s);
	g_assert_nonnull(river_n);
	/* the pier's tip (local y 10: row 134, the north pixel's row 6) under
	 * water, at the same level as at the landing */
	g_assert_true(isfinite(river_n[6 * HD + 64]));
	g_assert_cmpfloat(north[6 * HD + 64], <, river_n[6 * HD + 64]);
	g_assert_cmpfloat_with_epsilon(river_n[6 * HD + 64], river_s[124 * HD + 64], 1e-7f);
	/* seamless: the shared row the same on both sides, heights and water */
	for (x = 0; x < HD; x++) {
		g_assert_cmpfloat(south[(HD - 1) * HD + x], ==, north[x]);
		g_assert_cmpint(isnan(river_s[(HD - 1) * HD + x]), ==, isnan(river_n[x]));
		if (!isnan(river_n[x]))
			g_assert_cmpfloat(river_s[(HD - 1) * HD + x], ==, river_n[x]);
	}
	/* without the neighbours' plans the north pixel would stay as it was */
	edge_ground(north, LF_TERRAIN_TILEMAP_DIM);
	g_clear_pointer(&river_n, g_free);
	g_assert_cmpuint(lf_wod_locations_shape_docks(index, 30, 5, north, NULL, &river_n, NULL, NULL, NULL, NULL),
	                 ==, 0);
	g_assert_null(river_n);
}

/* the wod-docks unit: a dock prefab measured from its built geometry,
 * then sampled: its deck on its water, the water tiles and the river
 * water there without river beds, the scene's dock at that level */
static void
test_dock_measured(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfTerrainSampler) sampler = NULL;
	g_autoptr(LfTerrainSample) sample = NULL;
	g_autoptr(GError) error = NULL;
	LfWodLocations *index;
	const LfWodPlacement *list;
	const gfloat *river;
	const guint8 *tiles;
	gfloat scale;
	gfloat deck;
	gfloat ground;
	gfloat level;
	gint x0;
	gint y0;
	gint w;
	gint h;
	guint n;
	guint i;

	(void)data;
	mount_bundle(f);
	index = lf_wod_locations_get_for_vfs(f->vfs);
	g_assert_nonnull(index);
	/* WOD_Rocks is the only prefab a port list places; measured once */
	g_assert_false(lf_wod_locations_get_extent(index, "WOD_Rocks", NULL, NULL, NULL, NULL));
	g_assert_cmpuint(lf_wod_locations_measure_docks(index, f->assets, f->blocks), ==, 1);
	g_assert_cmpuint(lf_wod_locations_measure_docks(index, f->assets, f->blocks), ==, 0);
	g_assert_true(lf_wod_locations_get_extent(index, "WOD_Rocks", &x0, &y0, &w, &h));
	g_test_message("WOD_Rocks extent: cells %d, %d, %d x %d", x0, y0, w, h);
	g_assert_cmpint(w, >, 0);
	g_assert_cmpint(h, >, 0);
	/* its model stands at the origin */
	g_assert_cmpint(x0, <=, 0);
	g_assert_cmpint(y0, <=, 0);
	g_assert_false(lf_wod_locations_get_extent(index, "WOD_Every", NULL, NULL, NULL, NULL));

	/* the dock of pixel (100, 200) at tile (64, 10) */
	sampler = lf_terrain_sampler_new(f->woods, f->maps, f->blocks);
	lf_terrain_sampler_set_wod_locations(sampler, index);
	sample = lf_terrain_sampler_sample(sampler, 100, 200, &error);
	g_assert_no_error(error);
	list = lf_wod_locations_get_placements(index, 100, 200, &n);
	for (i = 0; i < n && list[i].kind != LF_WOD_PLACEMENT_PORT; i++)
		;
	g_assert_cmpuint(i, <, n);
	g_assert_true(lf_terrain_sample_get_dock_level(sample, 64, 10, &level));
	scale = LF_TERRAIN_MAX_HEIGHT * lf_terrain_sample_get_terrain_scale(sample);
	deck = lf_wod_locations_get_ground(index, &list[i], sample);
	g_assert_cmpfloat_with_epsilon(deck, level * scale, 1e-3f);
	ground = lf_terrain_sample_get_height(sample, 64, 10) * scale;
	g_test_message("dock at (100, 200): deck %.2f m, ground %.2f m, sea %.2f m", deck, ground,
	               LF_TERRAIN_OCEAN_ELEVATION * lf_terrain_sample_get_terrain_scale(sample));
	g_assert_cmpfloat(ground, <, deck);
	river = lf_terrain_sample_get_river_water(sample);
	tiles = lf_terrain_sample_get_tilemap(sample, NULL);
	if (deck > LF_TERRAIN_OCEAN_ELEVATION * lf_terrain_sample_get_terrain_scale(sample) + 0.01f) {
		/* a pond: its water in the river water, its tiles water */
		g_assert_nonnull(river);
		g_assert_cmpfloat_with_epsilon(river[10 * HD + 64] * scale, deck, 1e-3f);
		g_assert_cmpuint(tiles[10 * LF_TERRAIN_TILEMAP_DIM + 64] & LF_TERRAIN_TILE_RECORD_MASK, ==,
		                 LF_TERRAIN_TILE_WATER);
	}
}

/* a road network of two hamlets west and east of map pixel (62, 60) */
static LfRoadNetwork *
two_hamlets(void)
{
	g_autofree guint8 *heights = NULL;
	g_autoptr(GError) error = NULL;
	LfRoadNode nodes[2];
	LfRoadNetwork *roads;

	heights = g_malloc(1000 * 500);
	memset(heights, 40, 1000 * 500);
	nodes[0].x = 58;
	nodes[0].y = 60;
	nodes[0].type = LF_LOCATION_TYPE_TOWN_HAMLET;
	nodes[1].x = 66;
	nodes[1].y = 60;
	nodes[1].type = LF_LOCATION_TYPE_TOWN_HAMLET;
	roads = lf_road_network_build(nodes, 2, heights, NULL, &error);
	g_assert_no_error(error);
	g_assert_nonnull(roads);
	return roads;
}

static void
test_road_ribbon(void)
{
	g_autoptr(LfRoadNetwork) roads = NULL;
	g_autoptr(LfWodLocations) index = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree guint8 *ribbon = NULL;
	g_autofree guint8 *none = NULL;
	g_autofree gfloat *heights = NULL;
	const LfWodPlacement *list;
	LfWodPlacement moved;
	guint n;
	guint i;
	gint x;
	gint y;

	roads = two_hamlets();
	g_assert_cmpint(lf_road_network_get_kind(roads, 62, 60), ==, LF_ROAD_KIND_ROAD);
	ribbon = lf_wod_locations_road_ribbon(roads, 62, 60);
	g_assert_nonnull(ribbon);
	/* an east-west road: the middle rows, every column */
	n = 0;
	for (i = 0; i < LF_TERRAIN_TILEMAP_DIM * LF_TERRAIN_TILEMAP_DIM; i++)
		if (ribbon[i] != 0)
			n++;
	g_assert_cmpuint(n, >=, LF_TERRAIN_TILEMAP_DIM * 2);
	g_assert_cmpuint(ribbon[64 * LF_TERRAIN_TILEMAP_DIM + 10], !=, 0);
	g_assert_cmpuint(ribbon[10 * LF_TERRAIN_TILEMAP_DIM + 10], ==, 0);
	/* far from it: none */
	none = lf_wod_locations_road_ribbon(roads, 300, 300);
	g_assert_null(none);

	/* a camp on that road is flattened where it is moved to, north of
	 * the road; the road's own rows keep their heights */
	index = lf_wod_locations_new();
	g_assert_true(lf_wod_locations_add_prefab(index, "Camp",
		"<locationPrefab><height>4</height><width>4</width></locationPrefab>", -1, &error));
	g_assert_true(lf_wod_locations_add_placements(index, "T.csv",
		"name,type,prefab,worldX,worldY,terrainX,terrainY\n"
		"a,0,Camp,62,60,64,64\n", -1, NULL, &error));
	g_assert_no_error(error);
	list = lf_wod_locations_get_placements(index, 62, 60, &n);
	g_assert_cmpuint(n, ==, 1);
	g_assert_cmpint(lf_wod_locations_fit_roads(index, &list[0], ribbon, NULL, &moved), ==,
	                LF_WOD_ROAD_MOVED);
	g_assert_cmpint(moved.terrain_x, ==, 64);
	g_assert_cmpint(moved.terrain_y, !=, 64);
	heights = g_new(gfloat, HD * HD);
	for (y = 0; y < HD; y++)
		for (x = 0; x < HD; x++)
			heights[y * HD + x] = (gfloat)x / 1000.0f;
	g_assert_cmpuint(lf_wod_locations_flatten_ground(index, 62, 60, heights, NULL, NULL, NULL, roads), ==, 1);
	/* flat across the moved footprint, the slope kept south of the road */
	g_assert_cmpfloat_with_epsilon(heights[moved.terrain_y * HD + 62], heights[moved.terrain_y * HD + 66],
	                               1e-6f);
	g_assert_cmpfloat_with_epsilon(heights[30 * HD + 66] - heights[30 * HD + 62], 4.0f / 1000.0f, 1e-6f);
}

/* ------------------------------------------------------------------ */
/* the pack-gaps unit: the farms' buildings                           */
/* ------------------------------------------------------------------ */

/* a farm: its RMB block (WODFARM.RMB, building 1 enterable) */
static const gchar FARM[] =
	"<locationPrefab><height>17</height><width>17</width>"
	"<object><type>5</type><objectID>0</objectID><name>WODFARM.RMB</name>"
	"<posX>-51.2</posX><posY>0.1</posY><posZ>-51.2</posZ><scaleX>1</scaleX><scaleY>1</scaleY><scaleZ>1</scaleZ>"
	"<groundPlane>true</groundPlane></object>"
	"</locationPrefab>";

static const gchar FARM_CSV[] =
	"name,type,prefab,worldX,worldY,terrainX,terrainY\n"
	"WOD_Farm,0,WOD_Farm,70,70,64,64\n";

static void
test_keys(void)
{
	g_autofree gchar *key = NULL;
	g_autofree gchar *block = NULL;
	gint x;
	gint y;
	guint p;
	guint o;
	guint r;

	key = lf_wod_locations_make_interior_key(70, 71, 3, 0x10002, "WODFARM.RMB", 1);
	g_assert_cmpstr(key, ==, "wod:70,71:3.65538:WODFARM.RMB:1");
	g_assert_true(lf_wod_locations_parse_interior_key(key, &x, &y, &p, &o, &block, &r));
	g_assert_cmpint(x, ==, 70);
	g_assert_cmpint(y, ==, 71);
	g_assert_cmpuint(p, ==, 3);
	g_assert_cmpuint(o, ==, 0x10002);
	g_assert_cmpstr(block, ==, "WODFARM.RMB");
	g_assert_cmpuint(r, ==, 1);
	g_assert_true(lf_wod_locations_parse_interior_key(key, NULL, NULL, NULL, NULL, NULL, NULL));

	/* malformed: nothing taken */
	g_assert_false(lf_wod_locations_parse_interior_key("", NULL, NULL, NULL, NULL, NULL, NULL));
	g_assert_false(lf_wod_locations_parse_interior_key("wod", NULL, NULL, NULL, NULL, NULL, NULL));
	g_assert_false(lf_wod_locations_parse_interior_key("caravan:1:2.3:B:4", NULL, NULL, NULL, NULL, NULL,
	                                                   NULL));
	g_assert_false(lf_wod_locations_parse_interior_key("wod:70,71:3.0:B", NULL, NULL, NULL, NULL, NULL,
	                                                   NULL));
	g_assert_false(lf_wod_locations_parse_interior_key("wod:1000,1:3.0:B:1", NULL, NULL, NULL, NULL, NULL,
	                                                   NULL));
	g_assert_false(lf_wod_locations_parse_interior_key("wod:7,1:x.0:B:1", NULL, NULL, NULL, NULL, NULL,
	                                                   NULL));
	g_assert_false(lf_wod_locations_parse_interior_key("wod:7,1:3.0::1", NULL, NULL, NULL, NULL, NULL,
	                                                   NULL));
	g_assert_false(lf_wod_locations_parse_interior_key("wod:7,1:3.0:B:70000", NULL, NULL, NULL, NULL,
	                                                   NULL, NULL));
	g_assert_false(lf_wod_locations_parse_interior_key("wod:7,1:3:B:1", NULL, NULL, NULL, NULL, NULL,
	                                                   NULL));
	g_clear_pointer(&block, g_free);
	g_assert_false(lf_wod_locations_parse_interior_key("wod:7:3.0:B:1", NULL, NULL, NULL, NULL, &block,
	                                                   NULL));
	g_assert_null(block);
}

/* a farm streams in with its building door leading into the block's
 * interior: entered through activation, saved inside and loaded again
 * by its key, left through the door; keys naming nothing fail */
static void
test_farm_buildings(void)
{
	g_autoptr(GBytes) farm_block = NULL;
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfAssets) assets = NULL;
	g_autoptr(LfWoodsFile) woods = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfBlocksFile) blocks = NULL;
	g_autoptr(LfWorldTime) clock = NULL;
	g_autoptr(LfWorld) world = NULL;
	g_autoptr(LfWorld) loaded = NULL;
	g_autoptr(LfActionSystem) actions = NULL;
	g_autoptr(LfActivation) activation = NULL;
	g_autoptr(LfDfmod) mod = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *root = NULL;
	g_autofree gchar *arena2 = NULL;
	g_autofree gchar *path = NULL;
	LfActivationResult result;
	LfSceneObject *door;
	LfWodStats stats;
	LfScene *scene;
	Bundle b;
	guint doors;
	guint i;

	root = g_dir_make_tmp("lf-wod-farm-XXXXXX", NULL);
	farm_block = lf_tb_rmb_interior_exterior(TRUE, 2000);
	arena2 = lf_tl_make_spaces_world_with(root, "WODFARM.RMB", farm_block);
	config = lf_config_new();
	g_object_set(config, "world-view-distance", 1, NULL);
	vfs = lf_vfs_new(arena2);
	hooks = lf_hook_bus_new();
	assets = lf_assets_new(vfs, hooks);
	path = g_build_filename(arena2, "WOODS.WLD", NULL);
	woods = lf_woods_file_new_from_file(path, &error);
	g_assert_no_error(error);
	g_free(path);
	path = g_build_filename(arena2, "MAPS.BSA", NULL);
	maps = lf_maps_file_new_from_file(path, &error);
	g_assert_no_error(error);
	g_free(path);
	path = g_build_filename(arena2, "BLOCKS.BSA", NULL);
	blocks = lf_blocks_file_new_from_file(path, &error);
	g_assert_no_error(error);

	memset(&b, 0, sizeof(b));
	b.keep = g_ptr_array_new_with_free_func((GDestroyNotify)g_bytes_unref);
	add_text(&b, "WOD_Farm", "assets/game/mods/wod/locations/WOD_Farm.txt", FARM);
	add_text(&b, "Farm_Locations", "assets/game/mods/wod/locations/Farm_Locations.csv", FARM_CSV);
	bytes = lf_test_dfmod_build(NULL, b.a, b.n);
	g_ptr_array_unref(b.keep);
	mod = lf_dfmod_new_from_bytes(bytes, "wod-farm", &error);
	g_assert_no_error(error);
	lf_vfs_add_source(vfs, LF_VFS_SOURCE(mod), LF_DFMOD_OWNER_PREFIX "wod-farm");

	clock = lf_world_time_new();
	world = lf_world_new(config, hooks, assets, maps, blocks, woods, clock);
	g_assert_true(lf_world_teleport_map_pixel(world, 70, 70, LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	lf_overworld_get_wod_stats(lf_world_get_overworld(world), &stats);
	g_assert_cmpuint(stats.locations, ==, 1);
	g_assert_cmpuint(stats.missing, ==, 0);
	g_assert_cmpuint(stats.doors, ==, 1);

	/* the tavern's door: its building key and the interior key */
	scene = lf_overworld_get_pixel_scene(lf_world_get_overworld(world), 70, 70);
	g_assert_nonnull(scene);
	door = NULL;
	doors = 0;
	for (i = 0; i < lf_scene_get_object_count(scene); i++) {
		LfSceneObject *o = lf_scene_get_object(scene, i);

		if (lf_scene_object_get_kind(o) != LF_SCENE_OBJECT_KIND_STATIC_DOOR)
			continue;
		doors++;
		if (lf_scene_object_get_interior(o) != NULL)
			door = o;
	}
	g_assert_cmpuint(doors, ==, 1);
	g_assert_nonnull(door);
	g_assert_cmpstr(lf_scene_object_get_interior(door), ==, "wod:70,70:0.0:WODFARM.RMB:1");
	g_assert_nonnull(lf_scene_object_get_building(door));
	g_assert_cmpuint(lf_scene_object_get_building(door)->record, ==, 1);
	/* the town's start and enter flats are not the pixel's markers */
	g_assert_cmpuint(lf_scene_get_marker_count(scene, LF_SCENE_MARKER_START), ==, 0);

	/* entered: the interior of building 1, named by its type */
	actions = lf_action_system_new(hooks, world);
	activation = lf_activation_new(config, hooks, world, actions);
	g_assert_true(lf_activation_activate_object(activation, door, &result, &error));
	g_assert_no_error(error);
	g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_ENTERED_BUILDING);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_INTERIOR);
	g_assert_cmpstr(lf_world_get_custom_interior(world), ==, "wod:70,70:0.0:WODFARM.RMB:1");
	g_assert_cmpstr(lf_location_get_name(lf_world_get_location(world)), ==, "Tavern");
	g_assert_cmpuint(lf_scene_get_marker_count(lf_world_get_scene(world), LF_SCENE_MARKER_ENTER), >, 0);

	/* saved inside, loaded into another world by the key alone */
	state = lf_world_save_state(world);
	loaded = lf_world_new(config, hooks, assets, maps, blocks, woods, clock);
	g_assert_true(lf_world_restore_state(loaded, state, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(loaded), ==, LF_SPACE_INTERIOR);
	g_assert_cmpstr(lf_world_get_custom_interior(loaded), ==, "wod:70,70:0.0:WODFARM.RMB:1");

	/* out again: back on the farm */
	g_assert_true(lf_world_exit_interior(world, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_EXTERIOR);
	{
		gint x;
		gint y;

		g_assert_true(lf_world_get_map_pixel(world, &x, &y));
		g_assert_cmpint(x, ==, 70);
		g_assert_cmpint(y, ==, 70);
	}

	/* keys that name nothing: not found, the space unchanged */
	g_assert_false(lf_world_enter_custom_interior(world, "wod:70,70:0.0:NOSUCH.RMB:1", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_false(lf_world_enter_custom_interior(world, "wod:70,70:0.0:WODFARM.RMB:9", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_false(lf_world_enter_custom_interior(world, "wod:broken", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_EXTERIOR);

	g_clear_object(&activation);
	g_clear_object(&actions);
	g_clear_object(&loaded);
	g_clear_object(&world);
	lf_td_rm_rf(root);
}

/* a prefab with the farm block twice: every block is placed at layout
 * (0, 0), so its load ids are scoped by placement and object; both doors
 * stream in (a duplicate id would be a fatal warning), each with an id
 * and an interior key of its own */
static const gchar FARM_TWICE[] =
	"<locationPrefab><height>17</height><width>17</width>"
	"<object><type>5</type><objectID>0</objectID><name>WODFARM.RMB</name>"
	"<posX>-51.2</posX><posY>0.1</posY><posZ>-51.2</posZ><scaleX>1</scaleX><scaleY>1</scaleY><scaleZ>1</scaleZ>"
	"<groundPlane>true</groundPlane></object>"
	"<object><type>5</type><objectID>1</objectID><name>WODFARM.RMB</name>"
	"<posX>51.2</posX><posY>0.1</posY><posZ>51.2</posZ><scaleX>1</scaleX><scaleY>1</scaleY><scaleZ>1</scaleZ>"
	"<groundPlane>true</groundPlane></object>"
	"</locationPrefab>";

static void
test_farm_two_blocks(void)
{
	g_autoptr(GBytes) farm_block = NULL;
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfAssets) assets = NULL;
	g_autoptr(LfWoodsFile) woods = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfBlocksFile) blocks = NULL;
	g_autoptr(LfWorldTime) clock = NULL;
	g_autoptr(LfWorld) world = NULL;
	g_autoptr(LfDfmod) mod = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GHashTable) keys = NULL;
	g_autofree gchar *root = NULL;
	g_autofree gchar *arena2 = NULL;
	g_autofree gchar *path = NULL;
	LfSceneObject *first;
	LfSceneObject *second;
	LfWodStats stats;
	LfScene *scene;
	Bundle b;
	guint i;

	root = g_dir_make_tmp("lf-wod-farm2-XXXXXX", NULL);
	farm_block = lf_tb_rmb_interior_exterior(TRUE, 2000);
	arena2 = lf_tl_make_spaces_world_with(root, "WODFARM.RMB", farm_block);
	config = lf_config_new();
	g_object_set(config, "world-view-distance", 1, NULL);
	vfs = lf_vfs_new(arena2);
	hooks = lf_hook_bus_new();
	assets = lf_assets_new(vfs, hooks);
	path = g_build_filename(arena2, "WOODS.WLD", NULL);
	woods = lf_woods_file_new_from_file(path, &error);
	g_assert_no_error(error);
	g_free(path);
	path = g_build_filename(arena2, "MAPS.BSA", NULL);
	maps = lf_maps_file_new_from_file(path, &error);
	g_assert_no_error(error);
	g_free(path);
	path = g_build_filename(arena2, "BLOCKS.BSA", NULL);
	blocks = lf_blocks_file_new_from_file(path, &error);
	g_assert_no_error(error);

	memset(&b, 0, sizeof(b));
	b.keep = g_ptr_array_new_with_free_func((GDestroyNotify)g_bytes_unref);
	add_text(&b, "WOD_Farm", "assets/game/mods/wod/locations/WOD_Farm.txt", FARM_TWICE);
	add_text(&b, "Farm_Locations", "assets/game/mods/wod/locations/Farm_Locations.csv", FARM_CSV);
	bytes = lf_test_dfmod_build(NULL, b.a, b.n);
	g_ptr_array_unref(b.keep);
	mod = lf_dfmod_new_from_bytes(bytes, "wod-farm", &error);
	g_assert_no_error(error);
	lf_vfs_add_source(vfs, LF_VFS_SOURCE(mod), LF_DFMOD_OWNER_PREFIX "wod-farm");

	clock = lf_world_time_new();
	world = lf_world_new(config, hooks, assets, maps, blocks, woods, clock);
	g_assert_true(lf_world_teleport_map_pixel(world, 70, 70, LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	lf_overworld_get_wod_stats(lf_world_get_overworld(world), &stats);
	g_assert_cmpuint(stats.locations, ==, 1);
	g_assert_cmpuint(stats.missing, ==, 0);
	g_assert_cmpuint(stats.doors, ==, 2);

	scene = lf_overworld_get_pixel_scene(lf_world_get_overworld(world), 70, 70);
	g_assert_nonnull(scene);
	keys = g_hash_table_new(g_str_hash, g_str_equal);
	first = NULL;
	second = NULL;
	for (i = 0; i < lf_scene_get_object_count(scene); i++) {
		LfSceneObject *o = lf_scene_get_object(scene, i);

		if (lf_scene_object_get_interior(o) == NULL)
			continue;
		g_hash_table_add(keys, (gpointer)lf_scene_object_get_interior(o));
		if (first == NULL)
			first = o;
		else
			second = o;
	}
	g_assert_nonnull(first);
	g_assert_nonnull(second);
	g_assert_cmpuint(g_hash_table_size(keys), ==, 2);
	g_assert_true(g_hash_table_contains(keys, "wod:70,70:0.0:WODFARM.RMB:1"));
	g_assert_true(g_hash_table_contains(keys, "wod:70,70:0.1:WODFARM.RMB:1"));
	g_assert_cmpuint(lf_scene_object_get_load_id(first), !=, lf_scene_object_get_load_id(second));

	g_clear_object(&world);
	lf_td_rm_rf(root);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/wod-locations/prefab/every-type", test_prefab_every_type);
	g_test_add_func("/wod-locations/prefab/malformed", test_prefab_malformed);
	g_test_add_func("/wod-locations/placements/read", test_placements);
	g_test_add_func("/wod-locations/placements/malformed", test_placements_malformed);
	g_test_add_func("/wod-locations/placement/matrix", test_placement_matrix);
	g_test_add_func("/wod-locations/terrain/shape", test_shape_terrain);
	g_test_add("/wod-locations/vfs/index", Fixture, NULL, fixture_setup, test_vfs_index,
	           fixture_teardown);
	g_test_add("/wod-locations/overworld/streaming", Fixture, NULL, fixture_setup, test_streaming,
	           fixture_teardown);
	g_test_add_func("/wod-locations/terrain/docks", test_shape_docks);
	g_test_add_func("/wod-locations/terrain/dock-edge", test_dock_edge);
	g_test_add("/wod-locations/terrain/dock-measured", Fixture, NULL, fixture_setup, test_dock_measured,
	           fixture_teardown);
	g_test_add_func("/wod-locations/roads/fit", test_roads);
	g_test_add_func("/wod-locations/roads/ribbon", test_road_ribbon);
	g_test_add_func("/wod-locations/buildings/keys", test_keys);
	g_test_add_func("/wod-locations/buildings/farm", test_farm_buildings);
	g_test_add_func("/wod-locations/buildings/two-blocks", test_farm_two_blocks);
	g_test_add("/wod-locations/overworld/overlap-and-missing", Fixture, NULL, fixture_setup,
	           test_overlap_and_missing, fixture_teardown);
	return g_test_run();
}
