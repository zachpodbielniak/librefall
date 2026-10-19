/*
 * test-magic-windows.c - the M5 magic windows and HUD icons (U5.4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: a full LfSession on the synthetic world of lf-test-session
 * with the synthetic M3 classes, the M5 SPELLS.STD / MAGIC.DEF and the
 * windows' synthetic art; the player is the quick-start class.  The
 * windows run on an LfUiManager without a GPU at the 320x200 canvas and
 * are driven as the player drives them: lf_ui_button_click() on the
 * named frames, lf_ui_manager_key() for typing.  Item tests use the
 * synthetic item templates of lf-test-items (ingredients, a recipe
 * sheet, a potion bottle) and a test enchantment effect class.
 *
 * Potions, enchanting and magic item use are U5.5's: the tests check
 * that the window shows exactly what the API answers
 * (lf_potion_find_recipe(), lf_enchant_get_settings_cost(), ...) and
 * never leaves a half-done state.  The full effect registry offers more
 * groups and powers than a picker's nine rows, so rows are found by
 * label, scrolling with the picker's arrow (picker_find()).
 */

#include <librefall.h>
#include <libregnum.h>
#include "fixtures/lf-test-items.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m5.h"
#include "fixtures/lf-test-session.h"

#include <string.h>

typedef struct {
	LfTsWorld    world;
	LfSession   *session;
	LfPlayer    *player;      /* borrowed from the session */
	LfUiManager *ui;
	GPtrArray   *messages;    /* the session's HUD messages */
} Mw;

/* ------------------------------------------------------------------ */
/* fixture                                                             */
/* ------------------------------------------------------------------ */

static void
on_message(
	LfSession   *session,
	const gchar *text,
	gpointer     user_data
){
	Mw *t;

	(void)session;
	t = (Mw *)user_data;
	g_ptr_array_add(t->messages, g_strdup(text));
}

static void
mw_setup(
	Mw            *t,
	gconstpointer  data
){
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(GError) error = NULL;
	GPtrArray *classes;
	LfCareer *career;

	(void)data;
	lf_ts_world_setup(&t->world);
	lf_tm_add_m3_data(t->world.arena2);
	lf_tm5_add_m5_data(t->world.arena2);
	lf_tm5_add_window_art(t->world.arena2);
	g_object_set(t->world.config, "debug-spellmaker-anywhere", TRUE, NULL);
	t->session = lf_ts_world_new_session(&t->world);

	classes = lf_session_get_classes(t->session);
	g_assert_nonnull(classes);
	career = (LfCareer *)g_ptr_array_index(classes, LF_TM_QUICK_CLASS_INDEX);
	player = lf_player_new_quick("Tester", career, NULL, lf_session_get_random(t->session));
	lf_session_set_player(t->session, player);
	t->player = lf_session_get_player(t->session);
	/* the quick start's pocket money would hide the gold checks */
	lf_entity_set_gold(LF_ENTITY(t->player), 0);

	t->messages = g_ptr_array_new_with_free_func(g_free);
	g_signal_connect(t->session, "message", G_CALLBACK(on_message), t);

	t->ui = lf_ui_manager_new(t->world.config, t->world.hooks);
	g_assert_true(lf_ui_windows_install(t->ui, t->session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(t->ui, 320, 200);
}

static void
mw_teardown(
	Mw            *t,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&t->ui);
	g_clear_object(&t->session);
	g_clear_pointer(&t->messages, g_ptr_array_unref);
	lf_ts_world_teardown(&t->world);
}

/* ------------------------------------------------------------------ */
/* helpers                                                             */
/* ------------------------------------------------------------------ */

static LfUiFrame *
frame_of(
	Mw          *t,
	const gchar *name
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(t->ui, name);
	if (frame == NULL)
		g_error("no frame %s", name);
	return frame;
}

static const gchar *
text_of(
	Mw          *t,
	const gchar *name
){
	LfUiFrame *frame;

	frame = frame_of(t, name);
	if (LF_IS_UI_BUTTON(frame))
		return lf_ui_button_get_text(LF_UI_BUTTON(frame));
	return lf_ui_font_string_get_text(LF_UI_FONT_STRING(frame));
}

static const gchar *
source_of(
	Mw          *t,
	const gchar *name
){
	return lf_ui_texture_get_source(LF_UI_TEXTURE(frame_of(t, name)));
}

/* the black backdrop alpha of a Texture, -1 without one */
static gfloat
backdrop_of(
	Mw          *t,
	const gchar *name
){
	gfloat rgba[4];

	if (!lf_ui_texture_get_backdrop(LF_UI_TEXTURE(frame_of(t, name)), rgba))
		return -1.0f;
	g_assert_cmpfloat(rgba[0] + rgba[1] + rgba[2], ==, 0.0f);
	return rgba[3];
}

static void
click(
	Mw          *t,
	const gchar *name
){
	g_assert_true(lf_ui_button_click(LF_UI_BUTTON(frame_of(t, name)), 0));
}

static gboolean
shown(
	Mw          *t,
	const gchar *name
){
	return lf_ui_frame_is_shown(frame_of(t, name));
}

static void
type_text(
	Mw          *t,
	const gchar *text
){
	gchar key[2];
	const gchar *p;

	for (p = text; *p != '\0'; p++) {
		key[0] = *p;
		key[1] = '\0';
		g_assert_true(lf_ui_manager_key(t->ui, key, TRUE));
	}
}

/* clears a prompt's field by Backspace */
static void
clear_field(Mw *t)
{
	guint i;

	for (i = 0; i < 40; i++)
		lf_ui_manager_key(t->ui, "Backspace", TRUE);
}

static LfEffectRegistry *
registry_of(Mw *t)
{
	return lf_magic_get_registry(lf_session_get_magic(t->session));
}

static LfEffectManager *
effects_of(Mw *t)
{
	return lf_entity_get_effects(LF_ENTITY(t->player));
}

static LfSpellbook *
book_of(Mw *t)
{
	return lf_entity_get_spellbook(LF_ENTITY(t->player));
}

/* the standard spell @id into the player's spellbook */
static LfEffectBundleSettings *
learn(
	Mw   *t,
	gint  id
){
	g_autoptr(LfEffectBundleSettings) spell = NULL;
	g_autoptr(GError) error = NULL;

	spell = lf_effect_registry_classic_spell_settings(registry_of(t), id, &error);
	g_assert_no_error(error);
	g_assert_nonnull(spell);
	lf_spellbook_add_spell(book_of(t), spell);
	return lf_spellbook_get_spell(book_of(t), lf_spellbook_get_count(book_of(t)) - 1);
}

static gint
spell_points(
	Mw                     *t,
	LfEffectBundleSettings *spell
){
	gint points;

	points = 0;
	lf_magic_total_costs(registry_of(t), spell, LF_ENTITY(t->player), NULL, &points);
	return points;
}

static gboolean
text_contains(
	const gchar *text,
	const gchar *needle
){
	return text != NULL && strstr(text, needle) != NULL;
}

/* a template of the synthetic table matching a group (or any group with
 * LF_ITEM_GROUP_NONE) and the ingredient flag; -1 when none */
static gint
find_template(
	LfItemTemplateTable *templates,
	LfItemGroup          group,
	gboolean             ingredient,
	gint                 skip
){
	gint i;
	gint count;

	count = LF_TI_TEMPLATE_COUNT;
	for (i = 0; i < count; i++) {
		const LfItemTemplate *template;

		if (i == skip)
			continue;
		template = lf_item_template_table_get_template(templates, i);
		if (template == NULL || template->is_ingredient != ingredient)
			continue;
		if (group != LF_ITEM_GROUP_NONE &&
		    lf_item_template_table_get_group(templates, i, NULL) != group)
			continue;
		return i;
	}
	return -1;
}

/* a new item of template @index */
static LfItem *
item_of_template(
	LfItemTemplateTable *templates,
	gint                 index
){
	g_autoptr(GError) error = NULL;
	LfItemGroup group;
	gint group_index;
	LfItem *item;

	group = lf_item_template_table_get_group(templates, index, &group_index);
	g_assert_cmpint(group, !=, LF_ITEM_GROUP_NONE);
	item = lf_item_new(templates, group, group_index, &error);
	g_assert_no_error(error);
	g_assert_nonnull(item);
	return item;
}

/* ------------------------------------------------------------------ */
/* the shared helpers                                                  */
/* ------------------------------------------------------------------ */

static void
test_icons_and_text(
	Mw            *t,
	gconstpointer  data
){
	g_autoptr(LfUiSkin) skin = NULL;
	g_autoptr(LfAssets) assets = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfEffectBundleSettings) spell = NULL;
	guint w;
	guint h;

	(void)data;

	/* without a skin the icons are 16x16, the classic 69 */
	spell = lf_effect_registry_classic_spell_settings(registry_of(t), LF_TM5_SPELL_SPARK, NULL);
	g_assert_nonnull(spell);
	lf_spellbook_add_spell(book_of(t), spell);
	g_assert_true(lf_ui_windows_handle_action(t->ui, "spellbook"));
	g_assert_cmpstr(source_of(t, "SpellbookWindowIcon"), ==, "classic:ICON00I0.IMG#112,0,16,16");
	/* target at range: row 2 of the target column; shock: row 3 */
	g_assert_cmpstr(source_of(t, "SpellbookWindowTarget"), ==, "classic:MASK04I0.IMG#0,32,24,16");
	g_assert_cmpstr(source_of(t, "SpellbookWindowElement"), ==,
	                "classic:MASK04I0.IMG#24,48,16,16");
	lf_ui_windows_close(t->ui, LF_UI_WINDOW_KIND_SPELLBOOK);

	/* with the classic skin the atlas decides: 3 rows of 20 icons */
	skin = lf_ui_skin_new(LF_UI_SKIN_KIND_CLASSIC, &error);
	g_assert_no_error(error);
	assets = lf_assets_new(t->world.vfs, t->world.hooks);
	if (!lf_ui_skin_load(skin, assets, &error)) {
		/* no fonts in the fixture world: the art still decodes */
		g_clear_error(&error);
	}
	g_assert_true(lf_ui_skin_classic_get_image_size(LF_UI_SKIN_CLASSIC(skin),
	                                                "classic:ICON00I0.IMG", &w, &h, NULL));
	g_assert_cmpuint(w, ==, LF_TM5_ICON_ATLAS_W);
	g_assert_cmpuint(h, ==, LF_TM5_ICON_ATLAS_H);
	lf_ui_manager_set_skin(t->ui, skin);

	g_assert_true(lf_ui_windows_handle_action(t->ui, "spellbook"));
	g_assert_cmpstr(source_of(t, "SpellbookWindowIcon"), ==, "classic:ICON00I0.IMG#112,0,16,16");
	/* the icon picker offers the 60 icons the atlas holds */
	click(t, "SpellbookWindowIconButton");
	g_assert_true(shown(t, "SpellbookWindowIcons"));
	g_assert_true(shown(t, "SpellbookWindowIcon59"));
	g_assert_false(shown(t, "SpellbookWindowIcon60"));
	g_assert_cmpstr(source_of(t, "SpellbookWindowIcon21Art"), ==,
	                "classic:ICON00I0.IMG#16,16,16,16");
	click(t, "SpellbookWindowIcons");
	g_assert_false(shown(t, "SpellbookWindowIcons"));
	/* the book's art takes its own size */
	{
		gfloat fw;
		gfloat fh;

		lf_ui_frame_get_size(frame_of(t, "SpellbookWindowMain"), &fw, &fh);
		g_assert_cmpfloat(fw, ==, (gfloat)LF_TM5_SPELLBOOK_W);
		g_assert_cmpfloat(fh, ==, (gfloat)LF_TM5_SPELLBOOK_H);
	}
	lf_ui_windows_close(t->ui, LF_UI_WINDOW_KIND_SPELLBOOK);
	lf_ui_manager_set_skin(t->ui, NULL);
}

