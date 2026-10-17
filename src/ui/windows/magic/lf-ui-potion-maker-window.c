/*
 * lf-ui-potion-maker-window.c - the potion maker
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Daggerfall Unity's DaggerfallPotionMakerWindow (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity) over the user's
 * MASK00I0.IMG, with DFU's rectangles:
 *
 * - the ingredients (the player's unenchanted ingredient items) in a
 *   3 x 4 grid of 28x28 slots at (16, 30), 56 units across and 38 down,
 *   each with its icon, name (upper case) and remaining stack; the
 *   arrows (5, 30) and (5, 156) scroll a row;
 * - the cauldron, a 2 x 4 grid at (221, 30) of at most 8 ingredients:
 *   a click on an ingredient puts one of its stack in, a click on the
 *   cauldron takes it out again;
 * - Recipes (169, 26): the recipes the player carries (potion recipe
 *   sheets) in a list picker; picking one fills the cauldron with its
 *   ingredients when the player has them all;
 * - Mix (169, 42): lf_potion_brew() with the cauldron's ingredients (a
 *   match adds the potion; a failed mix wastes them), then the message;
 * - the name (33, 185): the potion the cauldron's mix makes
 *   (lf_potion_find_recipe()), the gold (237, 185), Exit (290, 178).
 *
 * The cauldron holds references to the player's stacks; nothing leaves
 * the inventory until Mix.  The mages guild gates the window from M6;
 * until then lf_ui_windows_open() allows it with
 * `debug.spellmaker-anywhere`.  The view state lives in
 * w->potion_maker_state (PotionState).  See docs/ui/magic-windows.org.
 */

#include "librefall.h"
#include "ui/windows/magic/lf-ui-magic-private.h"

/* DFU's DaggerfallPotionMakerWindow loads the art with
 * alternateAlphaIndex 12 over a 60 % black NativePanel */
#define PM_ART             "classic:MASK00I0.IMG?alpha=12"
#define PM_BACKDROP_ALPHA  (0.60f)
#define PM_INGREDIENTS     (12)
#define PM_COLUMNS         (3)
#define PM_CAULDRON        (8)
#define PM_SLOT            (28.0f)
#define PM_ICON_SCALE      (0.8f)

/* the parts a click acts on */
enum {
	PM_INGREDIENT = 0,               /* .. + PM_INGREDIENTS - 1 */
	PM_CAULDRON_SLOT = 20,           /* .. + PM_CAULDRON - 1 */
	PM_SCROLL_UP = 40,
	PM_SCROLL_DOWN,
	PM_RECIPES,
	PM_MIX,
	PM_EXIT,
	PM_POPUP_CLOSE,
	PM_PICKER_CANCEL,
	PM_PICKER_UP,
	PM_PICKER_DOWN,
	PM_PICKER_ROW = 60               /* .. + LF_UI_MAGIC_PICKER_ROWS - 1 */
};

/* the slot positions inside the lists (DFU ingredientButtonRects) */
static const gfloat slot_x[PM_COLUMNS] = { 0.0f, 56.0f, 112.0f };
static const gfloat slot_y[4] = { 0.0f, 38.0f, 76.0f, 114.0f };

/* the window's view state (w->potion_maker_state) */
typedef struct {
	GPtrArray       *ingredients;    /* LfItem (ref): the player's ingredient stacks */
	GPtrArray       *cauldron;       /* LfItem (ref): one unit per entry */
	GArray          *recipes;        /* gint recipe keys of the picker */
	guint            scroll;         /* first ingredient row */
	gchar           *name;           /* the recipe a picked recipe names */
	LfUiMagicPicker  picker;
	LfUiMagicPopup   popup;
} PotionState;

static void
potion_state_free(gpointer data)
{
	PotionState *state;

	state = (PotionState *)data;
	g_clear_pointer(&state->ingredients, g_ptr_array_unref);
	g_clear_pointer(&state->cauldron, g_ptr_array_unref);
	g_clear_pointer(&state->recipes, g_array_unref);
	g_free(state->name);
	lf_ui_magic_picker_clear(&state->picker);
	lf_ui_magic_popup_clear(&state->popup);
	g_free(state);
}

static PotionState *
pm_state(LfUiWindows *w)
{
	return (PotionState *)w->potion_maker_state;
}

