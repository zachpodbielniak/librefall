/*
 * test-m7-polish.c - M7 polish (U7.4): the automap's walls, the town
 * map's centre, book prices, shoplifting and NPC queries from scripts,
 * keys through the input system
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: synthetic geometry, invented BOK files (no Bethesda text),
 * the session fixture of tests/fixtures/lf-test-session.h with the M6
 * town data, a fake input reader.  The windowed side (the screenshots
 * of every window in both skins, the keys pressed in the real game) is
 * tests/window/m7-polish.lua and m7-polish-modern.lua; the user's
 * BOOKS directory is checked by make test-arena2
 * (/arena2/m7/polish/books).
 */

#include <librefall.h>

#include <libregnum.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-items.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-world.h"
#include "fixtures/lf-test-writer.h"
#include "economy/lf-economy-private.h"
#include "items/lf-items-private.h"

#define EPS (1e-4f)

/* ------------------------------------------------------------------ */
/* the dungeon automap                                                 */
/* ------------------------------------------------------------------ */

/*
 * A wall 4 m long along X, 3 m high: its band runs along X at the top,
 * half the width either side of the wall's plane; a vertical sliver
 * (no horizontal extent) and a zero width have no band.
 */
static void
test_wall_footprint(void)
{
	const gfloat wall[9] = { 0.0f, 0.0f, 0.0f, 4.0f, 0.0f, 0.0f, 0.0f, 3.0f, 0.0f };
	const gfloat sliver[9] = { 1.0f, 0.0f, 1.0f, 1.0f, 2.0f, 1.0f, 1.0f, 3.0f, 1.0f };
	gfloat quad[12];
	gfloat min_x;
	gfloat max_x;
	guint i;

	g_assert_true(lf_automap_wall_footprint(wall, 0.5f, quad));
	min_x = quad[0];
	max_x = quad[0];
	for (i = 0; i < 4; i++) {
		g_assert_cmpfloat_with_epsilon(quad[i * 3u + 1u], 3.0f, EPS);
		g_assert_cmpfloat_with_epsilon(fabsf(quad[i * 3u + 2u]), 0.25f, EPS);
		min_x = MIN(min_x, quad[i * 3u]);
		max_x = MAX(max_x, quad[i * 3u]);
	}
	g_assert_cmpfloat_with_epsilon(min_x, 0.0f, EPS);
	g_assert_cmpfloat_with_epsilon(max_x, 4.0f, EPS);
	/* the corners go round the band: opposite sides of the wall */
	g_assert_cmpfloat(quad[2] * quad[8], <, 0.0f);

	g_assert_false(lf_automap_wall_footprint(sliver, 0.5f, quad));
	g_assert_false(lf_automap_wall_footprint(wall, 0.0f, quad));
	g_assert_false(lf_automap_wall_footprint(wall, NAN, quad));
}

/* a vertical wall quad from (x0, z0) to (x1, z1), 3 m high, its own segment */
static guint
add_wall(
	LfAutomapGeometry *geometry,
	gfloat             x0,
	gfloat             z0,
	gfloat             x1,
	gfloat             z1
){
	const gfloat a[3] = { x0, 0.0f, z0 };
	const gfloat b[3] = { x1, 0.0f, z1 };
	const gfloat c[3] = { x1, 3.0f, z1 };
	const gfloat d[3] = { x0, 3.0f, z0 };
	guint segment;

	segment = lf_automap_geometry_new_segment(geometry);
	lf_automap_geometry_add_triangle(geometry, segment, a, b, c, LF_AUTOMAP_SURFACE_WALL);
	lf_automap_geometry_add_triangle(geometry, segment, a, c, d, LF_AUTOMAP_SURFACE_WALL);
	return segment;
}

/*
 * A 10 x 10 m room, the player in its middle looking north (+Z): the
 * view fan sees the north wall; the ring round the player (DFU reveals
 * the whole room model) also finds the south wall behind and the side
 * walls, but not the wall of the next room 20 m away behind it.
 */