/* ------------------------------------------------------------------ */
/* the spellbook                                                       */
/* ------------------------------------------------------------------ */

static void
test_spellbook_list(
	Mw            *t,
	gconstpointer  data
){
	g_autofree gchar *row0 = NULL;
	g_autofree gchar *row1 = NULL;
	g_autofree gchar *points = NULL;
	LfEffectBundleSettings *spark;
	LfEffectBundleSettings *balm;
	gfloat rgba[4];

	(void)data;
	spark = learn(t, LF_TM5_SPELL_SPARK);
	balm = learn(t, LF_TM5_SPELL_BALM);
	lf_entity_set_magicka(LF_ENTITY(t->player), lf_entity_get_max_magicka(LF_ENTITY(t->player)));

	/* both keys open it; it starts on the first spell */
	g_assert_true(lf_ui_windows_handle_action(t->ui, "cast-spell"));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_SPELLBOOK));
	g_assert_false(lf_ui_spellbook_window_get_buy_mode(t->ui));
	row0 = g_strdup_printf("%d - Invented Spark", spell_points(t, spark));
	row1 = g_strdup_printf("%d - Invented Balm", spell_points(t, balm));
	g_assert_cmpstr(text_of(t, "SpellbookWindowSpell0"), ==, row0);
	g_assert_cmpstr(text_of(t, "SpellbookWindowSpell1"), ==, row1);
	g_assert_null(text_of(t, "SpellbookWindowSpell2"));
	g_assert_false(lf_ui_button_get_enabled(LF_UI_BUTTON(frame_of(t, "SpellbookWindowSpell2"))));
	points = g_strdup_printf("%d/%d", lf_entity_get_magicka(LF_ENTITY(t->player)),
	                         lf_entity_get_max_magicka(LF_ENTITY(t->player)));
	g_assert_cmpstr(text_of(t, "SpellbookWindowPoints"), ==, points);
	g_assert_null(text_of(t, "SpellbookWindowGold"));
	g_assert_false(shown(t, "SpellbookWindowBuy"));
	g_assert_true(shown(t, "SpellbookWindowDelete"));

	/* the selection: name, effect panels, icons; the selected row in red */
	g_assert_cmpstr(text_of(t, "SpellbookWindowName"), ==, "Invented Spark");
	g_assert_cmpstr(text_of(t, "SpellbookWindowEffect0Group"), ==, "Damage");
	g_assert_cmpstr(text_of(t, "SpellbookWindowEffect0Subgroup"), ==, "Health");
	g_assert_null(text_of(t, "SpellbookWindowEffect1Group"));
	g_assert_true(shown(t, "SpellbookWindowIcon"));
	lf_ui_font_string_get_color(
		lf_ui_button_get_font_string(LF_UI_BUTTON(frame_of(t, "SpellbookWindowSpell0"))), rgba);
	g_assert_cmpfloat_with_epsilon(rgba[0], 162.0f / 255.0f, 0.01f);
	lf_ui_font_string_get_color(
		lf_ui_button_get_font_string(LF_UI_BUTTON(frame_of(t, "SpellbookWindowSpell1"))), rgba);
	g_assert_cmpfloat_with_epsilon(rgba[0], 243.0f / 255.0f, 0.01f);

	/* a click selects: Balm heals the caster */
	click(t, "SpellbookWindowSpell1");
	g_assert_cmpstr(text_of(t, "SpellbookWindowName"), ==, "Invented Balm");
	g_assert_cmpstr(text_of(t, "SpellbookWindowEffect0Group"), ==, "Heal");
	g_assert_cmpstr(source_of(t, "SpellbookWindowTarget"), ==, "classic:MASK04I0.IMG#0,0,24,16");
	/* the arrows step the selection */
	click(t, "SpellbookWindowSpellUp");
	g_assert_cmpstr(text_of(t, "SpellbookWindowName"), ==, "Invented Spark");
	click(t, "SpellbookWindowSpellUp");
	g_assert_cmpstr(text_of(t, "SpellbookWindowName"), ==, "Invented Spark");
	click(t, "SpellbookWindowSpellDown");
	g_assert_cmpstr(text_of(t, "SpellbookWindowName"), ==, "Invented Balm");

	/* an effect panel shows the description (a summary without TEXT.RSC
	 * record), any click closes it */
	click(t, "SpellbookWindowEffect0");
	g_assert_true(shown(t, "SpellbookWindowPopup"));
	g_assert_true(text_contains(text_of(t, "SpellbookWindowPopupText"), "Heal"));
	g_assert_false(shown(t, "SpellbookWindowPopupYes"));
	click(t, "SpellbookWindowSpell0");    /* modal: ignored */
	g_assert_cmpstr(text_of(t, "SpellbookWindowName"), ==, "Invented Balm");
	click(t, "SpellbookWindowPopup");
	g_assert_false(shown(t, "SpellbookWindowPopup"));
	click(t, "SpellbookWindowEffect2");   /* no third effect: nothing */
	g_assert_false(shown(t, "SpellbookWindowPopup"));

	/* unaffordable spells are desaturated */
	lf_ui_windows_close(t->ui, LF_UI_WINDOW_KIND_SPELLBOOK);
	lf_entity_set_magicka(LF_ENTITY(t->player), 0);
	g_assert_true(lf_ui_windows_handle_action(t->ui, "spellbook"));
	lf_ui_font_string_get_color(
		lf_ui_button_get_font_string(LF_UI_BUTTON(frame_of(t, "SpellbookWindowSpell1"))), rgba);
	if (spell_points(t, balm) > 0)
		g_assert_cmpfloat_with_epsilon(rgba[0], 243.0f / 255.0f +
		                               (0.5f - 243.0f / 255.0f) * 0.75f, 0.01f);

	/* the same key closes it */
	g_assert_true(lf_ui_windows_handle_action(t->ui, "spellbook"));
	g_assert_false(lf_ui_windows_any_open(t->ui));
}

static void
test_spellbook_cast(
	Mw            *t,
	gconstpointer  data
){
	LfEffectBundleSettings *spark;
	LfEffectBundleSettings *balm;
	LfEffectBundle *ready;

	(void)data;
	spark = learn(t, LF_TM5_SPELL_SPARK);
	balm = learn(t, LF_TM5_SPELL_BALM);

	/* not enough spell points: the reason shows, the window stays */
	lf_entity_set_magicka(LF_ENTITY(t->player), 0);
	g_assert_true(lf_ui_windows_handle_action(t->ui, "spellbook"));
	if (spell_points(t, spark) > 0) {
		click(t, "SpellbookWindowSpell0");    /* the selection again: use it */
		g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_SPELLBOOK));
		g_assert_true(shown(t, "SpellbookWindowPopup"));
		g_assert_true(text_contains(text_of(t, "SpellbookWindowPopupText"), "spell points"));
		g_assert_null(lf_effect_manager_get_ready_spell(effects_of(t)));
		click(t, "SpellbookWindowPopup");
	}

	/* with the points: the second click readies it and closes the book */
	g_object_set(t->world.config, "debug-unlimited-magicka", TRUE, NULL);
	click(t, "SpellbookWindowSpell1");
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_SPELLBOOK));
	click(t, "SpellbookWindowSpell1");
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_SPELLBOOK));
	ready = lf_effect_manager_get_ready_spell(effects_of(t));
	g_assert_nonnull(ready);
	g_assert_true(lf_effect_bundle_get_settings(ready) == balm);

	/* the Cast button does the same */
	lf_effect_manager_abort_ready_spell(effects_of(t));
	g_assert_true(lf_ui_windows_handle_action(t->ui, "cast-spell"));
	g_assert_cmpstr(text_of(t, "SpellbookWindowCast"), ==, "Cast");
	click(t, "SpellbookWindowCast");
	g_assert_false(lf_ui_windows_any_open(t->ui));
	ready = lf_effect_manager_get_ready_spell(effects_of(t));
	g_assert_nonnull(ready);
	g_assert_true(lf_effect_bundle_get_settings(ready) == spark);

	/* Exit just closes */
	g_assert_true(lf_ui_windows_handle_action(t->ui, "spellbook"));
	click(t, "SpellbookWindowExit");
	g_assert_false(lf_ui_windows_any_open(t->ui));
}

