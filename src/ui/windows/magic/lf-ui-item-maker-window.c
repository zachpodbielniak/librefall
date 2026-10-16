/*
 * lf-ui-item-maker-window.c - the item maker
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Daggerfall Unity's DaggerfallItemMakerWindow and its
 * EnchantmentListPicker (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop, https://github.com/Interkarma/daggerfall-unity)
 * over the user's ITEM00I0.IMG, with DFU's rectangles:
 *
 * - the tabs (175, 6 / 15 / 24 / 33, 81x9; the selected one drawn from
 *   ITEM01I0.IMG): weapons and armor (no arrows), magic items (empty, as
 *   classic), clothing and jewellery, gem ingredients; enchanted items
 *   and potions are never listed;
 * - the item list (263, 49 + 37 n, 50x37, four slots, arrows at (253,
 *   49) and (253, 181)); a click selects the item, a click on the
 *   selected item (196, 68) puts it back;
 * - Powers (8, 183) and Side effects (106, 183): a picker of the
 *   enchantment effects (lf_effect_registry_get_enchantment_templates(),
 *   their lf_effect_get_enchantment_settings() split into powers, cost
 *   above 0, and side effects), filtered as DFU (one instance unless the
 *   effect allows more, weapon-only effects, exclusive enchantments),
 *   then a picker of its variants unless there is one (soul bound always
 *   asks); forced enchantments (lf_effect_get_forced_enchantments(), the
 *   soul of a soul gem) come along, tied to their parent;
 * - the powers (10, 58) and side effect (108, 58) lists, ten rows of
 *   75x12; a click removes an enchantment (with the ones it forced);
 *   at most ten enchantments in all;
 * - the name (52, 3; a click asks for it), the gold (71, 15), the gold
 *   cost (64, 27), the enchantment points used of the item's capacity
 *   (98, 39) from lf_enchant_get_settings_cost() and
 *   lf_enchant_get_capacity();
 * - Enchant (200, 115): an item, enchantments, the gold (TEXT.RSC 1650)
 *   and the capacity (1651); one item of a stack is enchanted
 *   (lf_enchant_apply() with the name), the gold goes, "enchanted"
 *   (1652) shows; Exit (202, 176).
 *
 * The mages guild gates the window from M6; until then
 * lf_ui_windows_open() allows it with `debug.spellmaker-anywhere`.  The
 * view state lives in w->item_maker_state (MakerState).  See
 * docs/ui/magic-windows.org.
 */

#include "librefall.h"
#include "ui/windows/magic/lf-ui-magic-private.h"

#include <string.h>

/* DFU's DaggerfallItemMakerWindow loads the art with
 * alternateAlphaIndex 12 over a 60 % black NativePanel */
#define IM_ART             "classic:ITEM00I0.IMG?alpha=12"
#define IM_BACKDROP_ALPHA  (0.60f)
#define IM_GOLD_ART        "ITEM01I0.IMG"
#define IM_TABS            (4)
#define IM_ITEM_SLOTS      (4)
#define IM_LIST_ROWS       (10)
#define IM_MAX_ENCHANTMENTS (10)
#define IM_NAME_MAX        (24)
#define IM_TEXT_NOT_GOLD   (1650)
#define IM_TEXT_LIMIT      (1651)
#define IM_TEXT_ENCHANTED  (1652)
#define IM_TEXT_NO_ITEM    (1653)
#define IM_TEXT_NO_POWERS  (1657)
#define IM_TEXT_NO_SIDE    (1658)
#define IM_TEMPLATE_ARROW  (131)    /* DFU Weapons.Arrow */

/* the parts a click acts on */
enum {
	IM_TAB = 0,                      /* .. + IM_TABS - 1 */
	IM_ITEM = 10,                    /* .. + IM_ITEM_SLOTS - 1 */
	IM_ITEMS_UP = 20,
	IM_ITEMS_DOWN,
	IM_SELECTED,
	IM_POWERS,
	IM_SIDE_EFFECTS,
	IM_ENCHANT,
	IM_EXIT,
	IM_NAME,
	IM_POPUP_YES,
	IM_POPUP_NO,
	IM_POPUP_CANCEL,
	IM_PROMPT_OK,
	IM_PROMPT_CANCEL,
	IM_PICKER_CANCEL,
	IM_PICKER_UP,
	IM_PICKER_DOWN,
	IM_PICKER_ROW = 40,              /* .. + LF_UI_MAGIC_PICKER_ROWS - 1 */
	IM_POWER_ROW = 60,               /* .. + IM_LIST_ROWS - 1 */
	IM_SIDE_ROW = 80                 /* .. + IM_LIST_ROWS - 1 */
};

/* the picker's stages */
enum {
	PICK_PRIMARY,
	PICK_SECONDARY
};

/* tab order of the buttons (DFU TabPages) */
static const gchar *const tab_names[IM_TABS] = {
	"WeaponsAndArmor", "MagicItems", "ClothingAndMisc", "Ingredients"
};

/* one chosen enchantment: its settings, its own id and its parent's id
 * (forced enchantments; 0 for none) */
typedef struct {
	LfEnchantmentSettings *settings;
	gint                   id;
	gint                   parent;
} Chosen;

static void
chosen_free(gpointer data)
{
	Chosen *chosen;

	chosen = (Chosen *)data;
	lf_enchantment_settings_free(chosen->settings);
	g_free(chosen);
}

