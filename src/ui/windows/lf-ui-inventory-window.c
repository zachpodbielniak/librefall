/*
 * lf-ui-inventory-window.c - the classic inventory (and the loot window's layout)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One 320x200 layout over INVE00I0.IMG serves both the inventory and
 * the loot window (lf-ui-loot-window.c), as in Daggerfall Unity where
 * DaggerfallInventoryWindow has a loot target:
 *
 * - tabs (weapons and armor, magic items, clothing and misc,
 *   ingredients) filter the player's unequipped items; the selected tab
 *   and action mode show INVE01I0.IMG's art;
 * - action modes: info, equip, remove (drop to the ground, or into the
 *   container in loot mode), use; the wagon arrives with M6;
 * - two item lists of four rows, or sixteen buttons in eight rows of two
 *   with ui.enhanced-item-lists (M7, lf-ui-item-list.c), (ItemListScroller) with INVE06I0 /
 *   INVE07I0 arrows: the player's items and the remote items (the loot
 *   container, or what was dropped to the ground); clicking a remote
 *   item takes it, clicking the remote icon takes everything;
 * - the paper doll: region background, body (clothed halves where
 *   nothing covers the body), head and the equipped clothing, armor,
 *   weapons and body jewellery at their IMG/TEXTURE draw offsets (the
 *   PaperDollRenderer origin 200,8); a click takes off the item under
 *   the pointer;
 * - twelve accessory slots (amulets .. crystals), a click takes the
 *   item off;
 * - the carried weight over the backpack icon, the gold button, exit.
 *
 * Rectangles, texture names and rules are ported from Daggerfall
 * Unity's DaggerfallInventoryWindow, ItemListScroller, PaperDoll,
 * PaperDollRenderer, ItemHelper (inventory and container images) and
 * RaceTemplate (MIT License, Copyright (C) 2009-2023 Daggerfall
 * Workshop, https://github.com/Interkarma/daggerfall-unity).  The paper
 * doll shows the player's race, gender and face (races.yaml); the
 * character sheet reuses it (lf_ui_win_doll_build()).  See
 * docs/ui/windows.org.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"
#include "ui/windows/lootfilter/lf-ui-loot-filter-private.h"
#include "ui/windows/gear/lf-ui-gear-private.h"
#include "replace/lf-dfu-sidecars-private.h"
#include "items/lf-items-private.h"

#include <math.h>
#include <string.h>

#define INV_BASE_ART        "INVE00I0.IMG"
#define INV_SELECTED_ART    "INVE01I0.IMG"
#define INV_ARROWS_MORE     "INVE06I0.IMG"   /* green: more items that way */
#define INV_ARROWS_NONE     "INVE07I0.IMG"   /* red: nothing more */
#define INV_CONTAINER_CIF   "INVE16I0.CIF"

/* ItemHelper InventoryContainerImages records of INVE16I0.CIF */
#define INV_ICON_CORPSE     (0)
#define INV_ICON_GROUND     (2)
#define INV_ICON_CHEST      (5)
#define INV_ICON_BACKPACK   (9)

/* PaperDoll / PaperDollRenderer */
#define DOLL_X              (49.0f)
#define DOLL_Y              (13.0f)
#define DOLL_W              (110.0f)
#define DOLL_H              (184.0f)
#define DOLL_ORIGIN_X       (200)
#define DOLL_ORIGIN_Y       (8)
#define DOLL_WAIST          (40)

/* MiscItems.Spellbook: listed with the magic items (U5.5) */
#define INV_TEMPLATE_SPELLBOOK (132)

/* ItemListScroller, 4 item mode */
#define LIST_W              (59.0f)
#define LIST_H              (152.0f)
#define LIST_ITEM_W         (50.0f)
#define LIST_ITEM_H         (38.0f)
#define LIST_ARROW_W        (9.0f)
#define LIST_ARROW_H        (16.0f)
#define LIST_ITEM_MARGIN    (1.0f)

/* action ids: kind * 100 + index */
enum {
	ACT_TAB = 1,
	ACT_MODE,
	ACT_LOCAL_ROW,
	ACT_REMOTE_ROW,
	ACT_SCROLL,
	ACT_DOLL,
	ACT_ACCESSORY,
	ACT_REMOTE_ICON,
	ACT_GOLD,
	ACT_EXIT,
	ACT_INFO_CLOSE,
	ACT_GEAR,          /* M11: an item service of the info box */
	ACT_WAGON,
	ACT_HIDDEN,        /* M21 (U21.4): the loot window's show / hide hidden items toggle */
	ACT_FILTER         /* M21 (U21.4): the loot window's filter editor button */
};
#define ACT(kind, index) ((kind) * 100 + (index))

/* ACT_SCROLL indices */
enum {
	SCROLL_LOCAL_UP,
	SCROLL_LOCAL_DOWN,
	SCROLL_REMOTE_UP,
	SCROLL_REMOTE_DOWN
};

typedef struct {
	const gchar *suffix;
	gfloat       x;
	gfloat       y;
	gfloat       w;
	gfloat       h;
} InvRect;

/* DaggerfallInventoryWindow UI rects */
static const InvRect tab_rects[LF_UI_WIN_TAB_COUNT] = {
	{ "TabWeaponsArmor", 0.0f, 0.0f, 92.0f, 10.0f },
	{ "TabMagicItems", 93.0f, 0.0f, 69.0f, 10.0f },
	{ "TabClothingMisc", 163.0f, 0.0f, 91.0f, 10.0f },
	{ "TabIngredients", 255.0f, 0.0f, 65.0f, 10.0f }
};

/* in LfUiWinMode order */
static const InvRect mode_rects[4] = {
	{ "InfoButton", 226.0f, 36.0f, 31.0f, 14.0f },
	{ "EquipButton", 226.0f, 58.0f, 31.0f, 14.0f },
	{ "RemoveButton", 226.0f, 80.0f, 31.0f, 14.0f },
	{ "UseButton", 226.0f, 103.0f, 31.0f, 14.0f }
};

static const InvRect wagon_rect = { "WagonButton", 226.0f, 14.0f, 31.0f, 14.0f };
static const InvRect gold_rect = { "GoldButton", 226.0f, 126.0f, 31.0f, 14.0f };
/* M21 (U21.4): the loot window's filter buttons, in the free strip over Exit */
static const InvRect hidden_rect = { "HiddenButton", 226.0f, 144.0f, 31.0f, 12.0f };
static const InvRect filter_rect = { "FilterButton", 226.0f, 158.0f, 31.0f, 12.0f };
static const InvRect exit_rect = { "ExitButton", 222.0f, 178.0f, 39.0f, 22.0f };
static const InvRect local_icon_rect = { "LocalIcon", 165.0f, 12.0f, 55.0f, 34.0f };
static const InvRect remote_icon_rect = { "RemoteIcon", 263.0f, 12.0f, 55.0f, 34.0f };
static const InvRect local_list_rect = { "LocalList", 163.0f, 48.0f, LIST_W, LIST_H };
static const InvRect remote_list_rect = { "RemoteList", 261.0f, 48.0f, LIST_W, LIST_H };

/* the frame name of a window part */
static gchar *
part(
	gboolean     loot,
	const gchar *suffix
){
	return g_strconcat(loot ? LF_UI_LOOT_WINDOW_NAME : LF_UI_INVENTORY_WINDOW_NAME, suffix, NULL);
}

static LfUiFrame *
get_part(
	LfUiWindows *w,
	gboolean     loot,
	const gchar *suffix,
	GType        type
){
	g_autofree gchar *name = NULL;

	name = part(loot, suffix);
	return lf_ui_win_get(w, name, type);
}

static void
set_part_text(
	LfUiWindows *w,
	gboolean     loot,
	const gchar *suffix,
	const gchar *text
){
	g_autofree gchar *name = NULL;

	name = part(loot, suffix);
	lf_ui_win_set_text(w, name, text);
}

static void
set_part_shown(
	LfUiWindows *w,
	gboolean     loot,
	const gchar *suffix,
	gboolean     shown
){
	g_autofree gchar *name = NULL;

	name = part(loot, suffix);
	lf_ui_win_set_shown(w, name, shown);
}

/* "classic:FILE#x,y,w,h" for a rect of a 320x200 window art */
static gchar *
art_cutout(
	const gchar   *file,
	const InvRect *rect
){
	return g_strdup_printf("classic:%s#%d,%d,%d,%d", file, (gint)rect->x, (gint)rect->y,
	                       (gint)rect->w, (gint)rect->h);
}

/* --- the session's objects --- */

typedef struct {
	LfSession         *session;   /* owned */
	LfPlayer          *player;    /* borrowed from the session */
	LfItemCollection  *items;
	LfEquipTable      *equip;
	LfLootSystem      *loot_system;
	LfContainer       *remote;    /* borrowed: the loot container or the drop pile */
} InvContext;

static void
context_clear(InvContext *ctx)
{
	g_clear_object(&ctx->session);
}

/* fills @ctx; FALSE without a session or a player */
static gboolean
context_get(
	LfUiWindows *w,
	gboolean     loot,
	InvContext  *ctx
){
	memset(ctx, 0, sizeof(*ctx));
	ctx->session = lf_ui_windows_get_session(w);
	if (ctx->session == NULL)
		return FALSE;
	ctx->player = lf_session_get_player(ctx->session);
	ctx->loot_system = lf_session_get_loot(ctx->session);
	if (loot)
		ctx->remote = w->loot;
	else if (w->dropped_id != 0 && ctx->loot_system != NULL)
		ctx->remote = lf_loot_system_find(ctx->loot_system, w->dropped_id);
	if (ctx->player == NULL)
		return FALSE;
	ctx->items = lf_entity_get_items(LF_ENTITY(ctx->player));
	ctx->equip = lf_entity_get_equipment(LF_ENTITY(ctx->player));
	return ctx->items != NULL;
}

/* --- item rules --- */