static void
test_room_ring(void)
{
	g_autoptr(LfAutomapGeometry) geometry = NULL;
	g_autoptr(LfAutomap) automap = NULL;
	const gfloat floor_a[3] = { -5.0f, 0.0f, -5.0f };
	const gfloat floor_b[3] = { 5.0f, 0.0f, -5.0f };
	const gfloat floor_c[3] = { 5.0f, 0.0f, 5.0f };
	const gfloat floor_d[3] = { -5.0f, 0.0f, 5.0f };
	const gfloat eye[3] = { 0.0f, 1.6f, 0.0f };
	guint floor_segment;
	guint north;
	guint south;
	guint east;
	guint west;
	guint far_south;

	geometry = lf_automap_geometry_new();
	floor_segment = lf_automap_geometry_new_segment(geometry);
	lf_automap_geometry_add_triangle(geometry, floor_segment, floor_a, floor_b, floor_c,
	                                 LF_AUTOMAP_SURFACE_FLOOR);
	lf_automap_geometry_add_triangle(geometry, floor_segment, floor_a, floor_c, floor_d,
	                                 LF_AUTOMAP_SURFACE_FLOOR);
	north = add_wall(geometry, -5.0f, 5.0f, 5.0f, 5.0f);
	south = add_wall(geometry, -5.0f, -5.0f, 5.0f, -5.0f);
	east = add_wall(geometry, 5.0f, -5.0f, 5.0f, 5.0f);
	west = add_wall(geometry, -5.0f, -5.0f, -5.0f, 5.0f);
	far_south = add_wall(geometry, -5.0f, -25.0f, 5.0f, -25.0f);

	automap = lf_automap_new();
	lf_automap_set_space(automap, "dungeon:9,9", geometry, NULL);
	g_assert_cmpuint(lf_automap_scan(automap, eye, 0.0f, 0.0f, NULL), >=, 5);
	g_assert_true(lf_automap_is_revealed(automap, floor_segment));
	g_assert_true(lf_automap_is_revealed(automap, north));
	g_assert_true(lf_automap_is_revealed(automap, south));
	g_assert_true(lf_automap_is_revealed(automap, east));
	g_assert_true(lf_automap_is_revealed(automap, west));
	g_assert_true(lf_automap_is_visited(automap, south));
	/* the south wall stops the ring; the next room is beyond reach anyway */
	g_assert_false(lf_automap_is_revealed(automap, far_south));
	g_assert_cmpfloat(LF_AUTOMAP_RAY_ROOM, <, 25.0f);
}

/* ------------------------------------------------------------------ */
/* the town map                                                        */
/* ------------------------------------------------------------------ */

/*
 * The town map opens on the town (the layout's centre), north up, at
 * the scale that fits the layout in the view: a big city is shown
 * whole (never below the zoom range), a hamlet grows to at most 4; a
 * view without a size keeps scale 1.  Focusing the player needs one.
 */
static void
test_town_view(void)
{
	g_autoptr(LfUiAutomapView) view = NULL;
	g_autoptr(LfExteriorAutomap) city = NULL;
	g_autoptr(LfExteriorAutomap) hamlet = NULL;
	const gfloat origin[3] = { 0.0f, 0.0f, 0.0f };
	guint width;
	guint height;
	gfloat px;
	gfloat py;
	gfloat scale;
	gfloat rotation;

	city = lf_exterior_automap_new("Invented City", 8, 8);
	hamlet = lf_exterior_automap_new("Invented Hamlet", 1, 1);
	view = (LfUiAutomapView *)g_object_new(LF_TYPE_UI_AUTOMAP_VIEW, NULL);

	/* no size yet: the centre at scale 1 */
	lf_ui_automap_view_show_exterior(view, city, origin);
	lf_exterior_automap_get_image_size(city, &width, &height);
	lf_ui_automap_view_get_exterior_view(view, &px, &py, &scale, &rotation);
	g_assert_cmpfloat_with_epsilon(px, (gfloat)width * 0.5f, EPS);
	g_assert_cmpfloat_with_epsilon(py, (gfloat)height * 0.5f, EPS);
	g_assert_cmpfloat_with_epsilon(scale, 1.0f, EPS);
	g_assert_cmpfloat_with_epsilon(rotation, 0.0f, EPS);
	g_assert_false(lf_ui_automap_view_focus_player(view));

	/* the classic view (318 x 169): the whole city, centred */
	lf_ui_frame_set_size(LF_UI_FRAME(view), 318.0f, 169.0f);
	lf_ui_automap_view_rotate_exterior(view, 45.0f);
	lf_ui_automap_view_pan_exterior(view, 30.0f, 10.0f);
	lf_ui_automap_view_reset_exterior(view);
	lf_ui_automap_view_get_exterior_view(view, &px, &py, &scale, &rotation);
	g_assert_cmpfloat_with_epsilon(px, (gfloat)width * 0.5f, EPS);
	g_assert_cmpfloat_with_epsilon(py, (gfloat)height * 0.5f, EPS);
	g_assert_cmpfloat_with_epsilon(rotation, 0.0f, EPS);
	g_assert_cmpfloat_with_epsilon(scale,
	                               MAX(LF_UI_AUTOMAP_VIEW_EXTERIOR_ZOOM_MIN,
	                                   MIN(318.0f / (gfloat)width, 169.0f / (gfloat)height)),
	                               EPS);
	g_assert_cmpfloat(scale * (gfloat)height, <=, 169.0f + EPS);

	/* a hamlet is enlarged, but no further than the fit limit */
	lf_ui_automap_view_show_exterior(view, hamlet, origin);
	lf_exterior_automap_get_image_size(hamlet, &width, &height);
	lf_ui_automap_view_get_exterior_view(view, &px, &py, &scale, NULL);
	g_assert_cmpfloat_with_epsilon(px, (gfloat)width * 0.5f, EPS);
	g_assert_cmpfloat(scale, >, 1.0f);
	g_assert_cmpfloat(scale, <=, LF_UI_AUTOMAP_VIEW_EXTERIOR_FIT_MAX + EPS);
}