/* the window's view state (w->item_maker_state) */
typedef struct {
	gint             tab;
	GPtrArray       *filtered;       /* LfItem (ref): the tab's items */
	guint            scroll;
	LfItem          *selected;       /* ref, NULL none */
	gchar           *name;
	GPtrArray       *powers;         /* Chosen */
	GPtrArray       *side_effects;   /* Chosen */
	gint             next_id;
	gboolean         selecting_powers;
	GPtrArray       *offered;        /* LfEffect (ref) of the primary picker */
	GPtrArray       *variants;       /* LfEnchantmentSettings of the secondary picker */
	LfEffect        *picked;         /* ref: the effect whose variants are offered */
	LfUiMagicPicker  picker;
	LfUiMagicList    power_list;
	LfUiMagicList    side_list;
	LfUiMagicPopup   popup;
	LfUiMagicPrompt  prompt;
	gint             points;
	gint             gold;
	gint             capacity;
} MakerState;

static void
clear_choices(MakerState *state)
{
	if (state->powers != NULL)
		g_ptr_array_set_size(state->powers, 0);
	if (state->side_effects != NULL)
		g_ptr_array_set_size(state->side_effects, 0);
}

static void
maker_state_free(gpointer data)
{
	MakerState *state;

	state = (MakerState *)data;
	g_clear_pointer(&state->filtered, g_ptr_array_unref);
	g_clear_object(&state->selected);
	g_free(state->name);
	g_clear_pointer(&state->powers, g_ptr_array_unref);
	g_clear_pointer(&state->side_effects, g_ptr_array_unref);
	g_clear_pointer(&state->offered, g_ptr_array_unref);
	g_clear_pointer(&state->variants, g_ptr_array_unref);
	g_clear_object(&state->picked);
	lf_ui_magic_picker_clear(&state->picker);
	lf_ui_magic_list_clear(&state->power_list);
	lf_ui_magic_list_clear(&state->side_list);
	lf_ui_magic_popup_clear(&state->popup);
	lf_ui_magic_prompt_clear(&state->prompt);
	g_free(state);
}

static MakerState *
im_state(LfUiWindows *w)
{
	return (MakerState *)w->item_maker_state;
}

static LfUiMagicPrompt *
im_prompt(LfUiWindows *w)
{
	return im_state(w) != NULL ? &im_state(w)->prompt : NULL;
}

/* --- the chosen enchantments --- */

/* the settings of @list as a borrowed-pointer array (for the effects) */
static GPtrArray *
settings_of(GPtrArray *list)
{
	GPtrArray *settings;
	guint i;

	settings = g_ptr_array_new();
	for (i = 0; list != NULL && i < list->len; i++)
		g_ptr_array_add(settings, ((Chosen *)g_ptr_array_index(list, i))->settings);
	return settings;
}

/* every chosen enchantment, powers first (for costs and enchanting) */
static GPtrArray *
all_settings(MakerState *state)
{
	GPtrArray *settings;
	guint i;

	settings = g_ptr_array_new();
	for (i = 0; i < state->powers->len; i++)
		g_ptr_array_add(settings, ((Chosen *)g_ptr_array_index(state->powers, i))->settings);
	for (i = 0; i < state->side_effects->len; i++)
		g_ptr_array_add(settings,
		                ((Chosen *)g_ptr_array_index(state->side_effects, i))->settings);
	return settings;
}

static guint
choice_count(MakerState *state)
{
	return state->powers->len + state->side_effects->len;
}

/* the list the picker adds to */
static GPtrArray *
current_list(MakerState *state)
{
	return state->selecting_powers ? state->powers : state->side_effects;
}

static gboolean
list_has_key(
	GPtrArray   *list,
	const gchar *key
){
	guint i;

	for (i = 0; i < list->len; i++)
		if (g_strcmp0(((Chosen *)g_ptr_array_index(list, i))->settings->effect_key, key) == 0)
			return TRUE;
	return FALSE;
}

static gboolean
list_has_settings(
	GPtrArray                   *list,
	const LfEnchantmentSettings *settings
){
	guint i;

	for (i = 0; i < list->len; i++)
		if (lf_enchantment_settings_equal(((Chosen *)g_ptr_array_index(list, i))->settings,
		                                  settings))
			return TRUE;
	return FALSE;
}

/* adds a copy of @settings to the powers (cost > 0) or the side effects */
static gint
add_chosen(
	MakerState                  *state,
	const LfEnchantmentSettings *settings,
	gint                         parent,
	gboolean                     to_powers
){
	Chosen *chosen;

	chosen = g_new0(Chosen, 1);
	chosen->settings = lf_enchantment_settings_copy(settings);
	chosen->id = ++state->next_id;
	chosen->parent = parent;
	chosen->settings->parent_enchantment = parent;
	g_ptr_array_add(to_powers ? state->powers : state->side_effects, chosen);
	return chosen->id;
}

/* RemoveForcedEnchantments: the children of @id leave both lists */
static void
remove_children(
	MakerState *state,
	gint        id
){
	GPtrArray *lists[2];
	guint l;

	lists[0] = state->powers;
	lists[1] = state->side_effects;
	for (l = 0; l < 2; l++) {
		guint i;

		i = 0;
		while (i < lists[l]->len) {
			if (((Chosen *)g_ptr_array_index(lists[l], i))->parent == id)
				g_ptr_array_remove_index(lists[l], i);
			else
				i++;
		}
	}
}

/* --- items --- */

