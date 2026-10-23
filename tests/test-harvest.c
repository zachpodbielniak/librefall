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
 * crops-parity: the bundle's text database (synthetic wording) gives the
 * messages, librefall's words without it; Luck takes part in the roll;
 * a farm's crop the region forbids is refused, or stolen in steal mode
 * and the theft seen; a classic crop (TEXTURE.301, the synthetic
 * archive) is drawn as the small snowy plant in winter and is no crop
 * then, also when its pixel loads in winter; Info mode names the
 * ingredient; DET's seasonal crop archive 10035 draws the season's
 * record.  No Daggerfall data.
 */

#include <librefall.h>
#include <glib/gstdio.h>

#include <math.h>
#include <string.h>

#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-dfmod.h"
#include "fixtures/lf-test-data.h"
#include "world/lf-scene-private.h"
#include "mod/lf-dfmod-private.h"
#include "save/lf-save-migrations-private.h"
#include "items/lf-items-private.h"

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
/* crops-parity: a classic crop (TEXTURE.301 record 5) */
static const gchar CROP_CLASSIC[] =
	"{ \"Components\": [ { \"Archive\": 301, \"Record\": 5, \"validSeasons\": \"Spring,Summer,Fall\","
	" \"IngredientGroup\": \"PlantIngredients1\", \"PlantIngredients1\": \"TestItem008\","
	" \"PlantIngredients2\": \"Twigs\", \"CustomIngredient\": 0,"
	" \"$type\": \"DETHarvestableCrops.DETHarvestableCrop\" } ], \"Children\": null }";
static const gchar CROP_BROKEN[] =
	"{ \"Components\": [ { \"Archive\": 210, \"Record\": 3, \"validSeasons\": \"Thursday\","
	" \"IngredientGroup\": \"PlantIngredients1\", \"PlantIngredients1\": \"TestItem008\","
	" \"$type\": \"DETHarvestableCrops.DETHarvestableCrop\" } ], \"Children\": null }";
/* pack-close: the pack's own items (its ItemTemplates.json's layout):
 * Grain, which crop 210_1 names, an ingredient no crop names, a
 * non-ingredient, a broken entry */
static const gchar ITEMS[] =
	"[ { \"index\": 759, \"name\": \"Grain\", \"baseWeight\": 0.25, \"hitPoints\": 5, \"basePrice\": 2,"
	"    \"enchantmentPoints\": 0, \"rarity\": 2, \"isIngredient\": true, \"worldTextureArchive\": 10024,"
	"    \"worldTextureRecord\": 2, \"playerTextureArchive\": 10024, \"playerTextureRecord\": 2 },"
	"  { \"index\": 760, \"name\": \"Tomato\", \"baseWeight\": 0.25, \"hitPoints\": 5, \"basePrice\": 3,"
	"    \"isIngredient\": true, \"worldTextureArchive\": 10021, \"worldTextureRecord\": 12 },"
	"  { \"index\": 761, \"name\": \"Pitchfork\", \"baseWeight\": 2, \"hitPoints\": 50, \"basePrice\": 9,"
	"    \"isIngredient\": false },"
	"  { \"name\": \"No index\" } ]";

static const gchar SETTINGS[] =
	"{ \"Version\": \"1\", \"Sections\": [ { \"Name\": \"Options\", \"Keys\": ["
	" { \"Min\": 1, \"Max\": 90, \"Value\": 3, \"Name\": \"GrowDays\" },"
	" { \"Value\": true, \"Name\": \"AlwaysSuccesful\" },"
	" { \"Value\": false, \"Name\": \"NeedReputation\" } ] } ] }";
/* crops-parity: the roll by skill and luck, farm crops need reputation */
static const gchar SETTINGS_STRICT[] =
	"{ \"Version\": \"1\", \"Sections\": [ { \"Name\": \"Options\", \"Keys\": ["
	" { \"Min\": 1, \"Max\": 90, \"Value\": 3, \"Name\": \"GrowDays\" },"
	" { \"Value\": false, \"Name\": \"AlwaysSuccesful\" },"
	" { \"Value\": true, \"Name\": \"NeedReputation\" } ] } ] }";

/* crops-parity: a text database in Daggerfall Unity's layout, our own
 * wording (a trailing comma, a doubled quote, a comment) */
static const gchar TEXTS[] =
	"schema: *key, $text\n"
	"\n"
	"# the harvest\n"
	"SuccessOnce,        \"Gathered {0}!\"\n"
	"SuccessAmount,      \"Gathered {0} x{1}!\"\n"
	"Failure,            \"Only weeds.\"\n"
	"LowReputation,      \"Keep off my \"\"field\"\"!\",\n"
	"TheftDetected,      \"Thief in the field!\"\n";

/*
 * HarvestCase:
 * The bundle a fixture mounts: its mod settings, and whether it ships
 * the text database.
 */