static void
test_spellbook_edit(
	Mw            *t,
	gconstpointer  data
){
	g_autoptr(LfEffectBundleSettings) vampire = NULL;
	LfEffectBundleSettings *spark;
	LfEffectBundleSettings *balm;
	LfEffectBundleSettings *grasp;
	LfUiFrame *field;

	(void)data;
	spark = learn(t, LF_TM5_SPELL_SPARK);
	balm = learn(t, LF_TM5_SPELL_BALM);
	grasp = learn(t, LF_TM5_SPELL_GRASP);
	g_assert_true(lf_ui_windows_handle_action(t->ui, "spellbook"));

	/* Down and Up move the selected spell */
	click(t, "SpellbookWindowMoveDown");
	g_assert_true(lf_spellbook_get_spell(book_of(t), 1) == spark);
	g_assert_cmpstr(text_of(t, "SpellbookWindowName"), ==, "Invented Spark");
	click(t, "SpellbookWindowMoveUp");
	g_assert_true(lf_spellbook_get_spell(book_of(t), 0) == spark);

	/* Sort asks; No changes nothing, Yes sorts by name (Balm, Grasp,
	 * Spark), a second sort of a sorted book goes by cost */
	click(t, "SpellbookWindowSort");
	g_assert_true(shown(t, "SpellbookWindowPopupYes"));
	click(t, "SpellbookWindowPopupNo");
	g_assert_true(lf_spellbook_get_spell(book_of(t), 0) == spark);
	click(t, "SpellbookWindowSort");
	click(t, "SpellbookWindowPopupYes");
	g_assert_true(lf_spellbook_get_spell(book_of(t), 0) == balm);
	g_assert_true(lf_spellbook_get_spell(book_of(t), 1) == grasp);
	g_assert_true(lf_spellbook_get_spell(book_of(t), 2) == spark);
	click(t, "SpellbookWindowSort");
	click(t, "SpellbookWindowPopupYes");
	{
		gint a;
		gint b;
		gint c;

		a = spell_points(t, lf_spellbook_get_spell(book_of(t), 0));
		b = spell_points(t, lf_spellbook_get_spell(book_of(t), 1));
		c = spell_points(t, lf_spellbook_get_spell(book_of(t), 2));
		g_assert_cmpint(a, <=, b);
		g_assert_cmpint(b, <=, c);
	}

	/* renaming types into the prompt (the sort selected the first
	 * spell); the field holds the keys */
	click(t, "SpellbookWindowNameButton");
	g_assert_true(shown(t, "SpellbookWindowPrompt"));
	field = frame_of(t, "SpellbookWindowPromptField");
	g_assert_true(lf_ui_manager_get_focus(t->ui) == field);
	clear_field(t);
	type_text(t, "Zap");
	g_assert_cmpstr(text_of(t, "SpellbookWindowPromptText"), ==, "Zap_");
	g_assert_true(lf_ui_manager_key(t->ui, "Enter", TRUE));
	g_assert_false(shown(t, "SpellbookWindowPrompt"));
	g_assert_null(lf_ui_manager_get_focus(t->ui));
	g_assert_cmpstr(lf_spellbook_get_spell(book_of(t), 0)->name, ==, "Zap");
	g_assert_cmpstr(text_of(t, "SpellbookWindowName"), ==, "Zap");
	/* Escape cancels, a blank name changes nothing */
	click(t, "SpellbookWindowNameButton");
	clear_field(t);
	click(t, "SpellbookWindowPromptOk");
	g_assert_cmpstr(lf_spellbook_get_spell(book_of(t), 0)->name, ==, "Zap");
	click(t, "SpellbookWindowNameButton");
	type_text(t, "xx");
	lf_ui_manager_key(t->ui, "Escape", TRUE);
	g_assert_false(shown(t, "SpellbookWindowPrompt"));
	g_assert_cmpstr(lf_spellbook_get_spell(book_of(t), 0)->name, ==, "Zap");

	/* the icon picker sets the spell's icon */
	click(t, "SpellbookWindowIconButton");
	click(t, "SpellbookWindowIcon5");
	g_assert_false(shown(t, "SpellbookWindowIcons"));
	g_assert_cmpint(lf_spellbook_get_spell(book_of(t), 0)->icon_index, ==, 5);
	g_assert_cmpstr(source_of(t, "SpellbookWindowIcon"), ==, "classic:ICON00I0.IMG#80,0,16,16");

	/* Delete asks; vampire spells refuse */
	click(t, "SpellbookWindowDelete");
	click(t, "SpellbookWindowPopupNo");
	g_assert_cmpuint(lf_spellbook_get_count(book_of(t)), ==, 3);
	click(t, "SpellbookWindowDelete");
	click(t, "SpellbookWindowPopupYes");
	g_assert_cmpuint(lf_spellbook_get_count(book_of(t)), ==, 2);
	vampire = lf_effect_bundle_settings_copy(lf_spellbook_get_spell(book_of(t), 0));
	g_free(vampire->tag);
	vampire->tag = g_strdup("vampire");
	lf_spellbook_add_spell(book_of(t), vampire);
	lf_ui_windows_close(t->ui, LF_UI_WINDOW_KIND_SPELLBOOK);
	g_assert_true(lf_ui_windows_handle_action(t->ui, "spellbook"));
	click(t, "SpellbookWindowSpell2");
	click(t, "SpellbookWindowDelete");
	g_assert_true(text_contains(text_of(t, "SpellbookWindowPopupText"), "vampire"));
	g_assert_false(shown(t, "SpellbookWindowPopupYes"));
	click(t, "SpellbookWindowPopup");
	g_assert_cmpuint(lf_spellbook_get_count(book_of(t)), ==, 3);

	/* a missing effect shows in the panel */
	{
		g_autoptr(LfEffectBundleSettings) odd = NULL;

		odd = lf_effect_bundle_settings_new(LF_BUNDLE_TYPE_SPELL, LF_EFFECT_TARGET_CASTER,
		                                    LF_EFFECT_ELEMENT_MAGIC);
		lf_effect_bundle_settings_set_name(odd, "Odd");
		lf_effect_bundle_settings_add_effect(odd, "No-Such-Effect", NULL);
		lf_spellbook_add_spell(book_of(t), odd);
	}
	lf_ui_windows_close(t->ui, LF_UI_WINDOW_KIND_SPELLBOOK);
	g_assert_true(lf_ui_windows_handle_action(t->ui, "spellbook"));
	click(t, "SpellbookWindowSpell3");
	g_assert_cmpstr(text_of(t, "SpellbookWindowEffect0Group"), ==, "Effect not found");
	g_assert_cmpstr(text_of(t, "SpellbookWindowEffect0Subgroup"), ==, "No-Such-Effect");
}

static void
test_spellbook_buy(
	Mw            *t,
	gconstpointer  data
){
	g_autoptr(GPtrArray) expected = NULL;
	g_autoptr(LfEffectBundleSettings) balm = NULL;
	g_autofree gchar *cost = NULL;
	LfSpellsStd *spells;
	guint count;
	guint i;
	gint price;

	(void)data;

	/* the standard spells that convert, sorted by name */
	spells = lf_magic_get_spells(lf_session_get_magic(t->session));
	g_assert_nonnull(spells);
	expected = g_ptr_array_new_with_free_func((GDestroyNotify)lf_effect_bundle_settings_unref);
	count = lf_spells_std_get_count(spells);
	for (i = 0; i < count; i++) {
		LfEffectBundleSettings *spell;

		spell = lf_effect_registry_spell_to_bundle_settings(registry_of(t),
			lf_spells_std_get_record(spells, i), LF_BUNDLE_TYPE_SPELL, NULL);
		if (spell != NULL)
			g_ptr_array_add(expected, spell);
	}
	g_assert_cmpuint(expected->len, >=, 2);

	g_assert_true(lf_ui_spellbook_window_set_buy_mode(t->ui, TRUE));
	g_assert_true(lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_SPELLBOOK));
	g_assert_cmpstr(source_of(t, "SpellbookWindowMain"), ==, "classic:SPBK01I0.IMG");
	g_assert_true(shown(t, "SpellbookWindowBuy"));
	g_assert_false(shown(t, "SpellbookWindowDelete"));
	g_assert_cmpstr(text_of(t, "SpellbookWindowCast"), ==, "Buy");
	g_assert_null(text_of(t, "SpellbookWindowPoints"));
	g_assert_cmpstr(text_of(t, "SpellbookWindowGold"), ==, "0");

	/* "Invented Balm" sorts first; four times its cost */
	g_assert_true(g_str_has_suffix(text_of(t, "SpellbookWindowSpell0"), "Invented Balm"));
	g_assert_true(g_str_has_suffix(text_of(t, "SpellbookWindowSpell1"), "Invented Grasp"));
	for (i = 0; i < expected->len && i < 16; i++) {
		g_autofree gchar *row = NULL;

		row = g_strdup_printf("SpellbookWindowSpell%u", i);
		g_assert_nonnull(text_of(t, row));
	}
	balm = lf_effect_registry_classic_spell_settings(registry_of(t), LF_TM5_SPELL_BALM, NULL);
	g_assert_nonnull(balm);
	price = 4 * spell_points(t, balm);
	cost = g_strdup_printf("%d", price);
	g_assert_cmpstr(text_of(t, "SpellbookWindowCost"), ==, cost);

	/* no gold: refused */
	click(t, "SpellbookWindowBuy");
	g_assert_true(shown(t, "SpellbookWindowPopup"));
	g_assert_false(shown(t, "SpellbookWindowPopupYes"));
	click(t, "SpellbookWindowPopup");
	g_assert_cmpuint(lf_spellbook_get_count(book_of(t)), ==, 0);

	/* with gold: asked, then bought (the second click on the row too) */
	lf_entity_set_gold(LF_ENTITY(t->player), price + 10);
	lf_ui_spellbook_window_set_buy_mode(t->ui, TRUE);
	click(t, "SpellbookWindowSpell0");
	g_assert_true(shown(t, "SpellbookWindowPopupYes"));
	g_assert_true(text_contains(text_of(t, "SpellbookWindowPopupText"), "Invented Balm"));
	click(t, "SpellbookWindowPopupYes");
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, 10);
	g_assert_cmpuint(lf_spellbook_get_count(book_of(t)), ==, 1);
	g_assert_cmpstr(lf_spellbook_get_spell(book_of(t), 0)->name, ==, "Invented Balm");
	g_assert_cmpstr(text_of(t, "SpellbookWindowGold"), ==, "10");

	/* closing ends buy mode: the key opens the player's own spells */
	lf_ui_windows_close(t->ui, LF_UI_WINDOW_KIND_SPELLBOOK);
	g_assert_false(lf_ui_spellbook_window_get_buy_mode(t->ui));
	g_assert_true(lf_ui_windows_handle_action(t->ui, "spellbook"));
	g_assert_cmpstr(source_of(t, "SpellbookWindowMain"), ==, "classic:SPBK00I0.IMG");
	g_assert_true(g_str_has_suffix(text_of(t, "SpellbookWindowSpell0"), "Invented Balm"));
	g_assert_null(text_of(t, "SpellbookWindowSpell1"));
}

/* ------------------------------------------------------------------ */
/* the spellmaker                                                      */
/* ------------------------------------------------------------------ */

/*
 * looks for the row reading @label in the picker @prefix (its rows are
 * @prefix "Row0" .. "Row8"), scrolling down with the arrow until the
 * list stops moving: the full registry offers more groups and powers
 * than the picker's nine rows.  Clicks the row when @do_click.
 */
