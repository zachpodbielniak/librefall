/*
 * test-harvest.c - harvestable crops (DET Harvestable Crops) in a session
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * pack-behaviours (docs/items/harvesting.org).  A synthetic bundle
 * (fixtures/lf-test-dfmod) carries DETHarvestableCrop components on the
 * billboard prefabs "210_1" (summer and fall, the synthetic FALL.EXE's
 * first PlantIngredients1 template "TestItem008"), "210_2" (spring) and
 * a broken one, and mod settings (GrowDays 3, AlwaysSuccesful); the
 * session starts outside the fixture's town, where crop flats are laid
 * in the player's map pixel.  Checked: the crops read (the broken one
 * skipped), the ray harvests the crop in front of the player within
 * reach, the ingredient goes into the pack, the picked crop hides and
 * refuses until it grows back after three days, out of season refuses,
 * a flat that is no crop is left to the rest of the activation, the
 * harvest section round-trips a save and an older save without it has
 * nothing picked; a malformed section is refused with nothing changed.
 * No Daggerfall data.
 */

#include <librefall.h>
#include <glib/gstdio.h>

#include <math.h>
#include <string.h>

#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-dfmod.h"
#include "save/lf-save-migrations-private.h"

static const gchar CROP_SUMMER[] =
	"{ \"Components\": [ { \"Archive\": 210, \"Record\": 1, \"validSeasons\": \"Summer,Fall\","
	" \"IngredientGroup\": \"PlantIngredients1\", \"PlantIngredients1\": \"TestItem008\","
	" \"PlantIngredients2\": \"Twigs\", \"CustomIngredient\": 759,"
	" \"$type\": \"DETHarvestableCrops.DETHarvestableCrop\" } ], \"Children\": null }";
static const gchar CROP_SPRING[] =
	"{ \"Components\": [ { \"Archive\": 210, \"Record\": 2, \"validSeasons\": \"Spring\","
	" \"IngredientGroup\": \"PlantIngredients1\", \"PlantIngredients1\": \"TestItem008\","
	" \"PlantIngredients2\": \"Twigs\", \"CustomIngredient\": 0,"
	" \"$type\": \"DETHarvestableCrops.DETHarvestableCrop\" } ], \"Children\": null }";
static const gchar CROP_BROKEN[] =
	"{ \"Components\": [ { \"Archive\": 210, \"Record\": 3, \"validSeasons\": \"Thursday\","
	" \"IngredientGroup\": \"PlantIngredients1\", \"PlantIngredients1\": \"TestItem008\","
	" \"$type\": \"DETHarvestableCrops.DETHarvestableCrop\" } ], \"Children\": null }";
static const gchar SETTINGS[] =
	"{ \"Version\": \"1\", \"Sections\": [ { \"Name\": \"Options\", \"Keys\": ["
	" { \"Min\": 1, \"Max\": 90, \"Value\": 3, \"Name\": \"GrowDays\" },"
	" { \"Value\": true, \"Name\": \"AlwaysSuccesful\" },"
	" { \"Value\": false, \"Name\": \"NeedReputation\" } ] } ] }";

typedef struct {
	LfTsWorld   world;
	LfSession  *session;
	LfHarvest  *harvest;
	gchar      *saves;
	GPtrArray  *messages;
	gfloat      origin[3];   /* the player's pixel scene's engine origin */
	LfScene    *scene;       /* the player's pixel scene (borrowed) */
	gint        px;
	gint        py;
} Fixture;

static void
on_message(
	LfSession   *session,
	const gchar *text,
	gpointer     user_data
){
	(void)session;
	g_ptr_array_add(((Fixture *)user_data)->messages, g_strdup(text));
}

/* the crop bundle on @vfs, as a pack mounts */
static void
mount_crops(LfVfs *vfs)
{
	LfTestDfmodAsset a[4];
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfDfmod) mod = NULL;
	g_autofree gchar *owner = NULL;
	static const gchar *const names[] = { "210_1.imported", "210_2.imported", "210_3.imported", "modsettings" };
	const gchar *texts[] = { CROP_SUMMER, CROP_SPRING, CROP_BROKEN, SETTINGS };
	guint i;

	memset(a, 0, sizeof(a));
	for (i = 0; i < 4; i++) {
		a[i].kind = LF_TEST_DFMOD_TEXT;
		a[i].name = names[i];
		a[i].data = g_bytes_new_static(texts[i], strlen(texts[i]));
	}
	bytes = lf_test_dfmod_build(NULL, a, 4);
	for (i = 0; i < 4; i++)
		g_bytes_unref(a[i].data);
	mod = lf_dfmod_new_from_bytes(bytes, "cropmod", &error);
	g_assert_no_error(error);
	owner = g_strconcat(LF_DFMOD_OWNER_PREFIX, "cropmod", NULL);
	lf_vfs_add_source(vfs, LF_VFS_SOURCE(mod), owner);
}

