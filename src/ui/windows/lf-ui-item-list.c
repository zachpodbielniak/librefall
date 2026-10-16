/*
 * lf-ui-item-list.c - the item lists' classic and enhanced layouts
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 acceptance: ui.enhanced-item-lists (Daggerfall Unity
 * EnableEnhancedItemLists).  The inventory, loot and trade windows'
 * item lists show four 50 x 38 rows, or with the option sixteen 25 x 19
 * buttons in eight rows of two, each over its cutout of INVE00I0.IMG,
 * the arrows moving a row of two.  Ports the layout tables of Daggerfall
 * Unity's ItemListScroller (Copyright (C) 2009-2023 Daggerfall Workshop,
 * MIT License; see docs/licenses.org).
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

/* ItemListScroller.itemCutoutRects16: x, y, width, height in INVE00I0 */
static const gint cutouts16[LF_UI_WIN_LIST_SLOTS][4] = {
	{ 23, 72, 23, 22 }, { 23, 10, 23, 22 },
	{ 0, 41, 23, 22 }, { 23, 41, 23, 22 },
	{ 0, 72, 23, 22 }, { 23, 72, 23, 22 },
	{ 0, 103, 23, 22 }, { 23, 103, 23, 22 },
	{ 0, 134, 23, 22 }, { 23, 134, 23, 22 },
	{ 0, 165, 23, 22 }, { 23, 165, 23, 22 },
	{ 23, 72, 23, 22 }, { 0, 41, 23, 22 },
	{ 23, 41, 23, 22 }, { 0, 103, 23, 22 }
};

gboolean
lf_ui_win_list_enhanced(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;
	LfConfig *config;
	gboolean enhanced;

	config = w->ui != NULL ? lf_ui_manager_get_config(w->ui) : NULL;
	if (config == NULL) {
		session = lf_ui_windows_get_session(w);
		config = session != NULL ? lf_session_get_config(session) : NULL;
	}
	if (config == NULL)
		return FALSE;
	g_object_get(config, "ui-enhanced-item-lists", &enhanced, NULL);
	return enhanced;
}

guint
lf_ui_win_list_visible(gboolean enhanced)
{
	return enhanced ? LF_UI_WIN_LIST_SLOTS : LF_UI_WIN_LIST_ROWS;
}

/*
 * lf_ui_win_list_clamp:
 * ItemListScroller.GetSafeScrollIndex in items: rows of the list's
 * width, the last page full when there are enough items.
 */
void
lf_ui_win_list_clamp(
	gboolean  enhanced,
	guint     count,
	guint    *scroll
){
	guint columns;
	guint visible;
	guint rows;
	guint last;

	columns = enhanced ? 2u : 1u;
	visible = lf_ui_win_list_visible(enhanced);
	rows = (count + columns - 1u) / columns;
	last = rows > visible / columns ? (rows - visible / columns) * columns : 0u;
	*scroll -= *scroll % columns;
	if (*scroll > last)
		*scroll = last;
}

void
lf_ui_win_list_scroll(
	gboolean  enhanced,
	gboolean  down,
	guint    *scroll
){
	guint step;

	step = enhanced ? 2u : 1u;
	if (down)
		*scroll += step;
	else
		*scroll = *scroll >= step ? *scroll - step : 0u;
}

void
lf_ui_win_list_slot_rect(
	gboolean  enhanced,
	guint     slot,
	gfloat    left,
	gfloat   *x,
	gfloat   *y,
	gfloat   *width,
	gfloat   *height
){
	if (enhanced) {
		/* itemButtonRects16: 25 x 19, two to a row */
		*x = left + 25.0f * (gfloat)(slot % 2u);
		*y = 19.0f * (gfloat)(slot / 2u);
		*width = 25.0f;
		*height = 19.0f;
		return;
	}
	/* itemButtonRects4: 50 x 38 rows */
	*x = left;
	*y = 38.0f * (gfloat)slot;
	*width = 50.0f;
	*height = 38.0f;
}

gchar *
lf_ui_win_list_slot_back(guint slot)
{
	const gint *rect;

	rect = cutouts16[slot % LF_UI_WIN_LIST_SLOTS];
	return g_strdup_printf("classic:INVE00I0.IMG#%d,%d,%d,%d", rect[0], rect[1], rect[2], rect[3]);
}
