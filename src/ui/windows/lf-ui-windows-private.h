/*
 * lf-ui-windows-private.h - state and helpers shared by the M3 windows
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.  The built-in windows (inventory,
 * loot, pause, save/load, death) share one reference-counted state per
 * LfUiManager: which windows are open and in what order, the view state
 * of each window (tab, action mode, scroll positions, the save slot
 * list, the death timer), the loot window's container and the decoded
 * image headers the paper doll needs for its offsets.  Every frame
 * script holds a reference; the manager holds one more through its
 * object data, released (with every signal and hook connection) when
 * the manager goes.
 *
 * Window frames are looked up by name on every refresh instead of being
 * stored, so an addon that destroys or replaces a part (M10) never
 * leaves a dangling pointer behind: a missing part is simply skipped.
 */

#ifndef LF_UI_WINDOWS_PRIVATE_H
#define LF_UI_WINDOWS_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* Daggerfall's native screen, the size of every classic window */
#define LF_UI_WIN_NATIVE_W (320.0f)
#define LF_UI_WIN_NATIVE_H (200.0f)

/* rows of an item list (DFU ItemListScroller, 4 item mode) */
#define LF_UI_WIN_LIST_ROWS (4)

/* M7: item buttons an item list builds, the enhanced lists' 16 (8 rows
 * of 2, ui.enhanced-item-lists); the classic mode shows the first 4 */
#define LF_UI_WIN_LIST_SLOTS (16)

/* rows of the save window's slot list (129 pixels of 8-pixel rows) */
#define LF_UI_WIN_SLOT_ROWS (16)

/* accessory slots shown beside the paper doll: amulet0 .. crystal1 */
#define LF_UI_WIN_ACCESSORIES (12)

/* paper doll item layers (one per equip slot at most) */
#define LF_UI_WIN_DOLL_LAYERS (LF_EQUIP_SLOT_COUNT)

/* PlayerDeath: fade to black, then the death screen */
#define LF_UI_WIN_DEATH_FADE_SECONDS (2.0)
#define LF_UI_WIN_DEATH_SCREEN_SECONDS (3.0)

/* inventory tabs (DFU DaggerfallInventoryWindow.TabPages) */
typedef enum {
	LF_UI_WIN_TAB_WEAPONS_ARMOR,
	LF_UI_WIN_TAB_MAGIC,
	LF_UI_WIN_TAB_CLOTHING_MISC,
	LF_UI_WIN_TAB_INGREDIENTS,
	LF_UI_WIN_TAB_COUNT
} LfUiWinTab;

/* inventory action modes (DFU ActionModes, without Select) */
typedef enum {
	LF_UI_WIN_MODE_INFO,
	LF_UI_WIN_MODE_EQUIP,
	LF_UI_WIN_MODE_REMOVE,
	LF_UI_WIN_MODE_USE
} LfUiWinMode;

/* which confirmation the save window shows */
typedef enum {
	LF_UI_WIN_CONFIRM_NONE,
	LF_UI_WIN_CONFIRM_OVERWRITE,
	LF_UI_WIN_CONFIRM_DELETE
} LfUiWinConfirm;

/* the view state of the inventory (index 0) or the loot window (1) */
typedef struct {
	LfUiWinTab   tab;
	LfUiWinMode  mode;
	guint        local_scroll;   /* first row shown */
	guint        remote_scroll;
	GPtrArray   *local;          /* LfItem (ref), the filtered player items */
	GPtrArray   *remote;         /* LfItem (ref), the container's items */
	gchar       *info;           /* text of the info box, NULL when closed */
	LfItem      *info_item;      /* M11: the item the box describes (ref), nullable */
	/* paper doll item layers of the last refresh, bottom to top:
	 * rectangles in doll pixels and the slot each one shows */
	LfUiRect     doll_rects[LF_EQUIP_SLOT_COUNT];
	LfEquipSlot  doll_slots[LF_EQUIP_SLOT_COUNT];
	guint        doll_count;
} LfUiWinInventory;