/* how many units of @item the cauldron holds */
static gint
in_cauldron(
	PotionState *state,
	LfItem      *item
){
	guint i;
	gint count;

	count = 0;
	for (i = 0; state->cauldron != NULL && i < state->cauldron->len; i++)
		if (g_ptr_array_index(state->cauldron, i) == item)
			count++;
	return count;
}

/* the units of @item still outside the cauldron */
static gint
remaining(
	PotionState *state,
	LfItem      *item
){
	return MAX(lf_item_get_stack_count(item), 1) - in_cauldron(state, item);
}

/* the ingredient stacks with units left, in inventory order */
static GPtrArray *
shown_ingredients(PotionState *state)
{
	GPtrArray *shown;
	guint i;

	shown = g_ptr_array_new();
	for (i = 0; state->ingredients != NULL && i < state->ingredients->len; i++) {
		LfItem *item;

		item = (LfItem *)g_ptr_array_index(state->ingredients, i);
		if (remaining(state, item) > 0)
			g_ptr_array_add(shown, item);
	}
	return shown;
}

/*
 * reload:
 * Refresh: the ingredients (not enchanted) and the recipes the player
 * carries (sorted by name when the picker opens); an empty cauldron.
 */
static void
reload(
	LfUiWindows *w,
	PotionState *state
){
	g_auto(LfUiMagicContext) ctx = { NULL, NULL, NULL, NULL, NULL, NULL };
	LfItemCollection *items;
	guint count;
	guint i;

	g_clear_pointer(&state->ingredients, g_ptr_array_unref);
	g_clear_pointer(&state->cauldron, g_ptr_array_unref);
	g_clear_pointer(&state->recipes, g_array_unref);
	state->ingredients = g_ptr_array_new_with_free_func(g_object_unref);
	state->cauldron = g_ptr_array_new_with_free_func(g_object_unref);
	state->recipes = g_array_new(FALSE, FALSE, sizeof(gint));
	state->scroll = 0;
	g_clear_pointer(&state->name, g_free);
	lf_ui_magic_picker_close(&state->picker);
	if (!lf_ui_magic_context(w, &ctx))
		return;

	items = lf_entity_get_items(LF_ENTITY(ctx.player));
	count = items != NULL ? lf_item_collection_get_count(items) : 0;
	for (i = 0; i < count; i++) {
		LfItem *item;

		item = lf_item_collection_get_item(items, i);
		if (item == NULL)
			continue;
		if (lf_ui_magic_item_is_ingredient(item) && !lf_item_is_enchanted(item)) {
			g_ptr_array_add(state->ingredients, g_object_ref(item));
		} else if (lf_ui_magic_item_is_recipe(item)) {
			gint key;
			guint j;
			gboolean known;

			key = lf_item_get_potion_recipe(item);
			known = FALSE;
			for (j = 0; j < state->recipes->len; j++)
				known |= g_array_index(state->recipes, gint, j) == key;
			if (!known && ctx.registry != NULL &&
			    lf_effect_registry_get_recipe(ctx.registry, key) != NULL)
				g_array_append_val(state->recipes, key);
		}
	}
}

/* the cauldron's units as a new array for the potion API */
static GPtrArray *
cauldron_items(PotionState *state)
{
	GPtrArray *items;
	guint i;

	items = g_ptr_array_new_with_free_func(g_object_unref);
	for (i = 0; i < state->cauldron->len; i++)
		g_ptr_array_add(items, g_object_ref(g_ptr_array_index(state->cauldron, i)));
	return items;
}

