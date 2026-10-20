/*
 * test-box-layout.c - multibox layouts: the solver for the player's
 *                     2560x2880 monitor with 2 .. 10 boxes, the 16:9,
 *                     21:9 and 32:9 ones, two monitors, the choice by
 *                     resolution, YAML round trips and errors (M22, U22.3)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: pure arithmetic and YAML in temporary directories.
 */

#include <librefall.h>

#include <string.h>
#include <glib/gstdio.h>

/* ------------------------------------------------------------------ */
/* Helpers                                                            */

static GPtrArray *
one_output(
	gint width,
	gint height
){
	GPtrArray *outputs;
	LfBoxOutput *output;

	outputs = g_ptr_array_new_with_free_func((GDestroyNotify)lf_box_output_free);
	output = lf_box_output_new("DP-1", 0, 0, width, height);
	output->focused = TRUE;
	g_ptr_array_add(outputs, output);
	return outputs;
}

static const LfBoxSlot *
slot_at(
	GPtrArray *slots,
	guint      i
){
	return (const LfBoxSlot *)g_ptr_array_index(slots, i);
}

static gboolean
overlaps(
	const LfBoxRect *a,
	const LfBoxRect *b
){
	return a->x < b->x + b->width && b->x < a->x + a->width &&
	       a->y < b->y + b->height && b->y < a->y + a->height;
}

/* every slot inside its output, none overlapping another */
static void
assert_tiles(
	GPtrArray *slots,
	GPtrArray *outputs
){
	guint i;
	guint k;

	for (i = 0; i < slots->len; i++) {
		const LfBoxSlot *slot;
		const LfBoxOutput *output;

		slot = slot_at(slots, i);
		output = NULL;
		for (k = 0; k < outputs->len; k++) {
			if (g_strcmp0(((const LfBoxOutput *)g_ptr_array_index(outputs, k))->name, slot->output) == 0)
				output = (const LfBoxOutput *)g_ptr_array_index(outputs, k);
		}
		g_assert_nonnull(output);
		g_assert_cmpuint(slot->index, ==, i);
		g_assert_cmpint(slot->frame.width, >=, 16);
		g_assert_cmpint(slot->frame.height, >=, 16);
		g_assert_cmpint(slot->frame.x, >=, output->area.x);
		g_assert_cmpint(slot->frame.y, >=, output->area.y);
		g_assert_cmpint(slot->frame.x + slot->frame.width, <=, output->area.x + output->area.width);
		g_assert_cmpint(slot->frame.y + slot->frame.height, <=, output->area.y + output->area.height);
		for (k = 0; k < i; k++)
			g_assert_false(overlaps(&slot->frame, &slot_at(slots, k)->frame));
	}
}

static LfBoxLayout *
builtin(
	LfBoxLayoutSet *set,
	const gchar    *name
){
	LfBoxLayout *layout;

	layout = lf_box_layout_set_lookup(set, name);
	g_assert_nonnull(layout);
	g_assert_true(lf_box_layout_get_builtin(layout));
	return layout;
}

/* ------------------------------------------------------------------ */
/* The player's 2560x2880 monitor                                     */

