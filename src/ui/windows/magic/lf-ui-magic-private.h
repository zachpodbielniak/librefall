/*
 * lf-ui-magic-private.h - parts shared by the M5 magic windows
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.  The magic windows (spellbook,
 * spellmaker, potion maker, item maker, use magic item, the HUD's
 * active effect icons; M5 unit U5.4) share small widgets built from the
 * frame model's four types: a scrolling text list (DFU ListBox), a
 * message box with optional Yes/No buttons (DaggerfallMessageBox), a
 * text prompt (DaggerfallInputMessageBox), a list picker overlay
 * (DaggerfallListPickerWindow over PICK00I0.IMG) and the spell icon
 * picker (SpellIconPickerWindow).  They also share the spell icon
 * atlas slicing of DFU SpellIconCollection, TEXT.RSC access with the
 * effect macros of DFU MacroHelper, and item helpers.
 *
 * Ported in part from Daggerfall Unity (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity): SpellIconCollection,
 * ListBox, DaggerfallMessageBox, DaggerfallInputMessageBox,
 * DaggerfallListPickerWindow, SpellIconPickerWindow and MacroHelper's
 * effect macros.  See docs/ui/magic-windows.org.
 *
 * Every widget keeps its state in a plain record inside the owning
 * window's view state (the window's slot of LfUiWindows); frames are
 * looked up by name on every refresh, so a part an addon destroyed is
 * skipped.  Widget clicks run the owning window's LfUiWinAction with
 * the ids the window chose, so each window keeps one action switch.
 */

#ifndef LF_UI_MAGIC_PRIVATE_H
#define LF_UI_MAGIC_PRIVATE_H

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

G_BEGIN_DECLS

/* --- art and constants --- */

/* the classic spell icon atlas: 20 icons per row, 69 icons (DFU
 * SpellIconCollection); the icon size is the atlas width / 20 */
#define LF_UI_MAGIC_ICON_FILE        "ICON00I0.IMG"
#define LF_UI_MAGIC_ICONS_PER_ROW    (20)
#define LF_UI_MAGIC_ICON_COUNT       (69)
#define LF_UI_MAGIC_ICON_SIZE        (16)

/* target (24x16, x 0) and element (16x16, x 24) icons, one per row of
 * 16 pixels, in the colour (MASK04I0) and gold "selected" (MASK01I0)
 * variants */
#define LF_UI_MAGIC_TARGET_FILE      "MASK04I0.IMG"
#define LF_UI_MAGIC_SELECTED_FILE    "MASK01I0.IMG"
#define LF_UI_MAGIC_TARGET_W         (24)
#define LF_UI_MAGIC_ELEMENT_X        (24)
#define LF_UI_MAGIC_ELEMENT_W        (16)
#define LF_UI_MAGIC_TARGET_H         (16)

/* the list picker's art (DaggerfallListPickerWindow) */
#define LF_UI_MAGIC_PICKER_FILE      "PICK00I0.IMG"
#define LF_UI_MAGIC_PICKER_W         (190.0f)
#define LF_UI_MAGIC_PICKER_H         (125.0f)
#define LF_UI_MAGIC_PICKER_ROWS      (9)

/* special spell tags (DFU PlayerEntity.vampireSpellTag and
 * lycanthropySpellTag): such spells cannot be deleted, a lycanthrope's
 * spell costs nothing */
#define LF_UI_MAGIC_TAG_VAMPIRE      "vampire"
#define LF_UI_MAGIC_TAG_LYCANTHROPE  "lycanthrope"

/* list text colours (DaggerfallUI.DaggerfallDefaultTextColor,
 * DaggerfallDefaultSelectedTextColor, and DFU's desaturation of a spell
 * the caster cannot afford) */
