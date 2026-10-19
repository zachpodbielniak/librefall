/*
 * test-gates.c - Oblivion gates and custom dungeons (M13, U13.4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: the session cases use the synthetic world
 * (fixtures/lf-test-session.c, fixtures/lf-test-m3.c) whose dungeon
 * blocks are rewritten with enemy and treasure markers
 * (lf_tb_rdb_spawns()), so a plane has Daedra to hold.  Covered: the
 * scheduler's draws (determinism, the chance, offsets, the town pick),
 * the scaling and the rosters; plane generation (connectivity over many
 * seeds, the keep, the borders) and the refusals of a broken layout;
 * custom dungeons (their variant, refusals, entering, the space key, the
 * markers rewritten, the way back); in a session the scheduler opening
 * a gate on time and the same gate for the same seed, the announcement
 * and the hook, the cooldown, the option off; the portal's position,
 * walking in, the plane's Daedra scaled, the sigil and its warden, the
 * red look; taking the sigil (the reward, the gold, the close hook, the
 * count); raids near and out of sight, by the timer, raiders sent back;
 * the collapse; the save round trip inside a plane and the state's
 * refusals; lf.gates from Lua.
 */

#include <librefall.h>
#include <libregnum.h>
#include <math.h>
#include <string.h>

#include "fixtures/lf-test-blocks.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-writer.h"

/* the fixture's names: interior blocks and borders */
static const gchar * const interior_names[] = {
	"W0000005.RDB", "M0001023.RDB", "L0000003.RDB", "L0000004.RDB", "N0000001.RDB", NULL
};
static const gchar * const border_names[] = { "B0000012.RDB", "B0000013.RDB", NULL };

/* =========================================================================
 * Pure rules
 * ========================================================================= */

/* whether a gate is open (lf_gates_get_open() hands over a copy) */
static gboolean
gate_is_open(LfGates *gates)
{
	g_autoptr(LfGate) gate = NULL;

	gate = lf_gates_get_open(gates);
	return gate != NULL;
}

static void
test_schedule(void)
{
	guint opened;
	guint64 window;

	/* the same seed and window always draw the same */
	for (window = 0; window < 200; window++) {
		guint64 a;
		guint64 b;

		g_assert_cmpint(lf_gates_schedule_window(42, window, 600, 72 * 3600, &a), ==,
		                lf_gates_schedule_window(42, window, 600, 72 * 3600, &b));
		g_assert_cmpuint(a, ==, b);
		/* within the window's first nine tenths */
		g_assert_cmpuint(a, <, 72 * 3600 * 9 / 10);
	}

	/* the chance: 0 never, 1000 always, 600 about three in five */
	opened = 0;
	for (window = 0; window < 5000; window++) {
		g_assert_false(lf_gates_schedule_window(7, window, 0, 3600, NULL));
		g_assert_true(lf_gates_schedule_window(7, window, 1000, 3600, NULL));
		if (lf_gates_schedule_window(7, window, 600, 3600, NULL))
			opened++;
	}
	g_test_message("600 per mille: %u of 5000", opened);
	g_assert_cmpuint(opened, >, 2750);
	g_assert_cmpuint(opened, <, 3250);

	/* another seed draws other windows */
	opened = 0;
	for (window = 0; window < 200; window++) {
		if (lf_gates_schedule_window(1, window, 500, 3600, NULL) !=
		    lf_gates_schedule_window(2, window, 500, 3600, NULL))
			opened++;
	}
	g_assert_cmpuint(opened, >, 50);

	/* the town: in range, stable */
	for (window = 0; window < 100; window++) {
		g_assert_cmpuint(lf_gates_pick_town(9, window, 3, 7), <, 7);
		g_assert_cmpuint(lf_gates_pick_town(9, window, 3, 7), ==, lf_gates_pick_town(9, window, 3, 7));
	}
	g_assert_cmpuint(lf_gates_pick_town(9, 1, 3, 0), ==, 0);
}

static void
test_scale_and_rosters(void)
{
	const gint *roster;
	gdouble h1;
	gdouble d1;
	gdouble h2;
	gdouble d2;
	guint n;
	guint i;

	lf_gates_scale(1, 1, &h1, &d1);
	g_assert_cmpfloat(h1, ==, 1.0);
	g_assert_cmpfloat(d1, ==, 1.0);
	lf_gates_scale(11, 1, &h2, &d2);
	g_assert_cmpfloat_with_epsilon(h2, 1.4, 1e-9);
	g_assert_cmpfloat_with_epsilon(d2, 1.15, 1e-9);
	/* the raid form: each player past the first */
	lf_gates_scale(1, 4, &h2, &d2);
	g_assert_cmpfloat_with_epsilon(h2, 3.1, 1e-9);
	g_assert_cmpfloat_with_epsilon(d2, 1.3, 1e-9);
	/* 0 players is one */
	lf_gates_scale(0, 0, &h2, &d2);
	g_assert_cmpfloat(h2, ==, 1.0);

	/* rosters: only Daggerfall's daedra mobiles */
	for (i = 1; i <= 30; i++) {
		guint j;

		roster = lf_gates_roster_for_level((gint)i, &n);
		g_assert_cmpuint(n, >, 0);
		for (j = 0; j < n; j++) {
			gint id;

			id = roster[j];
			g_assert_true(id == 1 || (id >= 25 && id <= 27) || id == 29 || id == 31 || (id >= 35 && id <= 38));
		}
	}
	g_assert_cmpint(lf_gates_warden_for_level(1), ==, 27);
	g_assert_cmpint(lf_gates_warden_for_level(10), ==, 29);
	g_assert_cmpint(lf_gates_warden_for_level(20), ==, 31);
}