/* one slot of a grid: icon, label and stack count, or empty */
static void
show_slot(
	LfUiWindows *w,
	const gchar *prefix,
	guint        slot,
	LfItem      *item,
	gint         count,
	gfloat       scale
){
	g_autofree gchar *button_name = NULL;
	g_autofree gchar *icon_name = NULL;
	g_autofree gchar *label_name = NULL;
	g_autofree gchar *count_name = NULL;
	g_autofree gchar *source = NULL;
	g_autofree gchar *label = NULL;
	g_autofree gchar *stack = NULL;
	LfUiFrame *button;
	LfUiFrame *icon;
	gfloat width;
	gfloat height;

	button_name = g_strdup_printf("%s%u", prefix, slot);
	icon_name = g_strdup_printf("%s%uIcon", prefix, slot);
	label_name = g_strdup_printf("%s%uLabel", prefix, slot);
	count_name = g_strdup_printf("%s%uCount", prefix, slot);
	button = lf_ui_win_get(w, button_name, LF_TYPE_UI_BUTTON);
	if (button != NULL)
		lf_ui_button_set_enabled(LF_UI_BUTTON(button), item != NULL);
	if (item == NULL) {
		lf_ui_win_set_shown(w, icon_name, FALSE);
		lf_ui_win_set_text(w, label_name, NULL);
		lf_ui_win_set_text(w, count_name, NULL);
		return;
	}
	source = lf_ui_magic_item_icon_fit(w, item, PM_SLOT * scale, PM_SLOT * scale, &width,
	                                   &height);
	icon = lf_ui_win_get(w, icon_name, LF_TYPE_UI_TEXTURE);
	if (icon != NULL) {
		lf_ui_frame_set_size(icon, width, height);
		lf_ui_win_set_source(w, icon_name, source);
		lf_ui_frame_show(icon);
	}
	/* ItemLabelTextHandler: the name in capitals */
	label = lf_item_get_name(item);
	if (label != NULL) {
		gchar *upper;

		upper = g_utf8_strup(label, -1);
		g_free(label);
		label = upper;
	}
	lf_ui_win_set_text(w, label_name, label);
	if (count > 1)
		stack = g_strdup_printf("%d", count);
	lf_ui_win_set_text(w, count_name, stack);
}

static void
refresh(LfUiWindows *w)
{
	g_auto(LfUiMagicContext) ctx = { NULL, NULL, NULL, NULL, NULL, NULL };
	g_autoptr(GPtrArray) shown = NULL;
	g_autofree gchar *gold = NULL;
	g_autofree gchar *match = NULL;
	PotionState *state;
	guint rows;
	guint i;

	state = pm_state(w);
	if (state == NULL || state->cauldron == NULL)
		return;
	lf_ui_magic_context(w, &ctx);

	/* the ingredients, a row of three per scroll step */
	shown = shown_ingredients(state);
	rows = (shown->len + PM_COLUMNS - 1) / PM_COLUMNS;
	if (state->scroll + 4 > rows)
		state->scroll = rows > 4 ? rows - 4 : 0;
	for (i = 0; i < PM_INGREDIENTS; i++) {
		guint index;
		LfItem *item;

		index = state->scroll * PM_COLUMNS + i;
		item = index < shown->len ? (LfItem *)g_ptr_array_index(shown, index) : NULL;
		show_slot(w, "PotionMakerWindowIngredient", i, item,
		          item != NULL ? remaining(state, item) : 0, PM_ICON_SCALE);
	}
	for (i = 0; i < PM_CAULDRON; i++) {
		LfItem *item;

		item = i < state->cauldron->len ? (LfItem *)g_ptr_array_index(state->cauldron, i) : NULL;
		show_slot(w, "PotionMakerWindowCauldron", i, item, 1, 1.0f);
	}

	/* the potion the mix makes, else a picked recipe's name */
	if (ctx.registry != NULL && state->cauldron->len > 0) {
		g_autoptr(GPtrArray) items = NULL;

		items = cauldron_items(state);
		match = lf_ui_magic_recipe_name(ctx.registry, lf_potion_find_recipe(ctx.registry, items));
	}
	lf_ui_win_set_text(w, "PotionMakerWindowName", match != NULL ? match : state->name);
	gold = ctx.player != NULL ? lf_ui_magic_gold_text(&ctx) : NULL;
	lf_ui_win_set_text(w, "PotionMakerWindowGold", gold);

	lf_ui_magic_picker_show(w, &state->picker);
	lf_ui_magic_popup_show(w, &state->popup);
}

/* --- actions --- */

/* AddToCauldron: one unit of the stack, at most eight */
static void
add_to_cauldron(
	PotionState *state,
	LfItem      *item
){
	if (state->cauldron->len >= PM_CAULDRON || remaining(state, item) <= 0)
		return;
	g_clear_pointer(&state->name, g_free);
	g_ptr_array_add(state->cauldron, g_object_ref(item));
}

/*
 * pick_recipe:
 * AddRecipeToCauldron: every ingredient of the recipe must be among the
 * player's ingredients; then the cauldron holds exactly those.
 */
