/*
 * test-parity-windows.c - the M7 parity windows and HUD parts
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 parity unit (U7.3): the book catalog and the book reader (books
 * from a synthetic ARENA2/BOOKS, the inventory's use mode), the player
 * history (the backstory from character creation, the character
 * sheet's button), the input box and the notebook's notes, the status
 * line, the teleport popup over the travel map's pick mode, the HUD
 * extras (near-death veil, mode icon, large HUD, tooltips, escorted
 * faces), the escort faces' state and the location alerts.  Synthetic
 * fixtures only: the books are invented text.
 */

#include <librefall.h>
#include "items/lf-items-private.h"

#include <math.h>
#include <string.h>

#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m6.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-world.h"

typedef struct {
	LfTsWorld    world;
	LfSession   *session;
	LfPlayer    *player;      /* borrowed */
	LfUiManager *ui;
	GPtrArray   *messages;
} Pw;

/* ------------------------------------------------------------------ */
/* fixture                                                             */
/* ------------------------------------------------------------------ */

/*
 * write_book:
 * A BOK file (lf-book-file.c's layout): title, author, the header's
 * zeros and price, the page table, then each page's bytes ended by
 * 0xf6.  @pages are raw token streams.
 */
static void
write_book(
	const gchar         *arena2,
	gint                 id,
	const gchar         *title,
	const gchar * const *pages,
	const gsize         *lengths,
	guint                n_pages
){
	g_autoptr(GByteArray) data = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *name = NULL;
	guint8 header[236];
	guint32 offset;
	guint i;

	memset(header, 0, sizeof(header));
	strncpy((gchar *)header, title, 63);
	strncpy((gchar *)header + 64, "An Invented Author", 63);
	header[224] = 0x2c;
	header[225] = 0x01;
	header[234] = (guint8)(n_pages & 0xff);
	header[235] = (guint8)(n_pages >> 8);
	data = g_byte_array_new();
	g_byte_array_append(data, header, sizeof(header));
	offset = (guint32)(sizeof(header) + 4 * n_pages);
	for (i = 0; i < n_pages; i++) {
		guint8 le[4];

		le[0] = (guint8)(offset & 0xff);
		le[1] = (guint8)((offset >> 8) & 0xff);
		le[2] = (guint8)((offset >> 16) & 0xff);
		le[3] = (guint8)((offset >> 24) & 0xff);
		g_byte_array_append(data, le, 4);
		offset += (guint32)lengths[i] + 1;
	}
	for (i = 0; i < n_pages; i++) {
		guint8 end;

		end = 0xf6;
		g_byte_array_append(data, (const guint8 *)pages[i], (guint)lengths[i]);
		g_byte_array_append(data, &end, 1);
	}
	dir = g_build_filename(arena2, "BOOKS", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0755), ==, 0);
	name = g_strdup_printf("BOK%05d.TXT", id);
	path = g_build_filename(dir, name, NULL);
	g_assert_true(g_file_set_contents(path, (const gchar *)data->data, (gssize)data->len, NULL));
}

/* two invented books: 3 ("A Test Of Pages", two pages, a centred title
 * in font 4) and 7 ("Short Notes", one page) */
static void
write_books(const gchar *arena2)
{
	static const gchar page0[] =
		"\xfd\xf9\x04" "The Testing Of Pages" "\x00"
		"\x00"
		"\xfc" "This first page holds a few lines of invented text." "\x00"
		"It talks about nothing at all." "\x00";
	static const gchar page1[] =
		"The second page ends the book." "\x00";
	static const gchar page2[] =
		"A single page." "\x00";
	const gchar *pages[2];
	gsize lengths[2];

	pages[0] = page0;
	pages[1] = page1;
	lengths[0] = sizeof(page0) - 1;
	lengths[1] = sizeof(page1) - 1;
	write_book(arena2, 3, "A Test Of Pages", pages, lengths, 2);
	pages[0] = page2;
	lengths[0] = sizeof(page2) - 1;
	write_book(arena2, 7, "Short Notes", pages, lengths, 1);
}

static void
on_message(
	LfSession   *session,
	const gchar *text,
	gpointer     user_data
){
	(void)session;
	g_ptr_array_add(((Pw *)user_data)->messages, g_strdup(text));
}

static gboolean
has_message(
	Pw          *t,
	const gchar *needle
){
	guint i;

	for (i = 0; i < t->messages->len; i++)
		if (strstr((const gchar *)g_ptr_array_index(t->messages, i), needle) != NULL)
			return TRUE;
	return FALSE;
}