#define LF_UI_MAGIC_TEXT_R           (243.0f / 255.0f)
#define LF_UI_MAGIC_TEXT_G           (239.0f / 255.0f)
#define LF_UI_MAGIC_TEXT_B           (44.0f / 255.0f)
#define LF_UI_MAGIC_SELECTED_R       (162.0f / 255.0f)
#define LF_UI_MAGIC_SELECTED_G       (36.0f / 255.0f)
#define LF_UI_MAGIC_SELECTED_B       (12.0f / 255.0f)
#define LF_UI_MAGIC_DESATURATION     (0.75f)

/* the widgets' levels above their window's panel */
#define LF_UI_MAGIC_LEVEL_OVERLAY    (20)
#define LF_UI_MAGIC_LEVEL_POPUP      (40)

/* --- the session's magic parts --- */

/*
 * LfUiMagicContext:
 * What a magic window works with, looked up afresh on every use: the
 * session (a reference), its player and the player's effect manager and
 * spellbook, the magic system and its registry (all borrowed).
 */
typedef struct {
	LfSession        *session;
	LfPlayer         *player;
	LfEffectManager  *effects;
	LfSpellbook      *spellbook;
	LfMagic          *magic;
	LfEffectRegistry *registry;
} LfUiMagicContext;

/* fills @ctx; FALSE (and @ctx cleared) without a session or player */
G_GNUC_INTERNAL gboolean
lf_ui_magic_context(
	LfUiWindows      *w,
	LfUiMagicContext *ctx
);

G_GNUC_INTERNAL void
lf_ui_magic_context_clear(LfUiMagicContext *ctx);

G_DEFINE_AUTO_CLEANUP_CLEAR_FUNC(LfUiMagicContext, lf_ui_magic_context_clear)

/* --- spell icons --- */

/* the number of classic spell icons (LF_UI_MAGIC_ICON_COUNT, fewer when
 * the user's atlas is smaller) */
G_GNUC_INTERNAL gint
lf_ui_magic_icon_count(LfUiWindows *w);

/* "classic:ICON00I0.IMG#x,y,d,d" of icon @index (wrapped into range) */
G_GNUC_INTERNAL gchar *
lf_ui_magic_icon_source(
	LfUiWindows *w,
	gint         index
);

/* the target icon of @target (@selected: the gold variant), NULL for
 * none */
G_GNUC_INTERNAL gchar *
lf_ui_magic_target_source(
	LfEffectTarget target,
	gboolean       selected
);

/* the element icon of @element, NULL for none */
G_GNUC_INTERNAL gchar *
lf_ui_magic_element_source(
	LfEffectElement element,
	gboolean        selected
);

/* the row (0 .. 4) of a target or element in the icon sheets, -1 none */
G_GNUC_INTERNAL gint
lf_ui_magic_target_row(LfEffectTarget target);

G_GNUC_INTERNAL gint
lf_ui_magic_element_row(LfEffectElement element);

/* DFU's descriptions ("Caster only", "Fire based"); NULL for none */
G_GNUC_INTERNAL const gchar *
lf_ui_magic_target_name(LfEffectTarget target);

G_GNUC_INTERNAL const gchar *
lf_ui_magic_element_name(LfEffectElement element);

/* --- text --- */

/*
 * lf_ui_magic_text_record:
 * The lines of TEXT.RSC record @id from the user's data (loaded once per
 * manager), joined with newlines; @fallback (may be NULL) when the file
 * or the record is missing.
 */
G_GNUC_INTERNAL gchar *
lf_ui_magic_text_record(
	LfUiWindows *w,
	gint         id,
	const gchar *fallback
);

/*
 * lf_ui_magic_expand_effect_macros:
 * MacroHelper's effect macros in @text with the values of @settings:
 * %bdr %adr %cld (duration base, plus, per level), %bch %ach %clc
 * (chance), %1bm %2bm %1am %2am %clm (magnitude base min / max, plus
 * min / max, per level).  Other macros stay.
 */
G_GNUC_INTERNAL gchar *
lf_ui_magic_expand_effect_macros(
	const gchar            *text,
	const LfEffectSettings *settings
);

