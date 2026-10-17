/*
 * lf-ui-spellbook-window.c - the spellbook
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Daggerfall Unity's DaggerfallSpellBookWindow (MIT License, Copyright
 * (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity) over the user's art:
 * SPBK00I0.IMG (SPBK01I0.IMG in buy mode), 259x164, centred over the
 * dimmed world, with DFU's rectangles:
 *
 * - the spell list (5, 13) 110x130, 16 rows of "cost - name"; spells
 *   the player cannot afford are desaturated; the arrows (121, 11) and
 *   (121, 132) select the previous and next spell;
 * - the selected spell: its name (123, 2; a click renames it), the
 *   player's spell points (214, 2), its icon (149, 14; a click opens
 *   the icon picker), target (182, 14) and element (223, 14) icons, and
 *   up to three effect panels (138, 40 / 78 / 116) with the effect's
 *   group and subgroup; a click on a panel shows the effect's TEXT.RSC
 *   spellbook description;
 * - Delete (3, 152) with a confirmation, Up (48, 152), Sort (90, 152:
 *   alphabetical, or by cost when already alphabetical) with a
 *   confirmation, Down (132, 152), Exit (216, 149).
 *
 * A click on the selected row again (DFU's double click), or the Cast
 * button under the art, readies the spell through
 * lf_effect_manager_set_ready_spell() (a lycanthrope's spell costs
 * nothing) and closes the window; a refusal shows its reason.
 *
 * Buy mode (lf_ui_spellbook_window_set_buy_mode(); guild spell sellers
 * open it from M6): the standard spells of the user's SPELLS.STD except
 * the internal "!" ones, sorted by name, at four times their spell
 * point cost (the trade price: the building's quality arrives with M6);
 * the gold (116, 154) and cost (76, 154) labels; Buy (3, 152, or a
 * second click on the selected row) asks, takes the gold and adds the
 * spell to the player's spellbook.  Closing the window leaves buy mode.
 *
 * The view state lives in w->spellbook_state (SpellbookState).  See
 * docs/ui/magic-windows.org.
 */

#include "librefall.h"
#include "ui/windows/magic/lf-ui-magic-private.h"

#include <string.h>

#define SB_ART             "classic:SPBK00I0.IMG"
#define SB_BUY_ART         "classic:SPBK01I0.IMG"
#define SB_MAIN_W          (259.0f)
#define SB_MAIN_H          (164.0f)
#define SB_ROWS            (16)
#define SB_ROW_H           (8.0f)
#define SB_EFFECTS         (3)
#define SB_PRICE_FACTOR    (4)
#define SB_NAME_MAX        (24)
#define SB_TEXT_NOT_GOLD   (454)

/* the parts a click acts on */
enum {
	SB_ROW = 0,                     /* .. SB_ROW + SB_ROWS - 1 */
	SB_SCROLL_UP = 100,
	SB_SCROLL_DOWN,
	SB_DELETE,
	SB_BUY,
	SB_MOVE_UP,
	SB_SORT,
	SB_MOVE_DOWN,
	SB_EXIT,
	SB_NAME,
	SB_ICON,
	SB_EFFECT,                      /* .. SB_EFFECT + 2 */
	SB_CAST = SB_EFFECT + SB_EFFECTS,
	SB_POPUP_YES,
	SB_POPUP_NO,
	SB_PROMPT_OK,
	SB_PROMPT_CANCEL,
	SB_ICONS_CANCEL,
	SB_ICON_PICK = 200              /* .. + LF_UI_MAGIC_ICON_COUNT - 1 */
};

/* what a question confirms */
enum {
	PENDING_NONE = -1,
	PENDING_DELETE,
	PENDING_SORT,
	PENDING_BUY
};

/* the window's view state (w->spellbook_state) */
typedef struct {
	gboolean         buy_mode;
	LfUiMagicList    spells;
	GPtrArray       *offered;       /* LfEffectBundleSettings, buy mode */
	gint             presented;     /* buy mode: the price of the selection */
	LfUiMagicPopup   popup;
	LfUiMagicPrompt  prompt;
	gboolean         icons_open;
} SpellbookState;

static void
spellbook_state_free(gpointer data)
{
	SpellbookState *state;

	state = (SpellbookState *)data;
	lf_ui_magic_list_clear(&state->spells);
	g_clear_pointer(&state->offered, g_ptr_array_unref);
	lf_ui_magic_popup_clear(&state->popup);
	lf_ui_magic_prompt_clear(&state->prompt);
	g_free(state);
}

static SpellbookState *
sb_state(LfUiWindows *w)
{
	return (SpellbookState *)w->spellbook_state;
}

static LfUiMagicPrompt *
sb_prompt(LfUiWindows *w)
{
	return sb_state(w) != NULL ? &sb_state(w)->prompt : NULL;
}

/* --- spells --- */

/* the spell shown at list index @index (borrowed), or NULL */
static LfEffectBundleSettings *
spell_at(
	SpellbookState   *state,
	LfUiMagicContext *ctx,
	gint              index
){
	if (index < 0)
		return NULL;
	if (state->buy_mode)
		return state->offered != NULL && (guint)index < state->offered->len ?
		       (LfEffectBundleSettings *)g_ptr_array_index(state->offered, (guint)index) : NULL;
	return ctx->spellbook != NULL ? lf_spellbook_get_spell(ctx->spellbook, (guint)index) : NULL;
}