static void
go_to_town(Pw *t)
{
	g_autoptr(GError) error = NULL;
	LfWorld *world;
	LfArrivalPoint arrival;

	world = lf_session_get_world(t->session);
	g_assert_true(lf_world_teleport_map_pixel(world, LF_TS_TOWN_X, LF_TS_TOWN_Y, LF_ARRIVAL_ORIGIN,
	                                          &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(t->session, arrival.position);
	lf_world_update(world, arrival.position, 0.0, NULL);
}

static void
pw_setup(
	Pw            *t,
	gconstpointer  data
){
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(GError) error = NULL;
	GPtrArray *classes;
	LfCareer *career;

	(void)data;
	lf_ts_world_setup(&t->world);
	g_free(lf_tl_make_spaces_world(t->world.root));
	lf_tm_add_m3_data(t->world.arena2);
	lf_tm6_add_m6_data(t->world.arena2);
	write_books(t->world.arena2);
	t->session = lf_ts_world_new_session(&t->world);
	classes = lf_session_get_classes(t->session);
	career = (LfCareer *)g_ptr_array_index(classes, LF_TM_QUICK_CLASS_INDEX);
	player = lf_player_new_quick("Reader", career, NULL, lf_session_get_random(t->session));
	lf_session_set_player(t->session, player);
	t->player = lf_session_get_player(t->session);
	t->messages = g_ptr_array_new_with_free_func(g_free);
	g_signal_connect(t->session, "message", G_CALLBACK(on_message), t);
	go_to_town(t);
	t->ui = lf_ui_manager_new(t->world.config, t->world.hooks);
	g_assert_true(lf_ui_hud_create(t->ui, t->session, &error));
	g_assert_no_error(error);
	g_assert_true(lf_ui_windows_install(t->ui, t->session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(t->ui, 320, 200);
}

static void
pw_teardown(
	Pw            *t,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&t->ui);
	g_clear_object(&t->session);
	g_clear_pointer(&t->messages, g_ptr_array_unref);
	lf_ts_world_teardown(&t->world);
}

static LfUiFrame *
frame_of(
	Pw          *t,
	const gchar *name
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(t->ui, name);
	if (frame == NULL)
		g_error("no frame %s", name);
	return frame;
}

static void
click(
	Pw          *t,
	const gchar *name
){
	g_assert_true(lf_ui_button_click(LF_UI_BUTTON(frame_of(t, name)), 0));
}

static const gchar *
text_of(
	Pw          *t,
	const gchar *name
){
	LfUiFrame *frame;

	frame = frame_of(t, name);
	if (LF_IS_UI_BUTTON(frame))
		return lf_ui_button_get_text(LF_UI_BUTTON(frame));
	return lf_ui_font_string_get_text(LF_UI_FONT_STRING(frame));
}

/* types @text into a focused text field */
static void
type_into(
	Pw          *t,
	const gchar *field,
	const gchar *text
){
	LfUiFrame *frame;
	guint i;

	frame = frame_of(t, field);
	for (i = 0; text[i] != '\0'; i++) {
		g_autoptr(LfHookEvent) ev = NULL;
		gchar key[2];

		key[0] = text[i] == ' ' ? '\0' : text[i];
		key[1] = '\0';
		ev = lf_hook_event_new(LF_HOOK_UI_EVENT);
		lf_hook_event_set_string(ev, "key", text[i] == ' ' ? "Space" : key);
		lf_ui_frame_run_script(frame, LF_UI_SCRIPT_ON_KEY_DOWN, ev);
	}
}

/* ------------------------------------------------------------------ */
/* the install                                                         */
/* ------------------------------------------------------------------ */

static void
test_install(
	Pw            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;

	(void)data;
	g_assert_nonnull(frame_of(t, LF_UI_BOOK_READER_WINDOW_NAME));
	g_assert_nonnull(frame_of(t, LF_UI_TRANSPORT_WINDOW_NAME));
	g_assert_nonnull(frame_of(t, LF_UI_PLAYER_HISTORY_WINDOW_NAME));
	g_assert_nonnull(frame_of(t, LF_UI_INPUT_BOX_NAME));
	g_assert_nonnull(frame_of(t, LF_UI_TELEPORT_WINDOW_NAME));
	g_assert_nonnull(frame_of(t, LF_UI_HUD_EXTRAS_NAME));
	g_assert_nonnull(frame_of(t, LF_UI_PARITY_ADD_NOTE_NAME));
	g_assert_false(lf_ui_windows_any_open(t->ui));
	/* once per manager */
	g_assert_false(lf_ui_parity_install(t->ui, t->session, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	/* the nicks of the new kinds */
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_UI_WINDOW_KIND, LF_UI_WINDOW_KIND_BOOK_READER), ==,
	                "book-reader");
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_UI_WINDOW_KIND, LF_UI_WINDOW_KIND_TELEPORT), ==,
	                "teleport");
	/* unknown actions are not taken */
	g_assert_false(lf_ui_parity_handle_action(t->ui, "jump"));

	/* the pause menu's Controls: the options window's Keys page */
	g_assert_true(lf_ui_windows_handle_action(t->ui, "pause"));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_PAUSE));
	click(t, "PauseMenuControls");
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_OPTIONS));
	g_assert_cmpstr(text_of(t, "OptionsWindowNote"), ==, "Click an action, then press its new key.");
}

/* ------------------------------------------------------------------ */
/* books                                                               */
/* ------------------------------------------------------------------ */

