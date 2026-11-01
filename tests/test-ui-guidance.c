/*
 * test-ui-guidance.c - the quest log window and the guidance HUD (M8, U8.2)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The presentation of LfQuestGuidance on a session of the synthetic town
 * and dungeon (tests/fixtures/lf-test-m6.c) with the windows installed
 * on a UI manager without a skin (the 320x200 canvas): the quest log's
 * rows, zone headers, selection and buttons (track, abandon and
 * reclaim, filter, sort, guide, repair, search typed through keys,
 * close), the HUD tracker's lines, the herald's queue and fade (M19:
 * the big content's announcements too), the
 * beacon's label on and off the screen and the compass mark, the travel
 * map's quest marks and its place for a quest, the journal's entries
 * opening the map, the quest-log action, and a dismissed quest question
 * asked again.  No real game data.
 */

#include <librefall.h>
#include <string.h>
#include <glib/gstdio.h>

#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-maps.h"
#include "fixtures/lf-test-quest.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-world.h"
#include "quest/lf-quest-machine-private.h"
#include "quest/lf-quest-session-world-private.h"

/* the spaces world's town blocks: building 1 has the interior */
#define TAVERN (1)

/* an invented quest in the dungeon of Castle Test: be there, kill two rats */
static const gchar *quest_guide =
	"Quest: TQGUIDE\n"
	"DisplayName: The Rats of the Keep\n"
	"QRC:\n"
	"\n"
	"QuestLogEntry:  [1010]\n"
	"Rats infest _keep_.\n"
	"\n"
	"QBN:\n"
	"Place _keep_ permanent oldkeep\n"
	"\n"
	"Foe _rats_ is 2 Rat\n"
	"\n"
	"--\tQuest start-up:\n"
	"\tlog 1010 step 0\n"
	"\tplace foe _rats_ at _keep_\n"
	"\tpc at _keep_ set _there_\n"
	"\n"
	"variable _there_\n"
	"\n"
	"_cleared_ task:\n"
	"\tkilled 2 _rats_\n"
	"\tend quest\n";

/* an invented quest that asks a question at its start */
static const gchar *quest_ask =
	"Quest: TQASK\n"
	"QRC:\n"
	"QuestLogEntry:  [1010]\n"
	"A question waits.\n"
	"\n"
	"Message:  1011\n"
	"Will you help?\n"
	"\n"
	"QBN:\n"
	"--\tQuest start-up:\n"
	"\tlog 1010 step 0\n"
	"\tprompt 1011 yes _yes_ no _no_\n"
	"\n"
	"variable _yes_\n"
	"variable _no_\n";

typedef struct {
	LfTsWorld            world;
	gchar               *dfu;
	gchar               *saves;
	LfSession           *session;
	LfQuestMachine      *machine;
	LfQuestSessionWorld *qworld;
	LfQuestGuidance     *guidance;
} Fx;

static void
add_winter_textures(const gchar *arena2)
{
	static const gchar *pairs[][2] = {
		{ "TEXTURE.302", "TEXTURE.303" },
		{ "TEXTURE.504", "TEXTURE.505" },
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(pairs); i++) {
		g_autofree gchar *from = NULL;
		g_autofree gchar *to = NULL;
		g_autofree gchar *contents = NULL;
		gsize length;

		from = g_build_filename(arena2, pairs[i][0], NULL);
		to = g_build_filename(arena2, pairs[i][1], NULL);
		if (g_file_test(to, G_FILE_TEST_EXISTS))
			continue;
		g_assert_true(g_file_get_contents(from, &contents, &length, NULL));
		g_assert_true(g_file_set_contents(to, contents, (gssize)length, NULL));
	}
}

static LfQuestSiteBuilding *
site(
	guint bx,
	guint by,
	guint record,
	gint  type
){
	LfQuestSiteBuilding *b;
	LfQuestMarker marker;

	b = lf_quest_site_building_new(bx, by, record, type);
	b->quality = 10;
	marker.position[0] = 2.0f;
	marker.position[1] = 0.0f;
	marker.position[2] = -3.0f;
	g_array_append_val(b->spawn_markers, marker);
	marker.position[0] = 4.0f;
	g_array_append_val(b->item_markers, marker);
	return b;
}