/* ------------------------------------------------------------------ */
/* books                                                               */
/* ------------------------------------------------------------------ */

/* an invented BOK file whose first bytes (the title) seed its price */
static GBytes *
invented_book(const gchar *title)
{
	GByteArray *b;
	const gchar page[] = "Invented words\xf6";

	b = g_byte_array_new();
	lf_tw_fixed(b, title, 64);
	lf_tw_fixed(b, "Nobody", 64);
	lf_tw_zeros(b, 8);
	lf_tw_zeros(b, 88);
	lf_tw_u32(b, 99999);       /* the header price classic ignores */
	lf_tw_zeros(b, 6);
	lf_tw_u16(b, 1);
	lf_tw_u32(b, LF_BOOK_HEADER_SIZE + 4);
	lf_tw_bytes(b, page, sizeof(page) - 1);
	return g_byte_array_free_to_bytes(b);
}

/* writes an invented book as @dir/@name */
static void
write_book(
	const gchar *dir,
	const gchar *name,
	const gchar *title
){
	g_autoptr(GBytes) bytes = NULL;
	g_autofree gchar *path = NULL;
	gsize size;
	gconstpointer data;

	bytes = invented_book(title);
	data = g_bytes_get_data(bytes, &size);
	path = g_build_filename(dir, name, NULL);
	g_assert_true(g_file_set_contents(path, (const gchar *)data, (gssize)size, NULL));
}

/* the price lf_book_file_get_price() gives an invented book */
static guint
invented_price(const gchar *title)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfBookFile) file = NULL;
	g_autoptr(GError) error = NULL;

	bytes = invented_book(title);
	file = lf_book_file_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	return lf_book_file_get_price(file);
}

/*
 * The catalog by hand: ordered ids, replacement, lookups, the id range,
 * random picks, and applying a book to an item; an empty catalog draws
 * no number from the random source.
 */
static void
test_catalog(void)
{
	g_autoptr(LfBookCatalog) catalog = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfRandom) twin = NULL;
	g_autoptr(LfItem) book = NULL;
	g_autoptr(LfItem) sword = NULL;
	g_autoptr(LfItemTemplateTable) templates = NULL;
	const gchar *title;
	guint price;
	guint i;
	gint id;

	catalog = lf_book_catalog_new();
	random = lf_random_new(5);
	twin = lf_random_new(5);
	templates = lf_ti_template_table();

	/* empty: nothing to pick, the stream untouched */
	book = lf_item_new(templates, LF_ITEM_GROUP_BOOKS, 0, NULL);
	g_assert_nonnull(book);
	g_assert_cmpint(lf_book_catalog_random_id(catalog, random), ==, -1);
	g_assert_false(lf_book_catalog_apply_random(catalog, book, random));
	g_assert_cmpint(lf_random_range(random, 0, 1000000), ==, lf_random_range(twin, 0, 1000000));

	g_assert_true(lf_book_catalog_add(catalog, 40, 512, "Invented Forty"));
	g_assert_true(lf_book_catalog_add(catalog, 3, 300, "Invented Three"));
	g_assert_true(lf_book_catalog_add(catalog, 17, 800, NULL));
	g_assert_false(lf_book_catalog_add(catalog, -1, 400, "negative"));
	g_assert_false(lf_book_catalog_add(catalog, 256, 400, "beyond a byte"));
	g_assert_cmpuint(lf_book_catalog_get_count(catalog), ==, 3);
	g_assert_cmpint(lf_book_catalog_get_id(catalog, 0), ==, 3);
	g_assert_cmpint(lf_book_catalog_get_id(catalog, 1), ==, 17);
	g_assert_cmpint(lf_book_catalog_get_id(catalog, 2), ==, 40);
	g_assert_cmpint(lf_book_catalog_get_id(catalog, 3), ==, -1);

	/* a second add replaces */
	g_assert_true(lf_book_catalog_add(catalog, 40, 640, "Invented Forty, revised"));
	g_assert_cmpuint(lf_book_catalog_get_count(catalog), ==, 3);
	g_assert_true(lf_book_catalog_lookup(catalog, 40, &price, &title));
	g_assert_cmpuint(price, ==, 640);
	g_assert_cmpstr(title, ==, "Invented Forty, revised");
	g_assert_true(lf_book_catalog_lookup(catalog, 17, NULL, &title));
	g_assert_null(title);
	g_assert_false(lf_book_catalog_lookup(catalog, 5, &price, NULL));

	/* applying: the message and the value */
	g_assert_true(lf_book_catalog_apply(catalog, book, 3));
	g_assert_cmpint(lf_item_get_message(book), ==, 3);
	g_assert_cmpint(lf_item_get_value(book), ==, 300);
	g_assert_false(lf_book_catalog_apply(catalog, book, 99));
	g_assert_cmpint(lf_item_get_message(book), ==, 3);
	sword = lf_item_new(templates, LF_ITEM_GROUP_WEAPONS, 0, NULL);
	g_assert_nonnull(sword);
	g_assert_false(lf_book_catalog_apply(catalog, sword, 3));
	g_assert_false(lf_book_catalog_apply_random(catalog, sword, random));

	/* random picks are catalog books, every one in time */
	{
		gboolean seen[3] = { FALSE, FALSE, FALSE };

		for (i = 0; i < 200; i++) {
			g_assert_true(lf_book_catalog_apply_random(catalog, book, random));
			id = lf_item_get_message(book);
			g_assert_true(lf_book_catalog_lookup(catalog, id, &price, NULL));
			g_assert_cmpint(lf_item_get_value(book), ==, (gint)price);
			seen[id == 3 ? 0 : id == 17 ? 1 : 2] = TRUE;
		}
		g_assert_true(seen[0] && seen[1] && seen[2]);
	}
}