/* AddFilteredItem */
static gboolean
item_in_tab(
	MakerState *state,
	LfItem     *item
){
	LfItemGroup group;

	if (item == state->selected || lf_item_is_enchanted(item) || lf_ui_magic_item_is_potion(item))
		return FALSE;
	group = lf_item_get_group(item);
	switch (state->tab) {
	case 0:
		/* weapons and armor, without arrows */
		return (group == LF_ITEM_GROUP_WEAPONS || group == LF_ITEM_GROUP_ARMOR) &&
		       lf_item_get_template_index(item) != IM_TEMPLATE_ARROW;
	case 2:
		return group == LF_ITEM_GROUP_MENS_CLOTHING || group == LF_ITEM_GROUP_WOMENS_CLOTHING ||
		       group == LF_ITEM_GROUP_JEWELLERY;
	case 3:
		return group == LF_ITEM_GROUP_GEMS && lf_ui_magic_item_is_ingredient(item);
	case 1:
	default:
		/* classic lists nothing under magic items */
		return FALSE;
	}
}

static void
filter_items(
	MakerState       *state,
	LfUiMagicContext *ctx
){
	LfItemCollection *items;
	guint count;
	guint i;

	g_clear_pointer(&state->filtered, g_ptr_array_unref);
	state->filtered = g_ptr_array_new_with_free_func(g_object_unref);
	items = ctx->player != NULL ? lf_entity_get_items(LF_ENTITY(ctx->player)) : NULL;
	count = items != NULL ? lf_item_collection_get_count(items) : 0;
	for (i = 0; i < count; i++) {
		LfItem *item;

		item = lf_item_collection_get_item(items, i);
		if (item != NULL && item_in_tab(state, item))
			g_ptr_array_add(state->filtered, g_object_ref(item));
	}
}

/* --- showing --- */

/* the label of a chosen enchantment: names and points */
static gchar *
chosen_label(Chosen *chosen)
{
	const LfEnchantmentSettings *s;

	s = chosen->settings;
	if (s->secondary_display_name != NULL && s->secondary_display_name[0] != '\0')
		return g_strdup_printf("%s %s (%d)",
		                       s->primary_display_name != NULL ? s->primary_display_name : "",
		                       s->secondary_display_name, s->enchant_cost);
	return g_strdup_printf("%s (%d)", s->primary_display_name != NULL ?
	                       s->primary_display_name : s->effect_key, s->enchant_cost);
}

static void
fill_list(
	LfUiMagicList *list,
	GPtrArray     *chosen
){
	guint i;

	lf_ui_magic_list_reset(list);
	for (i = 0; i < chosen->len; i++) {
		g_autofree gchar *label = NULL;
		Chosen *entry;

		entry = (Chosen *)g_ptr_array_index(chosen, i);
		label = chosen_label(entry);
		/* forced enchantments are drawn dimmed: they go with their parent */
		lf_ui_magic_list_add(list, label, entry->parent != 0);
	}
}

/* an item slot: the icon fitted into the slot */
static void
show_item_slot(
	LfUiWindows *w,
	const gchar *icon_name,
	LfItem      *item,
	gfloat       max_w,
	gfloat       max_h
){
	g_autofree gchar *source = NULL;
	LfUiFrame *icon;
	gfloat width;
	gfloat height;

	icon = lf_ui_win_get(w, icon_name, LF_TYPE_UI_TEXTURE);
	if (icon == NULL)
		return;
	if (item == NULL) {
		lf_ui_frame_hide(icon);
		return;
	}
	source = lf_ui_magic_item_icon_fit(w, item, max_w, max_h, &width, &height);
	lf_ui_frame_set_size(icon, width, height);
	lf_ui_win_set_source(w, icon_name, source);
	lf_ui_frame_show(icon);
}

/* Refresh: tabs, items, the selection, the lists and the labels */
static void
refresh(LfUiWindows *w)
{
	g_auto(LfUiMagicContext) ctx = { NULL, NULL, NULL, NULL, NULL, NULL };
	g_autofree gchar *gold = NULL;
	g_autofree gchar *gold_cost = NULL;
	g_autofree gchar *points = NULL;
	MakerState *state;
	guint i;

	state = im_state(w);
	if (state == NULL || state->powers == NULL)
		return;
	lf_ui_magic_context(w, &ctx);
	filter_items(state, &ctx);
	if (state->scroll + IM_ITEM_SLOTS > state->filtered->len)
		state->scroll = state->filtered->len > IM_ITEM_SLOTS ?
		                state->filtered->len - IM_ITEM_SLOTS : 0;

	/* SelectTabPage: the gold art marks the tab */
	for (i = 0; i < IM_TABS; i++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *source = NULL;

		name = g_strdup_printf("ItemMakerWindowTab%sSelected", tab_names[i]);
		source = g_strdup_printf("classic:%s#0,%u,81,9", IM_GOLD_ART, i * 9);
		lf_ui_win_set_source(w, name, source);
		lf_ui_win_set_shown(w, name, (gint)i == state->tab);
	}

	for (i = 0; i < IM_ITEM_SLOTS; i++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *icon_name = NULL;
		LfUiFrame *button;
		LfItem *item;

		name = g_strdup_printf("ItemMakerWindowItem%u", i);
		icon_name = g_strdup_printf("ItemMakerWindowItem%uIcon", i);
		item = state->scroll + i < state->filtered->len ?
		       (LfItem *)g_ptr_array_index(state->filtered, state->scroll + i) : NULL;
		button = lf_ui_win_get(w, name, LF_TYPE_UI_BUTTON);
		if (button != NULL)
			lf_ui_button_set_enabled(LF_UI_BUTTON(button), item != NULL);
		show_item_slot(w, icon_name, item, 46.0f, 33.0f);
	}
	show_item_slot(w, "ItemMakerWindowSelectedIcon", state->selected, 46.0f, 33.0f);

	/* the running totals */
	state->points = 0;
	state->gold = 0;
	state->capacity = state->selected != NULL ? lf_enchant_get_capacity(state->selected) : 0;
	if (ctx.registry != NULL && choice_count(state) > 0) {
		g_autoptr(GPtrArray) settings = NULL;

		settings = all_settings(state);
		lf_enchant_get_settings_cost(ctx.registry, settings, &state->points, &state->gold);
	}
	fill_list(&state->power_list, state->powers);
	fill_list(&state->side_list, state->side_effects);
	lf_ui_magic_list_show(w, &state->power_list);
	lf_ui_magic_list_show(w, &state->side_list);

	gold = ctx.player != NULL ? lf_ui_magic_gold_text(&ctx) : NULL;
	if (state->selected != NULL) {
		gold_cost = g_strdup_printf("%d", state->gold);
		points = g_strdup_printf("%d/%d", state->points, state->capacity);
	}
	lf_ui_win_set_text(w, "ItemMakerWindowName", state->selected != NULL ? state->name : NULL);
	lf_ui_win_set_text(w, "ItemMakerWindowGold", gold);
	lf_ui_win_set_text(w, "ItemMakerWindowGoldCost", gold_cost);
	lf_ui_win_set_text(w, "ItemMakerWindowEnchantmentCost", points);

	lf_ui_magic_picker_show(w, &state->picker);
	lf_ui_magic_prompt_show(w, &state->prompt);
	lf_ui_magic_popup_show(w, &state->popup);
}