typedef struct _LfUiWindows LfUiWindows;

struct _LfUiWindows {
	gint              ref_count;
	LfUiManager      *ui;              /* borrowed: scripts never outlive it */
	GWeakRef          session;
	gboolean          installed;
	GArray           *stack;           /* LfUiWindowKind, bottom to top */
	gint              next_level;

	/* inventory and loot */
	LfUiWinInventory  inv[2];
	LfContainer      *loot;            /* the loot window's container (ref) */
	guint64           dropped_id;      /* container of the last drop, 0 none */

	/* save / load */
	gboolean          save_mode;       /* TRUE: save, FALSE: load */
	GPtrArray        *slots;           /* LfSaveSlotInfo */
	gint              slot_selected;   /* -1 none */
	guint             slot_scroll;
	GString          *typed;           /* the name being typed */
	gchar            *status;          /* last error or note */
	LfUiWinConfirm    confirm;

	/* pause */
	gboolean          confirm_quit;
	gchar            *pause_note;

	/* death */
	gdouble           death_time;
	gboolean          death_ready;

	/* M4: the front end whose title menu a death returns to (weak; set
	 * when the front end attaches to this manager, kept while the game
	 * runs with the front end's UI detached) */
	GWeakRef          front_end;

	/* decoded headers: "TEXTURE.nnn" -> LfTextureFile, "X.IMG" -> LfImgFile;
	 * a NULL value remembers a file that could not be read */
	GHashTable       *textures;
	GHashTable       *imgs;

	/* M4 windows (contract U4.0): each keeps its view state in its own
	 * opaque record, defined and owned by the window's file; the notify
	 * frees it with the state.  Character sheet and rest window: U4.3;
	 * options window: U4.7. */
	gpointer          sheet_state;
	GDestroyNotify    sheet_state_free;
	gpointer          rest_state;
	GDestroyNotify    rest_state_free;
	gpointer          options_state;
	GDestroyNotify    options_state_free;

	/* M5 windows (contract U5.0, all U5.4): spellbook, spellmaker,
	 * potion maker, item maker, use magic item, active effect icons */
	gpointer          spellbook_state;
	GDestroyNotify    spellbook_state_free;
	gpointer          spellmaker_state;
	GDestroyNotify    spellmaker_state_free;
	gpointer          potion_maker_state;
	GDestroyNotify    potion_maker_state_free;
	gpointer          item_maker_state;
	GDestroyNotify    item_maker_state_free;
	gpointer          use_item_state;
	GDestroyNotify    use_item_state_free;
	gpointer          effects_state;
	GDestroyNotify    effects_state_free;
	/* M5 integration: the effect choice window */
	gpointer          choice_state;
	GDestroyNotify    choice_state_free;

	/* M8 lanes (applied by the M6 contract): the travel map, the
	 * automap and the town map keep their view state here */
	gpointer          travel_state;
	GDestroyNotify    travel_state_free;
	gpointer          automap_state;
	GDestroyNotify    automap_state_free;
	gpointer          exterior_automap_state;
	GDestroyNotify    exterior_automap_state_free;

	/* M6 windows (contract U6.0): talk (U6.4); merchant services, trade,
	 * bank, tavern (U6.5); guild services (U6.2); court (U6.6); quest
	 * journal, quest offer, message box (U6.7).  Each window file
	 * defines and owns its record. */
	gpointer          talk_state;
	GDestroyNotify    talk_state_free;
	gpointer          merchant_state;
	GDestroyNotify    merchant_state_free;
	gpointer          trade_state;
	GDestroyNotify    trade_state_free;
	gpointer          bank_state;
	GDestroyNotify    bank_state_free;
	gpointer          tavern_state;
	GDestroyNotify    tavern_state_free;
	gpointer          guild_state;
	GDestroyNotify    guild_state_free;
	gpointer          court_state;
	GDestroyNotify    court_state_free;
	gpointer          journal_state;
	GDestroyNotify    journal_state_free;
	gpointer          offer_state;
	GDestroyNotify    offer_state_free;
	gpointer          message_state;
	GDestroyNotify    message_state_free;