/*
 * spell_cost:
 * FormulaHelper.CalculateTotalEffectCosts with the player's skills; a
 * lycanthrope's spell shows 0 (DFU: it is free though classic shows a
 * cost).
 */
static gint
spell_cost(
	LfUiMagicContext       *ctx,
	LfEffectBundleSettings *spell
){
	gint points;

	if (g_strcmp0(spell->tag, LF_UI_MAGIC_TAG_LYCANTHROPE) == 0)
		return 0;
	points = 0;
	if (ctx->registry != NULL)
		lf_magic_total_costs(ctx->registry, spell, LF_ENTITY(ctx->player), NULL, &points);
	return points;
}

static gint
compare_by_name(
	gconstpointer a,
	gconstpointer b
){
	const LfEffectBundleSettings *x;
	const LfEffectBundleSettings *y;

	x = *(LfEffectBundleSettings * const *)a;
	y = *(LfEffectBundleSettings * const *)b;
	return g_strcmp0(x->name, y->name);
}

/*
 * load_offered:
 * LoadSpellsForSale: every standard spell that converts, without the
 * internal ones starting with '!', sorted by name (classic allows
 * buying a spell twice).
 */
static void
load_offered(
	SpellbookState   *state,
	LfUiMagicContext *ctx
){
	LfSpellsStd *spells;
	guint count;
	guint i;

	g_clear_pointer(&state->offered, g_ptr_array_unref);
	state->offered = g_ptr_array_new_with_free_func(
		(GDestroyNotify)lf_effect_bundle_settings_unref);
	spells = ctx->magic != NULL ? lf_magic_get_spells(ctx->magic) : NULL;
	if (spells == NULL || ctx->registry == NULL)
		return;
	count = lf_spells_std_get_count(spells);
	for (i = 0; i < count; i++) {
		const LfSpellRecord *record;
		LfEffectBundleSettings *spell;

		record = lf_spells_std_get_record(spells, i);
		if (record == NULL || record->name == NULL || record->name[0] == '!')
			continue;
		spell = lf_effect_registry_spell_to_bundle_settings(ctx->registry, record,
		                                                    LF_BUNDLE_TYPE_SPELL, NULL);
		if (spell != NULL)
			g_ptr_array_add(state->offered, spell);
	}
	g_ptr_array_sort(state->offered, compare_by_name);
}

/* RefreshSpellsList: the rows, desaturated when unaffordable */
static void
fill_list(
	SpellbookState   *state,
	LfUiMagicContext *ctx
){
	guint count;
	guint i;
	gint magicka;

	lf_ui_magic_list_reset(&state->spells);
	if (state->buy_mode)
		count = state->offered != NULL ? state->offered->len : 0;
	else
		count = ctx->spellbook != NULL ? lf_spellbook_get_count(ctx->spellbook) : 0;
	magicka = lf_entity_get_magicka(LF_ENTITY(ctx->player));
	for (i = 0; i < count; i++) {
		g_autofree gchar *label = NULL;
		LfEffectBundleSettings *spell;
		gint cost;

		spell = spell_at(state, ctx, (gint)i);
		if (spell == NULL)
			continue;
		cost = spell_cost(ctx, spell);
		label = g_strdup_printf("%d - %s", cost, spell->name != NULL ? spell->name : "");
		lf_ui_magic_list_add(&state->spells, label, !state->buy_mode && magicka < cost);
	}
}

/* the group and subgroup labels of effect panel @slot */
static void
show_effect_labels(
	LfUiWindows      *w,
	LfUiMagicContext *ctx,
	guint             slot,
	const gchar      *key
){
	g_autofree gchar *group_name = NULL;
	g_autofree gchar *subgroup_name = NULL;
	LfEffect *template;

	group_name = g_strdup_printf("SpellbookWindowEffect%uGroup", slot);
	subgroup_name = g_strdup_printf("SpellbookWindowEffect%uSubgroup", slot);
	if (key == NULL) {
		lf_ui_win_set_text(w, group_name, NULL);
		lf_ui_win_set_text(w, subgroup_name, NULL);
		return;
	}
	template = ctx->registry != NULL ? lf_effect_registry_get_template(ctx->registry, key) : NULL;
	if (template == NULL) {
		/* SetEffectLabels: effectNotFoundError and the key */
		lf_ui_win_set_text(w, group_name, "Effect not found");
		lf_ui_win_set_text(w, subgroup_name, key);
		return;
	}
	lf_ui_win_set_text(w, group_name, lf_effect_get_properties(template)->group_name);
	lf_ui_win_set_text(w, subgroup_name, lf_effect_get_properties(template)->subgroup_name);
}

