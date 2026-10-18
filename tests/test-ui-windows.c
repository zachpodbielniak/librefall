/*
 * test-ui-windows.c - the built-in M3 windows (U3.7)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: a full LfSession on the synthetic world of lf-test-session
 * (plus the synthetic M3 data), an LfUiManager without a GPU.  Layouts
 * are checked on the 320x200 canvas a manager uses without a skin and
 * with the classic and modern skins loaded from synthetic fonts and art;
 * interactions go through the manager's pointer and key routing and
 * lf_ui_button_click().  Behaviour of the other M3 units the windows
 * use (items, equipping, saving) is asserted with the real code.  The
 * lf.ui script API and lf.test.screenshot run against an LfGame made
 * for the session (no window: lf_game_run() is never called).
 */

#include <librefall.h>
#include <libregnum.h>
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-writer.h"

#include <math.h>
#include <string.h>

#define FNT_DATA_START (4 + LF_FNT_GLYPH_COUNT * 4)

/* ------------------------------------------------------------------ */
/* a skin that records draw calls (no GPU)                             */
/* ------------------------------------------------------------------ */

#define TEST_TYPE_SKIN (test_skin_get_type())
G_DECLARE_FINAL_TYPE(TestSkin, test_skin, TEST, SKIN, GObject)

struct _TestSkin {
	GObject    parent_instance;
	GPtrArray *calls;   /* "texture SRC", "text TEXT", "fill" */
	guint      begins;
	guint      ends;
};

static void test_skin_iface_init(LfUiSkinInterface *iface);

G_DEFINE_TYPE_WITH_CODE(TestSkin, test_skin, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_UI_SKIN, test_skin_iface_init))

static void
test_skin_begin(
	LfUiSkin *skin,
	gint      w,
	gint      h
){
	(void)w;
	(void)h;
	TEST_SKIN(skin)->begins++;
}

static void
test_skin_end(LfUiSkin *skin)
{
	TEST_SKIN(skin)->ends++;
}

static void
test_skin_draw_texture(
	LfUiSkin       *skin,
	const gchar    *source,
	const LfUiRect *rect,
	const gfloat   *tint
){
	(void)rect;
	(void)tint;
	g_ptr_array_add(TEST_SKIN(skin)->calls, g_strdup_printf("texture %s", source));
}

static void
test_skin_draw_text(
	LfUiSkin       *skin,
	const gchar    *font,
	const gchar    *text,
	const LfUiRect *rect,
	LfUiJustify     justify,
	const gfloat   *color
){
	(void)font;
	(void)rect;
	(void)justify;
	(void)color;
	g_ptr_array_add(TEST_SKIN(skin)->calls, g_strdup_printf("text %s", text));
}

/* 6 units per byte, 8 high */
static gboolean
test_skin_measure_text(
	LfUiSkin    *skin,
	const gchar *font,
	const gchar *text,
	gfloat      *w,
	gfloat      *h
){
	(void)skin;
	(void)font;
	*w = 6.0f * (gfloat)strlen(text);
	*h = 8.0f;
	return TRUE;
}

static void
test_skin_draw_fill(
	LfUiSkin       *skin,
	const LfUiRect *rect,
	const gfloat   *color
){
	(void)rect;
	(void)color;
	g_ptr_array_add(TEST_SKIN(skin)->calls, g_strdup("fill"));
}

static void
test_skin_iface_init(LfUiSkinInterface *iface)
{
	iface->begin = test_skin_begin;
	iface->end = test_skin_end;
	iface->draw_texture = test_skin_draw_texture;
	iface->draw_text = test_skin_draw_text;
	iface->measure_text = test_skin_measure_text;
	iface->draw_fill = test_skin_draw_fill;
}

static void
test_skin_finalize(GObject *object)
{
	g_ptr_array_unref(TEST_SKIN(object)->calls);
	G_OBJECT_CLASS(test_skin_parent_class)->finalize(object);
}

static void
test_skin_class_init(TestSkinClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = test_skin_finalize;
}

static void
test_skin_init(TestSkin *self)
{
	self->calls = g_ptr_array_new_with_free_func(g_free);
}

typedef struct {
	LfTsWorld    world;
	gchar       *saves;
	LfSession   *session;
	LfUiManager *ui;
	GPtrArray   *events;   /* "EVENT field" strings */
} Win;

/* ------------------------------------------------------------------ */
/* fixture                                                             */
/* ------------------------------------------------------------------ */

static void
write_file(
	const gchar *dir,
	const gchar *name,
	GBytes      *bytes
){
	g_autofree gchar *path = NULL;
	g_autoptr(GError) error = NULL;

	path = g_build_filename(dir, name, NULL);
	g_assert_true(g_file_set_contents(path, (const gchar *)g_bytes_get_data(bytes, NULL),
	                                  (gssize)g_bytes_get_size(bytes), &error));
	g_assert_no_error(error);
}

/* a headered IMG of @w x @h drawn at offset (@x, @y), pixels 1, 2, ... */
static GBytes *
build_img(
	gint16 x,
	gint16 y,
	gint16 w,
	gint16 h
){
	GByteArray *b;
	gint i;

	b = g_byte_array_new();
	lf_tw_img_header(b, x, y, w, h, 0, (guint16)(w * h));
	for (i = 0; i < w * h; i++)
		lf_tw_u8(b, (guint8)(1 + i % 250));
	return g_byte_array_free_to_bytes(b);
}

/* fixed cell 6x7, every glyph 3 wide (test-ui.c's font) */
static GBytes *
build_fnt(void)
{
	GByteArray *b;
	guint i;

	b = g_byte_array_new();
	lf_tw_u16(b, 6);
	lf_tw_u16(b, 7);
	for (i = 0; i < LF_FNT_GLYPH_COUNT; i++) {
		lf_tw_u16(b, (guint16)(FNT_DATA_START + i * LF_FNT_GLYPH_DATA_LENGTH));
		lf_tw_u16(b, 3);
	}
	for (i = 0; i < LF_FNT_GLYPH_COUNT; i++)
		lf_tw_zeros(b, LF_FNT_GLYPH_DATA_LENGTH);
	return g_byte_array_free_to_bytes(b);
}

/* the window art the tests read offsets and sizes from */
static void
write_art(const gchar *arena2)
{
	g_autoptr(GBytes) fnt = NULL;
	g_autoptr(GBytes) body = NULL;
	g_autoptr(GBytes) clothed = NULL;
	g_autoptr(GBytes) face = NULL;
	g_autoptr(GBytes) options = NULL;

	fnt = build_fnt();
	write_file(arena2, "FONT0003.FNT", fnt);
	/* bodies drawn at (230, 20) in PaperDollRenderer's space: doll (30, 12) */
	body = build_img(230, 20, 30, 60);
	write_file(arena2, "BODY00I0.IMG", body);
	clothed = build_img(230, 20, 30, 60);
	write_file(arena2, "BODY00I1.IMG", clothed);
	/* the head CIF's first record at (240, 14): doll (40, 6), 10x12 */
	face = build_img(240, 14, 10, 12);
	write_file(arena2, "FACE00I0.CIF", face);
	options = build_img(0, 0, 148, 82);
	write_file(arena2, "OPTN00I0.IMG", options);
}

static void
on_event(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	Win *t;
	const gchar *event;
	const gchar *window;

	(void)frame;
	(void)slot;
	t = (Win *)user_data;
	event = lf_hook_event_get_string(args, "event");
	window = lf_hook_event_get_string(args, "window");
	g_ptr_array_add(t->events, g_strdup_printf("%s %s", event, window != NULL ? window : "-"));
}

static void
win_setup(
	Win           *t,
	gconstpointer  data
){
	static const gchar *const events[] = {
		"WINDOW_OPENED", "WINDOW_CLOSED", "PLAYER_DEAD", "INVENTORY_CHANGED", "LOOT_OPENED"
	};
	g_autoptr(GError) error = NULL;
	LfUiFrame *listener;
	guint i;

	(void)data;
	lf_ts_world_setup(&t->world);
	lf_tm_add_m3_data(t->world.arena2);
	write_art(t->world.arena2);
	t->saves = g_build_filename(t->world.root, "saves", NULL);
	g_object_set(t->world.config, "saves-dir", t->saves, NULL);
	t->session = lf_ts_world_new_session(&t->world);
	t->ui = lf_ui_manager_new(t->world.config, t->world.hooks);
	t->events = g_ptr_array_new_with_free_func(g_free);

	g_assert_true(lf_ui_windows_install(t->ui, t->session, &error));
	g_assert_no_error(error);

	listener = lf_ui_manager_create_frame(t->ui, "Frame", "TestListener", NULL, NULL, &error);
	g_assert_no_error(error);
	lf_ui_frame_set_script(listener, LF_UI_SCRIPT_ON_EVENT, on_event, t, NULL);
	for (i = 0; i < G_N_ELEMENTS(events); i++)
		lf_ui_frame_register_event(listener, events[i]);
	lf_ui_manager_layout(t->ui, 320, 200);
}

static void
win_teardown(
	Win           *t,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&t->ui);
	g_clear_object(&t->session);
	g_ptr_array_unref(t->events);
	g_free(t->saves);
	lf_ts_world_teardown(&t->world);
}

/* ------------------------------------------------------------------ */
/* helpers                                                             */
/* ------------------------------------------------------------------ */

static LfUiFrame *
frame_of(
	Win         *t,
	const gchar *name
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(t->ui, name);
	if (frame == NULL)
		g_error("no frame %s", name);
	return frame;
}