static void
pick_recipe(
	PotionState      *state,
	LfUiMagicContext *ctx,
	gint              key
){
	const LfPotionRecipe *recipe;
	g_autoptr(GPtrArray) found = NULL;
	guint i;

	recipe = ctx->registry != NULL ? lf_effect_registry_get_recipe(ctx->registry, key) : NULL;
	if (recipe == NULL)
		return;
	found = g_ptr_array_new();
	for (i = 0; i < recipe->ingredient_count; i++) {
		guint j;
		LfItem *match;

		/* AddRecipeToCauldron: each of the recipe's ingredients claims one
		 * unit of a held stack; a stack has as many units as its count
		 * (M8, U8.8: one stack no longer serves a recipe twice) */
		match = NULL;
		for (j = 0; j < state->ingredients->len && match == NULL; j++) {
			LfItem *item;
			gint claimed;
			guint k;

			item = (LfItem *)g_ptr_array_index(state->ingredients, j);
			if (lf_item_get_template_index(item) != recipe->ingredients[i])
				continue;
			claimed = 0;
			for (k = 0; k < found->len; k++)
				claimed += g_ptr_array_index(found, k) == (gpointer)item ? 1 : 0;
			if (claimed < MAX(lf_item_get_stack_count(item), 1))
				match = item;
		}
		if (match == NULL) {
			lf_ui_magic_popup_message(&state->popup,
			                          "You do not have the required ingredients.", -1);
			return;
		}
		g_ptr_array_add(found, match);
	}
	g_ptr_array_set_size(state->cauldron, 0);
	for (i = 0; i < found->len && i < PM_CAULDRON; i++)
		g_ptr_array_add(state->cauldron, g_object_ref(g_ptr_array_index(found, i)));
	g_free(state->name);
	state->name = lf_ui_magic_recipe_name(ctx->registry, key);
}

/* RecipesButton_OnMouseClick: the carried recipes, sorted by name */
static void
open_recipes(
	PotionState      *state,
	LfUiMagicContext *ctx
){
	g_autoptr(GPtrArray) names = NULL;
	guint i;

	if (state->recipes == NULL || state->recipes->len == 0) {
		lf_ui_magic_popup_message(&state->popup, "You have no potion recipes.", -1);
		return;
	}
	/* sort the keys by their names (a simple insertion sort: few recipes) */
	names = g_ptr_array_new_with_free_func(g_free);
	for (i = 0; i < state->recipes->len; i++)
		g_ptr_array_add(names, lf_ui_magic_recipe_name(ctx->registry,
		                                               g_array_index(state->recipes, gint, i)));
	for (i = 1; i < state->recipes->len; i++) {
		guint j;

		for (j = i; j > 0 && g_strcmp0(g_ptr_array_index(names, j - 1),
		                               g_ptr_array_index(names, j)) > 0; j--) {
			gpointer name;
			gint key;

			name = names->pdata[j - 1];
			names->pdata[j - 1] = names->pdata[j];
			names->pdata[j] = name;
			key = g_array_index(state->recipes, gint, j - 1);
			g_array_index(state->recipes, gint, j - 1) = g_array_index(state->recipes, gint, j);
			g_array_index(state->recipes, gint, j) = key;
		}
	}
	lf_ui_magic_picker_open(&state->picker, 0, "Recipes");
	for (i = 0; i < names->len; i++)
		lf_ui_magic_list_add(&state->picker.list, g_ptr_array_index(names, i), FALSE);
	lf_ui_magic_list_select(&state->picker.list, 0);
}

/*
 * mix:
 * MixCauldron through lf_potion_brew(): the ingredients go either way;
 * the message says whether a potion came of it.
 */
static void
mix(
	LfUiWindows *w,
	PotionState *state
){
	g_auto(LfUiMagicContext) ctx = { NULL, NULL, NULL, NULL, NULL, NULL };
	g_autoptr(GPtrArray) items = NULL;
	g_autoptr(GError) error = NULL;
	LfItem *potion;

	if (state->cauldron->len == 0 || !lf_ui_magic_context(w, &ctx))
		return;
	items = cauldron_items(state);
	potion = lf_potion_brew(ctx.session, items, &error);
	if (potion != NULL) {
		lf_ui_magic_popup_message(&state->popup, "The potion has been mixed.", -1);
	} else {
		g_autofree gchar *text = NULL;

		text = lf_ui_magic_sentence(error != NULL ? error->message :
		                            "The ingredients do not make a potion");
		lf_ui_magic_popup_message(&state->popup, text, -1);
	}
	lf_ui_win_inventory_changed(w, "brew", potion);

	/* the inventory changed: the stacks are read again */
	reload(w, state);
}