/*
 * A BOOKS directory: BOKnnnnn.TXT in any case is read, other names are
 * skipped, a broken book is skipped with a warning; a missing directory
 * is an error.
 */
static void
test_catalog_directory(void)
{
	g_autoptr(LfBookCatalog) catalog = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *missing = NULL;
	g_autofree gchar *broken = NULL;
	const gchar *title;
	guint price;

	dir = g_dir_make_tmp("lf-m7-books-XXXXXX", &error);
	g_assert_no_error(error);
	write_book(dir, "BOK00003.TXT", "Invented Almanac");
	write_book(dir, "bok00010.txt", "Invented Ledger");
	write_book(dir, "BOK1.TXT", "too short a name");
	write_book(dir, "BOK00999.TXT", "beyond a byte");
	write_book(dir, "NOTES.TXT", "not a book name");
	broken = g_build_filename(dir, "BOK00004.TXT", NULL);
	g_assert_true(g_file_set_contents(broken, "short", -1, NULL));

	catalog = lf_book_catalog_new();
	g_test_expect_message(G_LOG_DOMAIN, G_LOG_LEVEL_WARNING, "books: *BOK00004.TXT skipped*");
	g_assert_cmpuint(lf_book_catalog_load_directory(catalog, dir, &error), ==, 2);
	g_test_assert_expected_messages();
	g_assert_no_error(error);
	g_assert_cmpuint(lf_book_catalog_get_count(catalog), ==, 2);
	g_assert_true(lf_book_catalog_lookup(catalog, 3, &price, &title));
	g_assert_cmpstr(title, ==, "Invented Almanac");
	g_assert_cmpuint(price, ==, invented_price("Invented Almanac"));
	g_assert_cmpuint(price, >=, 300);
	g_assert_cmpuint(price, <=, 800);
	g_assert_true(lf_book_catalog_lookup(catalog, 10, &price, &title));
	g_assert_cmpstr(title, ==, "Invented Ledger");

	missing = g_build_filename(dir, "nowhere", NULL);
	g_assert_cmpuint(lf_book_catalog_load_directory(catalog, missing, &error), ==, 0);
	g_assert_nonnull(error);

	lf_td_rm_rf(dir);
}

/* ------------------------------------------------------------------ */
/* the session fixture: a town with shops                              */
/* ------------------------------------------------------------------ */

typedef struct {
	LfTsWorld   world;
	LfSession  *session;
	LfPlayer   *player;      /* borrowed */
	LfEconomy  *economy;     /* borrowed */
} Town;