/* UpdateSelection: name, effect panels, icons; the buy mode price */
static void
show_selection(
	LfUiWindows      *w,
	SpellbookState   *state,
	LfUiMagicContext *ctx
){
	g_autofree gchar *icon = NULL;
	g_autofree gchar *target = NULL;
	g_autofree gchar *element = NULL;
	g_autofree gchar *cost = NULL;
	LfEffectBundleSettings *spell;
	guint i;

	spell = spell_at(state, ctx, state->spells.selected);
	state->presented = 0;
	if (spell == NULL) {
		lf_ui_win_set_text(w, "SpellbookWindowName", NULL);
		for (i = 0; i < SB_EFFECTS; i++)
			show_effect_labels(w, ctx, i, NULL);
		lf_ui_win_set_shown(w, "SpellbookWindowIcon", FALSE);
		lf_ui_win_set_shown(w, "SpellbookWindowTarget", FALSE);
		lf_ui_win_set_shown(w, "SpellbookWindowElement", FALSE);
		lf_ui_win_set_text(w, "SpellbookWindowCost", NULL);
		return;
	}

	lf_ui_win_set_text(w, "SpellbookWindowName", spell->name);
	for (i = 0; i < SB_EFFECTS; i++) {
		LfEffectEntry *entry;

		entry = lf_effect_bundle_settings_get_effect(spell, i);
		show_effect_labels(w, ctx, i, entry != NULL ? entry->key : NULL);
	}

	icon = lf_ui_magic_icon_source(w, spell->icon_index);
	target = lf_ui_magic_target_source(spell->target, FALSE);
	element = lf_ui_magic_element_source(spell->element, FALSE);
	lf_ui_win_set_source(w, "SpellbookWindowIcon", icon);
	lf_ui_win_set_shown(w, "SpellbookWindowIcon", TRUE);
	if (target != NULL)
		lf_ui_win_set_source(w, "SpellbookWindowTarget", target);
	lf_ui_win_set_shown(w, "SpellbookWindowTarget", target != NULL);
	if (element != NULL)
		lf_ui_win_set_source(w, "SpellbookWindowElement", element);
	lf_ui_win_set_shown(w, "SpellbookWindowElement", element != NULL);

	/* buy mode: the player casting cost times four */
	if (state->buy_mode) {
		state->presented = spell_cost(ctx, spell) * SB_PRICE_FACTOR;
		cost = g_strdup_printf("%d", state->presented);
	}
	lf_ui_win_set_text(w, "SpellbookWindowCost", cost);
}

/*
 * refresh:
 * The art of the mode, the list, the selection, the spell points or
 * the gold, the mode's buttons and the overlays.
 */
static void
refresh(LfUiWindows *w)
{
	g_auto(LfUiMagicContext) ctx = { NULL, NULL, NULL, NULL, NULL, NULL };
	g_autofree gchar *points = NULL;
	g_autofree gchar *gold = NULL;
	SpellbookState *state;
	const gchar *art;

	state = sb_state(w);
	if (state == NULL)
		return;
	art = state->buy_mode ? SB_BUY_ART : SB_ART;
	lf_ui_win_set_source(w, "SpellbookWindowMain", art);
	lf_ui_magic_fit_art(w, "SpellbookWindowMain", art);

	if (!lf_ui_magic_context(w, &ctx)) {
		lf_ui_magic_list_reset(&state->spells);
		state->spells.selected = -1;
	} else {
		fill_list(state, &ctx);
	}
	lf_ui_magic_list_select(&state->spells, state->spells.selected);
	lf_ui_magic_list_show(w, &state->spells);
	if (ctx.player != NULL) {
		show_selection(w, state, &ctx);
		points = g_strdup_printf("%d/%d", lf_entity_get_magicka(LF_ENTITY(ctx.player)),
		                         lf_entity_get_max_magicka(LF_ENTITY(ctx.player)));
		gold = lf_ui_magic_gold_text(&ctx);
	}
	lf_ui_win_set_text(w, "SpellbookWindowPoints", state->buy_mode ? NULL : points);
	lf_ui_win_set_text(w, "SpellbookWindowGold", state->buy_mode ? gold : NULL);

	/* the bottom row of the mode */
	lf_ui_win_set_shown(w, "SpellbookWindowDelete", !state->buy_mode);
	lf_ui_win_set_shown(w, "SpellbookWindowMoveUp", !state->buy_mode);
	lf_ui_win_set_shown(w, "SpellbookWindowSort", !state->buy_mode);
	lf_ui_win_set_shown(w, "SpellbookWindowMoveDown", !state->buy_mode);
	lf_ui_win_set_shown(w, "SpellbookWindowBuy", state->buy_mode);
	lf_ui_magic_set_button_text(w, "SpellbookWindowCast", state->buy_mode ? "Buy" : "Cast");

	lf_ui_magic_icon_picker_show(w, "SpellbookWindow", state->icons_open);
	lf_ui_magic_prompt_show(w, &state->prompt);
	lf_ui_magic_popup_show(w, &state->popup);
}

/* --- actions --- */

/*
 * cast_selected:
 * SpellsListBox_OnUseSelectedItem: the selected spell becomes the ready
 * spell and the window closes; a refusal keeps the window open with its
 * reason.
 */
static void
cast_selected(
	LfUiWindows      *w,
	SpellbookState   *state,
	LfUiMagicContext *ctx
){
	g_autoptr(GError) error = NULL;
	LfEffectBundleSettings *spell;
	gboolean free_cast;

	spell = spell_at(state, ctx, state->spells.selected);
	if (spell == NULL || ctx->effects == NULL)
		return;
	free_cast = g_strcmp0(spell->tag, LF_UI_MAGIC_TAG_LYCANTHROPE) == 0;
	if (!lf_effect_manager_set_ready_spell(ctx->effects, spell, free_cast, &error)) {
		g_autofree gchar *text = NULL;

		text = lf_ui_magic_sentence(error->message);
		lf_ui_magic_popup_message(&state->popup, text, PENDING_NONE);
		return;
	}
	lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_SPELLBOOK);
}