static void
potion_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	g_auto(LfUiMagicContext) ctx = { NULL, NULL, NULL, NULL, NULL, NULL };
	PotionState *state;

	(void)args;
	state = pm_state(w);
	if (state == NULL || state->cauldron == NULL)
		return;
	lf_ui_magic_context(w, &ctx);

	if (lf_ui_magic_popup_is_open(&state->popup)) {
		if (id == PM_POPUP_CLOSE)
			lf_ui_magic_popup_close(&state->popup);
	} else if (state->picker.open) {
		if (id >= PM_PICKER_ROW && id < PM_PICKER_ROW + LF_UI_MAGIC_PICKER_ROWS) {
			gint index;

			index = lf_ui_magic_list_row_index(&state->picker.list, id - PM_PICKER_ROW);
			lf_ui_magic_picker_close(&state->picker);
			if (index >= 0 && (guint)index < state->recipes->len)
				pick_recipe(state, &ctx, g_array_index(state->recipes, gint, (guint)index));
		} else if (id == PM_PICKER_UP) {
			lf_ui_magic_list_scroll(&state->picker.list, -1);
		} else if (id == PM_PICKER_DOWN) {
			lf_ui_magic_list_scroll(&state->picker.list, 1);
		} else if (id == PM_PICKER_CANCEL) {
			lf_ui_magic_picker_close(&state->picker);
		}
	} else if (id >= PM_INGREDIENT && id < PM_INGREDIENT + PM_INGREDIENTS) {
		g_autoptr(GPtrArray) shown = NULL;
		guint index;

		shown = shown_ingredients(state);
		index = state->scroll * PM_COLUMNS + (guint)(id - PM_INGREDIENT);
		if (index < shown->len)
			add_to_cauldron(state, (LfItem *)g_ptr_array_index(shown, index));
	} else if (id >= PM_CAULDRON_SLOT && id < PM_CAULDRON_SLOT + PM_CAULDRON) {
		/* RemoveFromCauldron */
		if ((guint)(id - PM_CAULDRON_SLOT) < state->cauldron->len) {
			g_ptr_array_remove_index(state->cauldron, (guint)(id - PM_CAULDRON_SLOT));
			g_clear_pointer(&state->name, g_free);
		}
	} else {
		switch (id) {
		case PM_SCROLL_UP:
			if (state->scroll > 0)
				state->scroll--;
			break;
		case PM_SCROLL_DOWN:
			state->scroll++;
			break;
		case PM_RECIPES:
			open_recipes(state, &ctx);
			break;
		case PM_MIX:
			mix(w, state);
			break;
		case PM_EXIT:
			lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_POTION_MAKER);
			return;
		default:
			break;
		}
	}
	if (lf_ui_windows_is_open(w->ui, LF_UI_WINDOW_KIND_POTION_MAKER))
		refresh(w);
}

/* --- scripts --- */

static void
on_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	PotionState *state;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = pm_state(w);
	if (state != NULL) {
		lf_ui_magic_popup_close(&state->popup);
		reload(w, state);
		refresh(w);
	}
	lf_ui_windows_state_unref(w);
}

/* OnHide (DFU OnPop): nothing is kept */
static void
on_hide(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	PotionState *state;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = pm_state(w);
	if (state != NULL) {
		g_clear_pointer(&state->ingredients, g_ptr_array_unref);
		g_clear_pointer(&state->cauldron, g_ptr_array_unref);
		g_clear_pointer(&state->recipes, g_array_unref);
	}
	lf_ui_windows_state_unref(w);
}

/* --- building --- */

/* an item slot: the button, its centred icon, label and stack count */
static void
build_slot(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *prefix,
	guint         slot,
	gfloat        x,
	gfloat        y,
	gint          id,
	GError      **error
){
	g_autofree gchar *name = NULL;
	g_autofree gchar *icon_name = NULL;
	g_autofree gchar *label_name = NULL;
	g_autofree gchar *count_name = NULL;
	LfUiFrame *button;
	LfUiFrame *icon;

	name = g_strdup_printf("%s%u", prefix, slot);
	icon_name = g_strdup_printf("%s%uIcon", prefix, slot);
	label_name = g_strdup_printf("%s%uLabel", prefix, slot);
	count_name = g_strdup_printf("%s%uCount", prefix, slot);
	button = lf_ui_magic_button(w, parent, name, x, y, PM_SLOT, PM_SLOT, potion_action, id, error);
	if (button == NULL)
		return;
	icon = lf_ui_win_make(w, "Texture", icon_name, button, error);
	if (icon != NULL) {
		lf_ui_frame_set_point(icon, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER, 0.0f, 0.0f);
		lf_ui_frame_set_size(icon, PM_SLOT, PM_SLOT);
		lf_ui_frame_hide(icon);
	}
	lf_ui_magic_label(w, button, label_name, PM_SLOT / 2.0f, PM_SLOT - 2.0f,
	                  LF_UI_JUSTIFY_CENTER, error);
	lf_ui_magic_label(w, button, count_name, 1.0f, 1.0f, LF_UI_JUSTIFY_LEFT, error);
}