/* block 0's building is a tavern, block 1's a guild hall, block 2's a house */
static GPtrArray *
fake_buildings(
	LfQuestSessionWorld *world,
	LfLocation          *location,
	gpointer             user_data
){
	GPtrArray *out;

	(void)world;
	(void)user_data;
	out = g_ptr_array_new_with_free_func((GDestroyNotify)lf_quest_site_building_free);
	if (g_strcmp0(lf_location_get_name(location), LF_TS_TOWN_NAME) != 0)
		return out;
	g_ptr_array_add(out, site(0, 0, TAVERN, LF_BUILDING_TYPE_TAVERN));
	g_ptr_array_add(out, site(1, 0, TAVERN, LF_BUILDING_TYPE_GUILD_HALL));
	g_ptr_array_add(out, site(2, 0, TAVERN, LF_BUILDING_TYPE_HOUSE1));
	return out;
}

static gboolean
fake_dungeon(
	LfQuestSessionWorld *world,
	LfLocation          *location,
	GArray              *spawn,
	GArray              *item,
	gpointer             user_data
){
	LfQuestMarker marker;

	(void)world;
	(void)user_data;
	if (!lf_location_has_dungeon(location))
		return TRUE;
	marker.position[0] = 1.0f;
	marker.position[1] = 0.5f;
	marker.position[2] = -1.0f;
	g_array_append_val(spawn, marker);
	marker.position[0] = 3.0f;
	g_array_append_val(spawn, marker);
	marker.position[0] = 5.0f;
	g_array_append_val(item, marker);
	return TRUE;
}

static void
fx_setup(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *guide = NULL;

	(void)data;
	lf_ts_world_setup(&f->world);
	lf_td_rm_rf(f->world.arena2);
	g_clear_pointer(&f->world.arena2, g_free);
	f->world.arena2 = lf_tl_make_spaces_world(f->world.root);
	add_winter_textures(f->world.arena2);
	lf_tm_add_m3_data(f->world.arena2);
	lf_tm6_add_m6_data(f->world.arena2);
	g_clear_object(&f->world.vfs);
	f->world.vfs = lf_vfs_new(f->world.arena2);

	f->dfu = g_build_filename(f->world.root, "dfu", NULL);
	lf_tm6_write_quest_pack(f->dfu);
	guide = g_build_filename(f->dfu, "Quests", "TQGUIDE.txt", NULL);
	g_assert_true(g_file_set_contents(guide, quest_guide, -1, NULL));
	g_clear_pointer(&guide, g_free);
	guide = g_build_filename(f->dfu, "Quests", "TQASK.txt", NULL);
	g_assert_true(g_file_set_contents(guide, quest_ask, -1, NULL));
	f->saves = g_build_filename(f->world.root, "saves", NULL);
	g_object_set(f->world.config, "start-cell-x", LF_TS_TOWN_X, "start-cell-y", LF_TS_TOWN_Y,
	             "start-in-dungeon", FALSE, "debug-seed", 7, "debug-fixed-dt", 1.0 / 60.0,
	             "saves-dir", f->saves, "quests-source", "dfu", "quests-dfu-path", f->dfu,
	             "quests-guidance", LF_QUEST_GUIDANCE_TIER_EXACT, NULL);

	f->session = lf_ts_world_new_session(&f->world);
	f->machine = lf_session_get_quest_machine(f->session);
	f->qworld = lf_session_get_quest_world(f->session);
	f->guidance = lf_quest_guidance_get_for_session(f->session);
	g_assert_nonnull(f->guidance);
	g_assert_true(lf_quest_guidance_attach(f->session) == f->guidance);
	lf_quest_session_world_set_sites_funcs(f->qworld, fake_buildings, fake_dungeon, NULL);

	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	g_assert_true(lf_session_run_headless(f->session, 2, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(f->session)), ==, LF_SPACE_EXTERIOR);
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->session);
	g_clear_pointer(&f->dfu, g_free);
	g_clear_pointer(&f->saves, g_free);
	lf_ts_world_teardown(&f->world);
}

