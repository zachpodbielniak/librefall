/*
 * test-save-migration.c - save conversion: old saves load through every
 *                         step to the current layout (U8.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: the synthetic world of lf-test-session (Castle Test at map
 * pixel 101,200) and save directories inside the isolated
 * $XDG_DATA_HOME of each test.  The fixtures are text files of every
 * save layout librefall ever wrote (tests/fixtures/saves/v<N>/, read
 * from the source tree), written by hand with invented data.
 *
 * What is checked:
 *   - every fixture of every version loads through the real chain and
 *     the converted game holds the fixture's data, field by field;
 *   - a jump over several steps at once: the format 1 fixture with a mod
 *     section ("ledger") at its first layout loads into a game whose
 *     ledger is at version 5: the document step 1 -> 2 and the four
 *     ledger steps run in one load;
 *   - atomicity: a failing step or a gap fails the load with the step
 *     named, and neither the running game nor the file changes;
 *   - newer data (format, built-in section, mod section) is refused;
 *   - backups: the first overwrite of an older save keeps it as
 *     <slot>.v<N>.yaml, listings ignore it, later saves keep it;
 *   - sections of mods that are not installed survive a load and a save;
 *   - lf_save_upgrade_directory() (--upgrade-saves) and the CLI flag;
 *   - lf_save_describe_file() (lf-dump save);
 *   - lf.save.register_section / register_step from Lua;
 *   - every section a session registers is a built-in one with a
 *     declared version.
 */

#include <librefall.h>
#include <libregnum.h>

#include <string.h>

#include <glib/gstdio.h>

#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"

/* the fixture character */
#define WREN_SLOT "wren"

typedef struct {
	LfTsWorld   world;
	LfSession  *session;
	LfSaveGame *save;      /* borrowed from the session */
	gchar      *dir;       /* saves.dir */
} Fixture;

/* the player section's version since M11 (U11.1: item states at layout 2; U11.4: skills past 100) */
#define LF_SAVE_VERSION_PLAYER_M11 (4)

/* --- fixture --- */

static void
fixture_setup(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	f->dir = g_build_filename(g_get_user_data_dir(), "migration-saves", NULL);
	g_assert_cmpint(g_mkdir_with_parents(f->dir, 0700), ==, 0);
	lf_ts_world_setup(&f->world);
	lf_tm_add_m3_data(f->world.arena2);
	g_object_set(f->world.config, "debug-seed", 7, "debug-fixed-dt", 1.0 / 60.0,
	             "saves-dir", f->dir, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	f->save = lf_session_get_save_game(f->session);
}

static void
fixture_teardown(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
	g_free(f->dir);
}

/* --- helpers --- */

static void
start_game(Fixture *f)
{
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;

	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
}

/* tests/fixtures/saves/v<version>/<name>.yaml in the source tree */
static gchar *
fixture_path(
	guint        version,
	const gchar *name
){
	g_autofree gchar *dir = NULL;
	g_autofree gchar *file = NULL;

	dir = g_strdup_printf("v%u", version);
	file = g_strconcat(name, ".yaml", NULL);
	return g_build_filename(LF_DEV_PROJECT_DIR, "tests", "fixtures", "saves", dir, file, NULL);
}

static gchar *
slot_file(
	const gchar *dir,
	const gchar *slot
){
	g_autofree gchar *name = g_strconcat(slot, ".yaml", NULL);

	return g_build_filename(dir, name, NULL);
}

static gchar *
read_text(const gchar *path)
{
	g_autoptr(GError) error = NULL;
	gchar *text = NULL;

	g_assert_true(g_file_get_contents(path, &text, NULL, &error));
	g_assert_no_error(error);
	return text;
}

/* copies a fixture into @dir as <slot>.yaml; returns the copied text */
static gchar *
install_fixture(
	const gchar *dir,
	guint        version,
	const gchar *name,
	const gchar *slot
){
	g_autofree gchar *source = NULL;
	g_autofree gchar *target = NULL;
	gchar *text;

	source = fixture_path(version, name);
	target = slot_file(dir, slot);
	text = read_text(source);
	g_assert_true(g_file_set_contents(target, text, -1, NULL));
	return text;
}

/* the a{sv} of a built-in section of a save file */
static GVariant *
read_section(
	const gchar *path,
	const gchar *name
){
	g_autoptr(LrgSaveContext) context = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *type;
	const gchar *text;
	GVariant *state;

	context = lrg_save_context_new_from_file(path, &error);
	g_assert_no_error(error);
	g_assert_true(lrg_save_context_enter_section(context, name));
	type = lrg_save_context_read_string(context, "type", NULL);
	text = lrg_save_context_read_string(context, "state", NULL);
	g_assert_cmpstr(type, ==, "a{sv}");
	state = g_variant_parse(G_VARIANT_TYPE_VARDICT, text, NULL, NULL, &error);
	g_assert_no_error(error);
	lrg_save_context_leave_section(context);
	return state;
}

/* the version a save file's header gives @section (0 for none) */
static guint
file_section_version(
	const gchar *path,
	const gchar *section
){
	g_autoptr(GVariant) header = NULL;
	g_autoptr(GVariant) versions = NULL;
	guint32 version;

	header = read_section(path, "header");
	versions = g_variant_lookup_value(header, "section-versions", G_VARIANT_TYPE("a{su}"));
	if (versions == NULL || !g_variant_lookup(versions, section, "u", &version))
		return 0;
	return version;
}

static guint
file_format(const gchar *path)
{
	g_autoptr(GVariant) header = NULL;
	guint32 format;

	header = read_section(path, "header");
	g_assert_true(g_variant_lookup(header, "format-version", "u", &format));
	return format;
}

/*
 * rewrite_file:
 * @path written again with its sections as they are, except that
 * @replace (nullable) gets @with, and the LrgSaveContext version
 * @context_version.
 */
static void
rewrite_file(
	const gchar *path,
	guint        context_version,
	const gchar *replace,
	GVariant    *with
){
	static const gchar * const names[] = {
		"header", "session", "time", "world", "player", "entities", "loot", "actions",
		"hooks", "sections", NULL
	};
	g_autoptr(LrgSaveContext) out = NULL;
	g_autoptr(GError) error = NULL;
	guint i;

	out = lrg_save_context_new_for_save();
	lrg_save_context_set_version(out, context_version);
	for (i = 0; names[i] != NULL; i++) {
		g_autoptr(GVariant) state = NULL;
		g_autofree gchar *text = NULL;

		state = g_strcmp0(names[i], replace) == 0 ? g_variant_ref(with)
		                                           : read_section(path, names[i]);
		lrg_save_context_begin_section(out, names[i]);
		lrg_save_context_write_string(out, "type", g_variant_get_type_string(state));
		text = g_variant_print(state, TRUE);
		lrg_save_context_write_string(out, "state", text);
		lrg_save_context_end_section(out);
	}
	g_assert_true(lrg_save_context_to_file(out, path, &error));
	g_assert_no_error(error);
}

/* @dict with @key set to @value (floating values are sunk) */
static GVariant *
dict_with(
	GVariant    *dict,
	const gchar *key,
	GVariant    *value
){
	GVariantDict builder;

	g_variant_dict_init(&builder, dict);
	g_variant_dict_insert_value(&builder, key, value);
	return g_variant_ref_sink(g_variant_dict_end(&builder));
}

/* --- the "ledger" mod section, versions 1 to 5 ---
 *
 *   v1 {coins: i, entries: as}
 *   v2 {gold: x, entries: as}                coins became int64 gold
 *   v3 {gold: x, owner: s, entries: as}      the owner, "unknown" at first
 *   v4 {gold: x, owner: s, items: a(si)}     entries counted
 *   v5 {gold: x, owner: s, items: a(si), checked: b}
 */

typedef struct {
	GVariant *loaded;      /* the state the load function got */
	guint     loads;
	gboolean  fail_step3;  /* the 3 -> 4 step fails */
	GString  *steps;       /* "1,2,3,4" in the order the steps ran */
} Ledger;

static void
ledger_clear(Ledger *ledger)
{
	g_clear_pointer(&ledger->loaded, g_variant_unref);
	if (ledger->steps != NULL)
		g_string_free(ledger->steps, TRUE);
	memset(ledger, 0, sizeof(*ledger));
}

static void
ledger_ran(
	Ledger *ledger,
	guint   from
){
	if (ledger->steps == NULL)
		ledger->steps = g_string_new(NULL);
	g_string_append_printf(ledger->steps, "%s%u", ledger->steps->len > 0 ? "," : "", from);
}

static GVariant *
ledger_1_to_2(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	GVariantDict dict;
	gint32 coins;

	ledger_ran((Ledger *)user_data, 1);
	if (!g_variant_lookup(state, "coins", "i", &coins)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "a version 1 ledger has coins");
		return NULL;
	}
	g_variant_dict_init(&dict, state);
	g_variant_dict_remove(&dict, "coins");
	g_variant_dict_insert(&dict, "gold", "x", (gint64)coins);
	return g_variant_dict_end(&dict);
}

static GVariant *
ledger_2_to_3(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	GVariantDict dict;

	(void)error;
	ledger_ran((Ledger *)user_data, 2);
	g_variant_dict_init(&dict, state);
	g_variant_dict_insert(&dict, "owner", "s", "unknown");
	return g_variant_dict_end(&dict);
}

static GVariant *
ledger_3_to_4(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	Ledger *ledger;
	GVariantDict dict;
	GVariantBuilder items;
	g_autofree const gchar **entries = NULL;
	guint i;

	ledger = (Ledger *)user_data;
	ledger_ran(ledger, 3);
	if (ledger->fail_step3) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "the ledger is torn");
		return NULL;
	}
	if (!g_variant_lookup(state, "entries", "^a&s", &entries)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "a version 3 ledger has entries");
		return NULL;
	}
	g_variant_builder_init(&items, G_VARIANT_TYPE("a(si)"));
	for (i = 0; entries[i] != NULL; i++)
		g_variant_builder_add(&items, "(si)", entries[i], 1);
	g_variant_dict_init(&dict, state);
	g_variant_dict_remove(&dict, "entries");
	g_variant_dict_insert_value(&dict, "items", g_variant_builder_end(&items));
	return g_variant_dict_end(&dict);
}

static GVariant *
ledger_4_to_5(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	GVariantDict dict;

	(void)error;
	ledger_ran((Ledger *)user_data, 4);
	g_variant_dict_init(&dict, state);
	g_variant_dict_insert(&dict, "checked", "b", FALSE);
	return g_variant_dict_end(&dict);
}

/* the current layout */
static GVariant *
ledger_save(
	gpointer   user_data,
	GError   **error
){
	(void)user_data;
	(void)error;
	return g_variant_new_parsed("{'gold': <int64 99>, 'owner': <'Wren'>, "
	                            "'items': <[('map', 1)]>, 'checked': <true>}");
}

static gboolean
ledger_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	Ledger *ledger;

	ledger = (Ledger *)user_data;
	if (!g_variant_lookup(state, "checked", "b", NULL)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "the ledger is not at version 5");
		return FALSE;
	}
	g_clear_pointer(&ledger->loaded, g_variant_unref);
	ledger->loaded = g_variant_ref(state);
	ledger->loads++;
	return TRUE;
}

/* registers "ledger" at @version with the steps below it */
static void
register_ledger(
	Fixture *f,
	Ledger  *ledger,
	guint    version
){
	static const LfSaveSectionStep steps[] = {
		ledger_1_to_2, ledger_2_to_3, ledger_3_to_4, ledger_4_to_5
	};
	g_autoptr(GError) error = NULL;
	guint i;

	g_assert_true(lf_save_game_register_section(f->save, "ledger", version, ledger_save,
	                                            ledger_load, ledger, NULL));
	for (i = 0; i < G_N_ELEMENTS(steps) && i + 1 < version; i++) {
		g_assert_true(lf_save_game_register_step(f->save, "ledger", i + 1, "ledger step",
		                                         steps[i], ledger, NULL, &error));
		g_assert_no_error(error);
	}
}

/* the converted ledger state: gold, owner, items "a:1,b:1", checked */
static void
assert_ledger(
	Ledger      *ledger,
	gint64       gold,
	const gchar *owner,
	const gchar *items
){
	g_autoptr(GVariant) list = NULL;
	g_autoptr(GString) joined = NULL;
	GVariantIter iter;
	const gchar *name;
	const gchar *text;
	gint32 count;
	gint64 value;
	gboolean checked;

	g_assert_nonnull(ledger->loaded);
	g_assert_true(g_variant_lookup(ledger->loaded, "gold", "x", &value));
	g_assert_cmpint(value, ==, gold);
	g_assert_true(g_variant_lookup(ledger->loaded, "owner", "&s", &text));
	g_assert_cmpstr(text, ==, owner);
	g_assert_true(g_variant_lookup(ledger->loaded, "checked", "b", &checked));
	g_assert_false(checked);
	g_assert_false(g_variant_lookup(ledger->loaded, "coins", "i", NULL));
	g_assert_false(g_variant_lookup(ledger->loaded, "entries", "as", NULL));
	list = g_variant_lookup_value(ledger->loaded, "items", G_VARIANT_TYPE("a(si)"));
	g_assert_nonnull(list);
	joined = g_string_new(NULL);
	g_variant_iter_init(&iter, list);
	while (g_variant_iter_next(&iter, "(&si)", &name, &count))
		g_string_append_printf(joined, "%s%s:%d", joined->len > 0 ? "," : "", name, count);
	g_assert_cmpstr(joined->str, ==, items);
}

/* the fixture character's data after a load (both fixtures share it) */
static void
assert_wren(Fixture *f)
{
	LfEntity *player;
	LfWorld *world;
	LfPlayerHistory *history;
	gfloat feet[3];

	g_assert_cmpstr(lf_session_get_player_name(f->session), ==, "Wren");
	g_assert_cmpstr(lf_session_get_player_class(f->session), ==, "Spellsword");
	player = LF_ENTITY(lf_session_get_player(f->session));
	g_assert_nonnull(player);
	g_assert_cmpint(lf_entity_get_gold(player), ==, 275);
	g_assert_cmpint(lf_entity_get_health(player), ==, 31);
	g_assert_cmpint(lf_entity_get_magicka(player), ==, 120);
	g_assert_cmpint(lf_entity_get_fatigue(player), ==, 6000);
	g_assert_cmpint(lf_entity_get_level(player), ==, 1);

	world = lf_session_get_world(f->session);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_DUNGEON);
	g_assert_cmpstr(lf_location_get_name(lf_world_get_location(world)), ==, LF_TS_DUNGEON_NAME);
	g_assert_cmpuint(lf_world_time_to_seconds(lf_session_get_world_time(f->session)), ==,
	                 G_GUINT64_CONSTANT(12597431400));
	lf_session_get_player_position(f->session, feet);
	g_assert_cmpfloat_with_epsilon(feet[0], 6.4, 0.01);
	g_assert_cmpfloat_with_epsilon(feet[2], -12.8, 0.01);
	/* movement 1 -> 2 (M10): the motor came through, holding nothing */
	g_assert_cmpint(lf_player_motor_get_parkour_state(lf_session_get_player_motor(f->session)), ==,
	                LF_PARKOUR_STATE_NONE);
	g_assert_cmpint(lf_player_motor_get_mode(lf_session_get_player_motor(f->session)), ==, LF_MOTOR_MODE_GROUND);

	/* registered built-in sections came through the conversion too */
	g_assert_cmpuint(lf_travel_get_discovered_count(lf_session_get_travel(f->session)), ==, 1);
	history = lf_player_history_get_for_session(f->session);
	g_assert_nonnull(history);
	g_assert_cmpuint(lf_player_history_get_line_count(history), ==, 1);
	g_assert_cmpstr(lf_player_history_get_lines(history)[0], ==,
	                "Wren left the ship at the docks.");
}

/* --- every fixture of every version --- */

/*
 * test_every_fixture:
 * Every tests/fixtures/saves/v<N>/<slot>.yaml loads in a game with the
 * "ledger" mod at version 5 and gives the fixture character back.
 */