/* @data: TRUE adds a BOOKS directory with two invented books */
static void
town_setup(
	Town          *t,
	gconstpointer  data
){
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(GError) error = NULL;
	GPtrArray *classes;
	LfCareer *career;
	LfWorld *world;
	LfArrivalPoint arrival;

	lf_ts_world_setup(&t->world);
	g_free(lf_tl_make_spaces_world(t->world.root));
	lf_tm_add_m3_data(t->world.arena2);
	lf_tm6_add_m6_data(t->world.arena2);
	if (GPOINTER_TO_INT(data)) {
		g_autofree gchar *books = NULL;

		books = g_build_filename(t->world.arena2, "BOOKS", NULL);
		g_assert_cmpint(g_mkdir_with_parents(books, 0755), ==, 0);
		write_book(books, "BOK00007.TXT", "Invented Bestiary");
		write_book(books, "BOK00021.TXT", "Invented Travels");
	}
	t->session = lf_ts_world_new_session(&t->world);
	classes = lf_session_get_classes(t->session);
	career = (LfCareer *)g_ptr_array_index(classes, LF_TM_QUICK_CLASS_INDEX);
	player = lf_player_new_quick("Polisher", career, NULL, lf_session_get_random(t->session));
	lf_session_set_player(t->session, player);
	t->player = lf_session_get_player(t->session);
	t->economy = lf_session_get_economy(t->session);

	/* into the fixture's town at noon (the shops trade) */
	world = lf_session_get_world(t->session);
	g_assert_true(lf_world_teleport_map_pixel(world, LF_TS_TOWN_X, LF_TS_TOWN_Y, LF_ARRIVAL_ORIGIN,
	                                          &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(t->session, arrival.position);
	lf_world_update(world, arrival.position, 0.0, NULL);
	lf_world_time_set(lf_session_get_world_time(t->session), 405, 2, 3, 12, 0, 0.0);
	lf_world_time_poll_changes(lf_session_get_world_time(t->session));
}

static void
town_teardown(
	Town          *t,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&t->session);
	lf_ts_world_teardown(&t->world);
}

/*
 * A bookseller of a town whose install has books sells catalog books at
 * their files' prices; buying one costs a few hundred gold, not the
 * template's price.
 */
static void
test_bookseller(
	Town          *t,
	gconstpointer  data
){
	g_autoptr(LfItemCollection) stock = NULL;
	LfBookCatalog *catalog;
	GSList *titles;
	guint books;
	guint i;
	gint unit;

	(void)data;
	titles = NULL;
	catalog = lf_book_catalog_for_session(t->session);
	g_assert_true(lf_book_catalog_for_session(t->session) == catalog);
	g_assert_cmpuint(lf_book_catalog_get_count(catalog), ==, 2);

	stock = lf_item_collection_new();
	lf_economy_stock_shop(t->session, lf_economy_get_random(t->economy), stock,
	                      LF_BUILDING_TYPE_BOOKSELLER, 20);
	books = 0;
	for (i = 0; i < lf_item_collection_get_count(stock); i++) {
		LfItem *item;
		guint price;

		item = lf_item_collection_get_item(stock, i);
		if (lf_item_get_group(item) != LF_ITEM_GROUP_BOOKS)
			continue;
		books++;
		g_assert_true(lf_item_get_message(item) == 7 || lf_item_get_message(item) == 21);
		g_assert_true(lf_book_catalog_lookup(catalog, lf_item_get_message(item), &price, NULL));
		g_assert_cmpint(lf_item_get_value(item), ==, (gint)price);
		/* books stack (DFU IsItemStackable), copies of one title only:
		 * one copy costs 2.2 x its value x the region at most */
		unit = lf_trade_get_price(t->session, item, LF_TRADE_MODE_BUY, 20, 0) /
		       MAX(lf_item_get_stack_count(item), 1);
		g_assert_cmpint(unit, >, 0);
		g_assert_cmpint(unit, <=, (gint)(price * 22u / 10u * 5u / 4u) + 1);
		g_assert_cmpint(unit, <, 2500);
		titles = g_slist_prepend(titles, GINT_TO_POINTER(lf_item_get_message(item)));
	}
	g_assert_cmpuint(books, >, 0);
	/* one stack per title */
	g_assert_cmpuint(g_slist_length(titles), ==, books);
	g_assert_cmpuint(books, <=, 2);
	g_slist_free(titles);
}

/* without a BOOKS directory books keep their template value (the
 * hermetic streams of the other suites do not change) */
static void
test_bookseller_without_books(
	Town          *t,
	gconstpointer  data
){
	g_autoptr(LfItemCollection) stock = NULL;
	const LfItemTemplate *template;
	guint books;
	guint i;

	(void)data;
	g_assert_cmpuint(lf_book_catalog_get_count(lf_book_catalog_for_session(t->session)), ==, 0);
	stock = lf_item_collection_new();
	lf_economy_stock_shop(t->session, lf_economy_get_random(t->economy), stock,
	                      LF_BUILDING_TYPE_BOOKSELLER, 20);
	books = 0;
	for (i = 0; i < lf_item_collection_get_count(stock); i++) {
		LfItem *item;

		item = lf_item_collection_get_item(stock, i);
		if (lf_item_get_group(item) != LF_ITEM_GROUP_BOOKS)
			continue;
		books++;
		template = lf_item_template_table_get_template(lf_session_get_item_templates(t->session),
		                                               lf_item_get_template_index(item));
		g_assert_nonnull(template);
		g_assert_cmpint(lf_item_get_value(item), ==, template->base_price);
	}
	g_assert_cmpuint(books, >, 0);
}

/* ------------------------------------------------------------------ */
/* scripts: shoplifting and people                                     */
/* ------------------------------------------------------------------ */

/* loads @source as a Lua script with the session; returns the host */
static LfModHost *
run_lua(
	Town        *t,
	const gchar *name,
	const gchar *source,
	gchar      **out_owner
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	LfModHost *host;

	path = g_build_filename(t->world.root, name, NULL);
	g_assert_true(g_file_set_contents(path, source, -1, NULL));
	host = lf_mod_host_new(t->world.config, t->world.hooks, NULL);
	lf_mod_host_set_session(host, t->session);
	*out_owner = lf_mod_host_load_script_file(host, path, &error);
	if (*out_owner == NULL)
		g_error("%s failed to load: %s", name, error->message);
	return host;
}

/* a Lua global of the script as a string (numbers and booleans as text) */
static gchar *
lua_global(
	LfModHost   *host,
	const gchar *owner,
	const gchar *name
){
	g_autoptr(GError) error = NULL;
	GValue value = G_VALUE_INIT;
	LrgScripting *scripting;
	gchar *text;

	scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner));
	g_assert_nonnull(scripting);
	g_assert_true(lrg_scripting_get_global(scripting, name, &value, &error));
	g_assert_no_error(error);
	if (G_VALUE_HOLDS_STRING(&value))
		text = g_value_dup_string(&value);
	else if (G_VALUE_HOLDS_BOOLEAN(&value))
		text = g_strdup(g_value_get_boolean(&value) ? "true" : "false");
	else
		text = g_strdup_value_contents(&value);
	if (G_IS_VALUE(&value))
		g_value_unset(&value);
	return text;
}