static void
run(
	Fx    *f,
	guint  frames
){
	g_autoptr(GError) error = NULL;

	g_assert_true(lf_session_run_headless(f->session, frames, &error));
	g_assert_no_error(error);
}

static guint64
start(
	Fx          *f,
	const gchar *name
){
	g_autoptr(GError) error = NULL;
	guint64 uid;

	uid = lf_quest_machine_start_quest_by_name(f->machine, name, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(uid, >, 0);
	return uid;
}

/* the windows and the HUD on a manager without a skin */
static LfUiManager *
make_ui(Fx *f)
{
	g_autoptr(GError) error = NULL;
	LfUiManager *ui;

	ui = lf_ui_manager_new(f->world.config, f->world.hooks);
	g_assert_true(lf_ui_hud_create(ui, f->session, &error));
	g_assert_no_error(error);
	g_assert_true(lf_ui_windows_install(ui, f->session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(ui, 320, 200);
	return ui;
}

static void
press(
	LfUiManager *ui,
	const gchar *name
){
	g_assert_true(lf_ui_quest_log_window_click(ui, name));
}

/* a key to the quest log's root (it holds the focus while open) */
static void
key(
	LfUiManager *ui,
	const gchar *name
){
	g_autoptr(LfHookEvent) args = NULL;

	args = lf_hook_event_new(LF_HOOK_UI_EVENT);
	lf_hook_event_set_string(args, "key", name);
	lf_ui_frame_run_script(lf_ui_manager_get_frame(ui, LF_UI_QUEST_LOG_WINDOW_NAME),
	                       LF_UI_SCRIPT_ON_KEY_DOWN, args);
}

static const gchar *
details(LfUiManager *ui)
{
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(ui, "QuestLogWindowDetails");
	g_assert_nonnull(frame);
	return lf_ui_font_string_get_text(LF_UI_FONT_STRING(frame));
}

static const gchar *
row_text(
	LfUiManager *ui,
	guint        row
){
	g_autofree gchar *name = g_strdup_printf("QuestLogWindowRow%uText", row);

	return lf_ui_font_string_get_text(LF_UI_FONT_STRING(lf_ui_manager_get_frame(ui, name)));
}

/* --- the quest log window --- */

static void
test_quest_log(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfUiManager) ui = NULL;
	LfUiFrame *title;
	guint64 town;
	guint64 keep;

	(void)data;
	ui = make_ui(f);
	town = start(f, "TQTOWN");
	keep = start(f, "TQGUIDE");
	run(f, 12);

	/* J opens it: two quests under two zones (both in region 0 here: one header) */
	g_assert_true(lf_ui_windows_handle_action(ui, "quest-log"));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_QUEST_LOG));
	title = lf_ui_manager_get_frame(ui, "QuestLogWindowTitle");
	g_assert_cmpstr(lf_ui_font_string_get_text(LF_UI_FONT_STRING(title)), ==, "Quest Log (2)");
	g_assert_cmpuint(lf_ui_quest_log_window_get_row_count(ui), ==, 3);
	g_assert_cmpstr(row_text(ui, 1), ==, "+ The Rats of the Keep");
	g_assert_cmpstr(row_text(ui, 2), ==, "+ The Tavern Test");
	/* the first quest is selected and described */
	g_assert_cmpuint(lf_ui_quest_log_window_get_selected(ui), ==, keep);
	g_assert_nonnull(strstr(details(ui), "The Rats of the Keep"));
	g_assert_nonnull(strstr(details(ui), "- Go to Castle Test"));
	g_assert_nonnull(strstr(details(ui), "(0/2)"));

	/* a click on the third row selects the town quest */
	g_assert_true(lf_ui_button_click(LF_UI_BUTTON(lf_ui_manager_get_frame(ui, "QuestLogWindowRow2")), 0));
	g_assert_cmpuint(lf_ui_quest_log_window_get_selected(ui), ==, town);
	/* its note still lies at the house: found there first */
	g_assert_nonnull(strstr(details(ui), "Find"));
	/* the exact tier: the distance to the inn's door follows the first objective */
	g_assert_nonnull(strstr(details(ui), " m]"));

	/* untrack, track */
	press(ui, "Track");
	g_assert_false(lf_quest_guidance_is_tracked(f->guidance, town));
	g_assert_cmpstr(row_text(ui, 2), ==, "The Tavern Test");
	press(ui, "Track");
	g_assert_true(lf_quest_guidance_is_tracked(f->guidance, town));

	/* abandon: it leaves the active list; reclaim it from the abandoned one */
	press(ui, "Abandon");
	g_assert_true(lf_quest_guidance_is_abandoned(f->guidance, town));
	g_assert_cmpuint(lf_ui_quest_log_window_get_row_count(ui), ==, 2);
	press(ui, "Filter");   /* tracked */
	press(ui, "Filter");   /* abandoned */
	g_assert_cmpuint(lf_ui_quest_log_window_get_row_count(ui), ==, 2);
	g_assert_cmpuint(lf_ui_quest_log_window_get_selected(ui), ==, town);
	g_assert_nonnull(strstr(details(ui), "abandoned"));
	press(ui, "Abandon");  /* Reclaim */
	g_assert_false(lf_quest_guidance_is_abandoned(f->guidance, town));
	press(ui, "Filter");   /* all */
	press(ui, "Filter");   /* active */

	/* sort by name: no headers */
	press(ui, "Sort");
	g_assert_cmpuint(lf_ui_quest_log_window_get_row_count(ui), ==, 2);

	/* search through the keys */
	press(ui, "Search");
	key(ui, "t");
	key(ui, "a");
	key(ui, "v");
	g_assert_cmpuint(lf_ui_quest_log_window_get_row_count(ui), ==, 1);
	key(ui, "Backspace");
	key(ui, "Backspace");
	key(ui, "Backspace");
	key(ui, "Enter");
	g_assert_cmpuint(lf_ui_quest_log_window_get_row_count(ui), ==, 2);
	g_assert_true(lf_ui_quest_log_window_set_view(ui, LF_QUEST_LOG_FILTER_ACTIVE, LF_QUEST_LOG_SORT_ZONE,
	                                              "nothing like it"));
	g_assert_cmpuint(lf_ui_quest_log_window_get_row_count(ui), ==, 0);
	g_assert_nonnull(strstr(details(ui), "No quest matches"));
	g_assert_true(lf_ui_quest_log_window_set_view(ui, LF_QUEST_LOG_FILTER_ACTIVE, LF_QUEST_LOG_SORT_ZONE, NULL));

	/* the character's guidance tier cycles: journal, town, exact, the option */
	press(ui, "Guide");
	g_assert_cmpint(lf_quest_guidance_get_character_tier(f->guidance), ==, LF_QUEST_GUIDANCE_TIER_JOURNAL);
	press(ui, "Guide");
	press(ui, "Guide");
	g_assert_cmpint(lf_quest_guidance_get_character_tier(f->guidance), ==, LF_QUEST_GUIDANCE_TIER_EXACT);
	press(ui, "Guide");
	g_assert_cmpint(lf_quest_guidance_get_character_tier(f->guidance), ==, -1);

	/* repair reports in the details */
	press(ui, "Repair");
	g_assert_true(strstr(lf_ui_font_string_get_text(LF_UI_FONT_STRING(
	              lf_ui_manager_get_frame(ui, "QuestLogWindowDetails"))), "active quests") != NULL);

	/* the action toggles it closed; Close too */
	g_assert_true(lf_ui_windows_handle_action(ui, "quest-log"));
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_QUEST_LOG));
	g_assert_true(lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_QUEST_LOG));
	press(ui, "Close");
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_QUEST_LOG));
	g_assert_false(lf_ui_quest_log_window_click(ui, "Nonsense"));
}