/* BuyButton_OnMouseClick: enough gold, then the question */
static void
ask_buy(
	LfUiWindows      *w,
	SpellbookState   *state,
	LfUiMagicContext *ctx
){
	g_autofree gchar *question = NULL;
	LfEffectBundleSettings *spell;

	spell = spell_at(state, ctx, state->spells.selected);
	if (spell == NULL)
		return;
	if (lf_entity_get_gold(LF_ENTITY(ctx->player)) < state->presented) {
		g_autofree gchar *text = NULL;

		text = lf_ui_magic_text_record(w, SB_TEXT_NOT_GOLD, "You do not have enough gold.");
		lf_ui_magic_popup_message(&state->popup, text, PENDING_NONE);
		return;
	}
	question = g_strdup_printf("Buy %s for %d gold?", spell->name != NULL ? spell->name : "",
	                           state->presented);
	lf_ui_magic_popup_question(&state->popup, question, "Yes", "No", PENDING_BUY);
}

/* ConfirmTrade_OnButtonClick: the gold goes, the spell joins the book */
static void
buy_selected(
	SpellbookState   *state,
	LfUiMagicContext *ctx
){
	LfEffectBundleSettings *spell;
	gint gold;

	spell = spell_at(state, ctx, state->spells.selected);
	gold = lf_entity_get_gold(LF_ENTITY(ctx->player));
	if (spell == NULL || ctx->spellbook == NULL || gold < state->presented)
		return;
	lf_entity_set_gold(LF_ENTITY(ctx->player), gold - state->presented);
	lf_spellbook_add_spell(ctx->spellbook, spell);
}

/*
 * ask_delete:
 * DeleteButton_OnMouseClick: vampire and lycanthrope spells cannot go
 * (there is no way to get them back); the others are asked about.
 */
static void
ask_delete(
	SpellbookState   *state,
	LfUiMagicContext *ctx
){
	LfEffectBundleSettings *spell;

	spell = spell_at(state, ctx, state->spells.selected);
	if (spell == NULL)
		return;
	if (g_strcmp0(spell->tag, LF_UI_MAGIC_TAG_VAMPIRE) == 0) {
		lf_ui_magic_popup_message(&state->popup, "You cannot delete a vampire spell.",
		                          PENDING_NONE);
		return;
	}
	if (g_strcmp0(spell->tag, LF_UI_MAGIC_TAG_LYCANTHROPE) == 0) {
		lf_ui_magic_popup_message(&state->popup, "You cannot delete a lycanthrope spell.",
		                          PENDING_NONE);
		return;
	}
	lf_ui_magic_popup_question(&state->popup, "Delete this spell?", "Yes", "No", PENDING_DELETE);
}

/* the spellbook's order equals @order (an array of the same settings) */
static gboolean
spellbook_matches(
	LfSpellbook *book,
	GPtrArray   *order
){
	guint i;

	for (i = 0; i < order->len; i++)
		if (lf_spellbook_get_spell(book, i) != g_ptr_array_index(order, i))
			return FALSE;
	return TRUE;
}

/* reorders the spellbook to @order (move by move) */
static void
spellbook_apply(
	LfSpellbook *book,
	GPtrArray   *order
){
	guint i;

	for (i = 0; i < order->len; i++) {
		guint j;
		guint count;

		count = lf_spellbook_get_count(book);
		for (j = i; j < count; j++) {
			if (lf_spellbook_get_spell(book, j) == g_ptr_array_index(order, i)) {
				if (j != i)
					lf_spellbook_move_spell(book, j, i);
				break;
			}
		}
	}
}

/* the costs of sorting by cost, through the context */
typedef struct {
	LfEffectBundleSettings *spell;
	gint                    cost;
} CostEntry;

static gint
compare_cost_entry(
	gconstpointer a,
	gconstpointer b
){
	const CostEntry *x;
	const CostEntry *y;

	x = (const CostEntry *)a;
	y = (const CostEntry *)b;
	if (x->cost != y->cost)
		return x->cost < y->cost ? -1 : 1;
	return g_strcmp0(x->spell->name, y->spell->name);
}

/*
 * sort_spells:
 * SortSpellsConfirm_OnButtonClick: alphabetical (PlayerEntity
 * .SortSpellsAlpha); a list already in that order is sorted by spell
 * point cost instead (SortSpellsPointCost).  Both sorts are stable.
 */
static void
sort_spells(LfUiMagicContext *ctx)
{
	g_autoptr(GPtrArray) order = NULL;
	g_autoptr(GArray) costs = NULL;
	guint count;
	guint i;

	if (ctx->spellbook == NULL)
		return;
	count = lf_spellbook_get_count(ctx->spellbook);
	order = g_ptr_array_new();
	for (i = 0; i < count; i++)
		g_ptr_array_add(order, lf_spellbook_get_spell(ctx->spellbook, i));
	g_ptr_array_sort(order, compare_by_name);
	if (!spellbook_matches(ctx->spellbook, order)) {
		spellbook_apply(ctx->spellbook, order);
		return;
	}

	costs = g_array_new(FALSE, FALSE, sizeof(CostEntry));
	for (i = 0; i < count; i++) {
		CostEntry entry;

		entry.spell = lf_spellbook_get_spell(ctx->spellbook, i);
		entry.cost = spell_cost(ctx, entry.spell);
		g_array_append_val(costs, entry);
	}
	g_array_sort(costs, compare_cost_entry);
	g_ptr_array_set_size(order, 0);
	for (i = 0; i < costs->len; i++)
		g_ptr_array_add(order, g_array_index(costs, CostEntry, i).spell);
	spellbook_apply(ctx->spellbook, order);
}