static void
assert_rect(
	Win         *t,
	const gchar *name,
	gfloat       x,
	gfloat       y,
	gfloat       w,
	gfloat       h
){
	LfUiRect rect;

	lf_ui_manager_layout(t->ui, 320, 200);
	g_assert_true(lf_ui_frame_get_rect(frame_of(t, name), &rect));
	if (fabsf(rect.x - x) > 0.01f || fabsf(rect.y - y) > 0.01f ||
	    fabsf(rect.width - w) > 0.01f || fabsf(rect.height - h) > 0.01f)
		g_error("%s: %g,%g %gx%g, expected %g,%g %gx%g", name, (gdouble)rect.x,
		        (gdouble)rect.y, (gdouble)rect.width, (gdouble)rect.height, (gdouble)x,
		        (gdouble)y, (gdouble)w, (gdouble)h);
}

static void
click(
	Win         *t,
	const gchar *name
){
	LfUiFrame *frame;

	frame = frame_of(t, name);
	g_assert_true(LF_IS_UI_BUTTON(frame));
	g_assert_true(lf_ui_frame_is_visible(frame));
	g_assert_true(lf_ui_button_click(LF_UI_BUTTON(frame), 0));
}

/* a pointer click at virtual coordinates (scale 1 without a skin) */
static void
click_at(
	Win    *t,
	gfloat  x,
	gfloat  y
){
	lf_ui_manager_layout(t->ui, 320, 200);
	lf_ui_manager_pointer_move(t->ui, x, y);
	g_assert_true(lf_ui_manager_pointer_button(t->ui, 0, TRUE, x, y));
	g_assert_true(lf_ui_manager_pointer_button(t->ui, 0, FALSE, x, y));
}

static const gchar *
text_of(
	Win         *t,
	const gchar *name
){
	return lf_ui_font_string_get_text(LF_UI_FONT_STRING(frame_of(t, name)));
}

static const gchar *
source_of(
	Win         *t,
	const gchar *name
){
	return lf_ui_texture_get_source(LF_UI_TEXTURE(frame_of(t, name)));
}

static gboolean
logged(
	Win         *t,
	const gchar *entry
){
	guint i;

	for (i = 0; i < t->events->len; i++)
		if (g_strcmp0((const gchar *)g_ptr_array_index(t->events, i), entry) == 0)
			return TRUE;
	return FALSE;
}

static void
new_game(Win *t)
{
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;

	options = lf_new_game_options_new_from_config(t->world.config);
	g_assert_true(lf_new_game_start(t->session, options, &error));
	g_assert_no_error(error);
}

static LfPlayer *
player_of(Win *t)
{
	LfPlayer *player;

	player = lf_session_get_player(t->session);
	g_assert_nonnull(player);
	return player;
}

/*
 * make_item:
 * A weapon through U3.4's items, or NULL while its constructors and
 * collections are contract stubs (or FALL.EXE is not readable yet).
 */
static LfItem *
make_item(
	Win *t,
	gint group_index
){
	LfItemTemplateTable *templates;
	LfItem *item;

	templates = lf_session_get_item_templates(t->session);
	if (templates == NULL)
		return NULL;
	item = lf_item_new_weapon(templates, group_index, 0, NULL);
	return item;
}

/* ------------------------------------------------------------------ */
/* install, open, close                                                */
/* ------------------------------------------------------------------ */

static void
test_install(
	Win           *t,
	gconstpointer  data
){
	static const gchar *const roots[] = {
		LF_UI_INVENTORY_WINDOW_NAME, LF_UI_LOOT_WINDOW_NAME, LF_UI_PAUSE_MENU_NAME,
		LF_UI_SAVE_WINDOW_NAME, LF_UI_DEATH_SCREEN_NAME
	};
	g_autoptr(GError) error = NULL;
	g_autoptr(LfUiManager) other = NULL;
	guint i;

	(void)data;
	for (i = 0; i < G_N_ELEMENTS(roots); i++) {
		LfUiFrame *root;

		root = frame_of(t, roots[i]);
		g_assert_false(lf_ui_frame_is_shown(root));
		g_assert_cmpint(lf_ui_frame_get_strata(root), ==, LF_UI_STRATA_FULLSCREEN);
		g_assert_true(lf_ui_frame_get_mouse_enabled(root));
	}
	g_assert_false(lf_ui_windows_any_open(t->ui));

	/* a second install is refused */
	g_assert_false(lf_ui_windows_install(t->ui, t->session, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);

	/* a create of an existing window is refused */
	g_assert_null(lf_ui_pause_menu_create(t->ui, t->session, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);

	/* a foreign frame holding a window name blocks the install untouched */
	other = lf_ui_manager_new(t->world.config, t->world.hooks);
	g_assert_nonnull(lf_ui_manager_create_frame(other, "Frame", LF_UI_PAUSE_MENU_NAME, NULL,
	                                            NULL, &error));
	g_assert_no_error(error);
	g_assert_false(lf_ui_windows_install(other, t->session, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);
	g_assert_null(lf_ui_manager_get_frame(other, LF_UI_INVENTORY_WINDOW_NAME));
	g_assert_nonnull(lf_ui_manager_get_frame(other, LF_UI_PAUSE_MENU_NAME));

	/* a manager without the windows answers FALSE everywhere */
	g_clear_object(&other);
	other = lf_ui_manager_new(t->world.config, t->world.hooks);
	g_assert_false(lf_ui_windows_open(other, LF_UI_WINDOW_KIND_PAUSE));
	g_assert_false(lf_ui_windows_any_open(other));
	g_assert_false(lf_ui_windows_handle_action(other, "pause"));
	g_assert_false(lf_ui_windows_close(other, LF_UI_WINDOW_KIND_PAUSE));
}

static void
test_open_close(
	Win           *t,
	gconstpointer  data
){
	g_autoptr(LfContainer) container = NULL;
	gfloat position[3] = { 0.0f, 0.0f, 0.0f };

	(void)data;
	g_assert_true(lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_INVENTORY));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_INVENTORY));
	g_assert_true(lf_ui_windows_any_open(t->ui));
	g_assert_true(lf_ui_frame_is_visible(frame_of(t, LF_UI_INVENTORY_WINDOW_NAME)));
	g_assert_true(logged(t, "WINDOW_OPENED inventory"));

	/* the loot window only opens with a container */
	g_assert_false(lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_LOOT));

	/* windows stack: the newest is above */
	g_assert_true(lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_PAUSE));
	g_assert_cmpint(lf_ui_frame_get_level(frame_of(t, LF_UI_PAUSE_MENU_NAME)), >,
	                lf_ui_frame_get_level(frame_of(t, LF_UI_INVENTORY_WINDOW_NAME)));

	g_assert_true(lf_ui_windows_close(t->ui, LF_UI_WINDOW_KIND_INVENTORY));
	g_assert_false(lf_ui_windows_close(t->ui, LF_UI_WINDOW_KIND_INVENTORY));
	g_assert_true(logged(t, "WINDOW_CLOSED inventory"));
	g_assert_true(lf_ui_windows_close(t->ui, LF_UI_WINDOW_KIND_PAUSE));
	g_assert_false(lf_ui_windows_any_open(t->ui));

	/* save and load share a frame tree: one replaces the other */
	g_assert_true(lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_SAVE));
	g_assert_cmpstr(text_of(t, "SaveLoadWindowPrompt"), ==, "Save Game");
	g_assert_true(lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_LOAD));
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_SAVE));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_LOAD));
	g_assert_cmpstr(text_of(t, "SaveLoadWindowPrompt"), ==, "Load Game");
	g_assert_true(logged(t, "WINDOW_CLOSED save"));
	g_assert_true(lf_ui_windows_close(t->ui, LF_UI_WINDOW_KIND_LOAD));

	/* a window hidden behind the windows' back counts as closed */
	g_assert_true(lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_PAUSE));
	lf_ui_frame_hide(frame_of(t, LF_UI_PAUSE_MENU_NAME));
	g_assert_false(lf_ui_windows_any_open(t->ui));

	/* the session's container-opened signal opens the loot window */
	container = lf_container_new(LF_CONTAINER_KIND_CORPSE, 42, position);
	lf_container_set_name(container, "Test Corpse");
	lf_session_open_container(t->session, container);
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_LOOT));
	g_assert_true(logged(t, "LOOT_OPENED -"));
	g_assert_true(logged(t, "WINDOW_OPENED loot"));

	/* the inventory replaces the loot window */
	g_assert_true(lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_INVENTORY));
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_LOOT));
	g_assert_true(logged(t, "WINDOW_CLOSED loot"));
}

