/*
 * test-ui-picker.c - the picker window (G7): rows, buttons, a typed line, scrolling
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: a new game's session over the synthetic world, the windows
 * installed on a UI manager, the picker driven through its click and key
 * entry points.
 */

#include <librefall.h>

#include <string.h>

#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"

typedef struct {
	LfTsWorld          world;
	LfSession         *session;
	LfUiManager       *ui;
	LfNewGameOptions  *options;
} Fx;

static void
fx_setup(
	Fx           *f,
	gconstpointer data
){
	g_autoptr(GError) error = NULL;

	(void)data;
	lf_ts_world_setup(&f->world);
	lf_tm_add_m3_data(f->world.arena2);
	f->session = lf_ts_world_new_session(&f->world);
	f->options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, f->options, &error));
	g_assert_no_error(error);
	f->ui = lf_ui_manager_new(f->world.config, f->world.hooks);
	g_assert_true(lf_ui_hud_create(f->ui, f->session, &error));
	g_assert_true(lf_ui_windows_install(f->ui, f->session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(f->ui, 320, 200);
}

static void
fx_teardown(
	Fx           *f,
	gconstpointer data
){
	(void)data;
	g_clear_object(&f->ui);
	g_clear_pointer(&f->options, lf_new_game_options_free);
	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
}

/* what the callback saw */
typedef struct {
	gint   row;
	gint   button;
	gchar *text;
	guint  calls;
	guint  closed;
	gint   answer;        /* TRUE keeps the window open */
	guint  freed;
} Log;

static gboolean
on_pick(
	LfUiManager *ui,
	gint         row,
	gint         button,
	const gchar *text,
	gpointer     user_data
){
	Log *log;

	log = (Log *)user_data;
	log->calls++;
	log->row = row;
	log->button = button;
	g_free(log->text);
	log->text = g_strdup(text);
	if (button == LF_UI_PICKER_CLOSED) {
		log->closed++;
		return FALSE;
	}
	if (button == 1) {
		lf_ui_picker_edit(ui, "Name", "old");
		return TRUE;
	}
	if (button == LF_UI_PICKER_EDITED) {
		static const gchar *const rows[] = { "renamed", "second", NULL };

		lf_ui_picker_set_rows(ui, rows, 0);
		return TRUE;
	}
	return log->answer;
}

static void
log_free(gpointer data)
{
	Log *log;

	log = (Log *)data;
	log->freed++;
}

static const gchar *const buttons[] = { "Pick", "Rename", "Close", NULL };

/* a button ends the picker; the callback is told once and never of the close */
static void
test_pick(
	Fx           *f,
	gconstpointer data
){
	static const gchar *const rows[] = { "one", "two", "three", "four", "five", NULL };
	g_autofree gchar *text = NULL;
	Log log;

	(void)data;
	memset(&log, 0, sizeof(log));
	g_assert_false(lf_ui_windows_is_open(f->ui, LF_UI_WINDOW_KIND_PICKER));
	g_assert_cmpint(lf_ui_picker_get_selected(f->ui), ==, -1);
	g_assert_true(lf_ui_picker_show(f->ui, "Test", rows, 2, buttons, on_pick, &log, log_free));
	g_assert_true(lf_ui_windows_is_open(f->ui, LF_UI_WINDOW_KIND_PICKER));
	g_assert_cmpint(lf_ui_picker_get_selected(f->ui), ==, 2);
	text = lf_ui_picker_get_row_text(f->ui, 4);
	g_assert_cmpstr(text, ==, "five");
	g_assert_null(lf_ui_picker_get_row_text(f->ui, 5));

	/* a row is selected by a click; Down is not shown for five rows */
	g_assert_true(lf_ui_picker_click(f->ui, "Row4"));
	g_assert_cmpint(lf_ui_picker_get_selected(f->ui), ==, 4);
	g_assert_false(lf_ui_picker_click(f->ui, "Down"));
	g_assert_false(lf_ui_picker_click(f->ui, "Row7"));
	g_assert_false(lf_ui_picker_click(f->ui, "Button3"));

	/* Pick: the callback hears row 4, button 0, and closing is its answer (FALSE) */
	log.answer = FALSE;
	g_assert_true(lf_ui_picker_click(f->ui, "Button0"));
	g_assert_cmpuint(log.calls, ==, 1);
	g_assert_cmpint(log.row, ==, 4);
	g_assert_cmpint(log.button, ==, 0);
	g_assert_false(lf_ui_windows_is_open(f->ui, LF_UI_WINDOW_KIND_PICKER));
	g_assert_cmpuint(log.closed, ==, 0);
	g_assert_cmpuint(log.freed, ==, 1);
	g_free(log.text);
}

/* a typed line: the callback asks, the keys type, Enter delivers, Escape leaves */
static void
test_edit(
	Fx           *f,
	gconstpointer data
){
	static const gchar *const rows[] = { "pin", "other", NULL };
	Log log;

	(void)data;
	memset(&log, 0, sizeof(log));
	g_assert_true(lf_ui_picker_show(f->ui, "Pins", rows, 0, buttons, on_pick, &log, log_free));
	g_assert_false(lf_ui_picker_key(f->ui, "a"));

	/* Rename asks for a line starting from "old" */
	g_assert_true(lf_ui_picker_click(f->ui, "Button1"));
	g_assert_true(lf_ui_picker_key(f->ui, "Backspace"));
	g_assert_true(lf_ui_picker_key(f->ui, "i"));
	g_assert_true(lf_ui_picker_key(f->ui, "Space"));
	g_assert_true(lf_ui_picker_key(f->ui, "n"));
	g_assert_true(lf_ui_picker_key(f->ui, "Enter"));
	g_assert_cmpint(log.button, ==, LF_UI_PICKER_EDITED);
	g_assert_cmpstr(log.text, ==, "oli n");
	/* the callback replaced the rows and kept the window */
	g_assert_true(lf_ui_windows_is_open(f->ui, LF_UI_WINDOW_KIND_PICKER));
	{
		g_autofree gchar *text = lf_ui_picker_get_row_text(f->ui, 0);

		g_assert_cmpstr(text, ==, "renamed");
	}
	/* no line is being typed any more */
	g_assert_false(lf_ui_picker_key(f->ui, "a"));

	/* Escape leaves a line unkept */
	g_assert_true(lf_ui_picker_click(f->ui, "Button1"));
	g_assert_true(lf_ui_picker_key(f->ui, "z"));
	g_assert_true(lf_ui_picker_key(f->ui, "Escape"));
	g_assert_cmpint(log.button, ==, 1);

	/* closing without a button tells the callback once; its data goes */
	lf_ui_windows_close(f->ui, LF_UI_WINDOW_KIND_PICKER);
	g_assert_cmpuint(log.closed, ==, 1);
	g_assert_cmpuint(log.freed, ==, 1);
	g_free(log.text);
}

/* more rows than fit: Down and Up scroll, a new picker replaces the old one */
static void
test_scroll(
	Fx           *f,
	gconstpointer data
){
	g_autoptr(GPtrArray) many = NULL;
	g_autofree gchar *text = NULL;
	Log first;
	Log second;
	guint i;

	(void)data;
	memset(&first, 0, sizeof(first));
	memset(&second, 0, sizeof(second));
	many = g_ptr_array_new_with_free_func(g_free);
	for (i = 0; i < 20; i++)
		g_ptr_array_add(many, g_strdup_printf("row %u", i));
	g_ptr_array_add(many, NULL);
	g_assert_true(lf_ui_picker_show(f->ui, "Many", (const gchar * const *)many->pdata, 0, buttons, on_pick,
	                                &first, log_free));
	g_assert_false(lf_ui_picker_click(f->ui, "Up"));
	g_assert_true(lf_ui_picker_click(f->ui, "Down"));
	/* the first shown row is now row 5 and a click selects it */
	g_assert_true(lf_ui_picker_click(f->ui, "Row0"));
	g_assert_cmpint(lf_ui_picker_get_selected(f->ui), ==, 5);
	g_assert_true(lf_ui_picker_click(f->ui, "Up"));
	g_assert_true(lf_ui_picker_click(f->ui, "Row0"));
	g_assert_cmpint(lf_ui_picker_get_selected(f->ui), ==, 0);

	/* another picker: the first hears it close, its data is freed */
	g_assert_true(lf_ui_picker_show(f->ui, "Again", (const gchar * const *)many->pdata, 1, buttons, on_pick,
	                                &second, log_free));
	g_assert_cmpuint(first.closed, ==, 1);
	g_assert_cmpuint(first.freed, ==, 1);
	g_assert_cmpuint(second.calls, ==, 0);
	g_assert_cmpint(lf_ui_picker_get_selected(f->ui), ==, 1);
	lf_ui_windows_close(f->ui, LF_UI_WINDOW_KIND_PICKER);
	g_assert_cmpuint(second.closed, ==, 1);
	g_free(first.text);
	g_free(second.text);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add("/ui-picker/pick", Fx, NULL, fx_setup, test_pick, fx_teardown);
	g_test_add("/ui-picker/edit", Fx, NULL, fx_setup, test_edit, fx_teardown);
	g_test_add("/ui-picker/scroll", Fx, NULL, fx_setup, test_scroll, fx_teardown);
	return g_test_run();
}