typedef struct {
	const gchar *settings;
	gboolean     texts;
} HarvestCase;

static const HarvestCase CASE_DEFAULT = { SETTINGS, TRUE };
static const HarvestCase CASE_PLAIN = { SETTINGS, FALSE };
static const HarvestCase CASE_STRICT = { SETTINGS_STRICT, TRUE };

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

/* the crop bundle on @vfs, as a pack mounts; crops-parity: the classic
 * crop, the text database (@c), and DET's seasonal crop 10035 record 0
 * with its summer (10036) and winter (10038) records, no fall one */
static void
mount_crops(
	LfVfs             *vfs,
	const HarvestCase *c
){
	LfTestDfmodAsset a[11];
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfDfmod) mod = NULL;
	g_autofree gchar *owner = NULL;
	static const gchar *const names[] = { "210_1.imported", "210_2.imported", "210_3.imported", "modsettings",
	                                      "ItemTemplates", "301_5.imported", "textdatabase" };
	static const gchar *const seasonal[] = { "10035_0-0", "10036_0-0", "10038_0-0" };
	const gchar *texts[] = { CROP_SUMMER, CROP_SPRING, CROP_BROKEN, c->settings, ITEMS, CROP_CLASSIC, TEXTS };
	guint8 rgba[3][4 * 8 * 4];
	guint n;
	guint i;

	memset(a, 0, sizeof(a));
	n = 0;
	for (i = 0; i < G_N_ELEMENTS(names); i++) {
		if (i == 6 && !c->texts)
			continue;
		a[n].kind = LF_TEST_DFMOD_TEXT;
		a[n].name = names[i];
		a[n].data = g_bytes_new_static(texts[i], strlen(texts[i]));
		n++;
	}
	/* the seasonal records: 4x8, 4x4 and 4x2 (each its own size) */
	for (i = 0; i < G_N_ELEMENTS(seasonal); i++) {
		memset(rgba[i], 200, sizeof(rgba[i]));
		a[n].kind = LF_TEST_DFMOD_TEXTURE;
		a[n].name = seasonal[i];
		a[n].format = 4;
		a[n].width = 4;
		a[n].height = 8u >> i;
		a[n].data = g_bytes_new(rgba[i], 4u * a[n].width * a[n].height);
		n++;
	}
	bytes = lf_test_dfmod_build(NULL, a, n);
	for (i = 0; i < n; i++)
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
 * @aside east of the feet, at knee height, in activation mode @mode */
static gboolean
activate_mode(
	Fixture          *f,
	gfloat            ahead,
	gfloat            aside,
	LfActivationMode  mode,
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
	return lf_harvest_activate_full(f->harvest, eye, dir, mode, out);
}

static gboolean
activate_towards(
	Fixture          *f,
	gfloat            ahead,
	gfloat            aside,
	LfHarvestOutcome *out
){
	return activate_mode(f, ahead, aside, LF_ACTIVATION_MODE_GRAB, out);
}