static void
test_routing(
	Win           *t,
	gconstpointer  data
){
	(void)data;
	/* Escape with nothing open: the pause menu; again: closed */
	g_assert_true(lf_ui_windows_handle_action(t->ui, "pause"));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_PAUSE));
	g_assert_true(lf_ui_windows_handle_action(t->ui, "pause"));
	g_assert_false(lf_ui_windows_any_open(t->ui));

	/* the inventory key toggles, closing whatever else is open */
	g_assert_true(lf_ui_windows_handle_action(t->ui, "pause"));
	g_assert_true(lf_ui_windows_handle_action(t->ui, "inventory"));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_INVENTORY));
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_PAUSE));
	g_assert_true(lf_ui_windows_handle_action(t->ui, "inventory"));
	g_assert_false(lf_ui_windows_any_open(t->ui));

	/* other actions are the game's */
	g_assert_false(lf_ui_windows_handle_action(t->ui, "jump"));

	/* Escape closes the topmost window only */
	lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_INVENTORY);
	lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_PAUSE);
	g_assert_true(lf_ui_windows_handle_action(t->ui, "pause"));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_INVENTORY));
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_PAUSE));

	/* an info box closes before its window */
	click(t, "InventoryWindowGoldButton");
	g_assert_true(lf_ui_frame_is_shown(frame_of(t, "InventoryWindowInfoBox")));
	g_assert_true(lf_ui_windows_handle_action(t->ui, "pause"));
	g_assert_false(lf_ui_frame_is_shown(frame_of(t, "InventoryWindowInfoBox")));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_INVENTORY));
	g_assert_true(lf_ui_windows_handle_action(t->ui, "pause"));
	g_assert_false(lf_ui_windows_any_open(t->ui));
}

/* ------------------------------------------------------------------ */
/* layouts                                                             */
/* ------------------------------------------------------------------ */

static void
test_inventory_layout(
	Win           *t,
	gconstpointer  data
){
	(void)data;
	lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_INVENTORY);

	/* the native panel and DFU's rectangles */
	assert_rect(t, "InventoryWindowPanel", 0, 0, 320, 200);
	assert_rect(t, "InventoryWindowTabWeaponsArmor", 0, 0, 92, 10);
	assert_rect(t, "InventoryWindowTabIngredients", 255, 0, 65, 10);
	assert_rect(t, "InventoryWindowEquipButton", 226, 58, 31, 14);
	assert_rect(t, "InventoryWindowExitButton", 222, 178, 39, 22);
	assert_rect(t, "InventoryWindowPaperDoll", 49, 13, 110, 184);
	assert_rect(t, "InventoryWindowLocalScrollDown", 163, 48 + 136, 9, 16);
	assert_rect(t, "InventoryWindowLocalItem0", 172, 48, 50, 38);
	assert_rect(t, "InventoryWindowLocalItem3", 172, 48 + 114, 50, 38);
	assert_rect(t, "InventoryWindowRemoteItem1", 270, 48 + 38, 50, 38);
	assert_rect(t, "InventoryWindowAccessory0", 1, 11, 21, 20);
	assert_rect(t, "InventoryWindowAccessory11", 24, 11 + 31 * 5, 21, 20);
	assert_rect(t, "InventoryWindowRemoteIcon", 263, 12, 55, 34);

	/* the art: INVE00I0 under everything, the selected tab and mode on INVE01I0 */
	g_assert_cmpstr(source_of(t, "InventoryWindowBackground"), ==, "classic:INVE00I0.IMG");
	g_assert_cmpstr(source_of(t, "InventoryWindowDollBackground"), ==,
	                "classic:SCBG00I0.IMG#8,7,110,184");
	g_assert_cmpstr(source_of(t, "InventoryWindowLocalIconArt"), ==, "cif:INVE16I0.CIF/9/0");
	g_assert_cmpstr(source_of(t, "InventoryWindowRemoteIconArt"), ==, "cif:INVE16I0.CIF/2/0");
	g_assert_cmpstr(source_of(t, "InventoryWindowLocalScrollUpArrow"), ==,
	                "classic:INVE07I0.IMG#0,0,9,16");
	g_assert_cmpstr(source_of(t, "InventoryWindowLocalScrollDownArrow"), ==,
	                "classic:INVE07I0.IMG#0,136,9,16");

	/* the same layout serves the loot window */
	{
		g_autoptr(LfContainer) container = NULL;
		gfloat position[3] = { 0.0f, 0.0f, 0.0f };

		container = lf_container_new(LF_CONTAINER_KIND_RANDOM_TREASURE, 7, position);
		g_assert_true(lf_ui_windows_open_loot(t->ui, container));
		assert_rect(t, "LootWindowRemoteItem0", 270, 48, 50, 38);
		assert_rect(t, "LootWindowPaperDoll", 49, 13, 110, 184);
		/* a treasure pile with a billboard shows it as its icon */
		g_assert_cmpstr(source_of(t, "LootWindowRemoteIconArt"), ==, "cif:INVE16I0.CIF/5/0");
		lf_container_set_texture(container, 216, 3);
		lf_ui_windows_close(t->ui, LF_UI_WINDOW_KIND_LOOT);
		g_assert_true(lf_ui_windows_open_loot(t->ui, container));
		g_assert_cmpstr(source_of(t, "LootWindowRemoteIconArt"), ==, "texture:216/3/0");
	}
}

/* the texture sources a recording skin saw in one draw of the UI */
static gboolean
drawn(
	Win         *t,
	TestSkin    *skin,
	const gchar *source
){
	g_autofree gchar *call = NULL;
	guint i;

	g_ptr_array_set_size(skin->calls, 0);
	lf_ui_manager_layout(t->ui, 320, 200);
	lf_ui_manager_draw(t->ui, 320, 200);
	call = g_strdup_printf("texture %s", source);
	for (i = 0; i < skin->calls->len; i++)
		if (g_strcmp0((const gchar *)g_ptr_array_index(skin->calls, i), call) == 0)
			return TRUE;
	return FALSE;
}

/*
 * test_tabs_modes:
 * The selected tab and action mode draw INVE01I0's cut-out of their
 * rectangle over INVE00I0; the others draw nothing of their own.
 */
static void
test_tabs_modes(
	Win           *t,
	gconstpointer  data
){
	g_autoptr(TestSkin) skin = NULL;

	(void)data;
	skin = (TestSkin *)g_object_new(TEST_TYPE_SKIN, NULL);
	lf_ui_manager_set_skin(t->ui, LF_UI_SKIN(skin));
	lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_INVENTORY);

	/* DFU defaults: weapons and armor, equip */
	g_assert_true(drawn(t, skin, "classic:INVE00I0.IMG"));
	g_assert_true(drawn(t, skin, "classic:INVE01I0.IMG#0,0,92,10"));
	g_assert_true(drawn(t, skin, "classic:INVE01I0.IMG#226,58,31,14"));
	g_assert_false(drawn(t, skin, "classic:INVE01I0.IMG#163,0,91,10"));

	click(t, "InventoryWindowTabClothingMisc");
	click(t, "InventoryWindowInfoButton");
	g_assert_true(drawn(t, skin, "classic:INVE01I0.IMG#163,0,91,10"));
	g_assert_false(drawn(t, skin, "classic:INVE01I0.IMG#0,0,92,10"));
	g_assert_true(drawn(t, skin, "classic:INVE01I0.IMG#226,36,31,14"));
	g_assert_false(drawn(t, skin, "classic:INVE01I0.IMG#226,58,31,14"));

	/* the ingredients tab through the pointer */
	click_at(t, 300, 5);
	g_assert_true(drawn(t, skin, "classic:INVE01I0.IMG#255,0,65,10"));
	click(t, "InventoryWindowRemoveButton");
	g_assert_true(drawn(t, skin, "classic:INVE01I0.IMG#226,80,31,14"));

	/* reopening starts over at DFU's defaults */
	lf_ui_windows_close(t->ui, LF_UI_WINDOW_KIND_INVENTORY);
	lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_INVENTORY);
	g_assert_true(drawn(t, skin, "classic:INVE01I0.IMG#0,0,92,10"));
	g_assert_true(drawn(t, skin, "classic:INVE01I0.IMG#226,58,31,14"));

	/* closed windows draw nothing */
	lf_ui_windows_close(t->ui, LF_UI_WINDOW_KIND_INVENTORY);
	g_assert_false(drawn(t, skin, "classic:INVE00I0.IMG"));

	/* every window draws through the skin */
	lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_PAUSE);
	g_assert_true(drawn(t, skin, "classic:OPTN00I0.IMG"));
	lf_ui_windows_close(t->ui, LF_UI_WINDOW_KIND_PAUSE);
	lf_ui_manager_set_skin(t->ui, NULL);
}