/* the FALL.EXE template of an item, or NULL */
static const LfItemTemplate *
item_template(LfItem *item)
{
	LfItemTemplateTable *templates;

	templates = lf_item_get_templates(item);
	if (templates == NULL)
		return NULL;
	return lf_item_template_table_get_template(templates, lf_item_get_template_index(item));
}

static gboolean
item_is_ingredient(LfItem *item)
{
	const LfItemTemplate *template;

	template = item_template(item);
	return template != NULL && template->is_ingredient;
}

/*
 * item_in_tab:
 * DaggerfallInventoryWindow.AddLocalItem: enchanted items (and the
 * spellbook) show only on the magic items tab (U5.5).
 */
static gboolean
item_in_tab(
	LfItem     *item,
	LfUiWinTab  tab
){
	LfItemGroup group;
	gboolean weapon_or_armor;
	gboolean magic;

	group = lf_item_get_group(item);
	weapon_or_armor = group == LF_ITEM_GROUP_WEAPONS || group == LF_ITEM_GROUP_ARMOR;
	magic = lf_item_is_enchanted(item) || lf_item_get_template_index(item) == INV_TEMPLATE_SPELLBOOK;
	switch (tab) {
	case LF_UI_WIN_TAB_WEAPONS_ARMOR:
		return weapon_or_armor && !magic;
	case LF_UI_WIN_TAB_MAGIC:
		return magic;
	case LF_UI_WIN_TAB_INGREDIENTS:
		return item_is_ingredient(item) && !magic;
	case LF_UI_WIN_TAB_CLOTHING_MISC:
		return !weapon_or_armor && !item_is_ingredient(item) && !magic;
	default:
		return FALSE;
	}
}

/*
 * item_icon:
 * ItemHelper.GetItemImage: the inventory texture, the world texture
 * when the template has none (gold, paintings); @paper_doll adds one to
 * the record of a one-handed weapon in the right hand.
 */
static void
item_icon(
	LfItem   *item,
	gboolean  paper_doll,
	gint     *archive,
	gint     *record
){
	const LfItemTemplate *template;

	*archive = 0;
	*record = 0;
	lf_item_get_inventory_texture(item, archive, record);
	if (*archive == 0 && *record == 0) {
		template = item_template(item);
		if (template != NULL) {
			*archive = template->world_texture_archive;
			*record = template->world_texture_record;
		}
	}
	if (paper_doll && lf_item_is_weapon(item) && !lf_item_is_two_handed(item) &&
	    !lf_item_is_shield(item) && lf_item_get_equip_slot(item) == LF_EQUIP_SLOT_RIGHT_HAND)
		*record += 1;
}

/* the info box text of an item (DFU item info, without magic) */
static gchar *
item_info(LfItem *item)
{
	g_autofree gchar *name = NULL;
	GString *text;

	name = lf_item_get_name(item);
	text = g_string_new(name);
	g_string_append_printf(text, LF_TR("\nWeight: %.2f kg"), lf_item_get_weight(item));
	if (lf_item_get_max_condition(item) > 0)
		g_string_append_printf(text, LF_TR("\nCondition: %d / %d"), lf_item_get_condition(item),
		                       lf_item_get_max_condition(item));
	g_string_append_printf(text, LF_TR("\nValue: %d"), lf_item_get_value(item));
	if (lf_item_get_armor_value(item) > 0)
		g_string_append_printf(text, LF_TR("\nArmor: %d"), lf_item_get_armor_value(item));
	return g_string_free(text, FALSE);
}

/* --- lists --- */

static void
list_rebuild(
	LfUiWindows *w,
	gboolean     loot,
	InvContext  *ctx
){
	LfUiWinInventory *view;
	LfItemCollection *remote;
	guint count;
	guint i;

	view = &w->inv[loot ? 1 : 0];
	g_clear_pointer(&view->local, g_ptr_array_unref);
	g_clear_pointer(&view->remote, g_ptr_array_unref);
	view->local = g_ptr_array_new_with_free_func(g_object_unref);
	view->remote = g_ptr_array_new_with_free_func(g_object_unref);

	/* the player's unequipped items of the tab (FilterLocalItems) */
	if (ctx->items != NULL) {
		count = lf_item_collection_get_count(ctx->items);
		for (i = 0; i < count; i++) {
			LfItem *item;

			item = lf_item_collection_get_item(ctx->items, i);
			if (item == NULL)
				continue;
			if (ctx->equip != NULL && lf_equip_table_get_slot(ctx->equip, item) != LF_EQUIP_SLOT_NONE)
				continue;
			if (item_in_tab(item, view->tab))
				g_ptr_array_add(view->local, g_object_ref(item));
		}
	}

	/* every remote item (FilterRemoteItems); M21 (U21.4): minus what the loot
	 * filter hides, unless "show hidden" is on */
	if (ctx->remote != NULL && ctx->loot_system != NULL) {
		g_clear_pointer(&view->remote, g_ptr_array_unref);
		view->remote = lf_loot_system_get_visible_items(ctx->loot_system, ctx->remote);
		return;
	}
	remote = ctx->remote != NULL ? lf_container_get_items(ctx->remote) : NULL;
	if (remote != NULL) {
		count = lf_item_collection_get_count(remote);
		for (i = 0; i < count; i++) {
			LfItem *item;

			item = lf_item_collection_get_item(remote, i);
			if (item != NULL)
				g_ptr_array_add(view->remote, g_object_ref(item));
		}
	}
}

/* the shown size of an icon: its pixel size, fitted into @max_w x @max_h */
static void
icon_size(
	LfUiWindows *w,
	const gchar *source,
	gint         archive,
	gint         record,
	gfloat       max_w,
	gfloat       max_h,
	gfloat      *out_w,
	gfloat      *out_h
){
	guint width;
	guint height;
	gfloat scale;

	width = 0;
	height = 0;
	if (!lf_ui_win_texture_offset(w, archive, record, NULL, NULL, &width, &height) ||
	    width == 0 || height == 0) {
		if (!lf_ui_win_image_size(w, source, &width, &height) || width == 0 || height == 0) {
			width = (guint)max_w;
			height = (guint)max_h;
		}
	}
	scale = MIN(1.0f, MIN(max_w / (gfloat)width, max_h / (gfloat)height));
	*out_w = floorf((gfloat)width * scale + 0.5f);
	*out_h = floorf((gfloat)height * scale + 0.5f);
}

/* ItemListScroller.UpdateItemsDisplay for one list */
static void
list_show(
	LfUiWindows *w,
	gboolean     loot,
	gboolean     remote,
	GPtrArray   *items,
	guint       *scroll,
	InvContext  *ctx
){
	const gchar *side;
	guint count;
	guint i;
	gboolean more_up;
	gboolean more_down;
	g_autofree gchar *up = NULL;
	g_autofree gchar *down = NULL;
	g_autofree gchar *up_name = NULL;
	g_autofree gchar *down_name = NULL;
	gboolean enhanced;
	guint visible;

	side = remote ? "Remote" : "Local";
	count = items != NULL ? items->len : 0;
	/* M7: four rows, or sixteen buttons (ui.enhanced-item-lists) */
	enhanced = lf_ui_win_list_enhanced(w);
	visible = lf_ui_win_list_visible(enhanced);
	lf_ui_win_list_clamp(enhanced, count, scroll);

	for (i = 0; i < LF_UI_WIN_LIST_SLOTS; i++) {
		g_autofree gchar *row = NULL;
		g_autofree gchar *icon_name = NULL;
		g_autofree gchar *count_name = NULL;
		g_autofree gchar *back_name = NULL;
		g_autofree gchar *source = NULL;
		g_autofree gchar *stack = NULL;
		LfUiFrame *button;
		LfUiFrame *icon;
		LfUiFrame *back;
		LfItem *item;
		gint archive;
		gint record;
		gfloat icon_w;
		gfloat icon_h;
		gfloat sx;
		gfloat sy;
		gfloat sw;
		gfloat sh;

		row = g_strdup_printf("%sItem%u", side, i);
		icon_name = g_strdup_printf("%sItemIcon%u", side, i);
		count_name = g_strdup_printf("%sItemCount%u", side, i);
		back_name = g_strdup_printf("%sItemBack%u", side, i);
		button = get_part(w, loot, row, LF_TYPE_UI_BUTTON);
		icon = get_part(w, loot, icon_name, LF_TYPE_UI_TEXTURE);
		back = get_part(w, loot, back_name, LF_TYPE_UI_TEXTURE);

		/* the slot's place in this layout; slots past it are hidden */
		lf_ui_win_list_slot_rect(enhanced, i, LIST_ARROW_W, &sx, &sy, &sw, &sh);
		if (button != NULL) {
			lf_ui_win_place(button, sx, sy, sw, sh);
			if (i < visible)
				lf_ui_frame_show(button);
			else
				lf_ui_frame_hide(button);
		}
		if (back != NULL) {
			lf_ui_win_place(back, sx, sy, sw, sh);
			if (enhanced)
				lf_ui_frame_show(back);
			else
				lf_ui_frame_hide(back);
		}
		if (i >= visible)
			continue;
		item = *scroll + i < count ? (LfItem *)g_ptr_array_index(items, *scroll + i) : NULL;
		{
			g_autofree gchar *full = part(loot, row);

			lf_ui_gear_border_show(w, full, item);
			/* M21 (U21.4): the loot filter's highlight over the tier colour */
			if (remote && item != NULL && ctx != NULL)
				lf_ui_loot_filter_highlight(w, full, ctx->loot_system, ctx->remote, item);
		}
		if (item == NULL) {
			if (button != NULL) {
				lf_ui_button_set_enabled(LF_UI_BUTTON(button), FALSE);
				lf_ui_item_tooltip_unbind(button);
			}
			if (icon != NULL)
				lf_ui_frame_hide(icon);
			set_part_text(w, loot, count_name, NULL);
			continue;
		}
		if (button != NULL) {
			lf_ui_button_set_enabled(LF_UI_BUTTON(button), TRUE);
			/* M21 (U21.3): the WoW style tooltip while ui.item-tooltips is on */
			lf_ui_item_tooltip_bind(button, item,
			                        remote ? LF_TOOLTIP_SOURCE_LOOT : LF_TOOLTIP_SOURCE_INVENTORY, NULL, -1);
		}
		item_icon(item, FALSE, &archive, &record);
		source = g_strdup_printf("texture:%d/%d/0", archive, record);
		if (icon != NULL) {
			icon_size(w, source, archive, record, sw - 2.0f * LIST_ITEM_MARGIN,
			          sh - 2.0f * LIST_ITEM_MARGIN, &icon_w, &icon_h);
			lf_ui_frame_set_size(icon, icon_w, icon_h);
			if (g_strcmp0(lf_ui_texture_get_source(LF_UI_TEXTURE(icon)), source) != 0)
				lf_ui_texture_set_source(LF_UI_TEXTURE(icon), source);
			lf_ui_frame_show(icon);
		}
		if (lf_item_get_stack_count(item) > 1)
			stack = g_strdup_printf("%d", lf_item_get_stack_count(item));
		set_part_text(w, loot, count_name, stack);
	}

	/* the arrows: green while more items lie that way */
	more_up = *scroll > 0;
	more_down = *scroll + visible < count;
	up = g_strdup_printf("classic:%s#0,0,9,16", more_up ? INV_ARROWS_MORE : INV_ARROWS_NONE);
	down = g_strdup_printf("classic:%s#0,136,9,16", more_down ? INV_ARROWS_MORE : INV_ARROWS_NONE);
	up_name = g_strdup_printf("%sScrollUpArrow", side);
	down_name = g_strdup_printf("%sScrollDownArrow", side);
	{
		g_autofree gchar *n1 = part(loot, up_name);
		g_autofree gchar *n2 = part(loot, down_name);

		lf_ui_win_set_source(w, n1, up);
		lf_ui_win_set_source(w, n2, down);
	}
}