/* steps from the start to the block at (@x, @z) through interior blocks */
static gint
steps_to(
	LfCustomDungeon *plane,
	gint             x,
	gint             z
){
	g_autoptr(GArray) distance = NULL;
	g_autoptr(GArray) queue = NULL;
	const LfDungeonBlock *blocks;
	guint head;
	guint n;
	guint i;
	gint target;

	blocks = lf_custom_dungeon_get_blocks(plane, &n);
	distance = g_array_new(FALSE, FALSE, sizeof(gint));
	g_array_set_size(distance, n);
	queue = g_array_new(FALSE, FALSE, sizeof(guint));
	for (i = 0; i < n; i++) {
		g_array_index(distance, gint, i) = -1;
		if (blocks[i].is_starting_block) {
			g_array_index(distance, gint, i) = 0;
			g_array_append_val(queue, i);
		}
	}
	for (head = 0; head < queue->len; head++) {
		static const gint steps[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
		guint at;
		guint d;

		at = g_array_index(queue, guint, head);
		for (d = 0; d < 4; d++) {
			gint next;

			next = lf_custom_dungeon_find_block(plane, blocks[at].x + steps[d][0], blocks[at].z + steps[d][1]);
			if (next < 0 || g_array_index(distance, gint, next) >= 0 || g_str_has_prefix(blocks[next].block_name, "B"))
				continue;
			g_array_index(distance, gint, next) = g_array_index(distance, gint, at) + 1;
			g_array_append_val(queue, next);
		}
	}
	target = lf_custom_dungeon_find_block(plane, x, z);
	return target >= 0 ? g_array_index(distance, gint, target) : -1;
}

static void
test_plane_generation(void)
{
	guint32 seed;

	for (seed = 1; seed <= 300; seed++) {
		g_autoptr(LfCustomDungeon) plane = NULL;
		g_autoptr(LfCustomDungeon) again = NULL;
		g_autoptr(GError) error = NULL;
		const LfDungeonBlock *blocks;
		const LfDungeonBlock *same;
		guint interior;
		guint n;
		guint m;
		guint i;
		gint keep_x;
		gint keep_z;
		gint again_x;
		gint again_z;

		plane = lf_gates_generate_plane(seed, "plane-1", interior_names, border_names, 2 + seed % 7, &keep_x,
		                                &keep_z);
		g_assert_nonnull(plane);
		g_assert_true(lf_gates_plane_is_connected(plane, border_names, &error));
		g_assert_no_error(error);
		g_assert_true(lf_custom_dungeon_validate(plane, NULL, &error));
		g_assert_no_error(error);

		/* the number of interior blocks, the start at the origin */
		blocks = lf_custom_dungeon_get_blocks(plane, &n);
		interior = 0;
		for (i = 0; i < n; i++) {
			if (g_str_has_prefix(blocks[i].block_name, "B"))
				continue;
			interior++;
			if (blocks[i].is_starting_block) {
				g_assert_cmpint(blocks[i].x, ==, 0);
				g_assert_cmpint(blocks[i].z, ==, 0);
			}
		}
		g_assert_cmpuint(interior, ==, 2 + seed % 7);
		g_assert_cmpuint(n, >, interior);

		/* the keep is an interior block, not the start */
		i = (guint)lf_custom_dungeon_find_block(plane, keep_x, keep_z);
		g_assert_false(g_str_has_prefix(blocks[i].block_name, "B"));
		g_assert_false(blocks[i].is_starting_block);
		g_assert_cmpint(steps_to(plane, keep_x, keep_z), >=, 1);
		/* the farthest interior block from the start */
		for (i = 0; i < n; i++) {
			if (!g_str_has_prefix(blocks[i].block_name, "B"))
				g_assert_cmpint(steps_to(plane, blocks[i].x, blocks[i].z), <=, steps_to(plane, keep_x, keep_z));
		}

		/* the same seed, the same plane */
		again = lf_gates_generate_plane(seed, "plane-1", interior_names, border_names, 2 + seed % 7, &again_x,
		                                &again_z);
		same = lf_custom_dungeon_get_blocks(again, &m);
		g_assert_cmpuint(m, ==, n);
		g_assert_cmpint(again_x, ==, keep_x);
		g_assert_cmpint(again_z, ==, keep_z);
		for (i = 0; i < n; i++) {
			g_assert_cmpint(same[i].x, ==, blocks[i].x);
			g_assert_cmpint(same[i].z, ==, blocks[i].z);
			g_assert_cmpstr(same[i].block_name, ==, blocks[i].block_name);
		}
	}

	/* without borders the interior is still connected (edges open) */
	{
		g_autoptr(LfCustomDungeon) open = NULL;
		g_autoptr(GError) error = NULL;

		open = lf_gates_generate_plane(5, "plane-2", interior_names, NULL, 6, NULL, NULL);
		g_assert_true(lf_gates_plane_is_connected(open, NULL, &error));
		g_assert_no_error(error);
	}

	/* refusals */
	g_assert_null(lf_gates_generate_plane(1, "plane-3", NULL, border_names, 4, NULL, NULL));
	g_assert_null(lf_gates_generate_plane(1, "plane-3", interior_names, border_names, 1, NULL, NULL));
	g_assert_null(lf_gates_generate_plane(1, "bad tag!", interior_names, border_names, 4, NULL, NULL));
}

static void
test_plane_broken(void)
{
	g_autoptr(LfCustomDungeon) island = NULL;
	g_autoptr(LfCustomDungeon) open = NULL;
	g_autoptr(LfCustomDungeon) stray = NULL;
	g_autoptr(LfCustomDungeon) startless = NULL;
	g_autoptr(GError) error = NULL;

	/* an interior block nobody can walk to */
	island = lf_custom_dungeon_new("plane-9");
	g_assert_true(lf_custom_dungeon_add_block(island, 0, 0, TRUE, "W0000005.RDB"));
	g_assert_true(lf_custom_dungeon_add_block(island, 3, 3, FALSE, "L0000003.RDB"));
	g_assert_false(lf_gates_plane_is_connected(island, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_nonnull(strstr(error->message, "cannot be reached"));
	g_clear_error(&error);

	/* borders given, but an edge opens onto nothing */
	open = lf_custom_dungeon_new("plane-9");
	lf_custom_dungeon_add_block(open, 0, 0, TRUE, "W0000005.RDB");
	lf_custom_dungeon_add_block(open, 1, 0, FALSE, "B0000012.RDB");
	g_assert_false(lf_gates_plane_is_connected(open, border_names, &error));
	g_assert_nonnull(strstr(error->message, "opens onto nothing"));
	g_clear_error(&error);

	/* a border closing nothing */
	stray = lf_custom_dungeon_new("plane-9");
	lf_custom_dungeon_add_block(stray, 0, 0, TRUE, "W0000005.RDB");
	lf_custom_dungeon_add_block(stray, 1, 0, FALSE, "B0000012.RDB");
	lf_custom_dungeon_add_block(stray, -1, 0, FALSE, "B0000012.RDB");
	lf_custom_dungeon_add_block(stray, 0, 1, FALSE, "B0000012.RDB");
	lf_custom_dungeon_add_block(stray, 0, -1, FALSE, "B0000012.RDB");
	g_assert_true(lf_gates_plane_is_connected(stray, border_names, &error));
	lf_custom_dungeon_add_block(stray, 5, 5, FALSE, "B0000013.RDB");
	g_assert_false(lf_gates_plane_is_connected(stray, border_names, &error));
	g_assert_nonnull(strstr(error->message, "closes nothing"));
	g_clear_error(&error);

	/* no start */
	startless = lf_custom_dungeon_new("plane-9");
	lf_custom_dungeon_add_block(startless, 0, 0, FALSE, "W0000005.RDB");
	g_assert_false(lf_gates_plane_is_connected(startless, NULL, &error));
	g_clear_error(&error);
	g_assert_false(lf_custom_dungeon_validate(startless, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

static void
test_custom_dungeon_record(void)
{
	g_autoptr(LfCustomDungeon) dungeon = NULL;
	g_autoptr(LfCustomDungeon) copy = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GError) error = NULL;
	const LfDungeonBlock *blocks;
	const gint *roster;
	guint seen[3] = { 0, 0, 0 };
	guint n;
	guint i;

	g_assert_null(lf_custom_dungeon_new(NULL));
	g_assert_null(lf_custom_dungeon_new(""));
	g_assert_null(lf_custom_dungeon_new("a b"));
	g_assert_null(lf_custom_dungeon_new("a:b"));
	dungeon = lf_custom_dungeon_new("plane-4");
	g_assert_nonnull(dungeon);
	g_assert_cmpstr(lf_custom_dungeon_get_tag(dungeon), ==, "plane-4");

	/* blocks: names upper-cased, cells unique, one start */
	g_assert_true(lf_custom_dungeon_add_block(dungeon, 0, 0, TRUE, "w0000005.rdb"));
	g_assert_false(lf_custom_dungeon_add_block(dungeon, 0, 0, FALSE, "L0000003.RDB"));
	g_assert_false(lf_custom_dungeon_add_block(dungeon, 1, 0, TRUE, "L0000003.RDB"));
	g_assert_false(lf_custom_dungeon_add_block(dungeon, 1, 0, FALSE, ""));
	g_assert_false(lf_custom_dungeon_add_block(dungeon, 300, 0, FALSE, "L0000003.RDB"));
	for (i = 1; i < 20; i++)
		g_assert_true(lf_custom_dungeon_add_block(dungeon, (gint)i, 0, FALSE, "L0000003.RDB"));
	blocks = lf_custom_dungeon_get_blocks(dungeon, &n);
	g_assert_cmpuint(n, ==, 20);
	g_assert_cmpstr(blocks[0].block_name, ==, "W0000005.RDB");
	g_assert_cmpstr(blocks[19].block_name, ==, "L0000003.RDB");
	g_assert_cmpint(lf_custom_dungeon_find_block(dungeon, 7, 0), ==, 7);
	g_assert_cmpint(lf_custom_dungeon_find_block(dungeon, 7, 1), ==, -1);

	/* without a roster markers keep their enemies; then a hash of the id */
	g_assert_cmpint(lf_custom_dungeon_pick_enemy(dungeon, 12345), ==, -1);
	lf_custom_dungeon_add_roster(dungeon, 25);
	lf_custom_dungeon_add_roster(dungeon, 26);
	lf_custom_dungeon_add_roster(dungeon, 27);
	lf_custom_dungeon_add_roster(dungeon, -4);
	roster = lf_custom_dungeon_get_roster(dungeon, &n);
	g_assert_cmpuint(n, ==, 3);
	g_assert_cmpint(roster[2], ==, 27);
	for (i = 0; i < 300; i++) {
		gint mobile;

		mobile = lf_custom_dungeon_pick_enemy(dungeon, (guint64)i * 977u);
		g_assert_cmpint(mobile, ==, lf_custom_dungeon_pick_enemy(dungeon, (guint64)i * 977u));
		g_assert_true(mobile >= 25 && mobile <= 27);
		seen[mobile - 25]++;
	}
	g_assert_cmpuint(seen[0], >, 50);
	g_assert_cmpuint(seen[1], >, 50);
	g_assert_cmpuint(seen[2], >, 50);
	lf_custom_dungeon_set_override(dungeon, 99, 31);
	g_assert_cmpint(lf_custom_dungeon_pick_enemy(dungeon, 99), ==, 31);

	/* the variant, there and back */
	state = lf_custom_dungeon_to_variant(dungeon);
	copy = lf_custom_dungeon_new_from_variant(state, &error);
	g_assert_no_error(error);
	g_assert_nonnull(copy);
	g_assert_cmpstr(lf_custom_dungeon_get_tag(copy), ==, "plane-4");
	blocks = lf_custom_dungeon_get_blocks(copy, &n);
	g_assert_cmpuint(n, ==, 20);
	g_assert_true(blocks[0].is_starting_block);
	g_assert_cmpint(lf_custom_dungeon_pick_enemy(copy, 99), ==, 31);
	g_assert_cmpint(lf_custom_dungeon_pick_enemy(copy, 977), ==, lf_custom_dungeon_pick_enemy(dungeon, 977));
	lf_custom_dungeon_set_override(copy, 99, -1);
	g_assert_cmpint(lf_custom_dungeon_pick_enemy(copy, 99), !=, 31);

	/* refusals: not a dictionary, a bad tag, a taken cell, no start */
	{
		static const gchar * const broken[] = {
			"<'plane-1'>",
			"{'tag': <'bad tag'>, 'blocks': <@a(iibs) []>, 'roster': <@ai []>, 'overrides': <@a(ti) []>}",
			"{'tag': <'p'>, 'roster': <@ai []>, 'overrides': <@a(ti) []>}",
			"{'tag': <'p'>, 'blocks': <[(0, 0, true, 'A.RDB'), (0, 0, false, 'B.RDB')]>, 'roster': <@ai []>, "
			"'overrides': <@a(ti) []>}",
			"{'tag': <'p'>, 'blocks': <[(0, 0, false, 'A.RDB')]>, 'roster': <@ai []>, 'overrides': <@a(ti) []>}",
			"{'tag': <'p'>, 'blocks': <@a(iibs) []>, 'roster': <@ai []>, 'overrides': <@a(ti) []>}",
			NULL
		};

		for (i = 0; broken[i] != NULL; i++) {
			g_autoptr(GVariant) bad = NULL;
			g_autoptr(LfCustomDungeon) none = NULL;

			g_clear_error(&error);
			bad = g_variant_parse(NULL, broken[i], NULL, NULL, &error);
			g_assert_no_error(error);
			none = lf_custom_dungeon_new_from_variant(bad, &error);
			g_assert_null(none);
			g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		}
	}

	/* M19: the short text form a realm sends, there and back, and its refusals */
	{
		g_autofree gchar *text = NULL;
		g_autofree gchar *again = NULL;
		g_autoptr(LfCustomDungeon) parsed = NULL;
		static const gchar * const bad_texts[] = {
			"",
			"plane-1",
			"bad tag|0,0,1,A.RDB||",
			"p|0,0,1,A.RDB|",
			"p|0,0,2,A.RDB||",
			"p|0,0,1,A.RDB;0,0,0,B.RDB||",
			"p|0,0,0,A.RDB||",
			"p|200,0,1,A.RDB||",
			"p|x,0,1,A.RDB||",
			"p|0,0,1,A.RDB|-3|",
			"p|0,0,1,A.RDB||99",
			"p|0,0,1,A.RDB||99=x",
			NULL
		};

		g_clear_error(&error);
		text = lf_custom_dungeon_to_text(dungeon);
		g_assert_true(g_str_has_prefix(text, "plane-4|"));
		/* a plane of twenty blocks and its roster fit a world event's text */
		g_assert_cmpuint(strlen(text), <, 1024);
		parsed = lf_custom_dungeon_new_from_text(text, &error);
		g_assert_no_error(error);
		g_assert_nonnull(parsed);
		again = lf_custom_dungeon_to_text(parsed);
		g_assert_cmpstr(again, ==, text);
		blocks = lf_custom_dungeon_get_blocks(parsed, &n);
		g_assert_cmpuint(n, ==, 20);
		g_assert_true(blocks[0].is_starting_block);
		g_assert_cmpint(lf_custom_dungeon_pick_enemy(parsed, 99), ==, 31);
		g_assert_cmpint(lf_custom_dungeon_pick_enemy(parsed, 977), ==, lf_custom_dungeon_pick_enemy(dungeon, 977));
		for (i = 0; bad_texts[i] != NULL; i++) {
			g_autoptr(LfCustomDungeon) none = NULL;

			g_clear_error(&error);
			none = lf_custom_dungeon_new_from_text(bad_texts[i], &error);
			g_assert_null(none);
			g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		}
	}
}

/* =========================================================================
 * Session fixture
 * ========================================================================= */

typedef struct {
	LfTsWorld  world;
	LfSession *session;
	LfGates   *gates;
} Fx;

/* BLOCKS.BSA again, its dungeon blocks with enemy and treasure markers */
static void
markers_in_dungeon_blocks(const gchar *arena2)
{
	g_autoptr(LfBsaFile) bsa = NULL;
	g_autoptr(GPtrArray) names = NULL;
	g_autoptr(GPtrArray) records = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	guint i;

	path = g_build_filename(arena2, "BLOCKS.BSA", NULL);
	bsa = lf_bsa_file_new_from_file(path, &error);
	g_assert_no_error(error);
	names = g_ptr_array_new_with_free_func(g_free);
	records = g_ptr_array_new_with_free_func((GDestroyNotify)g_bytes_unref);
	for (i = 0; i < lf_bsa_file_get_count(bsa); i++) {
		const gchar *name;

		name = lf_bsa_file_get_record_name(bsa, i);
		g_ptr_array_add(names, g_strdup(name));
		if (g_str_has_suffix(name, ".RDB"))
			g_ptr_array_add(records, lf_tb_rdb_spawns());
		else
			g_ptr_array_add(records, lf_bsa_file_get_record(bsa, i));
	}
	g_clear_object(&bsa);
	bytes = lf_tw_bsa_names(names->len, (const gchar * const *)names->pdata, (GBytes * const *)records->pdata);
	g_assert_true(g_file_set_contents(path, g_bytes_get_data(bytes, NULL), (gssize)g_bytes_get_size(bytes), NULL));
}

static void
fx_setup(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;

	(void)data;
	lf_ts_world_setup(&f->world);
	lf_tm_add_m3_data(f->world.arena2);
	markers_in_dungeon_blocks(f->world.arena2);
	saves = g_build_filename(f->world.root, "saves", NULL);
	g_object_set(f->world.config, "debug-seed", 13, "saves-dir", saves, "debug-god-mode", TRUE, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	f->gates = lf_gates_get_for_session(f->session);
	g_assert_nonnull(f->gates);
	g_assert_true(lf_gates_attach(f->session) == f->gates);
	g_assert_true(lf_gates_get_session(f->gates) == f->session);
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
}

static LfWorld *
world(Fx *f)
{
	return lf_session_get_world(f->session);
}

static LfEntity *
player(Fx *f)
{
	return LF_ENTITY(lf_session_get_player(f->session));
}

/* out of the start dungeon into the street of Castle Test */
static void
go_outside(Fx *f)
{
	g_autoptr(GError) error = NULL;

	if (lf_world_get_space(world(f)) == LF_SPACE_EXTERIOR)
		return;
	g_assert_true(lf_world_exit_interior(world(f), &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(world(f)), ==, LF_SPACE_EXTERIOR);
}

/* advances the game clock by @hours and runs one gates step */
static void
pass_hours(
	Fx      *f,
	gdouble  hours
){
	lf_world_time_raise_time(lf_session_get_world_time(f->session), hours * 3600.0);
	lf_gates_update(f->gates);
}

typedef struct {
	guint  opened;
	guint  closed;
	gchar *reason;
	gchar *town;
	gint64 slain;
} HookSpy;

static gboolean
on_gate_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	HookSpy *spy;

	spy = (HookSpy *)user_data;
	if (lf_hook_event_get_point(event) == LF_HOOK_GATE_OPENED) {
		spy->opened++;
		g_free(spy->town);
		spy->town = g_strdup(lf_hook_event_get_string(event, "town"));
		g_assert_cmpint(lf_hook_event_get_int(event, "party-size", 0), ==, 1);
	} else {
		spy->closed++;
		g_free(spy->reason);
		spy->reason = g_strdup(lf_hook_event_get_string(event, "reason"));
		spy->slain = lf_hook_event_get_int(event, "slain", -1);
	}
	return FALSE;
}

/* =========================================================================
 * The scheduler in a session
 * ========================================================================= */

static void
test_session_scheduler(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfGate) gate = NULL;
	HookSpy spy;
	guint handlers[2];
	guint64 next;
	guint64 now;
	gint guard;

	(void)data;
	memset(&spy, 0, sizeof(spy));
	handlers[0] = lf_hook_bus_connect_full(f->world.hooks, LF_HOOK_GATE_OPENED, "test", on_gate_hook, &spy, NULL, 0);
	handlers[1] = lf_hook_bus_connect_full(f->world.hooks, LF_HOOK_GATE_CLOSED, "test", on_gate_hook, &spy, NULL, 0);

	/* --- off: Daggerfall's world, nothing opens --- */
	g_assert_false(lf_gates_is_enabled(f->gates));
	g_object_set(f->world.config, "gates-chance", 1000, "gates-interval-hours", 2, NULL);
	pass_hours(f, 30.0);
	g_assert_false(gate_is_open(f->gates));
	g_assert_cmpuint(spy.opened, ==, 0);

	/* --- on: the next opening is foretold, and comes on time --- */
	g_object_set(f->world.config, "gates-enabled", TRUE, NULL);
	lf_gates_update(f->gates);
	g_assert_true(lf_gates_get_next_opening(f->gates, &next));
	now = lf_world_time_to_seconds(lf_session_get_world_time(f->session));
	g_assert_cmpuint(next, >=, now);
	g_assert_cmpuint(next, <, now + 2 * 2 * 3600);
	for (guard = 0; guard < 16 && !gate_is_open(f->gates); guard++)
		pass_hours(f, 0.5);
	gate = lf_gates_get_open(f->gates);
	g_assert_nonnull(gate);
	g_assert_cmpuint(spy.opened, ==, 1);
	g_assert_cmpstr(spy.town, ==, LF_TS_TOWN_NAME);
	g_assert_cmpstr(gate->town, ==, LF_TS_TOWN_NAME);
	g_assert_cmpint(gate->map_x, ==, LF_TS_TOWN_X);
	g_assert_cmpint(gate->map_y, ==, LF_TS_TOWN_Y);
	g_assert_cmpint(gate->region, ==, 0);
	g_assert_cmpuint(gate->id, ==, 1);
	g_assert_cmpuint(gate->opened_at, >=, next);
	g_assert_cmpuint(gate->closes_at, ==, gate->opened_at + 168 * 3600);
	g_assert_cmpuint(gate->next_raid, ==, gate->opened_at + 12 * 3600);
	g_assert_cmpint(gate->level, >=, 1);
	g_assert_cmpstr(lf_gates_get_last_announcement(f->gates), ==, "An Oblivion gate has opened near Sentinel Docks");

	/* --- one at a time: windows go by while it stands --- */
	g_object_set(f->world.config, "gates-raid-hours", 0, NULL);
	pass_hours(f, 6.0);
	{
		g_autoptr(LfGate) same = NULL;

		same = lf_gates_get_open(f->gates);
		g_assert_cmpuint(same->id, ==, 1);
	}
	g_assert_cmpuint(spy.opened, ==, 1);

	/* --- closed: the cooldown keeps the next one away --- */
	g_assert_true(lf_gates_close(f->gates, LF_GATE_CLOSE_SCRIPT));
	g_assert_false(lf_gates_close(f->gates, LF_GATE_CLOSE_SCRIPT));
	g_assert_cmpuint(spy.closed, ==, 1);
	g_assert_cmpstr(spy.reason, ==, "script");
	g_assert_cmpuint(lf_gates_get_closed_count(f->gates), ==, 0);
	pass_hours(f, 47.0);
	g_assert_false(gate_is_open(f->gates));
	for (guard = 0; guard < 16 && !gate_is_open(f->gates); guard++)
		pass_hours(f, 1.0);
	{
		g_autoptr(LfGate) second = NULL;

		second = lf_gates_get_open(f->gates);
		g_assert_nonnull(second);
		g_assert_cmpuint(second->id, ==, 2);
	}

	/* --- a new game forgets it all --- */
	lf_gates_reset(f->gates);
	g_assert_false(gate_is_open(f->gates));
	g_assert_null(lf_gates_get_last_announcement(f->gates));

	lf_hook_bus_disconnect(f->world.hooks, handlers[0]);
	lf_hook_bus_disconnect(f->world.hooks, handlers[1]);
	g_free(spy.town);
	g_free(spy.reason);
}

/* the gate a fresh session of @seed opens after @hours, its open time */
static guint64
first_gate_of(
	guint     seed,
	LfGate  **out_gate
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autofree gchar *saves = NULL;
	LfTsWorld world;
	LfGates *gates;
	LfGate *gate;
	guint64 opened;
	gint guard;

	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	saves = g_build_filename(world.root, "saves", NULL);
	g_object_set(world.config, "debug-seed", seed, "saves-dir", saves, "gates-enabled", TRUE, "gates-chance", 500,
	             "gates-interval-hours", 3, NULL);
	session = lf_ts_world_new_session(&world);
	options = lf_new_game_options_new_from_config(world.config);
	g_assert_true(lf_new_game_start(session, options, &error));
	gates = lf_gates_get_for_session(session);
	gate = NULL;
	for (guard = 0; guard < 400 && gate == NULL; guard++) {
		lf_world_time_raise_time(lf_session_get_world_time(session), 1800.0);
		lf_gates_update(gates);
		gate = lf_gates_get_open(gates);
	}
	g_assert_nonnull(gate);
	opened = gate->opened_at;
	*out_gate = gate;
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
	return opened;
}

static void
test_session_determinism(void)
{
	g_autoptr(LfGate) a = NULL;
	g_autoptr(LfGate) b = NULL;
	g_autoptr(LfGate) c = NULL;
	guint64 when_a;
	guint64 when_b;
	guint64 when_c;
	guint seed;

	/* the same seed and the same game time: the same gate */
	when_a = first_gate_of(77, &a);
	when_b = first_gate_of(77, &b);
	g_assert_cmpuint(when_a, ==, when_b);
	g_assert_cmpstr(a->town, ==, b->town);
	g_assert_cmpuint(a->seed, ==, b->seed);
	g_assert_cmpuint(a->closes_at, ==, b->closes_at);

	/* some other seed opens at another time */
	when_c = when_a;
	for (seed = 78; seed < 90 && when_c == when_a; seed++) {
		g_clear_pointer(&c, lf_gate_unref);
		when_c = first_gate_of(seed, &c);
	}
	g_assert_cmpuint(when_c, !=, when_a);
}

/* =========================================================================
 * The portal and the plane
 * ========================================================================= */

/* the enemies of the active space whose mobile ids are daedra */
static guint
count_daedra(Fx *f)
{
	LfEntityManager *entities;
	guint count;
	guint i;

	entities = lf_session_get_entities(f->session);
	count = 0;
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity;
		gint id;

		entity = lf_entity_manager_get_entity(entities, i);
		if (!LF_IS_ENEMY(entity))
			continue;
		id = lf_enemy_get_mobile_id(LF_ENEMY(entity));
		g_assert_true(id == 1 || (id >= 25 && id <= 27) || id == 29 || id == 31 || (id >= 35 && id <= 38));
		count++;
	}
	return count;
}

static LfGate *
open_here(Fx *f)
{
	g_autoptr(GError) error = NULL;
	LfGate *gate;

	go_outside(f);
	gate = lf_gates_open_near_player(f->gates, &error);
	g_assert_no_error(error);
	g_assert_nonnull(gate);
	g_assert_cmpstr(gate->town, ==, LF_TS_TOWN_NAME);
	return gate;
}

static void
test_session_plane(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfGate) gate = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfColourGrade) look = NULL;
	g_autofree gchar *key = NULL;
	g_autofree gchar *layout = NULL;
	LfCustomDungeon *plane;
	LfEntity *warden;
	gfloat portal[3];
	gfloat sigil[3];
	gfloat feet[3];
	guint daedra;
	guint64 warden_id;

	(void)data;
	/* no gate: nothing to enter, no position */
	go_outside(f);
	g_assert_false(lf_gates_get_position(f->gates, portal));
	g_assert_false(lf_gates_enter(f->gates, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);
	{
		g_autoptr(LfGate) twice = NULL;

		gate = open_here(f);
		twice = lf_gates_open_near_player(f->gates, &error);
		g_assert_null(twice);
		g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
		g_clear_error(&error);
	}

	/* --- the portal: south of the town, on the ground --- */
	g_assert_true(lf_gates_get_position(f->gates, portal));
	g_test_message("portal at %.1f %.1f %.1f", portal[0], portal[1], portal[2]);
	g_assert_true(isfinite(portal[0]) && isfinite(portal[1]) && isfinite(portal[2]));

	/* --- walking into it enters the plane --- */
	g_assert_null(lf_gates_get_plane(f->gates));
	lf_session_teleport_player(f->session, portal);
	lf_gates_update(f->gates);
	g_assert_true(lf_gates_is_in_plane(f->gates));
	g_assert_cmpint(lf_world_get_space(world(f)), ==, LF_SPACE_DUNGEON);
	plane = lf_world_get_custom_dungeon(world(f));
	g_assert_nonnull(plane);
	g_assert_true(plane == lf_gates_get_plane(f->gates));
	g_assert_cmpstr(lf_custom_dungeon_get_tag(plane), ==, "plane-1");
	g_assert_true(lf_gates_plane_is_connected(plane, NULL, &error));
	key = lf_world_get_space_key(world(f));
	g_assert_cmpstr(key, ==, "dungeon:100,200:plane-1");
	{
		g_autoptr(GVariant) described = NULL;

		described = lf_custom_dungeon_to_variant(plane);
		layout = g_variant_print(described, FALSE);
	}

	/* --- Daedra only, scaled, hostile; the warden at the sigil --- */
	daedra = count_daedra(f);
	g_test_message("%u daedra", daedra);
	g_assert_cmpuint(daedra, >=, 5 * 2);
	g_assert_true(lf_gates_get_sigil_position(f->gates, sigil));
	{
		gfloat approach[3];

		/* open floor before the stone, on its floor, the warden between */
		g_assert_true(lf_gates_get_sigil_approach(f->gates, approach));
		g_assert_cmpfloat(fabsf(approach[1] - (sigil[1] - 1.0f)), <, 1.01f);
	}
	warden_id = lf_gates_get_warden(f->gates);
	g_assert_cmpuint(warden_id, !=, 0);
	warden = lf_entity_manager_find(lf_session_get_entities(f->session), warden_id);
	g_assert_nonnull(warden);
	g_assert_cmpint(lf_enemy_get_rank(LF_ENEMY(warden)), ==, LF_FOE_RANK_CHAMPION);
	g_assert_cmpint(lf_enemy_get_mobile_id(LF_ENEMY(warden)), ==, lf_gates_warden_for_level(gate->level));
	g_assert_nonnull(strstr(lf_entity_get_name(warden), "Warden of the Sigil"));
	g_assert_true(lf_enemy_is_hostile(LF_ENEMY(warden)));
	lf_entity_get_position(warden, feet);
	g_assert_cmpfloat(fabsf(feet[0] - sigil[0]) + fabsf(feet[2] - sigil[2]), <, 3.0f);

	/* --- the red look, only in the plane and with the option --- */
	look = lf_colour_grade_new_from_config(f->world.config);
	g_assert_true(lf_colour_grade_is_identity(look));
	g_assert_true(lf_gates_apply_look(f->gates, look));
	g_assert_false(lf_colour_grade_is_identity(look));
	g_assert_cmpfloat(look->gain[0], >, look->gain[2]);
	g_assert_cmpfloat(look->warmth, >, 0.0);
	g_object_set(f->world.config, "gates-plane-tint", FALSE, NULL);
	{
		g_autoptr(LfColourGrade) plain = NULL;

		plain = lf_colour_grade_new_from_config(f->world.config);
		g_assert_false(lf_gates_apply_look(f->gates, plain));
		g_assert_true(lf_colour_grade_is_identity(plain));
	}
	g_object_set(f->world.config, "gates-plane-tint", TRUE, NULL);

	/* --- out and back in: the same plane, the warden remembered --- */
	g_assert_true(lf_gates_leave_plane(f->gates, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(world(f)), ==, LF_SPACE_EXTERIOR);
	g_assert_false(lf_gates_is_in_plane(f->gates));
	g_assert_false(lf_gates_leave_plane(f->gates, &error));
	g_clear_error(&error);
	/* the way back is beside the portal, not in it */
	lf_session_get_player_position(f->session, feet);
	g_assert_true(lf_gates_get_position(f->gates, portal));
	g_assert_cmpfloat(hypotf(feet[0] - portal[0], feet[2] - portal[2]), >, LF_GATES_ENTER_RADIUS);
	lf_gates_update(f->gates);
	g_assert_false(lf_gates_is_in_plane(f->gates));
	{
		g_autoptr(LfColourGrade) street = NULL;

		street = lf_colour_grade_new_from_config(f->world.config);
		g_assert_false(lf_gates_apply_look(f->gates, street));
	}
	g_assert_true(lf_gates_enter(f->gates, &error));
	g_assert_no_error(error);
	{
		g_autofree gchar *again = NULL;
		g_autoptr(GVariant) described = NULL;

		described = lf_custom_dungeon_to_variant(lf_world_get_custom_dungeon(world(f)));
		again = g_variant_print(described, FALSE);
		g_assert_cmpstr(again, ==, layout);
	}
	g_assert_cmpuint(lf_gates_get_warden(f->gates), ==, warden_id);
	g_assert_nonnull(lf_entity_manager_find(lf_session_get_entities(f->session), warden_id));

	/* a plane's dead count; the warden's fall is announced */
	lf_entity_die(lf_entity_manager_find(lf_session_get_entities(f->session), warden_id), player(f));
	{
		g_autoptr(LfGate) now = NULL;

		now = lf_gates_get_open(f->gates);
		g_assert_true(now->entered);
		g_assert_true(now->warden_slain);
		g_assert_cmpuint(now->slain, ==, 1);
	}
	g_assert_cmpstr(lf_gates_get_last_announcement(f->gates), ==,
	                "The warden has fallen: the sigil stone is unguarded");

	/* closing from inside puts the player back in the street */
	g_assert_true(lf_gates_close(f->gates, LF_GATE_CLOSE_SCRIPT));
	g_assert_cmpint(lf_world_get_space(world(f)), ==, LF_SPACE_EXTERIOR);
	g_assert_false(lf_gates_get_sigil_position(f->gates, sigil));
}

static void
test_session_sigil(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfGate) gate = NULL;
	g_autoptr(GError) error = NULL;
	LfAchievements *achievements;
	HookSpy spy;
	guint handler;
	guint before_items;
	gint before_gold;
	guint64 next;

	(void)data;
	memset(&spy, 0, sizeof(spy));
	handler = lf_hook_bus_connect_full(f->world.hooks, LF_HOOK_GATE_CLOSED, "test", on_gate_hook, &spy, NULL, 0);
	g_object_set(f->world.config, "loot-tiers", TRUE, "gates-enabled", TRUE, "gates-chance", 1000,
	             "gates-interval-hours", 1, NULL);
	gate = open_here(f);

	/* no sigil outside */
	g_assert_false(lf_gates_take_sigil(f->gates, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);

	g_assert_true(lf_gates_enter(f->gates, &error));
	g_assert_no_error(error);
	before_items = lf_item_collection_get_count(lf_entity_get_items(player(f)));
	before_gold = lf_entity_get_gold(player(f));
	g_assert_true(lf_gates_take_sigil(f->gates, &error));
	g_assert_no_error(error);

	/* the reward: three pieces at level 1, the best at least rare, gold */
	g_assert_cmpuint(lf_item_collection_get_count(lf_entity_get_items(player(f))), >=, before_items + 3);
	g_assert_cmpint(lf_entity_get_gold(player(f)), ==, before_gold + 150 + 40 * gate->level);
	{
		LfItemCollection *items;
		LfItemTier best;
		guint i;

		items = lf_entity_get_items(player(f));
		best = LF_ITEM_TIER_NONE;
		for (i = before_items; i < lf_item_collection_get_count(items); i++)
			best = MAX(best, lf_item_get_tier(lf_item_collection_get_item(items, i)));
		g_assert_cmpint(best, >=, LF_ITEM_TIER_RARE);
	}

	/* closed for good: the hook, the count, the street, the achievement */
	g_assert_false(gate_is_open(f->gates));
	g_assert_cmpuint(spy.closed, ==, 1);
	g_assert_cmpstr(spy.reason, ==, "sigil");
	g_assert_cmpuint(lf_gates_get_closed_count(f->gates), ==, 1);
	g_assert_cmpint(lf_world_get_space(world(f)), ==, LF_SPACE_EXTERIOR);
	g_assert_cmpstr(lf_gates_get_last_announcement(f->gates), ==, "The Oblivion gate near Sentinel Docks is closed");
	achievements = lf_achievements_get_for_session(f->session);
	g_assert_nonnull(achievements);
	g_assert_nonnull(lf_achievements_get(achievements, "gate-closer"));
	g_assert_true(lrg_achievement_is_unlocked(LRG_ACHIEVEMENT(lf_achievements_get(achievements, "gate-closer"))));
	g_assert_false(lrg_achievement_is_unlocked(LRG_ACHIEVEMENT(lf_achievements_get(achievements, "gate-warden"))));

	/* the cooldown: nothing for 48 hours even at chance 1000 */
	pass_hours(f, 40.0);
	g_assert_false(gate_is_open(f->gates));
	g_assert_true(lf_gates_get_next_opening(f->gates, &next));
	pass_hours(f, 10.0);
	pass_hours(f, 1.0);
	g_assert_true(gate_is_open(f->gates));

	lf_hook_bus_disconnect(f->world.hooks, handler);
	g_free(spy.reason);
	g_free(spy.town);
}

/* =========================================================================
 * Raids and the collapse
 * ========================================================================= */

typedef struct {
	guint  raids;
	guint  last;
} RaidSpy;

static void
on_raid(
	LfGates *gates,
	LfGate  *gate,
	guint    daedra,
	gpointer user_data
){
	RaidSpy *spy;

	(void)gates;
	g_assert_nonnull(gate);
	spy = (RaidSpy *)user_data;
	spy->raids++;
	spy->last = daedra;
}

static void
test_session_raids(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfGate) gate = NULL;
	g_autoptr(GError) error = NULL;
	RaidSpy spy;
	gulong handler;
	gfloat portal[3];
	gfloat near[3];
	guint enemies;

	(void)data;
	memset(&spy, 0, sizeof(spy));
	handler = g_signal_connect(f->gates, "raid", G_CALLBACK(on_raid), &spy);
	g_assert_cmpuint(lf_gates_raid(f->gates), ==, 0);
	g_assert_cmpuint(spy.raids, ==, 0);
	g_object_set(f->world.config, "gates-raid-size", 4, NULL);
	gate = open_here(f);

	/* --- near the portal: Daedra pour out, hostile, after the player --- */
	g_assert_true(lf_gates_get_position(f->gates, portal));
	near[0] = portal[0] + 20.0f;
	near[1] = portal[1];
	near[2] = portal[2];
	lf_session_teleport_player(f->session, near);
	enemies = lf_entity_manager_get_count(lf_session_get_entities(f->session));
	g_assert_cmpuint(lf_gates_raid(f->gates), ==, 4);
	g_assert_cmpuint(spy.last, ==, 4);
	g_assert_cmpuint(lf_gates_get_raiders(f->gates), ==, 4);
	g_assert_cmpuint(lf_entity_manager_get_count(lf_session_get_entities(f->session)), ==, enemies + 4);
	g_assert_cmpstr(lf_gates_get_last_announcement(f->gates), ==,
	                "Daedra pour out of the Oblivion gate near Sentinel Docks!");
	{
		g_autoptr(LfGate) now = NULL;

		now = lf_gates_get_open(f->gates);
		g_assert_cmpuint(now->raids, ==, 1);
	}
	/* one falls: three left */
	{
		LfEntityManager *entities;
		guint i;

		entities = lf_session_get_entities(f->session);
		for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
			LfEntity *entity;

			entity = lf_entity_manager_get_entity(entities, i);
			if (LF_IS_ENEMY(entity) && !lf_entity_is_dead(entity) && lf_enemy_is_hostile(LF_ENEMY(entity))) {
				lf_entity_die(entity, player(f));
				break;
			}
		}
	}
	g_assert_cmpuint(lf_gates_get_raiders(f->gates), <=, 4);

	/* --- out of sight (inside the dungeon): the town is struck --- */
	{
		g_autoptr(LfLocation) castle = NULL;
		guint region;
		guint index;

		g_assert_true(lf_maps_file_find_location(lf_world_get_maps(world(f)), NULL, LF_TS_DUNGEON_NAME, &region,
		                                         &index, &error));
		castle = lf_maps_file_get_location(lf_world_get_maps(world(f)), region, index, &error);
		g_assert_true(lf_world_enter_dungeon(world(f), castle, TRUE, &error));
		g_assert_no_error(error);
	}
	g_assert_cmpuint(lf_gates_raid(f->gates), ==, 0);
	g_assert_cmpuint(spy.last, ==, 0);
	g_assert_cmpstr(lf_gates_get_last_announcement(f->gates), ==, "Daedra from the Oblivion gate raid Sentinel Docks");

	/* --- by the timer: every 12 hours; missed ones counted --- */
	pass_hours(f, 12.5);
	{
		g_autoptr(LfGate) now = NULL;

		now = lf_gates_get_open(f->gates);
		g_assert_cmpuint(now->raids, ==, 3);
	}
	pass_hours(f, 36.0);
	{
		g_autoptr(LfGate) now = NULL;

		now = lf_gates_get_open(f->gates);
		g_assert_cmpuint(now->raids, ==, 6);
	}

	/* --- outside again, the raiders still about go back when it closes --- */
	go_outside(f);
	lf_session_teleport_player(f->session, near);
	g_assert_cmpuint(lf_gates_raid(f->gates), ==, 4);
	g_assert_cmpuint(lf_gates_get_raiders(f->gates), >=, 4);
	enemies = lf_entity_manager_get_count(lf_session_get_entities(f->session));
	g_assert_true(lf_gates_close(f->gates, LF_GATE_CLOSE_SCRIPT));
	g_assert_cmpuint(lf_entity_manager_get_count(lf_session_get_entities(f->session)), <=, enemies - 4);
	g_assert_cmpuint(lf_gates_get_raiders(f->gates), ==, 0);

	g_signal_handler_disconnect(f->gates, handler);
}

static void
test_session_collapse(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfGate) gate = NULL;
	HookSpy spy;
	guint handler;

	(void)data;
	memset(&spy, 0, sizeof(spy));
	handler = lf_hook_bus_connect_full(f->world.hooks, LF_HOOK_GATE_CLOSED, "test", on_gate_hook, &spy, NULL, 0);
	g_object_set(f->world.config, "gates-lifetime-hours", 10, "gates-raid-hours", 0, NULL);
	gate = open_here(f);
	g_assert_cmpuint(gate->next_raid, ==, 0);
	pass_hours(f, 9.0);
	g_assert_true(gate_is_open(f->gates));
	pass_hours(f, 1.5);
	g_assert_false(gate_is_open(f->gates));
	g_assert_cmpuint(spy.closed, ==, 1);
	g_assert_cmpstr(spy.reason, ==, "collapsed");
	g_assert_cmpuint(lf_gates_get_closed_count(f->gates), ==, 0);
	g_assert_cmpstr(lf_gates_get_last_announcement(f->gates), ==,
	                "The Oblivion gate near Sentinel Docks has collapsed");
	lf_hook_bus_disconnect(f->world.hooks, handler);
	g_free(spy.reason);
	g_free(spy.town);
}

/* =========================================================================
 * Saving
 * ========================================================================= */

static void
test_session_save(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfGate) gate = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autofree gchar *layout = NULL;
	g_autofree gchar *printed = NULL;
	LfSaveGame *save;
	gfloat sigil[3];
	gfloat again[3];
	guint64 warden;

	(void)data;
	gate = open_here(f);
	g_assert_true(lf_gates_enter(f->gates, &error));
	g_assert_no_error(error);
	g_assert_true(lf_gates_get_sigil_position(f->gates, sigil));
	warden = lf_gates_get_warden(f->gates);
	{
		g_autoptr(GVariant) described = NULL;

		described = lf_custom_dungeon_to_variant(lf_gates_get_plane(f->gates));
		layout = g_variant_print(described, FALSE);
	}
	state = lf_gates_save_state(f->gates);
	printed = g_variant_print(state, FALSE);

	save = lf_session_get_save_game(f->session);
	g_assert_true(lf_save_game_save(save, "gates", LF_SAVE_KIND_MANUAL, "Plane", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_save_game_get_section_version(save, LF_GATES_SAVE_SECTION), ==, 1);
	g_assert_cmpuint(lf_save_game_get_section_version(save, "world"), ==, 2);

	/* the gate closes and the player leaves; the load brings it all back */
	g_assert_true(lf_gates_close(f->gates, LF_GATE_CLOSE_SCRIPT));
	g_assert_cmpint(lf_world_get_space(world(f)), ==, LF_SPACE_EXTERIOR);
	g_assert_true(lf_save_game_load(save, "gates", &error));
	g_assert_no_error(error);
	g_assert_true(lf_gates_is_in_plane(f->gates));
	{
		g_autofree gchar *back = NULL;
		g_autofree gchar *world_layout = NULL;
		g_autoptr(GVariant) reloaded = NULL;
		g_autoptr(GVariant) described = NULL;
		g_autoptr(LfGate) open = NULL;

		reloaded = lf_gates_save_state(f->gates);
		back = g_variant_print(reloaded, FALSE);
		g_assert_cmpstr(back, ==, printed);
		described = lf_custom_dungeon_to_variant(lf_world_get_custom_dungeon(world(f)));
		world_layout = g_variant_print(described, FALSE);
		g_assert_cmpstr(world_layout, ==, layout);
		open = lf_gates_get_open(f->gates);
		g_assert_cmpuint(open->id, ==, gate->id);
		g_assert_true(open->entered);
	}
	g_assert_true(lf_gates_get_sigil_position(f->gates, again));
	g_assert_cmpfloat(again[0], ==, sigil[0]);
	g_assert_cmpfloat(again[2], ==, sigil[2]);
	g_assert_cmpuint(lf_gates_get_warden(f->gates), ==, warden);
	g_assert_nonnull(lf_entity_manager_find(lf_session_get_entities(f->session), warden));
	lf_gates_update(f->gates);
	g_assert_cmpuint(lf_gates_get_warden(f->gates), ==, warden);

	/* and out through the gate as saved */
	g_assert_true(lf_gates_leave_plane(f->gates, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(world(f)), ==, LF_SPACE_EXTERIOR);

	/* refusals leave the gates as they were */
	{
		static const gchar * const broken[] = {
			"<'gates'>",
			"{'primed': <true>}",
			"{'primed': <true>, 'next-window': <uint64 1>, 'cooldown-until': <uint64 0>, 'next-id': <uint32 0>, "
			"'closed': <uint32 0>}",
			"{'primed': <true>, 'next-window': <uint64 1>, 'cooldown-until': <uint64 0>, 'next-id': <uint32 3>, "
			"'closed': <uint32 0>, 'open': <{'id': <uint32 1>}>}",
			"{'primed': <true>, 'next-window': <uint64 1>, 'cooldown-until': <uint64 0>, 'next-id': <uint32 3>, "
			"'closed': <uint32 0>, 'open': <{'id': <uint32 7>, 'region': <0>, 'location': <0>, 'town': <'X'>, "
			"'region-name': <'R'>, 'map-x': <1>, 'map-y': <1>, 'opened-at': <uint64 0>, 'closes-at': <uint64 9>, "
			"'next-raid': <uint64 0>, 'raids': <uint32 0>, 'level': <1>, 'seed': <uint32 1>, 'entered': <false>, "
			"'warden-slain': <false>, 'slain': <uint32 0>, 'warden': <uint64 0>}>}",
			NULL
		};
		guint i;

		for (i = 0; broken[i] != NULL; i++) {
			g_autoptr(GVariant) bad = NULL;
			g_autoptr(GVariant) after = NULL;
			g_autofree gchar *text = NULL;

			g_clear_error(&error);
			bad = g_variant_parse(NULL, broken[i], NULL, NULL, &error);
			g_assert_no_error(error);
			g_assert_false(lf_gates_restore_state(f->gates, bad, &error));
			g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
			after = lf_gates_save_state(f->gates);
			text = g_variant_print(after, FALSE);
			g_assert_cmpstr(text, ==, printed);
		}
	}
}

/* =========================================================================
 * lf.gates from Lua
 * ========================================================================= */

static void
test_script(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *owner = NULL;
	GValue value = G_VALUE_INIT;
	LrgScripting *scripting;
	static const gchar source[] =
		"assert(not lf.gates.enabled())\n"
		"assert(lf.gates.id() == 0)\n"
		"assert(lf.gates.town() == nil)\n"
		"assert(lf.gates.map_x() == nil)\n"
		"assert(lf.gates.x() == nil)\n"
		"assert(not lf.gates.close())\n"
		"assert(not pcall(lf.gates.enter))\n"
		"assert(not pcall(lf.gates.open, 0))\n"
		"local id = lf.gates.open()\n"
		"assert(id == 1)\n"
		"assert(lf.gates.town() == 'Sentinel Docks')\n"
		"assert(lf.gates.map_x() == 100 and lf.gates.map_y() == 200)\n"
		"assert(lf.gates.x() ~= nil and lf.gates.z() ~= nil)\n"
		"assert(string.find(lf.gates.announcement(), 'Sentinel Docks', 1, true))\n"
		"assert(lf.gates.raids() == 0)\n"
		"assert(lf.gates.enter())\n"
		"assert(lf.gates.in_plane())\n"
		"assert(lf.gates.sigil_x() ~= nil)\n"
		"assert(lf.gates.approach_x() ~= nil and lf.gates.approach_z() ~= nil)\n"
		"assert(lf.gates.warden() ~= nil)\n"
		"assert(lf.gates.slain() == 0)\n"
		"assert(lf.gates.take_sigil())\n"
		"assert(not lf.gates.in_plane())\n"
		"assert(lf.gates.closed() == 1)\n"
		"assert(lf.gates.id() == 0)\n"
		"assert(lf.gates.raid() == 0)\n"
		"assert(lf.gates.raiders() == 0)\n"
		"assert(lf.gates.open(0, 0) == 2)\n"
		"assert(lf.gates.close())\n"
		"assert(not pcall(lf.gates.open, 0, 99))\n"
		"ok = true\n";

	(void)data;
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(), LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("no Lua backend in the linked libregnum");
		return;
	}
	go_outside(f);
	dir = g_build_filename(g_get_user_data_dir(), "scripts", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	path = g_build_filename(dir, "gates.lua", NULL);
	g_assert_true(g_file_set_contents(path, source, -1, &error));
	host = lf_mod_host_new(f->world.config, f->world.hooks, NULL);
	lf_mod_host_set_session(host, f->session);
	owner = lf_mod_host_load_script_file(host, path, &error);
	g_assert_no_error(error);
	g_assert_nonnull(owner);
	scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner));
	g_assert_true(lrg_scripting_get_global(scripting, "ok", &value, &error));
	g_assert_true(g_value_get_boolean(&value));
	g_value_unset(&value);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/gates/schedule", test_schedule);
	g_test_add_func("/gates/scale-and-rosters", test_scale_and_rosters);
	g_test_add_func("/gates/plane/generation", test_plane_generation);
	g_test_add_func("/gates/plane/broken", test_plane_broken);
	g_test_add_func("/gates/custom-dungeon/record", test_custom_dungeon_record);
	g_test_add_func("/gates/session/determinism", test_session_determinism);

#define ADD(path, func) g_test_add(path, Fx, NULL, fx_setup, func, fx_teardown)
	ADD("/gates/session/scheduler", test_session_scheduler);
	ADD("/gates/session/plane", test_session_plane);
	ADD("/gates/session/sigil", test_session_sigil);
	ADD("/gates/session/raids", test_session_raids);
	ADD("/gates/session/collapse", test_session_collapse);
	ADD("/gates/session/save", test_session_save);
	ADD("/gates/script", test_script);
#undef ADD

	return g_test_run();
}