/*
 * replace_spell:
 * PlayerEntity.SetSpell: spells are shared records, so a changed copy
 * takes the old one's place.
 */
static void
replace_spell(
	LfSpellbook            *book,
	guint                   index,
	LfEffectBundleSettings *spell
){
	guint count;

	if (!lf_spellbook_remove_spell(book, index))
		return;
	lf_spellbook_add_spell(book, spell);
	count = lf_spellbook_get_count(book);
	if (count > 0 && index != count - 1)
		lf_spellbook_move_spell(book, count - 1, index);
}

/* RenameSpellPromptHandler: a blank name changes nothing */
static void
rename_selected(
	LfUiWindows      *w,
	SpellbookState   *state,
	LfUiMagicContext *ctx
){
	g_autoptr(LfEffectBundleSettings) copy = NULL;
	LfEffectBundleSettings *spell;
	const gchar *name;

	name = lf_ui_magic_prompt_text(&state->prompt);
	lf_ui_magic_prompt_close(w, &state->prompt);
	spell = spell_at(state, ctx, state->spells.selected);
	if (spell == NULL || name[0] == '\0' || state->buy_mode)
		return;
	copy = lf_effect_bundle_settings_copy(spell);
	lf_effect_bundle_settings_set_name(copy, name);
	replace_spell(ctx->spellbook, (guint)state->spells.selected, copy);
}

/* IconPicker_OnClose: the chosen icon */
static void
set_icon(
	SpellbookState   *state,
	LfUiMagicContext *ctx,
	gint              icon
){
	g_autoptr(LfEffectBundleSettings) copy = NULL;
	LfEffectBundleSettings *spell;

	spell = spell_at(state, ctx, state->spells.selected);
	if (spell == NULL || state->buy_mode)
		return;
	copy = lf_effect_bundle_settings_copy(spell);
	copy->icon_index = icon;
	g_clear_pointer(&copy->icon_pack, g_free);
	replace_spell(ctx->spellbook, (guint)state->spells.selected, copy);
}

/* SpellEffectPanelClick: the effect's spellbook description */
static void
show_effect(
	LfUiWindows      *w,
	SpellbookState   *state,
	LfUiMagicContext *ctx,
	guint             slot
){
	g_autoptr(LfEffect) effect = NULL;
	g_autofree gchar *text = NULL;
	LfEffectBundleSettings *spell;
	LfEffectEntry *entry;

	spell = spell_at(state, ctx, state->spells.selected);
	if (spell == NULL || spell->version < LF_EFFECT_BUNDLE_VERSION || ctx->registry == NULL)
		return;
	entry = lf_effect_bundle_settings_get_effect(spell, slot);
	if (entry == NULL)
		return;
	effect = lf_effect_registry_instantiate(ctx->registry, entry->key, &entry->settings);
	if (effect == NULL)
		return;
	text = lf_ui_magic_effect_text(w, effect, &entry->settings, FALSE);
	lf_ui_magic_popup_message(&state->popup, text, PENDING_NONE);
}

/* the popup's Yes / No (or a click beside a message) */
static void
popup_answer(
	LfUiWindows      *w,
	SpellbookState   *state,
	LfUiMagicContext *ctx,
	gboolean          yes
){
	gint pending;
	gboolean question;

	pending = state->popup.pending;
	question = state->popup.kind == LF_UI_MAGIC_POPUP_QUESTION;
	lf_ui_magic_popup_close(&state->popup);
	if (!question || !yes || ctx->player == NULL)
		return;
	switch (pending) {
	case PENDING_DELETE:
		if (ctx->spellbook != NULL && state->spells.selected >= 0)
			lf_spellbook_remove_spell(ctx->spellbook, (guint)state->spells.selected);
		break;
	case PENDING_SORT:
		sort_spells(ctx);
		state->spells.selected = lf_spellbook_get_count(ctx->spellbook) > 0 ? 0 : -1;
		state->spells.scroll = 0;
		break;
	case PENDING_BUY:
		buy_selected(state, ctx);
		break;
	default:
		break;
	}
	(void)w;
}