/* --- paper doll --- */

/* sorts equipped items by template draw order (PaperDollRenderer.BlitItems) */
static gint
compare_draw_order(
	gconstpointer a,
	gconstpointer b
){
	LfItem *item_a;
	LfItem *item_b;
	const LfItemTemplate *ta;
	const LfItemTemplate *tb;
	gint oa;
	gint ob;

	item_a = *(LfItem *const *)a;
	item_b = *(LfItem *const *)b;
	ta = item_template(item_a);
	tb = item_template(item_b);
	oa = ta != NULL ? (gint)ta->draw_order_or_effect : 0;
	ob = tb != NULL ? (gint)tb->draw_order_or_effect : 0;
	return oa - ob;
}

/* the item kinds the paper doll draws */
static gboolean
doll_draws(
	LfItem      *item,
	LfEquipSlot  slot
){
	switch (lf_item_get_group(item)) {
	case LF_ITEM_GROUP_MENS_CLOTHING:
	case LF_ITEM_GROUP_WOMENS_CLOTHING:
	case LF_ITEM_GROUP_ARMOR:
	case LF_ITEM_GROUP_WEAPONS:
		return TRUE;
	case LF_ITEM_GROUP_JEWELLERY:
		return (gint)slot > (gint)LF_EQUIP_SLOT_CRYSTAL1;
	default:
		return FALSE;
	}
}

/* places a doll layer at an image's draw offset; FALSE when unknown */
static gboolean
doll_place(
	LfUiFrame *layer,
	gint       x,
	gint       y,
	guint      width,
	guint      height
){
	if (layer == NULL || width == 0 || height == 0)
		return FALSE;
	lf_ui_win_place(layer, (gfloat)(x - DOLL_ORIGIN_X), (gfloat)(y - DOLL_ORIGIN_Y),
	                (gfloat)width, (gfloat)height);
	return TRUE;
}

/* "<prefix><suffix>": the frames of one paper doll */
static LfUiFrame *
doll_part(
	LfUiWindows *w,
	const gchar *prefix,
	const gchar *suffix
){
	g_autofree gchar *name = NULL;

	name = g_strconcat(prefix, suffix, NULL);
	return lf_ui_win_get(w, name, LF_TYPE_UI_TEXTURE);
}

/* shows @layer with @source at an IMG's draw offset, else hides it */
static void
doll_show_img(
	LfUiWindows *w,
	LfUiFrame   *layer,
	const gchar *file,
	gint         dy,
	gint         rows,
	gboolean     wanted
){
	gint x;
	gint y;
	guint width;
	guint height;

	if (layer == NULL)
		return;
	if (!wanted || file == NULL || !lf_ui_win_img_offset(w, file, &x, &y, &width, &height)) {
		lf_ui_frame_hide(layer);
		return;
	}
	/* rows < 0: the whole image; else @rows rows from @dy (the halves) */
	if (rows < 0) {
		g_autofree gchar *source = g_strdup_printf("classic:%s", file);

		if (!doll_place(layer, x, y, width, height)) {
			lf_ui_frame_hide(layer);
			return;
		}
		lf_ui_texture_set_source(LF_UI_TEXTURE(layer), source);
	} else {
		g_autofree gchar *source = NULL;
		guint take;

		if (height <= (guint)dy || !doll_place(layer, x, y + dy, width,
		                                       MIN((guint)rows, height - (guint)dy))) {
			lf_ui_frame_hide(layer);
			return;
		}
		take = MIN((guint)rows, height - (guint)dy);
		source = g_strdup_printf("classic:%s#0,%d,%u,%u", file, dy, width, take);
		lf_ui_texture_set_source(LF_UI_TEXTURE(layer), source);
	}
	lf_ui_frame_show(layer);
}

/*
 * lf_ui_win_doll_build:
 * The layers of a paper doll under @doll (110x184 virtual units), all
 * named "<prefix><layer>": Background, Body, BodyUpper, BodyLower, Head
 * and Item0 .. ItemN, hidden until lf_ui_win_doll_refresh().
 */
void
lf_ui_win_doll_build(
	LfUiWindows  *w,
	const gchar  *prefix,
	LfUiFrame    *doll,
	GError      **error
){
	static const gchar *const body_layers[] = {
		"Body", "BodyUpper", "BodyLower", "Head"
	};
	g_autofree gchar *background = NULL;
	LfUiFrame *layer;
	guint i;

	/* PaperDoll.backgroundSubRect of the race's background */
	background = g_strconcat(prefix, "Background", NULL);
	layer = lf_ui_win_make(w, "Texture", background, doll, error);
	if (layer != NULL) {
		lf_ui_frame_set_all_points(layer, NULL);
		lf_ui_texture_set_source(LF_UI_TEXTURE(layer), "classic:" LF_UI_WIN_DOLL_BACKGROUND
		                         "#8,7,110,184");
	}
	for (i = 0; i < G_N_ELEMENTS(body_layers); i++) {
		g_autofree gchar *name = g_strconcat(prefix, body_layers[i], NULL);

		layer = lf_ui_win_make(w, "Texture", name, doll, error);
		if (layer != NULL)
			lf_ui_frame_hide(layer);
	}
	for (i = 0; i < LF_UI_WIN_DOLL_LAYERS; i++) {
		g_autofree gchar *name = g_strdup_printf("%sItem%u", prefix, i);

		layer = lf_ui_win_make(w, "Texture", name, doll, error);
		if (layer != NULL)
			lf_ui_frame_hide(layer);
	}
}

/* M21 (U21.2): the collections window's preview of a look in a slot */
static LfEquipSlot doll_preview_slot = LF_EQUIP_SLOT_NONE;
static LfItem *doll_preview_item = NULL;

void
lf_ui_win_doll_set_preview(
	LfEquipSlot  slot,
	LfItem      *look_item
){
	if (look_item == NULL || slot == LF_EQUIP_SLOT_NONE) {
		doll_preview_slot = LF_EQUIP_SLOT_NONE;
		doll_preview_item = NULL;
		return;
	}
	doll_preview_slot = slot;
	doll_preview_item = look_item;
}

/*
 * doll_worn:
 * M21: the item in @slot that the doll covers the body with: nothing
 * when its slot is hidden by a transmog look.
 */
static LfItem *
doll_worn(
	LfConfig     *config,
	LfEquipTable *equip,
	LfEquipSlot   slot
){
	LfItem *item;

	item = equip != NULL ? lf_equip_table_get_item(equip, slot) : NULL;
	if (item == NULL || lf_transmog_is_hidden_item(config, item))
		return NULL;
	return item;
}

/*
 * lf_ui_win_doll_refresh:
 * PaperDoll.Refresh / PaperDollRenderer: the race's background, its
 * body for the player's gender, the clothed halves where neither
 * clothes nor armor cover (DFU's default without nudity), the head of
 * the player's face from the race's head CIF, then the equipped items
 * by draw order.  The race comes from the session's races.yaml
 * (lf_race_template_lookup()); without one (no race yet, no table) the
 * Breton images are used.  Fills @rects / @slots (LF_UI_WIN_DOLL_LAYERS
 * entries, nullable) with the item layers for clicks; returns how many.
 */