static void
test_every_fixture(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *root = NULL;
	g_autoptr(GDir) versions = NULL;
	const gchar *version_name;
	Ledger ledger;
	guint loaded;

	(void)data;
	memset(&ledger, 0, sizeof(ledger));
	register_ledger(f, &ledger, 5);
	start_game(f);

	root = g_build_filename(LF_DEV_PROJECT_DIR, "tests", "fixtures", "saves", NULL);
	versions = g_dir_open(root, 0, NULL);
	g_assert_nonnull(versions);
	loaded = 0;
	while ((version_name = g_dir_read_name(versions)) != NULL) {
		g_autofree gchar *dir = NULL;
		g_autoptr(GDir) files = NULL;
		const gchar *file;
		guint version;

		g_assert_true(version_name[0] == 'v');
		version = (guint)g_ascii_strtoull(version_name + 1, NULL, 10);
		g_assert_cmpuint(version, >=, 1);
		g_assert_cmpuint(version, <=, LF_SAVE_FORMAT_VERSION);
		dir = g_build_filename(root, version_name, NULL);
		files = g_dir_open(dir, 0, NULL);
		g_assert_nonnull(files);
		while ((file = g_dir_read_name(files)) != NULL) {
			g_autofree gchar *stem = NULL;
			g_autofree gchar *slot = NULL;
			g_autofree gchar *copy = NULL;
			g_autoptr(GError) error = NULL;

			if (!g_str_has_suffix(file, ".yaml"))
				continue;
			stem = g_strndup(file, strlen(file) - strlen(".yaml"));
			slot = g_strdup_printf("%s-v%u", stem, version);
			copy = install_fixture(f->dir, version, stem, slot);
			g_test_message("loading fixture %s/%s", version_name, file);
			/* M21 (U21.6): none of the old layouts has a "spirit" section, so a ghost
			 * in the game before the load is no ghost after it */
			{
				g_autoptr(GVariant) ghost = NULL;
				g_autoptr(GError) ghost_error = NULL;

				/* g_variant_parse() is (transfer full, not floating): no sink */
				ghost = g_variant_parse(NULL,
					"{'state': <'ghost'>, "
					"'corpse': <('dungeon:1,1', 5, 5, 0, 0, 0, 1.0, 2.0, 3.0, 0.0)>, "
					"'home': <('dungeon:1,1', 5, 5, 0, 0, 0, 1.0, 2.0, 3.0, 0.0)>}",
					NULL, NULL, &ghost_error);
				g_assert_no_error(ghost_error);
				g_assert_true(lf_spirit_restore_state(lf_spirit_get_for_session(f->session), ghost,
				                                      &ghost_error));
				g_assert_cmpint(lf_spirit_get_state(lf_spirit_get_for_session(f->session)), ==,
				                LF_SPIRIT_STATE_GHOST);
			}
			if (!lf_save_game_load(f->save, slot, &error))
				g_error("fixture %s/%s does not load: %s", version_name, file, error->message);
			assert_wren(f);
			g_assert_cmpint(lf_spirit_get_state(lf_spirit_get_for_session(f->session)), ==,
			                LF_SPIRIT_STATE_ALIVE);
			g_assert_null(lf_spirit_get_corpse(lf_spirit_get_for_session(f->session)));
			g_assert_false(lf_spirit_entity_is_ghost(LF_ENTITY(lf_session_get_player(f->session))));
			g_assert_nonnull(ledger.loaded);
			loaded++;
		}
	}
	g_assert_cmpuint(loaded, >=, LF_SAVE_FORMAT_VERSION);
	ledger_clear(&ledger);
}

/* --- the format 1 save, field by field, with a five-step jump --- */