/* --- actions --- */

static void
message(
	LfUiWindows *w,
	MakerState  *state,
	gint         record,
	const gchar *fallback
){
	g_autofree gchar *text = NULL;

	text = lf_ui_magic_text_record(w, record, fallback);
	lf_ui_magic_popup_message(&state->popup, text, -1);
}

/* the effect offers @settings as a power (cost above 0) */
static gboolean
is_power(const LfEnchantmentSettings *settings)
{
	return settings->enchant_cost > 0;
}

/*
 * open_primary:
 * PowersButton_OnMouseClick / SideEffectsButton_OnMouseClick: an item,
 * room for one more, then the effects offering that kind, filtered.
 */
static void
open_primary(
	LfUiWindows      *w,
	MakerState       *state,
	LfUiMagicContext *ctx,
	gboolean          powers
){
	g_autoptr(GPtrArray) templates = NULL;
	g_autoptr(GPtrArray) current_powers = NULL;
	g_autoptr(GPtrArray) current_side = NULL;
	guint i;

	if (state->selected == NULL) {
		message(w, state, IM_TEXT_NO_ITEM, "An item must be selected to be enchanted.");
		return;
	}
	if (choice_count(state) >= IM_MAX_ENCHANTMENTS) {
		if (powers)
			message(w, state, IM_TEXT_NO_POWERS, "You cannot enchant this item any further.");
		else
			message(w, state, IM_TEXT_NO_SIDE, "No further side effects fit this item.");
		return;
	}
	state->selecting_powers = powers;
	g_clear_pointer(&state->offered, g_ptr_array_unref);
	state->offered = g_ptr_array_new_with_free_func(g_object_unref);
	lf_ui_magic_picker_open(&state->picker, PICK_PRIMARY, powers ? "Powers" : "Side effects");
	if (ctx->registry == NULL)
		return;

	current_powers = settings_of(state->powers);
	current_side = settings_of(state->side_effects);
	templates = lf_effect_registry_get_enchantment_templates(ctx->registry);
	for (i = 0; templates != NULL && i < templates->len; i++) {
		g_autoptr(GPtrArray) offers = NULL;
		LfEffect *effect;
		gboolean offers_kind;
		guint j;

		effect = (LfEffect *)g_ptr_array_index(templates, i);
		offers = lf_effect_get_enchantment_settings(effect);
		offers_kind = FALSE;
		for (j = 0; offers != NULL && j < offers->len; j++)
			offers_kind |= is_power((LfEnchantmentSettings *)g_ptr_array_index(offers, j)) == powers;
		if (!offers_kind)
			continue;
		if (!lf_effect_has_item_maker_flags(effect, LF_ITEM_MAKER_FLAGS_ALLOW_MULTIPLE_PRIMARY) &&
		    list_has_key(current_list(state), lf_effect_get_key(effect)))
			continue;
		if (lf_effect_has_item_maker_flags(effect, LF_ITEM_MAKER_FLAGS_WEAPON_ONLY) &&
		    lf_item_get_group(state->selected) != LF_ITEM_GROUP_WEAPONS)
			continue;
		if (lf_effect_is_enchantment_exclusive_to(effect, current_powers, NULL) ||
		    lf_effect_is_enchantment_exclusive_to(effect, current_side, NULL))
			continue;
		g_ptr_array_add(state->offered, g_object_ref(effect));
		lf_ui_magic_list_add(&state->picker.list, lf_effect_get_properties(effect)->group_name,
		                     FALSE);
	}
	lf_ui_magic_list_select(&state->picker.list, 0);
}

static gint
compare_secondary(
	gconstpointer a,
	gconstpointer b
){
	const LfEnchantmentSettings *x;
	const LfEnchantmentSettings *y;

	x = *(LfEnchantmentSettings * const *)a;
	y = *(LfEnchantmentSettings * const *)b;
	return g_strcmp0(x->secondary_display_name, y->secondary_display_name);
}