static void
test_pause_layout_and_buttons(
	Win           *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	gdouble volume;
	gboolean bobbing;
	gint code;

	(void)data;
	g_assert_true(lf_ui_hud_create(t->ui, t->session, &error));
	g_assert_no_error(error);
	lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_PAUSE);

	/* the options art centred 40 pixels down, buttons over it */
	assert_rect(t, "PauseMenuOptions", 85, 40, 150, 80);
	assert_rect(t, "PauseMenuSave", 85 + 4, 44, 45, 16);
	assert_rect(t, "PauseMenuContinue", 85 + 76, 100, 70, 17);
	g_assert_cmpstr(source_of(t, "PauseMenuBackground"), ==, "classic:OPTN00I0.IMG");

	/* the sound bar: a click a quarter in sets the volume */
	click_at(t, 85.0f + 6.15f + 109.1f * 0.25f, 40.0f + 23.2f + 2.0f);
	g_object_get(t->world.config, "audio-sfx-volume", &volume, NULL);
	g_assert_cmpfloat_with_epsilon(volume, 0.25, 0.011);
	assert_rect(t, "PauseMenuSoundLevel", 85.0f + 6.15f, 40.0f + 23.2f + 1.0f,
	            109.1f * (gfloat)volume, 3.5f);
	/* clicks at the very ends snap to mute and full */
	click_at(t, 85.0f + 6.4f, 40.0f + 31.0f + 2.0f);
	g_object_get(t->world.config, "audio-music-volume", &volume, NULL);
	g_assert_cmpfloat(volume, ==, 0.0);
	g_assert_false(lf_ui_frame_is_shown(frame_of(t, "PauseMenuMusicLevel")));

	/* head bobbing and the HUD ("full screen") ticks */
	g_object_get(t->world.config, "controls-head-bobbing", &bobbing, NULL);
	click(t, "PauseMenuHeadBobbing");
	{
		gboolean after;

		g_object_get(t->world.config, "controls-head-bobbing", &after, NULL);
		g_assert_cmpint(after, ==, !bobbing);
		g_assert_cmpint(lf_ui_frame_is_shown(frame_of(t, "PauseMenuHeadBobbingTick")), ==, after);
	}
	g_assert_true(lf_ui_frame_is_shown(frame_of(t, "PauseMenuFullScreenTick")));
	click(t, "PauseMenuFullScreen");
	g_assert_false(lf_ui_frame_is_shown(frame_of(t, LF_UI_HUD_NAME)));
	g_assert_false(lf_ui_frame_is_shown(frame_of(t, "PauseMenuFullScreenTick")));
	click(t, "PauseMenuFullScreen");
	g_assert_true(lf_ui_frame_is_shown(frame_of(t, LF_UI_HUD_NAME)));

	/* controls (M7 parity): the options window's Keys page over the menu */
	click(t, "PauseMenuControls");
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_OPTIONS));
	g_assert_true(lf_ui_windows_handle_action(t->ui, "pause"));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_PAUSE));

	/* exit asks first; No keeps playing, Escape closes the question */
	click(t, "PauseMenuExit");
	g_assert_true(lf_ui_frame_is_visible(frame_of(t, "PauseMenuConfirm")));
	click(t, "PauseMenuContinue");   /* modal: ignored */
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_PAUSE));
	click(t, "PauseMenuConfirmNo");
	g_assert_false(lf_ui_frame_is_visible(frame_of(t, "PauseMenuConfirm")));
	click(t, "PauseMenuExit");
	g_assert_true(lf_ui_windows_handle_action(t->ui, "pause"));
	g_assert_false(lf_ui_frame_is_visible(frame_of(t, "PauseMenuConfirm")));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_PAUSE));
	g_assert_false(lf_session_get_quit_requested(t->session, NULL));

	/* save and load hand over to the save window */
	click(t, "PauseMenuSave");
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_PAUSE));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_SAVE));
	lf_ui_windows_close(t->ui, LF_UI_WINDOW_KIND_SAVE);
	lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_PAUSE);
	click(t, "PauseMenuLoad");
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_LOAD));
	lf_ui_windows_close(t->ui, LF_UI_WINDOW_KIND_LOAD);

	/* continue closes; exit + yes asks the session to quit */
	lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_PAUSE);
	click(t, "PauseMenuContinue");
	g_assert_false(lf_ui_windows_any_open(t->ui));
	lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_PAUSE);
	click(t, "PauseMenuExit");
	click(t, "PauseMenuConfirmYes");
	g_assert_true(lf_session_get_quit_requested(t->session, &code));
	g_assert_cmpint(code, ==, 0);
	g_assert_false(lf_ui_windows_any_open(t->ui));
}

/* ------------------------------------------------------------------ */
/* save / load                                                         */
/* ------------------------------------------------------------------ */

/* TRUE while the save game is U3.0's stub */
static gboolean
saves_are_stubs(Win *t)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) slots = NULL;

	slots = lf_save_game_list_slots(lf_session_get_save_game(t->session), &error);
	return slots == NULL && g_error_matches(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED);
}

static void
type_keys(
	Win                 *t,
	const gchar * const *keys
){
	guint i;

	for (i = 0; keys[i] != NULL; i++)
		g_assert_true(lf_ui_manager_key(t->ui, keys[i], TRUE));
}

static void
test_save_window_typing(
	Win           *t,
	gconstpointer  data
){
	static const gchar *const keys[] = { "A", "b", "Space", "1", "Minus", "Backspace", NULL };
	LfUiRect rect;

	(void)data;
	lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_SAVE);
	assert_rect(t, "SaveLoadWindowMain", 20, 15, 280, 170);
	assert_rect(t, "SaveLoadWindowGo", 20 + 108, 15 + 150, 40, 16);
	assert_rect(t, "SaveLoadWindowSlot0", 20 + 4 + 2, 15 + 25 + 2, 91, 8);
	g_assert_cmpstr(lf_ui_button_get_text(LF_UI_BUTTON(frame_of(t, "SaveLoadWindowGo"))), ==,
	                "Save");

	/* a click focuses the name field; keys type into it */
	g_assert_true(lf_ui_frame_get_rect(frame_of(t, "SaveLoadWindowName"), &rect));
	click_at(t, rect.x + 5.0f, rect.y + 4.0f);
	g_assert_true(lf_ui_manager_get_focus(t->ui) == frame_of(t, "SaveLoadWindowName"));
	type_keys(t, keys);
	g_assert_cmpstr(text_of(t, "SaveLoadWindowNameText"), ==, "Ab 1_");

	/* with no saves the list is empty and says so */
	g_assert_false(saves_are_stubs(t));
	g_assert_cmpstr(text_of(t, "SaveLoadWindowDetail1"), ==, "No saved games.");
	g_assert_false(lf_ui_frame_is_shown(frame_of(t, "SaveLoadWindowSlot0")));
	g_assert_false(lf_ui_button_get_enabled(LF_UI_BUTTON(frame_of(t, "SaveLoadWindowDelete"))));

	/* load mode hides the name field */
	lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_LOAD);
	g_assert_false(lf_ui_frame_is_shown(frame_of(t, "SaveLoadWindowNameBackground")));
	g_assert_cmpstr(lf_ui_button_get_text(LF_UI_BUTTON(frame_of(t, "SaveLoadWindowGo"))), ==,
	                "Load");
	/* loading nothing explains itself */
	click(t, "SaveLoadWindowGo");
	g_assert_cmpstr(text_of(t, "SaveLoadWindowStatus"), ==, "Select a saved game first.");

	/* the focused field takes Escape and closes the window */
	lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_SAVE);
	click_at(t, rect.x + 5.0f, rect.y + 4.0f);
	g_assert_true(lf_ui_manager_key(t->ui, "Escape", TRUE));
	g_assert_false(lf_ui_windows_any_open(t->ui));

	/* Cancel closes as well */
	lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_LOAD);
	click(t, "SaveLoadWindowCancel");
	g_assert_false(lf_ui_windows_any_open(t->ui));
}

static void
test_save_window_flow(
	Win           *t,
	gconstpointer  data
){
	static const gchar *const keys[] = { "M", "y", "Space", "G", "a", "m", "e", NULL };
	LfUiRect rect;

	(void)data;
	new_game(t);
	lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_SAVE);
	g_assert_true(lf_ui_frame_get_rect(frame_of(t, "SaveLoadWindowName"), &rect));
	click_at(t, rect.x + 5.0f, rect.y + 4.0f);
	type_keys(t, keys);
	click(t, "SaveLoadWindowGo");

	g_assert_false(saves_are_stubs(t));

	/* saved: the window closed, the slot exists as "my-game" */
	g_assert_false(lf_ui_windows_any_open(t->ui));
	g_assert_true(lf_save_game_slot_exists(lf_session_get_save_game(t->session), "my-game"));

	/* the load window lists it; picking it shows its details */
	lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_LOAD);
	g_assert_true(lf_ui_frame_is_shown(frame_of(t, "SaveLoadWindowSlot0")));
	g_assert_cmpstr(lf_ui_button_get_text(LF_UI_BUTTON(frame_of(t, "SaveLoadWindowSlot0"))), ==,
	                "My Game");
	click(t, "SaveLoadWindowSlot0");
	g_assert_nonnull(text_of(t, "SaveLoadWindowDetail1"));
	g_assert_true(lf_ui_frame_is_shown(frame_of(t, "SaveLoadWindowSlotHighlight")));

	/* saving under the same name asks to overwrite */
	lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_SAVE);
	click(t, "SaveLoadWindowSlot0");
	g_assert_cmpstr(text_of(t, "SaveLoadWindowNameText"), ==, "My Game_");
	click(t, "SaveLoadWindowGo");
	g_assert_true(lf_ui_frame_is_visible(frame_of(t, "SaveLoadWindowConfirm")));
	click(t, "SaveLoadWindowConfirmYes");
	g_assert_false(lf_ui_windows_any_open(t->ui));

	/* loading closes every window */
	lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_LOAD);
	click(t, "SaveLoadWindowSlot0");
	click(t, "SaveLoadWindowGo");
	g_assert_false(lf_ui_windows_any_open(t->ui));

	/* delete asks, then removes the slot */
	lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_LOAD);
	click(t, "SaveLoadWindowSlot0");
	click(t, "SaveLoadWindowDelete");
	g_assert_true(lf_ui_frame_is_visible(frame_of(t, "SaveLoadWindowConfirm")));
	click(t, "SaveLoadWindowConfirmYes");
	g_assert_false(lf_save_game_slot_exists(lf_session_get_save_game(t->session), "my-game"));
	g_assert_false(lf_ui_frame_is_shown(frame_of(t, "SaveLoadWindowSlot0")));
}

/* ------------------------------------------------------------------ */
/* death                                                               */
/* ------------------------------------------------------------------ */

