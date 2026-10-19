/*
 * test-ui-perks.c - the perks window (G9)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: a full LfSession on the synthetic world (plus the synthetic M3
 * data) and an LfUiManager without a GPU, as tests/test-ui-windows.c.  The
 * window shows the leveling mode, the specialisation and its points, the
 * four arcane perks, the signature spell and the master perks; clicks
 * choose a school, buy a rank and make the next spell the signature.
 */

#include <librefall.h>
#include <libregnum.h>
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"

#include <string.h>

typedef struct {
	LfTsWorld    world;
	gchar       *saves;
	LfSession   *session;
	LfUiManager *ui;
} Win;

static void
win_setup(
	Win           *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;

	(void)data;
	lf_ts_world_setup(&t->world);
	lf_tm_add_m3_data(t->world.arena2);
	t->saves = g_build_filename(t->world.root, "saves", NULL);
	g_object_set(t->world.config, "saves-dir", t->saves, "debug-seed", 5, NULL);
	t->session = lf_ts_world_new_session(&t->world);
	t->ui = lf_ui_manager_new(t->world.config, t->world.hooks);
	g_assert_true(lf_ui_windows_install(t->ui, t->session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(t->ui, 320, 200);
	options = lf_new_game_options_new_from_config(t->world.config);
	g_assert_true(lf_new_game_start(t->session, options, &error));
	g_assert_no_error(error);
}

static void
win_teardown(
	Win           *t,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&t->ui);
	g_clear_object(&t->session);
	g_free(t->saves);
	lf_ts_world_teardown(&t->world);
}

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

static const gchar *
line(
	Win  *t,
	guint row
){
	const gchar *text;

	text = lf_ui_perks_get_line(t->ui, row);
	g_assert_nonnull(text);
	return text;
}

/* the status line, "" when it is empty */
static const gchar *
status(Win *t)
{
	const gchar *text;

	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_PERKS));
	text = lf_ui_perks_get_line(t->ui, 14);
	return text != NULL ? text : "";
}

/* the window opens on the action and closes on it again; no lines while shut */
static void
test_open_close(
	Win           *t,
	gconstpointer  data
){
	(void)data;
	g_assert_null(lf_ui_perks_get_line(t->ui, 0));
	g_assert_false(lf_ui_perks_handle_action(t->ui, "inventory"));
	g_assert_true(lf_ui_perks_handle_action(t->ui, "perks"));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_PERKS));
	g_assert_nonnull(strstr(line(t, 0), "Leveling: classic"));
	g_assert_nonnull(strstr(line(t, 1), "Specialisation: none"));
	g_assert_nonnull(strstr(line(t, 6), "Signature spell: none"));
	g_assert_nonnull(strstr(line(t, 7), "Master perks earned: 0"));
	g_assert_null(lf_ui_perks_get_line(t->ui, LF_UI_PERKS_ROWS));
	click(t, "PerksWindowClose");
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_PERKS));
	g_assert_true(lf_ui_perks_handle_action(t->ui, "perks"));
	g_assert_true(lf_ui_perks_handle_action(t->ui, "perks"));
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_PERKS));
}

/* a click on a school chooses it (once); a click on a perk buys a rank */
static void
test_specialise_and_buy(
	Win           *t,
	gconstpointer  data
){
	LfMastery *mastery;

	(void)data;
	mastery = lf_mastery_get_for_session(t->session);
	g_assert_nonnull(mastery);
	g_assert_true(lf_ui_perks_open(t->ui));

	/* the option is off: the refusal goes to the status line */
	click(t, "PerksWindowSchool0");
	g_assert_cmpint(lf_mastery_get_specialisation(mastery), ==, LF_SPECIALISATION_NONE);
	g_assert_cmpuint(strlen(status(t)), >, 0);

	g_object_set(t->world.config, "progression-specialisations", TRUE, NULL);
	click(t, "PerksWindowSchool2");
	g_assert_cmpint(lf_mastery_get_specialisation(mastery), ==, LF_SPECIALISATION_ILLUSION);
	g_assert_nonnull(strstr(line(t, 1), "Specialisation: illusion"));
	g_assert_nonnull(strstr(line(t, 1), "free of"));
	g_assert_cmpuint(strlen(status(t)), ==, 0);

	/* once: a second school is refused */
	click(t, "PerksWindowSchool0");
	g_assert_cmpint(lf_mastery_get_specialisation(mastery), ==, LF_SPECIALISATION_ILLUSION);
	g_assert_cmpuint(strlen(status(t)), >, 0);

	/* the first perk rank costs a point; the archmage perk needs more spent */
	click(t, "PerksWindowPerk0");
	g_assert_cmpint(lf_mastery_get_perk_rank(mastery, LF_ARCANE_PERK_ECONOMY), ==, 1);
	g_assert_nonnull(strstr(line(t, 2), "economy 1/2"));
	g_assert_false(lf_ui_perks_buy(t->ui, LF_ARCANE_PERK_ARCHMAGE));
	g_assert_cmpuint(strlen(status(t)), >, 0);
	g_assert_nonnull(strstr(line(t, 5), "archmage 0/1"));
	g_assert_nonnull(strstr(line(t, 5), "needs 4 spent"));
}