guint
lf_ui_win_doll_refresh(
	LfUiWindows   *w,
	const gchar   *prefix,
	LfSession     *session,
	LfPlayer      *player,
	LfEquipTable  *equip,
	LfUiRect      *rects,
	LfEquipSlot   *slots
){
	g_autoptr(LfRaceTemplate) race = NULL;
	g_autoptr(GPtrArray) worn = NULL;
	g_autofree gchar *nude = NULL;
	g_autofree gchar *clothed = NULL;
	g_autofree gchar *head = NULL;
	const gchar *background;
	const gchar *curse_file;
	g_autoptr(GHashTable) worn_slots = NULL;
	LfEffectManager *effects;
	LfConfig *config;
	LfUiFrame *layer;
	gint curse_rect[4];
	gint curse_record;
	gboolean curse_head;
	gboolean beast;
	gboolean female;
	gboolean upper_clothed;
	gboolean lower_clothed;
	gint face;
	gint x;
	gint y;
	guint width;
	guint height;
	guint shown;
	guint i;

	/* --- the race's images --- */
	female = player != NULL &&
	         lf_entity_get_gender(LF_ENTITY(player)) == LF_MOBILE_GENDER_FEMALE;
	if (session != NULL && player != NULL && lf_session_get_tables(session) != NULL &&
	    lf_player_get_race(player) != LF_RACE_NONE)
		race = lf_race_template_lookup(lf_session_get_tables(session),
		                               lf_player_get_race(player), NULL);
	if (race != NULL && (female ? race->body_female : race->body_male) != NULL) {
		nude = g_strdup(female ? race->body_female : race->body_male);
		head = g_strdup(female ? race->heads_female : race->heads_male);
	} else {
		nude = g_strdup(female ? "BODY10I0.IMG" : "BODY00I0.IMG");
		head = g_strdup(female ? "FACE10I0.CIF" : "FACE00I0.CIF");
	}
	/* the clothed body is the nude one's "I1" sibling (BODY00I0 -> BODY00I1) */
	clothed = g_strdup(nude);
	if (strlen(clothed) >= 5 && g_ascii_strcasecmp(clothed + strlen(clothed) - 5, "0.IMG") == 0)
		clothed[strlen(clothed) - 5] = '1';
	background = race != NULL && race->background != NULL ? race->background
	                                                       : LF_UI_WIN_DOLL_BACKGROUND;
	face = player != NULL ? CLAMP(lf_player_get_face_index(player), 0, 9) : 0;

	/* --- M7 (special lane request 8): a curse's paper doll (DFU
	 * GetCustomPaperDollBackgroundTexture, GetCustomHeadImageData,
	 * SuppressPaperDollBodyAndItems): the vampire's background and head,
	 * the beast's background with no body and no items --- */
	effects = player != NULL ? lf_entity_get_effects(LF_ENTITY(player)) : NULL;
	curse_rect[0] = 8;
	curse_rect[1] = 7;
	curse_rect[2] = 110;
	curse_rect[3] = 184;
	curse_file = NULL;
	curse_record = 0;
	beast = effects != NULL && lf_curses_suppresses_paper_doll(effects);
	if (effects != NULL && lf_curses_get_paper_doll_background(effects, &curse_file, curse_rect))
		background = curse_file;
	curse_head = effects != NULL &&
	             lf_curses_get_head_image(effects, lf_player_get_race(player),
	                                      lf_entity_get_gender(LF_ENTITY(player)), &curse_file,
	                                      &curse_record);

	layer = doll_part(w, prefix, "Background");
	if (layer != NULL) {
		g_autofree gchar *source = g_strdup_printf("classic:%s#%d,%d,%d,%d", background,
		                                           curse_rect[0], curse_rect[1], curse_rect[2],
		                                           curse_rect[3]);

		lf_ui_texture_set_source(LF_UI_TEXTURE(layer), source);
	}
	if (beast) {
		static const gchar *const parts[] = { "Body", "BodyUpper", "BodyLower", "Head" };

		for (i = 0; i < G_N_ELEMENTS(parts); i++) {
			layer = doll_part(w, prefix, parts[i]);
			if (layer != NULL)
				lf_ui_frame_hide(layer);
		}
		for (i = 0; i < LF_UI_WIN_DOLL_LAYERS; i++) {
			g_autofree gchar *suffix = g_strdup_printf("Item%u", i);

			layer = doll_part(w, prefix, suffix);
			if (layer != NULL)
				lf_ui_frame_hide(layer);
		}
		return 0;
	}
	if (curse_head && curse_file != NULL && g_str_has_suffix(curse_file, ".CIF")) {
		g_free(head);
		head = g_strdup(curse_file);
		face = curse_record;
	}

	/* M21: a hidden shirt shows the body under it */
	config = session != NULL ? lf_session_get_config(session) : NULL;
	upper_clothed = equip != NULL &&
		(doll_worn(config, equip, LF_EQUIP_SLOT_CHEST_CLOTHES) != NULL ||
		 doll_worn(config, equip, LF_EQUIP_SLOT_CHEST_ARMOR) != NULL);
	lower_clothed = equip != NULL &&
		doll_worn(config, equip, LF_EQUIP_SLOT_LEGS_CLOTHES) != NULL;

	/* --- body, clothed halves, head --- */
	doll_show_img(w, doll_part(w, prefix, "Body"), nude, 0, -1, TRUE);
	doll_show_img(w, doll_part(w, prefix, "BodyUpper"), clothed, 0, DOLL_WAIST, !upper_clothed);
	doll_show_img(w, doll_part(w, prefix, "BodyLower"), clothed, DOLL_WAIST, G_MAXINT,
	              !lower_clothed);
	layer = doll_part(w, prefix, "Head");
	if (layer != NULL) {
		g_autofree gchar *source = g_strdup_printf("cif:%s/%d/0", head, face);

		if (head != NULL && lf_ui_win_cif_offset(w, head, &x, &y, &width, &height) &&
		    doll_place(layer, x, y, width, height)) {
			lf_ui_texture_set_source(LF_UI_TEXTURE(layer), source);
			lf_ui_frame_show(layer);
		} else {
			lf_ui_frame_hide(layer);
		}
	}

	/* --- equipped items, lowest draw order first.  M21: each is drawn
	 * as its transmog look (a hidden one not at all), and the collections
	 * window's preview stands in for the slot it shows --- */
	worn = g_ptr_array_new();
	worn_slots = g_hash_table_new(g_direct_hash, g_direct_equal);
	for (i = 0; equip != NULL && i < LF_EQUIP_SLOT_COUNT; i++) {
		LfItem *item;
		LfItem *drawn;

		item = lf_equip_table_get_item(equip, (LfEquipSlot)i);
		if (item == NULL || !doll_draws(item, (LfEquipSlot)i) || lf_transmog_is_hidden_item(config, item))
			continue;
		drawn = lf_transmog_visual_item(config, item);
		if ((LfEquipSlot)i == doll_preview_slot && doll_preview_item != NULL)
			drawn = doll_preview_item;
		if (g_ptr_array_find(worn, drawn, NULL) == FALSE) {
			g_ptr_array_add(worn, drawn);
			g_hash_table_insert(worn_slots, drawn, GINT_TO_POINTER((gint)i + 1));
		}
	}
	if (doll_preview_item != NULL && (equip == NULL || lf_equip_table_get_item(equip, doll_preview_slot) == NULL) &&
	    g_ptr_array_find(worn, doll_preview_item, NULL) == FALSE) {
		g_ptr_array_add(worn, doll_preview_item);
		g_hash_table_insert(worn_slots, doll_preview_item, GINT_TO_POINTER((gint)doll_preview_slot + 1));
	}
	g_ptr_array_sort(worn, compare_draw_order);

	shown = 0;
	for (i = 0; i < worn->len && shown < LF_UI_WIN_DOLL_LAYERS; i++) {
		g_autofree gchar *suffix = NULL;
		g_autofree gchar *source = NULL;
		LfItem *item;
		gint archive;
		gint record;
		gint dye;

		item = (LfItem *)g_ptr_array_index(worn, i);
		item_icon(item, TRUE, &archive, &record);
		if (!lf_ui_win_texture_offset(w, archive, record, &x, &y, &width, &height))
			continue;
		dye = lf_item_get_dye(item);
		/* gaps G8: a pack's rectangle for the item (OverridePaperdollItemRect) */
		if (session != NULL && lf_session_get_assets(session) != NULL) {
			gfloat rect[4];

			rect[0] = (gfloat)x;
			rect[1] = (gfloat)y;
			rect[2] = (gfloat)width;
			rect[3] = (gfloat)height;
			if (lf_dfu_get_paperdoll_rect(lf_assets_get_vfs(lf_session_get_assets(session)),
			                              (guint)archive, (guint)record, 0, dye, rect) &&
			    rect[2] >= 1.0f && rect[3] >= 1.0f) {
				x = (gint)floorf(rect[0] + 0.5f);
				y = (gint)floorf(rect[1] + 0.5f);
				width = (guint)(rect[2] + 0.5f);
				height = (guint)(rect[3] + 0.5f);
			}
		}
		suffix = g_strdup_printf("Item%u", shown);
		layer = doll_part(w, prefix, suffix);
		if (!doll_place(layer, x, y, width, height))
			continue;
		/* gaps G8: a dyed item asks for its dye's picture */
		if (lf_dfu_dye_name(dye) != NULL)
			source = g_strdup_printf("texture:%d/%d/0?dye=%d", archive, record, dye);
		else
			source = g_strdup_printf("texture:%d/%d/0", archive, record);
		lf_ui_texture_set_source(LF_UI_TEXTURE(layer), source);
		lf_ui_frame_show(layer);
		if (rects != NULL) {
			rects[shown].x = (gfloat)(x - DOLL_ORIGIN_X);
			rects[shown].y = (gfloat)(y - DOLL_ORIGIN_Y);
			rects[shown].width = (gfloat)width;
			rects[shown].height = (gfloat)height;
		}
		if (slots != NULL)
			slots[shown] = (LfEquipSlot)(GPOINTER_TO_INT(g_hash_table_lookup(worn_slots, item)) - 1);
		shown++;
	}
	for (i = shown; i < LF_UI_WIN_DOLL_LAYERS; i++) {
		g_autofree gchar *suffix = g_strdup_printf("Item%u", i);

		layer = doll_part(w, prefix, suffix);
		if (layer != NULL)
			lf_ui_frame_hide(layer);
	}
	return shown;
}

/* the inventory's doll: "<window>Doll*" */
static void
doll_refresh(
	LfUiWindows *w,
	gboolean     loot,
	InvContext  *ctx
){
	LfUiWinInventory *view;
	g_autofree gchar *prefix = NULL;

	view = &w->inv[loot ? 1 : 0];
	prefix = part(loot, "Doll");
	view->doll_count = lf_ui_win_doll_refresh(w, prefix, ctx->session, ctx->player, ctx->equip,
	                                          view->doll_rects, view->doll_slots);
}