static void
test_death_screen(
	Win           *t,
	gconstpointer  data
){
	LfUiFrame *fade;
	gfloat color[4];

	(void)data;
	new_game(t);
	lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_INVENTORY);
	g_signal_emit_by_name(t->session, "player-died", NULL);

	/* every other window closed; the fade starts */
	g_assert_true(logged(t, "PLAYER_DEAD -"));
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_INVENTORY));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_DEATH));
	g_assert_cmpstr(source_of(t, "DeathScreenImage"), ==, "classic:DIE_00I0.IMG");
	assert_rect(t, "DeathScreenImage", 0, 0, 320, 200);
	fade = frame_of(t, "DeathScreenFade");
	lf_ui_manager_update(t->ui, 1.0);
	g_assert_true(lf_ui_texture_get_color(LF_UI_TEXTURE(fade), color));
	g_assert_cmpfloat_with_epsilon(color[3], 0.5, 1e-4);
	g_assert_false(lf_ui_frame_is_shown(frame_of(t, "DeathScreenImage")));

	/* everything is swallowed; clicks before the art do nothing */
	g_assert_true(lf_ui_windows_handle_action(t->ui, "inventory"));
	g_assert_true(lf_ui_windows_handle_action(t->ui, "pause"));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_DEATH));
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_INVENTORY));
	click_at(t, 10, 10);
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_DEATH));

	/* three seconds after the death the art shows */
	lf_ui_manager_update(t->ui, 1.0);
	lf_ui_manager_update(t->ui, 1.0);
	g_assert_true(lf_ui_frame_is_shown(frame_of(t, "DeathScreenImage")));
	g_assert_true(lf_ui_texture_get_color(LF_UI_TEXTURE(fade), color));
	g_assert_cmpfloat(color[3], ==, 1.0);

	/* a click: no save to load (an empty save directory), so a new game */
	click_at(t, 10, 10);
	g_assert_false(lf_ui_windows_any_open(t->ui));
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(t->session)), ==, LF_SPACE_DUNGEON);
}

/* M21 (U21.6): death.mode spirit: the prompt releases the spirit */
static void
test_death_screen_spirit(
	Win           *t,
	gconstpointer  data
){
	LfSpirit *spirit;

	(void)data;
	g_object_set(t->world.config, "death-mode", LF_DEATH_MODE_SPIRIT, NULL);
	new_game(t);
	spirit = lf_spirit_get_for_session(t->session);
	g_assert_nonnull(spirit);
	lf_entity_die(LF_ENTITY(player_of(t)), NULL);
	g_assert_cmpint(lf_spirit_get_state(spirit), ==, LF_SPIRIT_STATE_DEAD);
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_DEATH));

	/* the buttons wait for the art, and "Accept" for an offer */
	lf_ui_manager_update(t->ui, 1.0);
	g_assert_false(lf_ui_frame_is_shown(frame_of(t, "DeathScreenRelease")));
	lf_ui_manager_update(t->ui, 1.0);
	lf_ui_manager_update(t->ui, 1.5);
	g_assert_true(lf_ui_frame_is_shown(frame_of(t, "DeathScreenRelease")));
	g_assert_false(lf_ui_frame_is_shown(frame_of(t, "DeathScreenAccept")));
	g_assert_true(lf_spirit_offer_resurrection(spirit, "a cleric", 30.0));
	lf_ui_manager_update(t->ui, 0.1);
	g_assert_true(lf_ui_frame_is_shown(frame_of(t, "DeathScreenAccept")));

	/* release by the button: the death screen closes, a ghost stands */
	click_at(t, 110, 157);
	g_assert_cmpint(lf_spirit_get_state(spirit), ==, LF_SPIRIT_STATE_GHOST);
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_DEATH));
	g_assert_false(lf_session_is_player_dead(t->session));

	/* a release from elsewhere (a script, a mod) takes the screen with it */
	{
		g_autoptr(GError) error = NULL;

		/* the ghost stands at its stone: it rises there */
		g_assert_true(lf_spirit_resurrect_at_healer(spirit, &error));
		g_assert_no_error(error);
	}
	g_assert_cmpint(lf_spirit_get_state(spirit), ==, LF_SPIRIT_STATE_ALIVE);
	lf_entity_die(LF_ENTITY(player_of(t)), NULL);
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_DEATH));
	{
		g_autoptr(GError) error = NULL;

		g_assert_true(lf_spirit_release(spirit, &error));
		g_assert_no_error(error);
	}
	lf_ui_manager_update(t->ui, 0.1);
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_DEATH));
}

/* ------------------------------------------------------------------ */
/* inventory contents                                                  */
/* ------------------------------------------------------------------ */

static void
test_inventory_empty(
	Win           *t,
	gconstpointer  data
){
	g_autofree gchar *weight = NULL;
	LfPlayer *player;

	(void)data;
	new_game(t);
	player = player_of(t);
	/* the quick start's gear (synthetic FALL.EXE) is put away first */
	lf_equip_table_clear(lf_entity_get_equipment(LF_ENTITY(player)));
	lf_item_collection_clear(lf_entity_get_items(LF_ENTITY(player)));
	lf_entity_set_gold(LF_ENTITY(player), 123);
	lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_INVENTORY);

	/* nothing carried: the rows are disabled, the counts empty */
	g_assert_false(lf_ui_button_get_enabled(LF_UI_BUTTON(frame_of(t, "InventoryWindowLocalItem0"))));
	g_assert_false(lf_ui_frame_is_shown(frame_of(t, "InventoryWindowLocalItemIcon0")));
	g_assert_null(text_of(t, "InventoryWindowLocalItemCount0"));
	g_assert_null(text_of(t, "InventoryWindowRemoteLabel"));

	/* the carried weight against strength * 1.5 */
	weight = g_strdup_printf("%.0f / %d", lf_player_get_encumbrance(player),
	                         (gint)floor(lf_entity_get_attribute(LF_ENTITY(player),
	                                                             LF_ATTRIBUTE_STRENGTH) * 1.5));
	if (fmod(lf_player_get_encumbrance(player), 1.0) == 0.0)
		g_assert_cmpstr(text_of(t, "InventoryWindowLocalLabel"), ==, weight);

	/* the gold button: an info box, any click closes it */
	click(t, "InventoryWindowGoldButton");
	g_assert_cmpstr(text_of(t, "InventoryWindowInfoText"), ==, "Gold: 123");
	g_assert_true(lf_ui_frame_is_visible(frame_of(t, "InventoryWindowInfoBox")));
	click(t, "InventoryWindowInfoBox");
	g_assert_false(lf_ui_frame_is_visible(frame_of(t, "InventoryWindowInfoBox")));
	click(t, "InventoryWindowWagonButton");
	g_assert_true(lf_ui_frame_is_visible(frame_of(t, "InventoryWindowInfoBox")));
	click(t, "InventoryWindowExitButton");
	g_assert_false(lf_ui_windows_any_open(t->ui));
}

static void
test_paper_doll_body(
	Win           *t,
	gconstpointer  data
){
	(void)data;
	new_game(t);
	lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_INVENTORY);

	/* body at its IMG offset less PaperDollRenderer's origin (200, 8) */
	assert_rect(t, "InventoryWindowDollBody", 49 + 30, 13 + 12, 30, 60);
	g_assert_cmpstr(source_of(t, "InventoryWindowDollBody"), ==, "classic:BODY00I0.IMG");
	/* nothing worn: both clothed halves, split at the waist (40) */
	assert_rect(t, "InventoryWindowDollBodyUpper", 49 + 30, 13 + 12, 30, 40);
	g_assert_cmpstr(source_of(t, "InventoryWindowDollBodyUpper"), ==,
	                "classic:BODY00I1.IMG#0,0,30,40");
	assert_rect(t, "InventoryWindowDollBodyLower", 49 + 30, 13 + 12 + 40, 30, 20);
	g_assert_cmpstr(source_of(t, "InventoryWindowDollBodyLower"), ==,
	                "classic:BODY00I1.IMG#0,40,30,20");
	/* the head from the CIF's first record */
	assert_rect(t, "InventoryWindowDollHead", 49 + 40, 13 + 6, 10, 12);
	g_assert_cmpstr(source_of(t, "InventoryWindowDollHead"), ==, "cif:FACE00I0.CIF/0/0");
	g_assert_false(lf_ui_frame_is_shown(frame_of(t, "InventoryWindowDollItem0")));

	/* a click on the doll with nothing worn changes nothing */
	click_at(t, 49 + 35, 13 + 30);
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_INVENTORY));
}

/*
 * M7 acceptance: ui.enhanced-item-lists.  Sixteen 25 x 19 buttons in
 * eight rows of two over their INVE00I0 cutouts; the arrows move a row
 * of two; the last page stays full.  Off, the classic four rows.
 */