/*
 * lf_ui_magic_effect_text:
 * The spellbook (@spellmaker FALSE) or spellmaker description of an
 * effect with @settings (NULL: the effect's own): its TEXT.RSC record
 * with the macros expanded; without the record a summary of the
 * supported components.
 */
G_GNUC_INTERNAL gchar *
lf_ui_magic_effect_text(
	LfUiWindows            *w,
	LfEffect               *effect,
	const LfEffectSettings *settings,
	gboolean                spellmaker
);

/* --- items --- */

/* the item's classic inventory icon as a texture source */
G_GNUC_INTERNAL gchar *
lf_ui_magic_item_icon_source(LfItem *item);

/* the FALL.EXE template's ingredient flag */
G_GNUC_INTERNAL gboolean
lf_ui_magic_item_is_ingredient(LfItem *item);

/* DFU item templates: the glass bottle of a potion (useless items 1)
 * and the potion recipe (miscellaneous items) */
#define LF_UI_MAGIC_TEMPLATE_POTION         (83)
#define LF_UI_MAGIC_TEMPLATE_POTION_RECIPE  (278)

/* a potion: an item with a potion recipe that is not a recipe sheet */
G_GNUC_INTERNAL gboolean
lf_ui_magic_item_is_potion(LfItem *item);

/* a potion recipe sheet (DFU IsPotionRecipe) with its recipe key */
G_GNUC_INTERNAL gboolean
lf_ui_magic_item_is_recipe(LfItem *item);

/*
 * lf_ui_magic_item_icon_fit:
 * The item's icon source and its shown size: the art's pixel size,
 * scaled down (never up) to fit @max_w x @max_h; the maximum without
 * art.
 */
G_GNUC_INTERNAL gchar *
lf_ui_magic_item_icon_fit(
	LfUiWindows *w,
	LfItem      *item,
	gfloat       max_w,
	gfloat       max_h,
	gfloat      *out_w,
	gfloat      *out_h
);

/* the display name of a potion recipe ("healing" -> "Healing"), NULL
 * for an unknown key */
G_GNUC_INTERNAL gchar *
lf_ui_magic_recipe_name(
	LfEffectRegistry *registry,
	gint              recipe_key
);

/* a GError message as a sentence ("the caster is silenced" -> "The
 * caster is silenced.") */
G_GNUC_INTERNAL gchar *
lf_ui_magic_sentence(const gchar *message);

/* --- a scrolling text list (DFU ListBox) --- */

/*
 * LfUiMagicList:
 * Rows are Buttons named "<prefix><n>"; arrows "<prefix>Up" and
 * "<prefix>Down".  Labels are owned.
 */
typedef struct {
	gchar     *prefix;
	guint      rows;
	guint      scroll;      /* first row shown */
	gint       selected;    /* -1: none */
	GPtrArray *labels;      /* gchar * */
	GArray    *dimmed;      /* gboolean per label */
} LfUiMagicList;

G_GNUC_INTERNAL void
lf_ui_magic_list_init(
	LfUiMagicList *list,
	const gchar   *prefix,
	guint          rows
);

/* frees the contents (the record itself is the caller's) */
G_GNUC_INTERNAL void
lf_ui_magic_list_clear(LfUiMagicList *list);

/* removes every label (selection and scroll are clamped on show) */
G_GNUC_INTERNAL void
lf_ui_magic_list_reset(LfUiMagicList *list);

G_GNUC_INTERNAL void
lf_ui_magic_list_add(
	LfUiMagicList *list,
	const gchar   *label,
	gboolean       dimmed
);

G_GNUC_INTERNAL guint
lf_ui_magic_list_count(const LfUiMagicList *list);

/* the label of @index or NULL */
G_GNUC_INTERNAL const gchar *
lf_ui_magic_list_label(
	const LfUiMagicList *list,
	guint                index
);

/* the list index of visible row @row, -1 for an empty row */
G_GNUC_INTERNAL gint
lf_ui_magic_list_row_index(
	const LfUiMagicList *list,
	gint                 row
);