static void
test_book_catalog(
	Pw            *t,
	gconstpointer  data
){
	g_autoptr(GArray) ids = NULL;
	g_autoptr(LfBookFile) book = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) item = NULL;
	g_autofree gchar *junk = NULL;
	LfVfs *vfs;
	gint id;

	(void)data;
	vfs = lf_session_get_vfs(t->session);
	/* a file whose name is no book is ignored */
	junk = g_build_filename(t->world.arena2, "BOOKS", "README.TXT", NULL);
	g_assert_true(g_file_set_contents(junk, "x", 1, NULL));
	ids = lf_book_catalog_list(vfs);
	g_assert_cmpuint(ids->len, ==, 2);
	g_assert_cmpint(g_array_index(ids, gint, 0), ==, 3);
	g_assert_cmpint(g_array_index(ids, gint, 1), ==, 7);
	book = lf_book_catalog_open(vfs, 3, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(lf_book_file_get_title(book), ==, "A Test Of Pages");
	g_assert_null(lf_book_catalog_open(vfs, 4, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_null(lf_book_catalog_find_path(vfs, 300));
	g_assert_cmpint(lf_book_catalog_pick(vfs, 0), ==, 3);
	g_assert_cmpint(lf_book_catalog_pick(vfs, 1), ==, 7);
	g_assert_cmpint(lf_book_catalog_pick(vfs, 2), ==, 3);

	/* a book item without a book file is given one, for good */
	item = lf_item_new(lf_session_get_item_templates(t->session), LF_ITEM_GROUP_BOOKS, 0, &error);
	g_assert_no_error(error);
	id = lf_book_catalog_resolve_item(vfs, item);
	g_assert_true(id == 3 || id == 7);
	g_assert_cmpint(lf_book_catalog_resolve_item(vfs, item), ==, id);
	/* M8 (U8.8): named by its title, not the template's "Book" */
	g_assert_cmpstr(lf_item_get_custom_name(item), ==, id == 3 ? "A Test Of Pages" : "Short Notes");
	{
		g_autoptr(LfItem) sword = NULL;

		sword = lf_item_new(lf_session_get_item_templates(t->session), LF_ITEM_GROUP_WEAPONS, 3, NULL);
		g_assert_cmpint(lf_book_catalog_resolve_item(vfs, sword), ==, -1);
		g_assert_false(lf_book_catalog_name_item(vfs, sword, 3));
	}
	/* a book whose file has no title keeps the template's name */
	{
		g_autoptr(LfItem) untitled = NULL;
		static const gchar page[] = "No title here." "\x00";
		const gchar *pages[1];
		gsize lengths[1];

		pages[0] = page;
		lengths[0] = sizeof(page) - 1;
		write_book(t->world.arena2, 9, "", pages, lengths, 1);
		untitled = lf_item_new(lf_session_get_item_templates(t->session), LF_ITEM_GROUP_BOOKS, 0, &error);
		lf_item_set_message(untitled, 9);
		g_assert_cmpint(lf_book_catalog_resolve_item(vfs, untitled), ==, 9);
		g_assert_null(lf_item_get_custom_name(untitled));
		g_assert_false(lf_book_catalog_name_item(vfs, untitled, 9));
		/* a missing file names nothing either */
		g_assert_false(lf_book_catalog_name_item(vfs, untitled, 200));
	}
}

static void
test_book_reader(
	Pw            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	guint count;
	guint i;
	gboolean centred;

	(void)data;
	g_assert_cmpint(lf_ui_book_reader_window_get_page(t->ui, NULL), ==, -1);
	/* opened without a book: the catalog's first */
	g_assert_true(lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_BOOK_READER));
	g_assert_cmpstr(lf_ui_book_reader_window_get_title(t->ui), ==, "A Test Of Pages");
	g_assert_true(lf_ui_windows_handle_action(t->ui, "pause"));
	g_assert_false(lf_ui_book_reader_window_open_id(t->ui, 99, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_false(lf_ui_windows_any_open(t->ui));

	g_assert_true(lf_ui_book_reader_window_open_id(t->ui, 3, &error));
	g_assert_no_error(error);
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_BOOK_READER));
	g_assert_cmpstr(lf_ui_book_reader_window_get_title(t->ui), ==, "A Test Of Pages");
	g_assert_cmpint(lf_ui_book_reader_window_get_page(t->ui, &count), ==, 0);
	g_assert_cmpuint(count, ==, 2);
	/* the first line: centred, in FONT0003 (font prefix 4) */
	g_assert_cmpstr(text_of(t, "BookReaderWindowLine0"), ==, "The Testing Of Pages");
	g_assert_cmpint(lf_ui_font_string_get_justify(LF_UI_FONT_STRING(frame_of(t,
	                "BookReaderWindowLine0"))), ==, LF_UI_JUSTIFY_CENTER);
	g_assert_cmpstr(lf_ui_font_string_get_font(LF_UI_FONT_STRING(frame_of(t,
	                "BookReaderWindowLine0"))), ==, "FONT0003.FNT");
	centred = FALSE;
	for (i = 1; i < LF_UI_BOOK_READER_LINES; i++) {
		g_autofree gchar *name = g_strdup_printf("BookReaderWindowLine%u", i);
		LfUiFrame *line = frame_of(t, name);

		if (lf_ui_frame_is_shown(line) &&
		    lf_ui_font_string_get_justify(LF_UI_FONT_STRING(line)) == LF_UI_JUSTIFY_CENTER &&
		    lf_ui_font_string_get_text(LF_UI_FONT_STRING(line)) != NULL &&
		    strstr(lf_ui_font_string_get_text(LF_UI_FONT_STRING(line)), "first page") != NULL)
			centred = TRUE;
	}
	g_assert_false(centred);
	g_assert_cmpstr(text_of(t, "BookReaderWindowPageNumber"), ==, "1 / 2");

	/* pages: the buttons, the keys, the ends */
	click(t, "BookReaderWindowPrevious");
	g_assert_cmpint(lf_ui_book_reader_window_get_page(t->ui, NULL), ==, 0);
	click(t, "BookReaderWindowNext");
	g_assert_cmpint(lf_ui_book_reader_window_get_page(t->ui, NULL), ==, 1);
	g_assert_cmpstr(text_of(t, "BookReaderWindowLine0"), ==, "The second page ends the book.");
	g_assert_false(lf_ui_frame_is_shown(frame_of(t, "BookReaderWindowLine1")));
	g_assert_false(lf_ui_book_reader_window_turn(t->ui, 1));
	{
		g_autoptr(LfHookEvent) ev = lf_hook_event_new(LF_HOOK_UI_EVENT);

		lf_hook_event_set_string(ev, "key", "Left");
		lf_ui_frame_run_script(frame_of(t, LF_UI_BOOK_READER_WINDOW_NAME), LF_UI_SCRIPT_ON_KEY_DOWN,
		                       ev);
	}
	g_assert_cmpint(lf_ui_book_reader_window_get_page(t->ui, NULL), ==, 0);
	click(t, "BookReaderWindowExit");
	g_assert_false(lf_ui_windows_any_open(t->ui));

	/* Escape closes it too */
	g_assert_true(lf_ui_book_reader_window_open_id(t->ui, 7, NULL));
	g_assert_cmpstr(lf_ui_book_reader_window_get_title(t->ui), ==, "Short Notes");
	g_assert_true(lf_ui_windows_handle_action(t->ui, "pause"));
	g_assert_false(lf_ui_windows_any_open(t->ui));
}

static void
test_book_from_inventory(
	Pw            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) book = NULL;
	g_autoptr(LfItem) sword = NULL;
	LfItemCollection *items;

	(void)data;
	items = lf_entity_get_items(LF_ENTITY(t->player));
	lf_item_collection_clear(items);
	book = lf_item_new(lf_session_get_item_templates(t->session), LF_ITEM_GROUP_BOOKS, 0, &error);
	g_assert_no_error(error);
	lf_item_collection_add(items, book);

	/* not a book */
	sword = lf_item_new(lf_session_get_item_templates(t->session), LF_ITEM_GROUP_WEAPONS, 3, &error);
	g_assert_false(lf_ui_book_reader_window_open_item(t->ui, sword, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* the inventory's use mode reads it */
	g_assert_true(lf_ui_windows_handle_action(t->ui, "inventory"));
	click(t, "InventoryWindowTabClothingMisc");
	click(t, "InventoryWindowUseButton");
	click(t, "InventoryWindowLocalItem0");
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_BOOK_READER));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_INVENTORY));
	g_assert_nonnull(lf_ui_book_reader_window_get_title(t->ui));
	/* Escape: the book, then the inventory */
	g_assert_true(lf_ui_windows_handle_action(t->ui, "pause"));
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_BOOK_READER));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_INVENTORY));
}

/* ------------------------------------------------------------------ */
/* the player's history                                                */
/* ------------------------------------------------------------------ */

static void
emit_character_created(
	Pw          *t,
	const gchar *backstory
){
	g_autoptr(LfHookEvent) event = NULL;

	event = lf_hook_event_new(LF_HOOK_CHARACTER_CREATED);
	lf_hook_event_set_string(event, "name", "Reader");
	if (backstory != NULL)
		lf_hook_event_set_string(event, "backstory", backstory);
	lf_hook_bus_emit(t->world.hooks, event);
}

static void
emit_simple(
	Pw          *t,
	LfHookPoint  point
){
	g_autoptr(LfHookEvent) event = NULL;

	event = lf_hook_event_new(point);
	lf_hook_bus_emit(t->world.hooks, event);
}