/*
 * lf_ui_potion_maker_window_create:
 * PotionMakerWindow (dimmed) > PotionMakerWindowPanel (320x200) >
 * PotionMakerWindowBackground (MASK00I0.IMG) with the two grids, the
 * buttons and labels; the recipe picker and the popup above.
 */
LfUiFrame *
lf_ui_potion_maker_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *background;
	PotionState *state;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_POTION_MAKER_WINDOW_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already",
		            LF_UI_POTION_MAKER_WINDOW_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);

	state = g_new0(PotionState, 1);
	lf_ui_magic_picker_init(&state->picker, "PotionMakerWindowPicker");
	lf_ui_magic_popup_init(&state->popup, "PotionMakerWindow");
	lf_ui_win_set_state(&w->potion_maker_state, &w->potion_maker_state_free, state,
	                    potion_state_free);

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_POTION_MAKER_WINDOW_NAME, 0.5f, &panel, &local);
	background = lf_ui_magic_texture(w, panel, "PotionMakerWindowBackground", 0.0f, 0.0f,
	                                 LF_UI_WIN_NATIVE_W, LF_UI_WIN_NATIVE_H, PM_ART, &local);
	if (background != NULL)
		lf_ui_texture_set_backdrop(LF_UI_TEXTURE(background), 0.0f, 0.0f, 0.0f,
		                           PM_BACKDROP_ALPHA);

	/* the ingredients grid (scroller at (5, 30), list at + (11, 0)) */
	for (i = 0; i < PM_INGREDIENTS; i++)
		build_slot(w, background, "PotionMakerWindowIngredient", i,
		           16.0f + slot_x[i % PM_COLUMNS], 30.0f + slot_y[i / PM_COLUMNS],
		           PM_INGREDIENT + (gint)i, &local);
	lf_ui_magic_button(w, background, "PotionMakerWindowIngredientsUp", 5.0f, 30.0f, 9.0f, 16.0f,
	                   potion_action, PM_SCROLL_UP, &local);
	lf_ui_magic_button(w, background, "PotionMakerWindowIngredientsDown", 5.0f, 156.0f, 9.0f,
	                   16.0f, potion_action, PM_SCROLL_DOWN, &local);

	/* the cauldron grid */
	for (i = 0; i < PM_CAULDRON; i++)
		build_slot(w, background, "PotionMakerWindowCauldron", i, 221.0f + slot_x[i % 2],
		           30.0f + slot_y[i / 2], PM_CAULDRON_SLOT + (gint)i, &local);

	/* buttons and labels */
	lf_ui_magic_button(w, background, "PotionMakerWindowRecipes", 169.0f, 26.0f, 36.0f, 16.0f,
	                   potion_action, PM_RECIPES, &local);
	lf_ui_magic_button(w, background, "PotionMakerWindowMix", 169.0f, 42.0f, 36.0f, 16.0f,
	                   potion_action, PM_MIX, &local);
	lf_ui_magic_button(w, background, "PotionMakerWindowExit", 290.0f, 178.0f, 24.0f, 16.0f,
	                   potion_action, PM_EXIT, &local);
	lf_ui_magic_label(w, background, "PotionMakerWindowName", 33.0f, 185.0f, LF_UI_JUSTIFY_LEFT,
	                  &local);
	lf_ui_magic_label(w, background, "PotionMakerWindowGold", 237.0f, 185.0f, LF_UI_JUSTIFY_LEFT,
	                  &local);

	lf_ui_magic_picker_build(w, panel, &state->picker, potion_action, PM_PICKER_ROW,
	                         PM_PICKER_CANCEL, PM_PICKER_UP, &local);
	lf_ui_magic_popup_build(w, panel, &state->popup, potion_action, PM_POPUP_CLOSE,
	                        PM_POPUP_CLOSE, PM_POPUP_CLOSE, &local);

	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_POTION_MAKER_WINDOW_NAME);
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
