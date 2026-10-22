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
#include "world/lf-wod-locations-private.h"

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
	g_assert_cmpuint(lf_wod_locations_shape_terrain(index, 5, 5, heights, NULL, river, NULL), ==, 1);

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
	g_assert_cmpuint(lf_wod_locations_shape_terrain(index, 6, 5, heights, NULL, NULL, &classic), ==, 0);
	g_assert_cmpmem(heights, sizeof(gfloat) * HD * HD, before, sizeof(gfloat) * HD * HD);
	/* nowhere near: built */
	classic.x_max = 50.0f;
	g_assert_cmpuint(lf_wod_locations_shape_terrain(index, 6, 5, heights, before, NULL, &classic), ==, 1);
	/* the classic heights get the same target */
	g_assert_cmpfloat_with_epsilon(before[64 * HD + 64], heights[64 * HD + 64], 1e-6f);
	/* out of the map: nothing */
	g_assert_cmpuint(lf_wod_locations_shape_terrain(index, -1, 5, heights, NULL, NULL, NULL), ==, 0);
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
	g_test_add("/wod-locations/overworld/overlap-and-missing", Fixture, NULL, fixture_setup,
	           test_overlap_and_missing, fixture_teardown);
	return g_test_run();
}