static gboolean
lua_available(void)
{
	return lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(),
	                                          LRG_SCRIPT_LANGUAGE_LUA);
}

static const gchar steal_script[] =
	"result = 'unset'\n"
	"local key = KEY\n"
	"local n = lf.economy.stock_count(key)\n"
	"local caught, away = 0, 0\n"
	"local first = lf.economy.stock_uid(key, 0)\n"
	"group = lf.economy.good_group(key, first)\n"
	"count = lf.economy.good_count(key, first)\n"
	"for i = 1, 40 do\n"
	"  if lf.economy.stock_count(key) == 0 then break end\n"
	"  local uid = lf.economy.stock_uid(key, 0)\n"
	"  if lf.economy.steal(key, uid) then caught = caught + 1 else away = away + 1 end\n"
	"end\n"
	"result = string.format('%d,%d,%d', n, caught, away)\n"
	"bad_uid = pcall(lf.economy.steal, key, '12345')\n"
	"bad_shop = pcall(lf.economy.steal, 4242, first)\n"
	"bad_arity = pcall(lf.economy.steal, key)\n"
	"no_game = pcall(lf.test.press_key, 'V')\n";

/*
 * lf.economy.steal() through lf_shop_steal(): forty attempts by a master
 * pickpocket, each tallied, most getting away; an unknown good, an unknown shop and missing arguments are errors;
 * lf.economy.good_group() names a good's group; lf.test.press_key()
 * needs the windowed game.
 */
static void
test_script_steal(
	Town          *t,
	gconstpointer  data
){
	g_autoptr(LfModHost) host = NULL;
	g_autofree gchar *owner = NULL;
	g_autofree gchar *source = NULL;
	g_autofree gchar *result = NULL;
	g_autofree gchar *group = NULL;
	g_auto(GStrv) parts = NULL;
	gchar *text;
	gint group_value;
	gint key;

	(void)data;
	if (!lua_available()) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	key = lf_tm6_add_building(t->session, LF_BUILDING_TYPE_GENERAL_STORE, 7, 7, 0, 20, 0, NULL);
	g_assert_true(lf_shop_is_open(lf_economy_get_shop(t->economy, key), t->session));

	/* a master pickpocket: most attempts get away (lf_shop_steal()'s
	 * outcomes themselves are /economy/shop/steal's) */
	lf_entity_set_skill(LF_ENTITY(t->player), LF_SKILL_PICKPOCKET, 100);
	{
		g_autofree gchar *key_text = NULL;
		g_auto(GStrv) pieces = NULL;

		key_text = g_strdup_printf("%d", key);
		pieces = g_strsplit(steal_script, "KEY", -1);
		source = g_strjoinv(key_text, pieces);
	}
	host = run_lua(t, "steal.lua", source, &owner);
	result = lua_global(host, owner, "result");
	parts = g_strsplit(result, ",", -1);
	g_assert_cmpuint(g_strv_length(parts), ==, 3);
	g_assert_cmpint(atoi(parts[0]), >, 0);
	g_assert_cmpint(atoi(parts[2]), >, 0);
	g_assert_cmpint(atoi(parts[1]) + atoi(parts[2]), >, 0);
	group = lua_global(host, owner, "group");
	g_assert_true(lf_enum_from_nick(LF_TYPE_ITEM_GROUP, group, &group_value));
	text = lua_global(host, owner, "count");
	g_assert_cmpint(atoi(text), >=, 1);
	g_free(text);
	text = lua_global(host, owner, "bad_uid");
	g_assert_cmpstr(text, ==, "false");
	g_free(text);
	text = lua_global(host, owner, "bad_shop");
	g_assert_cmpstr(text, ==, "false");
	g_free(text);
	text = lua_global(host, owner, "bad_arity");
	g_assert_cmpstr(text, ==, "false");
	g_free(text);
	text = lua_global(host, owner, "no_game");
	g_assert_cmpstr(text, ==, "false");
	g_free(text);
	g_assert_cmpint(lf_player_get_skill_uses(t->player, LF_SKILL_PICKPOCKET), >, 0);
}