static gboolean
picker_find(
	Mw          *t,
	const gchar *prefix,
	const gchar *label,
	gboolean     do_click
){
	g_autofree gchar *down = NULL;
	guint tries;

	down = g_strdup_printf("%sRowDown", prefix);
	for (tries = 0; tries < 256; tries++) {
		g_autofree gchar *first = NULL;
		g_autofree gchar *row0 = NULL;
		guint r;

		for (r = 0; r < 9; r++) {
			g_autofree gchar *row = NULL;

			row = g_strdup_printf("%sRow%u", prefix, r);
			if (g_strcmp0(text_of(t, row), label) == 0) {
				if (do_click)
					click(t, row);
				return TRUE;
			}
		}
		row0 = g_strdup_printf("%sRow0", prefix);
		first = g_strdup(text_of(t, row0));
		if (first == NULL)
			return FALSE;
		click(t, down);
		if (g_strcmp0(text_of(t, row0), first) == 0)
			return FALSE;
	}
	return FALSE;
}

/* clicks the spellmaker picker's row reading @label */
static void
pick(
	Mw          *t,
	const gchar *label
){
	if (!picker_find(t, "SpellmakerWindowPicker", label, TRUE))
		g_error("the spellmaker picker never shows '%s'", label);
}

/* Add effect > Damage > Health: the editor opens on slot @slot */
static void
add_damage_health(Mw *t)
{
	click(t, "SpellmakerWindowAddEffect");
	g_assert_true(shown(t, "SpellmakerWindowPicker"));
	pick(t, "Damage");
	g_assert_true(shown(t, "SpellmakerWindowPicker"));
	g_assert_cmpstr(text_of(t, "SpellmakerWindowPickerTitle"), ==, "Damage");
	pick(t, "Health");
	g_assert_false(shown(t, "SpellmakerWindowPicker"));
	g_assert_true(shown(t, "SpellmakerWindowEditor"));
}

static void
test_spellmaker(
	Mw            *t,
	gconstpointer  data
){
	g_autoptr(LfEffectBundleSettings) built = NULL;
	g_autofree gchar *gold_cost = NULL;
	g_autofree gchar *point_cost = NULL;
	g_autofree gchar *effect_cost = NULL;
	LfEffectBundleSettings *spell;
	LfEffect *template;
	LfEffectSettings settings;
	gint gold;
	gint points;
	gint egold;
	gint epoints;

	(void)data;
	g_assert_true(lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_SPELLMAKER));
	/* DFU: INFO01I0 / MASK05I0 with index 12 cut out over 75 % / 65 % black */
	g_assert_cmpstr(source_of(t, "SpellmakerWindowBackground"), ==,
	                "classic:INFO01I0.IMG?alpha=12");
	g_assert_cmpfloat(backdrop_of(t, "SpellmakerWindowBackground"), ==, 0.75f);
	g_assert_cmpstr(source_of(t, "SpellmakerWindowEditor"), ==, "classic:MASK05I0.IMG?alpha=12");
	g_assert_cmpfloat(backdrop_of(t, "SpellmakerWindowEditor"), ==, 0.65f);

	/* defaults: caster, magic, icon 1, nothing costs anything */
	g_assert_true(shown(t, "SpellmakerWindowTargetCasterSelected"));
	g_assert_false(shown(t, "SpellmakerWindowTargetTouchSelected"));
	g_assert_true(shown(t, "SpellmakerWindowElementMagicSelected"));
	g_assert_cmpstr(source_of(t, "SpellmakerWindowTargetCasterSelected"), ==,
	                "classic:MASK01I0.IMG#0,0,24,16");
	g_assert_cmpstr(source_of(t, "SpellmakerWindowIconArt"), ==, "classic:ICON00I0.IMG#16,0,16,16");
	g_assert_cmpstr(text_of(t, "SpellmakerWindowGoldCost"), ==, "0");
	g_assert_cmpstr(text_of(t, "SpellmakerWindowSpellPointCost"), ==, "0");
	g_assert_cmpstr(text_of(t, "SpellmakerWindowGold"), ==, "0");
	/* with no effects only magic is allowed */
	click(t, "SpellmakerWindowElementFire");
	g_assert_true(shown(t, "SpellmakerWindowElementMagicSelected"));

	/* the effect and its editor: only magnitude spinners for Damage */
	add_damage_health(t);
	g_assert_false(shown(t, "SpellmakerWindowEditorDurationBase"));
	g_assert_false(shown(t, "SpellmakerWindowEditorChanceBase"));
	g_assert_true(shown(t, "SpellmakerWindowEditorMagnitudeBaseMin"));
	g_assert_cmpstr(text_of(t, "SpellmakerWindowEditorMagnitudeBaseMinValue"), ==, "1");
	g_assert_true(text_contains(text_of(t, "SpellmakerWindowEditorDescription"), "Magnitude"));
	/* a minimum above the maximum drags it along, and back */
	click(t, "SpellmakerWindowEditorMagnitudeBaseMinUp");
	click(t, "SpellmakerWindowEditorMagnitudeBaseMinUp");
	click(t, "SpellmakerWindowEditorMagnitudeBaseMinUp");
	g_assert_cmpstr(text_of(t, "SpellmakerWindowEditorMagnitudeBaseMinValue"), ==, "4");
	g_assert_cmpstr(text_of(t, "SpellmakerWindowEditorMagnitudeBaseMaxValue"), ==, "4");
	click(t, "SpellmakerWindowEditorMagnitudeBaseMaxDown");
	g_assert_cmpstr(text_of(t, "SpellmakerWindowEditorMagnitudeBaseMinValue"), ==, "3");
	click(t, "SpellmakerWindowEditorMagnitudePerLevelDown");
	g_assert_cmpstr(text_of(t, "SpellmakerWindowEditorMagnitudePerLevelValue"), ==, "1");
	click(t, "SpellmakerWindowEditorMagnitudePlusMaxUp");
	/* the editor's cost is the effect's own */
	template = lf_effect_registry_get_template(registry_of(t), "Damage-Health");
	lf_effect_settings_init_default(&settings);
	settings.magnitude_base_min = 3;
	settings.magnitude_base_max = 3;
	settings.magnitude_plus_max = 2;
	lf_magic_effect_costs(lf_effect_get_properties(template), &settings, LF_ENTITY(t->player),
	                      &egold, &epoints);
	effect_cost = g_strdup_printf("%d", epoints);
	g_assert_cmpstr(text_of(t, "SpellmakerWindowEditorCost"), ==, effect_cost);
	click(t, "SpellmakerWindowEditorExit");
	g_assert_false(shown(t, "SpellmakerWindowEditor"));
	g_assert_cmpstr(text_of(t, "SpellmakerWindowEffect0"), ==, "Damage Health");

	/* Damage cannot target the caster: touch was chosen for it */
	g_assert_true(shown(t, "SpellmakerWindowTargetTouchSelected"));
	click(t, "SpellmakerWindowTargetCaster");
	g_assert_true(shown(t, "SpellmakerWindowTargetTouchSelected"));
	click(t, "SpellmakerWindowTargetRange");
	g_assert_true(shown(t, "SpellmakerWindowTargetRangeSelected"));
	g_assert_false(shown(t, "SpellmakerWindowTargetTouchSelected"));
	click(t, "SpellmakerWindowElementFire");
	g_assert_true(shown(t, "SpellmakerWindowElementFireSelected"));
	click(t, "SpellmakerWindowNextIcon");
	click(t, "SpellmakerWindowNextIcon");
	g_assert_cmpstr(source_of(t, "SpellmakerWindowIconArt"), ==, "classic:ICON00I0.IMG#48,0,16,16");
	click(t, "SpellmakerWindowPreviousIcon");

	/* the totals are lf_magic_total_costs() of the spell */
	built = lf_effect_bundle_settings_new(LF_BUNDLE_TYPE_SPELL, LF_EFFECT_TARGET_SINGLE_AT_RANGE,
	                                      LF_EFFECT_ELEMENT_FIRE);
	lf_effect_bundle_settings_add_effect(built, "Damage-Health", &settings);
	lf_magic_total_costs(registry_of(t), built, LF_ENTITY(t->player), &gold, &points);
	gold_cost = g_strdup_printf("%d", gold);
	point_cost = g_strdup_printf("%d", points);
	g_assert_cmpstr(text_of(t, "SpellmakerWindowGoldCost"), ==, gold_cost);
	g_assert_cmpstr(text_of(t, "SpellmakerWindowSpellPointCost"), ==, point_cost);
	g_assert_cmpint(gold, >, 0);

	/* buying: gold first, then a name */
	click(t, "SpellmakerWindowBuy");
	g_assert_true(shown(t, "SpellmakerWindowPopup"));
	click(t, "SpellmakerWindowPopup");
	lf_entity_set_gold(LF_ENTITY(t->player), gold + 5);
	click(t, "SpellmakerWindowBuy");
	g_assert_true(shown(t, "SpellmakerWindowPopup"));
	g_assert_cmpuint(lf_spellbook_get_count(book_of(t)), ==, 0);
	click(t, "SpellmakerWindowPopup");
	click(t, "SpellmakerWindowNameButton");
	type_text(t, "Bolt");
	click(t, "SpellmakerWindowPromptOk");
	g_assert_cmpstr(text_of(t, "SpellmakerWindowName"), ==, "Bolt");
	click(t, "SpellmakerWindowBuy");
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(t->player)), ==, 5);
	g_assert_cmpuint(lf_spellbook_get_count(book_of(t)), ==, 1);
	spell = lf_spellbook_get_spell(book_of(t), 0);
	g_assert_cmpstr(spell->name, ==, "Bolt");
	g_assert_cmpint(spell->target, ==, LF_EFFECT_TARGET_SINGLE_AT_RANGE);
	g_assert_cmpint(spell->element, ==, LF_EFFECT_ELEMENT_FIRE);
	g_assert_cmpint(spell->icon_index, ==, 2);
	g_assert_cmpint(spell->bundle_type, ==, LF_BUNDLE_TYPE_SPELL);
	g_assert_cmpuint(lf_effect_bundle_settings_get_effect_count(spell), ==, 1);
	g_assert_true(lf_effect_settings_equal(&lf_effect_bundle_settings_get_effect(spell, 0)->settings,
	                                       &settings));
	/* "inscribed": closing it starts a new spell */
	g_assert_true(shown(t, "SpellmakerWindowPopup"));
	click(t, "SpellmakerWindowPopup");
	g_assert_null(text_of(t, "SpellmakerWindowEffect0"));
	g_assert_null(text_of(t, "SpellmakerWindowName"));
	g_assert_true(shown(t, "SpellmakerWindowTargetCasterSelected"));

	/* edit or delete a slot */
	add_damage_health(t);
	click(t, "SpellmakerWindowEditorExit");
	click(t, "SpellmakerWindowEffect0");
	g_assert_cmpstr(text_of(t, "SpellmakerWindowPopupYes"), ==, "Edit");
	g_assert_cmpstr(text_of(t, "SpellmakerWindowPopupNo"), ==, "Delete");
	click(t, "SpellmakerWindowPopupYes");
	g_assert_true(shown(t, "SpellmakerWindowEditor"));
	click(t, "SpellmakerWindowEditorExit");
	click(t, "SpellmakerWindowEffect0");
	click(t, "SpellmakerWindowPopup");          /* a click beside: nothing */
	g_assert_cmpstr(text_of(t, "SpellmakerWindowEffect0"), ==, "Damage Health");
	click(t, "SpellmakerWindowEffect0");
	click(t, "SpellmakerWindowPopupNo");
	g_assert_null(text_of(t, "SpellmakerWindowEffect0"));
	g_assert_true(shown(t, "SpellmakerWindowTargetCasterSelected"));

	/* three effects at most */
	add_damage_health(t);
	click(t, "SpellmakerWindowEditorExit");
	add_damage_health(t);
	click(t, "SpellmakerWindowEditorExit");
	add_damage_health(t);
	click(t, "SpellmakerWindowEditorExit");
	click(t, "SpellmakerWindowAddEffect");
	g_assert_false(shown(t, "SpellmakerWindowPicker"));
	g_assert_true(shown(t, "SpellmakerWindowPopup"));
	click(t, "SpellmakerWindowPopup");
	/* New clears, the picker cancels */
	click(t, "SpellmakerWindowNew");
	g_assert_null(text_of(t, "SpellmakerWindowEffect2"));
	click(t, "SpellmakerWindowAddEffect");
	click(t, "SpellmakerWindowPicker");
	g_assert_false(shown(t, "SpellmakerWindowPicker"));
	click(t, "SpellmakerWindowExit");
	g_assert_false(lf_ui_windows_any_open(t->ui));
}