/* DaggerfallInventoryWindow.UpdateAccessoryItemsDisplay */
static void
accessories_refresh(
	LfUiWindows *w,
	gboolean     loot,
	InvContext  *ctx
){
	guint i;

	for (i = 0; i < LF_UI_WIN_ACCESSORIES; i++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *source = NULL;
		LfUiFrame *icon;
		LfItem *item;
		gint archive;
		gint record;
		gfloat icon_w;
		gfloat icon_h;

		name = g_strdup_printf("AccessoryIcon%u", i);
		icon = get_part(w, loot, name, LF_TYPE_UI_TEXTURE);
		if (icon == NULL)
			continue;
		item = ctx->equip != NULL ? lf_equip_table_get_item(ctx->equip, (LfEquipSlot)i) : NULL;
		{
			g_autofree gchar *button_name = g_strdup_printf("Accessory%u", i);
			LfUiFrame *slot_button = get_part(w, loot, button_name, LF_TYPE_UI_BUTTON);

			/* M21 (U21.3): the worn item's tooltip */
			if (slot_button != NULL) {
				if (item != NULL)
					lf_ui_item_tooltip_bind(slot_button, item, LF_TOOLTIP_SOURCE_PAPER_DOLL, NULL, -1);
				else
					lf_ui_item_tooltip_unbind(slot_button);
			}
		}
		if (item == NULL) {
			lf_ui_frame_hide(icon);
			continue;
		}
		item_icon(item, FALSE, &archive, &record);
		source = g_strdup_printf("texture:%d/%d/0", archive, record);
		icon_size(w, source, archive, record, 19.0f, 18.0f, &icon_w, &icon_h);
		lf_ui_frame_set_size(icon, icon_w, icon_h);
		lf_ui_texture_set_source(LF_UI_TEXTURE(icon), source);
		lf_ui_frame_show(icon);
	}
}

/* the remote target's icon: container texture, corpse, chest or ground */
static gchar *
remote_icon_source(InvContext *ctx)
{
	gint archive;
	gint record;

	if (ctx->remote == NULL)
		return g_strdup_printf("cif:%s/%d/0", INV_CONTAINER_CIF, INV_ICON_GROUND);
	archive = -1;
	record = 0;
	lf_container_get_texture(ctx->remote, &archive, &record);
	if (archive > 0)
		return g_strdup_printf("texture:%d/%d/0", archive, record);
	switch (lf_container_get_kind(ctx->remote)) {
	case LF_CONTAINER_KIND_CORPSE:
		return g_strdup_printf("cif:%s/%d/0", INV_CONTAINER_CIF, INV_ICON_CORPSE);
	case LF_CONTAINER_KIND_DROPPED_LOOT:
		return g_strdup_printf("cif:%s/%d/0", INV_CONTAINER_CIF, INV_ICON_GROUND);
	default:
		return g_strdup_printf("cif:%s/%d/0", INV_CONTAINER_CIF, INV_ICON_CHEST);
	}
}

/* DFU MaxEncumbrance: strength * 1.5 */
static gint
max_encumbrance(LfPlayer *player)
{
	return (gint)floor((gdouble)lf_entity_get_attribute(LF_ENTITY(player), LF_ATTRIBUTE_STRENGTH) * 1.5);
}

/*
 * loot_filter_buttons_refresh:
 * M21 (U21.4): the loot window's "Show N" / "Hide" toggle (only while the
 * filter hides something here) and the "Filter" editor button.
 */
static void
loot_filter_buttons_refresh(
	LfUiWindows *w,
	InvContext  *ctx
){
	g_autofree gchar *text = NULL;
	LfUiFrame *button;
	LfLootFilter *filter;
	guint hidden;
	gboolean show_hidden;

	filter = ctx->loot_system != NULL ? lf_loot_system_get_filter(ctx->loot_system) : NULL;
	hidden = (filter != NULL && ctx->remote != NULL) ? lf_loot_system_count_hidden(ctx->loot_system, ctx->remote) : 0;
	show_hidden = filter != NULL && lf_loot_filter_get_show_hidden(filter);
	set_part_shown(w, TRUE, "HiddenButton", filter != NULL && (hidden > 0 || show_hidden));
	set_part_shown(w, TRUE, "FilterButton", filter != NULL);
	button = get_part(w, TRUE, "HiddenButton", LF_TYPE_UI_BUTTON);
	if (button != NULL) {
		text = show_hidden ? g_strdup(LF_TR("Hide")) : g_strdup_printf(LF_TR("Show %u"), hidden);
		lf_ui_button_set_text(LF_UI_BUTTON(button), text);
	}
}

void
lf_ui_inventory_window_refresh(
	LfUiWindows *w,
	gboolean     loot
){
	LfUiWinInventory *view;
	InvContext ctx;
	guint i;

	view = &w->inv[loot ? 1 : 0];
	context_get(w, loot, &ctx);

	/* tabs and action modes: the selected one shows INVE01I0's art */
	for (i = 0; i < LF_UI_WIN_TAB_COUNT; i++) {
		LfUiFrame *button;

		button = get_part(w, loot, tab_rects[i].suffix, LF_TYPE_UI_BUTTON);
		if (button != NULL) {
			g_autofree gchar *source = NULL;

			if ((LfUiWinTab)i == view->tab)
				source = art_cutout(INV_SELECTED_ART, &tab_rects[i]);
			lf_ui_button_set_normal_texture(LF_UI_BUTTON(button), source);
		}
	}
	for (i = 0; i < G_N_ELEMENTS(mode_rects); i++) {
		LfUiFrame *button;

		button = get_part(w, loot, mode_rects[i].suffix, LF_TYPE_UI_BUTTON);
		if (button != NULL) {
			g_autofree gchar *source = NULL;

			if ((LfUiWinMode)i == view->mode)
				source = art_cutout(INV_SELECTED_ART, &mode_rects[i]);
			lf_ui_button_set_normal_texture(LF_UI_BUTTON(button), source);
		}
	}

	list_rebuild(w, loot, &ctx);
	list_show(w, loot, FALSE, view->local, &view->local_scroll, &ctx);
	list_show(w, loot, TRUE, view->remote, &view->remote_scroll, &ctx);
	if (loot)
		loot_filter_buttons_refresh(w, &ctx);
	doll_refresh(w, loot, &ctx);
	accessories_refresh(w, loot, &ctx);

	/* the target icons and the carried weight (UpdateLocalTargetIcon) */
	{
		g_autofree gchar *icon = NULL;
		g_autofree gchar *weight = NULL;
		g_autofree gchar *remote_icon = NULL;
		g_autofree gchar *remote_name = NULL;

		icon = g_strdup_printf("cif:%s/%d/0", INV_CONTAINER_CIF, INV_ICON_BACKPACK);
		remote_icon = remote_icon_source(&ctx);
		{
			g_autofree gchar *n1 = part(loot, "LocalIconArt");
			g_autofree gchar *n2 = part(loot, "RemoteIconArt");

			lf_ui_win_set_source(w, n1, icon);
			lf_ui_win_set_source(w, n2, remote_icon);
		}
		if (ctx.player != NULL) {
			gdouble carried;

			carried = lf_player_get_encumbrance(ctx.player);
			if (fmod(carried, 1.0) == 0.0)
				weight = g_strdup_printf("%.0f / %d", carried, max_encumbrance(ctx.player));
			else
				weight = g_strdup_printf("%.2f / %d", carried, max_encumbrance(ctx.player));
		}
		set_part_text(w, loot, "LocalLabel", weight);
		if (ctx.remote != NULL && lf_container_get_name(ctx.remote) != NULL)
			remote_name = g_strdup(lf_container_get_name(ctx.remote));
		set_part_text(w, loot, "RemoteLabel", remote_name);
	}

	/* the info box (M11: a gear item's name in its tier's colour, its
	 * tier lines and the item services) */
	set_part_shown(w, loot, "InfoBox", view->info != NULL);
	{
		g_autofree gchar *prefix = part(loot, "");

		if (!lf_ui_gear_info_refresh(w, prefix, view->info_item, view->info))
			set_part_text(w, loot, "InfoText", view->info);
	}
	context_clear(&ctx);
}

void
lf_ui_inventory_window_reset(
	LfUiWindows *w,
	gboolean     loot
){
	LfUiWinInventory *view;

	view = &w->inv[loot ? 1 : 0];
	view->tab = LF_UI_WIN_TAB_WEAPONS_ARMOR;
	view->mode = LF_UI_WIN_MODE_EQUIP;
	view->local_scroll = 0;
	view->remote_scroll = 0;
	view->doll_count = 0;
	g_clear_pointer(&view->info, g_free);
	g_clear_object(&view->info_item);
	/* DFU starts every inventory with a fresh "dropped items" target */
	if (!loot)
		w->dropped_id = 0;
}

/* --- actions --- */

static void
show_info(
	LfUiWindows *w,
	gboolean     loot,
	gchar       *text
){
	LfUiWinInventory *view;

	view = &w->inv[loot ? 1 : 0];
	g_free(view->info);
	view->info = text;
	g_clear_object(&view->info_item);
}

/* M11: the info box of @item (its gear part names it in its tier's colour) */
static void
show_item_info(
	LfUiWindows *w,
	gboolean     loot,
	LfItem      *item
){
	LfUiWinInventory *view;

	show_info(w, loot, item_info(item));
	view = &w->inv[loot ? 1 : 0];
	view->info_item = (LfItem *)g_object_ref(item);
}

/* --- U5.5 (items) block: the use mode for potions and magic items --- */

/*
 * use_item:
 * DFU DaggerfallInventoryWindow.UseItem's magic part: a potion is drunk
 * (lf_potion_drink(), one bottle less); an item with a "used" power
 * closes the window and runs it (lf_enchant_use_item(): a cast when used
 * spell becomes the ready spell); anything else cannot be used yet.
 */
