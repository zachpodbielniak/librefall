/*
 * lf-ui-use-magic-item-window.c - the use magic item window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Daggerfall Unity's DaggerfallUseMagicItemWindow (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity): a list picker
 * (PICK00I0.IMG, no dimming) of the player's items that can be used:
 * potions (a potion recipe) and enchanted items with a "cast when used"
 * power (lf_enchant_is_usable()), by their long names.  Choosing one
 * closes the window and uses it: a potion is drunk (lf_potion_drink(),
 * one of the stack goes), an item's used payloads run
 * (lf_enchant_use_item(): its spell becomes the ready spell without
 * cost).  A refusal goes to the HUD.  A click beside the picker closes
 * the window, as does the `use-magic-item` key again.  Without usable
 * items the picker says so.
 *
 * The view state lives in w->use_item_state (UseItemState).  See
 * docs/ui/magic-windows.org.
 */

#include "librefall.h"
#include "ui/windows/magic/lf-ui-magic-private.h"

/* the parts a click acts on */
enum {
	UI_ROW = 0,                     /* .. + LF_UI_MAGIC_PICKER_ROWS - 1 */
	UI_CANCEL = 20,
	UI_UP,
	UI_DOWN
};

/* the window's view state (w->use_item_state) */
typedef struct {
	LfUiMagicPicker  picker;
	GPtrArray       *items;          /* LfItem (ref), in list order */
} UseItemState;

static void
use_item_state_free(gpointer data)
{
	UseItemState *state;

	state = (UseItemState *)data;
	lf_ui_magic_picker_clear(&state->picker);
	g_clear_pointer(&state->items, g_ptr_array_unref);
	g_free(state);
}

static UseItemState *
ui_state(LfUiWindows *w)
{
	return (UseItemState *)w->use_item_state;
}

/*
 * reload:
 * UpdateUsableMagicItems: potions and items with a used payload, in
 * inventory order.
 */
static void
reload(
	LfUiWindows  *w,
	UseItemState *state
){
	g_auto(LfUiMagicContext) ctx = { NULL, NULL, NULL, NULL, NULL, NULL };
	LfItemCollection *items;
	guint count;
	guint i;

	g_clear_pointer(&state->items, g_ptr_array_unref);
	state->items = g_ptr_array_new_with_free_func(g_object_unref);
	lf_ui_magic_picker_open(&state->picker, 0, NULL);
	if (!lf_ui_magic_context(w, &ctx))
		return;
	items = lf_entity_get_items(LF_ENTITY(ctx.player));
	count = items != NULL ? lf_item_collection_get_count(items) : 0;
	for (i = 0; i < count; i++) {
		g_autofree gchar *name = NULL;
		LfItem *item;

		item = lf_item_collection_get_item(items, i);
		if (item == NULL)
			continue;
		if (!lf_ui_magic_item_is_potion(item) &&
		    (ctx.registry == NULL || !lf_enchant_is_usable(item, ctx.registry)))
			continue;
		g_ptr_array_add(state->items, g_object_ref(item));
		name = lf_item_get_name(item);
		lf_ui_magic_list_add(&state->picker.list, name, FALSE);
	}
	g_free(state->picker.title);
	state->picker.title = g_strdup(state->items->len > 0 ? "Use which item?"
	                                                      : "You have no usable magic items.");
}

static void
refresh(LfUiWindows *w)
{
	UseItemState *state;

	state = ui_state(w);
	if (state == NULL)
		return;
	lf_ui_magic_picker_show(w, &state->picker);
}

/*
 * use_item:
 * MagicItemPicker_OnItemPicked: the window closes first, then the item
 * is used; potions are drunk (DrinkPotion), other items run their used
 * payloads (DoItemEnchantmentPayloads(Used)).
 */
static void
use_item(
	LfUiWindows *w,
	LfItem      *item
){
	g_auto(LfUiMagicContext) ctx = { NULL, NULL, NULL, NULL, NULL, NULL };
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) keep = NULL;
	LfItemCollection *items;
	gboolean used;

	keep = (LfItem *)g_object_ref(item);
	lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_USE_MAGIC_ITEM);
	if (!lf_ui_magic_context(w, &ctx) || ctx.effects == NULL)
		return;
	items = lf_entity_get_items(LF_ENTITY(ctx.player));
	if (lf_ui_magic_item_is_potion(keep))
		used = lf_potion_drink(ctx.effects, keep, items, &error);
	else
		used = lf_enchant_use_item(ctx.effects, keep, items, &error);
	if (!used) {
		g_autofree gchar *text = NULL;

		text = lf_ui_magic_sentence(error != NULL ? error->message : "Nothing happens");
		lf_ui_magic_post(&ctx, text);
		return;
	}
	lf_ui_win_inventory_changed(w, "use", keep);
}

static void
use_item_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	UseItemState *state;
	gint index;

	(void)args;
	state = ui_state(w);
	if (state == NULL)
		return;
	if (id >= UI_ROW && id < UI_ROW + LF_UI_MAGIC_PICKER_ROWS) {
		index = lf_ui_magic_list_row_index(&state->picker.list, id - UI_ROW);
		if (index >= 0 && state->items != NULL && (guint)index < state->items->len) {
			use_item(w, (LfItem *)g_ptr_array_index(state->items, (guint)index));
			return;
		}
	} else if (id == UI_UP) {
		lf_ui_magic_list_scroll(&state->picker.list, -1);
	} else if (id == UI_DOWN) {
		lf_ui_magic_list_scroll(&state->picker.list, 1);
	} else if (id == UI_CANCEL) {
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_USE_MAGIC_ITEM);
		return;
	}
	if (lf_ui_windows_is_open(w->ui, LF_UI_WINDOW_KIND_USE_MAGIC_ITEM))
		refresh(w);
}

/* OnShow (DFU OnPush): the usable items now */
static void
on_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	UseItemState *state;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = ui_state(w);
	if (state != NULL) {
		reload(w, state);
		refresh(w);
	}
	lf_ui_windows_state_unref(w);
}

/* OnHide (DFU OnPop): the list goes */
static void
on_hide(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	UseItemState *state;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = ui_state(w);
	if (state != NULL)
		g_clear_pointer(&state->items, g_ptr_array_unref);
	lf_ui_windows_state_unref(w);
}

/*
 * lf_ui_use_magic_item_window_create:
 * UseMagicItemWindow (not dimmed) > UseMagicItemWindowPanel (320x200)
 * > UseMagicItemWindowPicker (the picker, always open while the window
 * shows).
 */
LfUiFrame *
lf_ui_use_magic_item_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *panel;
	UseItemState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_USE_MAGIC_ITEM_WINDOW_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already",
		            LF_UI_USE_MAGIC_ITEM_WINDOW_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);

	state = g_new0(UseItemState, 1);
	lf_ui_magic_picker_init(&state->picker, "UseMagicItemWindowPicker");
	lf_ui_win_set_state(&w->use_item_state, &w->use_item_state_free, state, use_item_state_free);

	/* DFU's ParentPanel stays clear: the world shows around the picker */
	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_USE_MAGIC_ITEM_WINDOW_NAME, 0.0f, &panel, &local);
	lf_ui_magic_picker_build(w, panel, &state->picker, use_item_action, UI_ROW, UI_CANCEL, UI_UP,
	                         &local);
	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_USE_MAGIC_ITEM_WINDOW_NAME);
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