/* ------------------------------------------------------------------ */
/* the active effect icons                                             */
/* ------------------------------------------------------------------ */

/* a caster-only bundle of the test effect with @rounds of duration */
static LfLiveBundle *
assign_glow(
	Mw          *t,
	const gchar *name,
	gint         icon,
	LfEntity    *caster,
	gint         rounds
){
	g_autoptr(LfEffectBundleSettings) settings = NULL;
	g_autoptr(LfEffectBundle) bundle = NULL;
	LfEffectSettings effect;

	lf_effect_settings_init_default(&effect);
	lf_effect_settings_set_duration(&effect, rounds, 0, 1);
	settings = lf_effect_bundle_settings_new(LF_BUNDLE_TYPE_SPELL, LF_EFFECT_TARGET_CASTER,
	                                         LF_EFFECT_ELEMENT_MAGIC);
	lf_effect_bundle_settings_set_name(settings, name);
	settings->icon_index = icon;
	lf_effect_bundle_settings_add_effect(settings, "Test-Glow", &effect);
	bundle = lf_effect_bundle_new(settings, caster);
	return lf_effect_manager_assign_bundle(effects_of(t), bundle,
	                                       LF_ASSIGN_FLAGS_BYPASS_CHANCE |
	                                       LF_ASSIGN_FLAGS_BYPASS_SAVING_THROWS);
}

static void
test_active_effects(
	Mw            *t,
	gconstpointer  data
){
	g_autoptr(LfEffectProperties) props = NULL;
	g_autoptr(GError) error = NULL;
	LfLiveBundle *self_bundle;
	LfLiveBundle *other_bundle;
	LfUiFrame *frame;
	LfUiPoint point;
	gfloat x;
	gfloat y;
	gboolean was;
	gboolean flipped;
	guint i;

	(void)data;
	props = lf_effect_properties_new("Test-Glow");
	lf_effect_properties_set_names(props, "Glow", NULL);
	props->support_duration = TRUE;
	props->show_spell_icon = TRUE;
	props->allowed_targets = LF_EFFECT_TARGETS_ALL;
	g_assert_true(lf_effect_registry_register_scripted(registry_of(t), props, "test", FALSE,
	                                                   &error));
	g_assert_no_error(error);

	/* the frame covers the HUD and takes no clicks */
	frame = frame_of(t, LF_UI_ACTIVE_EFFECTS_NAME);
	g_assert_true(lf_ui_frame_is_shown(frame));
	g_assert_false(lf_ui_frame_get_mouse_enabled(frame));
	g_assert_false(shown(t, "HudActiveEffectsIcon0"));
	g_assert_cmpuint(lf_ui_active_effects_get_icon_count(t->ui, TRUE), ==, 0);

	/* the player's own spell: top row, at once (bundle-assigned) */
	self_bundle = assign_glow(t, "!Glow", 9, LF_ENTITY(t->player), 5);
	g_assert_nonnull(self_bundle);
	g_assert_true(shown(t, "HudActiveEffectsIcon0"));
	g_assert_cmpstr(source_of(t, "HudActiveEffectsIcon0"), ==, "classic:ICON00I0.IMG#144,0,16,16");
	g_assert_cmpstr(lf_ui_active_effects_get_icon_name(t->ui, 0), ==, "Glow");
	/* the modern UI pass: icons sit in their row set's holder (a HUD
	 * layout piece), which keeps the classic place (27, 16) */
	g_assert_true(lf_ui_frame_get_parent(frame_of(t, "HudActiveEffectsIcon0")) ==
	              frame_of(t, "HudActiveEffectsSelf"));
	lf_ui_frame_get_point(frame_of(t, "HudActiveEffectsSelf"), 0, &point, NULL, NULL, &x, &y);
	g_assert_cmpfloat(x, ==, 27.0f);
	g_assert_cmpfloat(y, ==, 16.0f);
	lf_ui_frame_get_point(frame_of(t, "HudActiveEffectsIcon0"), 0, &point, NULL, NULL, &x, &y);
	g_assert_cmpfloat(x, ==, 0.0f);
	g_assert_cmpfloat(y, ==, 0.0f);
	g_assert_cmpuint(lf_ui_active_effects_get_icon_count(t->ui, TRUE), ==, 1);

	/* somebody else's: the bottom row */
	other_bundle = assign_glow(t, "Curse", 3, NULL, 5);
	g_assert_nonnull(other_bundle);
	g_assert_true(shown(t, "HudActiveEffectsIcon1"));
	g_assert_true(lf_ui_frame_get_parent(frame_of(t, "HudActiveEffectsIcon1")) ==
	              frame_of(t, "HudActiveEffectsOthers"));
	lf_ui_frame_get_point(frame_of(t, "HudActiveEffectsIcon1"), 0, &point, NULL, NULL, &x, &y);
	g_assert_cmpfloat(x, ==, 0.0f);
	g_assert_cmpfloat(y, ==, 0.0f);
	{
		LfUiRect r;
		LfUiRect vitals;

		/* the bottom rows at the bottom left, clear of the vitals (the
		 * HUD layout stacks them; Daggerfall Unity's (27, 177) lay over
		 * the vitals' third bar) */
		lf_ui_manager_layout(t->ui, 320, 200);
		g_assert_true(lf_ui_frame_get_rect(frame_of(t, "HudActiveEffectsIcon1"), &r));
		g_assert_cmpfloat(r.x, <, 40.0f);
		g_assert_cmpfloat(r.y, >, 100.0f);
		if (lf_ui_manager_get_frame(t->ui, LF_UI_HUD_VITALS_NAME) != NULL &&
		    lf_ui_frame_get_rect(frame_of(t, LF_UI_HUD_VITALS_NAME), &vitals))
			g_assert_true(r.y + r.height <= vitals.y + 0.01f || r.x >= vitals.x + vitals.width - 0.01f ||
			              r.y >= vitals.y + vitals.height - 0.01f);
	}
	g_assert_cmpuint(lf_ui_active_effects_get_icon_count(t->ui, FALSE), ==, 1);

	/* thirteen of the player's own spells wrap to a second row */
	for (i = 0; i < 12; i++)
		g_assert_nonnull(assign_glow(t, "More", (gint)i, LF_ENTITY(t->player), 5));
	g_assert_cmpuint(lf_ui_active_effects_get_icon_count(t->ui, TRUE), ==, 13);
	lf_ui_frame_get_point(frame_of(t, "HudActiveEffectsIcon13"), 0, &point, NULL, NULL, &x, &y);
	g_assert_cmpfloat(x, ==, 0.0f);
	g_assert_cmpfloat(y, ==, 24.0f);
	lf_ui_frame_get_point(frame_of(t, "HudActiveEffectsIcon12"), 0, &point, NULL, NULL, &x, &y);
	g_assert_cmpfloat(x, ==, 24.0f * 11.0f);

	/* a bundle running out blinks while the game runs */
	lf_effect_set_rounds_remaining(lf_live_bundle_get_effect(self_bundle, 0), 1);
	lf_ui_manager_update(t->ui, 0.01);
	was = shown(t, "HudActiveEffectsIcon0");
	flipped = FALSE;
	for (i = 0; i < 4; i++) {
		lf_ui_manager_update(t->ui, 0.3);
		flipped |= shown(t, "HudActiveEffectsIcon0") != was;
	}
	g_assert_true(flipped);
	g_assert_true(shown(t, "HudActiveEffectsIcon1"));     /* not expiring: steady */
	/* a window holds the game: the icon stays */
	g_assert_true(lf_ui_windows_handle_action(t->ui, "spellbook"));
	for (i = 0; i < 4; i++) {
		lf_ui_manager_update(t->ui, 0.3);
		g_assert_true(shown(t, "HudActiveEffectsIcon0"));
	}
	lf_ui_windows_close(t->ui, LF_UI_WINDOW_KIND_SPELLBOOK);

	/* removal hides the icon at once (bundle-removed) */
	lf_effect_manager_remove_bundle(effects_of(t), other_bundle);
	g_assert_cmpuint(lf_ui_active_effects_get_icon_count(t->ui, FALSE), ==, 0);
	g_assert_cmpuint(lf_ui_active_effects_get_icon_count(t->ui, TRUE), ==, 13);
	/* a silent clear (new game, load) shows at the next update */
	lf_effect_manager_clear(effects_of(t));
	lf_ui_manager_update(t->ui, 0.01);
	g_assert_false(shown(t, "HudActiveEffectsIcon0"));
	g_assert_false(shown(t, "HudActiveEffectsIcon1"));
	g_assert_cmpuint(lf_ui_active_effects_get_icon_count(t->ui, TRUE), ==, 0);
	g_assert_null(lf_ui_active_effects_get_icon_name(t->ui, 0));

	/* a new player: the icons follow it */
	{
		g_autoptr(LfPlayer) other = NULL;
		GPtrArray *classes;

		classes = lf_session_get_classes(t->session);
		other = lf_player_new_quick("Second", (LfCareer *)g_ptr_array_index(classes, 0), NULL,
		                            lf_session_get_random(t->session));
		lf_session_set_player(t->session, other);
		t->player = lf_session_get_player(t->session);
		lf_ui_manager_update(t->ui, 0.01);
		g_assert_nonnull(assign_glow(t, "Again", 4, LF_ENTITY(t->player), 5));
		g_assert_true(shown(t, "HudActiveEffectsIcon0"));
		g_assert_cmpuint(lf_ui_active_effects_get_icon_count(t->ui, TRUE), ==, 1);
	}
}