static void
use_item(
	LfUiWindows *w,
	gboolean     loot,
	InvContext  *ctx,
	LfItem      *item
){
	g_autoptr(LfItem) hold = NULL;
	g_autoptr(GError) error = NULL;
	LfEffectManager *manager;

	if (ctx->player == NULL) {
		show_info(w, loot, g_strdup(LF_TR("You cannot use this item.")));
		return;
	}
	hold = (LfItem *)g_object_ref(item);
	manager = lf_entity_get_effects(LF_ENTITY(ctx->player));

	/* --- M11: a mod's use first (U11.3: Roleplay & Realism's bandage),
	 * then the healing supply and repair kits (U11.5; the combat feel
	 * tells the inventory), so an item takes one path, as in
	 * lf_player_actions_use_item() --- */
	{
		g_autoptr(LfSession) session = NULL;
		LfCombatFeel *feel;
		gboolean handled;

		session = lf_ui_windows_get_session(w);
		if (session != NULL && lf_player_actions_emit_item_used(session, item)) {
			lf_ui_win_inventory_changed(w, "use", item);
			return;
		}
		feel = session != NULL ? lf_combat_feel_get_for_session(session) : NULL;
		if (feel != NULL) {
			if (lf_combat_feel_use_item(feel, item, &handled, &error) == NULL && handled) {
				show_info(w, loot, g_strdup(error->message));
				return;
			}
			if (handled)
				return;
		}
	}

	/* --- potions --- */
	if (lf_item_get_potion_recipe(item) != 0 &&
	    lf_item_get_group(item) == LF_ITEM_GROUP_USELESS_ITEMS1) {
		if (!lf_potion_drink(manager, item, ctx->items, &error)) {
			show_info(w, loot, g_strdup(error->message));
			return;
		}
		lf_ui_win_inventory_changed(w, "use", item);
		return;
	}

	/* --- magic items --- */
	if (lf_enchant_is_usable(item, lf_effect_manager_get_registry(manager))) {
		lf_ui_windows_close(w->ui, loot ? LF_UI_WINDOW_KIND_LOOT : LF_UI_WINDOW_KIND_INVENTORY);
		if (!lf_enchant_use_item(manager, item, ctx->items, &error))
			g_debug("inventory: use: %s", error->message);
		lf_ui_win_inventory_changed(w, "use", item);
		return;
	}

	/* --- M7 parity (U7.3): a book opens in the book reader --- */
	if (lf_item_get_group(item) == LF_ITEM_GROUP_BOOKS && !lf_item_is_artifact(item)) {
		if (!lf_ui_book_reader_window_open_item(w->ui, item, &error))
			show_info(w, loot, g_strdup(error->message));
		return;
	}

	/* --- M6 (U6.7): a quest item (a letter) shows its "used" message --- */
	{
		g_autoptr(LfSession) session = NULL;

		session = lf_ui_windows_get_session(w);
		if (session != NULL && lf_session_get_quest_world(session) != NULL &&
		    lf_quest_session_world_use_item(lf_session_get_quest_world(session), item)) {
			lf_ui_win_inventory_changed(w, "use", item);
			return;
		}
	}
	show_info(w, loot, g_strdup(LF_TR("You cannot use this item.")));
}

/* --- end of the U5.5 block --- */

/* a click on one of the player's items */
static void
local_item_action(
	LfUiWindows *w,
	gboolean     loot,
	InvContext  *ctx,
	LfItem      *item
){
	LfUiWinInventory *view;

	view = &w->inv[loot ? 1 : 0];
	switch (view->mode) {
	case LF_UI_WIN_MODE_INFO:
		show_item_info(w, loot, item);
		break;
	case LF_UI_WIN_MODE_EQUIP:
		if (ctx->equip == NULL || lf_item_get_equip_slot(item) == LF_EQUIP_SLOT_NONE ||
		    lf_equip_table_equip(ctx->equip, item, NULL) == LF_EQUIP_SLOT_NONE) {
			show_info(w, loot, g_strdup(ctx->equip != NULL && lf_equip_table_get_binds_cursed(ctx->equip)
			                            ? LF_TR("You cannot equip this, or a cursed piece is in the way.")
			                            : LF_TR("You cannot equip this.")));
			break;
		}
		lf_ui_win_inventory_changed(w, "equip", item);
		break;
	case LF_UI_WIN_MODE_REMOVE:
		if (loot && ctx->remote != NULL && ctx->session != NULL &&
		    lf_transport_is_wagon(ctx->remote) &&
		    lf_transport_get_for_session(ctx->session) != NULL) {
			g_autoptr(GError) error = NULL;

			/* M7 parity (U7.3): the wagon's weight limit, no horse or cart */
			if (!lf_transport_put_in_wagon(lf_transport_get_for_session(ctx->session), item,
			                               &error))
				show_info(w, loot, g_strdup(error->message));
		} else if (loot && ctx->remote != NULL) {
			/* into the container (DFU TransferItem to the loot target) */
			if (lf_item_collection_transfer(ctx->items, item, lf_container_get_items(ctx->remote)))
				lf_ui_win_inventory_changed(w, "drop", item);
		} else if (ctx->loot_system != NULL) {
			gfloat feet[3];
			LfContainer *pile;

			lf_entity_get_position(LF_ENTITY(ctx->player), feet);
			pile = lf_loot_system_drop(ctx->loot_system, item, feet);
			if (pile != NULL)
				w->dropped_id = lf_container_get_load_id(pile);
		}
		break;
	case LF_UI_WIN_MODE_USE:
		/* potions and magic items (U5.5); books and maps come later */
		use_item(w, loot, ctx, item);
		break;
	default:
		break;
	}
}

/* a click on the remote list: take the item (info in info mode) */
static void
remote_item_action(
	LfUiWindows *w,
	gboolean     loot,
	InvContext  *ctx,
	LfItem      *item
){
	if (w->inv[loot ? 1 : 0].mode == LF_UI_WIN_MODE_INFO) {
		show_item_info(w, loot, item);
		return;
	}
	if (ctx->loot_system != NULL && ctx->remote != NULL)
		lf_loot_system_take(ctx->loot_system, ctx->remote, item);
}

/*
 * doll_action:
 * PaperDoll click: the topmost item layer under the pointer comes off
 * (rectangles stand in for DFU's per-pixel test).
 */
static void
doll_action(
	LfUiWindows *w,
	gboolean     loot,
	InvContext  *ctx,
	LfHookEvent *args
){
	LfUiWinInventory *view;
	LfUiFrame *doll;
	LfUiRect rect;
	gfloat x;
	gfloat y;
	guint i;

	view = &w->inv[loot ? 1 : 0];
	doll = get_part(w, loot, "PaperDoll", LF_TYPE_UI_FRAME);
	if (doll == NULL || args == NULL || ctx->equip == NULL || !lf_ui_frame_get_rect(doll, &rect))
		return;
	x = (gfloat)lf_hook_event_get_double(args, "x", 0.0) - rect.x;
	y = (gfloat)lf_hook_event_get_double(args, "y", 0.0) - rect.y;
	for (i = view->doll_count; i > 0; i--) {
		const LfUiRect *layer;
		LfItem *item;

		layer = &view->doll_rects[i - 1];
		if (x < layer->x || y < layer->y || x >= layer->x + layer->width ||
		    y >= layer->y + layer->height)
			continue;
		item = lf_equip_table_get_item(ctx->equip, view->doll_slots[i - 1]);
		if (item == NULL)
			return;
		if (view->mode == LF_UI_WIN_MODE_INFO) {
			show_item_info(w, loot, item);
		} else if (lf_equip_table_unequip(ctx->equip, item)) {
			lf_ui_win_inventory_changed(w, "unequip", item);
		} else if (lf_equip_table_is_stuck(ctx->equip, item)) {
			show_info(w, loot, g_strdup("It is cursed, and it will not come off."));
		}
		return;
	}
}