/* selects @index (-1 none) and scrolls it into view */
G_GNUC_INTERNAL void
lf_ui_magic_list_select(
	LfUiMagicList *list,
	gint           index
);

/* scrolls by @delta rows (clamped) */
G_GNUC_INTERNAL void
lf_ui_magic_list_scroll(
	LfUiMagicList *list,
	gint           delta
);

/* the row Buttons: row i runs @action with @row_id + i */
G_GNUC_INTERNAL void
lf_ui_magic_list_build(
	LfUiWindows    *w,
	LfUiFrame      *parent,
	LfUiMagicList  *list,
	gfloat          x,
	gfloat          y,
	gfloat          width,
	gfloat          row_height,
	LfUiWinAction   action,
	gint            row_id,
	GError        **error
);

/* the scroll arrows at (@x, @up_y) and (@x, @down_y), @width x @height */
G_GNUC_INTERNAL void
lf_ui_magic_list_build_arrows(
	LfUiWindows    *w,
	LfUiFrame      *parent,
	LfUiMagicList  *list,
	gfloat          x,
	gfloat          up_y,
	gfloat          down_y,
	gfloat          width,
	gfloat          height,
	LfUiWinAction   action,
	gint            up_id,
	gint            down_id,
	GError        **error
);

/* the rows' texts and colours (selected, dimmed), empty rows disabled */
G_GNUC_INTERNAL void
lf_ui_magic_list_show(
	LfUiWindows   *w,
	LfUiMagicList *list
);

/* --- a message box (DaggerfallMessageBox) --- */

typedef enum {
	LF_UI_MAGIC_POPUP_NONE,
	LF_UI_MAGIC_POPUP_MESSAGE,    /* click anywhere closes */
	LF_UI_MAGIC_POPUP_QUESTION    /* two buttons (Yes / No, Edit / Delete) */
} LfUiMagicPopupKind;

/*
 * LfUiMagicPopup:
 * Frames "<prefix>Popup" (a Button covering the window: a click on it
 * dismisses a message), "<prefix>PopupBox", "<prefix>PopupText",
 * "<prefix>PopupYes", "<prefix>PopupNo".  @pending is the window's own
 * note of what the question confirms (or what closing the message
 * does), -1 for nothing.
 */
typedef struct {
	gchar              *prefix;
	LfUiMagicPopupKind  kind;
	gchar              *text;
	gchar              *yes_label;
	gchar              *no_label;
	gint                pending;
} LfUiMagicPopup;

G_GNUC_INTERNAL void
lf_ui_magic_popup_init(
	LfUiMagicPopup *popup,
	const gchar    *prefix
);

G_GNUC_INTERNAL void
lf_ui_magic_popup_clear(LfUiMagicPopup *popup);

/* the frames; Yes runs @action with @yes_id, No with @no_id, a click on
 * the backdrop (beside a question, anywhere on a message) @cancel_id */
G_GNUC_INTERNAL void
lf_ui_magic_popup_build(
	LfUiWindows     *w,
	LfUiFrame       *panel,
	LfUiMagicPopup  *popup,
	LfUiWinAction    action,
	gint             yes_id,
	gint             no_id,
	gint             cancel_id,
	GError         **error
);

G_GNUC_INTERNAL void
lf_ui_magic_popup_message(
	LfUiMagicPopup *popup,
	const gchar    *text,
	gint            pending
);

G_GNUC_INTERNAL void
lf_ui_magic_popup_question(
	LfUiMagicPopup *popup,
	const gchar    *text,
	const gchar    *yes_label,
	const gchar    *no_label,
	gint            pending
);

G_GNUC_INTERNAL void
lf_ui_magic_popup_close(LfUiMagicPopup *popup);

G_GNUC_INTERNAL gboolean
lf_ui_magic_popup_is_open(const LfUiMagicPopup *popup);