/* ------------------------------------------------------------------ */
/* the use magic item window                                           */
/* ------------------------------------------------------------------ */

static void
test_use_magic_item(
	Mw            *t,
	gconstpointer  data
){
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfItem) potion = NULL;
	g_autoptr(LfItem) recipe = NULL;
	g_autoptr(LfItem) sword = NULL;
	g_autofree gchar *name = NULL;
	LfItemCollection *items;
	guint before;

	(void)data;

	/* nothing usable: the picker says so (the window still opens) */
	g_assert_true(lf_ui_windows_handle_action(t->ui, "use-magic-item"));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_USE_MAGIC_ITEM));
	g_assert_true(text_contains(text_of(t, "UseMagicItemWindowPickerTitle"), "no usable"));
	g_assert_null(text_of(t, "UseMagicItemWindowPickerRow0"));
	click(t, "UseMagicItemWindowPicker");                  /* a click beside closes */
	g_assert_false(lf_ui_windows_any_open(t->ui));

	/* a potion is listed; a recipe sheet and a plain weapon are not */
	templates = lf_ti_template_table();
	items = lf_entity_get_items(LF_ENTITY(t->player));
	sword = item_of_template(templates, find_template(templates, LF_ITEM_GROUP_WEAPONS, FALSE, -1));
	lf_item_collection_add(items, sword);
	potion = item_of_template(templates, 83);
	lf_item_set_potion_recipe(potion, 4242);
	lf_item_collection_add(items, potion);
	recipe = item_of_template(templates, 278);
	lf_item_set_potion_recipe(recipe, 4242);
	lf_item_collection_add(items, recipe);

	g_assert_true(lf_ui_windows_handle_action(t->ui, "use-magic-item"));
	name = lf_item_get_name(potion);
	g_assert_cmpstr(text_of(t, "UseMagicItemWindowPickerRow0"), ==, name);
	if (lf_item_get_group(recipe) == LF_ITEM_GROUP_MISC_ITEMS)
		g_assert_null(text_of(t, "UseMagicItemWindowPickerRow1"));

	/* using it closes the window; a refusal reaches the HUD */
	before = t->messages->len;
	click(t, "UseMagicItemWindowPickerRow0");
	g_assert_false(lf_ui_windows_any_open(t->ui));
	{
		g_autoptr(GError) error = NULL;
		g_autoptr(LfItem) probe = NULL;
		gboolean drinkable;

		/* the drink API decides: the unknown recipe 4242 is refused, so
		 * the window must have told the player */
		probe = item_of_template(templates, 83);
		lf_item_set_potion_recipe(probe, 4242);
		drinkable = lf_potion_drink(effects_of(t), probe, NULL, &error);
		if (!drinkable)
			g_assert_cmpuint(t->messages->len, >, before);
	}
	/* the same key toggles it */
	g_assert_true(lf_ui_windows_handle_action(t->ui, "use-magic-item"));
	g_assert_true(lf_ui_windows_handle_action(t->ui, "use-magic-item"));
	g_assert_false(lf_ui_windows_any_open(t->ui));
}

/* ------------------------------------------------------------------ */
/* the potion maker                                                    */
/* ------------------------------------------------------------------ */

static void
test_potion_maker(
	Mw            *t,
	gconstpointer  data
){
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfItem) herb = NULL;
	g_autoptr(LfItem) root = NULL;
	g_autoptr(LfItem) sheet = NULL;
	g_autoptr(LfPotionRecipe) recipe = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) mix = NULL;
	LfItemCollection *items;
	LfEffectSettings settings;
	gint ingredients[2];
	gint key;
	gint found;
	gint herb_index;
	gint root_index;

	(void)data;
	templates = lf_ti_template_table();
	items = lf_entity_get_items(LF_ENTITY(t->player));
	herb_index = find_template(templates, LF_ITEM_GROUP_NONE, TRUE, -1);
	root_index = find_template(templates, LF_ITEM_GROUP_NONE, TRUE, herb_index);
	g_assert_cmpint(herb_index, >=, 0);
	g_assert_cmpint(root_index, >=, 0);
	herb = item_of_template(templates, herb_index);
	lf_item_set_stack_count(herb, 2);
	lf_item_collection_add(items, herb);
	root = item_of_template(templates, root_index);
	lf_item_collection_add(items, root);

	/* a recipe of the two, known to the registry and carried as a sheet */
	lf_effect_settings_init_default(&settings);
	ingredients[0] = herb_index;
	ingredients[1] = root_index;
	recipe = lf_potion_recipe_new("test_brew", 25, &settings, ingredients, 2);
	key = lf_potion_recipe_get_key(recipe);
	g_assert_true(lf_effect_registry_add_recipe(registry_of(t), "Heal-Health", recipe, &error));
	g_assert_no_error(error);
	sheet = item_of_template(templates, 278);
	lf_item_set_potion_recipe(sheet, key);
	lf_item_collection_add(items, sheet);

	g_assert_true(lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_POTION_MAKER));
	g_assert_cmpstr(source_of(t, "PotionMakerWindowBackground"), ==,
	                "classic:MASK00I0.IMG?alpha=12");
	g_assert_cmpfloat(backdrop_of(t, "PotionMakerWindowBackground"), ==, 0.60f);
	g_assert_true(shown(t, "PotionMakerWindowIngredient0Icon"));
	g_assert_true(shown(t, "PotionMakerWindowIngredient1Icon"));
	g_assert_false(shown(t, "PotionMakerWindowIngredient2Icon"));
	g_assert_cmpstr(text_of(t, "PotionMakerWindowIngredient0Count"), ==, "2");
	g_assert_false(shown(t, "PotionMakerWindowCauldron0Icon"));
	g_assert_cmpstr(text_of(t, "PotionMakerWindowGold"), ==, "0");

	/* into the cauldron one by one; a stack empties out of the list */
	click(t, "PotionMakerWindowIngredient0");
	g_assert_true(shown(t, "PotionMakerWindowCauldron0Icon"));
	g_assert_null(text_of(t, "PotionMakerWindowIngredient0Count"));
	click(t, "PotionMakerWindowIngredient0");
	g_assert_true(shown(t, "PotionMakerWindowCauldron1Icon"));
	g_assert_true(shown(t, "PotionMakerWindowIngredient0Icon"));  /* the root moved up */
	g_assert_false(shown(t, "PotionMakerWindowIngredient1Icon"));
	click(t, "PotionMakerWindowCauldron1");
	g_assert_false(shown(t, "PotionMakerWindowCauldron1Icon"));
	g_assert_true(shown(t, "PotionMakerWindowIngredient1Icon"));
	click(t, "PotionMakerWindowIngredient1");

	/* the name is what lf_potion_find_recipe() makes of the mix */
	mix = g_ptr_array_new();
	g_ptr_array_add(mix, herb);
	g_ptr_array_add(mix, root);
	found = lf_potion_find_recipe(registry_of(t), mix);
	if (found == key)
		g_assert_cmpstr(text_of(t, "PotionMakerWindowName"), ==, "Test Brew");
	else
		g_assert_null(text_of(t, "PotionMakerWindowName"));

	/* the recipes button fills the cauldron with a recipe's ingredients */
	click(t, "PotionMakerWindowCauldron0");
	click(t, "PotionMakerWindowCauldron0");
	g_assert_false(shown(t, "PotionMakerWindowCauldron0Icon"));
	click(t, "PotionMakerWindowRecipes");
	g_assert_true(shown(t, "PotionMakerWindowPicker"));
	g_assert_cmpstr(text_of(t, "PotionMakerWindowPickerRow0"), ==, "Test Brew");
	click(t, "PotionMakerWindowPickerRow0");
	g_assert_false(shown(t, "PotionMakerWindowPicker"));
	g_assert_true(shown(t, "PotionMakerWindowCauldron0Icon"));
	g_assert_true(shown(t, "PotionMakerWindowCauldron1Icon"));
	g_assert_cmpstr(text_of(t, "PotionMakerWindowName"), ==, "Test Brew");

	/* mixing: the API's answer shows and the cauldron empties */
	click(t, "PotionMakerWindowMix");
	g_assert_true(shown(t, "PotionMakerWindowPopup"));
	g_assert_nonnull(text_of(t, "PotionMakerWindowPopupText"));
	click(t, "PotionMakerWindowPopup");
	g_assert_false(shown(t, "PotionMakerWindowCauldron0Icon"));

	/* without ingredients the recipe cannot be laid out */
	lf_item_collection_remove(items, root);
	lf_ui_windows_close(t->ui, LF_UI_WINDOW_KIND_POTION_MAKER);
	g_assert_true(lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_POTION_MAKER));
	click(t, "PotionMakerWindowRecipes");
	click(t, "PotionMakerWindowPickerRow0");
	g_assert_true(shown(t, "PotionMakerWindowPopup"));
	g_assert_true(text_contains(text_of(t, "PotionMakerWindowPopupText"), "ingredients"));
	click(t, "PotionMakerWindowPopup");
	click(t, "PotionMakerWindowExit");
	g_assert_false(lf_ui_windows_any_open(t->ui));

	/* no recipe sheets: a message */
	lf_item_collection_remove(items, sheet);
	g_assert_true(lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_POTION_MAKER));
	click(t, "PotionMakerWindowRecipes");
	g_assert_false(shown(t, "PotionMakerWindowPicker"));
	g_assert_true(shown(t, "PotionMakerWindowPopup"));
}