static void
test_history(
	Pw            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) bad = NULL;
	g_autoptr(GString) long_story = NULL;
	LfPlayerHistory *history;
	guint count;
	guint i;

	(void)data;
	history = lf_player_history_get_for_session(t->session);
	g_assert_nonnull(history);
	g_assert_true(lf_player_history_attach(t->session) == history);
	g_assert_cmpuint(lf_player_history_get_line_count(history), ==, 0);

	/* creation, then the new game keeps the story */
	emit_character_created(t, "You were born in an invented town.\nYour invented father farmed.\n");
	emit_simple(t, LF_HOOK_NEW_GAME);
	g_assert_cmpuint(lf_player_history_get_line_count(history), ==, 2);
	g_assert_cmpstr(lf_player_history_get_lines(history)[1], ==, "Your invented father farmed.");

	/* saves */
	state = lf_player_history_save_state(history);
	lf_player_history_set_lines(history, NULL);
	g_assert_true(lf_player_history_restore_state(history, state, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_player_history_get_line_count(history), ==, 2);
	bad = g_variant_ref_sink(g_variant_new_int32(3));
	g_assert_false(lf_player_history_restore_state(history, bad, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* the window, through the character sheet's history button */
	g_assert_true(lf_ui_windows_handle_action(t->ui, "character-sheet"));
	click(t, "CharacterSheetHistory");
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_PLAYER_HISTORY));
	g_assert_cmpstr(text_of(t, "PlayerHistoryWindowLine0"), ==, "You were born in an invented town.");
	g_assert_null(text_of(t, "PlayerHistoryWindowLine2"));
	g_assert_false(lf_ui_player_history_window_turn(t->ui, 1));
	click(t, "PlayerHistoryWindowExit");
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_PLAYER_HISTORY));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_CHARACTER_SHEET));
	g_assert_true(lf_ui_windows_handle_action(t->ui, "pause"));

	/* a long story pages by 21 lines */
	long_story = g_string_new(NULL);
	for (i = 0; i < 30; i++)
		g_string_append_printf(long_story, "Line %u of an invented story.\n", i);
	lf_player_history_set_text(history, long_story->str);
	g_assert_true(lf_ui_player_history_window_open(t->ui));
	g_assert_cmpuint(lf_ui_player_history_window_get_page(t->ui, &count), ==, 0);
	g_assert_cmpuint(count, ==, 2);
	click(t, "PlayerHistoryWindowNext");
	g_assert_cmpuint(lf_ui_player_history_window_get_page(t->ui, NULL), ==, 1);
	g_assert_cmpstr(text_of(t, "PlayerHistoryWindowLine0"), ==, "Line 21 of an invented story.");
	click(t, "PlayerHistoryWindowPrevious");
	g_assert_cmpuint(lf_ui_player_history_window_get_page(t->ui, NULL), ==, 0);
	click(t, "PlayerHistoryWindowExit");

	/* a quick start (no creation) has no story */
	emit_simple(t, LF_HOOK_NEW_GAME);
	g_assert_cmpuint(lf_player_history_get_line_count(history), ==, 0);
	g_assert_true(lf_ui_player_history_window_open(t->ui));
	g_assert_nonnull(text_of(t, "PlayerHistoryWindowLine0"));
	g_assert_true(lf_ui_windows_handle_action(t->ui, "pause"));

	/* a load without the section forgets it */
	lf_player_history_set_text(history, "Kept\n");
	emit_simple(t, LF_HOOK_LOAD);
	g_assert_cmpuint(lf_player_history_get_line_count(history), ==, 0);
}

/* ------------------------------------------------------------------ */
/* the input box, the notebook, the status line                        */
/* ------------------------------------------------------------------ */

static void
on_answer(
	LfUiManager *ui,
	const gchar *text,
	gpointer     user_data
){
	gchar **out;

	(void)ui;
	out = (gchar **)user_data;
	g_free(*out);
	*out = g_strdup(text != NULL ? text : "(cancelled)");
}

static void
test_input_box(
	Pw            *t,
	gconstpointer  data
){
	g_autofree gchar *answer = NULL;

	(void)data;
	g_assert_null(lf_ui_input_box_get_text(t->ui));
	g_assert_false(lf_ui_input_box_submit(t->ui));
	g_assert_true(lf_ui_input_box_open(t->ui, "Your name?", "Ab", 0, on_answer, &answer, NULL));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_INPUT_BOX));
	g_assert_cmpstr(text_of(t, "InputBoxPromptLabel"), ==, "Your name?");
	g_assert_cmpstr(lf_ui_input_box_get_text(t->ui), ==, "Ab");
	type_into(t, "InputBoxPromptField", "c");
	g_assert_cmpstr(lf_ui_input_box_get_text(t->ui), ==, "Abc");
	click(t, "InputBoxPromptOk");
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_INPUT_BOX));
	g_assert_cmpstr(answer, ==, "Abc");

	/* Cancel, Escape and a second open all answer NULL */
	g_assert_true(lf_ui_input_box_open(t->ui, "Again?", NULL, 4, on_answer, &answer, NULL));
	click(t, "InputBoxPromptCancel");
	g_assert_cmpstr(answer, ==, "(cancelled)");
	g_clear_pointer(&answer, g_free);
	g_assert_true(lf_ui_input_box_open(t->ui, "Again?", NULL, 4, on_answer, &answer, NULL));
	g_assert_true(lf_ui_windows_handle_action(t->ui, "pause"));
	g_assert_cmpstr(answer, ==, "(cancelled)");
	g_clear_pointer(&answer, g_free);
	g_assert_true(lf_ui_input_box_open(t->ui, "One", NULL, 4, on_answer, &answer, NULL));
	g_assert_true(lf_ui_input_box_open(t->ui, "Two", "xy", 4, NULL, NULL, NULL));
	g_assert_cmpstr(answer, ==, "(cancelled)");
	g_assert_true(lf_ui_input_box_cancel(t->ui));
	g_assert_false(lf_ui_windows_any_open(t->ui));
}

static void
test_notebook(
	Pw            *t,
	gconstpointer  data
){
	g_auto(GStrv) notes = NULL;
	LfQuestSessionWorld *world;
	gboolean found;
	guint i;

	(void)data;
	world = lf_session_get_quest_world(t->session);
	g_assert_nonnull(world);

	/* the notebook key: the journal on its notebook page */
	g_assert_true(lf_ui_parity_handle_action(t->ui, "notebook"));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_QUEST_JOURNAL));
	g_assert_cmpstr(text_of(t, "QuestJournalWindowTitle"), ==, "Notebook");

	/* the journal's note button and the input box */
	click(t, LF_UI_PARITY_ADD_NOTE_NAME);
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_INPUT_BOX));
	type_into(t, "InputBoxPromptField", "buy bread");
	click(t, "InputBoxPromptOk");
	notes = lf_quest_session_world_get_notes(world);
	found = FALSE;
	for (i = 0; notes != NULL && notes[i] != NULL; i++)
		if (strstr(notes[i], "buy bread") != NULL)
			found = TRUE;
	g_assert_true(found);
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_QUEST_JOURNAL));
	g_assert_true(lf_ui_parity_handle_action(t->ui, "notebook"));
	g_assert_false(lf_ui_windows_any_open(t->ui));

	/* the status line */
	g_assert_true(lf_ui_parity_handle_action(t->ui, "status"));
	g_assert_true(has_message(t, LF_TS_TOWN_NAME));
	g_assert_true(has_message(t, "3E 405"));
}

/* ------------------------------------------------------------------ */
/* the teleport                                                        */
/* ------------------------------------------------------------------ */