static void
set_month(
	Fixture *f,
	gint     month
){
	LfWorldTime *clock;

	clock = lf_session_get_world_time(f->session);
	lf_world_time_set(clock, 405, month, 3, 12, 0, 0.0);
}

/* a crop flat @archive / @record @ahead metres north of the player's
 * feet (engine -Z), on the ground; returns its index */
static guint
lay_crop(
	Fixture *f,
	guint    archive,
	guint    record,
	gfloat   ahead,
	gfloat   aside
){
	g_autoptr(GError) error = NULL;
	gfloat feet[3];
	gfloat at[3];

	lf_session_get_player_position(f->session, feet);
	at[0] = feet[0] + aside - f->origin[0];
	at[1] = feet[1] - f->origin[1];
	at[2] = feet[2] - ahead - f->origin[2];
	g_assert_true(lf_scene_add_flat(f->scene, archive, record, at, &error));
	g_assert_no_error(error);
	return lf_scene_get_flat_count(f->scene) - 1;
}

/* activates along the player's ray towards the point @ahead north and
 * @aside east of the feet, at knee height */
static gboolean
activate_towards(
	Fixture          *f,
	gfloat            ahead,
	gfloat            aside,
	LfHarvestOutcome *out
){
	gfloat feet[3];
	gfloat eye[3];
	gfloat dir[3];
	gfloat len;
	guint k;

	lf_session_get_player_position(f->session, feet);
	eye[0] = feet[0];
	eye[1] = feet[1] + 1.6f;
	eye[2] = feet[2];
	dir[0] = aside;
	dir[1] = 0.3f - 1.6f;
	dir[2] = -ahead;
	len = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
	for (k = 0; k < 3; k++)
		dir[k] /= len;
	return lf_harvest_activate(f->harvest, eye, dir, out);
}

static guint
count_items(
	Fixture     *f,
	const gchar *name
){
	LfItemCollection *items;
	guint n;
	guint i;

	items = lf_entity_get_items(LF_ENTITY(lf_session_get_player(f->session)));
	n = 0;
	for (i = 0; i < lf_item_collection_get_count(items); i++) {
		g_autofree gchar *got = NULL;
		LfItem *item;

		item = lf_item_collection_get_item(items, i);
		got = item != NULL ? lf_item_get_name(item) : NULL;
		/* the template's name, then the item's own qualifier ("(northern)") */
		if (got != NULL && g_str_has_prefix(got, name))
			n += (guint)lf_item_get_stack_count(item);
	}
	return n;
}