/* ------------------------------------------------------------------ */
/* the item maker                                                      */
/* ------------------------------------------------------------------ */

/* a test enchantment: powers "Alpha" (10) and "Beta" (20, forcing the
 * side effect "Curse"), the side effect "Curse" (-5) */
typedef struct {
	LfEffect parent_instance;
} TestEnchantEffect;

typedef struct {
	LfEffectClass parent_class;
} TestEnchantEffectClass;

static GType test_enchant_effect_get_type(void);
G_DEFINE_TYPE(TestEnchantEffect, test_enchant_effect, LF_TYPE_EFFECT)

static LfEnchantmentSettings *
enchantment(
	gint         param,
	const gchar *secondary,
	gint         cost
){
	LfEnchantmentSettings *settings;

	settings = lf_enchantment_settings_new("Test-Enchant", LF_ENCHANTMENT_TYPE_NONE, param);
	settings->primary_display_name = g_strdup("Test Power");
	settings->secondary_display_name = g_strdup(secondary);
	settings->enchant_cost = cost;
	return settings;
}

static GPtrArray *
test_enchant_get_settings(LfEffect *self)
{
	GPtrArray *settings;

	(void)self;
	settings = g_ptr_array_new_with_free_func((GDestroyNotify)lf_enchantment_settings_free);
	g_ptr_array_add(settings, enchantment(1, "Alpha", 10));
	g_ptr_array_add(settings, enchantment(2, "Beta", 20));
	g_ptr_array_add(settings, enchantment(3, "Curse", -5));
	return settings;
}

static GPtrArray *
test_enchant_get_forced(
	LfEffect                 *self,
	const LfEnchantmentParam *param
){
	GPtrArray *forced;

	(void)self;
	if (param == NULL || param->classic_param != 2)
		return NULL;
	forced = g_ptr_array_new_with_free_func((GDestroyNotify)lf_enchantment_settings_free);
	g_ptr_array_add(forced, enchantment(3, "Curse", -5));
	return forced;
}

static void
test_enchant_effect_class_init(TestEnchantEffectClass *klass)
{
	LF_EFFECT_CLASS(klass)->get_enchantment_settings = test_enchant_get_settings;
	LF_EFFECT_CLASS(klass)->get_forced_enchantments = test_enchant_get_forced;
}

static void
test_enchant_effect_init(TestEnchantEffect *self)
{
	LfEffectProperties *props;

	props = lf_effect_get_properties_mut(LF_EFFECT(self));
	lf_effect_properties_set_key(props, "Test-Enchant");
	lf_effect_properties_set_names(props, "Test Power", NULL);
	props->allowed_stations = LF_MAGIC_STATION_ITEM_MAKER;
	props->show_spell_icon = FALSE;
}

static void
test_item_maker(
	Mw            *t,
	gconstpointer  data
){
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfItem) sword = NULL;
	g_autoptr(LfItem) gem = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *sword_name = NULL;
	LfItemCollection *items;
	gint gem_index;

	(void)data;
	g_assert_true(lf_effect_registry_register_type(registry_of(t), test_enchant_effect_get_type(),
	                                               "test", FALSE, &error));
	g_assert_no_error(error);
	templates = lf_ti_template_table();
	items = lf_entity_get_items(LF_ENTITY(t->player));
	sword = item_of_template(templates, find_template(templates, LF_ITEM_GROUP_WEAPONS, FALSE, -1));
	lf_item_set_stack_count(sword, 2);
	lf_item_collection_add(items, sword);
	gem_index = find_template(templates, LF_ITEM_GROUP_GEMS, TRUE, -1);
	if (gem_index >= 0) {
		gem = item_of_template(templates, gem_index);
		lf_item_collection_add(items, gem);
	}

	g_assert_true(lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_ITEM_MAKER));
	g_assert_cmpstr(source_of(t, "ItemMakerWindowBackground"), ==,
	                "classic:ITEM00I0.IMG?alpha=12");
	g_assert_cmpfloat(backdrop_of(t, "ItemMakerWindowBackground"), ==, 0.60f);
	g_assert_true(shown(t, "ItemMakerWindowTabWeaponsAndArmorSelected"));
	g_assert_cmpstr(source_of(t, "ItemMakerWindowTabWeaponsAndArmorSelected"), ==,
	                "classic:ITEM01I0.IMG#0,0,81,9");
	g_assert_true(shown(t, "ItemMakerWindowItem0Icon"));
	g_assert_false(shown(t, "ItemMakerWindowItem1Icon"));

	/* the tabs filter: magic items lists nothing, ingredients the gems */
	click(t, "ItemMakerWindowTabMagicItems");
	g_assert_true(shown(t, "ItemMakerWindowTabMagicItemsSelected"));
	g_assert_false(shown(t, "ItemMakerWindowTabWeaponsAndArmorSelected"));
	g_assert_false(shown(t, "ItemMakerWindowItem0Icon"));
	click(t, "ItemMakerWindowTabIngredients");
	g_assert_true(shown(t, "ItemMakerWindowItem0Icon") == (gem != NULL));
	click(t, "ItemMakerWindowTabWeaponsAndArmor");

	/* Powers wants an item first */
	click(t, "ItemMakerWindowPowers");
	g_assert_true(shown(t, "ItemMakerWindowPopup"));
	click(t, "ItemMakerWindowPopup");

	/* select the sword: it leaves the list, its name is offered */
	click(t, "ItemMakerWindowItem0");
	g_assert_true(shown(t, "ItemMakerWindowSelectedIcon"));
	g_assert_false(shown(t, "ItemMakerWindowItem0Icon"));
	sword_name = lf_item_get_name(sword);
	g_assert_cmpstr(text_of(t, "ItemMakerWindowName"), ==, sword_name);

	/* a power with variants: the second picker; Beta forces the curse */
	click(t, "ItemMakerWindowPowers");
	g_assert_true(shown(t, "ItemMakerWindowPicker"));
	g_assert_true(picker_find(t, "ItemMakerWindowPicker", "Test Power", TRUE));
	g_assert_true(shown(t, "ItemMakerWindowPicker"));
	g_assert_cmpstr(text_of(t, "ItemMakerWindowPickerRow0"), ==, "Alpha");
	g_assert_cmpstr(text_of(t, "ItemMakerWindowPickerRow1"), ==, "Beta");
	g_assert_null(text_of(t, "ItemMakerWindowPickerRow2"));
	click(t, "ItemMakerWindowPickerRow1");
	g_assert_false(shown(t, "ItemMakerWindowPicker"));
	g_assert_cmpstr(text_of(t, "ItemMakerWindowPower0"), ==, "Test Power Beta (20)");
	g_assert_cmpstr(text_of(t, "ItemMakerWindowSideEffect0"), ==, "Test Power Curse (-5)");

	/* one instance only: the power is no longer offered */
	click(t, "ItemMakerWindowPowers");
	g_assert_false(picker_find(t, "ItemMakerWindowPicker", "Test Power", FALSE));
	click(t, "ItemMakerWindowPicker");

	/* the totals are the API's */
	{
		g_autoptr(GPtrArray) chosen = NULL;
		g_autoptr(LfEnchantmentSettings) beta = NULL;
		g_autoptr(LfEnchantmentSettings) curse = NULL;
		g_autofree gchar *gold_cost = NULL;
		g_autofree gchar *points_text = NULL;
		gint points;
		gint gold;

		beta = enchantment(2, "Beta", 20);
		curse = enchantment(3, "Curse", -5);
		/* Beta forced the curse: forced side effects carry their parent and
		 * cost no points (DFU GetTotalEnchantmentCost(false)) */
		curse->parent_enchantment = 1;
		chosen = g_ptr_array_new();
		g_ptr_array_add(chosen, beta);
		g_ptr_array_add(chosen, curse);
		lf_enchant_get_settings_cost(registry_of(t), chosen, &points, &gold);
		gold_cost = g_strdup_printf("%d", gold);
		points_text = g_strdup_printf("%d/%d", points, lf_enchant_get_capacity(sword));
		g_assert_cmpstr(text_of(t, "ItemMakerWindowGoldCost"), ==, gold_cost);
		g_assert_cmpstr(text_of(t, "ItemMakerWindowEnchantmentCost"), ==, points_text);
	}

	/* a forced side effect goes only with its power; the power asks */
	click(t, "ItemMakerWindowSideEffect0");
	g_assert_false(shown(t, "ItemMakerWindowPopup"));
	click(t, "ItemMakerWindowPower0");
	g_assert_true(shown(t, "ItemMakerWindowPopupYes"));
	click(t, "ItemMakerWindowPopupYes");
	g_assert_null(text_of(t, "ItemMakerWindowPower0"));
	g_assert_null(text_of(t, "ItemMakerWindowSideEffect0"));

	/* a single side effect variant is added straight away */
	click(t, "ItemMakerWindowSideEffects");
	g_assert_true(picker_find(t, "ItemMakerWindowPicker", "Test Power", TRUE));
	g_assert_false(shown(t, "ItemMakerWindowPicker"));
	g_assert_cmpstr(text_of(t, "ItemMakerWindowSideEffect0"), ==, "Test Power Curse (-5)");
	click(t, "ItemMakerWindowPowers");
	g_assert_true(picker_find(t, "ItemMakerWindowPicker", "Test Power", TRUE));
	click(t, "ItemMakerWindowPickerRow0");                 /* Alpha */
	g_assert_cmpstr(text_of(t, "ItemMakerWindowPower0"), ==, "Test Power Alpha (10)");

	/* renaming */
	click(t, "ItemMakerWindowNameButton");
	clear_field(t);
	type_text(t, "Edge");
	lf_ui_manager_key(t->ui, "Enter", TRUE);
	g_assert_cmpstr(text_of(t, "ItemMakerWindowName"), ==, "Edge");

	/* enchanting: either the item is enchanted and paid for, or nothing
	 * changed and the window says why */
	lf_entity_set_gold(LF_ENTITY(t->player), 100000);
	click(t, "ItemMakerWindowEnchant");
	g_assert_true(shown(t, "ItemMakerWindowPopup"));
	if (lf_entity_get_gold(LF_ENTITY(t->player)) < 100000 ||
	    lf_item_collection_get_count(items) > 3) {
		/* enchanted: one sword split off the stack */
		g_assert_cmpint(lf_item_get_stack_count(sword), ==, 1);
	} else {
		g_assert_cmpint(lf_item_get_stack_count(sword), ==, 2);
		g_assert_false(lf_item_is_enchanted(sword));
		/* the choices stay for another try */
		g_assert_cmpstr(text_of(t, "ItemMakerWindowPower0"), ==, "Test Power Alpha (10)");
	}
	click(t, "ItemMakerWindowPopup");

	/* deselecting clears the choices */
	if (shown(t, "ItemMakerWindowSelectedIcon")) {
		click(t, "ItemMakerWindowSelected");
		g_assert_false(shown(t, "ItemMakerWindowSelectedIcon"));
		g_assert_null(text_of(t, "ItemMakerWindowPower0"));
	}
	click(t, "ItemMakerWindowExit");
	g_assert_false(lf_ui_windows_any_open(t->ui));
}