static void
test_tall_counts(void)
{
	g_autoptr(LfBoxLayoutSet) set = NULL;
	g_autoptr(GPtrArray) outputs = NULL;
	LfBoxLayout *layout;
	guint count;

	set = lf_box_layout_set_new();
	outputs = one_output(2560, 2880);
	/* chosen by its aspect ratio for any count it holds */
	for (count = 1; count <= 10; count++) {
		layout = lf_box_layout_set_select(set, (const LfBoxOutput *)g_ptr_array_index(outputs, 0), 1, count);
		g_assert_nonnull(layout);
		g_assert_cmpstr(lf_box_layout_get_name(layout), ==, "tall-16x18");
	}
	layout = builtin(set, "tall-16x18");
	g_assert_cmpuint(lf_box_layout_get_capacity(layout), ==, 10);

	for (count = 2; count <= 10; count++) {
		g_autoptr(GPtrArray) slots = NULL;
		g_autoptr(GError) error = NULL;
		g_autoptr(GHashTable) rows = NULL;
		guint others;
		guint expected_rows;
		guint i;

		slots = lf_box_layout_solve(layout, outputs, count, &error);
		g_assert_no_error(error);
		g_assert_cmpuint(slots->len, ==, count);
		assert_tiles(slots, outputs);

		/* the main window: the bottom half, the gap above it */
		g_assert_cmpint(slot_at(slots, 0)->frame.x, ==, 0);
		g_assert_cmpint(slot_at(slots, 0)->frame.y, ==, 1442);
		g_assert_cmpint(slot_at(slots, 0)->frame.width, ==, 2560);
		g_assert_cmpint(slot_at(slots, 0)->frame.height, ==, 1438);
		g_assert_cmpfloat(slot_at(slots, 0)->scale, ==, 1.0);
		g_assert_cmpint(slot_at(slots, 0)->fps, ==, 0);

		/* the others: the top half in ceil(n / 3) rows, spread evenly */
		others = count - 1;
		expected_rows = (others + 2) / 3;
		rows = g_hash_table_new(g_direct_hash, g_direct_equal);
		for (i = 1; i < count; i++) {
			const LfBoxSlot *slot;
			guint in_row;

			slot = slot_at(slots, i);
			g_assert_cmpint(slot->frame.y + slot->frame.height, <=, 1440);
			g_assert_cmpfloat(slot->scale, ==, 0.5);
			g_assert_cmpint(slot->fps, ==, 30);
			in_row = GPOINTER_TO_UINT(g_hash_table_lookup(rows, GINT_TO_POINTER(slot->frame.y)));
			g_hash_table_replace(rows, GINT_TO_POINTER(slot->frame.y), GUINT_TO_POINTER(in_row + 1));
		}
		g_assert_cmpuint(g_hash_table_size(rows), ==, expected_rows);
		{
			GHashTableIter iter;
			gpointer value;

			g_hash_table_iter_init(&iter, rows);
			while (g_hash_table_iter_next(&iter, NULL, &value)) {
				guint in_row;

				in_row = GPOINTER_TO_UINT(value);
				/* evenly: no row holds more than one more than another */
				g_assert_cmpuint(in_row, <=, 3);
				g_assert_cmpuint(in_row, >=, others / expected_rows);
				g_assert_cmpuint(in_row, <=, (others + expected_rows - 1) / expected_rows);
			}
		}
	}
}