	/* connections, undone when the manager goes */
	gulong            container_id;
	gulong            died_id;
	guint             inventory_hook;
	GWeakRef          hooks;
};

/*
 * lf_ui_win_set_state:
 * Replaces one of the M4 opaque view states (@slot is &w->sheet_state,
 * &w->rest_state or &w->options_state, @notify_slot its notify), freeing
 * the old one.
 */
G_GNUC_INTERNAL void
lf_ui_win_set_state(
	gpointer       *slot,
	GDestroyNotify *notify_slot,
	gpointer        state,
	GDestroyNotify  notify
);

/*
 * lf_ui_win_make_contract_root:
 * The M6 contract's window skeleton: an empty dimmed root @name (with
 * its "<name>Panel") when no frame has the name yet, else
 * %LF_ERROR_FAILED.  The M6 window units replace the call with their
 * layouts.
 */
G_GNUC_INTERNAL LfUiFrame *
lf_ui_win_make_contract_root(
	LfUiManager  *ui,
	LfSession    *session,
	const gchar  *name,
	GError      **error
);

/* the windows state of a manager; created (and attached) on first use */
G_GNUC_INTERNAL LfUiWindows *
lf_ui_windows_state_ensure(
	LfUiManager *ui,
	LfSession   *session
);

/* the state of a manager, or NULL */
G_GNUC_INTERNAL LfUiWindows *
lf_ui_windows_state_peek(LfUiManager *ui);

G_GNUC_INTERNAL LfUiWindows *
lf_ui_windows_state_ref(LfUiWindows *w);

G_GNUC_INTERNAL void
lf_ui_windows_state_unref(gpointer data);

/*
 * lf_ui_windows_set_front_end:
 * Remembers @front_end (weakly, NULL forgets) as the one whose title
 * menu the death screen returns to; lf_front_end_attach_ui() calls it.
 * Without one the death screen opens the load window or starts a new
 * game itself.
 */
G_GNUC_INTERNAL void
lf_ui_windows_set_front_end(
	LfUiManager *ui,
	LfFrontEnd  *front_end
);

/* --- item lists (lf-ui-item-list.c, M7: ui.enhanced-item-lists) --- */

/* whether the item lists show 16 items (ui.enhanced-item-lists) */
G_GNUC_INTERNAL gboolean
lf_ui_win_list_enhanced(LfUiWindows *w);

/* items shown at once: 16 enhanced, else LF_UI_WIN_LIST_ROWS */
G_GNUC_INTERNAL guint
lf_ui_win_list_visible(gboolean enhanced);

/*
 * keeps @scroll (the first item shown) on a row start and no further
 * than the last full page of @count items
 */
G_GNUC_INTERNAL void
lf_ui_win_list_clamp(
	gboolean  enhanced,
	guint     count,
	guint    *scroll
);

/* one arrow click: a row up or down (2 items enhanced, else 1) */
G_GNUC_INTERNAL void
lf_ui_win_list_scroll(
	gboolean  enhanced,
	gboolean  down,
	guint    *scroll
);

/*
 * the rect of item button @slot inside the list, right of the arrows at
 * @left: 50 x 38 rows, or enhanced 25 x 19 in two columns
 * (ItemListScroller itemButtonRects4 / itemButtonRects16)
 */
G_GNUC_INTERNAL void
lf_ui_win_list_slot_rect(
	gboolean  enhanced,
	guint     slot,
	gfloat    left,
	gfloat   *x,
	gfloat   *y,
	gfloat   *width,
	gfloat   *height
);

/*
 * the background of enhanced item button @slot: its cutout of the
 * inventory art (ItemListScroller itemCutoutRects16 of INVE00I0.IMG),
 * as a texture source
 */
G_GNUC_INTERNAL gchar *
lf_ui_win_list_slot_back(guint slot);