/* ------------------------------------------------------------------ */
/* the crafting gate and the keys                                      */
/* ------------------------------------------------------------------ */

static void
test_gate_and_routing(
	Mw            *t,
	gconstpointer  data
){
	(void)data;

	/* the crafting stations need debug.spellmaker-anywhere until M6 */
	g_object_set(t->world.config, "debug-spellmaker-anywhere", FALSE, NULL);
	g_assert_false(lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_SPELLMAKER));
	g_assert_false(lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_POTION_MAKER));
	g_assert_false(lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_ITEM_MAKER));
	/* the station keys (integration): refused without the option, and
	 * the open window stays */
	g_assert_true(lf_ui_windows_handle_action(t->ui, "spellbook"));
	g_assert_false(lf_ui_windows_handle_action(t->ui, "spellmaker"));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_SPELLBOOK));
	g_assert_true(lf_ui_windows_handle_action(t->ui, "spellbook"));
	g_object_set(t->world.config, "debug-spellmaker-anywhere", TRUE, NULL);
	g_assert_true(lf_ui_windows_handle_action(t->ui, "spellmaker"));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_SPELLMAKER));
	g_assert_true(lf_ui_windows_handle_action(t->ui, "potion-maker"));
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_SPELLMAKER));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_POTION_MAKER));
	g_assert_true(lf_ui_windows_handle_action(t->ui, "potion-maker"));
	g_assert_false(lf_ui_windows_any_open(t->ui));
	g_assert_true(lf_ui_windows_handle_action(t->ui, "item-maker"));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_ITEM_MAKER));
	lf_ui_windows_close(t->ui, LF_UI_WINDOW_KIND_ITEM_MAKER);
	g_assert_true(lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_ITEM_MAKER));

	/* the spellbook key replaces another window; Escape closes */
	g_assert_true(lf_ui_windows_handle_action(t->ui, "spellbook"));
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_ITEM_MAKER));
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_SPELLBOOK));
	g_assert_true(lf_ui_windows_handle_action(t->ui, "pause"));
	g_assert_false(lf_ui_windows_any_open(t->ui));

	/* a prompt holds the keys while open and lets them go when it closes */
	learn(t, LF_TM5_SPELL_SPARK);
	g_assert_true(lf_ui_windows_handle_action(t->ui, "spellbook"));
	click(t, "SpellbookWindowNameButton");
	g_assert_nonnull(lf_ui_manager_get_focus(t->ui));
	lf_ui_windows_close(t->ui, LF_UI_WINDOW_KIND_SPELLBOOK);
	g_assert_null(lf_ui_manager_get_focus(t->ui));
	g_assert_true(lf_ui_windows_handle_action(t->ui, "spellbook"));
	g_assert_false(shown(t, "SpellbookWindowPrompt"));
}

/* the windows without a player or with the session gone do nothing */
static void
test_no_player(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(GError) error = NULL;
	static const gchar *const buttons[] = {
		"SpellbookWindowSpell0", "SpellbookWindowCast", "SpellbookWindowSort",
		"SpellmakerWindowAddEffect", "SpellmakerWindowBuy", "PotionMakerWindowMix",
		"ItemMakerWindowEnchant", "ItemMakerWindowPowers", "UseMagicItemWindowPickerRow0"
	};
	guint i;

	lf_ts_world_setup(&world);
	g_object_set(world.config, "debug-spellmaker-anywhere", TRUE, NULL);
	session = lf_ts_world_new_session(&world);
	ui = lf_ui_manager_new(world.config, world.hooks);
	g_assert_true(lf_ui_windows_install(ui, session, &error));
	g_assert_no_error(error);
	lf_ui_manager_update(ui, 0.1);

	g_assert_true(lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_SPELLBOOK));
	g_assert_true(lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_SPELLMAKER));
	g_assert_true(lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_POTION_MAKER));
	g_assert_true(lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_ITEM_MAKER));
	g_assert_true(lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_USE_MAGIC_ITEM));
	for (i = 0; i < G_N_ELEMENTS(buttons); i++)
		lf_ui_button_click(LF_UI_BUTTON(lf_ui_manager_get_frame(ui, buttons[i])), 0);

	/* the session goes before the UI: nothing dangles */
	g_clear_object(&session);
	for (i = 0; i < G_N_ELEMENTS(buttons); i++)
		lf_ui_button_click(LF_UI_BUTTON(lf_ui_manager_get_frame(ui, buttons[i])), 0);
	lf_ui_manager_update(ui, 0.1);
	g_clear_object(&ui);
	lf_ts_world_teardown(&world);
}

/* the windows cannot be created twice */
static void
test_create_twice(
	Mw            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;

	(void)data;
	g_assert_null(lf_ui_spellbook_window_create(t->ui, t->session, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);
	g_assert_null(lf_ui_spellmaker_window_create(t->ui, t->session, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);
	g_assert_null(lf_ui_potion_maker_window_create(t->ui, t->session, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);
	g_assert_null(lf_ui_item_maker_window_create(t->ui, t->session, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);
	g_assert_null(lf_ui_use_magic_item_window_create(t->ui, t->session, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_error(&error);
	g_assert_null(lf_ui_active_effects_create(t->ui, t->session, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
}

/* ------------------------------------------------------------------ */
/* the effect choice window (M5 integration)                           */
/* ------------------------------------------------------------------ */

/* casts Create Item on the player, which waits for the item choice */
static void
create_item_on_player(Mw *t)
{
	g_autoptr(LfEffectBundle) bundle = NULL;
	LfEffectManager *manager;

	manager = lf_entity_get_effects(LF_ENTITY(t->player));
	bundle = lf_effect_manager_create_bundle_for_key(manager, LF_BUNDLE_TYPE_SPELL, "CreateItem");
	g_assert_nonnull(lf_effect_manager_assign_bundle(manager, bundle,
	                                                 LF_ASSIGN_FLAGS_BYPASS_SAVING_THROWS));
	g_assert_nonnull(lf_effects_find_choice(manager));
}

/*
 * The HUD's update opens the window for a pending choice; a row answers
 * it (the conjured item arrives), closing the window any other way
 * cancels, and nothing reopens afterwards.
 */
static void
test_effect_choice(
	Mw            *t,
	gconstpointer  data
){
	LfEffectManager *manager;
	LfItemCollection *items;
	guint before;

	(void)data;
	manager = lf_entity_get_effects(LF_ENTITY(t->player));
	items = lf_entity_get_items(LF_ENTITY(t->player));
	before = lf_item_collection_get_count(items);

	/* nothing pending: the update opens nothing */
	lf_ui_manager_update(t->ui, 0.1);
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_EFFECT_CHOICE));
	g_assert_null(lf_ui_effect_choice_window_get_effect_key(t->ui));

	/* answered with a row */
	create_item_on_player(t);
	lf_ui_manager_update(t->ui, 0.1);
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_EFFECT_CHOICE));
	g_assert_cmpstr(lf_ui_effect_choice_window_get_effect_key(t->ui), ==, "CreateItem");
	g_assert_cmpstr(text_of(t, "EffectChoiceWindowPickerTitle"), !=, "");
	g_assert_true(picker_find(t, "EffectChoiceWindowPicker", "Steel Dagger", TRUE));
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_EFFECT_CHOICE));
	g_assert_null(lf_effects_find_choice(manager));
	g_assert_cmpuint(lf_item_collection_get_count(items), ==, before + 1);
	lf_ui_manager_update(t->ui, 0.1);
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_EFFECT_CHOICE));

	/* another window open: the choice waits for it to close */
	create_item_on_player(t);
	g_assert_true(lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_SPELLBOOK));
	lf_ui_manager_update(t->ui, 0.1);
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_EFFECT_CHOICE));
	lf_ui_windows_close(t->ui, LF_UI_WINDOW_KIND_SPELLBOOK);
	lf_ui_manager_update(t->ui, 0.1);
	g_assert_true(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_EFFECT_CHOICE));

	/* closed without an answer: cancelled, no item, no reopening */
	lf_ui_windows_close(t->ui, LF_UI_WINDOW_KIND_EFFECT_CHOICE);
	g_assert_null(lf_effects_find_choice(manager));
	lf_ui_manager_update(t->ui, 0.1);
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_EFFECT_CHOICE));
	g_assert_cmpuint(lf_item_collection_get_count(items), ==, before + 1);

	/* the cancel click beside the picker */
	create_item_on_player(t);
	lf_ui_manager_update(t->ui, 0.1);
	click(t, "EffectChoiceWindowPicker");
	g_assert_false(lf_ui_windows_is_open(t->ui, LF_UI_WINDOW_KIND_EFFECT_CHOICE));
	g_assert_null(lf_effects_find_choice(manager));
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

#define ADD(path, func) g_test_add(path, Mw, NULL, mw_setup, func, mw_teardown)
	ADD("/magic-windows/icons-and-art", test_icons_and_text);
	ADD("/magic-windows/spellbook/list", test_spellbook_list);
	ADD("/magic-windows/spellbook/cast", test_spellbook_cast);
	ADD("/magic-windows/spellbook/edit", test_spellbook_edit);
	ADD("/magic-windows/spellbook/buy", test_spellbook_buy);
	ADD("/magic-windows/spellmaker", test_spellmaker);
	ADD("/magic-windows/active-effects", test_active_effects);
	ADD("/magic-windows/use-magic-item", test_use_magic_item);
	ADD("/magic-windows/potion-maker", test_potion_maker);
	ADD("/magic-windows/item-maker", test_item_maker);
	ADD("/magic-windows/gate-and-routing", test_gate_and_routing);
	ADD("/magic-windows/create-twice", test_create_twice);
	ADD("/magic-windows/effect-choice", test_effect_choice);
#undef ADD
	g_test_add_func("/magic-windows/no-player", test_no_player);

	return g_test_run();
}