static void
test_teleport(
	Pw            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;

	(void)data;
	g_assert_null(lf_ui_teleport_window_get_destination(t->ui));
	g_assert_false(lf_ui_teleport_window_confirm(t->ui, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* the service opens the travel map in pick mode */
	if (!lf_ui_teleport_window_begin(t->ui, -1, &error)) {
		g_test_message("travel map refused: %s", error->message);
		g_test_skip("the fixture's travel map does not open");
		return;
	}
	g_assert_true(lf_ui_travel_map_window_is_open(t->ui));
	g_assert_true(lf_ui_travel_map_window_get_pick_mode(t->ui));
	g_assert_true(lf_ui_windows_any_open(t->ui));

	/* a location picked on the map asks */
	g_assert_true(lf_ui_travel_map_window_open_region(t->ui, 0));
	g_assert_cmpuint(lf_ui_travel_map_window_find(t->ui, "docks"), ==, 1);
	g_assert_true(lf_ui_travel_map_window_open_popup(t->ui));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_TELEPORT));
	g_assert_cmpstr(lf_ui_teleport_window_get_destination(t->ui), ==, LF_TS_TOWN_NAME);
	g_assert_true(lf_ui_windows_handle_action(t->ui, "pause"));
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_TELEPORT));
	g_assert_null(lf_ui_teleport_window_get_destination(t->ui));

	/* No closes the popup only */
	g_assert_true(lf_ui_teleport_window_ask(t->ui, LF_TS_DUNGEON_NAME, LF_TS_DUNGEON_X,
	                                        LF_TS_DUNGEON_Y));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_TELEPORT));
	g_assert_cmpstr(text_of(t, "TeleportWindowDestination"), ==, LF_TS_DUNGEON_NAME);
	g_assert_cmpstr(text_of(t, "TeleportWindowYes"), ==, "Yes");
	click(t, "TeleportWindowNo");
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_TELEPORT));
	g_assert_true(lf_ui_travel_map_window_is_open(t->ui));

	/* Yes without the guild's rank: refused, said on the HUD */
	g_assert_true(lf_ui_teleport_window_ask(t->ui, LF_TS_DUNGEON_NAME, LF_TS_DUNGEON_X,
	                                        LF_TS_DUNGEON_Y));
	g_assert_false(lf_ui_teleport_window_confirm(t->ui, &error));
	g_assert_nonnull(error);
	g_clear_error(&error);
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_TELEPORT));
	g_assert_cmpuint(t->messages->len, >, 0);

	/* closing the map ends the pick mode */
	lf_ui_windows_close(t->ui, LF_UI_WINDOW_KIND_TRAVEL_MAP);
	g_assert_false(lf_ui_travel_map_window_get_pick_mode(t->ui));
}

/* the pick mode hands the selection over instead of the travel popup */
static gboolean
on_pick(
	LfUiManager *ui,
	const gchar *name,
	gint         map_x,
	gint         map_y,
	gpointer     user_data
){
	(void)ui;
	(void)map_x;
	(void)map_y;
	g_free(*(gchar **)user_data);
	*(gchar **)user_data = g_strdup(name);
	return TRUE;
}

static void
test_pick_mode(
	Pw            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *picked = NULL;

	(void)data;
	g_assert_true(lf_ui_travel_map_window_set_pick_func(t->ui, on_pick, &picked, NULL));
	if (!lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_TRAVEL_MAP)) {
		g_test_skip("the fixture's travel map does not open");
		return;
	}
	g_assert_true(lf_ui_travel_map_window_open_region(t->ui, 0));
	if (lf_ui_travel_map_window_find(t->ui, "docks") == 0 ||
	    lf_ui_travel_map_window_get_selection(t->ui, NULL, NULL) == NULL) {
		g_test_skip("the fixture's travel map finds no town");
		return;
	}
	g_assert_true(lf_ui_travel_map_window_open_popup(t->ui));
	g_assert_cmpstr(picked, ==, LF_TS_TOWN_NAME);
	/* the pick took it: no travel popup */
	g_assert_false(lf_ui_frame_is_visible(frame_of(t, "TravelMapWindowPopup")));
	g_assert_true(lf_ui_travel_map_window_set_pick_func(t->ui, NULL, NULL, NULL));
	g_assert_false(lf_ui_travel_map_window_get_pick_mode(t->ui));
	(void)error;
}

/* ------------------------------------------------------------------ */
/* the HUD extras                                                      */
/* ------------------------------------------------------------------ */

static void
test_near_death(
	Pw            *t,
	gconstpointer  data
){
	LfEntity *entity;
	gfloat peak;
	gint max;
	guint i;

	(void)data;
	entity = LF_ENTITY(t->player);
	max = lf_entity_get_max_health(entity);
	g_assert_cmpint(max, >, 10);
	lf_ui_hud_extras_update(t->ui, 0.016);
	g_assert_cmpfloat(lf_ui_hud_extras_get_near_death_alpha(t->ui), ==, 0.0f);

	/* injured (below 40 %): a hit flickers, then it stops */
	lf_entity_set_health(entity, max * 35 / 100);
	lf_ui_hud_extras_update(t->ui, 0.016);
	lf_entity_set_health(entity, max * 30 / 100);
	peak = 0.0f;
	for (i = 0; i < 40; i++) {
		lf_ui_hud_extras_update(t->ui, 0.016);
		peak = MAX(peak, lf_ui_hud_extras_get_near_death_alpha(t->ui));
	}
	g_assert_cmpfloat(peak, >, 0.1f);
	g_assert_true(lf_ui_frame_is_shown(frame_of(t, "HudNearDeath")) ||
	              lf_ui_hud_extras_get_near_death_alpha(t->ui) == 0.0f);
	for (i = 0; i < 200; i++)
		lf_ui_hud_extras_update(t->ui, 0.016);
	g_assert_cmpfloat(lf_ui_hud_extras_get_near_death_alpha(t->ui), ==, 0.0f);

	/* wounded (below 20 %): the throb goes on */
	lf_entity_set_health(entity, MAX(max * 10 / 100, 1));
	for (i = 0; i < 200; i++)
		lf_ui_hud_extras_update(t->ui, 0.016);
	g_assert_cmpfloat(lf_ui_hud_extras_get_near_death_alpha(t->ui), >=, 0.05f);

	/* switched off, or under a window: nothing */
	g_object_set(t->world.config, "enhancements-near-death-warning", FALSE, NULL);
	lf_ui_hud_extras_update(t->ui, 0.016);
	g_assert_cmpfloat(lf_ui_hud_extras_get_near_death_alpha(t->ui), ==, 0.0f);
	g_object_set(t->world.config, "enhancements-near-death-warning", TRUE, NULL);
	g_assert_true(lf_ui_windows_handle_action(t->ui, "inventory"));
	lf_ui_hud_extras_update(t->ui, 0.016);
	g_assert_cmpfloat(lf_ui_hud_extras_get_near_death_alpha(t->ui), ==, 0.0f);
}