static void
test_inventory_enhanced_lists(
	Win           *t,
	gconstpointer  data
){
	LfItemCollection *items;
	guint i;
	guint enabled;

	(void)data;
	new_game(t);
	items = lf_entity_get_items(LF_ENTITY(player_of(t)));
	lf_item_collection_clear(items);
	for (i = 0; i < 20; i++) {
		g_autoptr(LfItem) dagger = NULL;

		dagger = make_item(t, 0);
		g_assert_nonnull(dagger);
		lf_item_collection_add(items, dagger);
	}
	g_object_set(t->world.config, "ui-enhanced-item-lists", TRUE, NULL);
	lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_INVENTORY);

	/* the layout: two columns of 25 x 19 right of the arrows */
	assert_rect(t, "InventoryWindowLocalItem0", 172, 48, 25, 19);
	assert_rect(t, "InventoryWindowLocalItem1", 197, 48, 25, 19);
	assert_rect(t, "InventoryWindowLocalItem15", 197, 48 + 133, 25, 19);
	assert_rect(t, "InventoryWindowLocalItemBack15", 197, 48 + 133, 25, 19);
	g_assert_cmpstr(source_of(t, "InventoryWindowLocalItemBack0"), ==,
	                "classic:INVE00I0.IMG#23,72,23,22");
	g_assert_cmpstr(source_of(t, "InventoryWindowLocalItemBack3"), ==,
	                "classic:INVE00I0.IMG#23,41,23,22");
	g_assert_true(lf_ui_frame_is_visible(frame_of(t, "InventoryWindowLocalItemBack0")));

	/* sixteen of the twenty daggers shown, more below */
	enabled = 0;
	for (i = 0; i < 16; i++) {
		g_autofree gchar *name = g_strdup_printf("InventoryWindowLocalItem%u", i);

		if (lf_ui_button_get_enabled(LF_UI_BUTTON(frame_of(t, name))))
			enabled++;
	}
	g_assert_cmpuint(enabled, ==, 16);
	g_assert_cmpstr(source_of(t, "InventoryWindowLocalScrollDownArrow"), ==,
	                "classic:INVE06I0.IMG#0,136,9,16");

	/* a click moves a row of two: twenty items need two clicks to the
	 * last full page (items 4 .. 19), where the down arrow turns red and
	 * more clicks stay; one row at a time would need four */
	click(t, "InventoryWindowLocalScrollDown");
	g_assert_cmpstr(source_of(t, "InventoryWindowLocalScrollUpArrow"), ==,
	                "classic:INVE06I0.IMG#0,0,9,16");
	g_assert_cmpstr(source_of(t, "InventoryWindowLocalScrollDownArrow"), ==,
	                "classic:INVE06I0.IMG#0,136,9,16");
	click(t, "InventoryWindowLocalScrollDown");
	g_assert_cmpstr(source_of(t, "InventoryWindowLocalScrollDownArrow"), ==,
	                "classic:INVE07I0.IMG#0,136,9,16");
	click(t, "InventoryWindowLocalScrollDown");
	g_assert_cmpstr(source_of(t, "InventoryWindowLocalScrollDownArrow"), ==,
	                "classic:INVE07I0.IMG#0,136,9,16");
	click(t, "InventoryWindowLocalScrollUp");
	g_assert_cmpstr(source_of(t, "InventoryWindowLocalScrollUpArrow"), ==,
	                "classic:INVE06I0.IMG#0,0,9,16");
	click(t, "InventoryWindowLocalScrollUp");
	g_assert_cmpstr(source_of(t, "InventoryWindowLocalScrollUpArrow"), ==,
	                "classic:INVE07I0.IMG#0,0,9,16");

	/* off: four rows of 50 x 38, the rest hidden */
	lf_ui_windows_close(t->ui, LF_UI_WINDOW_KIND_INVENTORY);
	g_object_set(t->world.config, "ui-enhanced-item-lists", FALSE, NULL);
	lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_INVENTORY);
	assert_rect(t, "InventoryWindowLocalItem1", 172, 48 + 38, 50, 38);
	g_assert_false(lf_ui_frame_is_visible(frame_of(t, "InventoryWindowLocalItem4")));
	g_assert_false(lf_ui_frame_is_visible(frame_of(t, "InventoryWindowLocalItemBack0")));
}

static void
test_inventory_items(
	Win           *t,
	gconstpointer  data
){
	g_autoptr(LfItem) sword = NULL;
	g_autoptr(LfItem) dagger = NULL;
	LfItemCollection *items;
	LfEquipTable *equip;
	LfPlayer *player;
	guint changed;

	(void)data;
	new_game(t);
	player = player_of(t);
	items = lf_entity_get_items(LF_ENTITY(player));
	equip = lf_entity_get_equipment(LF_ENTITY(player));
	lf_item_collection_clear(items);
	sword = make_item(t, 5);
	dagger = make_item(t, 0);
	g_assert_nonnull(sword);
	g_assert_nonnull(dagger);
	g_assert_nonnull(lf_item_collection_add(items, sword));
	lf_item_collection_add(items, dagger);
	lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_INVENTORY);

	/* both weapons listed with their icons */
	g_assert_true(lf_ui_button_get_enabled(LF_UI_BUTTON(frame_of(t, "InventoryWindowLocalItem0"))));
	g_assert_true(lf_ui_button_get_enabled(LF_UI_BUTTON(frame_of(t, "InventoryWindowLocalItem1"))));
	g_assert_false(lf_ui_button_get_enabled(LF_UI_BUTTON(frame_of(t, "InventoryWindowLocalItem2"))));
	g_assert_true(g_str_has_prefix(source_of(t, "InventoryWindowLocalItemIcon0"), "texture:"));

	/* the other tabs do not show weapons */
	click(t, "InventoryWindowTabClothingMisc");
	g_assert_false(lf_ui_button_get_enabled(LF_UI_BUTTON(frame_of(t, "InventoryWindowLocalItem0"))));
	click(t, "InventoryWindowTabWeaponsArmor");

	/* info mode tells about the item */
	click(t, "InventoryWindowInfoButton");
	click(t, "InventoryWindowLocalItem0");
	g_assert_nonnull(strstr(text_of(t, "InventoryWindowInfoText"), "Weight"));
	click(t, "InventoryWindowInfoBox");

	/* equip: the item leaves the list and the inventory-changed hook fires */
	changed = t->events->len;
	click(t, "InventoryWindowEquipButton");
	click(t, "InventoryWindowLocalItem0");
	g_assert_cmpint(lf_equip_table_get_slot(equip, sword), !=, LF_EQUIP_SLOT_NONE);
	g_assert_true(logged(t, "INVENTORY_CHANGED -"));
	g_assert_cmpuint(t->events->len, >, changed);
	g_assert_true(lf_ui_button_get_enabled(LF_UI_BUTTON(frame_of(t, "InventoryWindowLocalItem0"))));
	g_assert_false(lf_ui_button_get_enabled(LF_UI_BUTTON(frame_of(t, "InventoryWindowLocalItem1"))));

	/* remove: dropped to the ground, shown on the remote side, taken back */
	click(t, "InventoryWindowRemoveButton");
	click(t, "InventoryWindowLocalItem0");
	if (!lf_item_collection_contains(items, dagger)) {
		g_assert_true(lf_ui_button_get_enabled(LF_UI_BUTTON(frame_of(t, "InventoryWindowRemoteItem0"))));
		click(t, "InventoryWindowRemoteItem0");
		g_assert_true(lf_item_collection_contains(items, dagger) ||
		              lf_item_collection_get_count(items) == 2);
	}
}

static void
test_loot_window(
	Win           *t,
	gconstpointer  data
){
	g_autoptr(LfContainer) container = NULL;
	g_autoptr(LfItem) sword = NULL;
	gfloat position[3] = { 0.0f, 0.0f, 0.0f };
	LfItemCollection *items;

	(void)data;
	new_game(t);
	container = lf_container_new(LF_CONTAINER_KIND_CORPSE, 99, position);
	lf_container_set_name(container, "Rat");
	lf_loot_system_add(lf_session_get_loot(t->session), container);
	g_assert_true(lf_ui_windows_open_loot(t->ui, container));
	g_assert_cmpstr(text_of(t, "LootWindowRemoteLabel"), ==, "Rat");
	g_assert_cmpstr(source_of(t, "LootWindowRemoteIconArt"), ==, "cif:INVE16I0.CIF/0/0");
	g_assert_false(lf_ui_button_get_enabled(LF_UI_BUTTON(frame_of(t, "LootWindowRemoteItem0"))));

	/* an item in the container */
	sword = make_item(t, 5);
	items = lf_container_get_items(container);
	g_assert_nonnull(sword);
	g_assert_nonnull(lf_item_collection_add(items, sword));
	lf_ui_windows_close(t->ui, LF_UI_WINDOW_KIND_LOOT);
	lf_ui_windows_open_loot(t->ui, container);
	g_assert_true(lf_ui_button_get_enabled(LF_UI_BUTTON(frame_of(t, "LootWindowRemoteItem0"))));

	/* the container icon takes everything */
	click(t, "LootWindowRemoteIcon");
	g_assert_cmpuint(lf_item_collection_get_count(items), ==, 0);
	g_assert_false(lf_ui_button_get_enabled(LF_UI_BUTTON(frame_of(t, "LootWindowRemoteItem0"))));
	g_assert_true(lf_item_collection_contains(lf_entity_get_items(LF_ENTITY(player_of(t))), sword));
}

/* ------------------------------------------------------------------ */
/* hooks, robustness, skins                                            */
/* ------------------------------------------------------------------ */

static void
test_inventory_hook(
	Win           *t,
	gconstpointer  data
){
	g_autoptr(LfHookEvent) event = NULL;

	(void)data;
	lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_INVENTORY);
	event = lf_hook_event_new(LF_HOOK_INVENTORY_CHANGED);
	lf_hook_event_set_string(event, "reason", "script");
	lf_hook_bus_emit(t->world.hooks, event);
	g_assert_true(logged(t, "INVENTORY_CHANGED -"));
}