/*
 * add_with_forced:
 * EnchantmentSecondaryPicker_OnUseSelectedItem: the forced enchantments
 * of the choice must fit too ("no room"), then all are added.
 */
static void
add_with_forced(
	MakerState                  *state,
	LfEffect                    *effect,
	const LfEnchantmentSettings *settings
){
	g_autoptr(LfEnchantmentParam) param = NULL;
	g_autoptr(GPtrArray) forced = NULL;
	guint i;
	gint id;

	param = lf_enchantment_param_new(settings->classic_param, settings->custom_param);
	forced = lf_effect_get_forced_enchantments(effect, param);
	if (forced != NULL && choice_count(state) + forced->len + 1 > IM_MAX_ENCHANTMENTS) {
		lf_ui_magic_popup_message(&state->popup, "There is no room in the item for that.", -1);
		return;
	}
	id = add_chosen(state, settings, 0, state->selecting_powers);
	for (i = 0; forced != NULL && i < forced->len; i++) {
		const LfEnchantmentSettings *child;

		child = (const LfEnchantmentSettings *)g_ptr_array_index(forced, i);
		add_chosen(state, child, id, is_power(child));
	}
}

/*
 * pick_primary:
 * EnchantmentPrimaryPicker_OnUseSelectedItem: a single variant is added
 * at once (not soul bound: the soul must be chosen); otherwise its
 * variants are offered, filtered like the effects.
 */
static void
pick_primary(
	MakerState *state,
	LfEffect   *effect
){
	g_autoptr(GPtrArray) offers = NULL;
	g_autoptr(GPtrArray) current_powers = NULL;
	g_autoptr(GPtrArray) current_side = NULL;
	g_autoptr(GPtrArray) kind = NULL;
	guint i;

	offers = lf_effect_get_enchantment_settings(effect);
	kind = g_ptr_array_new();
	for (i = 0; offers != NULL && i < offers->len; i++) {
		LfEnchantmentSettings *offer;

		offer = (LfEnchantmentSettings *)g_ptr_array_index(offers, i);
		if (is_power(offer) == state->selecting_powers)
			g_ptr_array_add(kind, offer);
	}
	if (kind->len == 0) {
		lf_ui_magic_picker_close(&state->picker);
		return;
	}
	if (kind->len == 1 &&
	    ((LfEnchantmentSettings *)g_ptr_array_index(kind, 0))->classic_type !=
	    LF_ENCHANTMENT_TYPE_SOUL_BOUND) {
		lf_ui_magic_picker_close(&state->picker);
		add_with_forced(state, effect, (LfEnchantmentSettings *)g_ptr_array_index(kind, 0));
		return;
	}
	if (lf_effect_has_item_maker_flags(effect, LF_ITEM_MAKER_FLAGS_ALPHA_SORT_SECONDARY))
		g_ptr_array_sort(kind, compare_secondary);

	current_powers = settings_of(state->powers);
	current_side = settings_of(state->side_effects);
	g_clear_pointer(&state->variants, g_ptr_array_unref);
	state->variants = g_ptr_array_new_with_free_func((GDestroyNotify)lf_enchantment_settings_free);
	g_set_object(&state->picked, effect);
	lf_ui_magic_picker_open(&state->picker, PICK_SECONDARY,
	                        lf_effect_get_properties(effect)->group_name);
	for (i = 0; i < kind->len; i++) {
		g_autoptr(LfEnchantmentParam) param = NULL;
		LfEnchantmentSettings *offer;

		offer = (LfEnchantmentSettings *)g_ptr_array_index(kind, i);
		if (!lf_effect_has_item_maker_flags(effect, LF_ITEM_MAKER_FLAGS_ALLOW_MULTIPLE_SECONDARY) &&
		    list_has_settings(current_list(state), offer))
			continue;
		param = lf_enchantment_param_new(offer->classic_param, offer->custom_param);
		if (lf_effect_is_enchantment_exclusive_to(effect, current_powers, param) ||
		    lf_effect_is_enchantment_exclusive_to(effect, current_side, param))
			continue;
		g_ptr_array_add(state->variants, lf_enchantment_settings_copy(offer));
		lf_ui_magic_list_add(&state->picker.list, offer->secondary_display_name, FALSE);
	}
	lf_ui_magic_list_select(&state->picker.list, 0);
}

static void
picker_row(
	MakerState *state,
	gint        row
){
	gint index;

	index = lf_ui_magic_list_row_index(&state->picker.list, row);
	if (index < 0)
		return;
	if (state->picker.purpose == PICK_PRIMARY) {
		g_autoptr(LfEffect) effect = NULL;

		if (state->offered == NULL || (guint)index >= state->offered->len)
			return;
		effect = (LfEffect *)g_object_ref(g_ptr_array_index(state->offered, (guint)index));
		pick_primary(state, effect);
	} else if (state->variants != NULL && (guint)index < state->variants->len &&
	           state->picked != NULL) {
		g_autoptr(LfEffect) effect = NULL;
		g_autoptr(LfEnchantmentSettings) chosen = NULL;

		effect = (LfEffect *)g_object_ref(state->picked);
		chosen = lf_enchantment_settings_copy(g_ptr_array_index(state->variants, (guint)index));
		lf_ui_magic_picker_close(&state->picker);
		add_with_forced(state, effect, chosen);
	}
}