/* shows the popup's state */
G_GNUC_INTERNAL void
lf_ui_magic_popup_show(
	LfUiWindows    *w,
	LfUiMagicPopup *popup
);

/* --- a text prompt (DaggerfallInputMessageBox) --- */

/*
 * LfUiMagicPrompt:
 * Frames "<prefix>Prompt" (a backdrop), "<prefix>PromptBox",
 * "<prefix>PromptLabel", "<prefix>PromptField" (keyboard enabled; the
 * prompt gives it the focus while open), "<prefix>PromptText",
 * "<prefix>PromptOk", "<prefix>PromptCancel".  Typed characters append,
 * Backspace deletes, Enter is OK, Escape cancels.
 */
typedef struct {
	gchar    *prefix;
	gboolean  open;
	gchar    *label;
	GString  *typed;
	guint     max_chars;
	gboolean  secret;     /* M16: shown as asterisks, wiped when cleared */
} LfUiMagicPrompt;

G_GNUC_INTERNAL void
lf_ui_magic_prompt_init(
	LfUiMagicPrompt *prompt,
	const gchar     *prefix,
	guint            max_chars
);

G_GNUC_INTERNAL void
lf_ui_magic_prompt_clear(LfUiMagicPrompt *prompt);

/* the window's prompt (keys reach it through this) */
typedef LfUiMagicPrompt *(*LfUiMagicPromptGetter) (LfUiWindows *w);

/* the frames; OK runs @action with @ok_id, Cancel with @cancel_id */
G_GNUC_INTERNAL void
lf_ui_magic_prompt_build(
	LfUiWindows            *w,
	LfUiFrame              *panel,
	LfUiMagicPrompt        *prompt,
	LfUiMagicPromptGetter   getter,
	LfUiWinAction           action,
	gint                    ok_id,
	gint                    cancel_id,
	GError                **error
);

/* opens it with @label and @text typed already, focusing the field */
G_GNUC_INTERNAL void
lf_ui_magic_prompt_open(
	LfUiWindows     *w,
	LfUiMagicPrompt *prompt,
	const gchar     *label,
	const gchar     *text
);

/* closes it and drops the keyboard focus */
G_GNUC_INTERNAL void
lf_ui_magic_prompt_close(
	LfUiWindows     *w,
	LfUiMagicPrompt *prompt
);

/* the typed text, stripped of surrounding spaces (owned by the prompt) */
G_GNUC_INTERNAL const gchar *
lf_ui_magic_prompt_text(LfUiMagicPrompt *prompt);

G_GNUC_INTERNAL void
lf_ui_magic_prompt_show(
	LfUiWindows     *w,
	LfUiMagicPrompt *prompt
);

/* --- a list picker overlay (DaggerfallListPickerWindow) --- */

/*
 * LfUiMagicPicker:
 * Frames "<prefix>" (a backdrop Button: a click beside the box
 * cancels), "<prefix>Box" (PICK00I0.IMG), "<prefix>Title", rows
 * "<prefix>Row<n>" (a click picks), "<prefix>RowUp", "<prefix>RowDown".
 * @purpose is the window's note of what is being picked.
 */
typedef struct {
	gchar         *prefix;
	gboolean       open;
	gint           purpose;
	gchar         *title;
	LfUiMagicList  list;
} LfUiMagicPicker;

G_GNUC_INTERNAL void
lf_ui_magic_picker_init(
	LfUiMagicPicker *picker,
	const gchar     *prefix
);

G_GNUC_INTERNAL void
lf_ui_magic_picker_clear(LfUiMagicPicker *picker);

/* rows run @action with @row_id + row, the backdrop @cancel_id, the
 * arrows @up_id and @up_id + 1 */
G_GNUC_INTERNAL void
lf_ui_magic_picker_build(
	LfUiWindows      *w,
	LfUiFrame        *panel,
	LfUiMagicPicker  *picker,
	LfUiWinAction     action,
	gint              row_id,
	gint              cancel_id,
	gint              up_id,
	GError          **error
);