static void
inventory_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	LfUiWinInventory *view;
	InvContext ctx;
	gboolean loot;
	gint kind;
	gint index;
	LfItem *item;

	/* the loot window's ids are offset by 10000 */
	loot = id >= 10000;
	if (loot)
		id -= 10000;
	kind = id / 100;
	index = id % 100;
	view = &w->inv[loot ? 1 : 0];
	context_get(w, loot, &ctx);

	/* M11: an item service of the box: run it, show the result */
	if (kind == ACT_GEAR) {
		g_autofree gchar *prefix = part(loot, "");
		g_autofree gchar *message = NULL;
		g_autoptr(LfItem) item_held = NULL;

		item_held = view->info_item != NULL ? (LfItem *)g_object_ref(view->info_item) : NULL;
		message = lf_ui_gear_info_run(w, prefix, item_held, (guint)index);
		if (message != NULL) {
			if (item_held != NULL && ctx.items != NULL && lf_item_collection_contains(ctx.items, item_held)) {
				g_autofree gchar *again = item_info(item_held);

				show_info(w, loot, g_strconcat(again, "\n", message, NULL));
				view->info_item = g_steal_pointer(&item_held);
			} else {
				show_info(w, loot, g_steal_pointer(&message));
			}
			lf_ui_win_inventory_changed(w, "gear", item_held);
		}
		context_clear(&ctx);
		if (lf_ui_windows_is_open(w->ui, loot ? LF_UI_WINDOW_KIND_LOOT : LF_UI_WINDOW_KIND_INVENTORY))
			lf_ui_inventory_window_refresh(w, loot);
		return;
	}

	/* the info box is modal: a click anywhere closes it */
	if (view->info != NULL && kind != ACT_EXIT) {
		g_clear_pointer(&view->info, g_free);
		g_clear_object(&view->info_item);
		lf_ui_inventory_window_refresh(w, loot);
		context_clear(&ctx);
		return;
	}

	switch (kind) {
	case ACT_TAB:
		view->tab = (LfUiWinTab)index;
		view->local_scroll = 0;
		break;
	case ACT_MODE:
		view->mode = (LfUiWinMode)index;
		break;
	case ACT_LOCAL_ROW:
		item = view->local != NULL && view->local_scroll + (guint)index < view->local->len ?
		       (LfItem *)g_ptr_array_index(view->local, view->local_scroll + (guint)index) : NULL;
		if (item != NULL && ctx.items != NULL)
			local_item_action(w, loot, &ctx, item);
		break;
	case ACT_REMOTE_ROW:
		item = view->remote != NULL && view->remote_scroll + (guint)index < view->remote->len ?
		       (LfItem *)g_ptr_array_index(view->remote, view->remote_scroll + (guint)index) : NULL;
		if (item != NULL)
			remote_item_action(w, loot, &ctx, item);
		break;
	case ACT_SCROLL:
		/* a row: one item, or two in the enhanced lists */
		if (index == SCROLL_LOCAL_UP || index == SCROLL_LOCAL_DOWN)
			lf_ui_win_list_scroll(lf_ui_win_list_enhanced(w), index == SCROLL_LOCAL_DOWN,
			                      &view->local_scroll);
		else if (index == SCROLL_REMOTE_UP || index == SCROLL_REMOTE_DOWN)
			lf_ui_win_list_scroll(lf_ui_win_list_enhanced(w), index == SCROLL_REMOTE_DOWN,
			                      &view->remote_scroll);
		break;
	case ACT_DOLL:
		doll_action(w, loot, &ctx, args);
		break;
	case ACT_ACCESSORY:
		item = ctx.equip != NULL ? lf_equip_table_get_item(ctx.equip, (LfEquipSlot)index) : NULL;
		if (item != NULL) {
			if (view->mode == LF_UI_WIN_MODE_INFO)
				show_item_info(w, loot, item);
			else if (lf_equip_table_unequip(ctx.equip, item))
				lf_ui_win_inventory_changed(w, "unequip", item);
			else if (lf_equip_table_is_stuck(ctx.equip, item))
				show_info(w, loot, g_strdup("It is cursed, and it will not come off."));
		}
		break;
	case ACT_REMOTE_ICON:
		if (ctx.loot_system != NULL && ctx.remote != NULL)
			lf_loot_system_take_all(ctx.loot_system, ctx.remote);
		break;
	case ACT_GOLD:
		if (ctx.player != NULL)
			show_info(w, loot, g_strdup_printf(LF_TR("Gold: %d"),
			                                   lf_entity_get_gold(LF_ENTITY(ctx.player))));
		break;
	case ACT_WAGON:
		/* M7 parity (U7.3): DFU ShowWagon; the wagon is a loot view of
		 * LfTransport's container, the button again goes back */
		if (loot && ctx.remote != NULL && lf_transport_is_wagon(ctx.remote)) {
			context_clear(&ctx);
			lf_ui_windows_open(w->ui, LF_UI_WINDOW_KIND_INVENTORY);
			return;
		} else {
			g_autoptr(GError) error = NULL;

			if (!lf_ui_transport_window_open_wagon(w->ui, &error)) {
				show_info(w, loot, g_strdup(error->message));
				break;
			}
			context_clear(&ctx);
			return;
		}
	case ACT_HIDDEN:
		/* M21 (U21.4): list the items the filter hides, or hide them again */
		if (ctx.loot_system != NULL) {
			LfLootFilter *filter = lf_loot_system_get_filter(ctx.loot_system);

			lf_loot_filter_set_show_hidden(filter, !lf_loot_filter_get_show_hidden(filter));
			view->remote_scroll = 0;
		}
		break;
	case ACT_FILTER:
		/* M21 (U21.4): the editor opens over this window */
		context_clear(&ctx);
		lf_ui_loot_filter_window_open(w->ui);
		return;
	case ACT_EXIT:
		context_clear(&ctx);
		lf_ui_windows_close(w->ui, loot ? LF_UI_WINDOW_KIND_LOOT : LF_UI_WINDOW_KIND_INVENTORY);
		return;
	default:
		break;
	}
	context_clear(&ctx);
	if (lf_ui_windows_is_open(w->ui, loot ? LF_UI_WINDOW_KIND_LOOT : LF_UI_WINDOW_KIND_INVENTORY))
		lf_ui_inventory_window_refresh(w, loot);
}

/* --- construction --- */

/* an invisible button over the art at a window rect */
static LfUiFrame *
art_button(
	LfUiWindows    *w,
	gboolean        loot,
	LfUiFrame      *parent,
	const InvRect  *rect,
	gint            id,
	GError        **error
){
	g_autofree gchar *name = NULL;
	LfUiFrame *button;

	name = part(loot, rect->suffix);
	button = lf_ui_win_make(w, "Button", name, parent, error);
	if (button == NULL)
		return NULL;
	lf_ui_win_place(button, rect->x, rect->y, rect->w, rect->h);
	lf_ui_win_on_click(button, w, inventory_action, (loot ? 10000 : 0) + id);
	return button;
}

static LfUiFrame *
make_part(
	LfUiWindows  *w,
	gboolean      loot,
	const gchar  *type,
	const gchar  *suffix,
	LfUiFrame    *parent,
	GError      **error
){
	g_autofree gchar *name = NULL;

	name = part(loot, suffix);
	return lf_ui_win_make(w, type, name, parent, error);
}

/* ItemListScroller: arrows, four (or, enhanced, sixteen) item buttons
 * with icon and count */
static void
build_list(
	LfUiWindows    *w,
	gboolean        loot,
	LfUiFrame      *panel,
	const InvRect  *rect,
	gboolean        remote,
	GError        **error
){
	const gchar *side;
	LfUiFrame *list;
	LfUiFrame *frame;
	LfUiFrame *child;
	guint i;
	gint base;

	side = remote ? "Remote" : "Local";
	base = loot ? 10000 : 0;
	list = make_part(w, loot, "Frame", rect->suffix, panel, error);
	if (list == NULL)
		return;
	lf_ui_win_place(list, rect->x, rect->y, rect->w, rect->h);

	for (i = 0; i < 2; i++) {
		g_autofree gchar *button_name = NULL;
		g_autofree gchar *arrow_name = NULL;

		button_name = g_strdup_printf("%sScroll%s", side, i == 0 ? "Up" : "Down");
		arrow_name = g_strdup_printf("%sScroll%sArrow", side, i == 0 ? "Up" : "Down");
		frame = make_part(w, loot, "Button", button_name, list, error);
		if (frame == NULL)
			return;
		lf_ui_win_place(frame, 0.0f, i == 0 ? 0.0f : rect->h - LIST_ARROW_H, LIST_ARROW_W,
		                LIST_ARROW_H);
		lf_ui_win_on_click(frame, w, inventory_action,
			base + ACT(ACT_SCROLL, remote ? (i == 0 ? SCROLL_REMOTE_UP : SCROLL_REMOTE_DOWN)
			                              : (i == 0 ? SCROLL_LOCAL_UP : SCROLL_LOCAL_DOWN)));
		child = make_part(w, loot, "Texture", arrow_name, frame, error);
		if (child != NULL)
			lf_ui_frame_set_all_points(child, NULL);
	}

	/* M7: sixteen slots, each with its enhanced-mode background behind
	 * it; list_show() places and shows them for the layout in use */
	for (i = 0; i < LF_UI_WIN_LIST_SLOTS; i++) {
		g_autofree gchar *row = NULL;
		g_autofree gchar *icon = NULL;
		g_autofree gchar *count = NULL;
		g_autofree gchar *back = NULL;
		g_autofree gchar *back_source = NULL;

		row = g_strdup_printf("%sItem%u", side, i);
		icon = g_strdup_printf("%sItemIcon%u", side, i);
		count = g_strdup_printf("%sItemCount%u", side, i);
		back = g_strdup_printf("%sItemBack%u", side, i);
		child = make_part(w, loot, "Texture", back, list, error);
		if (child == NULL)
			return;
		back_source = lf_ui_win_list_slot_back(i);
		lf_ui_texture_set_source(LF_UI_TEXTURE(child), back_source);
		lf_ui_frame_hide(child);
		frame = make_part(w, loot, "Button", row, list, error);
		if (frame == NULL)
			return;
		lf_ui_win_place(frame, LIST_ARROW_W, LIST_ITEM_H * (gfloat)i, LIST_ITEM_W, LIST_ITEM_H);
		if (i >= LF_UI_WIN_LIST_ROWS)
			lf_ui_frame_hide(frame);
		lf_ui_win_on_click(frame, w, inventory_action,
		                   base + ACT(remote ? ACT_REMOTE_ROW : ACT_LOCAL_ROW, (gint)i));
		/* M11: the slot's border in its item's tier colour */
		{
			g_autofree gchar *full = part(loot, row);

			lf_ui_gear_border_build(w, full, frame, lf_ui_frame_get_level(frame) + 3, error);
		}
		child = make_part(w, loot, "Texture", icon, frame, error);
		if (child != NULL) {
			lf_ui_frame_set_point(child, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER, 0.0f, 0.0f);
			lf_ui_frame_hide(child);
		}
		child = make_part(w, loot, "FontString", count, frame, error);
		if (child != NULL)
			lf_ui_frame_set_point(child, LF_UI_POINT_BOTTOM_RIGHT, NULL, LF_UI_POINT_BOTTOM_RIGHT,
			                      -2.0f, -1.0f);
	}
}

/* M21 (U21.3): which window's doll a resolver reads */
typedef struct {
	LfUiWindows *w;       /* a reference on the windows' state */
	gboolean     loot;
} DollTip;

static void
doll_tip_free(gpointer data)
{
	DollTip *tip;

	tip = (DollTip *)data;
	lf_ui_windows_state_unref(tip->w);
	g_free(tip);
}