static void
spellbook_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	g_auto(LfUiMagicContext) ctx = { NULL, NULL, NULL, NULL, NULL, NULL };
	SpellbookState *state;
	gint index;

	(void)args;
	state = sb_state(w);
	if (state == NULL)
		return;
	if (!lf_ui_magic_context(w, &ctx)) {
		if (id == SB_EXIT)
			lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_SPELLBOOK);
		return;
	}

	/* the overlays are modal: a popup, then the prompt, then the icons */
	if (lf_ui_magic_popup_is_open(&state->popup)) {
		if (id == SB_POPUP_YES || id == SB_POPUP_NO)
			popup_answer(w, state, &ctx, id == SB_POPUP_YES);
	} else if (state->prompt.open) {
		if (id == SB_PROMPT_OK)
			rename_selected(w, state, &ctx);
		else if (id == SB_PROMPT_CANCEL)
			lf_ui_magic_prompt_close(w, &state->prompt);
	} else if (state->icons_open) {
		if (id >= SB_ICON_PICK && id < SB_ICON_PICK + LF_UI_MAGIC_ICON_COUNT)
			set_icon(state, &ctx, id - SB_ICON_PICK);
		if (id == SB_ICONS_CANCEL || (id >= SB_ICON_PICK && id < SB_ICON_PICK + LF_UI_MAGIC_ICON_COUNT))
			state->icons_open = FALSE;
	} else if (id >= SB_ROW && id < SB_ROW + SB_ROWS) {
		/* a click selects; a click on the selection uses it */
		index = lf_ui_magic_list_row_index(&state->spells, id - SB_ROW);
		if (index >= 0 && index == state->spells.selected) {
			if (state->buy_mode)
				ask_buy(w, state, &ctx);
			else
				cast_selected(w, state, &ctx);
		} else if (index >= 0) {
			lf_ui_magic_list_select(&state->spells, index);
		}
	} else {
		switch (id) {
		case SB_SCROLL_UP:
			if (state->spells.selected > 0)
				lf_ui_magic_list_select(&state->spells, state->spells.selected - 1);
			break;
		case SB_SCROLL_DOWN:
			if (state->spells.selected + 1 < (gint)lf_ui_magic_list_count(&state->spells))
				lf_ui_magic_list_select(&state->spells, state->spells.selected + 1);
			break;
		case SB_DELETE:
			if (!state->buy_mode)
				ask_delete(state, &ctx);
			break;
		case SB_BUY:
			if (state->buy_mode)
				ask_buy(w, state, &ctx);
			break;
		case SB_CAST:
			if (state->buy_mode)
				ask_buy(w, state, &ctx);
			else
				cast_selected(w, state, &ctx);
			break;
		case SB_MOVE_UP:
			/* SwapButton_OnMouseClick */
			if (!state->buy_mode && state->spells.selected > 0) {
				lf_spellbook_move_spell(ctx.spellbook, (guint)state->spells.selected,
				                        (guint)state->spells.selected - 1);
				state->spells.selected--;
			}
			break;
		case SB_MOVE_DOWN:
			if (!state->buy_mode && state->spells.selected >= 0 &&
			    (guint)state->spells.selected + 1 < lf_spellbook_get_count(ctx.spellbook)) {
				lf_spellbook_move_spell(ctx.spellbook, (guint)state->spells.selected,
				                        (guint)state->spells.selected + 1);
				state->spells.selected++;
			}
			break;
		case SB_SORT:
			if (!state->buy_mode)
				lf_ui_magic_popup_question(&state->popup, "Sort the spells?", "Yes", "No",
				                           PENDING_SORT);
			break;
		case SB_EXIT:
			lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_SPELLBOOK);
			return;
		case SB_NAME:
			if (!state->buy_mode && spell_at(state, &ctx, state->spells.selected) != NULL)
				lf_ui_magic_prompt_open(w, &state->prompt, "Enter the spell name:",
				                        spell_at(state, &ctx, state->spells.selected)->name);
			break;
		case SB_ICON:
			if (!state->buy_mode && spell_at(state, &ctx, state->spells.selected) != NULL)
				state->icons_open = TRUE;
			break;
		default:
			if (id >= SB_EFFECT && id < SB_EFFECT + SB_EFFECTS)
				show_effect(w, state, &ctx, (guint)(id - SB_EFFECT));
			break;
		}
	}
	if (lf_ui_windows_is_open(w->ui, LF_UI_WINDOW_KIND_SPELLBOOK))
		refresh(w);
}

/* --- scripts --- */

/* OnShow (DFU OnPush + SetDefaults): the first spell selected */
static void
on_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	g_auto(LfUiMagicContext) ctx = { NULL, NULL, NULL, NULL, NULL, NULL };
	LfUiWindows *w;
	SpellbookState *state;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = sb_state(w);
	if (state != NULL) {
		lf_ui_magic_popup_close(&state->popup);
		lf_ui_magic_prompt_close(w, &state->prompt);
		state->icons_open = FALSE;
		g_clear_pointer(&state->offered, g_ptr_array_unref);
		if (state->buy_mode && lf_ui_magic_context(w, &ctx))
			load_offered(state, &ctx);
		state->spells.scroll = 0;
		state->spells.selected = 0;
		refresh(w);
	}
	lf_ui_windows_state_unref(w);
}

/* OnHide: buy mode ends with the window, the prompt lets the keys go */
static void
on_hide(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	SpellbookState *state;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = sb_state(w);
	if (state != NULL) {
		state->buy_mode = FALSE;
		lf_ui_magic_prompt_close(w, &state->prompt);
		g_clear_pointer(&state->offered, g_ptr_array_unref);
	}
	lf_ui_windows_state_unref(w);
}

/* --- building --- */

/* a centred label inside an effect panel */
static void
effect_panel(
	LfUiWindows  *w,
	LfUiFrame    *main_panel,
	guint         slot,
	gfloat        y,
	GError      **error
){
	g_autofree gchar *name = NULL;
	g_autofree gchar *group_name = NULL;
	g_autofree gchar *subgroup_name = NULL;
	LfUiFrame *panel;

	name = g_strdup_printf("SpellbookWindowEffect%u", slot);
	group_name = g_strdup_printf("SpellbookWindowEffect%uGroup", slot);
	subgroup_name = g_strdup_printf("SpellbookWindowEffect%uSubgroup", slot);
	panel = lf_ui_magic_button(w, main_panel, name, 138.0f, y, 118.0f, 28.0f, spellbook_action,
	                           SB_EFFECT + (gint)slot, error);
	lf_ui_magic_label(w, panel, group_name, 59.0f, 5.0f, LF_UI_JUSTIFY_CENTER, error);
	lf_ui_magic_label(w, panel, subgroup_name, 59.0f, 17.0f, LF_UI_JUSTIFY_CENTER, error);
}