static void
test_tall_ten(void)
{
	g_autoptr(LfBoxLayoutSet) set = NULL;
	g_autoptr(GPtrArray) outputs = NULL;
	g_autoptr(GPtrArray) slots = NULL;
	g_autoptr(GError) error = NULL;
	static const gint xs[3] = { 0, 853, 1706 };
	static const gint ys[3] = { 0, 480, 960 };
	guint i;

	set = lf_box_layout_set_new();
	outputs = one_output(2560, 2880);
	slots = lf_box_layout_solve(builtin(set, "tall-16x18"), outputs, 10, &error);
	g_assert_no_error(error);

	/* 1 main + a 3x3 grid on top: 853/854 x 480 cells less the gaps */
	for (i = 0; i < 9; i++) {
		const LfBoxSlot *slot;
		gint column;
		gint row;

		slot = slot_at(slots, i + 1);
		column = (gint)(i % 3);
		row = (gint)(i / 3);
		g_assert_cmpint(slot->frame.x, ==, xs[column] + (column > 0 ? 2 : 0));
		g_assert_cmpint(slot->frame.y, ==, ys[row] + (row > 0 ? 2 : 0));
		g_assert_cmpint(slot->frame.height, ==, 480 - (row > 0 ? 2 : 0) - 2);
		g_assert_cmpint(slot->frame.width, >=, 849);
		g_assert_cmpint(slot->frame.width, <=, 852);
		g_assert_cmpstr(slot->output, ==, "DP-1");
	}

	/* 4 boxes: the main one and 3 in one row */
	g_clear_pointer(&slots, g_ptr_array_unref);
	slots = lf_box_layout_solve(builtin(set, "tall-16x18"), outputs, 4, &error);
	g_assert_no_error(error);
	for (i = 1; i < 4; i++) {
		g_assert_cmpint(slot_at(slots, i)->frame.y, ==, 0);
		g_assert_cmpint(slot_at(slots, i)->frame.height, ==, 1438);
	}
	/* 7 boxes: two rows of 3 */
	g_clear_pointer(&slots, g_ptr_array_unref);
	slots = lf_box_layout_solve(builtin(set, "tall-16x18"), outputs, 7, &error);
	g_assert_no_error(error);
	g_assert_cmpint(slot_at(slots, 3)->frame.y, ==, 0);
	g_assert_cmpint(slot_at(slots, 4)->frame.y, ==, 722);
	g_assert_cmpint(slot_at(slots, 6)->frame.width, ==, slot_at(slots, 3)->frame.width);

	/* more than it holds */
	g_assert_null(lf_box_layout_solve(builtin(set, "tall-16x18"), outputs, 11, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

/* ------------------------------------------------------------------ */
/* 16:9, ultrawide, superwide, two monitors                           */

static void
test_wide(void)
{
	static const gint sizes[][2] = { { 2560, 1440 }, { 1920, 1080 }, { 3840, 2160 } };
	g_autoptr(LfBoxLayoutSet) set = NULL;
	guint i;

	set = lf_box_layout_set_new();
	for (i = 0; i < G_N_ELEMENTS(sizes); i++) {
		g_autoptr(GPtrArray) outputs = NULL;
		g_autoptr(GPtrArray) slots = NULL;
		g_autoptr(GError) error = NULL;
		LfBoxLayout *layout;
		gint cell_width;
		gint cell_height;
		guint k;

		outputs = one_output(sizes[i][0], sizes[i][1]);
		layout = lf_box_layout_set_select(set, (const LfBoxOutput *)g_ptr_array_index(outputs, 0), 1, 10);
		g_assert_nonnull(layout);
		g_assert_cmpstr(lf_box_layout_get_name(layout), ==, "wide-16x9");
		slots = lf_box_layout_solve(layout, outputs, 10, &error);
		g_assert_no_error(error);
		assert_tiles(slots, outputs);
		/* the main window: the top left four fifths */
		g_assert_cmpint(slot_at(slots, 0)->frame.x, ==, 0);
		g_assert_cmpint(slot_at(slots, 0)->frame.y, ==, 0);
		g_assert_cmpint(slot_at(slots, 0)->frame.width, ==, sizes[i][0] * 4 / 5 - 2);
		/* the others: 16:9 cells of a fifth, 4 in the column, 5 in the row */
		cell_width = sizes[i][0] / 5;
		cell_height = sizes[i][1] / 5;
		for (k = 1; k <= 4; k++)
			g_assert_cmpint(slot_at(slots, k)->frame.x, >=, sizes[i][0] * 4 / 5);
		for (k = 5; k <= 9; k++)
			g_assert_cmpint(slot_at(slots, k)->frame.y, >=, sizes[i][1] * 4 / 5);
		for (k = 1; k <= 9; k++) {
			g_assert_cmpint(slot_at(slots, k)->frame.width, >=, cell_width - 5);
			g_assert_cmpint(slot_at(slots, k)->frame.width, <=, cell_width);
			g_assert_cmpint(slot_at(slots, k)->frame.height, >=, cell_height - 5);
			g_assert_cmpint(slot_at(slots, k)->frame.height, <=, cell_height);
		}
	}
}

static void
test_ultrawide(void)
{
	g_autoptr(LfBoxLayoutSet) set = NULL;
	g_autoptr(GPtrArray) uw = NULL;
	g_autoptr(GPtrArray) sw = NULL;
	g_autoptr(GPtrArray) slots = NULL;
	g_autoptr(GError) error = NULL;
	LfBoxLayout *layout;
	guint i;

	set = lf_box_layout_set_new();

	/* 21:9: the left three quarters, the others two abreast */
	uw = one_output(3440, 1440);
	layout = lf_box_layout_set_select(set, (const LfBoxOutput *)g_ptr_array_index(uw, 0), 1, 6);
	g_assert_cmpstr(lf_box_layout_get_name(layout), ==, "ultrawide-21x9");
	slots = lf_box_layout_solve(layout, uw, 6, &error);
	g_assert_no_error(error);
	assert_tiles(slots, uw);
	g_assert_cmpint(slot_at(slots, 0)->frame.width, ==, 2580 - 2);
	for (i = 1; i < 6; i++)
		g_assert_cmpint(slot_at(slots, i)->frame.x, >=, 2580);

	/* 32:9: the left half, 3 rows of 3 on the right with 10 boxes */
	g_clear_pointer(&slots, g_ptr_array_unref);
	sw = one_output(5120, 1440);
	layout = lf_box_layout_set_select(set, (const LfBoxOutput *)g_ptr_array_index(sw, 0), 1, 10);
	g_assert_cmpstr(lf_box_layout_get_name(layout), ==, "superwide-32x9");
	slots = lf_box_layout_solve(layout, sw, 10, &error);
	g_assert_no_error(error);
	assert_tiles(slots, sw);
	g_assert_cmpint(slot_at(slots, 0)->frame.width, ==, 2560 - 2);
	g_assert_cmpint(slot_at(slots, 0)->frame.height, ==, 1440);
	g_assert_cmpint(slot_at(slots, 9)->frame.y, ==, 962);

	/* an odd monitor gets the fallback */
	{
		g_autoptr(GPtrArray) square = NULL;

		square = one_output(1280, 1024);
		layout = lf_box_layout_set_select(set, (const LfBoxOutput *)g_ptr_array_index(square, 0), 1, 10);
		g_assert_cmpstr(lf_box_layout_get_name(layout), ==, "fallback");
	}
}

static void
test_dual_monitor(void)
{
	g_autoptr(LfBoxLayoutSet) set = NULL;
	g_autoptr(GPtrArray) outputs = NULL;
	g_autoptr(GPtrArray) slots = NULL;
	g_autoptr(GError) error = NULL;
	LfBoxLayout *layout;
	guint i;

	set = lf_box_layout_set_new();
	outputs = g_ptr_array_new_with_free_func((GDestroyNotify)lf_box_output_free);
	g_ptr_array_add(outputs, lf_box_output_new("DP-1", 0, 30, 2560, 1410));
	g_ptr_array_add(outputs, lf_box_output_new("HDMI-A-1", 2560, 0, 1920, 1080));
	layout = builtin(set, "dual-monitor");
	g_assert_cmpuint(lf_box_layout_get_outputs_needed(layout), ==, 2);
	/* never chosen automatically */
	g_assert_cmpint(lf_box_layout_match(layout, (const LfBoxOutput *)g_ptr_array_index(outputs, 0), 2, 10), ==, -1);

	slots = lf_box_layout_solve(layout, outputs, 10, &error);
	g_assert_no_error(error);
	assert_tiles(slots, outputs);
	/* the main window fills the first output's area (below its bar) */
	g_assert_cmpstr(slot_at(slots, 0)->output, ==, "DP-1");
	g_assert_cmpint(slot_at(slots, 0)->frame.x, ==, 0);
	g_assert_cmpint(slot_at(slots, 0)->frame.y, ==, 30);
	g_assert_cmpint(slot_at(slots, 0)->frame.width, ==, 2560);
	g_assert_cmpint(slot_at(slots, 0)->frame.height, ==, 1410);
	/* the others on the second, three abreast */
	for (i = 1; i < 10; i++) {
		g_assert_cmpstr(slot_at(slots, i)->output, ==, "HDMI-A-1");
		g_assert_cmpint(slot_at(slots, i)->frame.x, >=, 2560);
	}
	g_assert_cmpint(slot_at(slots, 1)->frame.y, ==, slot_at(slots, 3)->frame.y);
	g_assert_cmpint(slot_at(slots, 4)->frame.y, >, slot_at(slots, 3)->frame.y);

	/* one output is not enough */
	g_ptr_array_set_size(outputs, 1);
	g_assert_null(lf_box_layout_solve(layout, outputs, 4, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

/* ------------------------------------------------------------------ */
/* YAML                                                               */

static void
test_round_trip(void)
{
	g_autoptr(LfBoxLayoutSet) set = NULL;
	g_auto(GStrv) names = NULL;
	guint i;

	set = lf_box_layout_set_new();
	names = lf_box_layout_set_list_names(set);
	g_assert_cmpuint(g_strv_length(names), ==, 6);
	g_assert_cmpstr(names[0], ==, "dual-monitor");
	for (i = 0; names[i] != NULL; i++) {
		g_autoptr(LfBoxLayout) again = NULL;
		g_autoptr(GError) error = NULL;
		g_autofree gchar *yaml = NULL;
		g_autofree gchar *twice = NULL;
		LfBoxLayout *layout;

		layout = lf_box_layout_set_lookup(set, names[i]);
		g_assert_nonnull(lf_box_layout_builtin_source(names[i]));
		yaml = lf_box_layout_to_yaml(layout);
		again = lf_box_layout_new_from_yaml(yaml, -1, "round-trip", &error);
		g_assert_no_error(error);
		g_assert_true(lf_box_layout_equal(layout, again));
		twice = lf_box_layout_to_yaml(again);
		g_assert_cmpstr(yaml, ==, twice);
	}
}

static void
test_user_layouts(void)
{
	g_autoptr(LfBoxLayoutSet) set = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) outputs = NULL;
	g_autoptr(GPtrArray) slots = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *mine = NULL;
	g_autofree gchar *override = NULL;
	g_autofree gchar *bad = NULL;
	LfBoxLayout *layout;

	dir = g_dir_make_tmp("lf-box-layouts-XXXXXX", &error);
	g_assert_no_error(error);
	mine = g_build_filename(dir, "mine.yaml", NULL);
	override = g_build_filename(dir, "tall.yaml", NULL);
	/* a layout for exactly 2560x2880: wins over the built-in's aspect */
	g_assert_true(g_file_set_contents(mine,
		"name: mine\n"
		"match: { resolution: 2560x2880 }\n"
		"margin: 10\n"
		"main: { region: [0, 0, 1, 0.75] }\n"
		"others:\n"
		"  - { region: [0, 0.75, 1, 0.25], cells: fit, rows: 1, align: center, scale: 0.4, fps: 20 }\n",
		-1, NULL));
	/* the same name as a built-in replaces it */
	g_assert_true(g_file_set_contents(override,
		"name: wide-16x9\n"
		"match: { aspect: \"16:9\" }\n"
		"main: { region: [0, 0, 0.5, 1] }\n"
		"others: [ { region: [0.5, 0, 0.5, 1], columns: 2 } ]\n", -1, NULL));

	set = lf_box_layout_set_new();
	g_assert_cmpint(lf_box_layout_set_load_directory(set, dir, &error), ==, 2);
	g_assert_no_error(error);
	layout = lf_box_layout_set_lookup(set, "wide-16x9");
	g_assert_false(lf_box_layout_get_builtin(layout));
	g_assert_cmpstr(lf_box_layout_get_origin(layout), ==, override);

	outputs = one_output(2560, 2880);
	layout = lf_box_layout_set_select(set, (const LfBoxOutput *)g_ptr_array_index(outputs, 0), 1, 5);
	g_assert_cmpstr(lf_box_layout_get_name(layout), ==, "mine");
	slots = lf_box_layout_solve(layout, outputs, 5, &error);
	g_assert_no_error(error);
	assert_tiles(slots, outputs);
	/* the margin off the edges, one row of 4 */
	g_assert_cmpint(slot_at(slots, 0)->frame.x, ==, 10);
	g_assert_cmpint(slot_at(slots, 0)->frame.y, ==, 10);
	g_assert_cmpint(slot_at(slots, 1)->frame.y, ==, slot_at(slots, 4)->frame.y);
	g_assert_cmpfloat(slot_at(slots, 2)->scale, ==, 0.4);
	g_assert_cmpint(slot_at(slots, 2)->fps, ==, 20);

	/* a directory with one bad file adds nothing */
	bad = g_build_filename(dir, "zz-bad.yaml", NULL);
	g_assert_true(g_file_set_contents(bad, "name: zz\nmain: { region: [0, 0, 2, 1] }\n", -1, NULL));
	g_clear_object(&set);
	set = lf_box_layout_set_new();
	g_assert_cmpint(lf_box_layout_set_load_directory(set, dir, &error), ==, -1);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_nonnull(strstr(error->message, "zz-bad.yaml"));
	g_assert_null(lf_box_layout_set_lookup(set, "mine"));
	g_assert_true(lf_box_layout_get_builtin(lf_box_layout_set_lookup(set, "wide-16x9")));
	g_clear_error(&error);

	/* a missing directory has none */
	g_assert_cmpint(lf_box_layout_set_load_directory(set, "/nonexistent/lf-layouts", &error), ==, 0);
	g_assert_no_error(error);

	g_unlink(mine);
	g_unlink(override);
	g_unlink(bad);
	g_rmdir(dir);
}

static void
test_errors(void)
{
	static const struct {
		const gchar *yaml;
		const gchar *says;
	} cases[] = {
		{ "name: x\nmain: { region: [0, 0, 1, 1] }\ncolour: red\n", "unknown key 'colour'" },
		{ "name: ../x\nmain: { region: [0, 0, 1, 1] }\n", "name" },
		{ "main: { region: [0, 0, 1, 1] }\n", "name" },
		{ "name: x\n", "main" },
		{ "name: x\nmain: { region: [0, 0, 1] }\n", "region" },
		{ "name: x\nmain: { region: [0, 0, 1.5, 1] }\n", "outside 0 .. 1" },
		{ "name: x\nmain: { region: [0.5, 0, 0.75, 1] }\n", "past the output" },
		{ "name: x\nmain: { region: [0, 0, 0, 1] }\n", "above 0" },
		{ "name: x\nmain: { region: [0, 0, one, 1] }\n", "region[2]" },
		{ "name: x\nmain: { region: [0, 0, 1, 1], scale: 2 }\n", "scale" },
		{ "name: x\nmain: { region: [0, 0, 1, 1], cells: fit }\n", "unknown key 'cells'" },
		{ "name: x\nmain: { region: [0, 0, 1, 1] }\nothers: [ { region: [0, 0, 1, 1], cells: fixed } ]\n",
		  "columns and rows" },
		{ "name: x\nmain: { region: [0, 0, 1, 1] }\nothers: [ { region: [0, 0, 1, 1], cells: grid } ]\n",
		  "fit or fixed" },
		{ "name: x\nmain: { region: [0, 0, 1, 1] }\nothers: { region: [0, 0, 1, 1] }\n", "list" },
		{ "name: x\nmain: { region: [0, 0, 1, 1], output: 1 }\n", "match.outputs" },
		{ "name: x\nmatch: { aspect: wide }\nmain: { region: [0, 0, 1, 1] }\n", "W:H" },
		{ "name: x\nmatch: { resolution: 2560 }\nmain: { region: [0, 0, 1, 1] }\n", "WIDTHxHEIGHT" },
		{ "name: x\nmatch: { aspect-min: 3, aspect-max: 2 }\nmain: { region: [0, 0, 1, 1] }\n", "aspect-min" },
		{ "name: x\ngap: 1.5\nmain: { region: [0, 0, 1, 1] }\n", "whole number" },
		{ "- not\n- a mapping\n", "mapping" },
		{ "name: [unclosed\n", "x.yaml" }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(cases); i++) {
		g_autoptr(GError) error = NULL;
		g_autoptr(LfBoxLayout) layout = NULL;

		layout = lf_box_layout_new_from_yaml(cases[i].yaml, -1, "x.yaml", &error);
		g_assert_null(layout);
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		if (strstr(error->message, cases[i].says) == NULL)
			g_error("case %u: '%s' does not say '%s'", i, error->message, cases[i].says);
		g_assert_true(g_str_has_prefix(error->message, "x.yaml: "));
	}

	/* an unreadable file */
	{
		g_autoptr(GError) error = NULL;

		g_assert_null(lf_box_layout_new_from_file("/nonexistent/lf-layout.yaml", &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_IO);
	}

	/* a layout whose windows come out too small */
	{
		g_autoptr(GError) error = NULL;
		g_autoptr(LfBoxLayout) layout = NULL;
		g_autoptr(GPtrArray) outputs = NULL;

		layout = lf_box_layout_new_from_yaml("name: tiny\nmain: { region: [0, 0, 0.001, 1] }\n", -1, NULL, &error);
		g_assert_no_error(error);
		outputs = one_output(1920, 1080);
		g_assert_null(lf_box_layout_solve(layout, outputs, 1, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
		/* no room for others */
		g_assert_null(lf_box_layout_solve(layout, outputs, 2, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
}

static void
test_titles(void)
{
	g_assert_cmpuint(lf_box_title_box("librefall-box-4 - Aela"), ==, 4);
	g_assert_cmpuint(lf_box_title_box("librefall-box-10"), ==, 10);
	g_assert_cmpuint(lf_box_title_box("librefall-box-1 "), ==, 1);
	g_assert_cmpuint(lf_box_title_box("librefall-box-1x"), ==, 0);
	g_assert_cmpuint(lf_box_title_box("librefall-box-"), ==, 0);
	g_assert_cmpuint(lf_box_title_box("librefall"), ==, 0);
	g_assert_cmpuint(lf_box_title_box(NULL), ==, 0);
}

static void
test_screen(void)
{
	g_autoptr(GPtrArray) outputs = NULL;
	g_autoptr(GError) error = NULL;

	outputs = lf_box_parse_screen("2560x2880,1920x1080", &error);
	g_assert_no_error(error);
	g_assert_cmpuint(outputs->len, ==, 2);
	g_assert_cmpint(((LfBoxOutput *)g_ptr_array_index(outputs, 1))->area.x, ==, 2560);
	g_assert_true(((LfBoxOutput *)g_ptr_array_index(outputs, 0))->focused);
	g_clear_pointer(&outputs, g_ptr_array_unref);
	outputs = lf_box_parse_screen(NULL, &error);
	g_assert_cmpint(((LfBoxOutput *)g_ptr_array_index(outputs, 0))->area.width, ==, 1920);
	g_clear_pointer(&outputs, g_ptr_array_unref);
	g_assert_null(lf_box_parse_screen("big", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/box-layout/tall-counts", test_tall_counts);
	g_test_add_func("/box-layout/tall-ten", test_tall_ten);
	g_test_add_func("/box-layout/wide", test_wide);
	g_test_add_func("/box-layout/ultrawide", test_ultrawide);
	g_test_add_func("/box-layout/dual-monitor", test_dual_monitor);
	g_test_add_func("/box-layout/round-trip", test_round_trip);
	g_test_add_func("/box-layout/user-layouts", test_user_layouts);
	g_test_add_func("/box-layout/errors", test_errors);
	g_test_add_func("/box-layout/titles", test_titles);
	g_test_add_func("/box-layout/screen", test_screen);
	return g_test_run();
}