/* the last message posted */
static const gchar *
last_message(Fixture *f)
{
	g_assert_cmpuint(f->messages->len, >, 0);
	return (const gchar *)g_ptr_array_index(f->messages, f->messages->len - 1);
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

	memset(f, 0, sizeof(*f));
	f->messages = g_ptr_array_new_with_free_func(g_free);
	lf_ts_world_setup(&f->world);
	lf_tm_add_m3_data(f->world.arena2);
	/* crops-parity: the classic crops' archive, and the snow woodland's
	 * with the winter plant's record */
	{
		g_autoptr(GBytes) crops = NULL;
		g_autoptr(GBytes) snow = NULL;
		g_autofree gchar *crops_path = NULL;
		g_autofree gchar *snow_path = NULL;

		crops = lf_td_texture_archive(24, 8, 8);
		snow = lf_td_texture_archive(32, 8, 4);
		crops_path = g_build_filename(f->world.arena2, "TEXTURE.301", NULL);
		snow_path = g_build_filename(f->world.arena2, "TEXTURE.505", NULL);
		g_assert_true(g_file_set_contents(crops_path, g_bytes_get_data(crops, NULL),
		                                  (gssize)g_bytes_get_size(crops), NULL));
		g_assert_true(g_file_set_contents(snow_path, g_bytes_get_data(snow, NULL),
		                                  (gssize)g_bytes_get_size(snow), NULL));
	}
	mount_crops(f->world.vfs, data != NULL ? (const HarvestCase *)data : &CASE_DEFAULT);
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
	g_assert_cmpuint(lf_harvest_get_crop_count(f->harvest), ==, 3);   /* crops-parity: and 301_5 */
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

/*
 * dfmod-settings: the player's values of the pack's settings (a store
 * attached to the bundle) replace the defaults at once: GrowDays,
 * AlwaysSuccesful; a value outside GrowDays' 1 .. 90 is refused and
 * changes nothing.
 */
static void
test_settings_live(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfModSettings) store = NULL;
	g_autoptr(LfDfmod) pack = NULL;
	g_autoptr(GError) error = NULL;

	(void)data;
	g_assert_cmpuint(lf_harvest_get_crop_count(f->harvest), ==, 3);
	g_assert_cmpint(lf_harvest_get_grow_days(f->harvest), ==, 3);
	pack = lf_dfmod_lookup("dfmod:cropmod");
	g_assert_nonnull(pack);
	store = lf_mod_settings_new();
	lf_dfmod_set_settings_store(pack, store);

	g_assert_true(lf_mod_settings_set_text(store, "dfmod:cropmod", "Options.GrowDays", "12", &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_harvest_get_grow_days(f->harvest), ==, 12);
	g_assert_false(lf_dfmod_set_setting(pack, "Options", "GrowDays", g_variant_new_int64(500), &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpint(lf_harvest_get_grow_days(f->harvest), ==, 12);
	g_assert_true(lf_dfmod_get_setting_boolean(pack, "Options", "AlwaysSuccesful", FALSE));
	g_assert_true(lf_dfmod_set_setting(pack, "Options", "AlwaysSuccesful", g_variant_new_boolean(FALSE), &error));
	g_assert_no_error(error);
	g_assert_false(lf_dfmod_get_setting_boolean(pack, "Options", "AlwaysSuccesful", TRUE));

	/* back to the defaults: the pack's own values again */
	lf_mod_settings_reset(store, "dfmod:cropmod", NULL);
	g_assert_cmpint(lf_harvest_get_grow_days(f->harvest), ==, 3);
	lf_dfmod_set_settings_store(pack, NULL);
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
	/* the pack's own ingredient, which the crop names */
	g_assert_cmpuint(count_items(f, "Grain"), >=, 1);
	g_assert_false(lf_scene_get_flat_visible(f->scene, crop));
	g_assert_cmpuint(lf_harvest_get_picked_count(f->harvest), ==, 1);
	/* crops-parity: the bundle's own wording */
	g_assert_true(g_str_has_prefix((const gchar *)g_ptr_array_index(f->messages, f->messages->len - 1),
	                               "Gathered Grain"));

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


/* pack-close: the pack's items are custom templates while it is
 * installed (its numbers and pictures, brewing as their base); a saved
 * one loads as itself with the pack, and as its base without it */
static void
test_custom_ingredients(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) grain = NULL;
	g_autoptr(LfItem) again = NULL;
	g_autoptr(LfItem) plain = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(LfItemTemplateTable) without = NULL;
	g_autofree gchar *name = NULL;
	g_autofree gchar *plain_name = NULL;
	LfItemTemplateTable *templates;
	const LfItemTemplate *t;
	LfHarvestOutcome outcome;
	LfSaveGame *save;
	gint twigs;
	gint archive;
	gint record;
	gint at;

	(void)data;
	templates = lf_session_get_item_templates(f->session);
	twigs = lf_item_template_table_lookup(templates, LF_ITEM_GROUP_PLANT_INGREDIENTS1, 0);
	/* two ingredients registered; the pitchfork and the broken entry not */
	g_assert_cmpuint(lf_harvest_get_item_count(f->harvest), ==, 2);
	g_assert_true(lf_item_template_table_is_custom(templates, 759));
	g_assert_true(lf_item_template_table_is_custom(templates, 760));
	g_assert_false(lf_item_template_table_is_custom(templates, 761));
	g_assert_cmpint(lf_item_template_table_find_custom(templates, "cropmod:759", NULL), ==, 759);
	/* Grain's base: the crop's IngredientGroup ingredient (TestItem008),
	 * Tomato's the first PlantIngredients1 template */
	at = lf_item_template_table_lookup(templates, LF_ITEM_GROUP_PLANT_INGREDIENTS1, 0);
	g_assert_cmpint(lf_item_template_table_get_base(templates, 760), ==, at);
	t = lf_item_template_table_get_template(templates, 759);
	g_assert_cmpstr(t->name, ==, "Grain");
	g_assert_cmpfloat_with_epsilon(t->base_weight, 0.25, 1e-6);
	g_assert_cmpint(t->base_price, ==, 2);
	g_assert_true(t->is_ingredient);
	g_assert_cmpint(t->world_texture_archive, ==, 10024);
	g_assert_cmpint(t->world_texture_record, ==, 2);
	/* an index taken: refused, nothing changed */
	{
		LfItemTemplate numbers;
		g_autoptr(GError) taken = NULL;

		memset(&numbers, 0, sizeof(numbers));
		numbers.index = 8;
		numbers.name = (gchar *)"Twice";
		numbers.hit_points = 1;
		g_assert_false(lf_item_template_table_add_mod_item(templates, "x:8", twigs, &numbers, &taken));
		g_assert_error(taken, LF_ERROR, LF_ERROR_INVALID_DATA);
	}

	/* --- harvested: the pack's Grain, its picture the pack's --- */
	set_month(f, 6);
	(void)lay_crop(f, 210, 1, 2.0f, 0.0f);
	g_assert_true(activate_towards(f, 2.0f, 0.0f, &outcome));
	g_assert_cmpint(outcome, ==, LF_HARVEST_OUTCOME_HARVESTED);
	g_assert_cmpuint(count_items(f, "Grain"), >=, 1);
	grain = lf_item_new_custom(templates, 759, 0, FALSE, &error);
	g_assert_no_error(error);
	lf_item_get_inventory_texture(grain, &archive, &record);
	g_assert_cmpint(archive, ==, 10024);
	g_assert_cmpint(record, ==, 2);
	g_assert_cmpint(lf_item_template_table_get_base(templates, 759), >=, 0);

	/* --- with the pack: a saved one loads as itself --- */
	state = lf_item_save_state(grain);
	again = lf_item_new_from_state(templates, state, &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_item_get_template_index(again), ==, 759);
	name = lf_item_get_name(again);
	g_assert_true(g_str_has_prefix(name, "Grain"));
	/* and through the save game */
	save = lf_session_get_save_game(f->session);
	g_assert_true(lf_save_game_save(save, "grain", LF_SAVE_KIND_MANUAL, "Grain", &error));
	g_assert_no_error(error);
	g_assert_true(lf_save_game_load(save, "grain", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(count_items(f, "Grain"), >=, 1);

	/* --- without the pack (templates without its items): its base --- */
	without = lf_item_template_table_new(lf_session_get_items_file(f->session), lf_session_get_tables(f->session),
	                                     &error);
	g_assert_no_error(error);
	g_assert_false(lf_item_template_table_is_custom(without, 759));
	plain = lf_item_new_from_state(without, state, &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_item_get_template_index(plain), ==, lf_item_template_table_get_base(templates, 759));
	plain_name = lf_item_get_name(plain);
	g_assert_false(g_str_has_prefix(plain_name, "Grain"));
	lf_item_get_inventory_texture(plain, &archive, &record);
	g_assert_cmpint(archive, !=, 10024);
}


/* crops-parity: the pack's messages from its text database; librefall's
 * words without one; the reader's rows */
static void
test_texts(
	Fixture       *f,
	gconstpointer  data
){
	const HarvestCase *c;
	LfHarvestOutcome outcome;

	c = (const HarvestCase *)data;
	set_month(f, 6);
	(void)lay_crop(f, 210, 1, 2.0f, 0.0f);
	g_assert_true(activate_towards(f, 2.0f, 0.0f, &outcome));
	g_assert_cmpint(outcome, ==, LF_HARVEST_OUTCOME_HARVESTED);
	if (c->texts) {
		g_assert_true(g_str_has_prefix(last_message(f), "Gathered Grain"));
		g_assert_true(g_str_has_suffix(last_message(f), "!"));
	} else {
		g_assert_true(g_str_has_prefix(last_message(f), "You pick Grain"));
	}

	/* the reader: quoted rows, a trailing comma, a doubled quote, an
	 * unknown key, a bundle without the table */
	{
		g_autoptr(GPtrArray) sources = NULL;
		LfDfmod *mod;
		guint i;

		sources = lf_vfs_get_sources(f->world.vfs);
		mod = NULL;
		for (i = 0; sources != NULL && i < sources->len; i++)
			if (LF_IS_DFMOD(g_ptr_array_index(sources, i)))
				mod = LF_DFMOD(g_ptr_array_index(sources, i));
		g_assert_nonnull(mod);
		if (c->texts) {
			g_autofree gchar *once = lf_dfmod_read_text(mod, "SuccessOnce");
			g_autofree gchar *amount = lf_dfmod_read_text(mod, "SuccessAmount");
			g_autofree gchar *low = lf_dfmod_read_text(mod, "LowReputation");
			g_autofree gchar *none = lf_dfmod_read_text(mod, "Schema");

			g_assert_cmpstr(once, ==, "Gathered {0}!");
			g_assert_cmpstr(amount, ==, "Gathered {0} x{1}!");
			g_assert_cmpstr(low, ==, "Keep off my \"field\"!");
			g_assert_null(none);
		} else {
			g_autofree gchar *once = lf_dfmod_read_text(mod, "SuccessOnce");

			g_assert_null(once);
		}
	}
}

/* crops-parity: Luck takes part in the chance and the amount */
static void
test_luck(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *space = NULL;
	LfEntity *player;
	guint got[2];
	guint total[2];
	guint region;
	guint pass;

	(void)data;
	/* --- the formulas --- */
	g_assert_cmpint(lf_harvest_success_chance(0, 50), ==, 50);
	g_assert_cmpint(lf_harvest_success_chance(0, 100), ==, 60);
	g_assert_cmpint(lf_harvest_success_chance(0, 0), ==, 40);
	g_assert_cmpint(lf_harvest_success_chance(60, 50), ==, 80);
	g_assert_cmpint(lf_harvest_success_chance(100, 50), ==, 100);
	g_assert_cmpint(lf_harvest_success_chance(100, 100), ==, 100);
	g_assert_cmpint(lf_harvest_success_chance(100, 0), ==, 90);
	g_assert_cmpint(lf_harvest_amount(0, 50, 1), ==, 1);
	g_assert_cmpint(lf_harvest_amount(50, 50, 1), ==, 2);
	g_assert_cmpint(lf_harvest_amount(100, 50, 1), ==, 3);
	g_assert_cmpint(lf_harvest_amount(0, 100, 50), ==, 2);    /* luck 100: one more at a roll <= 50 */
	g_assert_cmpint(lf_harvest_amount(0, 100, 51), ==, 1);
	g_assert_cmpint(lf_harvest_amount(50, 10, 40), ==, 1);    /* luck 10: one fewer at a roll <= 40 */
	g_assert_cmpint(lf_harvest_amount(50, 10, 41), ==, 2);
	g_assert_cmpint(lf_harvest_amount(0, 1, 1), ==, 1);       /* never below one */

	/* --- in play: an untrained player, unlucky then lucky, rolls on
	 * 40 crops each (AlwaysSuccesful off) --- */
	space = g_strdup_printf("exterior:%d,%d", f->px, f->py);
	player = LF_ENTITY(lf_session_get_player(f->session));
	lf_entity_set_skill(player, LF_SKILL_MEDICAL, 0);
	/* the farm's region thinks well of the player */
	g_assert_true(lf_maps_file_find_location_at_map_pixel(lf_world_get_maps(lf_session_get_world(f->session)),
	                                                      f->px, f->py, &region, NULL, NULL));
	lf_crime_system_change_legal_reputation(lf_session_get_crime(f->session), (gint)region, 50, NULL);
	set_month(f, 6);
	for (pass = 0; pass < 2; pass++) {
		guint i;

		lf_entity_set_permanent_attribute(player, LF_ATTRIBUTE_LUCK, pass == 0 ? 1 : 100);
		got[pass] = 0;
		total[pass] = 0;
		for (i = 0; i < 40; i++) {
			LfHarvestOutcome outcome;
			gint amount;
			guint crop;

			/* a crop of its own place each (a picked one stays picked) */
			crop = lay_crop(f, 210, 1, 2.0f, 10.0f + (gfloat)(pass * 40 + i));
			outcome = lf_harvest_flat(f->harvest, f->scene, space, crop, &amount);
			if (outcome == LF_HARVEST_OUTCOME_HARVESTED) {
				got[pass]++;
				total[pass] += (guint)amount;
				g_assert_cmpint(amount, >=, 1);
				g_assert_cmpint(amount, <=, 2);
			} else {
				g_assert_cmpint(outcome, ==, LF_HARVEST_OUTCOME_NOTHING);
				g_assert_cmpstr(last_message(f), ==, "Only weeds.");
			}
		}
		g_test_message("luck %d: %u of 40 harvested, %u ingredient(s)", pass == 0 ? 1 : 100, got[pass],
		               total[pass]);
	}
	/* chance 41 % against 60 %, at most one each against up to two */
	g_assert_cmpuint(got[1], >, got[0]);
	g_assert_cmpuint(total[1], >, total[0]);
	g_assert_cmpuint(total[0], ==, got[0]);
}

/* crops-parity: a farm's crop and a region that thinks ill of the
 * player: refused (LowReputation) in grab mode, stolen in steal mode and
 * the theft recorded when seen (TheftDetected); Info mode warns */
static void
test_theft(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *space = NULL;
	LfCrimeSystem *crime;
	LfEntity *player;
	LfHarvestOutcome outcome;
	LfMapsFile *maps;
	guint region;
	guint crop;
	guint i;
	gboolean harvested;
	gboolean caught;

	(void)data;
	crime = lf_session_get_crime(f->session);
	g_assert_nonnull(crime);
	space = g_strdup_printf("exterior:%d,%d", f->px, f->py);
	maps = lf_world_get_maps(lf_session_get_world(f->session));
	g_assert_true(lf_maps_file_find_location_at_map_pixel(maps, f->px, f->py, &region, NULL, &error));
	g_assert_no_error(error);
	player = LF_ENTITY(lf_session_get_player(f->session));
	lf_entity_set_skill(player, LF_SKILL_MEDICAL, 100);   /* every roll a harvest */
	set_month(f, 6);

	/* --- in good standing: the farmer's crop is the player's to pick --- */
	lf_crime_system_change_legal_reputation(crime, (gint)region, 10, NULL);
	g_assert_cmpint(lf_crime_system_get_legal_reputation(crime, (gint)region), >=, 0);
	(void)lay_crop(f, 210, 1, 2.0f, 0.0f);
	g_assert_true(activate_towards(f, 2.0f, 0.0f, &outcome));
	g_assert_cmpint(outcome, ==, LF_HARVEST_OUTCOME_HARVESTED);
	g_assert_cmpint(lf_crime_system_get_crime(crime), ==, LF_CRIME_NONE);

	/* --- in ill repute: grab mode is refused with the pack's words --- */
	lf_crime_system_change_legal_reputation(crime, (gint)region,
	                                        -10 - lf_crime_system_get_legal_reputation(crime, (gint)region), NULL);
	g_assert_cmpint(lf_crime_system_get_legal_reputation(crime, (gint)region), <, 0);
	crop = lay_crop(f, 210, 1, 2.0f, 1.0f);
	g_assert_true(activate_towards(f, 2.0f, 1.0f, &outcome));
	g_assert_cmpint(outcome, ==, LF_HARVEST_OUTCOME_FORBIDDEN);
	g_assert_cmpstr(last_message(f), ==, "Keep off my \"field\"!");
	g_assert_true(lf_scene_get_flat_visible(f->scene, crop));
	/* Info mode says so */
	g_assert_true(activate_mode(f, 2.0f, 1.0f, LF_ACTIVATION_MODE_INFO, &outcome));
	g_assert_cmpint(outcome, ==, LF_HARVEST_OUTCOME_DESCRIBED);
	g_assert_nonnull(strstr(last_message(f), "the farmer does not want you here"));
	/* steal mode through the ray takes it */
	g_assert_true(activate_mode(f, 2.0f, 1.0f, LF_ACTIVATION_MODE_STEAL, &outcome));
	g_assert_true(outcome == LF_HARVEST_OUTCOME_HARVESTED || outcome == LF_HARVEST_OUTCOME_CAUGHT);
	g_assert_false(lf_scene_get_flat_visible(f->scene, crop));
	lf_crime_system_clear_crime(crime);

	/* --- steal mode: a master pickpocket mostly goes unseen (5 %); an
	 * unskilled one mostly not (95 %) --- */
	lf_entity_set_skill(player, LF_SKILL_PICKPOCKET, 100);
	harvested = FALSE;
	for (i = 0; i < 20 && !harvested; i++) {
		crop = lay_crop(f, 210, 1, 2.0f, 20.0f + (gfloat)i);
		outcome = lf_harvest_flat_full(f->harvest, f->scene, space, crop, LF_ACTIVATION_MODE_STEAL, NULL);
		g_assert_true(outcome == LF_HARVEST_OUTCOME_HARVESTED || outcome == LF_HARVEST_OUTCOME_CAUGHT);
		harvested = outcome == LF_HARVEST_OUTCOME_HARVESTED;
		g_assert_false(lf_scene_get_flat_visible(f->scene, crop));
		g_assert_true(g_str_has_prefix(outcome == LF_HARVEST_OUTCOME_CAUGHT ?
		                               (const gchar *)g_ptr_array_index(f->messages, f->messages->len - 2) :
		                               last_message(f), "Gathered"));
	}
	g_assert_true(harvested);
	lf_crime_system_clear_crime(crime);
	lf_entity_set_skill(player, LF_SKILL_PICKPOCKET, 0);
	caught = FALSE;
	for (i = 0; i < 20 && !caught; i++) {
		crop = lay_crop(f, 210, 1, 2.0f, 50.0f + (gfloat)i);
		outcome = lf_harvest_flat_full(f->harvest, f->scene, space, crop, LF_ACTIVATION_MODE_STEAL, NULL);
		caught = outcome == LF_HARVEST_OUTCOME_CAUGHT;
	}
	g_assert_true(caught);
	g_assert_cmpstr(last_message(f), ==, "Thief in the field!");
	g_assert_cmpint(lf_crime_system_get_crime(crime), ==, LF_CRIME_THEFT);
	/* the stolen crop is the player's all the same */
	g_assert_cmpuint(count_items(f, "Grain"), >=, 3);

	/* --- a crop no location owns (the wilds) is anyone's --- */
	{
		g_autoptr(LfScene) wild = NULL;
		gfloat at[3] = { 0.0f, 0.0f, 0.0f };

		wild = lf_scene_new(lf_session_get_assets(f->session), NULL);
		g_assert_true(lf_scene_add_flat(wild, 210, 1, at, &error));
		g_assert_no_error(error);
		outcome = lf_harvest_flat(f->harvest, wild, "exterior:50,50", 0, NULL);
		g_assert_cmpint(outcome, ==, LF_HARVEST_OUTCOME_HARVESTED);
	}
}

/* crops-parity: Info mode names the ingredient (in season, out of
 * season, picked) and takes nothing, as far as the activation ray */
static void
test_info(
	Fixture       *f,
	gconstpointer  data
){
	LfHarvestOutcome outcome;
	guint crop;
	guint far;

	(void)data;
	set_month(f, 6);
	crop = lay_crop(f, 210, 1, 2.0f, 0.0f);
	g_assert_true(activate_mode(f, 2.0f, 0.0f, LF_ACTIVATION_MODE_INFO, &outcome));
	g_assert_cmpint(outcome, ==, LF_HARVEST_OUTCOME_DESCRIBED);
	g_assert_cmpstr(last_message(f), ==, "Grain: ready to harvest.");
	g_assert_true(lf_scene_get_flat_visible(f->scene, crop));
	g_assert_cmpuint(lf_harvest_get_picked_count(f->harvest), ==, 0);
	g_assert_cmpuint(count_items(f, "Grain"), ==, 0);

	/* far off: Info reaches it, a hand does not (the reach stays) */
	far = lay_crop(f, 210, 2, 12.0f, 0.0f);
	g_assert_false(activate_towards(f, 12.0f, 0.0f, &outcome));
	g_assert_true(activate_mode(f, 12.0f, 0.0f, LF_ACTIVATION_MODE_INFO, &outcome));
	g_assert_cmpint(outcome, ==, LF_HARVEST_OUTCOME_DESCRIBED);
	g_assert_cmpstr(last_message(f), ==, "TestItem008: out of season.");
	g_assert_true(lf_scene_get_flat_visible(f->scene, far));

	/* picked: when it grows back */
	g_assert_true(activate_towards(f, 2.0f, 0.0f, &outcome));
	g_assert_cmpint(outcome, ==, LF_HARVEST_OUTCOME_HARVESTED);
	g_assert_true(activate_mode(f, 2.0f, 0.0f, LF_ACTIVATION_MODE_INFO, &outcome));
	g_assert_cmpstr(last_message(f), ==, "Grain: picked; grows back in 3 days.");
	/* the activate hook carries the mode: "info" names, takes nothing */
	{
		g_autoptr(LfHookEvent) event = NULL;
		guint before;

		before = lf_harvest_get_picked_count(f->harvest);
		event = lf_hook_event_new(LF_HOOK_ACTIVATE);
		lf_hook_event_set_string(event, "mode", "info");
		(void)lf_hook_bus_emit(lf_session_get_hooks(f->session), event);
		g_assert_cmpuint(lf_harvest_get_picked_count(f->harvest), ==, before);
	}
}

/* the look drawn for flat @i */
static void
assert_look(
	LfScene *scene,
	guint    i,
	guint    archive,
	guint    record
){
	guint a;
	guint r;

	g_assert_true(lf_scene_get_flat_look(scene, i, &a, &r));
	g_assert_cmpuint(a, ==, archive);
	g_assert_cmpuint(r, ==, record);
}

/* crops-parity: a classic crop turns to the small snowy plant in winter
 * (no crop then but to Info mode) and back in spring, when the calendar
 * turns with the pixel streamed in and when the pixel loads in winter */
static void
test_winter(
	Fixture       *f,
	gconstpointer  data
){
	LfHarvestOutcome outcome;
	LfOverworld *overworld;
	guint crop;
	guint a;

	(void)data;
	overworld = lf_world_get_overworld(lf_session_get_world(f->session));
	set_month(f, 6);
	lf_session_step(f->session, 0.05);
	crop = lay_crop(f, LF_HARVEST_CLASSIC_ARCHIVE, 5, 2.0f, 0.0f);
	/* the crops read again: the standing scenes are dressed anew */
	lf_harvest_reload_crops(f->harvest);
	lf_harvest_update(f->harvest);
	g_assert_cmpint(lf_scene_get_season(f->scene), ==, LF_WORLD_SEASON_SUMMER);
	assert_look(f->scene, crop, LF_HARVEST_CLASSIC_ARCHIVE, 5);
	g_assert_false(lf_harvest_is_winter_plant(f->harvest, f->scene, crop));
	g_assert_true(lf_scene_get_flat(f->scene, crop, &a, NULL, NULL));
	g_assert_cmpuint(a, ==, LF_HARVEST_CLASSIC_ARCHIVE);

	/* --- winter: the snowy plant, the flat still the crop's record --- */
	set_month(f, 0);
	lf_session_step(f->session, 0.05);
	g_assert_cmpint(lf_scene_get_season(f->scene), ==, LF_WORLD_SEASON_WINTER);
	assert_look(f->scene, crop, LF_HARVEST_WINTER_ARCHIVE, LF_HARVEST_WINTER_RECORD);
	g_assert_true(lf_harvest_is_winter_plant(f->harvest, f->scene, crop));
	g_assert_true(lf_scene_get_flat(f->scene, crop, &a, NULL, NULL));
	g_assert_cmpuint(a, ==, LF_HARVEST_CLASSIC_ARCHIVE);
	/* not a crop: the activation goes on; Info mode says why */
	g_assert_false(activate_towards(f, 2.0f, 0.0f, &outcome));
	g_assert_cmpint(lf_harvest_flat(f->harvest, f->scene, "exterior:x", crop, NULL), ==,
	                LF_HARVEST_OUTCOME_NOT_A_CROP);
	g_assert_true(lf_scene_get_flat_visible(f->scene, crop));
	g_assert_true(activate_mode(f, 2.0f, 0.0f, LF_ACTIVATION_MODE_INFO, &outcome));
	g_assert_cmpint(outcome, ==, LF_HARVEST_OUTCOME_DESCRIBED);
	g_assert_cmpstr(last_message(f), ==, "TestItem008: nothing to harvest in winter.");

	/* --- spring: the crop again, harvestable --- */
	set_month(f, 2);
	lf_session_step(f->session, 0.05);
	assert_look(f->scene, crop, LF_HARVEST_CLASSIC_ARCHIVE, 5);
	g_assert_true(activate_towards(f, 2.0f, 0.0f, &outcome));
	g_assert_cmpint(outcome, ==, LF_HARVEST_OUTCOME_HARVESTED);

	/* --- a pixel loading in winter shows the plant at once --- */
	set_month(f, 0);
	lf_session_step(f->session, 0.05);
	crop = lay_crop(f, LF_HARVEST_CLASSIC_ARCHIVE, 5, 2.0f, 1.0f);
	assert_look(f->scene, crop, LF_HARVEST_CLASSIC_ARCHIVE, 5);     /* laid after the dressing */
	lf_harvest_reload_crops(f->harvest);
	g_signal_emit_by_name(overworld, "pixel-loaded", f->px, f->py);
	assert_look(f->scene, crop, LF_HARVEST_WINTER_ARCHIVE, LF_HARVEST_WINTER_RECORD);
	g_assert_true(lf_harvest_is_winter_plant(f->harvest, f->scene, crop));
}

/* crops-parity: DET's seasonal crop archive 10035 draws the season's
 * record (summer 10036, winter 10038; the fall one missing: its own) */
static void
test_seasons(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfScene) scene = NULL;
	gfloat at[3] = { 0.0f, 0.0f, 0.0f };

	(void)data;
	scene = lf_scene_new(lf_session_get_assets(f->session), NULL);
	g_assert_true(lf_scene_add_flat(scene, 10035, 0, at, &error));
	g_assert_no_error(error);
	/* a new scene is summer until told */
	assert_look(scene, 0, 10036, 0);
	lf_scene_set_season(scene, LF_WORLD_SEASON_SPRING);
	assert_look(scene, 0, 10035, 0);
	lf_scene_set_season(scene, LF_WORLD_SEASON_FALL);
	assert_look(scene, 0, 10035, 0);
	lf_scene_set_season(scene, LF_WORLD_SEASON_WINTER);
	assert_look(scene, 0, 10038, 0);
	lf_scene_set_season(scene, LF_WORLD_SEASON_SUMMER);
	assert_look(scene, 0, 10036, 0);
	/* in the streamed world: the calendar's season */
	set_month(f, 0);
	lf_session_step(f->session, 0.05);
	g_assert_true(lf_scene_add_flat(f->scene, 10035, 0, at, &error));
	g_assert_no_error(error);
	lf_session_step(f->session, 0.05);
	assert_look(f->scene, lf_scene_get_flat_count(f->scene) - 1, 10038, 0);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add("/harvest/crops", Fixture, NULL, fixture_setup, test_crops, fixture_teardown);
	g_test_add("/harvest/settings-live", Fixture, NULL, fixture_setup, test_settings_live, fixture_teardown);
	g_test_add("/harvest/give-refuse-regrow", Fixture, NULL, fixture_setup, test_give_refuse_regrow,
	           fixture_teardown);
	g_test_add("/harvest/save-load", Fixture, NULL, fixture_setup, test_save_load, fixture_teardown);
	g_test_add("/harvest/custom-ingredients", Fixture, NULL, fixture_setup, test_custom_ingredients,
	           fixture_teardown);
	/* crops-parity */
	g_test_add("/harvest/texts", Fixture, &CASE_DEFAULT, fixture_setup, test_texts, fixture_teardown);
	g_test_add("/harvest/texts-fallback", Fixture, &CASE_PLAIN, fixture_setup, test_texts, fixture_teardown);
	g_test_add("/harvest/luck", Fixture, &CASE_STRICT, fixture_setup, test_luck, fixture_teardown);
	g_test_add("/harvest/theft", Fixture, &CASE_STRICT, fixture_setup, test_theft, fixture_teardown);
	g_test_add("/harvest/info", Fixture, &CASE_DEFAULT, fixture_setup, test_info, fixture_teardown);
	g_test_add("/harvest/winter", Fixture, &CASE_DEFAULT, fixture_setup, test_winter, fixture_teardown);
	g_test_add("/harvest/seasons", Fixture, &CASE_DEFAULT, fixture_setup, test_seasons, fixture_teardown);
	return g_test_run();
}
