/*
 * test-arena2-classic.c - classic saves of the user's own install (M11 U11.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Opt-in (`make test-arena2`): finds SAVE0..SAVE5 beside the ARENA2 of
 * $LIBREFALL_ARENA2 or the autodetected install and imports every slot
 * that holds a game (SAVETREE.DAT and IMAGE.RAW present).  Empty slots
 * are reported and skipped; without any used slot the test skips with a
 * message.  Nothing is written.
 */

#include <librefall.h>

/* lane: until librefall.h includes the classic save headers (docs/design/lane-requests/addons-saves.org) */
#define LIBREFALL_INSIDE
#include "save/classic/lf-classic-save-tree.h"
#include "save/classic/lf-classic-records.h"
#include "save/classic/lf-classic-save-vars.h"
#include "save/classic/lf-classic-saves.h"
#include "save/classic/lf-classic-import.h"
#undef LIBREFALL_INSIDE

static gchar *arena2 = NULL;

/* imports one slot and checks what any real save must satisfy */
static void
import_slot(
	const gchar *saves_dir,
	guint        slot
){
	g_autoptr(LfClassicSave) save = NULL;
	g_autoptr(LfClassicImport) import = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GError) error = NULL;
	const LfClassicCharacter *character;
	gint map_x;
	gint map_y;

	save = lf_classic_save_open(saves_dir, slot, &error);
	g_assert_no_error(error);
	import = lf_classic_import_new(save, &error);
	g_assert_no_error(error);
	character = lf_classic_import_get_character(import);
	g_assert_cmpstr(character->name, !=, "");
	g_assert_cmpint(character->level, >=, 1);
	g_assert_cmpint(character->level, <=, 100);
	g_assert_cmpint(character->race, >=, 1);
	g_assert_cmpint(character->race, <=, 8);
	lf_classic_import_get_map_pixel(import, &map_x, &map_y);
	g_assert_cmpint(map_x, >=, 0);
	g_assert_cmpint(map_y, >=, 0);
	state = lf_classic_import_to_variant(import);
	g_assert_true(g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT));
	g_test_message("SAVE%u \"%s\": %s, level %d, %u items, %u quest records, map pixel %d,%d, "
	               "%s", slot, lf_classic_save_get_name(save), character->name, character->level,
	               lf_classic_import_get_item_count(import),
	               lf_classic_import_get_quest_record_count(import), map_x, map_y,
	               lf_enum_to_nick(LF_TYPE_CLASSIC_ENVIRONMENT,
	                               (gint)lf_classic_import_get_environment(import)));
}

static void
test_import_classic_saves(void)
{
	g_autofree gchar *saves_dir = NULL;
	g_autoptr(GArray) slots = NULL;
	guint i;

	if (arena2 == NULL) {
		g_test_skip("no Daggerfall data (set LIBREFALL_ARENA2 or install it)");
		return;
	}
	saves_dir = lf_classic_saves_find_dir(arena2);
	if (saves_dir == NULL) {
		g_test_skip("no SAVE0..SAVE5 directories beside ARENA2");
		return;
	}
	slots = lf_classic_saves_list(saves_dir);
	if (slots->len == 0) {
		g_test_skip("every classic save slot (SAVE0..SAVE5) is empty; save a classic game "
		            "to test the import");
		return;
	}
	for (i = 0; i < slots->len; i++)
		import_slot(saves_dir, g_array_index(slots, guint, i));
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_autoptr(LfInstallLocator) locator = NULL;
	g_autoptr(LfInstall) install = NULL;

	g_test_init(&argc, &argv, NULL);

	/* resolved before the tests: env var first, then autodetection */
	locator = lf_install_locator_new();
	install = lf_install_locator_resolve(locator, NULL);
	if (install != NULL)
		arena2 = g_strdup(lf_install_get_arena2_path(install));
	else
		g_printerr("# no Daggerfall data found; every test is skipped\n");

	g_test_add_func("/arena2/classic/import", test_import_classic_saves);
	return g_test_run();
}