/* --- the Map button and the journal's entries --- */

/* the travel map's placement of tests/test-travel-map.c: region 0's map
 * at 90,190, so the town's pixel 100,200 lies on it */
static const gchar *travel_table =
	"provenance:\n  source: test\n  license: test\n"
	"data:\n"
	"  dot-colors: [237, 240, 243, 246, 0, 53, 51, 55, 96, 101, 39, 33, 35, 37]\n"
	"  identify-color: 244\n"
	"  maps:\n"
	"    - {name: FMAPAI00.IMG, x: 90, y: 190, scale: 1}\n"
	"    - {name: FMAPBI00.IMG, x: 200, y: 190, scale: 1}\n"
	"    - {name: FMAP0I02.IMG, x: 0, y: 0, scale: 4}\n";

static void
test_quest_log_map(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(GError) error = NULL;
	const LfQuestBinding *inn;
	const gchar *selection;
	guint64 town;

	(void)data;
	/* region 0's map covers the town's pixel (tests/test-travel-map.c's placement) */
	g_assert_true(lf_tables_load_data(lf_tables_get_default(), "travel-map", travel_table, &error));
	g_assert_no_error(error);
	ui = make_ui(f);
	town = start(f, "TQTOWN");
	run(f, 12);
	inn = lf_quest_machine_get_binding(f->machine, town, "inn");

	g_assert_true(lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_QUEST_LOG));
	g_assert_true(lf_ui_quest_log_window_select(ui, town));
	press(ui, "Map");
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_QUEST_LOG));
	g_assert_true(lf_ui_travel_map_window_is_open(ui));
	g_assert_cmpint(lf_ui_travel_map_window_get_region(ui), ==, inn->region);
	selection = lf_ui_travel_map_window_get_selection(ui, NULL, NULL);
	g_assert_cmpstr(selection, ==, LF_TS_TOWN_NAME);
	/* the tracked objective's location is marked (the exact tier) */
	g_assert_cmpuint(lf_ui_travel_map_window_get_quest_mark_count(ui), >=, 1);
	lf_ui_travel_map_window_close(ui);

	/* the journal: a click on the entry's first line opens the map there */
	g_assert_true(lf_ui_quest_journal_window_open(ui, &error));
	g_assert_no_error(error);
	{
		g_autoptr(LfHookEvent) click = NULL;
		LfUiFrame *text;
		LfUiRect rect;

		text = lf_ui_manager_get_frame(ui, "QuestJournalWindowText");
		g_assert_true(lf_ui_frame_get_rect(text, &rect));
		click = lf_hook_event_new(LF_HOOK_UI_EVENT);
		lf_hook_event_set_int(click, "button", 0);
		lf_hook_event_set_double(click, "x", (gdouble)(rect.x + 4.0f));
		lf_hook_event_set_double(click, "y", (gdouble)(rect.y + 1.0f));
		lf_ui_frame_run_script(lf_ui_manager_get_frame(ui, "QuestJournalWindowTextClick"),
		                       LF_UI_SCRIPT_ON_CLICK, click);
	}
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_QUEST_JOURNAL));
	g_assert_true(lf_ui_travel_map_window_is_open(ui));
	g_assert_cmpstr(lf_ui_travel_map_window_get_selection(ui, NULL, NULL), ==, LF_TS_TOWN_NAME);
	lf_ui_travel_map_window_close(ui);

	/* the journal tier marks nothing on the map */
	lf_quest_guidance_set_character_tier(f->guidance, LF_QUEST_GUIDANCE_TIER_JOURNAL);
	g_assert_true(lf_ui_travel_map_window_show_place(ui, inn->region, inn->location, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_ui_travel_map_window_get_quest_mark_count(ui), ==, 0);
	lf_ui_travel_map_window_close(ui);
}