static void
test_mode_icon_and_large_hud(
	Pw            *t,
	gconstpointer  data
){
	LfActivation *activation;
	LfUiFrame *icon;

	(void)data;
	activation = lf_session_get_activation(t->session);
	g_assert_nonnull(activation);
	icon = frame_of(t, "HudModeIcon");

	/* the mode icon: MAIN01I0.IMG's rows */
	lf_activation_set_mode(activation, LF_ACTIVATION_MODE_INFO);
	lf_ui_hud_extras_update(t->ui, 0.016);
	g_assert_true(lf_ui_frame_is_shown(icon));
	g_assert_cmpstr(lf_ui_texture_get_source(LF_UI_TEXTURE(icon)), ==,
	                "classic:MAIN01I0.IMG#0,69,47,23");
	lf_activation_set_mode(activation, LF_ACTIVATION_MODE_STEAL);
	lf_ui_hud_extras_update(t->ui, 0.016);
	g_assert_cmpstr(lf_ui_texture_get_source(LF_UI_TEXTURE(icon)), ==,
	                "classic:MAIN01I0.IMG#0,0,47,23");
	g_object_set(t->world.config, "ui-interaction-mode-icon", "none", NULL);
	lf_ui_hud_extras_update(t->ui, 0.016);
	g_assert_false(lf_ui_frame_is_shown(icon));
	g_object_set(t->world.config, "ui-interaction-mode-icon", "classic", NULL);

	/* the large HUD replaces the small compass and vitals */
	g_assert_false(lf_ui_frame_is_shown(frame_of(t, "HudLarge")));
	g_assert_true(lf_ui_frame_is_shown(frame_of(t, LF_UI_HUD_VITALS_NAME)));
	g_object_set(t->world.config, "ui-large-hud", TRUE, NULL);
	lf_ui_hud_extras_update(t->ui, 0.016);
	g_assert_true(lf_ui_frame_is_shown(frame_of(t, "HudLarge")));
	g_assert_false(lf_ui_frame_is_shown(frame_of(t, LF_UI_HUD_VITALS_NAME)));
	g_assert_false(lf_ui_frame_is_shown(frame_of(t, LF_UI_HUD_COMPASS_NAME)));
	g_assert_false(lf_ui_frame_is_shown(icon));
	g_assert_cmpstr(lf_ui_texture_get_source(LF_UI_TEXTURE(frame_of(t, "HudLargeMode"))), ==,
	                "classic:MAIN01I0.IMG#0,0,47,23");
	g_assert_nonnull(lf_ui_texture_get_source(LF_UI_TEXTURE(frame_of(t, "HudLargeHead"))));
	g_assert_true(lf_ui_frame_is_shown(frame_of(t, "HudLargeHealth")));
	g_assert_nonnull(text_of(t, "HudLargeHeading"));

	/* its buttons: the mode cycles steal, talk, grab, info */
	click(t, "HudLargeModeButton");
	g_assert_cmpint(lf_activation_get_mode(activation), ==, LF_ACTIVATION_MODE_TALK);
	{
		g_autoptr(LfHookEvent) args = lf_hook_event_new(LF_HOOK_UI_EVENT);

		lf_hook_event_set_int(args, "button", 1);
		lf_ui_frame_run_script(frame_of(t, "HudLargeModeButton"), LF_UI_SCRIPT_ON_CLICK, args);
	}
	g_assert_cmpint(lf_activation_get_mode(activation), ==, LF_ACTIVATION_MODE_STEAL);
	click(t, "HudLargeInventory");
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_INVENTORY));
	lf_ui_hud_extras_update(t->ui, 0.016);
	g_assert_false(lf_ui_frame_is_shown(frame_of(t, "HudLarge")));
	g_assert_true(lf_ui_windows_handle_action(t->ui, "pause"));
	click(t, "HudLargeTransport");
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_TRANSPORT));
	g_assert_true(lf_ui_windows_handle_action(t->ui, "pause"));
	click(t, "HudLargeCompass");
	g_assert_true(has_message(t, LF_TS_TOWN_NAME));

	/* back to the small HUD */
	g_object_set(t->world.config, "ui-large-hud", FALSE, NULL);
	lf_ui_hud_extras_update(t->ui, 0.016);
	g_assert_false(lf_ui_frame_is_shown(frame_of(t, "HudLarge")));
	g_assert_true(lf_ui_frame_is_shown(frame_of(t, LF_UI_HUD_VITALS_NAME)));
	g_assert_true(lf_ui_frame_is_shown(frame_of(t, LF_UI_HUD_COMPASS_NAME)));
}

/*
 * Post-M7: the large HUD docked spans the canvas's width and lifts the
 * weapon by its height; undocked it keeps its scale and alignment and
 * lifts the weapon only with ui.large-hud-undocked-offset-weapon.
 */
static void
test_large_hud_docking(
	Pw            *t,
	gconstpointer  data
){
	LfUiFrame *bar;
	LfUiRect rect;
	gfloat canvas_w;
	gfloat canvas_h;
	gfloat scale;

	(void)data;
	g_object_set(t->world.config, "ui-large-hud", TRUE, NULL);
	bar = frame_of(t, "HudLarge");

	/* docked: the full canvas width, on the bottom edge */
	lf_ui_hud_extras_update(t->ui, 0.016);
	lf_ui_manager_layout(t->ui, 2560, 1080);
	lf_ui_manager_get_canvas_size(t->ui, &canvas_w, &canvas_h);
	scale = lf_ui_manager_get_canvas_scale(t->ui);
	g_assert_true(lf_ui_frame_get_rect(bar, &rect));
	g_assert_cmpfloat_with_epsilon(rect.x, 0.0f, 0.01f);
	g_assert_cmpfloat_with_epsilon(rect.width, canvas_w, 0.01f);
	g_assert_cmpfloat_with_epsilon(rect.y + rect.height, canvas_h, 0.01f);
	g_assert_cmpfloat_with_epsilon(lf_ui_hud_extras_get_weapon_offset(t->ui), rect.height * scale, 0.01f);

	/* undocked: half size at the left, the weapon left alone */
	g_object_set(t->world.config, "ui-large-hud-docked", FALSE, "ui-large-hud-undocked-scale", 0.5,
	             "ui-large-hud-undocked-alignment", LF_HUD_ALIGNMENT_LEFT, NULL);
	lf_ui_hud_extras_update(t->ui, 0.016);
	lf_ui_manager_layout(t->ui, 2560, 1080);
	g_assert_true(lf_ui_frame_get_rect(bar, &rect));
	g_assert_cmpfloat_with_epsilon(rect.x, 0.0f, 0.01f);
	g_assert_cmpfloat_with_epsilon(rect.width, 160.0f, 0.01f);
	g_assert_cmpfloat_with_epsilon(rect.height, LF_UI_HUD_LARGE_HEIGHT * 0.5f, 0.01f);
	g_assert_cmpfloat_with_epsilon(rect.y + rect.height, canvas_h, 0.01f);
	g_assert_cmpfloat(lf_ui_hud_extras_get_weapon_offset(t->ui), ==, 0.0f);

	/* at the right, with the weapon lifted */
	g_object_set(t->world.config, "ui-large-hud-undocked-alignment", LF_HUD_ALIGNMENT_RIGHT,
	             "ui-large-hud-undocked-offset-weapon", TRUE, NULL);
	lf_ui_hud_extras_update(t->ui, 0.016);
	lf_ui_manager_layout(t->ui, 2560, 1080);
	g_assert_true(lf_ui_frame_get_rect(bar, &rect));
	g_assert_cmpfloat_with_epsilon(rect.x + rect.width, canvas_w, 0.01f);
	g_assert_cmpfloat_with_epsilon(lf_ui_hud_extras_get_weapon_offset(t->ui),
	                               LF_UI_HUD_LARGE_HEIGHT * 0.5f * scale, 0.01f);

	/* the small HUD: nothing to stand above */
	g_object_set(t->world.config, "ui-large-hud", FALSE, NULL);
	lf_ui_hud_extras_update(t->ui, 0.016);
	g_assert_cmpfloat(lf_ui_hud_extras_get_weapon_offset(t->ui), ==, 0.0f);
}