static void
fixture_setup(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	LfArrivalPoint arrival;
	LfWorld *world;

	(void)data;
	memset(f, 0, sizeof(*f));
	f->messages = g_ptr_array_new_with_free_func(g_free);
	lf_ts_world_setup(&f->world);
	lf_tm_add_m3_data(f->world.arena2);
	mount_crops(f->world.vfs);
	f->saves = g_build_filename(f->world.root, "saves", NULL);
	g_assert_cmpint(g_mkdir_with_parents(f->saves, 0700), ==, 0);
	g_object_set(f->world.config, "saves-dir", f->saves, "start-in-dungeon", FALSE, "start-tutorial", FALSE,
	             "debug-seed", 7, "debug-fixed-dt", 0.0, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	g_signal_connect(f->session, "message", G_CALLBACK(on_message), f);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	f->harvest = lf_harvest_get_for_session(f->session);
	g_assert_nonnull(f->harvest);

	/* outside the town, in its pixel */
	world = lf_session_get_world(f->session);
	g_assert_true(lf_world_teleport_map_pixel(world, LF_TS_TOWN_X, LF_TS_TOWN_Y, LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(f->session, arrival.position);
	lf_session_step(f->session, 0.05);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_EXTERIOR);
	lf_overworld_get_current_map_pixel(lf_world_get_overworld(world), &f->px, &f->py);
	f->scene = lf_overworld_get_pixel_scene(lf_world_get_overworld(world), f->px, f->py);
	g_assert_nonnull(f->scene);
	g_assert_true(lf_overworld_get_pixel_scene_origin(lf_world_get_overworld(world), f->px, f->py, f->origin));
}

static void
fixture_teardown(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
	g_free(f->saves);
	g_ptr_array_unref(f->messages);
}

/* the crops of the mounted bundle and the pack's settings */
static void
test_crops(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	g_assert_cmpuint(lf_harvest_get_crop_count(f->harvest), ==, 2);
	g_assert_true(lf_harvest_is_crop(f->harvest, 210, 1));
	g_assert_true(lf_harvest_is_crop(f->harvest, 210, 2));
	g_assert_false(lf_harvest_is_crop(f->harvest, 210, 3));   /* "Thursday": skipped */
	g_assert_false(lf_harvest_is_crop(f->harvest, 210, 0));
	g_assert_cmpuint(lf_harvest_get_crop_seasons(f->harvest, 210, 1), ==,
	                 (1u << LF_WORLD_SEASON_SUMMER) | (1u << LF_WORLD_SEASON_FALL));
	g_assert_cmpint(lf_harvest_get_grow_days(f->harvest), ==, 3);
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_HARVEST_OUTCOME, LF_HARVEST_OUTCOME_OUT_OF_SEASON), ==,
	                "out-of-season");
	/* the session's own scene crops are counted from their flats */
	(void)lay_crop(f, 210, 1, 2.0f, 0.0f);
	g_assert_cmpuint(lf_harvest_count_crops(f->harvest, f->scene), >=, 1);
}

/* give, hide, refuse while growing, grow back; out of season; no crop */
static void
test_give_refuse_regrow(
	Fixture       *f,
	gconstpointer  data
){
	LfHarvestOutcome outcome;
	guint crop;
	guint spring;
	guint plain;
	LfWorldTime *clock;

	(void)data;
	set_month(f, 6);   /* Sun's Height: summer */
	crop = lay_crop(f, 210, 1, 2.0f, 0.0f);
	spring = lay_crop(f, 210, 2, 2.0f, 2.0f);
	plain = lay_crop(f, 210, 0, 2.0f, -2.0f);

	/* --- in front, in reach, in season: the ingredient --- */
	g_assert_true(activate_towards(f, 2.0f, 0.0f, &outcome));
	g_assert_cmpint(outcome, ==, LF_HARVEST_OUTCOME_HARVESTED);
	g_assert_cmpuint(count_items(f, "TestItem008"), >=, 1);
	g_assert_false(lf_scene_get_flat_visible(f->scene, crop));
	g_assert_cmpuint(lf_harvest_get_picked_count(f->harvest), ==, 1);
	g_assert_true(g_str_has_prefix((const gchar *)g_ptr_array_index(f->messages, f->messages->len - 1),
	                               "You pick TestItem008"));

	/* --- again: growing back --- */
	g_assert_true(activate_towards(f, 2.0f, 0.0f, &outcome));
	g_assert_cmpint(outcome, ==, LF_HARVEST_OUTCOME_GROWING);
	g_assert_nonnull(strstr((const gchar *)g_ptr_array_index(f->messages, f->messages->len - 1), "3 days"));

	/* --- a spring crop in summer --- */
	g_assert_true(activate_towards(f, 2.0f, 2.0f, &outcome));
	g_assert_cmpint(outcome, ==, LF_HARVEST_OUTCOME_OUT_OF_SEASON);
	g_assert_true(lf_scene_get_flat_visible(f->scene, spring));

	/* --- a flat that is no crop, and out of reach: the activation goes on --- */
	g_assert_false(activate_towards(f, 2.0f, -2.0f, &outcome));
	g_assert_true(lf_scene_get_flat_visible(f->scene, plain));
	(void)lay_crop(f, 210, 1, 9.0f, 0.0f);
	g_assert_false(activate_towards(f, 9.0f, 0.0f, &outcome));

	/* --- three days on: grown back, shown, picked again --- */
	clock = lf_session_get_world_time(f->session);
	lf_world_time_raise_time(clock, 3.0 * 86400.0 + 60.0);
	lf_harvest_update(f->harvest);
	g_assert_cmpuint(lf_harvest_get_picked_count(f->harvest), ==, 0);
	g_assert_true(lf_scene_get_flat_visible(f->scene, crop));
	g_assert_true(activate_towards(f, 2.0f, 0.0f, &outcome));
	g_assert_cmpint(outcome, ==, LF_HARVEST_OUTCOME_HARVESTED);

	/* --- winter: nothing ripe --- */
	set_month(f, 0);
	g_assert_true(activate_towards(f, 2.0f, 2.0f, &outcome));
	g_assert_cmpint(outcome, ==, LF_HARVEST_OUTCOME_OUT_OF_SEASON);
}