/*
 * plaque:
 * M7 polish: the buttons librefall adds beside the classic art (no
 * classic counterpart) stood as bare text under the art and read as a
 * stray label.  A bevelled dark plaque under them makes them buttons:
 * a light stone border and a dark face, @width x @height, anchored with
 * its top centre @dy below the bottom of @below.  Created before the
 * button so it draws under it.
 */
static void
plaque(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	LfUiFrame    *below,
	gfloat        dy,
	gfloat        width,
	gfloat        height,
	GError      **error
){
	g_autofree gchar *face_name = NULL;
	LfUiFrame *border;
	LfUiFrame *face;

	if (parent == NULL || (error != NULL && *error != NULL))
		return;
	border = lf_ui_win_make(w, "Texture", name, parent, error);
	if (border == NULL)
		return;
	lf_ui_frame_set_point(border, LF_UI_POINT_TOP, below, LF_UI_POINT_BOTTOM, 0.0f, dy);
	lf_ui_frame_set_size(border, width, height);
	lf_ui_texture_set_color(LF_UI_TEXTURE(border), 0.55f, 0.53f, 0.50f, 1.0f);
	face_name = g_strconcat(name, "Face", NULL);
	face = lf_ui_win_make(w, "Texture", face_name, border, error);
	if (face == NULL)
		return;
	lf_ui_frame_set_point(face, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER, 0.0f, 0.0f);
	lf_ui_frame_set_size(face, width - 2.0f, height - 2.0f);
	lf_ui_texture_set_color(LF_UI_TEXTURE(face), 0.20f, 0.17f, 0.14f, 1.0f);
}

/*
 * lf_ui_spellbook_window_create:
 * SpellbookWindow (dimmed) > SpellbookWindowPanel (320x200) >
 * SpellbookWindowMain (the art, centred) with the list, labels, icons,
 * effect panels and buttons; SpellbookWindowCast under the art; the
 * icon picker, the prompt and the popup over everything.
 */