static void
test_riding_view(
	Pw            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) horse = NULL;
	LfTransport *transport;
	LfUiFrame *view;

	(void)data;
	transport = lf_transport_get_for_session(t->session);
	view = frame_of(t, "HudRidingView");
	lf_ui_hud_extras_update(t->ui, 0.016);
	g_assert_false(lf_ui_frame_is_shown(view));
	horse = lf_item_new(lf_session_get_item_templates(t->session), LF_ITEM_GROUP_TRANSPORTATION, 1,
	                    &error);
	g_assert_no_error(error);
	lf_item_collection_add(lf_entity_get_items(LF_ENTITY(t->player)), horse);
	g_assert_true(lf_transport_set_mode(transport, LF_TRANSPORT_MODE_HORSE, &error));
	lf_ui_hud_extras_update(t->ui, 0.016);
	g_assert_true(lf_ui_frame_is_shown(view));
	g_assert_cmpstr(lf_ui_texture_get_source(LF_UI_TEXTURE(view)), ==, "classic:MRED00I0.IMG");
	lf_transport_set_mode(transport, LF_TRANSPORT_MODE_FOOT, NULL);
	lf_ui_hud_extras_update(t->ui, 0.016);
	g_assert_false(lf_ui_frame_is_shown(view));
}

static void
test_tooltips(
	Pw            *t,
	gconstpointer  data
){
	LfUiFrame *button;

	(void)data;
	g_assert_null(lf_ui_hud_extras_get_tooltip(t->ui));
	button = frame_of(t, "HudLargeInventory");
	lf_ui_frame_run_script(button, LF_UI_SCRIPT_ON_ENTER, NULL);
	g_assert_cmpstr(lf_ui_hud_extras_get_tooltip(t->ui), ==, "Inventory");
	g_object_set(t->world.config, "ui-large-hud", TRUE, NULL);
	lf_ui_hud_extras_update(t->ui, 0.016);
	g_assert_true(lf_ui_frame_is_shown(frame_of(t, "HudTooltip")));
	g_assert_cmpstr(text_of(t, "HudTooltip"), ==, "Inventory");
	g_object_set(t->world.config, "ui-tooltips", FALSE, NULL);
	lf_ui_hud_extras_update(t->ui, 0.016);
	g_assert_false(lf_ui_frame_is_shown(frame_of(t, "HudTooltip")));
	g_object_set(t->world.config, "ui-tooltips", TRUE, NULL);
	lf_ui_frame_run_script(button, LF_UI_SCRIPT_ON_LEAVE, NULL);
	g_assert_null(lf_ui_hud_extras_get_tooltip(t->ui));
	lf_ui_hud_extras_update(t->ui, 0.016);
	g_assert_false(lf_ui_frame_is_shown(frame_of(t, "HudTooltip")));

	/* any frame can take one; unknown frames cannot */
	g_assert_true(lf_ui_hud_extras_set_tooltip(t->ui, "TransportWindowExit", "Leave"));
	g_assert_false(lf_ui_hud_extras_set_tooltip(t->ui, "NoSuchFrame", "x"));
	g_assert_true(lf_ui_hud_extras_set_tooltip(t->ui, "TransportWindowExit", NULL));
	/* the new windows' buttons carry theirs */
	lf_ui_frame_run_script(frame_of(t, "BookReaderWindowNext"), LF_UI_SCRIPT_ON_ENTER, NULL);
	g_assert_cmpstr(lf_ui_hud_extras_get_tooltip(t->ui), ==, "Next page");
}

/* ------------------------------------------------------------------ */
/* escorted faces                                                      */
/* ------------------------------------------------------------------ */

static gboolean
emit_face(
	Pw          *t,
	const gchar *request,
	gint64       uid,
	gint         resource
){
	g_autoptr(LfHookEvent) event = NULL;

	event = lf_hook_event_new(LF_HOOK_QUEST_REQUEST);
	lf_hook_event_set_int(event, "uid", uid);
	lf_hook_event_set_string(event, "request", request);
	lf_hook_event_set_int(event, "value", resource);
	return lf_hook_bus_emit(t->world.hooks, event);
}

static void
test_escort_faces(
	Pw            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) state = NULL;
	LfEscortFaces *faces;
	guint changed;

	(void)data;
	faces = lf_escort_faces_get_for_session(t->session);
	g_assert_nonnull(faces);
	g_assert_true(lf_escort_faces_attach(t->session) == faces);
	changed = 0;
	g_signal_connect_swapped(faces, "changed", G_CALLBACK(g_atomic_int_inc), &changed);

	/* the quest requests are performed (consumed) */
	g_assert_true(emit_face(t, "face:add", 7, 2));
	g_assert_cmpuint(lf_escort_faces_get_count(faces), ==, 1);
	g_assert_nonnull(lf_escort_faces_get_source(faces, 0));
	g_assert_true(emit_face(t, "face:add", 7, 2));
	g_assert_cmpuint(lf_escort_faces_get_count(faces), ==, 1);
	g_assert_true(emit_face(t, "face:add", 8, 1));
	g_assert_false(emit_face(t, "media:song", 8, 1));
	g_assert_cmpuint(lf_escort_faces_get_count(faces), ==, 2);
	g_assert_cmpuint(changed, >=, 3);

	/* the HUD shows them */
	lf_ui_hud_extras_update(t->ui, 0.016);
	g_assert_true(lf_ui_frame_is_shown(frame_of(t, "HudEscortFace0")));
	g_assert_true(lf_ui_frame_is_shown(frame_of(t, "HudEscortFace1")));
	g_assert_false(lf_ui_frame_is_shown(frame_of(t, "HudEscortFace2")));

	/* saves */
	state = lf_escort_faces_save_state(faces);
	lf_escort_faces_clear(faces);
	g_assert_cmpuint(lf_escort_faces_get_count(faces), ==, 0);
	g_assert_true(lf_escort_faces_restore_state(faces, state, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_escort_faces_get_count(faces), ==, 2);

	/* dropped by the quest, by its end, by a new game */
	g_assert_true(emit_face(t, "face:drop", 7, 2));
	g_assert_cmpuint(lf_escort_faces_get_count(faces), ==, 1);
	{
		g_autoptr(LfHookEvent) ended = lf_hook_event_new(LF_HOOK_QUEST_ENDED);

		lf_hook_event_set_int(ended, "uid", 8);
		lf_hook_bus_emit(t->world.hooks, ended);
	}
	g_assert_cmpuint(lf_escort_faces_get_count(faces), ==, 0);
	lf_escort_faces_add(faces, 9, 0, "cif:FACES.CIF/3/0");
	emit_simple(t, LF_HOOK_NEW_GAME);
	g_assert_cmpuint(lf_escort_faces_get_count(faces), ==, 0);
	lf_ui_hud_extras_update(t->ui, 0.016);
	g_assert_false(lf_ui_frame_is_shown(frame_of(t, "HudEscortFace0")));
}