/* a click on a chosen enchantment: forced ones go only with their parent */
static void
ask_remove(
	MakerState *state,
	GPtrArray  *list,
	gint        index,
	gint        pending_base
){
	Chosen *chosen;

	if (index < 0 || (guint)index >= list->len)
		return;
	chosen = (Chosen *)g_ptr_array_index(list, (guint)index);
	if (chosen->parent != 0)
		return;
	lf_ui_magic_popup_question(&state->popup, "Remove this enchantment?", "Yes", "No",
	                           pending_base + index);
}

/* EnchantmentList_OnRemoveItem with its forced children */
static void
remove_chosen(
	MakerState *state,
	gint        pending
){
	GPtrArray *list;
	gint index;
	gint id;

	list = pending >= IM_SIDE_ROW * 100 ? state->side_effects : state->powers;
	index = pending - (pending >= IM_SIDE_ROW * 100 ? IM_SIDE_ROW * 100 : IM_POWER_ROW * 100);
	if (index < 0 || (guint)index >= list->len)
		return;
	id = ((Chosen *)g_ptr_array_index(list, (guint)index))->id;
	g_ptr_array_remove_index(list, (guint)index);
	remove_children(state, id);
}

/* one item of a stack, as a new item of its own (DFU SplitStack) */
static LfItem *
single_copy(LfItem *item)
{
	g_autoptr(GVariant) state = NULL;
	g_autoptr(LfItem) fresh = NULL;
	LfItem *copy;

	state = lf_item_save_state(item);
	copy = lf_item_new_from_state(lf_item_get_templates(item), state, NULL);
	if (copy == NULL)
		return NULL;
	fresh = lf_item_new(lf_item_get_templates(item), lf_item_get_group(item),
	                    lf_item_get_group_index(item), NULL);
	if (fresh != NULL)
		lf_item_set_uid(copy, lf_item_get_uid(fresh));
	lf_item_set_stack_count(copy, 1);
	return copy;
}

/*
 * enchant:
 * EnchantButton_OnMouseClick: the checks, then one item of the stack is
 * enchanted; the gold goes only when lf_enchant_apply() succeeds.
 */
static void
enchant(
	LfUiWindows      *w,
	MakerState       *state,
	LfUiMagicContext *ctx
){
	g_autoptr(GPtrArray) settings = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) target = NULL;
	LfItemCollection *items;
	gboolean split;
	gint gold;

	if (state->selected == NULL) {
		message(w, state, IM_TEXT_NO_ITEM, "An item must be selected to be enchanted.");
		return;
	}
	if (choice_count(state) == 0) {
		lf_ui_magic_popup_message(&state->popup, "You have not prepared enchantments for this item.",
		                          -1);
		return;
	}
	gold = lf_entity_get_gold(LF_ENTITY(ctx->player));
	if (gold < state->gold) {
		message(w, state, IM_TEXT_NOT_GOLD, "You do not have the gold to pay the enchanter.");
		return;
	}
	if (state->capacity < state->points) {
		message(w, state, IM_TEXT_LIMIT, "You cannot enchant this item beyond its limit.");
		return;
	}

	/* only one item of a stack is enchanted */
	split = lf_item_get_stack_count(state->selected) > 1;
	target = split ? single_copy(state->selected) : (LfItem *)g_object_ref(state->selected);
	if (target == NULL)
		return;
	settings = all_settings(state);
	if (!lf_enchant_apply(target, ctx->registry, settings, state->name, LF_ENTITY(ctx->player),
	                      &error)) {
		g_autofree gchar *text = NULL;

		text = lf_ui_magic_sentence(error->message);
		lf_ui_magic_popup_message(&state->popup, text, -1);
		return;
	}
	items = lf_entity_get_items(LF_ENTITY(ctx->player));
	if (split && items != NULL) {
		lf_item_set_stack_count(state->selected, lf_item_get_stack_count(state->selected) - 1);
		lf_item_collection_add(items, target);
	}
	lf_entity_set_gold(LF_ENTITY(ctx->player), gold - state->gold);
	lf_ui_win_inventory_changed(w, "enchant", target);
	message(w, state, IM_TEXT_ENCHANTED, "The item has been enchanted.");

	g_clear_object(&state->selected);
	clear_choices(state);
	g_clear_pointer(&state->name, g_free);
}

/* ItemListScroller_OnItemClick: a new selection, no enchantments */
static void
select_item(
	MakerState *state,
	LfItem     *item
){
	g_set_object(&state->selected, item);
	clear_choices(state);
	g_free(state->name);
	state->name = item != NULL ? lf_item_get_name(item) : NULL;
}

static void
popup_answer(
	MakerState *state,
	gint        id
){
	gint pending;
	gboolean question;

	pending = state->popup.pending;
	question = state->popup.kind == LF_UI_MAGIC_POPUP_QUESTION;
	lf_ui_magic_popup_close(&state->popup);
	if (question && id == IM_POPUP_YES && pending >= 0)
		remove_chosen(state, pending);
}