LfUiFrame *
lf_ui_spellbook_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *main_panel;
	LfUiFrame *cast;
	SpellbookState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_SPELLBOOK_WINDOW_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already",
		            LF_UI_SPELLBOOK_WINDOW_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);

	/* the view state first: the widgets keep their names in it */
	state = g_new0(SpellbookState, 1);
	lf_ui_magic_list_init(&state->spells, "SpellbookWindowSpell", SB_ROWS);
	lf_ui_magic_popup_init(&state->popup, "SpellbookWindow");
	lf_ui_magic_prompt_init(&state->prompt, "SpellbookWindow", SB_NAME_MAX);
	lf_ui_win_set_state(&w->spellbook_state, &w->spellbook_state_free, state,
	                    spellbook_state_free);

	/* DaggerfallBaseWindow.ScreenDimColor behind the book */
	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_SPELLBOOK_WINDOW_NAME, 0.5f, &panel, &local);

	main_panel = NULL;
	if (panel != NULL)
		main_panel = lf_ui_win_make(w, "Texture", "SpellbookWindowMain", panel, &local);
	if (main_panel != NULL) {
		lf_ui_frame_set_point(main_panel, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER, 0.0f,
		                      0.0f);
		lf_ui_frame_set_size(main_panel, SB_MAIN_W, SB_MAIN_H);
		lf_ui_texture_set_source(LF_UI_TEXTURE(main_panel), SB_ART);
	}

	/* the list and its arrows */
	lf_ui_magic_list_build(w, main_panel, &state->spells, 5.0f, 13.0f, 110.0f, SB_ROW_H,
	                       spellbook_action, SB_ROW, &local);
	lf_ui_magic_list_build_arrows(w, main_panel, &state->spells, 121.0f, 11.0f, 132.0f, 9.0f,
	                              16.0f, spellbook_action, SB_SCROLL_UP, SB_SCROLL_DOWN, &local);

	/* labels */
	lf_ui_magic_label(w, main_panel, "SpellbookWindowName", 123.0f, 2.0f, LF_UI_JUSTIFY_LEFT,
	                  &local);
	lf_ui_magic_button(w, main_panel, "SpellbookWindowNameButton", 123.0f, 2.0f, 90.0f, 10.0f,
	                   spellbook_action, SB_NAME, &local);
	lf_ui_magic_label(w, main_panel, "SpellbookWindowPoints", 214.0f, 2.0f, LF_UI_JUSTIFY_LEFT,
	                  &local);
	lf_ui_magic_label(w, main_panel, "SpellbookWindowCost", 76.0f, 154.0f, LF_UI_JUSTIFY_LEFT,
	                  &local);
	lf_ui_magic_label(w, main_panel, "SpellbookWindowGold", 116.0f, 154.0f, LF_UI_JUSTIFY_LEFT,
	                  &local);

	/* icons; the spell icon opens the picker */
	lf_ui_magic_texture(w, main_panel, "SpellbookWindowIcon", 149.0f, 14.0f, 16.0f, 16.0f, NULL,
	                    &local);
	lf_ui_magic_button(w, main_panel, "SpellbookWindowIconButton", 149.0f, 14.0f, 16.0f, 16.0f,
	                   spellbook_action, SB_ICON, &local);
	lf_ui_magic_texture(w, main_panel, "SpellbookWindowTarget", 182.0f, 14.0f, 24.0f, 16.0f,
	                    NULL, &local);
	lf_ui_magic_texture(w, main_panel, "SpellbookWindowElement", 223.0f, 14.0f, 16.0f, 16.0f,
	                    NULL, &local);

	/* the effect panels */
	if (main_panel != NULL) {
		effect_panel(w, main_panel, 0, 40.0f, &local);
		effect_panel(w, main_panel, 1, 78.0f, &local);
		effect_panel(w, main_panel, 2, 116.0f, &local);
	}

	/* the bottom row: Delete (Buy in buy mode), Up, Sort, Down, Exit */
	lf_ui_magic_button(w, main_panel, "SpellbookWindowDelete", 3.0f, 152.0f, 38.0f, 9.0f,
	                   spellbook_action, SB_DELETE, &local);
	lf_ui_magic_button(w, main_panel, "SpellbookWindowBuy", 3.0f, 152.0f, 38.0f, 9.0f,
	                   spellbook_action, SB_BUY, &local);
	lf_ui_magic_button(w, main_panel, "SpellbookWindowMoveUp", 48.0f, 152.0f, 38.0f, 9.0f,
	                   spellbook_action, SB_MOVE_UP, &local);
	lf_ui_magic_button(w, main_panel, "SpellbookWindowSort", 90.0f, 152.0f, 38.0f, 9.0f,
	                   spellbook_action, SB_SORT, &local);
	lf_ui_magic_button(w, main_panel, "SpellbookWindowMoveDown", 132.0f, 152.0f, 38.0f, 9.0f,
	                   spellbook_action, SB_MOVE_DOWN, &local);
	lf_ui_magic_button(w, main_panel, "SpellbookWindowExit", 216.0f, 149.0f, 43.0f, 15.0f,
	                   spellbook_action, SB_EXIT, &local);

	/* Cast (Buy) under the art: the classic double click as a button */
	cast = NULL;
	if (panel != NULL) {
		/* under the art (without it, at the canvas's bottom) */
		plaque(w, panel, "SpellbookWindowCastPlaque", main_panel, main_panel != NULL ? 2.0f : -16.0f,
		       40.0f, 11.0f, &local);
		cast = lf_ui_win_make(w, "Button", "SpellbookWindowCast", panel, &local);
	}
	if (cast != NULL) {
		lf_ui_frame_set_point(cast, LF_UI_POINT_TOP, main_panel, LF_UI_POINT_BOTTOM, 0.0f,
		                      main_panel != NULL ? 2.0f : -16.0f);
		lf_ui_frame_set_size(cast, 40.0f, 11.0f);
		lf_ui_button_set_text(LF_UI_BUTTON(cast), "Cast");
		lf_ui_win_on_click(cast, w, spellbook_action, SB_CAST);
	}

	/* the overlays */
	lf_ui_magic_icon_picker_build(w, panel, "SpellbookWindow", spellbook_action, SB_ICON_PICK,
	                              SB_ICONS_CANCEL, &local);
	lf_ui_magic_prompt_build(w, panel, &state->prompt, sb_prompt, spellbook_action, SB_PROMPT_OK,
	                         SB_PROMPT_CANCEL, &local);
	lf_ui_magic_popup_build(w, panel, &state->popup, spellbook_action, SB_POPUP_YES,
	                        SB_POPUP_NO, SB_POPUP_NO, &local);

	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_SPELLBOOK_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}

	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_HIDE, on_hide, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	refresh(w);
	return root;
}

/*
 * lf_ui_spellbook_window_set_buy_mode:
 * Switches the mode; an open window rereads its list at once.
 */
gboolean
lf_ui_spellbook_window_set_buy_mode(
	LfUiManager *ui,
	gboolean     buy_mode
){
	g_auto(LfUiMagicContext) ctx = { NULL, NULL, NULL, NULL, NULL, NULL };
	LfUiWindows *w;
	SpellbookState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	state = w != NULL ? sb_state(w) : NULL;
	if (state == NULL)
		return FALSE;
	state->buy_mode = buy_mode != FALSE;
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_SPELLBOOK)) {
		g_clear_pointer(&state->offered, g_ptr_array_unref);
		if (state->buy_mode && lf_ui_magic_context(w, &ctx))
			load_offered(state, &ctx);
		state->spells.scroll = 0;
		state->spells.selected = 0;
		refresh(w);
	}
	return TRUE;
}

gboolean
lf_ui_spellbook_window_get_buy_mode(LfUiManager *ui)
{
	LfUiWindows *w;
	SpellbookState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	state = w != NULL ? sb_state(w) : NULL;
	return state != NULL && state->buy_mode;
}

/*
 * lf_ui_spellbook_window_get_row_spell:
 * M8 (U8.3): the spellbook index a list row shows, for dragging a spell
 * onto an action bar; -1 for an empty row and in the buy mode (the
 * offered spells are not the player's).
 */
gint
lf_ui_spellbook_window_get_row_spell(
	LfUiWindows *w,
	guint        row
){
	SpellbookState *state;

	state = sb_state(w);
	if (state == NULL || state->buy_mode || row >= SB_ROWS)
		return -1;
	return lf_ui_magic_list_row_index(&state->spells, (gint)row);
}