static void
test_destroyed_parts(
	Win           *t,
	gconstpointer  data
){
	(void)data;
	/* an addon removing parts never breaks a refresh */
	lf_ui_manager_destroy_frame(t->ui, frame_of(t, "InventoryWindowLocalList"));
	lf_ui_manager_destroy_frame(t->ui, frame_of(t, "InventoryWindowPaperDoll"));
	g_assert_true(lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_INVENTORY));
	click(t, "InventoryWindowGoldButton");
	lf_ui_windows_close(t->ui, LF_UI_WINDOW_KIND_INVENTORY);

	/* a destroyed window cannot open; the others still can */
	lf_ui_manager_destroy_frame(t->ui, frame_of(t, LF_UI_PAUSE_MENU_NAME));
	g_assert_false(lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_PAUSE));
	g_assert_false(lf_ui_windows_handle_action(t->ui, "pause"));
	g_assert_false(lf_ui_windows_any_open(t->ui));
	g_assert_true(lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_LOAD));
	g_assert_true(lf_ui_windows_handle_action(t->ui, "pause"));
	g_assert_false(lf_ui_windows_any_open(t->ui));
}

/* ------------------------------------------------------------------ */
/* lf.ui and lf.test.screenshot (a game without a window)              */
/* ------------------------------------------------------------------ */

/* the Lua global @name of @owner's context as a boolean */
static gboolean
lua_boolean(
	LfModHost   *host,
	const gchar *owner,
	const gchar *name
){
	GValue value = G_VALUE_INIT;
	g_autoptr(GError) error = NULL;
	gboolean result;

	g_assert_true(lrg_scripting_get_global(LRG_SCRIPTING(lf_mod_host_get_scripting(host, owner)),
	                                       name, &value, &error));
	g_assert_no_error(error);
	g_assert_true(G_VALUE_HOLDS_BOOLEAN(&value));
	result = g_value_get_boolean(&value);
	g_value_unset(&value);
	return result;
}

static const gchar script_ui[] =
	"function probe(ev)\n"
	"  early = not pcall(lf.ui.any_open) and not pcall(lf.test.screenshot, 'x.png')\n"
	"end\n"
	"lf.on('startup', 'probe')\n"
	"function run(ev)\n"
	"  bad_kind = not pcall(lf.ui.open, 'dragon')\n"
	"  loot_refused = not pcall(lf.ui.open, 'loot')\n"
	"  bad_arity = not pcall(lf.ui.is_open)\n"
	"  opened = lf.ui.open('inventory')\n"
	"  shown = lf.ui.is_open('inventory') and lf.ui.any_open()\n"
	"  paused = lf.ui.open('pause') and lf.ui.is_open('pause')\n"
	"  closed = lf.ui.close('pause')\n"
	"  closed_again = lf.ui.close('pause')\n"
	"  lf.ui.close('inventory')\n"
	"  none_open = not lf.ui.any_open()\n"
	"  click_hidden = not pcall(lf.ui.click, 'PauseMenuContinue')\n"
	"  click_unknown = not pcall(lf.ui.click, 'NoSuchButton') and not pcall(lf.ui.click)\n"
	"  lf.ui.open('pause')\n"
	"  clicked = lf.ui.click('PauseMenuContinue') and not lf.ui.is_open('pause')\n"
	"  save_opened = lf.ui.open('save')\n"
	"  empty_path = not pcall(lf.test.screenshot, '')\n"
	"  queued = lf.test.screenshot('shots/frame.png')\n"
	"  waiting = not lf.test.screenshot_done()\n"
	"end\n"
	"lf.on('shutdown', 'run')\n";

static void
test_script_ui(
	Win           *t,
	gconstpointer  data
){
	g_autoptr(LfGame) game = NULL;
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfHookEvent) startup = NULL;
	g_autoptr(LfHookEvent) shutdown = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *owner = NULL;
	LfUiManager *ui;

	(void)data;
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(),
	                                        LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	new_game(t);
	game = lf_game_new_for_session(t->world.config, t->world.hooks, t->session, "test");
	ui = lf_game_get_ui(game);
	g_assert_true(lf_ui_windows_install(ui, t->session, &error));
	g_assert_no_error(error);

	path = g_build_filename(t->world.root, "ui.lua", NULL);
	g_assert_true(g_file_set_contents(path, script_ui, -1, &error));
	g_assert_no_error(error);
	host = lf_mod_host_new(t->world.config, t->world.hooks, NULL);
	lf_mod_host_set_session(host, t->session);
	owner = lf_mod_host_load_script_file(host, path, &error);
	g_assert_no_error(error);

	/* without the game the window calls fail cleanly */
	startup = lf_hook_event_new(LF_HOOK_STARTUP);
	lf_hook_bus_emit(t->world.hooks, startup);
	g_assert_true(lua_boolean(host, owner, "early"));

	/* handed over afterwards: the loaded script follows (lf_mod_host_set_game);
	 * the window lays the frames out every drawn frame (lf.ui.click) */
	lf_ui_manager_layout(ui, 320, 200);
	lf_mod_host_set_game(host, game);
	shutdown = lf_hook_event_new(LF_HOOK_SHUTDOWN);
	lf_hook_bus_emit(t->world.hooks, shutdown);
	g_assert_true(lua_boolean(host, owner, "bad_kind"));
	g_assert_true(lua_boolean(host, owner, "loot_refused"));
	g_assert_true(lua_boolean(host, owner, "bad_arity"));
	g_assert_true(lua_boolean(host, owner, "opened"));
	g_assert_true(lua_boolean(host, owner, "shown"));
	g_assert_true(lua_boolean(host, owner, "paused"));
	g_assert_true(lua_boolean(host, owner, "closed"));
	g_assert_false(lua_boolean(host, owner, "closed_again"));
	g_assert_true(lua_boolean(host, owner, "none_open"));
	g_assert_true(lua_boolean(host, owner, "click_hidden"));
	g_assert_true(lua_boolean(host, owner, "click_unknown"));
	g_assert_true(lua_boolean(host, owner, "clicked"));
	g_assert_true(lua_boolean(host, owner, "save_opened"));
	g_assert_true(lua_boolean(host, owner, "empty_path"));
	g_assert_true(lua_boolean(host, owner, "queued"));
	g_assert_true(lua_boolean(host, owner, "waiting"));

	/* the script acted on the game's windows */
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_SAVE));
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_INVENTORY));
	/* no window draws here, so the capture stays pending without failing */
	g_assert_true(lf_game_get_screenshot_pending(game));
	g_assert_null(lf_game_get_screenshot_error(game));

	/* the host lets go of the game */
	lf_mod_host_set_game(host, NULL);
	g_clear_object(&host);
}

static void
test_outlives_manager(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	LfUiManager *ui;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfContainer) container = NULL;
	gfloat position[3] = { 0.0f, 0.0f, 0.0f };

	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);
	ui = lf_ui_manager_new(world.config, world.hooks);
	g_assert_true(lf_ui_windows_install(ui, session, &error));
	g_assert_no_error(error);
	lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_PAUSE);
	g_object_unref(ui);

	/* the signals and the hook are gone with the manager */
	container = lf_container_new(LF_CONTAINER_KIND_CORPSE, 1, position);
	lf_session_open_container(session, container);
	g_signal_emit_by_name(session, "player-died", NULL);
	{
		g_autoptr(LfHookEvent) event = lf_hook_event_new(LF_HOOK_INVENTORY_CHANGED);

		lf_hook_bus_emit(world.hooks, event);
	}
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/*
 * test_skins:
 * The windows are ordinary frames: both skins lay them out on the same
 * 320x200 panel (classic: whole scale, modern: fractional) and the
 * pause panel takes the size of the user's art.
 */
static void
test_skins(
	Win           *t,
	gconstpointer  data
){
	/* M14 (U14.5): the Plus skin lays the windows out as the modern one */
	static const LfUiSkinKind kinds[] = { LF_UI_SKIN_KIND_CLASSIC, LF_UI_SKIN_KIND_MODERN,
	                                      LF_UI_SKIN_KIND_PLUS };
	guint i;

	(void)data;
	for (i = 0; i < G_N_ELEMENTS(kinds); i++) {
		g_autoptr(GError) error = NULL;
		LfUiRect panel;
		LfUiRect exit_rect;
		LfUiRect options;
		gfloat width;
		gfloat height;

		g_object_set(t->world.config, "ui-skin", kinds[i], NULL);
		g_assert_true(lf_ui_manager_load_skin(t->ui, lf_session_get_assets(t->session), &error));
		g_assert_no_error(error);
		g_assert_cmpint(lf_ui_skin_get_kind(lf_ui_manager_get_skin(t->ui)), ==, kinds[i]);

		lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_INVENTORY);
		lf_ui_manager_layout(t->ui, 960, 600);
		lf_ui_manager_get_canvas_size(t->ui, &width, &height);
		g_assert_cmpfloat_with_epsilon(width, 320.0, 0.5);
		g_assert_cmpfloat_with_epsilon(height, 200.0, 0.5);
		g_assert_true(lf_ui_frame_get_rect(frame_of(t, "InventoryWindowPanel"), &panel));
		g_assert_true(lf_ui_frame_get_rect(frame_of(t, "InventoryWindowExitButton"), &exit_rect));
		g_assert_cmpfloat_with_epsilon(exit_rect.x - panel.x, 222.0, 0.01);
		g_assert_cmpfloat_with_epsilon(exit_rect.y - panel.y, 178.0, 0.01);
		lf_ui_windows_close(t->ui, LF_UI_WINDOW_KIND_INVENTORY);

		/* OPTN00I0.IMG is 148x82 in the fixture */
		lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_PAUSE);
		lf_ui_manager_layout(t->ui, 960, 600);
		g_assert_true(lf_ui_frame_get_rect(frame_of(t, "PauseMenuOptions"), &options));
		g_assert_cmpfloat_with_epsilon(options.width, 148.0, 0.01);
		g_assert_cmpfloat_with_epsilon(options.height, 82.0, 0.01);
		lf_ui_windows_close(t->ui, LF_UI_WINDOW_KIND_PAUSE);

		/* a larger canvas keeps the panel centred */
		lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_SAVE);
		lf_ui_manager_layout(t->ui, 1920, 1080);
		lf_ui_manager_get_canvas_size(t->ui, &width, &height);
		g_assert_true(lf_ui_frame_get_rect(frame_of(t, "SaveLoadWindowPanel"), &panel));
		g_assert_cmpfloat_with_epsilon(panel.x, (width - 320.0f) * 0.5f, 0.01);
		g_assert_cmpfloat_with_epsilon(panel.y, (height - 200.0f) * 0.5f, 0.01);
		lf_ui_windows_close(t->ui, LF_UI_WINDOW_KIND_SAVE);
	}
}