/* the picked crops round-trip a save; an older save without the section
 * has none picked; a malformed section is refused, nothing changed */
static void
test_save_load(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	LfHarvestOutcome outcome;
	LfSaveGame *save;
	guint crop;

	(void)data;
	g_assert_cmpuint(LF_SAVE_VERSION_HARVEST, ==, 1);
	set_month(f, 8);   /* Hearthfire: fall */
	crop = lay_crop(f, 210, 1, 2.0f, 0.0f);
	g_assert_true(activate_towards(f, 2.0f, 0.0f, &outcome));
	g_assert_cmpint(outcome, ==, LF_HARVEST_OUTCOME_HARVESTED);
	g_assert_cmpuint(lf_harvest_get_picked_count(f->harvest), ==, 1);

	save = lf_session_get_save_game(f->session);
	g_assert_true(lf_save_game_save(save, "crops", LF_SAVE_KIND_MANUAL, "Crops", &error));
	g_assert_no_error(error);
	{
		g_autoptr(LfHookEvent) event = NULL;

		event = lf_hook_event_new(LF_HOOK_NEW_GAME);
		lf_hook_bus_emit(lf_session_get_hooks(f->session), event);
	}
	g_assert_cmpuint(lf_harvest_get_picked_count(f->harvest), ==, 0);
	g_assert_true(lf_save_game_load(save, "crops", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_harvest_get_picked_count(f->harvest), ==, 1);

	/* --- an older save without the section: nothing picked; a
	 * malformed section: refused, nothing changed --- */
	{
		g_autofree gchar *path = NULL;
		g_autofree gchar *text = NULL;
		g_autofree gchar *broken = NULL;
		gchar *at;

		path = g_build_filename(lf_save_game_get_directory(save), "crops.yaml", NULL);
		g_assert_true(g_file_get_contents(path, &text, NULL, &error));
		g_assert_no_error(error);
		at = strstr(text, "''harvest'': <");
		g_assert_nonnull(at);
		/* malformed: the section's state is a number */
		{
			gchar *open;
			gchar *p;
			gint depth;

			open = strchr(at, '<');
			p = open;
			depth = 0;
			do {
				if (*p == '<')
					depth++;
				else if (*p == '>')
					depth--;
				p++;
			} while (*p != '\0' && depth > 0);
			broken = g_strdup_printf("%.*s<3>%s", (gint)(open - text), text, p);
			g_assert_true(g_file_set_contents(path, broken, -1, &error));
			g_assert_false(lf_save_game_load(save, "crops", &error));
			g_assert_nonnull(error);
			g_clear_error(&error);
			g_assert_cmpuint(lf_harvest_get_picked_count(f->harvest), ==, 1);
			/* without it: an older save */
			g_free(broken);
			broken = g_strdup_printf("%.*s%s", (gint)(at - text), text, *p == ',' ? p + 1 : p);
			g_assert_true(g_file_set_contents(path, broken, -1, &error));
			g_assert_null(strstr(broken, "''harvest'': <"));
			{
				g_autoptr(LfHookEvent) event = NULL;

				event = lf_hook_event_new(LF_HOOK_NEW_GAME);
				lf_hook_bus_emit(lf_session_get_hooks(f->session), event);
			}
			g_assert_true(lf_save_game_load(save, "crops", &error));
			g_assert_no_error(error);
			g_assert_cmpuint(lf_harvest_get_picked_count(f->harvest), ==, 0);
		}
	}
	(void)crop;
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add("/harvest/crops", Fixture, NULL, fixture_setup, test_crops, fixture_teardown);
	g_test_add("/harvest/give-refuse-regrow", Fixture, NULL, fixture_setup, test_give_refuse_regrow,
	           fixture_teardown);
	g_test_add("/harvest/save-load", Fixture, NULL, fixture_setup, test_save_load, fixture_teardown);
	return g_test_run();
}