static void
maker_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	g_auto(LfUiMagicContext) ctx = { NULL, NULL, NULL, NULL, NULL, NULL };
	MakerState *state;
	gint index;

	(void)args;
	state = im_state(w);
	if (state == NULL || state->powers == NULL)
		return;
	if (!lf_ui_magic_context(w, &ctx)) {
		if (id == IM_EXIT)
			lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_ITEM_MAKER);
		return;
	}

	if (lf_ui_magic_popup_is_open(&state->popup)) {
		if (id == IM_POPUP_YES || id == IM_POPUP_NO || id == IM_POPUP_CANCEL)
			popup_answer(state, id);
	} else if (state->prompt.open) {
		if (id == IM_PROMPT_OK) {
			const gchar *name;

			name = lf_ui_magic_prompt_text(&state->prompt);
			if (name[0] != '\0') {
				g_free(state->name);
				state->name = g_strdup(name);
			}
			lf_ui_magic_prompt_close(w, &state->prompt);
		} else if (id == IM_PROMPT_CANCEL) {
			lf_ui_magic_prompt_close(w, &state->prompt);
		}
	} else if (state->picker.open) {
		if (id >= IM_PICKER_ROW && id < IM_PICKER_ROW + LF_UI_MAGIC_PICKER_ROWS)
			picker_row(state, id - IM_PICKER_ROW);
		else if (id == IM_PICKER_UP)
			lf_ui_magic_list_scroll(&state->picker.list, -1);
		else if (id == IM_PICKER_DOWN)
			lf_ui_magic_list_scroll(&state->picker.list, 1);
		else if (id == IM_PICKER_CANCEL)
			lf_ui_magic_picker_close(&state->picker);
	} else if (id >= IM_TAB && id < IM_TAB + IM_TABS) {
		state->tab = id - IM_TAB;
		state->scroll = 0;
	} else if (id >= IM_ITEM && id < IM_ITEM + IM_ITEM_SLOTS) {
		filter_items(state, &ctx);
		if (state->scroll + (guint)(id - IM_ITEM) < state->filtered->len)
			select_item(state, (LfItem *)g_ptr_array_index(state->filtered,
			                                               state->scroll + (guint)(id - IM_ITEM)));
	} else if (id >= IM_POWER_ROW && id < IM_POWER_ROW + IM_LIST_ROWS) {
		index = lf_ui_magic_list_row_index(&state->power_list, id - IM_POWER_ROW);
		ask_remove(state, state->powers, index, IM_POWER_ROW * 100);
	} else if (id >= IM_SIDE_ROW && id < IM_SIDE_ROW + IM_LIST_ROWS) {
		index = lf_ui_magic_list_row_index(&state->side_list, id - IM_SIDE_ROW);
		ask_remove(state, state->side_effects, index, IM_SIDE_ROW * 100);
	} else {
		switch (id) {
		case IM_ITEMS_UP:
			if (state->scroll > 0)
				state->scroll--;
			break;
		case IM_ITEMS_DOWN:
			state->scroll++;
			break;
		case IM_SELECTED:
			/* SelectedItemButton_OnMouseClick */
			select_item(state, NULL);
			break;
		case IM_POWERS:
			open_primary(w, state, &ctx, TRUE);
			break;
		case IM_SIDE_EFFECTS:
			open_primary(w, state, &ctx, FALSE);
			break;
		case IM_ENCHANT:
			enchant(w, state, &ctx);
			break;
		case IM_NAME:
			if (state->selected != NULL)
				lf_ui_magic_prompt_open(w, &state->prompt, "Enter a new name:", state->name);
			break;
		case IM_EXIT:
			lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_ITEM_MAKER);
			return;
		default:
			break;
		}
	}
	if (lf_ui_windows_is_open(w->ui, LF_UI_WINDOW_KIND_ITEM_MAKER))
		refresh(w);
}

/* --- scripts --- */

/* OnShow (DFU OnPush): nothing selected, nothing chosen */
static void
on_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	MakerState *state;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = im_state(w);
	if (state != NULL) {
		select_item(state, NULL);
		state->scroll = 0;
		lf_ui_magic_picker_close(&state->picker);
		lf_ui_magic_popup_close(&state->popup);
		lf_ui_magic_prompt_close(w, &state->prompt);
		refresh(w);
	}
	lf_ui_windows_state_unref(w);
}

static void
on_hide(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	MakerState *state;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = im_state(w);
	if (state != NULL) {
		lf_ui_magic_prompt_close(w, &state->prompt);
		select_item(state, NULL);
		g_clear_pointer(&state->filtered, g_ptr_array_unref);
	}
	lf_ui_windows_state_unref(w);
}

/* --- building --- */

/* an item slot: the button and its centred icon */
static void
build_item_slot(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	gint          id,
	GError      **error
){
	g_autofree gchar *icon_name = NULL;
	LfUiFrame *button;
	LfUiFrame *icon;

	icon_name = g_strdup_printf("%sIcon", name);
	button = lf_ui_magic_button(w, parent, name, x, y, 50.0f, 37.0f, maker_action, id, error);
	if (button == NULL)
		return;
	icon = lf_ui_win_make(w, "Texture", icon_name, button, error);
	if (icon != NULL) {
		lf_ui_frame_set_point(icon, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER, 0.0f, 0.0f);
		lf_ui_frame_set_size(icon, 46.0f, 33.0f);
		lf_ui_frame_hide(icon);
	}
}

/*
 * lf_ui_item_maker_window_create:
 * ItemMakerWindow (dimmed) > ItemMakerWindowPanel (320x200) >
 * ItemMakerWindowBackground (ITEM00I0.IMG) with the tabs, item slots,
 * lists, buttons and labels; the picker, the prompt and the popup.
 */