/* empties the list and opens the picker for @purpose */
G_GNUC_INTERNAL void
lf_ui_magic_picker_open(
	LfUiMagicPicker *picker,
	gint             purpose,
	const gchar     *title
);

G_GNUC_INTERNAL void
lf_ui_magic_picker_close(LfUiMagicPicker *picker);

G_GNUC_INTERNAL void
lf_ui_magic_picker_show(
	LfUiWindows     *w,
	LfUiMagicPicker *picker
);

/* --- the spell icon picker (SpellIconPickerWindow) --- */

/*
 * Frames "<prefix>Icons" (a backdrop Button: a click cancels),
 * "<prefix>IconsBox", buttons "<prefix>Icon<n>" with their art
 * "<prefix>Icon<n>Art", 12 per row, 22 units apart.
 */
#define LF_UI_MAGIC_ICON_PICKER_COLUMNS (12)

G_GNUC_INTERNAL void
lf_ui_magic_icon_picker_build(
	LfUiWindows    *w,
	LfUiFrame      *panel,
	const gchar    *prefix,
	LfUiWinAction   action,
	gint            icon_id,
	gint            cancel_id,
	GError        **error
);

G_GNUC_INTERNAL void
lf_ui_magic_icon_picker_show(
	LfUiWindows *w,
	const gchar *prefix,
	gboolean     open
);

/* --- small frame helpers --- */

/* an invisible Button at (@x, @y) running @action with @id */
G_GNUC_INTERNAL LfUiFrame *
lf_ui_magic_button(
	LfUiWindows    *w,
	LfUiFrame      *parent,
	const gchar    *name,
	gfloat          x,
	gfloat          y,
	gfloat          width,
	gfloat          height,
	LfUiWinAction   action,
	gint            id,
	GError        **error
);

/* a FontString at (@x, @y) of @parent */
G_GNUC_INTERNAL LfUiFrame *
lf_ui_magic_label(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	LfUiJustify   justify,
	GError      **error
);

/* a Texture at (@x, @y) with @source (may be NULL) */
G_GNUC_INTERNAL LfUiFrame *
lf_ui_magic_texture(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gfloat        height,
	const gchar  *source,
	GError      **error
);

/* sizes a texture to its art when the active skin knows it */
G_GNUC_INTERNAL void
lf_ui_magic_fit_art(
	LfUiWindows *w,
	const gchar *name,
	const gchar *source
);

/* sets the label of a Button and its colour */
G_GNUC_INTERNAL void
lf_ui_magic_set_button_text(
	LfUiWindows *w,
	const gchar *name,
	const gchar *text
);

/* the player's gold as text */
G_GNUC_INTERNAL gchar *
lf_ui_magic_gold_text(LfUiMagicContext *ctx);

/* posts @text to the HUD (the player's effect manager's message) */
G_GNUC_INTERNAL void
lf_ui_magic_post(
	LfUiMagicContext *ctx,
	const gchar      *text
);

/* the spellmaker gate of the windows (debug.spellmaker-anywhere) */
G_GNUC_INTERNAL gboolean
lf_ui_magic_crafting_allowed(LfUiWindows *w);

/* --- the effect choice window (M5 integration) --- */

/* opens the effect choice window for a pending choice of the player's
 * effects while no window is open (the HUD's update calls it) */
G_GNUC_INTERNAL void
lf_ui_effect_choice_poll(LfUiWindows *w);

/*
 * the spellbook index list row @row shows (-1: empty, or the buy mode);
 * M8 (U8.3) drags spells from it onto the action bars
 * (lf-ui-spellbook-window.c)
 */
G_GNUC_INTERNAL gint
lf_ui_spellbook_window_get_row_spell(
	LfUiWindows *w,
	guint        row
);

/* the spellbook window's list rows (frames "SpellbookWindowSpell<N>") */
#define LF_UI_SPELLBOOK_ROWS (16)

G_END_DECLS

#endif /* LF_UI_MAGIC_PRIVATE_H */