/* the signature button walks the spellbook */
static void
test_signature(
	Win           *t,
	gconstpointer  data
){
	g_autoptr(LfEffectBundleSettings) first = NULL;
	g_autoptr(LfEffectBundleSettings) second = NULL;
	LfMastery *mastery;
	LfSpellbook *book;

	(void)data;
	mastery = lf_mastery_get_for_session(t->session);
	book = lf_entity_get_spellbook(LF_ENTITY(lf_session_get_player(t->session)));
	lf_spellbook_clear(book);
	g_assert_true(lf_ui_perks_open(t->ui));

	/* an empty book, and the option off */
	click(t, "PerksWindowSignature");
	g_assert_nonnull(strstr(status(t), "spellbook is empty"));

	first = lf_effect_bundle_settings_new(LF_BUNDLE_TYPE_SPELL, LF_EFFECT_TARGET_CASTER, LF_EFFECT_ELEMENT_NONE);
	first->name = g_strdup("Ember Kiss");
	second = lf_effect_bundle_settings_new(LF_BUNDLE_TYPE_SPELL, LF_EFFECT_TARGET_CASTER, LF_EFFECT_ELEMENT_NONE);
	second->name = g_strdup("Frost Hand");
	lf_spellbook_add_spell(book, first);
	lf_spellbook_add_spell(book, second);
	click(t, "PerksWindowSignature");
	g_assert_null(lf_mastery_get_signature(mastery));
	g_assert_cmpuint(strlen(status(t)), >, 0);

	g_object_set(t->world.config, "progression-signature-spells", TRUE, NULL);
	click(t, "PerksWindowSignature");
	g_assert_cmpstr(lf_mastery_get_signature(mastery), ==, "Ember Kiss");
	g_assert_nonnull(strstr(line(t, 6), "Ember Kiss, level 1"));
	click(t, "PerksWindowSignature");
	g_assert_cmpstr(lf_mastery_get_signature(mastery), ==, "Frost Hand");
	click(t, "PerksWindowSignature");
	g_assert_cmpstr(lf_mastery_get_signature(mastery), ==, "Ember Kiss");
}

/* the masters earned are listed */
static void
test_masters(
	Win           *t,
	gconstpointer  data
){
	LfEntity *player;

	(void)data;
	player = LF_ENTITY(lf_session_get_player(t->session));
	g_object_set(t->world.config, "progression-master-perks", TRUE, NULL);
	lf_entity_set_skill(player, LF_SKILL_LOCKPICKING, 100);
	lf_entity_set_skill(player, LF_SKILL_ORCISH, 100);
	g_assert_true(lf_ui_perks_open(t->ui));
	g_assert_nonnull(strstr(line(t, 7), "Master perks earned: 2"));
	/* in the skills' order */
	g_assert_nonnull(strstr(line(t, 8), "Orc Tongue (Orcish)"));
	g_assert_nonnull(strstr(line(t, 9), "Master Key (Lockpicking)"));
	g_assert_null(lf_ui_perks_get_line(t->ui, 10));
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
	g_test_add("/ui-perks/open-close", Win, NULL, win_setup, test_open_close, win_teardown);
	g_test_add("/ui-perks/specialise-and-buy", Win, NULL, win_setup, test_specialise_and_buy, win_teardown);
	g_test_add("/ui-perks/signature", Win, NULL, win_setup, test_signature, win_teardown);
	g_test_add("/ui-perks/masters", Win, NULL, win_setup, test_masters, win_teardown);
	return g_test_run();
}