/* --- the HUD: tracker, herald, beacon label, compass --- */

static void
test_hud(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(LfQuestWaypoint) w = NULL;
	g_autofree gchar *text = NULL;
	const gchar *label;
	gboolean on_screen;
	gfloat feet[3];
	gfloat eye[3];
	gfloat target[3];
	gfloat lerp;
	gfloat x;
	gfloat y;
	guint64 town;

	(void)data;
	ui = make_ui(f);
	/* off by default: nothing shows */
	town = start(f, "TQTOWN");
	run(f, 12);
	/* the note in hand (it lies at the house first): the delivery, the inn's door */
	lf_quest_world_give_item(lf_quest_machine_get_world(f->machine), lf_quest_machine_get_quest(f->machine, town), town,
	                         (guint)lf_quest_find_resource(lf_quest_machine_get_quest(f->machine, town), "note"), -1,
	                         LF_QUEST_GIVE_PC_SILENTLY);
	g_assert_true(lf_ui_guidance_update(ui, 0.5));
	g_assert_null(lf_ui_guidance_get_tracker_text(ui));
	g_assert_null(lf_ui_guidance_get_herald_text(ui));
	g_assert_null(lf_ui_guidance_get_beacon_label(ui, NULL, NULL, NULL));

	/* the tracker */
	g_object_set(f->world.config, "ui-quest-tracker", TRUE, "ui-quest-herald", TRUE,
	             "ui-quest-beacon", TRUE, NULL);
	lf_ui_guidance_update(ui, 0.5);
	text = lf_ui_guidance_get_tracker_text(ui);
	g_assert_nonnull(text);
	g_assert_true(g_str_has_prefix(text, "The Tavern Test\n- Bring"));
	g_assert_nonnull(strstr(text, " m)"));
	g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "HudQuestTracker")));
	g_clear_pointer(&text, g_free);
	/* hidden while a window is open */
	g_assert_true(lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_INVENTORY));
	lf_ui_guidance_update(ui, 0.5);
	g_assert_null(lf_ui_guidance_get_tracker_text(ui));
	g_assert_null(lf_ui_guidance_get_beacon_label(ui, NULL, NULL, NULL));
	lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_INVENTORY);

	/* the beacon's label: looking at the inn's door, then away from it */
	w = lf_quest_guidance_get_waypoint(f->guidance, town);
	g_assert_true(w->has_position);
	lf_session_get_player_position(f->session, feet);
	eye[0] = feet[0];
	eye[1] = feet[1] + 1.6f;
	eye[2] = feet[2];
	target[0] = w->position[0];
	target[1] = w->position[1] + 2.5f;
	target[2] = w->position[2];
	lf_ui_guidance_set_view(ui, eye, target, 60.0f);
	lf_ui_guidance_update(ui, 0.1);
	label = lf_ui_guidance_get_beacon_label(ui, &x, &y, &on_screen);
	g_assert_nonnull(label);
	g_assert_true(on_screen);
	g_assert_true(g_str_has_prefix(label, w->label));
	g_assert_cmpfloat_with_epsilon(x, 160.0f, 1.0f);
	g_assert_cmpfloat_with_epsilon(y, 100.0f, 1.0f);
	g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "HudQuestBeaconLabel")));
	/* looking the other way: pinned to an edge, with an arrow */
	target[0] = eye[0] - (w->position[0] - eye[0]);
	target[1] = eye[1];
	target[2] = eye[2] - (w->position[2] - eye[2]);
	lf_ui_guidance_set_view(ui, eye, target, 60.0f);
	lf_ui_guidance_update(ui, 0.1);
	label = lf_ui_guidance_get_beacon_label(ui, &x, &y, &on_screen);
	g_assert_nonnull(label);
	g_assert_false(on_screen);
	g_assert_true(strstr(label, " v") != NULL || strstr(label, " ^") != NULL ||
	              strstr(label, " >") != NULL || g_str_has_prefix(label, "< "));

	/* the compass mark */
	g_assert_true(lf_ui_guidance_get_compass_mark(ui, &lerp));
	g_assert_cmpfloat(lerp, >=, 0.0f);
	g_assert_cmpfloat(lerp, <=, 1.0f);
	g_assert_nonnull(lf_ui_manager_get_frame(ui, "HudCompassQuestMark"));

	/* the journal tier: no label, no compass mark */
	lf_quest_guidance_set_character_tier(f->guidance, LF_QUEST_GUIDANCE_TIER_JOURNAL);
	lf_ui_guidance_update(ui, 0.1);
	g_assert_null(lf_ui_guidance_get_beacon_label(ui, NULL, NULL, NULL));
	g_assert_false(lf_ui_guidance_get_compass_mark(ui, NULL));
	lf_quest_guidance_set_character_tier(f->guidance, -1);

	/* the herald: a new quest, shown, then gone after its time */
	start(f, "TQGUIDE");
	run(f, 12);
	lf_ui_guidance_update(ui, 0.1);
	g_assert_cmpstr(lf_ui_guidance_get_herald_text(ui), ==, "New quest: The Rats of the Keep");
	g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "HudQuestHerald")));
	lf_ui_guidance_update(ui, LF_UI_GUIDANCE_HERALD_SECONDS - 0.25);
	g_assert_cmpfloat(lf_ui_frame_get_alpha(lf_ui_manager_get_frame(ui, "HudQuestHerald")), <, 1.0f);
	lf_ui_guidance_update(ui, 0.5);
	g_assert_null(lf_ui_guidance_get_herald_text(ui));
	g_assert_false(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "HudQuestHerald")));

	/* M19 (U19.4): the big content's news reach the herald once it exists */
	{
		LfBigContent *content;

		content = lf_big_content_attach(f->session);
		g_assert_nonnull(content);
		lf_ui_guidance_update(ui, 0.1);
		g_signal_emit_by_name(content, "announce", "The Tide Wyrm rises from the water beside you!");
		lf_ui_guidance_update(ui, 0.1);
		g_assert_cmpstr(lf_ui_guidance_get_herald_text(ui), ==, "The Tide Wyrm rises from the water beside you!");
		lf_ui_guidance_update(ui, LF_UI_GUIDANCE_HERALD_SECONDS + 0.5);
		g_assert_null(lf_ui_guidance_get_herald_text(ui));
	}
}