/* the session (new reference), or NULL when it is gone */
G_GNUC_INTERNAL LfSession *
lf_ui_windows_get_session(LfUiWindows *w);

/* --- frame helpers --- */

/* creates a frame; does nothing when @error already holds an error */
G_GNUC_INTERNAL LfUiFrame *
lf_ui_win_make(
	LfUiWindows  *w,
	const gchar  *type,
	const gchar  *name,
	LfUiFrame    *parent,
	GError      **error
);

/* anchors @frame's top-left at (@x, @y) of its parent, sized @width x @height */
G_GNUC_INTERNAL void
lf_ui_win_place(
	LfUiFrame *frame,
	gfloat     x,
	gfloat     y,
	gfloat     width,
	gfloat     height
);

/* a named frame of the windows if it still is of @type, else NULL */
G_GNUC_INTERNAL LfUiFrame *
lf_ui_win_get(
	LfUiWindows *w,
	const gchar *name,
	GType        type
);

/* printf-style lf_ui_win_get() */
G_GNUC_INTERNAL LfUiFrame *
lf_ui_win_getf(
	LfUiWindows *w,
	GType        type,
	const gchar *format,
	...
) G_GNUC_PRINTF(3, 4);

/* sets the text of a named font string (missing frames are skipped) */
G_GNUC_INTERNAL void
lf_ui_win_set_text(
	LfUiWindows *w,
	const gchar *name,
	const gchar *text
);

/* sets the source of a named texture */
G_GNUC_INTERNAL void
lf_ui_win_set_source(
	LfUiWindows *w,
	const gchar *name,
	const gchar *source
);

/* shows or hides a named frame */
G_GNUC_INTERNAL void
lf_ui_win_set_shown(
	LfUiWindows *w,
	const gchar *name,
	gboolean     shown
);

/* what a click on a window part does: @id tells the parts apart */
typedef void (*LfUiWinAction) (LfUiWindows *w,
                               gint         id,
                               LfHookEvent *args);

/* runs @action with @id when @frame is clicked (holds a state reference) */
G_GNUC_INTERNAL void
lf_ui_win_on_click(
	LfUiFrame     *frame,
	LfUiWindows   *w,
	LfUiWinAction  action,
	gint           id
);

/* a full-screen window root: strata fullscreen, input-opaque, hidden,
 * with a dim layer (@dim_alpha > 0) and a centred 320x200 panel named
 * "<name>Panel" (returned through @out_panel) */
G_GNUC_INTERNAL LfUiFrame *
lf_ui_win_make_root(
	LfUiWindows  *w,
	const gchar  *name,
	gfloat        dim_alpha,
	LfUiFrame   **out_panel,
	GError      **error
);

/* the size of a texture source through the active skin's art; FALSE
 * without a classic or modern skin or when the art is missing */
G_GNUC_INTERNAL gboolean
lf_ui_win_image_size(
	LfUiWindows *w,
	const gchar *source,
	guint       *width,
	guint       *height
);

/* the draw offset stored in an IMG header ("BODY00I0.IMG") */
G_GNUC_INTERNAL gboolean
lf_ui_win_img_offset(
	LfUiWindows *w,
	const gchar *file,
	gint        *x,
	gint        *y,
	guint       *width,
	guint       *height
);

/* the draw offset and size of a TEXTURE.nnn record */
G_GNUC_INTERNAL gboolean
lf_ui_win_texture_offset(
	LfUiWindows *w,
	gint         archive,
	gint         record,
	gint        *x,
	gint        *y,
	guint       *width,
	guint       *height
);

/* the default paper doll background (the Breton one) */
#define LF_UI_WIN_DOLL_BACKGROUND "SCBG00I0.IMG"

/* the layers of a paper doll under @doll, named "<prefix>Background",
 * "<prefix>Body", ..., "<prefix>Item0" .. (lf-ui-inventory-window.c) */
G_GNUC_INTERNAL void
lf_ui_win_doll_build(
	LfUiWindows  *w,
	const gchar  *prefix,
	LfUiFrame    *doll,
	GError      **error
);