/* the worn item under the pointer: the topmost doll layer there (as doll_action) */
static LfItem *
doll_tip_resolve(
	LfUiFrame       *frame,
	gfloat           x,
	gfloat           y,
	LfTooltipSource *out_source,
	gpointer         user_data
){
	DollTip *tip;
	LfUiWinInventory *view;
	InvContext ctx;
	LfItem *found;
	LfUiRect rect;
	guint i;

	tip = (DollTip *)user_data;
	view = &tip->w->inv[tip->loot ? 1 : 0];
	found = NULL;
	*out_source = LF_TOOLTIP_SOURCE_PAPER_DOLL;
	context_get(tip->w, tip->loot, &ctx);
	if (ctx.equip != NULL && lf_ui_frame_get_rect(frame, &rect)) {
		x -= rect.x;
		y -= rect.y;
		for (i = view->doll_count; i > 0 && found == NULL; i--) {
			const LfUiRect *layer;

			layer = &view->doll_rects[i - 1];
			if (x < layer->x || y < layer->y || x >= layer->x + layer->width ||
			    y >= layer->y + layer->height)
				continue;
			found = lf_equip_table_get_item(ctx.equip, view->doll_slots[i - 1]);
			break;
		}
	}
	context_clear(&ctx);
	return found;
}

/* the paper doll: a button over its layers */
static void
build_doll(
	LfUiWindows  *w,
	gboolean      loot,
	LfUiFrame    *panel,
	GError      **error
){
	g_autofree gchar *prefix = NULL;
	LfUiFrame *doll;

	doll = make_part(w, loot, "Button", "PaperDoll", panel, error);
	if (doll == NULL)
		return;
	lf_ui_win_place(doll, DOLL_X, DOLL_Y, DOLL_W, DOLL_H);
	lf_ui_win_on_click(doll, w, inventory_action, (loot ? 10000 : 0) + ACT(ACT_DOLL, 0));
	{
		DollTip *tip;

		/* M21 (U21.3): the tooltip of the worn item under the pointer */
		tip = g_new0(DollTip, 1);
		tip->w = lf_ui_windows_state_ref(w);
		tip->loot = loot;
		lf_ui_item_tooltip_bind_resolver(doll, doll_tip_resolve, tip, doll_tip_free);
	}
	prefix = part(loot, "Doll");
	lf_ui_win_doll_build(w, prefix, doll, error);
}

/* SetupAccessoryElements: two columns of 21x20 buttons, rows 31 apart */
static void
build_accessories(
	LfUiWindows  *w,
	gboolean      loot,
	LfUiFrame    *panel,
	GError      **error
){
	guint i;

	for (i = 0; i < LF_UI_WIN_ACCESSORIES; i++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *icon_name = NULL;
		LfUiFrame *button;
		LfUiFrame *icon;
		gfloat x;
		gfloat y;

		name = g_strdup_printf("Accessory%u", i);
		icon_name = g_strdup_printf("AccessoryIcon%u", i);
		x = (i % 2 == 0) ? 1.0f : 24.0f;
		y = 11.0f + 31.0f * (gfloat)(i / 2);
		button = make_part(w, loot, "Button", name, panel, error);
		if (button == NULL)
			return;
		lf_ui_win_place(button, x, y, 21.0f, 20.0f);
		lf_ui_win_on_click(button, w, inventory_action,
		                   (loot ? 10000 : 0) + ACT(ACT_ACCESSORY, (gint)i));
		icon = make_part(w, loot, "Texture", icon_name, button, error);
		if (icon != NULL) {
			lf_ui_frame_set_point(icon, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER, 0.0f, 0.0f);
			lf_ui_frame_hide(icon);
		}
	}
}

/* a target icon: art scaled into the rect with a label over it */
static void
build_target_icon(
	LfUiWindows    *w,
	gboolean        loot,
	LfUiFrame      *panel,
	const InvRect  *rect,
	gboolean        remote,
	GError        **error
){
	g_autofree gchar *art = NULL;
	g_autofree gchar *label = NULL;
	LfUiFrame *frame;
	LfUiFrame *child;

	if (remote) {
		frame = art_button(w, loot, panel, rect, ACT(ACT_REMOTE_ICON, 0), error);
	} else {
		frame = make_part(w, loot, "Frame", rect->suffix, panel, error);
		lf_ui_win_place(frame, rect->x, rect->y, rect->w, rect->h);
	}
	if (frame == NULL)
		return;
	art = g_strdup_printf("%sArt", rect->suffix);
	child = make_part(w, loot, "Texture", art, frame, error);
	if (child != NULL)
		lf_ui_frame_set_all_points(child, NULL);
	label = g_strdup(remote ? "RemoteLabel" : "LocalLabel");
	child = make_part(w, loot, "FontString", label, frame, error);
	if (child != NULL)
		lf_ui_frame_set_point(child, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, 1.0f, 2.0f);
}

/* the info box (item details, refusals): click to close */
static void
build_info_box(
	LfUiWindows  *w,
	gboolean      loot,
	LfUiFrame    *panel,
	GError      **error
){
	LfUiFrame *box;
	LfUiFrame *text;

	box = make_part(w, loot, "Button", "InfoBox", panel, error);
	if (box == NULL)
		return;
	lf_ui_frame_set_point(box, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER, 0.0f, 0.0f);
	lf_ui_frame_set_size(box, 180.0f, 60.0f);
	lf_ui_frame_set_level(box, lf_ui_frame_get_level(panel) + 20);
	lf_ui_win_on_click(box, w, inventory_action, (loot ? 10000 : 0) + ACT(ACT_INFO_CLOSE, 0));
	lf_ui_frame_hide(box);
	text = make_part(w, loot, "Texture", "InfoBackground", box, error);
	if (text != NULL) {
		lf_ui_frame_set_all_points(text, NULL);
		lf_ui_texture_set_color(LF_UI_TEXTURE(text), 0.0f, 0.0f, 0.0f, 0.85f);
	}
	text = make_part(w, loot, "FontString", "InfoText", box, error);
	if (text != NULL) {
		lf_ui_frame_set_point(text, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER, 0.0f, 0.0f);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(text), LF_UI_JUSTIFY_CENTER);
	}
	/* M11: the gear item's name line and the services' buttons */
	{
		g_autofree gchar *prefix = part(loot, "");

		lf_ui_gear_info_build(w, prefix, box, inventory_action, (loot ? 10000 : 0) + ACT(ACT_GEAR, 0),
		                      error);
	}
}

LfUiFrame *
lf_ui_inventory_window_build(
	LfUiWindows  *w,
	const gchar  *name,
	gboolean      loot,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *background;
	guint i;

	if (lf_ui_manager_get_frame(w->ui, name) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the window %s already exists", name);
		return NULL;
	}

	panel = NULL;
	root = lf_ui_win_make_root(w, name, 0.5f, &panel, &local);
	background = make_part(w, loot, "Texture", "Background", panel, &local);
	if (background != NULL) {
		lf_ui_frame_set_all_points(background, NULL);
		lf_ui_texture_set_source(LF_UI_TEXTURE(background), "classic:" INV_BASE_ART);
	}

	build_doll(w, loot, panel, &local);
	for (i = 0; i < LF_UI_WIN_TAB_COUNT; i++)
		art_button(w, loot, panel, &tab_rects[i], ACT(ACT_TAB, (gint)i), &local);
	for (i = 0; i < G_N_ELEMENTS(mode_rects); i++)
		art_button(w, loot, panel, &mode_rects[i], ACT(ACT_MODE, (gint)i), &local);
	art_button(w, loot, panel, &wagon_rect, ACT(ACT_WAGON, 0), &local);
	art_button(w, loot, panel, &gold_rect, ACT(ACT_GOLD, 0), &local);
	art_button(w, loot, panel, &exit_rect, ACT(ACT_EXIT, 0), &local);
	if (loot) {
		LfUiFrame *extra;

		/* M21 (U21.4): text buttons for the loot filter */
		extra = lf_ui_win_make(w, "Button", LF_UI_LOOT_WINDOW_NAME "HiddenButton", panel, &local);
		if (extra != NULL) {
			lf_ui_win_place(extra, hidden_rect.x, hidden_rect.y, hidden_rect.w, hidden_rect.h);
			lf_ui_button_set_text(LF_UI_BUTTON(extra), "Show");
			lf_ui_win_on_click(extra, w, inventory_action, 10000 + ACT(ACT_HIDDEN, 0));
			lf_ui_frame_hide(extra);
		}
		extra = lf_ui_win_make(w, "Button", LF_UI_LOOT_WINDOW_NAME "FilterButton", panel, &local);
		if (extra != NULL) {
			lf_ui_win_place(extra, filter_rect.x, filter_rect.y, filter_rect.w, filter_rect.h);
			lf_ui_button_set_text(LF_UI_BUTTON(extra), "Filter");
			lf_ui_win_on_click(extra, w, inventory_action, 10000 + ACT(ACT_FILTER, 0));
		}
	}
	build_target_icon(w, loot, panel, &local_icon_rect, FALSE, &local);
	build_target_icon(w, loot, panel, &remote_icon_rect, TRUE, &local);
	build_list(w, loot, panel, &local_list_rect, FALSE, &local);
	build_list(w, loot, panel, &remote_list_rect, TRUE, &local);
	build_accessories(w, loot, panel, &local);
	if (panel != NULL)
		build_info_box(w, loot, panel, &local);

	if (local != NULL) {
		root = lf_ui_manager_get_frame(w->ui, name);
		if (root != NULL)
			lf_ui_manager_destroy_frame(w->ui, root);
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}
	lf_ui_inventory_window_reset(w, loot);
	lf_ui_inventory_window_refresh(w, loot);
	return root;
}

LfUiFrame *
lf_ui_inventory_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	LfUiWindows *w;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	w = lf_ui_windows_state_ensure(ui, session);
	return lf_ui_inventory_window_build(w, LF_UI_INVENTORY_WINDOW_NAME, FALSE, error);
}