/* --- a dismissed question asked again --- */

static void
test_prompt_again(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfUiManager) ui = NULL;
	g_autofree guint *pending = NULL;
	guint n;
	guint64 uid;


	(void)data;
	ui = make_ui(f);
	g_object_set(f->world.config, "quests-prompts-ask-again", TRUE, NULL);
	uid = start(f, "TQASK");
	run(f, 12);

	/* the question shows; Escape (the window closed) leaves it unanswered */
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_MESSAGE_BOX));
	g_assert_true(lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_MESSAGE_BOX));
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_MESSAGE_BOX));
	pending = lf_quest_machine_get_pending_prompts(f->machine, &n);
	g_assert_cmpuint(n, ==, 1);
	g_assert_cmpuint(lf_ui_guidance_get_pending_asks(ui), ==, 1);

	/* not before the delay, then again */
	lf_ui_guidance_update(ui, 1.0);
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_MESSAGE_BOX));
	lf_ui_guidance_update(ui, LF_UI_GUIDANCE_PROMPT_DELAY);
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_MESSAGE_BOX));
	g_assert_cmpuint(lf_ui_guidance_get_pending_asks(ui), ==, 0);

	/* answered this time: the quest hears it, nothing waits */
	g_assert_true(lf_ui_message_box_answer(ui, 0));
	run(f, 12);
	g_assert_true(lf_quest_machine_is_task_set(f->machine, uid, "yes"));
	g_assert_cmpuint(lf_ui_guidance_get_pending_asks(ui), ==, 0);
	lf_ui_guidance_update(ui, LF_UI_GUIDANCE_PROMPT_DELAY * 2.0);
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_MESSAGE_BOX));

}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add("/ui-guidance/quest-log", Fx, NULL, fx_setup, test_quest_log, fx_teardown);
	g_test_add("/ui-guidance/quest-log-map", Fx, NULL, fx_setup, test_quest_log_map, fx_teardown);
	g_test_add("/ui-guidance/hud", Fx, NULL, fx_setup, test_hud, fx_teardown);
	g_test_add("/ui-guidance/prompt-again", Fx, NULL, fx_setup, test_prompt_again, fx_teardown);

	return g_test_run();
}