LfUiFrame *
lf_ui_item_maker_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *background;
	MakerState *state;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_ITEM_MAKER_WINDOW_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already",
		            LF_UI_ITEM_MAKER_WINDOW_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);

	state = g_new0(MakerState, 1);
	state->powers = g_ptr_array_new_with_free_func(chosen_free);
	state->side_effects = g_ptr_array_new_with_free_func(chosen_free);
	lf_ui_magic_picker_init(&state->picker, "ItemMakerWindowPicker");
	lf_ui_magic_list_init(&state->power_list, "ItemMakerWindowPower", IM_LIST_ROWS);
	lf_ui_magic_list_init(&state->side_list, "ItemMakerWindowSideEffect", IM_LIST_ROWS);
	lf_ui_magic_popup_init(&state->popup, "ItemMakerWindow");
	lf_ui_magic_prompt_init(&state->prompt, "ItemMakerWindow", IM_NAME_MAX);
	lf_ui_win_set_state(&w->item_maker_state, &w->item_maker_state_free, state, maker_state_free);

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_ITEM_MAKER_WINDOW_NAME, 0.5f, &panel, &local);
	background = lf_ui_magic_texture(w, panel, "ItemMakerWindowBackground", 0.0f, 0.0f,
	                                 LF_UI_WIN_NATIVE_W, LF_UI_WIN_NATIVE_H, IM_ART, &local);
	if (background != NULL)
		lf_ui_texture_set_backdrop(LF_UI_TEXTURE(background), 0.0f, 0.0f, 0.0f,
		                           IM_BACKDROP_ALPHA);

	/* tabs with their gold marks */
	for (i = 0; i < IM_TABS; i++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *selected = NULL;
		LfUiFrame *tab;

		name = g_strdup_printf("ItemMakerWindowTab%s", tab_names[i]);
		selected = g_strdup_printf("ItemMakerWindowTab%sSelected", tab_names[i]);
		tab = lf_ui_magic_button(w, background, name, 175.0f, 6.0f + 9.0f * (gfloat)i, 81.0f,
		                         9.0f, maker_action, IM_TAB + (gint)i, &local);
		lf_ui_magic_texture(w, tab, selected, 0.0f, 0.0f, 81.0f, 9.0f, NULL, &local);
	}

	/* the item list and the selected item */
	for (i = 0; i < IM_ITEM_SLOTS; i++) {
		g_autofree gchar *name = NULL;

		name = g_strdup_printf("ItemMakerWindowItem%u", i);
		build_item_slot(w, background, name, 263.0f, 49.0f + 37.0f * (gfloat)i,
		                IM_ITEM + (gint)i, &local);
	}
	lf_ui_magic_button(w, background, "ItemMakerWindowItemsUp", 253.0f, 49.0f, 9.0f, 16.0f,
	                   maker_action, IM_ITEMS_UP, &local);
	lf_ui_magic_button(w, background, "ItemMakerWindowItemsDown", 253.0f, 181.0f, 9.0f, 16.0f,
	                   maker_action, IM_ITEMS_DOWN, &local);
	build_item_slot(w, background, "ItemMakerWindowSelected", 196.0f, 68.0f, IM_SELECTED, &local);

	/* the enchantment lists */
	lf_ui_magic_list_build(w, background, &state->power_list, 10.0f, 58.0f, 75.0f, 12.0f,
	                       maker_action, IM_POWER_ROW, &local);
	lf_ui_magic_list_build(w, background, &state->side_list, 108.0f, 58.0f, 75.0f, 12.0f,
	                       maker_action, IM_SIDE_ROW, &local);

	/* buttons and labels */
	lf_ui_magic_button(w, background, "ItemMakerWindowPowers", 8.0f, 183.0f, 77.0f, 10.0f,
	                   maker_action, IM_POWERS, &local);
	lf_ui_magic_button(w, background, "ItemMakerWindowSideEffects", 106.0f, 183.0f, 77.0f, 10.0f,
	                   maker_action, IM_SIDE_EFFECTS, &local);
	lf_ui_magic_button(w, background, "ItemMakerWindowEnchant", 200.0f, 115.0f, 43.0f, 15.0f,
	                   maker_action, IM_ENCHANT, &local);
	lf_ui_magic_button(w, background, "ItemMakerWindowExit", 202.0f, 176.0f, 39.0f, 22.0f,
	                   maker_action, IM_EXIT, &local);
	lf_ui_magic_label(w, background, "ItemMakerWindowName", 52.0f, 3.0f, LF_UI_JUSTIFY_LEFT,
	                  &local);
	lf_ui_magic_button(w, background, "ItemMakerWindowNameButton", 4.0f, 2.0f, 157.0f, 7.0f,
	                   maker_action, IM_NAME, &local);
	lf_ui_magic_label(w, background, "ItemMakerWindowGold", 71.0f, 15.0f, LF_UI_JUSTIFY_LEFT,
	                  &local);
	lf_ui_magic_label(w, background, "ItemMakerWindowGoldCost", 64.0f, 27.0f, LF_UI_JUSTIFY_LEFT,
	                  &local);
	lf_ui_magic_label(w, background, "ItemMakerWindowEnchantmentCost", 98.0f, 39.0f,
	                  LF_UI_JUSTIFY_LEFT, &local);

	lf_ui_magic_picker_build(w, panel, &state->picker, maker_action, IM_PICKER_ROW,
	                         IM_PICKER_CANCEL, IM_PICKER_UP, &local);
	lf_ui_magic_prompt_build(w, panel, &state->prompt, im_prompt, maker_action, IM_PROMPT_OK,
	                         IM_PROMPT_CANCEL, &local);
	lf_ui_magic_popup_build(w, panel, &state->popup, maker_action, IM_POPUP_YES, IM_POPUP_NO,
	                        IM_POPUP_CANCEL, &local);

	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_ITEM_MAKER_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_HIDE, on_hide, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	return root;
}