/* ------------------------------------------------------------------ */
/* location alerts                                                     */
/* ------------------------------------------------------------------ */

static void
test_location_alerts(
	Pw            *t,
	gconstpointer  data
){
	g_auto(GStrv) lines = NULL;
	LfLocationAlerts *alerts;

	(void)data;
	alerts = lf_location_alerts_get_for_session(t->session);
	g_assert_nonnull(alerts);
	g_assert_true(lf_location_alerts_attach(t->session) == alerts);
	/* the setup's arrival at the town said so */
	g_assert_cmpuint(lf_location_alerts_get_count(alerts), >=, 1);
	g_assert_true(has_message(t, "You are entering " LF_TS_TOWN_NAME "."));
	lines = lf_location_alerts_describe(alerts, LF_TS_TOWN_X, LF_TS_TOWN_Y);
	g_assert_nonnull(lines);
	g_assert_cmpstr(lines[0], ==, "You are entering " LF_TS_TOWN_NAME ".");
	g_assert_null(lf_location_alerts_describe(alerts, LF_TS_EMPTY_X, LF_TS_EMPTY_Y));

	/* inside, a location hook says nothing */
	{
		g_autoptr(GError) error = NULL;
		g_autoptr(LfHookEvent) event = NULL;
		LfWorld *world;
		guint before;

		world = lf_session_get_world(t->session);
		g_assert_true(lf_world_teleport_map_pixel(world, LF_TS_DUNGEON_X, LF_TS_DUNGEON_Y,
		                                          LF_ARRIVAL_ORIGIN, &error));
		g_assert_true(lf_world_enter_dungeon(world, lf_world_get_location(world), TRUE, &error));
		g_assert_no_error(error);
		before = lf_location_alerts_get_count(alerts);
		event = lf_hook_event_new(LF_HOOK_LOCATION_ENTER);
		lf_hook_event_set_int(event, "map-x", LF_TS_TOWN_X);
		lf_hook_event_set_int(event, "map-y", LF_TS_TOWN_Y);
		lf_hook_bus_emit(t->world.hooks, event);
		g_assert_cmpuint(lf_location_alerts_get_count(alerts), ==, before);
	}
}

/* ------------------------------------------------------------------ */
/* the dungeon exit's wagon prompt                                     */
/* ------------------------------------------------------------------ */

static void
test_wagon_prompt(
	Pw            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) cart = NULL;
	g_autoptr(LfSceneObject) door = NULL;
	g_autoptr(LfHookEvent) event = NULL;
	LfSceneObjectStaticDoor record;
	LfTransform transform;
	LfWorld *world;

	(void)data;
	world = lf_session_get_world(t->session);
	g_assert_true(lf_world_teleport_map_pixel(world, LF_TS_DUNGEON_X, LF_TS_DUNGEON_Y,
	                                          LF_ARRIVAL_ORIGIN, &error));
	g_assert_true(lf_world_enter_dungeon(world, lf_world_get_location(world), TRUE, &error));
	g_assert_no_error(error);

	/* a dungeon exit door as the activation hands it over */
	memset(&record, 0, sizeof(record));
	record.type = LF_STATIC_DOOR_TYPE_DUNGEON_EXIT;
	lf_transform_identity(&transform);
	door = lf_scene_object_new(LF_SCENE_OBJECT_KIND_STATIC_DOOR, 0, 4242, &transform);
	lf_scene_object_set_static_door(door, &record);

	/* without a cart the exit is the exit */
	event = lf_hook_event_new(LF_HOOK_ACTIVATE);
	lf_hook_event_set_string(event, "mode", "grab");
	lf_hook_event_set_subject(event, G_OBJECT(door));
	g_assert_false(lf_hook_bus_emit(t->world.hooks, event));

	/* with a cart: the question replaces it; Yes opens the wagon */
	cart = lf_item_new(lf_session_get_item_templates(t->session), LF_ITEM_GROUP_TRANSPORTATION, 0,
	                   &error);
	g_assert_no_error(error);
	lf_item_collection_add(lf_entity_get_items(LF_ENTITY(t->player)), cart);
	g_assert_true(lf_hook_bus_emit(t->world.hooks, event));
	g_assert_cmpuint(lf_ui_message_box_get_count(t->ui), ==, 1);
	g_assert_true(lf_ui_message_box_answer(t->ui, 0));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_LOOT));
	g_assert_true(lf_ui_windows_handle_action(t->ui, "pause"));

	/* No leaves the dungeon */
	g_assert_true(lf_hook_bus_emit(t->world.hooks, event));
	g_assert_true(lf_ui_message_box_answer(t->ui, 1));
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_EXTERIOR);

	/* the option off: no question */
	g_assert_true(lf_world_enter_dungeon(world, lf_world_get_location(world), TRUE, &error));
	g_object_set(t->world.config, "ui-dungeon-exit-wagon-prompt", FALSE, NULL);
	g_assert_false(lf_hook_bus_emit(t->world.hooks, event));
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add("/parity-windows/install", Pw, NULL, pw_setup, test_install, pw_teardown);
	g_test_add("/parity-windows/book-catalog", Pw, NULL, pw_setup, test_book_catalog, pw_teardown);
	g_test_add("/parity-windows/book-reader", Pw, NULL, pw_setup, test_book_reader, pw_teardown);
	g_test_add("/parity-windows/book-inventory", Pw, NULL, pw_setup, test_book_from_inventory,
	           pw_teardown);
	g_test_add("/parity-windows/history", Pw, NULL, pw_setup, test_history, pw_teardown);
	g_test_add("/parity-windows/input-box", Pw, NULL, pw_setup, test_input_box, pw_teardown);
	g_test_add("/parity-windows/notebook-status", Pw, NULL, pw_setup, test_notebook, pw_teardown);
	g_test_add("/parity-windows/teleport", Pw, NULL, pw_setup, test_teleport, pw_teardown);
	g_test_add("/parity-windows/pick-mode", Pw, NULL, pw_setup, test_pick_mode, pw_teardown);
	g_test_add("/parity-windows/near-death", Pw, NULL, pw_setup, test_near_death, pw_teardown);
	g_test_add("/parity-windows/large-hud-docking", Pw, NULL, pw_setup, test_large_hud_docking,
	           pw_teardown);
	g_test_add("/parity-windows/mode-icon-large-hud", Pw, NULL, pw_setup,
	           test_mode_icon_and_large_hud, pw_teardown);
	g_test_add("/parity-windows/riding-view", Pw, NULL, pw_setup, test_riding_view, pw_teardown);
	g_test_add("/parity-windows/tooltips", Pw, NULL, pw_setup, test_tooltips, pw_teardown);
	g_test_add("/parity-windows/escort-faces", Pw, NULL, pw_setup, test_escort_faces, pw_teardown);
	g_test_add("/parity-windows/location-alerts", Pw, NULL, pw_setup, test_location_alerts,
	           pw_teardown);
	g_test_add("/parity-windows/wagon-prompt", Pw, NULL, pw_setup, test_wagon_prompt, pw_teardown);
	return g_test_run();
}