static const gchar npc_script[] =
	"pos = lf.npc.position('4711')\n"
	"sight = lf.npc.in_sight('4711')\n"
	"bearing = lf.npc.bearing('4711')\n"
	"no_person = pcall(lf.npc.position, '4712')\n";

/*
 * lf.npc.position / in_sight / bearing on a person 4 m before the
 * player: the feet as "x,y,z", in sight, straight ahead; turning the
 * player round puts the person behind (|bearing| 180).
 */
static void
test_script_npc(
	Town          *t,
	gconstpointer  data
){
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(LfNpc) npc = NULL;
	g_autofree gchar *owner = NULL;
	g_autofree gchar *pos = NULL;
	g_autofree gchar *expected = NULL;
	g_autofree gchar *sight = NULL;
	g_autofree gchar *bearing = NULL;
	g_autofree gchar *missing = NULL;
	gfloat feet[3];
	gfloat at[3];

	(void)data;
	if (!lua_available()) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	lf_session_get_player_position(t->session, feet);
	lf_session_set_player_look(t->session, 0.0f, 0.0f);
	at[0] = feet[0];
	at[1] = feet[1];
	at[2] = feet[2] + 4.0f;
	npc = lf_npc_new(LF_NPC_KIND_STATIC, 4711);
	lf_npc_set_position(npc, at);
	lf_npc_manager_add(lf_session_get_npcs(t->session), npc);

	host = run_lua(t, "npc.lua", npc_script, &owner);
	pos = lua_global(host, owner, "pos");
	expected = g_strdup_printf("%.3f,%.3f,%.3f", (gdouble)at[0], (gdouble)at[1], (gdouble)at[2]);
	g_assert_cmpstr(pos, ==, expected);
	sight = lua_global(host, owner, "sight");
	g_assert_cmpstr(sight, ==, "true");
	bearing = lua_global(host, owner, "bearing");
	g_assert_cmpfloat(fabs(g_ascii_strtod(bearing, NULL)), <, 0.01);
	missing = lua_global(host, owner, "no_person");
	g_assert_cmpstr(missing, ==, "false");
}

/* ------------------------------------------------------------------ */
/* keys through the input system                                       */
/* ------------------------------------------------------------------ */

/* a reader with nothing held: only injected keys are down */
static gboolean
nothing_held(
	LfInputDevice device,
	gint          code,
	gpointer      user_data
){
	(void)device;
	(void)code;
	(void)user_data;
	return FALSE;
}

typedef struct {
	GPtrArray *presses;   /* "action:1" / "action:0" */
	gboolean   consume;
} Seen;

static gboolean
on_action(
	LfHookEvent *event,
	gpointer     user_data
){
	Seen *seen;

	seen = (Seen *)user_data;
	g_ptr_array_add(seen->presses,
	                g_strdup_printf("%s:%d", lf_hook_event_get_string(event, "action"),
	                                lf_hook_event_get_boolean(event, "pressed", FALSE) ? 1 : 0));
	return seen->consume;
}

/* whether @seen holds @entry */
static gboolean
seen_has(
	Seen        *seen,
	const gchar *entry
){
	guint i;

	for (i = 0; i < seen->presses->len; i++)
		if (g_strcmp0(g_ptr_array_index(seen->presses, i), entry) == 0)
			return TRUE;
	return FALSE;
}

/*
 * V, M, L, I and F5 injected one poll each press their default actions
 * (nameplates, the automaps, the quest journal, the inventory, the
 * camera toggle) for exactly one poll and fire input-action as the
 * keyboard does.  RightShift and V together still press nameplates:
 * the travel map has no key.  A held injection stays down for its polls; a consumed
 * press is invisible; unknown key names are refused.
 */