/* counts "SKIN_CHANGED" events of the listener */
static guint
skin_events(Win *t)
{
	guint n;
	guint i;

	n = 0;
	for (i = 0; i < t->events->len; i++)
		if (g_str_has_prefix((const gchar *)g_ptr_array_index(t->events, i), "SKIN_CHANGED"))
			n++;
	return n;
}

/* the "skin-changed" signal's count and the skin it carried */
typedef struct {
	guint     count;
	LfUiSkin *last;   /* borrowed */
} SkinSignal;

static void
on_skin_signal(
	LfUiManager *ui,
	LfUiSkin    *skin,
	gpointer     user_data
){
	SkinSignal *signal;

	(void)ui;
	signal = (SkinSignal *)user_data;
	signal->count++;
	signal->last = skin;
}

/*
 * test_live_skin_switch:
 * M14 (U14.5): ui.skin changes at run time.  Every frame stays, the open
 * windows stay open (and rebuild), each replaced skin is freed, the
 * canvas follows the new skin; switching to the active kind does
 * nothing; before the first load there is nothing to switch with.
 */
static void
test_live_skin_switch(
	Win           *t,
	gconstpointer  data
){
	static const LfUiSkinKind order[] = { LF_UI_SKIN_KIND_MODERN, LF_UI_SKIN_KIND_PLUS,
	                                      LF_UI_SKIN_KIND_CLASSIC, LF_UI_SKIN_KIND_PLUS };
	g_autoptr(GError) error = NULL;
	g_autoptr(LfUiManager) fresh = NULL;
	SkinSignal signal;
	LfUiFrame *listener;
	LfUiRect exit_rect;
	gpointer previous;
	guint frames;
	guint i;

	(void)data;
	listener = frame_of(t, "TestListener");
	lf_ui_frame_register_event(listener, "SKIN_CHANGED");
	memset(&signal, 0, sizeof(signal));
	g_signal_connect(t->ui, "skin-changed", G_CALLBACK(on_skin_signal), &signal);

	/* --- before any load: nothing to switch with, and no change --- */
	fresh = lf_ui_manager_new(t->world.config, t->world.hooks);
	g_assert_false(lf_ui_manager_switch_skin(fresh, LF_UI_SKIN_KIND_PLUS, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);
	g_assert_null(lf_ui_manager_get_skin(fresh));

	/* --- the first skin is no switch --- */
	g_object_set(t->world.config, "ui-skin", LF_UI_SKIN_KIND_CLASSIC, NULL);
	g_assert_true(lf_ui_manager_load_skin(t->ui, lf_session_get_assets(t->session), &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_ui_manager_get_skin_switch_count(t->ui), ==, 0);
	g_assert_cmpuint(signal.count, ==, 0);
	g_assert_null(lf_ui_manager_get_skin(fresh));

	lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_INVENTORY);
	lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_PAUSE);
	lf_ui_manager_layout(t->ui, 960, 600);
	frames = lf_ui_manager_get_frame_count(t->ui);

	/* --- each change of ui.skin switches at once --- */
	for (i = 0; i < G_N_ELEMENTS(order); i++) {
		gfloat width;
		gfloat height;

		previous = lf_ui_manager_get_skin(t->ui);
		g_object_add_weak_pointer(G_OBJECT(previous), &previous);
		g_object_set(t->world.config, "ui-skin", order[i], NULL);

		g_assert_cmpint(lf_ui_skin_get_kind(lf_ui_manager_get_skin(t->ui)), ==, order[i]);
		g_assert_true(signal.last == lf_ui_manager_get_skin(t->ui));
		g_assert_cmpuint(signal.count, ==, i + 1);
		g_assert_cmpuint(skin_events(t), ==, i + 1);
		g_assert_cmpuint(lf_ui_manager_get_skin_switch_count(t->ui), ==, i + 1);
		/* the replaced skin is gone: nothing else holds it */
		g_assert_null(previous);
		/* the same frames, the windows still open, laid out on the new
		 * canvas at the last screen size (both canvases fit 320x200) */
		g_assert_cmpuint(lf_ui_manager_get_frame_count(t->ui), ==, frames);
		g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_INVENTORY));
		g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_PAUSE));
		lf_ui_manager_get_canvas_size(t->ui, &width, &height);
		g_assert_cmpfloat_with_epsilon(width, 320.0, 0.5);
		g_assert_cmpfloat_with_epsilon(height, 200.0, 0.5);
		g_assert_true(lf_ui_frame_get_rect(frame_of(t, "InventoryWindowExitButton"), &exit_rect));
		/* the art decoder follows the skin */
		g_assert_nonnull(lf_ui_skin_get_art_skin(lf_ui_manager_get_skin(t->ui)));
	}
	g_assert_true(LF_IS_UI_SKIN_PLUS(lf_ui_manager_get_skin(t->ui)));

	/* --- the active kind again: nothing happens --- */
	g_assert_true(lf_ui_manager_switch_skin(t->ui, LF_UI_SKIN_KIND_PLUS, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_ui_manager_get_skin_switch_count(t->ui), ==, G_N_ELEMENTS(order));
	g_assert_cmpuint(signal.count, ==, G_N_ELEMENTS(order));

	/* --- a kind that is no skin keeps the current one --- */
	g_assert_false(lf_ui_manager_switch_skin(t->ui, (LfUiSkinKind)99, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
	g_clear_error(&error);
	g_assert_true(LF_IS_UI_SKIN_PLUS(lf_ui_manager_get_skin(t->ui)));

	/* --- closing after the switches works as ever --- */
	g_assert_true(lf_ui_windows_close(t->ui, LF_UI_WINDOW_KIND_PAUSE));
	g_assert_true(lf_ui_windows_close(t->ui, LF_UI_WINDOW_KIND_INVENTORY));
	g_assert_cmpuint(lf_ui_manager_get_frame_count(t->ui), ==, frames);
	g_signal_handlers_disconnect_by_func(t->ui, (gpointer)on_skin_signal, &signal);
}

static void
test_standalone_create(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(GError) error = NULL;
	LfUiFrame *root;

	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);
	ui = lf_ui_manager_new(world.config, world.hooks);

	/* one window on its own: it opens; install then refuses the name */
	root = lf_ui_death_screen_create(ui, session, &error);
	g_assert_no_error(error);
	g_assert_nonnull(root);
	g_assert_cmpstr(lf_ui_frame_get_name(root), ==, LF_UI_DEATH_SCREEN_NAME);
	g_assert_true(lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_DEATH));
	g_assert_false(lf_ui_windows_handle_action(ui, "pause"));   /* not installed */
	g_assert_true(lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_DEATH));
	g_assert_false(lf_ui_windows_install(ui, session, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);

	g_clear_object(&ui);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

#define ADD(path, func) g_test_add(path, Win, NULL, win_setup, func, win_teardown)
	ADD("/ui-windows/install", test_install);
	ADD("/ui-windows/open-close", test_open_close);
	ADD("/ui-windows/routing", test_routing);
	ADD("/ui-windows/inventory/layout", test_inventory_layout);
	ADD("/ui-windows/inventory/tabs-modes", test_tabs_modes);
	ADD("/ui-windows/inventory/empty", test_inventory_empty);
	ADD("/ui-windows/inventory/paper-doll-body", test_paper_doll_body);
	ADD("/ui-windows/inventory/items", test_inventory_items);
	ADD("/ui-windows/inventory/enhanced-lists", test_inventory_enhanced_lists);
	ADD("/ui-windows/inventory/hook", test_inventory_hook);
	ADD("/ui-windows/loot", test_loot_window);
	ADD("/ui-windows/pause", test_pause_layout_and_buttons);
	ADD("/ui-windows/save/typing", test_save_window_typing);
	ADD("/ui-windows/save/flow", test_save_window_flow);
	ADD("/ui-windows/death", test_death_screen);
	ADD("/ui-windows/death-spirit", test_death_screen_spirit);
	ADD("/ui-windows/destroyed-parts", test_destroyed_parts);
	ADD("/ui-windows/skins", test_skins);
	ADD("/ui-windows/live-skin-switch", test_live_skin_switch);
	ADD("/ui-windows/script/lf-ui", test_script_ui);
#undef ADD
	g_test_add_func("/ui-windows/outlives-manager", test_outlives_manager);
	g_test_add_func("/ui-windows/standalone-create", test_standalone_create);

	return g_test_run();
}