static void
test_v1_jump(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) slots = NULL;
	g_autoptr(GVariant) sections = NULL;
	g_autoptr(GVariant) notes = NULL;
	g_autofree gchar *original = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *backup = NULL;
	g_autofree gchar *kept = NULL;
	g_autofree gchar *kept_again = NULL;
	Ledger ledger;

	(void)data;
	memset(&ledger, 0, sizeof(ledger));
	register_ledger(f, &ledger, 5);
	g_assert_cmpuint(lf_save_game_get_section_version(f->save, "ledger"), ==, 5);
	start_game(f);
	original = install_fixture(f->dir, 1, "wren", WREN_SLOT);
	path = slot_file(f->dir, WREN_SLOT);
	backup = g_build_filename(f->dir, WREN_SLOT ".v1.yaml", NULL);

	/* --- one load: format 1 -> 2, then ledger 1 -> 2 -> 3 -> 4 -> 5 --- */
	g_assert_true(lf_save_game_load(f->save, WREN_SLOT, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(ledger.steps->str, ==, "1,2,3,4");
	g_assert_cmpuint(ledger.loads, ==, 1);
	assert_wren(f);
	assert_ledger(&ledger, 12, "unknown", "bread:1,rope:1");

	/* loading converts in memory only */
	g_assert_false(g_file_test(backup, G_FILE_TEST_EXISTS));
	kept = read_text(path);
	g_assert_cmpstr(kept, ==, original);
	g_clear_pointer(&kept, g_free);

	/* --- the first save over it keeps the original once --- */
	g_assert_true(lf_save_game_save(f->save, WREN_SLOT, LF_SAVE_KIND_MANUAL, "Converted", &error));
	g_assert_no_error(error);
	g_assert_true(g_file_test(backup, G_FILE_TEST_IS_REGULAR));
	kept = read_text(backup);
	g_assert_cmpstr(kept, ==, original);
	g_assert_cmpuint(file_format(path), ==, LF_SAVE_FORMAT_VERSION);
	g_assert_cmpuint(file_section_version(path, "header"), ==, 1);
	g_assert_cmpuint(file_section_version(path, "player"), ==, LF_SAVE_VERSION_PLAYER_M11);
	g_assert_cmpuint(file_section_version(path, "travel"), ==, 1);
	g_assert_cmpuint(file_section_version(path, "ledger"), ==, 5);

	/* the mod section nobody registered is still there, at its version */
	g_assert_cmpuint(file_section_version(path, "wren-notes"), ==, 1);
	sections = read_section(path, "sections");
	notes = g_variant_lookup_value(sections, "wren-notes", G_VARIANT_TYPE_STRING);
	g_assert_nonnull(notes);
	g_assert_cmpstr(g_variant_get_string(notes, NULL), ==, "meet Brisienna in Daggerfall");

	/* the movement section was converted 1 -> 2 (M10) and written at 2 */
	g_assert_cmpuint(file_section_version(path, "movement"), ==, 2);
	{
		g_autoptr(GVariant) movement = NULL;
		g_autoptr(GVariant) motor = NULL;
		g_autoptr(GVariant) parkour = NULL;
		const gchar *state;
		gint32 version;
		gint32 breath;

		movement = g_variant_lookup_value(sections, "movement", G_VARIANT_TYPE_VARDICT);
		g_assert_nonnull(movement);
		g_assert_true(g_variant_lookup(movement, "version", "i", &version));
		g_assert_cmpint(version, ==, 2);
		g_assert_true(g_variant_lookup(movement, "breath", "i", &breath));
		motor = g_variant_lookup_value(movement, "motor", G_VARIANT_TYPE_VARDICT);
		g_assert_nonnull(motor);
		g_assert_true(g_variant_lookup(motor, "version", "i", &version));
		g_assert_cmpint(version, ==, 2);
		parkour = g_variant_lookup_value(motor, "parkour", G_VARIANT_TYPE_VARDICT);
		g_assert_nonnull(parkour);
		g_assert_true(g_variant_lookup(parkour, "state", "&s", &state));
		g_assert_cmpstr(state, ==, "none");
	}

	/* listings show the slot, not the backup */
	slots = lf_save_game_list_slots(f->save, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(slots->len, ==, 1);
	g_assert_cmpstr(((LfSaveSlotInfo *)g_ptr_array_index(slots, 0))->slot, ==, WREN_SLOT);
	g_assert_cmpuint(((LfSaveSlotInfo *)g_ptr_array_index(slots, 0))->format_version, ==,
	                 LF_SAVE_FORMAT_VERSION);

	/* --- the converted save loads without steps; later saves keep the backup --- */
	g_string_truncate(ledger.steps, 0);
	g_assert_true(lf_save_game_load(f->save, WREN_SLOT, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(ledger.steps->str, ==, "");
	g_assert_cmpuint(ledger.loads, ==, 2);
	g_assert_true(lf_save_game_save(f->save, WREN_SLOT, LF_SAVE_KIND_MANUAL, "Again", &error));
	kept_again = read_text(backup);
	g_assert_cmpstr(kept_again, ==, original);
	ledger_clear(&ledger);
}

/* a format 2 save converts its mod section from version 3 */
static void
test_v2_partial(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *original = NULL;
	g_autofree gchar *backup = NULL;
	g_autofree gchar *path = NULL;
	Ledger ledger;

	(void)data;
	memset(&ledger, 0, sizeof(ledger));
	register_ledger(f, &ledger, 5);
	start_game(f);
	original = install_fixture(f->dir, 2, "wren", WREN_SLOT);
	g_assert_true(lf_save_game_load(f->save, WREN_SLOT, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(ledger.steps->str, ==, "3,4");
	assert_wren(f);
	assert_ledger(&ledger, 40, "Wren", "lantern:1");

	/* same format, older section: the backup is named after the format */
	path = slot_file(f->dir, WREN_SLOT);
	backup = g_build_filename(f->dir, WREN_SLOT ".v2.yaml", NULL);
	g_assert_true(lf_save_game_save(f->save, WREN_SLOT, LF_SAVE_KIND_MANUAL, NULL, &error));
	g_assert_true(g_file_test(backup, G_FILE_TEST_IS_REGULAR));
	g_assert_cmpuint(file_section_version(path, "ledger"), ==, 5);
	ledger_clear(&ledger);
}

/* --- unregistered sections are not lost --- */

static void
test_carried_sections(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) sections = NULL;
	g_autoptr(GVariant) ledger_state = NULL;
	g_autofree gchar *original = NULL;
	g_autofree gchar *path = NULL;
	gint32 coins;
	Ledger ledger;

	(void)data;
	memset(&ledger, 0, sizeof(ledger));
	start_game(f);
	original = install_fixture(f->dir, 1, "wren", WREN_SLOT);
	path = slot_file(f->dir, WREN_SLOT);

	/* without the ledger mod: the save loads and keeps its ledger as it was */
	g_assert_true(lf_save_game_load(f->save, WREN_SLOT, &error));
	g_assert_no_error(error);
	assert_wren(f);
	g_assert_true(lf_save_game_save(f->save, WREN_SLOT, LF_SAVE_KIND_MANUAL, NULL, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(file_section_version(path, "ledger"), ==, 1);
	sections = read_section(path, "sections");
	ledger_state = g_variant_lookup_value(sections, "ledger", G_VARIANT_TYPE_VARDICT);
	g_assert_nonnull(ledger_state);
	g_assert_true(g_variant_lookup(ledger_state, "coins", "i", &coins));
	g_assert_cmpint(coins, ==, 12);

	/* with the mod installed again, its steps run from the kept version */
	register_ledger(f, &ledger, 5);
	g_assert_true(lf_save_game_load(f->save, WREN_SLOT, &error));
	g_assert_no_error(error);
	g_assert_cmpstr(ledger.steps->str, ==, "1,2,3,4");
	assert_ledger(&ledger, 12, "unknown", "bread:1,rope:1");

	/* a new game forgets the carried sections */
	g_assert_true(lf_save_game_unregister_section(f->save, "ledger"));
	g_assert_true(lf_save_game_load(f->save, WREN_SLOT, &error));
	start_game(f);
	g_assert_true(lf_save_game_save(f->save, "fresh", LF_SAVE_KIND_MANUAL, NULL, &error));
	g_clear_pointer(&sections, g_variant_unref);
	g_clear_pointer(&path, g_free);
	path = slot_file(f->dir, "fresh");
	sections = read_section(path, "sections");
	g_assert_false(g_variant_lookup(sections, "ledger", "*", NULL));
	g_assert_false(g_variant_lookup(sections, "wren-notes", "*", NULL));
	ledger_clear(&ledger);
}

/* --- failures change nothing --- */

static void
assert_untouched(
	Fixture     *f,
	const gfloat before[3],
	const gchar *key_before
){
	g_autofree gchar *key = NULL;
	gfloat after[3];

	lf_session_get_player_position(f->session, after);
	g_assert_cmpmem(after, sizeof(after), before, 3 * sizeof(gfloat));
	key = lf_world_get_space_key(lf_session_get_world(f->session));
	g_assert_cmpstr(key, ==, key_before);
	g_assert_false(lf_save_game_is_loading(f->save));
}

static void
test_atomic(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *original = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *after = NULL;
	g_autofree gchar *key = NULL;
	g_autofree gchar *backup = NULL;
	gfloat before[3];
	Ledger ledger;

	(void)data;
	memset(&ledger, 0, sizeof(ledger));
	register_ledger(f, &ledger, 5);
	start_game(f);
	lf_session_get_player_position(f->session, before);
	before[0] += 1.5f;
	lf_session_teleport_player(f->session, before);
	lf_session_get_player_position(f->session, before);
	key = lf_world_get_space_key(lf_session_get_world(f->session));
	original = install_fixture(f->dir, 1, "wren", WREN_SLOT);
	path = slot_file(f->dir, WREN_SLOT);
	backup = g_build_filename(f->dir, WREN_SLOT ".v1.yaml", NULL);

	/* --- a step fails in the middle of the chain --- */
	ledger.fail_step3 = TRUE;
	g_assert_false(lf_save_game_load(f->save, WREN_SLOT, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_nonnull(strstr(error->message, "\"ledger\" 3 -> 4"));
	g_assert_nonnull(strstr(error->message, "the ledger is torn"));
	g_clear_error(&error);
	g_assert_cmpstr(ledger.steps->str, ==, "1,2,3");
	g_assert_cmpuint(ledger.loads, ==, 0);
	assert_untouched(f, before, key);
	after = read_text(path);
	g_assert_cmpstr(after, ==, original);
	g_assert_false(g_file_test(backup, G_FILE_TEST_EXISTS));
	ledger.fail_step3 = FALSE;

	/* --- a gap: the ledger is at version 6 now but nobody wrote 5 -> 6 --- */
	g_assert_true(lf_save_game_unregister_section(f->save, "ledger"));
	g_assert_cmpuint(lf_save_game_get_section_version(f->save, "ledger"), ==, 0);
	register_ledger(f, &ledger, 6);
	g_assert_false(lf_save_game_load(f->save, WREN_SLOT, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INCOMPATIBLE);
	g_assert_nonnull(strstr(error->message, "\"ledger\" from version 5 to 6"));
	g_clear_error(&error);
	g_assert_cmpuint(ledger.loads, ==, 0);
	assert_untouched(f, before, key);
	g_clear_pointer(&after, g_free);
	after = read_text(path);
	g_assert_cmpstr(after, ==, original);
	ledger_clear(&ledger);
}

/* --- newer data is refused --- */

static void
test_newer_refused(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) header = NULL;
	g_autoptr(GVariant) versions = NULL;
	g_autoptr(GVariant) changed = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *key = NULL;
	gfloat before[3];
	Ledger ledger;
	static const struct {
		const gchar *section;     /* NULL: the format */
		guint        version;
	} newer[] = {
		{ NULL, LF_SAVE_FORMAT_VERSION + 1 },
		{ "player", 99 },   /* M11 raised player to 2: far ahead of any release */
		{ "ledger", 6 },
	};
	guint i;

	(void)data;
	memset(&ledger, 0, sizeof(ledger));
	register_ledger(f, &ledger, 5);
	start_game(f);
	lf_session_get_player_position(f->session, before);
	key = lf_world_get_space_key(lf_session_get_world(f->session));
	path = slot_file(f->dir, "future");

	for (i = 0; i < G_N_ELEMENTS(newer); i++) {
		g_autofree gchar *copy = NULL;
		g_autofree gchar *written = NULL;
		g_autofree gchar *after = NULL;

		copy = install_fixture(f->dir, 2, "wren", "future");
		g_clear_pointer(&header, g_variant_unref);
		g_clear_pointer(&changed, g_variant_unref);
		header = read_section(path, "header");
		if (newer[i].section == NULL) {
			changed = dict_with(header, "format-version", g_variant_new_uint32(newer[i].version));
		} else {
			GVariantBuilder builder;
			GVariantIter iter;
			const gchar *name;
			guint32 version;

			/* the same a{su} with one section newer */
			g_clear_pointer(&versions, g_variant_unref);
			versions = g_variant_lookup_value(header, "section-versions", G_VARIANT_TYPE("a{su}"));
			g_assert_nonnull(versions);
			g_variant_builder_init(&builder, G_VARIANT_TYPE("a{su}"));
			g_variant_iter_init(&iter, versions);
			while (g_variant_iter_next(&iter, "{&su}", &name, &version))
				g_variant_builder_add(&builder, "{su}", name,
				                      g_strcmp0(name, newer[i].section) == 0 ?
				                      (guint32)newer[i].version : version);
			changed = dict_with(header, "section-versions", g_variant_builder_end(&builder));
		}
		rewrite_file(path, LF_SAVE_FORMAT_VERSION, "header", changed);
		written = read_text(path);

		g_assert_false(lf_save_game_load(f->save, "future", &error));
		if (error == NULL || !g_error_matches(error, LF_ERROR, LF_ERROR_INCOMPATIBLE))
			g_error("newer %s: expected incompatible, got %s",
			        newer[i].section != NULL ? newer[i].section : "format",
			        error != NULL ? error->message : "success");
		g_assert_nonnull(strstr(error->message, "never converted back"));
		g_clear_error(&error);
		assert_untouched(f, before, key);
		after = read_text(path);
		g_assert_cmpstr(after, ==, written);
	}

	/* a file whose LrgSaveContext version is newer */
	g_free(install_fixture(f->dir, 2, "wren", "future"));
	g_clear_pointer(&header, g_variant_unref);
	header = read_section(path, "header");
	rewrite_file(path, LF_SAVE_FORMAT_VERSION + 1, "header", header);
	g_assert_false(lf_save_game_load(f->save, "future", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INCOMPATIBLE);
	g_clear_error(&error);

	/* a format 2 save without section versions is broken */
	g_free(install_fixture(f->dir, 2, "wren", "future"));
	g_clear_pointer(&header, g_variant_unref);
	header = read_section(path, "header");
	{
		GVariantDict dict;
		g_autoptr(GVariant) stripped = NULL;

		g_variant_dict_init(&dict, header);
		g_variant_dict_remove(&dict, "section-versions");
		stripped = g_variant_ref_sink(g_variant_dict_end(&dict));
		rewrite_file(path, LF_SAVE_FORMAT_VERSION, "header", stripped);
	}
	g_assert_false(lf_save_game_load(f->save, "future", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_nonnull(strstr(error->message, "has no version"));
	g_clear_error(&error);

	/* section versions of the wrong type */
	g_clear_pointer(&changed, g_variant_unref);
	changed = dict_with(header, "section-versions", g_variant_new_string("all of them"));
	rewrite_file(path, LF_SAVE_FORMAT_VERSION, "header", changed);
	g_assert_false(lf_save_game_load(f->save, "future", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	assert_untouched(f, before, key);
	ledger_clear(&ledger);
}

/* --- C API refusals --- */

static guint destroyed;

static void
count_destroy(gpointer data)
{
	(void)data;
	destroyed++;
}

static GVariant *
noop_step(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	(void)user_data;
	(void)error;
	return g_variant_ref(state);
}

static void
test_register_refusals(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	Ledger ledger;

	(void)data;
	memset(&ledger, 0, sizeof(ledger));
	destroyed = 0;

	/* built-in sections convert with librefall's own steps */
	g_assert_false(lf_save_game_register_step(f->save, "player", 1, NULL, noop_step, NULL,
	                                          count_destroy, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);
	g_clear_error(&error);
	g_assert_false(lf_save_game_register_step(f->save, "travel", 1, NULL, noop_step, NULL,
	                                          count_destroy, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);
	g_clear_error(&error);
	g_assert_false(lf_save_game_register_step(f->save, "bad name", 1, NULL, noop_step, NULL,
	                                          count_destroy, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);
	g_clear_error(&error);
	g_assert_false(lf_save_game_register_step(f->save, "ledger", 0, NULL, noop_step, NULL,
	                                          count_destroy, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);
	g_clear_error(&error);
	g_assert_cmpuint(destroyed, ==, 4);

	/* a second step from the same version */
	g_assert_true(lf_save_game_register_step(f->save, "ledger", 1, NULL, noop_step, NULL,
	                                         count_destroy, &error));
	g_assert_false(lf_save_game_register_step(f->save, "ledger", 1, NULL, noop_step, NULL,
	                                          count_destroy, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);
	g_clear_error(&error);
	g_assert_cmpuint(destroyed, ==, 5);

	/* sections: version 0, or a built-in subsystem's name at another version */
	g_assert_false(lf_save_game_register_section(f->save, "ledger", 0, ledger_save, ledger_load,
	                                             &ledger, NULL));
	g_test_expect_message("Librefall", G_LOG_LEVEL_WARNING, "*built-in version is 1*");
	g_assert_false(lf_save_game_register_section(f->save, "classic-import", 2, ledger_save,
	                                             ledger_load, &ledger, NULL));
	g_test_assert_expected_messages();

	/* unregistering a mod section removes its steps: the slot is free again */
	g_assert_true(lf_save_game_register_section(f->save, "ledger", 2, ledger_save, ledger_load,
	                                            &ledger, NULL));
	g_assert_true(lf_save_game_unregister_section(f->save, "ledger"));
	g_assert_cmpuint(destroyed, ==, 6);
	g_assert_true(lf_save_game_register_step(f->save, "ledger", 1, NULL, noop_step, NULL, NULL,
	                                         &error));
	g_assert_no_error(error);
}

/* every section a session registers is built in, at its declared version */
static void
test_builtin_table(
	Fixture       *f,
	gconstpointer  data
){
	g_auto(GStrv) names = NULL;
	guint i;

	(void)data;
	start_game(f);
	names = lf_save_game_get_section_names(f->save);
	g_assert_cmpuint(g_strv_length(names), >=, 15);
	for (i = 0; names[i] != NULL; i++) {
		if (lf_save_game_get_builtin_version(names[i]) == 0)
			g_error("section \"%s\" is registered by the session but has no built-in version "
			        "(src/save/lf-save-migrations.c)", names[i]);
		g_assert_cmpuint(lf_save_game_get_section_version(f->save, names[i]), ==,
		                 lf_save_game_get_builtin_version(names[i]));
	}
	g_assert_cmpuint(lf_save_game_get_builtin_version("header"), ==, 1);
	/* M10 (U10.4): the motor's parkour state */
	g_assert_cmpuint(lf_save_game_get_builtin_version(LF_MOVEMENT_SAVE_SECTION), ==, 2);
	g_assert_cmpuint(lf_save_game_get_builtin_version("ledger"), ==, 0);
	/* M21 (U21.6): the spirit's section starts at 1 */
	g_assert_cmpuint(lf_save_game_get_builtin_version(LF_SPIRIT_SAVE_SECTION), ==, 1);
}

/* --- --upgrade-saves --- */

static LfSaveUpgradeResult *
find_result(
	GPtrArray   *results,
	const gchar *slot
){
	guint i;

	for (i = 0; i < results->len; i++) {
		LfSaveUpgradeResult *result = (LfSaveUpgradeResult *)g_ptr_array_index(results, i);

		if (g_strcmp0(result->slot, slot) == 0)
			return result;
	}
	g_error("no result for slot %s", slot);
	return NULL;
}

static void
test_upgrade_directory(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) results = NULL;
	g_autoptr(GPtrArray) again = NULL;
	g_autoptr(GVariant) header = NULL;
	g_autoptr(GVariant) changed = NULL;
	g_autofree gchar *original = NULL;
	g_autofree gchar *future = NULL;
	g_autofree gchar *future_path = NULL;
	g_autofree gchar *broken_path = NULL;
	g_autofree gchar *wren_path = NULL;
	g_autofree gchar *backup_path = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *current_before = NULL;
	g_autofree gchar *current_after = NULL;
	g_autofree gchar *current_path = NULL;
	g_autofree gchar *stray = NULL;
	LfSaveUpgradeResult *result;
	Ledger ledger;

	(void)data;
	memset(&ledger, 0, sizeof(ledger));

	/* --- a directory of every kind of slot --- */
	start_game(f);
	g_assert_true(lf_save_game_save(f->save, "current", LF_SAVE_KIND_MANUAL, NULL, &error));
	current_path = slot_file(f->dir, "current");
	current_before = read_text(current_path);
	original = install_fixture(f->dir, 1, "wren", WREN_SLOT);
	wren_path = slot_file(f->dir, WREN_SLOT);
	backup_path = g_build_filename(f->dir, WREN_SLOT ".v1.yaml", NULL);
	g_free(install_fixture(f->dir, 2, "wren", "future"));
	future_path = slot_file(f->dir, "future");
	header = read_section(future_path, "header");
	changed = dict_with(header, "format-version", g_variant_new_uint32(LF_SAVE_FORMAT_VERSION + 1));
	rewrite_file(future_path, LF_SAVE_FORMAT_VERSION, "header", changed);
	future = read_text(future_path);
	broken_path = slot_file(f->dir, "broken");
	g_assert_true(g_file_set_contents(broken_path, "header: [not: a save", -1, NULL));
	/* a kept backup is no slot */
	stray = g_build_filename(f->dir, "old.v1.yaml", NULL);
	g_assert_true(g_file_set_contents(stray, original, -1, NULL));

	/* --- one run: converted, current, two failures --- */
	g_assert_false(lf_save_upgrade_directory(f->dir, &results, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_assert_nonnull(strstr(error->message, "broken"));
	g_assert_nonnull(strstr(error->message, "future"));
	g_clear_error(&error);
	g_assert_nonnull(results);
	g_assert_cmpuint(results->len, ==, 4);
	g_assert_cmpstr(((LfSaveUpgradeResult *)g_ptr_array_index(results, 0))->slot, ==, "broken");

	result = find_result(results, WREN_SLOT);
	g_assert_cmpint(result->status, ==, LF_SAVE_UPGRADE_CONVERTED);
	g_assert_cmpuint(result->from_format, ==, 1);
	g_assert_cmpuint(result->to_format, ==, LF_SAVE_FORMAT_VERSION);
	/* the format step, movement 1 -> 2 (M10), M11's five item steps,
	 * the foe step (U11.2), the player's skills step (U11.4), the world
	 * step (U13.4), M21's five item steps (layout 3), the streamed
	 * enemies and piles (pack gaps: entities 5 -> 6, loot 3 -> 4) */
	g_assert_cmpuint(result->steps, ==, 18);
	g_assert_cmpstr(result->backup, ==, backup_path);
	result = find_result(results, "current");
	g_assert_cmpint(result->status, ==, LF_SAVE_UPGRADE_CURRENT);
	g_assert_null(result->backup);
	result = find_result(results, "future");
	g_assert_cmpint(result->status, ==, LF_SAVE_UPGRADE_FAILED);
	g_assert_nonnull(strstr(result->message, "never converted back"));
	result = find_result(results, "broken");
	g_assert_cmpint(result->status, ==, LF_SAVE_UPGRADE_FAILED);
	g_assert_nonnull(result->message);

	/* the files: converted with a backup, the others untouched */
	g_assert_cmpuint(file_format(wren_path), ==, LF_SAVE_FORMAT_VERSION);
	g_assert_cmpuint(file_section_version(wren_path, "player"), ==, LF_SAVE_VERSION_PLAYER_M11);
	/* the mod section keeps its stored version: its steps run in the game */
	g_assert_cmpuint(file_section_version(wren_path, "ledger"), ==, 1);
	text = read_text(backup_path);
	g_assert_cmpstr(text, ==, original);
	g_clear_pointer(&text, g_free);
	text = read_text(future_path);
	g_assert_cmpstr(text, ==, future);
	g_clear_pointer(&text, g_free);
	text = read_text(broken_path);
	g_assert_cmpstr(text, ==, "header: [not: a save");
	g_clear_pointer(&text, g_free);
	current_after = read_text(current_path);
	g_assert_cmpstr(current_after, ==, current_before);
	{
		g_autofree gchar *none = g_build_filename(f->dir, "current.v2.yaml", NULL);

		g_assert_false(g_file_test(none, G_FILE_TEST_EXISTS));
	}

	/* --- a second run converts nothing and keeps the backup --- */
	g_assert_true(g_remove(broken_path) == 0);
	g_assert_true(g_remove(future_path) == 0);
	g_assert_true(lf_save_upgrade_directory(f->dir, &again, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(again->len, ==, 2);
	g_assert_cmpint(find_result(again, WREN_SLOT)->status, ==, LF_SAVE_UPGRADE_CURRENT);
	text = read_text(backup_path);
	g_assert_cmpstr(text, ==, original);

	/* --- the upgraded slot plays, the mod's steps run at the load --- */
	register_ledger(f, &ledger, 5);
	g_assert_true(lf_save_game_load(f->save, WREN_SLOT, &error));
	g_assert_no_error(error);
	assert_wren(f);
	g_assert_cmpstr(ledger.steps->str, ==, "1,2,3,4");
	assert_ledger(&ledger, 12, "unknown", "bread:1,rope:1");

	/* a missing directory has no slots */
	g_clear_pointer(&again, g_ptr_array_unref);
	g_assert_true(lf_save_upgrade_directory("/nonexistent/librefall-saves", &again, &error));
	g_assert_cmpuint(again->len, ==, 0);
	ledger_clear(&ledger);
}

/* G7: the callback of lf_save_upgrade_directory_with() hands out the fixture game's migrator */
typedef struct {
	Fixture *fixture;
	guint    asked;
	gchar   *slot;
	gchar   *sections;
	gboolean refuse;
	guint    released;
} ModsAsk;

static void
mods_release(gpointer data)
{
	((ModsAsk *)data)->released++;
}

static LrgSaveMigrator *
mods_migrator(
	const gchar         *slot,
	const gchar * const *mod_sections,
	gpointer             user_data,
	gpointer            *out_holder,
	GDestroyNotify      *out_release,
	GError             **error
){
	ModsAsk *ask;

	ask = (ModsAsk *)user_data;
	ask->asked++;
	g_free(ask->slot);
	g_free(ask->sections);
	ask->slot = g_strdup(slot);
	ask->sections = g_strjoinv(",", (gchar **)mod_sections);
	if (ask->refuse) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no mods here");
		return NULL;
	}
	*out_holder = ask;
	*out_release = mods_release;
	return (LrgSaveMigrator *)g_object_ref(lf_save_game_get_migrator(ask->fixture->save));
}

static void
test_upgrade_with_mods(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) results = NULL;
	g_autofree gchar *wren_path = NULL;
	g_autofree gchar *wren2_path = NULL;
	LfSaveUpgradeResult *result;
	ModsAsk ask;
	Ledger ledger;

	(void)data;
	memset(&ask, 0, sizeof(ask));
	memset(&ledger, 0, sizeof(ledger));
	ask.fixture = f;
	start_game(f);
	g_free(install_fixture(f->dir, 1, "wren", WREN_SLOT));
	wren_path = slot_file(f->dir, WREN_SLOT);

	/* the mods could not be loaded: the slot still converts, its ledger stays at 1 */
	ask.refuse = TRUE;
	g_assert_true(lf_save_upgrade_directory_with(f->dir, mods_migrator, &ask, &results, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(ask.asked, ==, 1);
	g_assert_cmpstr(ask.slot, ==, WREN_SLOT);
	g_assert_nonnull(strstr(ask.sections, "ledger"));
	g_assert_nonnull(strstr(ask.sections, "wren-notes"));
	g_assert_null(strstr(ask.sections, "player"));
	g_assert_cmpint(find_result(results, WREN_SLOT)->status, ==, LF_SAVE_UPGRADE_CONVERTED);
	g_assert_cmpuint(file_section_version(wren_path, "ledger"), ==, 1);
	g_clear_pointer(&results, g_ptr_array_unref);

	/* the same save again, from the fixture, with the mod's steps: its ledger converts to 5 */
	g_free(install_fixture(f->dir, 1, "wren", "wren2"));
	register_ledger(f, &ledger, 5);
	ask.refuse = FALSE;
	ask.asked = 0;
	g_assert_true(lf_save_upgrade_directory_with(f->dir, mods_migrator, &ask, &results, &error));
	g_assert_no_error(error);
	/* wren was converted by the first run (its ledger carried at 1, the mod steps now apply to
	 * it and to the new slot) */
	result = find_result(results, "wren2");
	g_assert_cmpint(result->status, ==, LF_SAVE_UPGRADE_CONVERTED);
	wren2_path = slot_file(f->dir, "wren2");
	g_assert_cmpuint(file_section_version(wren2_path, "ledger"), ==, 5);
	/* both slots' ledgers (the first run left wren at 1) went through the four steps */
	g_assert_cmpstr(ledger.steps->str, ==, "1,2,3,4,1,2,3,4");
	g_assert_cmpuint(ask.released, >=, 1);
	/* the first slot is current as to the built-in sections, but its ledger is behind: converted now */
	g_assert_cmpuint(file_section_version(wren_path, "ledger"), ==, 5);
	ledger_clear(&ledger);
	g_free(ask.slot);
	g_free(ask.sections);
}

static void
test_upgrade_cli(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *out = NULL;
	g_autofree gchar *err = NULL;
	g_autofree gchar *broken = NULL;
	gint status;
	const gchar *args[] = { "--saves-dir", NULL, "--upgrade-saves", NULL };

	(void)data;
	args[1] = f->dir;
	g_free(install_fixture(f->dir, 1, "wren", WREN_SLOT));

	status = lf_ts_run_librefall(f->world.arena2, args, &out, &err);
	if (status != 0)
		g_error("--upgrade-saves failed (%d):\n%s%s", status, out, err);
	g_assert_nonnull(strstr(out, "wren"));
	g_assert_nonnull(strstr(out, "converted format 1 -> 2"));
	g_assert_nonnull(strstr(out, "wren.v1.yaml"));
	g_clear_pointer(&out, g_free);
	g_clear_pointer(&err, g_free);

	/* any failing slot: exit 8, the others still converted or current */
	broken = slot_file(f->dir, "broken");
	g_assert_true(g_file_set_contents(broken, "nonsense: [", -1, NULL));
	status = lf_ts_run_librefall(f->world.arena2, args, &out, &err);
	g_assert_cmpint(status, ==, 8);
	g_assert_nonnull(strstr(out, "broken"));
	g_assert_nonnull(strstr(out, "FAILED"));
	g_assert_nonnull(strstr(out, "current (format 2)"));
}

/* --- lf-dump save --- */

static void
test_describe(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *current = NULL;
	g_autofree gchar *missing = NULL;

	(void)data;
	path = fixture_path(1, "wren");
	text = lf_save_describe_file(path, &error);
	g_assert_no_error(error);
	g_assert_nonnull(strstr(text, "slot:        wren"));
	g_assert_nonnull(strstr(text, "format:      1 (this librefall writes 2)"));
	g_assert_nonnull(strstr(text, "ledger"));
	g_assert_nonnull(strstr(text, "mod: kept"));
	/* the format step, movement 1 -> 2 (M10 parkour), M11's item step of
	 * the five item sections, the entities' foe step (U11.2), the
	 * player's skills step (U11.4), the world's custom dungeon (U13.4) and
	 * M21's item layout 3 in the five item sections, and the pack-gaps
	 * unit's streamed enemies and piles (entities 5 -> 6, loot 3 -> 4) */
	g_assert_nonnull(strstr(text, "conversion:  18 steps"));
	g_assert_nonnull(strstr(text, "section \"entities\" 5 -> 6"));
	g_assert_nonnull(strstr(text, "section \"loot\" 3 -> 4"));
	g_assert_nonnull(strstr(text, "section \"player\" 3 -> 4"));
	g_assert_nonnull(strstr(text, "section \"entities\" 3 -> 4"));
	g_assert_nonnull(strstr(text, "section \"entities\" 4 -> 5"));
	g_assert_nonnull(strstr(text, "section \"loot\" 2 -> 3"));
	g_assert_nonnull(strstr(text, "section \"economy\" 2 -> 3"));
	g_assert_nonnull(strstr(text, "section \"transport\" 2 -> 3"));
	g_assert_nonnull(strstr(text, "section \"player\" 2 -> 3"));
	g_assert_nonnull(strstr(text, "section \"world\" 1 -> 2"));
	g_assert_nonnull(strstr(text, "section \"entities\" 2 -> 3"));
	g_assert_nonnull(strstr(text, "format 1 -> 2"));
	g_assert_nonnull(strstr(text, "section \"movement\" 1 -> 2"));
	g_assert_nonnull(strstr(text, "section \"player\" 1 -> 2"));

	/* a current save needs nothing */
	start_game(f);
	g_assert_true(lf_save_game_save(f->save, "now", LF_SAVE_KIND_MANUAL, NULL, &error));
	g_clear_pointer(&path, g_free);
	path = slot_file(f->dir, "now");
	current = lf_save_describe_file(path, &error);
	g_assert_no_error(error);
	g_assert_nonnull(strstr(current, "conversion:  none needed"));

	missing = lf_save_describe_file("/nonexistent/save.yaml", &error);
	g_assert_null(missing);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

/* --- lf.save.register_section / register_step from Lua --- */

static gboolean
lua_available(void)
{
	return lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(),
	                                          LRG_SCRIPT_LANGUAGE_LUA);
}

static void
test_script_sections(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) sections = NULL;
	g_autoptr(GVariant) with_journal = NULL;
	g_autoptr(GVariant) journal = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *script = NULL;
	g_autofree gchar *owner = NULL;
	g_autofree gchar *path = NULL;
	GValue value = G_VALUE_INIT;
	LrgScripting *scripting;

	(void)data;
	if (!lua_available()) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	start_game(f);

	/* --- a format 1 save holding the script's section at its first layout --- */
	g_free(install_fixture(f->dir, 1, "wren", WREN_SLOT));
	path = slot_file(f->dir, WREN_SLOT);
	sections = read_section(path, "sections");
	with_journal = dict_with(sections, "journal", g_variant_new_string("day one"));
	rewrite_file(path, 1, "sections", with_journal);

	/* --- the script: section version 3, steps 1 -> 2 -> 3 --- */
	host = lf_mod_host_new(f->world.config, f->world.hooks, f->world.vfs);
	lf_mod_host_set_session(host, f->session);
	dir = g_build_filename(g_get_user_data_dir(), "scripts", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	script = g_build_filename(dir, "journal.lua", NULL);
	g_assert_true(g_file_set_contents(script,
		"loaded_text = ''\n"
		"function journal_save() return 'written at v3' end\n"
		"function journal_load(text) loaded_text = text end\n"
		"function journal_1_to_2(text) return text .. '|v2' end\n"
		"function journal_2_to_3(text) return text .. '|v3' end\n"
		"registered = lf.save.register_section('journal', 3, 'journal_save', 'journal_load')\n"
		"step1 = lf.save.register_step('journal', 1, 'journal_1_to_2')\n"
		"step2 = lf.save.register_step('journal', 2, 'journal_2_to_3')\n"
		"format = lf.save.format_version()\n"
		"taken = not pcall(lf.save.register_section, 'journal', 3, 'journal_save', 'journal_load')\n"
		"zero = not pcall(lf.save.register_section, 'diary', 0, 'journal_save', 'journal_load')\n"
		"builtin = not pcall(lf.save.register_section, 'player', 1, 'journal_save', 'journal_load')\n"
		"builtin_step = not pcall(lf.save.register_step, 'player', 1, 'journal_1_to_2')\n"
		"twice = not pcall(lf.save.register_step, 'journal', 1, 'journal_1_to_2')\n"
		"arity = not pcall(lf.save.register_section, 'diary', 1)\n", -1, &error));
	g_assert_no_error(error);
	owner = lf_mod_host_load_script_file(host, script, &error);
	g_assert_no_error(error);
	scripting = LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner));

#define ASSERT_GLOBAL_TRUE(name) \
	G_STMT_START { \
		g_assert_true(lrg_scripting_get_global(scripting, name, &value, &error)); \
		g_assert_no_error(error); \
		if (!G_VALUE_HOLDS_BOOLEAN(&value) || !g_value_get_boolean(&value)) \
			g_error("lua global %s is not true", name); \
		g_value_unset(&value); \
	} G_STMT_END

	ASSERT_GLOBAL_TRUE("registered");
	ASSERT_GLOBAL_TRUE("step1");
	ASSERT_GLOBAL_TRUE("step2");
	ASSERT_GLOBAL_TRUE("taken");
	ASSERT_GLOBAL_TRUE("zero");
	ASSERT_GLOBAL_TRUE("builtin");
	ASSERT_GLOBAL_TRUE("builtin_step");
	ASSERT_GLOBAL_TRUE("twice");
	ASSERT_GLOBAL_TRUE("arity");
#undef ASSERT_GLOBAL_TRUE
	g_assert_true(lrg_scripting_get_global(scripting, "format", &value, &error));
	if (G_VALUE_HOLDS_INT64(&value))
		g_assert_cmpint(g_value_get_int64(&value), ==, LF_SAVE_FORMAT_VERSION);
	else
		g_assert_cmpfloat(g_value_get_double(&value), ==, (gdouble)LF_SAVE_FORMAT_VERSION);
	g_value_unset(&value);
	g_assert_cmpuint(lf_save_game_get_section_version(f->save, "journal"), ==, 3);

	/* --- the load runs the script's steps, then its load function --- */
	g_assert_true(lf_save_game_load(f->save, WREN_SLOT, &error));
	g_assert_no_error(error);
	g_assert_true(lrg_scripting_get_global(scripting, "loaded_text", &value, &error));
	g_assert_cmpstr(g_value_get_string(&value), ==, "day one|v2|v3");
	g_value_unset(&value);

	/* --- a save writes the script's text at version 3 --- */
	g_assert_true(lf_save_game_save(f->save, WREN_SLOT, LF_SAVE_KIND_MANUAL, NULL, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(file_section_version(path, "journal"), ==, 3);
	g_clear_pointer(&sections, g_variant_unref);
	sections = read_section(path, "sections");
	journal = g_variant_lookup_value(sections, "journal", G_VARIANT_TYPE_STRING);
	g_assert_cmpstr(g_variant_get_string(journal, NULL), ==, "written at v3");

	/* --- the section goes with the script --- */
	g_assert_true(lf_mod_host_unload_mod(host, owner));
	g_assert_cmpuint(lf_save_game_get_section_version(f->save, "journal"), ==, 0);
	g_assert_true(lf_save_game_register_step(f->save, "journal", 1, NULL, noop_step, NULL, NULL,
	                                         &error));
	g_assert_no_error(error);
}


/* --- M11 (U11.1): item states of v0.1.0 everywhere items live --- */

/* every item of @items is untiered and stamped nowhere yet */
static void
assert_untiered(LfItemCollection *items)
{
	guint i;

	for (i = 0; i < lf_item_collection_get_count(items); i++) {
		LfItem *item;

		item = lf_item_collection_get_item(items, i);
		g_assert_cmpint(lf_item_get_tier(item), ==, LF_ITEM_TIER_NONE);
		g_assert_cmpuint(lf_item_get_affix_count(item), ==, 0);
		g_assert_false(lf_item_is_locked(item));
	}
}

/*
 * test_v1_item_states:
 * tests/fixtures/saves/v1/hoard.yaml (format 1: the player's four
 * items, a dropped pile of two, a cloak in the wagon) loads through the
 * item step of every section that holds items: everything is there,
 * untiered, with its old fields.  A piece then takes a tier; the save
 * writes the item layout 2 and the new section versions, and the tier
 * comes back from it.
 */
static void
test_v1_item_states(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *copy = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *name = NULL;
	g_autoptr(LfRandom) random = NULL;
	LfEntity *player;
	LfContainer *pile;
	LfContainer *wagon;
	LfItem *dagger;
	LfItem *cloak;
	LfGear *gear;
	guint64 uid;

	(void)data;
	start_game(f);
	copy = install_fixture(f->dir, 1, "hoard", "hoard");
	g_assert_true(lf_save_game_load(f->save, "hoard", &error));
	g_assert_no_error(error);
	assert_wren(f);

	/* the player's inventory, the pile and the wagon */
	player = LF_ENTITY(lf_session_get_player(f->session));
	g_assert_cmpuint(lf_item_collection_get_count(lf_entity_get_items(player)), ==, 4);
	assert_untiered(lf_entity_get_items(player));
	pile = lf_loot_system_find(lf_session_get_loot(f->session), G_GUINT64_CONSTANT(0xFFFE000000000009));
	g_assert_nonnull(pile);
	g_assert_cmpuint(lf_item_collection_get_count(lf_container_get_items(pile)), ==, 2);
	assert_untiered(lf_container_get_items(pile));
	dagger = lf_item_collection_find(lf_container_get_items(pile), 21);
	g_assert_nonnull(dagger);
	g_assert_cmpint(lf_item_get_condition(dagger), ==, 80);
	g_assert_cmpint(lf_item_get_value(dagger), ==, 390);
	g_assert_cmpint(lf_item_get_material(dagger), ==, 1);
	wagon = lf_transport_get_wagon(lf_transport_get_for_session(f->session));
	g_assert_cmpuint(lf_item_collection_get_count(lf_container_get_items(wagon)), ==, 1);
	cloak = lf_item_collection_find(lf_container_get_items(wagon), 23);
	g_assert_nonnull(cloak);
	g_assert_cmpint(lf_item_get_condition(cloak), ==, 60);
	assert_untiered(lf_container_get_items(wagon));

	/* the dagger becomes rare; the save writes the new layouts */
	gear = lf_gear_get_for_session(f->session);
	g_assert_nonnull(gear);
	random = lf_random_new(4);
	g_assert_true(lf_gear_apply_tier(gear, dagger, LF_ITEM_TIER_RARE, 9, random));
	lf_item_set_locked(cloak, TRUE);
	name = g_strdup(lf_item_get_custom_name(dagger));
	uid = lf_item_get_uid(dagger);
	g_assert_true(lf_save_game_save(f->save, "hoard", LF_SAVE_KIND_MANUAL, "Tiered", &error));
	g_assert_no_error(error);
	path = slot_file(f->dir, "hoard");
	{
		g_autoptr(GVariant) player_state = NULL;
		g_autoptr(GVariant) loot_state = NULL;
		g_autofree gchar *player_text = NULL;
		g_autofree gchar *loot_text = NULL;

		player_state = read_section(path, "player");
		loot_state = read_section(path, "loot");
		player_text = g_variant_print(player_state, FALSE);
		loot_text = g_variant_print(loot_state, FALSE);
		g_assert_nonnull(strstr(player_text, "'version': <uint32 3>"));
		g_assert_null(strstr(player_text, "'gear'"));
		g_assert_nonnull(strstr(loot_text, "'tier': <'rare'>"));
	}
	g_assert_cmpuint(lf_save_game_get_section_version(f->save, "player"), ==, LF_SAVE_VERSION_PLAYER_M11);
	g_assert_cmpuint(lf_save_game_get_section_version(f->save, LF_GEAR_SAVE_SECTION), ==, 1);

	/* and back */
	g_assert_true(lf_save_game_load(f->save, "hoard", &error));
	g_assert_no_error(error);
	pile = lf_loot_system_find(lf_session_get_loot(f->session), G_GUINT64_CONSTANT(0xFFFE000000000009));
	g_assert_nonnull(pile);
	dagger = lf_item_collection_find(lf_container_get_items(pile), uid);
	g_assert_nonnull(dagger);
	g_assert_cmpint(lf_item_get_tier(dagger), ==, LF_ITEM_TIER_RARE);
	g_assert_cmpint(lf_item_get_item_level(dagger), ==, 9);
	g_assert_cmpuint(lf_item_get_affix_count(dagger), >=, 3);
	g_assert_cmpstr(lf_item_get_custom_name(dagger), ==, name);
	wagon = lf_transport_get_wagon(lf_transport_get_for_session(f->session));
	cloak = lf_item_collection_find(lf_container_get_items(wagon), 23);
	g_assert_nonnull(cloak);
	g_assert_true(lf_item_is_locked(cloak));
}

/*
 * test_v2_foe_states:
 * tests/fixtures/saves/v2/brood.yaml (format 2, entities at version 2:
 * two foe records without the "foe" dictionary of M11 U11.2) loads
 * through the entities step 2 -> 3: the living rat and the slain one are
 * plain foes with their old fields; the save writes version 3 with each
 * record's "foe", and an elite made of the living rat comes back from it.
 */
static void
test_v2_foe_states(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *copy = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *name = NULL;
	LfEntityManager *entities;
	LfEntity *alive;
	LfEntity *slain;
	LfFoes *foes;
	const guint64 alive_id = G_GUINT64_CONSTANT(18446462598732840961);
	const guint64 slain_id = G_GUINT64_CONSTANT(18446462598732840962);

	(void)data;
	start_game(f);
	copy = install_fixture(f->dir, 2, "brood", "brood");
	g_assert_true(lf_save_game_load(f->save, "brood", &error));
	g_assert_no_error(error);
	assert_wren(f);

	/* both foes, plain, as they were */
	entities = lf_session_get_entities(f->session);
	alive = lf_entity_manager_find(entities, alive_id);
	slain = lf_entity_manager_find(entities, slain_id);
	g_assert_nonnull(alive);
	g_assert_nonnull(slain);
	g_assert_true(LF_IS_ENEMY(alive));
	g_assert_cmpint(lf_enemy_get_rank(LF_ENEMY(alive)), ==, LF_FOE_RANK_PLAIN);
	g_assert_cmpint(lf_enemy_get_rank(LF_ENEMY(slain)), ==, LF_FOE_RANK_PLAIN);
	g_assert_cmpuint(lf_enemy_get_affixes(LF_ENEMY(alive)), ==, 0);
	g_assert_cmpfloat(lf_enemy_get_damage_scale(LF_ENEMY(alive)), ==, 1.0);
	g_assert_false(lf_enemy_is_meaner(LF_ENEMY(alive)));
	g_assert_cmpuint(lf_enemy_get_summoner(LF_ENEMY(alive)), ==, 0);
	g_assert_cmpstr(lf_enemy_get_kind_name(LF_ENEMY(alive)), ==, "TestMonster0");
	g_assert_cmpint(lf_entity_get_health(alive), ==, 8);
	g_assert_cmpint(lf_entity_get_max_health(alive), ==, 10);
	g_assert_true(lf_enemy_is_hostile(LF_ENEMY(alive)));
	g_assert_false(lf_entity_is_dead(alive));
	g_assert_true(lf_entity_is_dead(slain));
	g_assert_null(lf_foes_describe(LF_ENEMY(alive)));

	/* an elite of the living one; the save writes version 3 */
	foes = lf_foes_get_for_session(f->session);
	g_assert_true(lf_foes_promote(foes, LF_ENEMY(alive), LF_FOE_RANK_ELITE, 0));
	name = g_strdup(lf_entity_get_name(alive));
	g_assert_true(lf_save_game_save(f->save, "brood", LF_SAVE_KIND_MANUAL, "Elite", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_save_game_get_section_version(f->save, "entities"), ==, 6);
	path = slot_file(f->dir, "brood");
	{
		g_autoptr(GVariant) state = NULL;
		g_autofree gchar *text = NULL;

		state = read_section(path, "entities");
		text = g_variant_print(state, FALSE);
		g_assert_nonnull(strstr(text, "'rank': <'elite'>"));
		g_assert_nonnull(strstr(text, "'rank': <'plain'>"));
	}

	/* and back */
	g_assert_true(lf_save_game_load(f->save, "brood", &error));
	g_assert_no_error(error);
	alive = lf_entity_manager_find(lf_session_get_entities(f->session), alive_id);
	g_assert_nonnull(alive);
	g_assert_cmpint(lf_enemy_get_rank(LF_ENEMY(alive)), ==, LF_FOE_RANK_ELITE);
	g_assert_cmpstr(lf_entity_get_name(alive), ==, name);
	g_assert_cmpstr(lf_enemy_get_kind_name(LF_ENEMY(alive)), ==, "TestMonster0");
}

/*
 * test_v2_champion_clocks:
 * tests/fixtures/saves/v2/champion.yaml (format 2, entities at version 4:
 * a living summoner champion whose "foe" has no power clocks, and a
 * slain plain rat) loads through the entities step 4 -> 5: the champion
 * has its clocks seeded as a fresh one's (the summoner's a third of the
 * way into a fight), the rat none; the next save writes version 5 with
 * the champion's clocks, and a clock run on comes back from it.
 */
static void
test_v2_champion_clocks(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *copy = NULL;
	g_autofree gchar *path = NULL;
	LfEntityManager *entities;
	LfEntity *champion;
	LfEntity *plain;
	const guint64 champion_id = G_GUINT64_CONSTANT(18446462598732840961);
	const guint64 plain_id = G_GUINT64_CONSTANT(18446462598732840962);

	(void)data;
	start_game(f);
	copy = install_fixture(f->dir, 2, "champion", "champion");
	g_assert_true(lf_save_game_load(f->save, "champion", &error));
	g_assert_no_error(error);
	assert_wren(f);

	entities = lf_session_get_entities(f->session);
	champion = lf_entity_manager_find(entities, champion_id);
	plain = lf_entity_manager_find(entities, plain_id);
	g_assert_nonnull(champion);
	g_assert_nonnull(plain);
	g_assert_cmpint(lf_enemy_get_rank(LF_ENEMY(champion)), ==, LF_FOE_RANK_CHAMPION);
	g_assert_true(lf_enemy_has_affix(LF_ENEMY(champion), LF_FOE_AFFIX_SUMMONER));
	g_assert_cmpint(lf_entity_get_health(champion), ==, 7);

	/* the step seeded the champion's clocks; the plain rat has none */
	g_assert_true(lf_enemy_get_powers_started(LF_ENEMY(champion)));
	g_assert_cmpfloat_with_epsilon(lf_enemy_get_power_clock(LF_ENEMY(champion), LF_ENEMY_CLOCK_SUMMON),
	                               20.0 / 3.0, 1e-9);
	g_assert_cmpfloat(lf_enemy_get_power_clock(LF_ENEMY(champion), LF_ENEMY_CLOCK_SHIELD), ==, 0.0);
	g_assert_false(lf_enemy_get_powers_started(LF_ENEMY(plain)));

	/* a clock run on, saved at version 5, comes back */
	lf_enemy_set_power_clock(LF_ENEMY(champion), LF_ENEMY_CLOCK_SUMMON, 9.25);
	g_assert_true(lf_save_game_save(f->save, "champion", LF_SAVE_KIND_MANUAL, "Clocks", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_save_game_get_section_version(f->save, "entities"), ==, 6);
	path = slot_file(f->dir, "champion");
	{
		g_autoptr(GVariant) state = NULL;
		g_autofree gchar *text = NULL;

		state = read_section(path, "entities");
		text = g_variant_print(state, FALSE);
		g_assert_nonnull(strstr(text, "'clocks'"));
	}
	lf_enemy_set_power_clock(LF_ENEMY(champion), LF_ENEMY_CLOCK_SUMMON, 0.5);
	g_assert_true(lf_save_game_load(f->save, "champion", &error));
	g_assert_no_error(error);
	champion = lf_entity_manager_find(lf_session_get_entities(f->session), champion_id);
	g_assert_nonnull(champion);
	g_assert_cmpfloat_with_epsilon(lf_enemy_get_power_clock(LF_ENEMY(champion), LF_ENEMY_CLOCK_SUMMON), 9.25, 1e-9);
}

/*
 * test_v2_streamed_wild:
 * The pack-gaps unit: entities 5 -> 6 and loot 3 -> 4.  The champion
 * fixture (entities 4, loot 1) upgrades through every step to entities 6
 * and loot 4, each with an empty "wild" (no streamed enemy or pile was
 * ever saved); a version 5 entities section that already holds "wild"
 * is refused and the save left as it was.
 */
static void
test_v2_streamed_wild(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) results = NULL;
	g_autoptr(GPtrArray) again = NULL;
	g_autofree gchar *original = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *bad_path = NULL;
	g_autofree gchar *bad_text = NULL;
	GString *edited;
	const LfSaveUpgradeResult *result;

	(void)data;
	original = install_fixture(f->dir, 2, "champion", "wild");
	path = slot_file(f->dir, "wild");
	g_assert_true(lf_save_upgrade_directory(f->dir, &results, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(file_section_version(path, "entities"), ==, 6);
	g_assert_cmpuint(file_section_version(path, "loot"), ==, 4);
	{
		g_autoptr(GVariant) entities = read_section(path, "entities");
		g_autoptr(GVariant) loot = read_section(path, "loot");
		g_autoptr(GVariant) wild = NULL;
		g_autoptr(GVariant) piles = NULL;

		wild = g_variant_lookup_value(entities, "wild", G_VARIANT_TYPE_VARDICT);
		g_assert_nonnull(wild);
		g_assert_cmpuint(g_variant_n_children(wild), ==, 0);
		piles = g_variant_lookup_value(loot, "wild", G_VARIANT_TYPE("av"));
		g_assert_nonnull(piles);
		g_assert_cmpuint(g_variant_n_children(piles), ==, 0);
	}

	/* entities 5 holding "wild" already: refused */
	edited = g_string_new(original);
	g_assert_cmpuint(g_string_replace(edited, "'entities': uint32 4", "'entities': uint32 5", 1), ==, 1);
	g_assert_cmpuint(g_string_replace(edited, "      'next-dynamic-id': <uint64 18446462598732840963>",
		"      'wild': <@a{sv} {}>,\n      'next-dynamic-id': <uint64 18446462598732840963>", 1), ==, 1);
	bad_path = slot_file(f->dir, "wild-bad");
	g_assert_true(g_file_set_contents(bad_path, edited->str, -1, &error));
	g_assert_no_error(error);
	g_string_free(edited, TRUE);
	g_assert_false(lf_save_upgrade_directory(f->dir, &again, &error));
	g_assert_nonnull(error);
	g_clear_error(&error);
	result = find_result(again, "wild-bad");
	g_assert_cmpint(result->status, ==, LF_SAVE_UPGRADE_FAILED);
	g_assert_nonnull(strstr(result->message, "wild"));
	bad_text = read_text(bad_path);
	g_assert_nonnull(strstr(bad_text, "'entities': uint32 5"));
}

/*
 * test_v2_revenants_arc:
 * tests/fixtures/saves/v2/feud.yaml (format 2, revenants at version 1: a
 * living grade-2 orc and an ended feud, no arc fields) loads through the
 * revenants step 1 -> 2 (G9): both records learned no habit and hide
 * their weakness; the next save writes version 2 with "habit" and
 * "weakness-known" on every record.  A version 1 record that already
 * holds "habit" is refused by the step and the load fails as a whole.
 */
static void
test_v2_revenants_arc(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *copy = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *broken = NULL;
	LfRevenants *revenants;
	LfRevenant *orc;
	gchar *at;

	(void)data;
	start_game(f);
	revenants = lf_revenants_get_for_session(f->session);
	g_assert_nonnull(revenants);
	copy = install_fixture(f->dir, 2, "feud", "feud");
	g_assert_true(lf_save_game_load(f->save, "feud", &error));
	g_assert_no_error(error);
	assert_wren(f);
	g_assert_cmpstr(lf_revenants_get_ledger_id(revenants), ==, "00c0ffee00c0ffee");
	orc = lf_revenants_get(revenants, 1);
	g_assert_nonnull(orc);
	g_assert_cmpstr(lf_revenant_get_name(orc), ==, "Grushnak the Gravedigger");
	g_assert_cmpint(lf_revenant_get_grade(orc), ==, 2);
	g_assert_cmpint(lf_revenant_get_habit(orc), ==, LF_REVENANT_HABIT_NONE);
	g_assert_false(lf_revenant_is_weakness_known(orc));
	g_assert_nonnull(lf_revenants_get(revenants, 3));

	/* --- the next save: version 2, the arc's fields on every record --- */
	g_assert_true(lf_save_game_save(f->save, "feud", LF_SAVE_KIND_MANUAL, "Feud", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_save_game_get_section_version(f->save, LF_REVENANTS_SAVE_SECTION), ==, 2);
	path = slot_file(f->dir, "feud");
	g_assert_cmpuint(file_section_version(path, LF_REVENANTS_SAVE_SECTION), ==, 2);
	{
		g_autoptr(GVariant) sections = NULL;
		g_autoptr(GVariant) ledger = NULL;
		g_autofree gchar *text = NULL;

		sections = read_section(path, "sections");
		ledger = g_variant_lookup_value(sections, LF_REVENANTS_SAVE_SECTION, G_VARIANT_TYPE_VARDICT);
		g_assert_nonnull(ledger);
		text = g_variant_print(ledger, FALSE);
		g_assert_nonnull(strstr(text, "'habit': <'none'>"));
		g_assert_nonnull(strstr(text, "'weakness-known': <false>"));
	}
	g_assert_true(lf_save_game_load(f->save, "feud", &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_revenant_get_habit(lf_revenants_get(revenants, 1)), ==, LF_REVENANT_HABIT_NONE);

	/* --- a version 1 record with the arc's fields is refused --- */
	at = strstr(copy, "'given': <'Grushnak'>");
	g_assert_nonnull(at);
	broken = g_strdup_printf("%.*s'habit': <'magic'>, %s", (gint)(at - copy), copy, at);
	{
		g_autofree gchar *target = NULL;

		target = slot_file(f->dir, "feud-broken");
		g_assert_true(g_file_set_contents(target, broken, -1, NULL));
	}
	g_assert_false(lf_save_game_load(f->save, "feud-broken", &error));
	g_assert_nonnull(error);
	g_test_message("refused: %s", error->message);
}

/*
 * test_v2_delves_resume:
 * tests/fixtures/saves/v2/delve-run.yaml (format 2, delves at version 1
 * inside a tier 2 run, without the section 2 fields) loads through the
 * delves step 1 -> 2 (G9): the progress as it was, the run under way and
 * set to restart (no "resume"); the next save writes version 2 with
 * "resume" in the run.  A version 1 run that already holds "resume" is
 * refused and the load fails as a whole.
 */
static void
test_v2_delves_resume(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *copy = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *broken = NULL;
	LfDelves *delves;
	gchar *at;

	(void)data;
	start_game(f);
	delves = lf_delves_get_for_session(f->session);
	g_assert_nonnull(delves);
	copy = install_fixture(f->dir, 2, "delve-run", "delve-run");
	g_assert_true(lf_save_game_load(f->save, "delve-run", &error));
	g_assert_no_error(error);
	assert_wren(f);
	g_assert_cmpint(lf_delves_get_best_tier(delves), ==, 1);
	g_assert_cmpint(lf_delves_get_keys(delves), ==, 2);
	g_assert_cmpuint(lf_delves_get_completions(delves, 1), ==, 1);
	g_assert_true(lf_delves_in_run(delves));
	g_assert_cmpint(lf_delves_get_run_tier(delves), ==, 2);
	g_assert_cmpuint(lf_delves_get_run_kills(delves), ==, 0);

	g_assert_true(lf_save_game_save(f->save, "delve-run", LF_SAVE_KIND_MANUAL, "Delve", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_save_game_get_section_version(f->save, LF_DELVES_SAVE_SECTION), ==, 2);
	path = slot_file(f->dir, "delve-run");
	g_assert_cmpuint(file_section_version(path, LF_DELVES_SAVE_SECTION), ==, 2);
	{
		g_autoptr(GVariant) sections = NULL;
		g_autoptr(GVariant) state = NULL;
		g_autofree gchar *text = NULL;

		sections = read_section(path, "sections");
		state = g_variant_lookup_value(sections, LF_DELVES_SAVE_SECTION, G_VARIANT_TYPE_VARDICT);
		g_assert_nonnull(state);
		text = g_variant_print(state, FALSE);
		g_assert_nonnull(strstr(text, "'resume'"));
	}

	/* --- a version 1 run with "resume" is refused --- */
	at = strstr(copy, "'bountiful': <true>");
	g_assert_nonnull(at);
	broken = g_strdup_printf("%.*s'resume': <true>, %s", (gint)(at - copy), copy, at);
	{
		g_autofree gchar *target = NULL;

		target = slot_file(f->dir, "delve-broken");
		g_assert_true(g_file_set_contents(target, broken, -1, NULL));
	}
	g_assert_false(lf_save_game_load(f->save, "delve-broken", &error));
	g_assert_nonnull(error);
	g_test_message("refused: %s", error->message);
}

/*
 * test_v2_player_skills:
 * tests/fixtures/saves/v2/sage.yaml (format 2, player at version 2,
 * Medical at 100) loads through the player step 2 -> 3 (M11 U11.4): the
 * softcap's bank and the gains are zero, the skills as they were; with
 * the softcap on Medical climbs to 101, and the save writes version 3
 * with the new fields.
 */
static void
test_v2_player_skills(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *copy = NULL;
	g_autofree gchar *path = NULL;
	LfPlayer *player;
	LfEntity *entity;
	gint needed;
	gint i;

	(void)data;
	start_game(f);
	copy = install_fixture(f->dir, 2, "sage", "sage");
	g_assert_true(lf_save_game_load(f->save, "sage", &error));
	g_assert_no_error(error);
	assert_wren(f);

	player = lf_session_get_player(f->session);
	entity = LF_ENTITY(player);
	g_assert_cmpint(lf_entity_get_base_skill(entity, LF_SKILL_MEDICAL), ==, 100);
	g_assert_cmpint(lf_entity_get_base_skill(entity, LF_SKILL_ETIQUETTE), ==, 29);
	g_assert_cmpint(lf_player_get_skill_gains(player), ==, 0);
	for (i = 0; i < LF_SKILL_COUNT; i++)
		g_assert_cmpfloat(lf_player_get_skill_progress(player, (LfSkill)i), ==, 0.0);
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++)
		g_assert_cmpint(lf_player_get_attribute_gains(player, (LfAttribute)i), ==, 0);
	/* an older save is a classic character */
	g_assert_cmpint(lf_mastery_get_leveling(lf_mastery_get_for_session(f->session)), ==,
	                LF_LEVELING_MODE_CLASSIC);

	/* the softcap: Medical (a primary skill) passes 100 */
	g_object_set(f->world.config, "progression-softcap", TRUE, NULL);
	g_assert_true(lf_player_get_softcap(player));
	needed = lf_player_get_skill_uses_needed(player, LF_SKILL_MEDICAL);
	while (lf_entity_get_base_skill(entity, LF_SKILL_MEDICAL) == 100) {
		lf_player_tally_skill(player, LF_SKILL_MEDICAL, MIN(needed, 20000));
		lf_player_raise_skills(player, lf_session_get_random(f->session));
	}
	g_assert_cmpint(lf_entity_get_base_skill(entity, LF_SKILL_MEDICAL), ==, 101);
	g_assert_cmpint(lf_player_get_skill_gains(player), ==, 1);

	g_assert_true(lf_save_game_save(f->save, "sage", LF_SAVE_KIND_MANUAL, "Past 100", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_save_game_get_section_version(f->save, "player"), ==, LF_SAVE_VERSION_PLAYER_M11);
	path = slot_file(f->dir, "sage");
	{
		g_autoptr(GVariant) state = NULL;
		g_autofree gchar *text = NULL;

		state = read_section(path, "player");
		text = g_variant_print(state, FALSE);
		g_assert_nonnull(strstr(text, "'skill-gains': <1>"));
		g_assert_nonnull(strstr(text, "'skill-progress': <["));
		g_assert_nonnull(strstr(text, "'skills': <[101, 29,"));
	}
	g_assert_true(lf_save_game_load(f->save, "sage", &error));
	g_assert_no_error(error);
	player = lf_session_get_player(f->session);
	g_assert_cmpint(lf_entity_get_base_skill(LF_ENTITY(player), LF_SKILL_MEDICAL), ==, 101);
	g_assert_cmpint(lf_entity_get_skill(LF_ENTITY(player), LF_SKILL_MEDICAL), ==, 100);
	g_assert_cmpint(lf_player_get_skill_gains(player), ==, 1);
}

/*
 * test_v2_item_layout_3:
 * M21 (U21.2): tests/fixtures/saves/v2/transmog.yaml (player 2, entities
 * 2, loot, economy and transport 1, the pack's item states at layout 2)
 * loads through the item step to layout 3 of every section that holds
 * items: the pack comes back whole with no look, the next save writes
 * the item states at layout 3 and the sections at their M21 versions
 * (player 4, entities 4, loot 3, economy 3, transport 3) with the new
 * "transmog" section at 1, and a look given to a pack item survives a
 * save and a load.
 */
static void
test_v2_item_layout_3(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *copy = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *look = NULL;
	LfItemCollection *pack;
	LfItem *item;
	guint64 uid;
	guint count;
	guint i;

	(void)data;
	start_game(f);
	copy = install_fixture(f->dir, 2, "transmog", "transmog");
	g_assert_true(lf_save_game_load(f->save, "transmog", &error));
	g_assert_no_error(error);
	assert_wren(f);

	/* the pack of layout 2 states is whole, nothing transmogrified */
	pack = lf_entity_get_items(LF_ENTITY(lf_session_get_player(f->session)));
	count = lf_item_collection_get_count(pack);
	g_assert_cmpuint(count, >, 0);
	for (i = 0; i < count; i++)
		g_assert_null(lf_item_get_look(lf_item_collection_get_item(pack, i)));

	/* the next save: layout 3 states, the M21 versions, the new section */
	item = lf_item_collection_get_item(pack, 0);
	uid = lf_item_get_uid(item);
	look = lf_transmog_get_appearance_id(item);
	g_assert_true(lf_save_game_save(f->save, "transmog", LF_SAVE_KIND_MANUAL, "At the Tailor", &error));
	g_assert_no_error(error);
	path = slot_file(f->dir, "transmog");
	{
		g_autoptr(GVariant) state = NULL;
		g_autofree gchar *text = NULL;

		state = read_section(path, "player");
		text = g_variant_print(state, FALSE);
		g_assert_nonnull(strstr(text, "'version': <uint32 3>"));
		g_assert_null(strstr(text, "'look'"));
	}
	g_assert_cmpuint(file_section_version(path, "player"), ==, LF_SAVE_VERSION_PLAYER_M11);
	g_assert_cmpuint(file_section_version(path, "entities"), ==, 6);
	g_assert_cmpuint(file_section_version(path, "loot"), ==, 4);
	g_assert_cmpuint(file_section_version(path, "economy"), ==, 3);
	g_assert_cmpuint(file_section_version(path, "transport"), ==, 3);
	g_assert_cmpuint(file_section_version(path, LF_TRANSMOG_SAVE_SECTION), ==, 1);

	/* a look survives */
	lf_item_set_look(item, "g2.t102.m513.v0");
	g_assert_true(lf_save_game_save(f->save, "transmog", LF_SAVE_KIND_MANUAL, "Looked", &error));
	g_assert_no_error(error);
	{
		g_autoptr(GVariant) state = NULL;
		g_autofree gchar *text = NULL;

		state = read_section(path, "player");
		text = g_variant_print(state, FALSE);
		g_assert_nonnull(strstr(text, "'look': <'g2.t102.m513.v0'>"));
	}
	g_assert_true(lf_save_game_load(f->save, "transmog", &error));
	g_assert_no_error(error);
	pack = lf_entity_get_items(LF_ENTITY(lf_session_get_player(f->session)));
	item = lf_item_collection_find(pack, uid);
	g_assert_nonnull(item);
	g_assert_cmpstr(lf_item_get_look(item), ==, "g2.t102.m513.v0");
	g_assert_cmpuint(lf_item_collection_get_count(pack), ==, count);
}

/*
 * test_activities_item_layout_3:
 * The M21 integration: the activities section (M13 U13.9) keeps the
 * items lying in the world as item states too, so it takes the item step
 * 1 -> 2.  tests/fixtures/saves/v2/transmog.yaml with a hand-written
 * version 1 activities section (two layout 2 items lying in the world,
 * one in a dungeon, one outside) added to its subsystems' sections goes
 * through lf_save_upgrade_directory(): the section comes out at version
 * 3 (the gaps pass G1's step 2 -> 3 keeps the exterior item's numbers as
 * its pixel-frame position), its item states at layout 3 with no look,
 * the rest as it was.
 */
static void
test_activities_item_layout_3(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) results = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autofree gchar *original = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	GString *edited;

	(void)data;
	original = install_fixture(f->dir, 2, "transmog", "activities");
	path = slot_file(f->dir, "activities");
	edited = g_string_new(original);
	g_assert_cmpuint(g_string_replace(edited, "'actions': uint32 1,", "'actions': uint32 1, 'activities': uint32 1,", 1), ==, 1);
	/* the subsystems' sections live in the file's "sections" dictionary */
	g_assert_cmpuint(g_string_replace(edited, "      'wren-notes': <",
		"      'activities': <{'searched': <@a{st} {}>, 'scattered': <@as []>, "
		"'items': <[('dungeon:101,200', 1.0, 2.0, 3.0, <{'template': <7>, 'group-index': <1>, "
		"'enchantments': <@ai []>, 'magic': <@as []>, 'version': <uint32 2>}>), "
		"('exterior:101,200', 400.5, 12.25, -300.75, <{'template': <7>, 'group-index': <1>, "
		"'enchantments': <@ai []>, 'magic': <@as []>, 'version': <uint32 2>}>)]>}>,\n"
		"      'wren-notes': <", 1), ==, 1);
	g_assert_true(g_file_set_contents(path, edited->str, -1, &error));
	g_assert_no_error(error);
	g_string_free(edited, TRUE);

	g_assert_true(lf_save_upgrade_directory(f->dir, &results, &error));
	g_assert_no_error(error);
	/* the gaps pass G1: 2 -> 3 names the exterior item's frame, its numbers kept; G10: 3 -> 4 adds the games */
	g_assert_cmpuint(file_section_version(path, LF_ACTIVITIES_SAVE_SECTION), ==, 4);
	state = read_section(path, "sections");
	text = g_variant_print(state, FALSE);
	g_assert_nonnull(strstr(text, "'activities'"));
	g_assert_nonnull(strstr(text, "'version': <uint32 3>"));
	g_assert_null(strstr(text, "'version': <uint32 2>"));
	g_assert_null(strstr(text, "'look'"));
	g_assert_nonnull(strstr(text, "'dungeon:101,200'"));
	g_assert_nonnull(strstr(text, "('exterior:101,200', 400.5, 12.25, -300.75"));
	/* gaps: activities 3 holds the games in play, none for an old save */
	g_assert_nonnull(strstr(text, "'games'"));
}

/* (transfer full) @value with the layout version taken off every item
 * state (an a{sv} with "template" and "group-index"), as v0.4 wrote them */
static GVariant *
unstamp_items(GVariant *value)
{
	GVariantBuilder builder;
	GVariantIter iter;
	GVariant *child;
	gboolean item;

	if (g_variant_is_of_type(value, G_VARIANT_TYPE_VARIANT)) {
		g_autoptr(GVariant) inner = NULL;
		g_autoptr(GVariant) bare = NULL;

		inner = g_variant_get_variant(value);
		bare = unstamp_items(inner);
		return g_variant_ref_sink(g_variant_new_variant(bare));
	}
	if (!g_variant_is_container(value))
		return g_variant_ref(value);
	item = FALSE;
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_VARDICT)) {
		g_autoptr(GVariant) template = NULL;
		g_autoptr(GVariant) group_index = NULL;

		template = g_variant_lookup_value(value, "template", NULL);
		group_index = g_variant_lookup_value(value, "group-index", NULL);
		item = template != NULL && group_index != NULL;
	}
	g_variant_builder_init(&builder, g_variant_get_type(value));
	g_variant_iter_init(&iter, value);
	while ((child = g_variant_iter_next_value(&iter)) != NULL) {
		g_autoptr(GVariant) owned = child;
		g_autoptr(GVariant) bare = NULL;

		if (item) {
			const gchar *key;

			g_variant_get_child(owned, 0, "&s", &key);
			if (g_strcmp0(key, "version") == 0)
				continue;
		}
		bare = unstamp_items(owned);
		g_variant_builder_add_value(&builder, bare);
	}
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/*
 * test_steeds_cargo:
 * M11 integration (U11.6): the steeds section (M10 U10.3) holds the
 * cargo of the wagons not hitched, as item states, so it takes the item
 * step 1 -> 2 too (steeds 2).  A save of v0.4 is made here from a current
 * one: the header's steeds version back to 1 and the cargo's item states
 * without their layout version, as v0.4 wrote them.  It loads through the
 * step with the cargo whole; the next save writes the layout again.
 */
static void
test_steeds_cargo(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfSteed) first = NULL;
	g_autoptr(LfSteed) second = NULL;
	g_autoptr(LfItem) sword = NULL;
	g_autofree gchar *path = NULL;
	LfSteeds *steeds;
	LfItemCollection *cargo;
	LfItem *found;
	guint64 uid;
	guint wagon;

	(void)data;
	g_object_set(f->world.config, "steeds-enabled", TRUE, NULL);
	start_game(f);
	steeds = lf_steeds_get_for_session(f->session);
	g_assert_nonnull(steeds);
	first = lf_steed_new_wagon(LF_WAGON_SIZE_MEDIUM);
	g_assert_cmpuint(lf_steeds_add(steeds, first, &error), >, 0);
	g_assert_no_error(error);
	second = lf_steed_new_wagon(LF_WAGON_SIZE_SMALL);
	wagon = lf_steeds_add(steeds, second, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(wagon, >, 0);
	cargo = lf_steeds_get_cargo(steeds, wagon);
	g_assert_nonnull(cargo);
	sword = lf_item_new(lf_session_get_item_templates(f->session), LF_ITEM_GROUP_WEAPONS, 3, NULL);
	g_assert_nonnull(sword);
	uid = lf_item_get_uid(sword);
	lf_item_collection_add(cargo, sword);
	g_assert_true(lf_save_game_save(f->save, "caravan", LF_SAVE_KIND_MANUAL, "Caravan", &error));
	g_assert_no_error(error);
	path = slot_file(f->dir, "caravan");
	g_assert_cmpuint(file_section_version(path, LF_STEEDS_SAVE_SECTION), ==, 5);

	/* back to v0.4's layout: steeds 1, the cargo's item states unversioned */
	{
		g_autoptr(GVariant) header = NULL;
		g_autoptr(GVariant) versions = NULL;
		g_autoptr(GVariant) changed = NULL;
		g_autoptr(GVariant) sections = NULL;
		g_autoptr(GVariant) section = NULL;
		g_autoptr(GVariant) unstamped = NULL;
		g_autoptr(GVariant) old_sections = NULL;
		g_autofree gchar *printed = NULL;
		GVariantBuilder builder;
		GVariantIter iter;
		const gchar *name;
		guint32 version;

		header = read_section(path, "header");
		versions = g_variant_lookup_value(header, "section-versions", G_VARIANT_TYPE("a{su}"));
		g_assert_nonnull(versions);
		g_variant_builder_init(&builder, G_VARIANT_TYPE("a{su}"));
		g_variant_iter_init(&iter, versions);
		while (g_variant_iter_next(&iter, "{&su}", &name, &version))
			g_variant_builder_add(&builder, "{su}", name,
			                      g_strcmp0(name, LF_STEEDS_SAVE_SECTION) == 0 ? (guint32)1 : version);
		changed = dict_with(header, "section-versions", g_variant_builder_end(&builder));
		rewrite_file(path, LF_SAVE_FORMAT_VERSION, "header", changed);

		sections = read_section(path, "sections");
		section = g_variant_lookup_value(sections, LF_STEEDS_SAVE_SECTION, NULL);
		g_assert_nonnull(section);
		printed = g_variant_print(section, FALSE);
		g_assert_nonnull(strstr(printed, "'version': <uint32 3>"));
		/* (steeds 4's rarity is not v0.4's either: the old layout has none) */
		unstamped = unstamp_items(section);
		g_clear_pointer(&printed, g_free);
		printed = g_variant_print(unstamped, FALSE);
		g_assert_null(strstr(printed, "'version'"));
		old_sections = dict_with(sections, LF_STEEDS_SAVE_SECTION, unstamped);
		rewrite_file(path, LF_SAVE_FORMAT_VERSION, "sections", old_sections);
	}
	g_assert_cmpuint(file_section_version(path, LF_STEEDS_SAVE_SECTION), ==, 1);

	/* the load runs the step: the cargo is whole, untiered */
	g_assert_true(lf_save_game_load(f->save, "caravan", &error));
	g_assert_no_error(error);
	steeds = lf_steeds_get_for_session(f->session);
	cargo = lf_steeds_get_cargo(steeds, wagon);
	g_assert_nonnull(cargo);
	found = lf_item_collection_find(cargo, uid);
	g_assert_nonnull(found);
	g_assert_cmpint(lf_item_get_group(found), ==, LF_ITEM_GROUP_WEAPONS);
	g_assert_cmpint(lf_item_get_tier(found), ==, LF_ITEM_TIER_NONE);

	/* and the next save writes steeds 5 (G2: health, G10: rarity) with layout 3 item states */
	g_assert_true(lf_save_game_save(f->save, "caravan", LF_SAVE_KIND_MANUAL, "Caravan", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(file_section_version(path, LF_STEEDS_SAVE_SECTION), ==, 5);
}

/*
 * test_v2_activities_games:
 * Gaps (G10): activities 3 -> 4.  tests/fixtures/saves/v2/
 * activities-games.yaml holds a version 2 section (the arena ladder at rank
 * 2, nothing else): it loads through the steps (G1's 2 -> 3, then G10's 3 -> 4) with nothing in play, and
 * the next save writes version 4 with the empty games dictionary.  A hand
 * of cards in play is then saved and loaded again whole.
 */
static void
test_v2_activities_games(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) sections = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) games = NULL;
	g_autofree gchar *path = NULL;
	LfActivities *act;
	LfCardGame *cards;

	(void)data;
	g_object_set(f->world.config, "activities-tavern-games", TRUE, "activities-anywhere", TRUE, NULL);
	start_game(f);
	act = lf_activities_get_for_session(f->session);
	g_assert_nonnull(act);
	g_free(install_fixture(f->dir, 2, "activities-games", "activities-games"));
	g_assert_true(lf_save_game_load(f->save, "activities-games", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_arena_league_get_player_rank(lf_activities_get_arena(act)), ==, 2);
	cards = lf_activities_get_card_game(act);
	g_assert_cmpint(lf_card_game_get_phase(cards), !=, LF_CARD_GAME_PHASE_PLAYER);
	g_assert_cmpint(lf_activities_get_board_wager(act), ==, 0);
	g_assert_cmpuint(lf_activities_get_arena_fight(act), ==, 0);

	g_assert_true(lf_save_game_save(f->save, "activities-games", LF_SAVE_KIND_MANUAL, "Games", &error));
	g_assert_no_error(error);
	path = slot_file(f->dir, "activities-games");
	g_assert_cmpuint(file_section_version(path, LF_ACTIVITIES_SAVE_SECTION), ==, 4);
	sections = read_section(path, "sections");
	state = g_variant_lookup_value(sections, LF_ACTIVITIES_SAVE_SECTION, G_VARIANT_TYPE_VARDICT);
	g_assert_nonnull(state);
	games = g_variant_lookup_value(state, "games", G_VARIANT_TYPE_VARDICT);
	g_assert_nonnull(games);
	g_assert_cmpuint(g_variant_n_children(games), ==, 0);
}

/*
 * test_v2_law_fence:
 * Gaps (G10): law 1 -> 2.  tests/fixtures/saves/v2/law-fence.yaml holds a
 * version 1 law section (a bounty of 120 for theft in region 17, uid 4
 * marked stolen there).  Loading it runs the step: the bounty and the mark
 * stay, the fences' stock is empty; the next save writes law 2 with an
 * empty "stock".  A piece fenced afterwards is in the stock through a save
 * and a load, and can be bought back (marked stolen again).
 */
static void
test_v2_law_fence(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) sections = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) stock = NULL;
	g_autoptr(GPtrArray) pieces = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *name = NULL;
	LfItemCollection *items;
	LfEntity *player;
	LfItem *lamp;
	LfLaw *law;
	gint gold;
	guint32 version;

	(void)data;
	start_game(f);
	law = lf_law_get_for_session(f->session);
	g_assert_nonnull(law);
	g_free(install_fixture(f->dir, 2, "law-fence", "law-fence"));
	g_assert_true(lf_save_game_load(f->save, "law-fence", &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_law_get_bounty(law, 17), ==, 120);
	g_assert_cmpuint(lf_law_get_fence_stock_count(law), ==, 0);

	g_assert_true(lf_save_game_save(f->save, "law-fence", LF_SAVE_KIND_MANUAL, "Hot Goods", &error));
	g_assert_no_error(error);
	path = slot_file(f->dir, "law-fence");
	g_assert_cmpuint(file_section_version(path, LF_LAW_SAVE_SECTION), ==, 2);
	sections = read_section(path, "sections");
	state = g_variant_lookup_value(sections, LF_LAW_SAVE_SECTION, G_VARIANT_TYPE_VARDICT);
	g_assert_nonnull(state);
	g_assert_true(g_variant_lookup(state, "version", "u", &version));
	g_assert_cmpuint(version, ==, 2);
	stock = g_variant_lookup_value(state, "stock", G_VARIANT_TYPE("a(vi)"));
	g_assert_nonnull(stock);
	g_assert_cmpuint(g_variant_n_children(stock), ==, 0);

	/* a piece fenced, saved, loaded and bought back */
	g_object_set(f->world.config, "law-enabled", TRUE, "law-stolen-goods", TRUE, "law-services-anywhere", TRUE, NULL);
	player = LF_ENTITY(lf_session_get_player(f->session));
	items = lf_entity_get_items(player);
	lamp = lf_item_collection_find(items, 1);
	g_assert_nonnull(lamp);
	name = lf_item_get_name(lamp);
	lf_law_mark_stolen(law, lamp, 17);
	pieces = g_ptr_array_new();
	g_ptr_array_add(pieces, lamp);
	g_assert_true(lf_law_fence(law, f->session, pieces, &gold, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_law_get_fence_stock_count(law), ==, 1);
	g_assert_true(lf_save_game_save(f->save, "law-fence", LF_SAVE_KIND_MANUAL, "Hot Goods", &error));
	g_assert_no_error(error);
	lf_law_reset(law);
	g_assert_cmpuint(lf_law_get_fence_stock_count(law), ==, 0);
	g_assert_true(lf_save_game_load(f->save, "law-fence", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_law_get_fence_stock_count(law), ==, 1);
	{
		g_autofree gchar *back = lf_item_get_name(lf_law_get_fence_stock_item(law, 0));

		g_assert_cmpstr(back, ==, name);
	}
	g_assert_cmpint(lf_law_get_fence_stock_price(law, 0), >=, gold);
	lf_entity_set_gold(LF_ENTITY(lf_session_get_player(f->session)), 0);
	g_assert_false(lf_law_buy_fenced(law, f->session, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
	lf_entity_set_gold(LF_ENTITY(lf_session_get_player(f->session)), 10000);
	g_assert_true(lf_law_buy_fenced(law, f->session, 0, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_law_get_fence_stock_count(law), ==, 0);
	g_assert_false(lf_law_buy_fenced(law, f->session, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);
}

/*
 * test_v2_steeds_rarity:
 * Gaps (G10): steeds 4 -> 5.  tests/fixtures/saves/v2/steeds-rarity.yaml
 * holds a version 3 steeds section (a horse bonded to 100 and a wagon,
 * neither with a rarity).  Loading it runs G2's step 3 -> 4 and G10's 4 -> 5: both
 * steeds are whole and common; the next save writes steeds 5 with a "rarity" in each
 * steed.  A rare mount added after the load keeps its rarity through
 * another save and load.  A steeds state with no list of steeds is
 * refused by G10's step.
 */
static void
test_v2_steeds_rarity(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) sections = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) list = NULL;
	g_autoptr(LfSteed) rare = NULL;
	g_autoptr(LfSteed) horse = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *copy = NULL;
	g_autofree gchar *broken = NULL;
	LfSteeds *steeds;
	guint rare_id;
	guint i;

	(void)data;
	g_object_set(f->world.config, "steeds-enabled", TRUE, NULL);
	start_game(f);
	steeds = lf_steeds_get_for_session(f->session);
	g_assert_nonnull(steeds);
	copy = install_fixture(f->dir, 2, "steeds-rarity", "steeds-rarity");
	g_assert_true(lf_save_game_load(f->save, "steeds-rarity", &error));
	g_assert_no_error(error);

	/* --- both steeds are there, common --- */
	g_assert_cmpuint(lf_steeds_get_count(steeds, LF_STEED_KIND_HORSE), ==, 1);
	g_assert_cmpuint(lf_steeds_get_count(steeds, LF_STEED_KIND_WAGON), ==, 1);
	horse = lf_steeds_get(steeds, 1);
	g_assert_nonnull(horse);
	g_assert_cmpstr(horse->name, ==, "Ash Courser");
	g_assert_cmpfloat(horse->bond, ==, 100.0);
	g_assert_cmpint(horse->rarity, ==, LF_STEED_RARITY_COMMON);

	/* --- the next save: version 5, a rarity in each steed --- */
	g_assert_true(lf_save_game_save(f->save, "steeds-rarity", LF_SAVE_KIND_MANUAL, "Steeds", &error));
	g_assert_no_error(error);
	path = slot_file(f->dir, "steeds-rarity");
	g_assert_cmpuint(file_section_version(path, LF_STEEDS_SAVE_SECTION), ==, 5);
	sections = read_section(path, "sections");
	state = g_variant_lookup_value(sections, LF_STEEDS_SAVE_SECTION, G_VARIANT_TYPE_VARDICT);
	g_assert_nonnull(state);
	list = g_variant_lookup_value(state, "steeds", G_VARIANT_TYPE("aa{sv}"));
	g_assert_nonnull(list);
	g_assert_cmpuint(g_variant_n_children(list), ==, 2);
	for (i = 0; i < g_variant_n_children(list); i++) {
		g_autoptr(GVariant) record = g_variant_get_child_value(list, i);
		const gchar *rarity;

		g_assert_true(g_variant_lookup(record, "rarity", "&s", &rarity));
		g_assert_cmpstr(rarity, ==, "common");
	}

	/* --- a rare mount keeps its rarity through a save and a load --- */
	rare = lf_steed_new_rare("night-runner");
	g_assert_cmpint(rare->rarity, ==, LF_STEED_RARITY_RARE);
	rare_id = lf_steeds_add(steeds, rare, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(rare_id, >, 0);
	g_assert_true(lf_save_game_save(f->save, "steeds-rarity", LF_SAVE_KIND_MANUAL, "Steeds", &error));
	g_assert_no_error(error);
	g_assert_true(lf_save_game_load(f->save, "steeds-rarity", &error));
	g_assert_no_error(error);
	{
		g_autoptr(LfSteed) again = lf_steeds_get(steeds, rare_id);

		g_assert_nonnull(again);
		g_assert_cmpint(again->rarity, ==, LF_STEED_RARITY_RARE);
	}

	/* --- a v3 state with no list of steeds is refused (by G10's step) --- */
	{
		const gchar *at;

		at = strstr(copy, "'steeds': <[{'id'");
		g_assert_nonnull(at);
		broken = g_strdup_printf("%.*s'steedz': <[{'id'%s", (gint)(at - copy), copy, at + strlen("'steeds': <[{'id'"));
		{
			g_autofree gchar *target = slot_file(f->dir, "steeds-broken");

			g_assert_true(g_file_set_contents(target, broken, -1, NULL));
		}
		g_assert_false(lf_save_game_load(f->save, "steeds-broken", &error));
		g_assert_nonnull(error);
	}
}

/*
 * test_v2_world_custom_dungeon:
 * M13 (U13.4): the world section 1 -> 2.  tests/fixtures/saves/v2/
 * brood.yaml holds a version 1 world (the Castle Test dungeon, a classic
 * dungeon): it loads through the step unchanged, in the same dungeon,
 * not in a custom one, and the save writes world version 2 still without
 * a "custom-dungeon".  A version 1 world that claims a custom dungeon
 * (no such save was ever written) is refused by the step and the load
 * fails as a whole, leaving the game as it was.
 */
static void
test_v2_world_custom_dungeon(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *copy = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *broken = NULL;
	g_autofree gchar *space_key = NULL;
	LfWorld *world;
	gchar *at;

	(void)data;
	start_game(f);
	copy = install_fixture(f->dir, 2, "brood", "brood");
	g_assert_true(lf_save_game_load(f->save, "brood", &error));
	g_assert_no_error(error);
	world = lf_session_get_world(f->session);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_DUNGEON);
	g_assert_null(lf_world_get_custom_dungeon(world));
	space_key = lf_world_get_space_key(world);
	g_assert_cmpstr(space_key, ==, "dungeon:101,200");

	g_assert_true(lf_save_game_save(f->save, "brood", LF_SAVE_KIND_MANUAL, "Brood", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_save_game_get_section_version(f->save, "world"), ==, 2);
	path = slot_file(f->dir, "brood");
	{
		g_autoptr(GVariant) state = NULL;

		state = read_section(path, "world");
		g_assert_false(g_variant_lookup(state, "custom-dungeon", "@a{sv}", NULL));
	}

	/* a v1 world that names a custom dungeon cannot be */
	/* the world section's own space key (the header repeats it first) */
	at = strstr(copy, "\nworld:");
	g_assert_nonnull(at);
	at = strstr(at, "'space-key': <'dungeon:101,200'>,");
	g_assert_nonnull(at);
	broken = g_strdup_printf("%.*s'custom-dungeon': <{'tag': <'plane-1'>}>,\n      %s", (gint)(at - copy), copy, at);
	{
		g_autofree gchar *target = NULL;

		target = slot_file(f->dir, "broken");
		g_assert_true(g_file_set_contents(target, broken, -1, NULL));
	}
	g_assert_false(lf_save_game_load(f->save, "broken", &error));
	g_assert_nonnull(error);
	g_test_message("refused: %s", error->message);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_DUNGEON);
}

/*
 * test_v2_m13_gaps:
 * M13 gaps (U13.11): worldquests 1 -> 2 and living 1 -> 2.
 * tests/fixtures/saves/v2/gaps.yaml holds both sections at version 1: a
 * board state that recorded the rare mount ash-courser (never given) and
 * a living world with Beta plundered and no damage member.  Loading it
 * runs both steps (and no others): the mount is pending, Beta is still
 * plundered and nothing in it is wrecked; the next save writes both at
 * version 2 (the pending mount and the damage list in them).  A living
 * state with the wrong member count is refused by its step.
 */
static void
test_v2_m13_gaps(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) quests_state = NULL;
	g_autoptr(GVariant) living_state = NULL;
	g_autofree gchar *copy = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *broken = NULL;
	g_auto(GStrv) mounts = NULL;
	g_auto(GStrv) pending = NULL;
	LfWorldQuests *quests;
	LfLiving *living;
	guint32 inner;
	gchar *at;
	guint n;

	(void)data;
	start_game(f);
	quests = lf_world_quests_get_for_session(f->session);
	living = lf_living_get_for_session(f->session);
	g_assert_nonnull(quests);
	g_assert_nonnull(living);
	copy = install_fixture(f->dir, 2, "gaps", "gaps");
	g_assert_true(lf_save_game_load(f->save, "gaps", &error));
	g_assert_no_error(error);

	/* --- worldquests: the mount was recorded, it is pending now --- */
	mounts = lf_world_quests_get_mounts(quests);
	g_assert_cmpuint(g_strv_length(mounts), ==, 1);
	g_assert_cmpstr(mounts[0], ==, "ash-courser");
	pending = lf_world_quests_get_pending_mounts(quests);
	g_assert_cmpuint(g_strv_length(pending), ==, 1);
	g_assert_cmpstr(pending[0], ==, "ash-courser");
	g_assert_cmpuint(lf_world_quests_get_completed_total(quests), ==, 2);
	g_assert_cmpuint(lf_world_quests_get_seed(quests), ==, 77);

	/* --- living: Beta plundered, nothing wrecked, nobody lost --- */
	g_assert_true(lf_living_is_town_plundered(living, "Beta"));
	g_assert_null(lf_living_get_wrecked_buildings(living, "Beta", &n));
	g_assert_cmpuint(n, ==, 0);
	g_assert_cmpuint(lf_living_get_casualties(living, "Beta"), ==, 0);

	/* --- the next save: both at version 2, the new members in them --- */
	g_assert_true(lf_save_game_save(f->save, "gaps", LF_SAVE_KIND_MANUAL, "Gaps", &error));
	g_assert_no_error(error);
	path = slot_file(f->dir, "gaps");
	g_assert_cmpuint(file_section_version(path, LF_WORLD_QUESTS_SAVE_SECTION), ==, 2);
	g_assert_cmpuint(file_section_version(path, LF_LIVING_SAVE_SECTION), ==, 2);
	/* the subsystems' sections are the members of the file's "sections" dictionary */
	{
		g_autoptr(GVariant) sections = NULL;

		sections = read_section(path, "sections");
		quests_state = g_variant_lookup_value(sections, LF_WORLD_QUESTS_SAVE_SECTION, G_VARIANT_TYPE_VARDICT);
		living_state = g_variant_lookup_value(sections, LF_LIVING_SAVE_SECTION, NULL);
		g_assert_nonnull(quests_state);
		g_assert_nonnull(living_state);
	}
	g_assert_true(g_variant_lookup(quests_state, "version", "u", &inner));
	g_assert_cmpuint(inner, ==, 2);
	g_assert_true(g_variant_lookup(quests_state, "mounts-pending", "^as", NULL));
	g_assert_cmpuint(g_variant_n_children(living_state), ==, 8);
	{
		g_autoptr(GVariant) damage = NULL;

		damage = g_variant_get_child_value(living_state, 7);
		g_assert_true(g_variant_is_of_type(damage, G_VARIANT_TYPE("a(saiut)")));
		g_assert_cmpuint(g_variant_n_children(damage), ==, 0);
	}

	/* --- damage and a wrecked town survive a load of the new layout --- */
	lf_living_clear(living);
	g_assert_true(lf_save_game_load(f->save, "gaps", &error));
	g_assert_no_error(error);
	g_assert_true(lf_living_is_town_plundered(living, "Beta"));
	g_assert_cmpuint(g_strv_length(mounts), ==, 1);

	/* --- a v1 living state of the wrong shape is refused --- */
	at = strstr(copy, "[('Beta', uint64 13000000000)])>");
	g_assert_nonnull(at);
	broken = g_strdup_printf("%.*s[('Beta', uint64 13000000000)], 0)>%s", (gint)(at - copy), copy,
	                         at + strlen("[('Beta', uint64 13000000000)])>"));
	{
		g_autofree gchar *target = NULL;

		target = slot_file(f->dir, "gaps-broken");
		g_assert_true(g_file_set_contents(target, broken, -1, NULL));
	}
	g_assert_false(lf_save_game_load(f->save, "gaps-broken", &error));
	g_assert_nonnull(error);
	g_test_message("refused: %s", error->message);
}

/*
 * test_v2_world_bosses_lockouts:
 * M19 (U19.3): the world-bosses section 1 -> 2.  tests/fixtures/saves/v2/
 * gorgon.yaml holds a version 1 section (one waiting boss killed twice):
 * it loads through the step with the boss as it was, nobody locked out
 * and no mount won, and the save writes version 2 with "lockouts" and
 * "mounts" empty.  A version 1 section that already holds "lockouts" (no
 * such save was ever written) is refused by the step and the load fails
 * as a whole, leaving the game as it was.
 */
static void
test_v2_world_bosses_lockouts(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfWorldBoss) boss = NULL;
	g_autofree gchar *copy = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *broken = NULL;
	LfWorldBosses *bosses;
	gchar *at;

	(void)data;
	start_game(f);
	copy = install_fixture(f->dir, 2, "gorgon", "gorgon");
	g_assert_true(lf_save_game_load(f->save, "gorgon", &error));
	g_assert_no_error(error);
	bosses = lf_world_bosses_get_for_session(f->session);
	g_assert_nonnull(bosses);
	boss = lf_world_bosses_get(bosses, 0);
	g_assert_nonnull(boss);
	g_assert_cmpuint(boss->defeats, ==, 2);
	g_assert_cmpuint(boss->cycle, ==, 2);
	g_assert_cmpstr(boss->name, ==, "Vorgath the Ashen");
	g_assert_cmpint(lf_world_bosses_get_lockout_until(bosses, 0), ==, 0);
	g_assert_false(lf_world_bosses_has_mount(bosses, 0));

	g_assert_true(lf_save_game_save(f->save, "gorgon", LF_SAVE_KIND_MANUAL, "Gorgon", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_save_game_get_section_version(f->save, LF_WORLD_BOSSES_SAVE_SECTION), ==, 2);
	path = slot_file(f->dir, "gorgon");
	{
		g_autoptr(GVariant) sections = NULL;
		g_autoptr(GVariant) state = NULL;
		g_autoptr(GVariant) lockouts = NULL;
		g_autoptr(GVariant) mounts = NULL;

		/* a feature's section is a member of the file's "sections" dictionary */
		sections = read_section(path, "sections");
		state = g_variant_lookup_value(sections, LF_WORLD_BOSSES_SAVE_SECTION, G_VARIANT_TYPE_VARDICT);
		g_assert_nonnull(state);
		lockouts = g_variant_lookup_value(state, "lockouts", G_VARIANT_TYPE("a(ssx)"));
		mounts = g_variant_lookup_value(state, "mounts", G_VARIANT_TYPE("ai"));
		g_assert_nonnull(lockouts);
		g_assert_nonnull(mounts);
		g_assert_cmpuint(g_variant_n_children(lockouts), ==, 0);
		g_assert_cmpuint(g_variant_n_children(mounts), ==, 0);
	}

	/* a version 1 section that names lockouts cannot be */
	at = strstr(copy, "'bosses': <[{'region'");
	g_assert_nonnull(at);
	broken = g_strdup_printf("%.*s'lockouts': <@a(ssx) []>, %s", (gint)(at - copy), copy, at);
	{
		g_autofree gchar *target = NULL;

		target = slot_file(f->dir, "gorgon-broken");
		g_assert_true(g_file_set_contents(target, broken, -1, NULL));
	}
	g_assert_false(lf_save_game_load(f->save, "gorgon-broken", &error));
	g_assert_nonnull(error);
	g_test_message("refused: %s", error->message);
}

/*
 * test_v2_sea_gaps:
 * The gaps unit (M15 .. M17): naval 1 -> 2.  tests/fixtures/saves/v2/
 * sea-gaps.yaml holds a version 1 naval section: infamous, a passage
 * interrupted on the cog of fleet id 3 bound for (110, 205).  Loading it
 * runs the step (the voyage's minutes left 0, no lost lane merchants)
 * and keeps the rest; the next save writes version 2 with both keys.  A
 * naval section that is no dictionary is refused by the step.
 */
static void
test_v2_sea_gaps(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) sections = NULL;
	g_autoptr(GVariant) naval_state = NULL;
	g_autoptr(GVariant) lost = NULL;
	g_autofree gchar *copy = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *broken = NULL;
	g_autofree gchar *target = NULL;
	LfNaval *naval;
	gint32 minutes;
	gint map_x;
	gint map_y;
	gchar *at;

	(void)data;
	start_game(f);
	naval = lf_naval_get_for_session(f->session);
	g_assert_nonnull(naval);
	copy = install_fixture(f->dir, 2, "sea-gaps", "sea-gaps");
	g_assert_true(lf_save_game_load(f->save, "sea-gaps", &error));
	g_assert_no_error(error);

	/* --- the version 1 state is kept --- */
	g_assert_true(lf_naval_is_infamous(naval));
	g_assert_cmpuint(lf_naval_get_passage(naval, &map_x, &map_y), ==, 3);
	g_assert_cmpint(map_x, ==, 110);
	g_assert_cmpint(map_y, ==, 205);

	/* --- the next save: version 2 with the new keys --- */
	g_assert_true(lf_save_game_save(f->save, "sea-gaps", LF_SAVE_KIND_MANUAL, "Sea gaps", &error));
	g_assert_no_error(error);
	path = slot_file(f->dir, "sea-gaps");
	g_assert_cmpuint(file_section_version(path, LF_NAVAL_SAVE_SECTION), ==, 2);
	sections = read_section(path, "sections");
	naval_state = g_variant_lookup_value(sections, LF_NAVAL_SAVE_SECTION, G_VARIANT_TYPE_VARDICT);
	g_assert_nonnull(naval_state);
	g_assert_true(g_variant_lookup(naval_state, "passage-minutes", "i", &minutes));
	g_assert_cmpint(minutes, ==, 0);
	lost = g_variant_lookup_value(naval_state, "lost", G_VARIANT_TYPE("as"));
	g_assert_nonnull(lost);
	g_assert_cmpuint(g_variant_n_children(lost), ==, 0);

	/* --- a naval section that is no dictionary is refused --- */
	at = strstr(copy, "'naval': <{");
	g_assert_nonnull(at);
	broken = g_strdup_printf("%.*s'naval': <'adrift'>, 'unused': <{%s", (gint)(at - copy), copy,
	                         at + strlen("'naval': <{"));
	target = slot_file(f->dir, "sea-gaps-broken");
	g_assert_true(g_file_set_contents(target, broken, -1, NULL));
	g_assert_false(lf_save_game_load(f->save, "sea-gaps-broken", &error));
	g_assert_nonnull(error);
	g_test_message("refused: %s", error->message);
}

/*
 * test_v2_steeds_health:
 * The gaps unit G2: steeds 3 -> 4.  tests/fixtures/saves/v2/steeds-gaps.yaml
 * holds a version 3 steeds section (a stabled horse, a parked wagon,
 * neither with health).  Loading it runs the step (every steed whole)
 * and keeps the rest; the next save writes version 4 with the health.
 * A steeds section whose steeds are no aa{sv} is refused by the step.
 */
static void
test_v2_steeds_health(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) sections = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) list = NULL;
	g_autoptr(LfSteed) horse = NULL;
	g_autoptr(LfSteed) wagon = NULL;
	g_autofree gchar *copy = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *broken = NULL;
	g_autofree gchar *target = NULL;
	LfSteeds *steeds;
	gdouble health;
	guint i;
	gchar *at;
	gchar *end;

	(void)data;
	start_game(f);
	steeds = lf_steeds_get_for_session(f->session);
	g_assert_nonnull(steeds);
	copy = install_fixture(f->dir, 2, "steeds-gaps", "steeds-gaps");
	g_assert_true(lf_save_game_load(f->save, "steeds-gaps", &error));
	g_assert_no_error(error);

	/* --- the version 3 state is kept, every steed whole --- */
	horse = lf_steeds_get(steeds, 1);
	wagon = lf_steeds_get(steeds, 2);
	g_assert_nonnull(horse);
	g_assert_nonnull(wagon);
	g_assert_cmpstr(horse->name, ==, "Brisk");
	g_assert_cmpint(horse->state, ==, LF_STEED_STATE_STABLED);
	g_assert_cmpfloat(horse->bond, ==, 40.0);
	g_assert_cmpfloat(horse->health, ==, 100.0);
	g_assert_cmpfloat(wagon->condition, ==, 75.0);
	g_assert_cmpfloat(wagon->health, ==, 100.0);

	/* --- the next save: version 5 with the health (and G10's rarity) --- */
	g_assert_true(lf_save_game_save(f->save, "steeds-gaps", LF_SAVE_KIND_MANUAL, "Steeds gaps", &error));
	g_assert_no_error(error);
	path = slot_file(f->dir, "steeds-gaps");
	g_assert_cmpuint(file_section_version(path, LF_STEEDS_SAVE_SECTION), ==, 5);
	sections = read_section(path, "sections");
	state = g_variant_lookup_value(sections, LF_STEEDS_SAVE_SECTION, G_VARIANT_TYPE_VARDICT);
	g_assert_nonnull(state);
	list = g_variant_lookup_value(state, "steeds", G_VARIANT_TYPE("aa{sv}"));
	g_assert_nonnull(list);
	g_assert_cmpuint(g_variant_n_children(list), ==, 2);
	for (i = 0; i < 2; i++) {
		g_autoptr(GVariant) one = g_variant_get_child_value(list, i);

		g_assert_true(g_variant_lookup(one, "health", "d", &health));
		g_assert_cmpfloat(health, ==, 100.0);
	}

	/* --- steeds that are no aa{sv} are refused --- */
	at = strstr(copy, "'steeds': <[{");
	g_assert_nonnull(at);
	end = strstr(at, "]>, 'cargo'");
	g_assert_nonnull(end);
	broken = g_strdup_printf("%.*s'steeds': <'a herd'>%s", (gint)(at - copy), copy, end + strlen("]>"));
	target = slot_file(f->dir, "steeds-gaps-broken");
	g_assert_true(g_file_set_contents(target, broken, -1, NULL));
	g_assert_false(lf_save_game_load(f->save, "steeds-gaps-broken", &error));
	g_assert_nonnull(error);
	g_test_message("refused: %s", error->message);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

#define ADD(path, func) \
	g_test_add(path, Fixture, NULL, fixture_setup, func, fixture_teardown)

	ADD("/save-migration/fixtures/every-version", test_every_fixture);
	ADD("/save-migration/v2/player-skills", test_v2_player_skills);
	ADD("/save-migration/v2/steeds-health", test_v2_steeds_health);
	ADD("/save-migration/v2/item-layout-3", test_v2_item_layout_3);
	ADD("/save-migration/v2/activities-item-layout-3", test_activities_item_layout_3);
	ADD("/save-migration/v1/five-step-jump", test_v1_jump);
	ADD("/save-migration/v2/partial-chain", test_v2_partial);
	ADD("/save-migration/carried-sections", test_carried_sections);
	ADD("/save-migration/atomic", test_atomic);
	ADD("/save-migration/newer-refused", test_newer_refused);
	ADD("/save-migration/register-refusals", test_register_refusals);
	ADD("/save-migration/builtin-table", test_builtin_table);
	ADD("/save-migration/upgrade/directory", test_upgrade_directory);
	ADD("/save-migration/upgrade/with-mods", test_upgrade_with_mods);
	ADD("/save-migration/upgrade/cli", test_upgrade_cli);
	ADD("/save-migration/describe", test_describe);
	ADD("/save-migration/script-sections", test_script_sections);
	ADD("/save-migration/v1/item-states", test_v1_item_states);
	ADD("/save-migration/steeds-cargo", test_steeds_cargo);
	ADD("/save-migration/v2/foe-states", test_v2_foe_states);
	ADD("/save-migration/v2/champion-clocks", test_v2_champion_clocks);
	ADD("/save-migration/v2/streamed-wild", test_v2_streamed_wild);
	ADD("/save-migration/v2/world-custom-dungeon", test_v2_world_custom_dungeon);
	ADD("/save-migration/v2/m13-gaps", test_v2_m13_gaps);
	ADD("/save-migration/v2/world-bosses-lockouts", test_v2_world_bosses_lockouts);
	ADD("/save-migration/v2/sea-gaps", test_v2_sea_gaps);
	ADD("/save-migration/v2/revenants-arc", test_v2_revenants_arc);
	ADD("/save-migration/v2/delves-resume", test_v2_delves_resume);
	ADD("/save-migration/v2/steeds-rarity", test_v2_steeds_rarity);
	ADD("/save-migration/v2/activities-games", test_v2_activities_games);
	ADD("/save-migration/v2/law-fence", test_v2_law_fence);

#undef ADD
	return g_test_run();
}