/* the race, body, head and equipped items of @player on a doll built by
 * lf_ui_win_doll_build(); the item layers' rectangles and slots go to
 * @rects / @slots (nullable); returns the item layers shown */
G_GNUC_INTERNAL guint
lf_ui_win_doll_refresh(
	LfUiWindows   *w,
	const gchar   *prefix,
	LfSession     *session,
	LfPlayer      *player,
	LfEquipTable  *equip,
	LfUiRect      *rects,
	LfEquipSlot   *slots
);

/* M21 (U21.2): the collections window's preview: until cleared, every
 * doll shows @look_item (a stand-in from lf_transmog_new_look_item(), the
 * window keeps it alive) in @slot instead of what is equipped there (or
 * as well, when the slot is empty); %LF_EQUIP_SLOT_NONE or NULL clears it */
G_GNUC_INTERNAL void
lf_ui_win_doll_set_preview(
	LfEquipSlot  slot,
	LfItem      *look_item
);

/* the draw offset and size of the first record of a CIF (paper doll heads) */
G_GNUC_INTERNAL gboolean
lf_ui_win_cif_offset(
	LfUiWindows *w,
	const gchar *file,
	gint        *x,
	gint        *y,
	guint       *width,
	guint       *height
);

/* @text word-wrapped to @width virtual units with the skin's default
 * font (about 4 units per character without a skin); NULL stays NULL */
G_GNUC_INTERNAL gchar *
lf_ui_win_wrap(
	LfUiWindows *w,
	const gchar *text,
	gfloat       width
);

/* gaps (G10): @text cut to @width virtual units with the skin's default
 * font, "..." where it was cut; NULL stays NULL */
G_GNUC_INTERNAL gchar *
lf_ui_win_ellipsize(
	LfUiWindows *w,
	const gchar *text,
	gfloat       width
);

/* fires a UI event with an optional "window" field */
G_GNUC_INTERNAL void
lf_ui_win_fire(
	LfUiWindows    *w,
	const gchar    *event,
	const gchar    *window
);

/* emits LF_HOOK_INVENTORY_CHANGED for the player */
G_GNUC_INTERNAL void
lf_ui_win_inventory_changed(
	LfUiWindows *w,
	const gchar *reason,
	LfItem      *item
);

/* the root frame name of a window kind (save and load share one) */
G_GNUC_INTERNAL const gchar *
lf_ui_win_root_name(LfUiWindowKind kind);

/* --- per-window refreshes (each window's file) --- */

/* rebuilds the visible state of the inventory (@loot FALSE) or the
 * loot window (@loot TRUE) from the session */
G_GNUC_INTERNAL void
lf_ui_inventory_window_refresh(
	LfUiWindows *w,
	gboolean     loot
);

/* builds the shared inventory layout under @name */
G_GNUC_INTERNAL LfUiFrame *
lf_ui_inventory_window_build(
	LfUiWindows  *w,
	const gchar  *name,
	gboolean      loot,
	GError      **error
);

/* resets the view state of a window when it opens */
G_GNUC_INTERNAL void
lf_ui_inventory_window_reset(
	LfUiWindows *w,
	gboolean     loot
);

G_GNUC_INTERNAL void
lf_ui_pause_menu_refresh(LfUiWindows *w);

/* rereads the slot list (opening the window) */
G_GNUC_INTERNAL void
lf_ui_save_window_reload(LfUiWindows *w);

G_GNUC_INTERNAL void
lf_ui_save_window_refresh(LfUiWindows *w);

/* restarts the death fade, or (@ready) shows the art at once */
G_GNUC_INTERNAL void
lf_ui_death_screen_reset(
	LfUiWindows *w,
	gboolean     ready
);

/* the death screen's next step: the front end's title menu; without a
 * front end the load window, or a new game */
G_GNUC_INTERNAL void
lf_ui_death_screen_advance(LfUiWindows *w);

G_END_DECLS

#endif /* LF_UI_WINDOWS_PRIVATE_H */