static void
test_input_inject(void)
{
	static const struct {
		const gchar *key;
		const gchar *action;
	} keys[] = {
		{ "V", "nameplates" },
		{ "M", "automap" },
		{ "L", "quest-journal" },
		{ "I", "inventory" },
		{ "F5", "toggle-camera" },
	};
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfInput) input = NULL;
	Seen seen;
	guint i;
	guint p;

	config = lf_config_new();
	hooks = lf_hook_bus_new();
	input = lf_input_new(config, hooks);
	lf_input_set_reader(input, nothing_held, NULL, NULL);
	seen.presses = g_ptr_array_new_with_free_func(g_free);
	seen.consume = FALSE;
	lf_hook_bus_connect(hooks, LF_HOOK_INPUT_ACTION, on_action, &seen, NULL, 0);

	for (i = 0; i < G_N_ELEMENTS(keys); i++) {
		g_autofree gchar *down = NULL;
		g_autofree gchar *up = NULL;

		g_assert_true(lf_input_inject_key(input, keys[i].key, 1));
		g_assert_cmpuint(lf_input_get_injected_count(input), ==, 1);
		lf_input_poll(input);
		g_assert_true(lf_input_was_pressed(input, keys[i].action));
		g_assert_true(lf_input_is_down(input, keys[i].action));
		g_assert_cmpuint(lf_input_get_injected_count(input), ==, 0);
		lf_input_poll(input);
		g_assert_false(lf_input_was_pressed(input, keys[i].action));
		g_assert_false(lf_input_is_down(input, keys[i].action));
		down = g_strdup_printf("%s:1", keys[i].action);
		up = g_strdup_printf("%s:0", keys[i].action);
		g_assert_true(seen_has(&seen, down));
		g_assert_true(seen_has(&seen, up));
	}

	/* V is nameplates even with Right Shift held; the travel map has no key */
	g_assert_true(lf_input_inject_key(input, "RightShift", 1));
	g_assert_true(lf_input_inject_key(input, "V", 1));
	lf_input_poll(input);
	g_assert_true(lf_input_was_pressed(input, "nameplates"));
	g_assert_true(lf_input_is_down(input, "nameplates"));
	g_assert_false(lf_input_was_pressed(input, "travel-map"));
	g_assert_false(lf_input_is_down(input, "travel-map"));
	lf_input_poll(input);
	g_assert_false(lf_input_was_pressed(input, "nameplates"));
	g_assert_false(lf_input_is_down(input, "nameplates"));
	g_assert_false(lf_input_is_down(input, "travel-map"));

	/* held for three polls: one press, down three times */
	g_assert_true(lf_input_inject_key(input, "W", 3));
	g_assert_true(lf_input_inject_key(input, "W", 2));   /* the longer stays */
	for (p = 0; p < 3; p++) {
		lf_input_poll(input);
		g_assert_true(lf_input_is_down(input, "move-forward"));
		g_assert_cmpint(lf_input_was_pressed(input, "move-forward"), ==, p == 0);
	}
	lf_input_poll(input);
	g_assert_false(lf_input_is_down(input, "move-forward"));

	/* a mouse button by name; a consumed press does not reach the game */
	seen.consume = TRUE;
	g_assert_true(lf_input_inject_key(input, "MouseLeft", 1));
	lf_input_poll(input);
	g_assert_false(lf_input_was_pressed(input, "attack"));
	g_assert_true(seen_has(&seen, "attack:1"));
	seen.consume = FALSE;
	lf_input_poll(input);

	/* refusals and the minimum hold */
	g_assert_false(lf_input_inject_key(input, "NoSuchKey", 1));
	g_assert_cmpuint(lf_input_get_injected_count(input), ==, 0);
	lf_input_inject_key(input, "B", 0);
	lf_input_poll(input);
	g_assert_true(lf_input_was_pressed(input, "spellbook"));
	g_assert_cmpuint(lf_input_get_injected_count(input), ==, 0);

	g_ptr_array_unref(seen.presses);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/m7-polish/automap/wall-footprint", test_wall_footprint);
	g_test_add_func("/m7-polish/automap/room-ring", test_room_ring);
	g_test_add_func("/m7-polish/town-map/centre", test_town_view);
	g_test_add_func("/m7-polish/books/catalog", test_catalog);
	g_test_add_func("/m7-polish/books/directory", test_catalog_directory);
	g_test_add("/m7-polish/books/bookseller", Town, GINT_TO_POINTER(TRUE), town_setup,
	           test_bookseller, town_teardown);
	g_test_add("/m7-polish/books/without-books", Town, GINT_TO_POINTER(FALSE), town_setup,
	           test_bookseller_without_books, town_teardown);
	g_test_add("/m7-polish/script/steal", Town, GINT_TO_POINTER(FALSE), town_setup,
	           test_script_steal, town_teardown);
	g_test_add("/m7-polish/script/npc", Town, GINT_TO_POINTER(FALSE), town_setup,
	           test_script_npc, town_teardown);
	g_test_add_func("/m7-polish/input/inject", test_input_inject);

	return g_test_run();
}
