/*
 * lf-ui-magic-common.c - widgets and helpers shared by the magic windows
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * See lf-ui-magic-private.h.  Ported in part from Daggerfall Unity (MIT
 * License, Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity): the spell icon atlas
 * slicing and the target / element icon rows of SpellIconCollection, the
 * list colours and selection of ListBox, the message box, input box and
 * list picker windows, the icon picker grid of SpellIconPickerWindow
 * and MacroHelper's effect macros.  The texts shown are DFU's own short
 * labels or TEXT.RSC records read from the user's data at run time.
 */

#include "librefall.h"
#include "ui/windows/magic/lf-ui-magic-private.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define TEXT_RSC_KEY         "lf-ui-magic-text-rsc"
#define POPUP_W              (200.0f)
#define POPUP_TEXT_W         (188.0f)
#define POPUP_LINE_H         (8.0f)
#define POPUP_BUTTON_W       (50.0f)
#define POPUP_BUTTON_H       (10.0f)
#define PROMPT_W             (200.0f)
#define PROMPT_H             (44.0f)
#define ICON_PICKER_W        (274.0f)
#define ICON_PICKER_H        (180.0f)
#define ICON_PICKER_SPACING  (22.0f)

/* ------------------------------------------------------------------ */
/* the session's magic parts                                           */
/* ------------------------------------------------------------------ */

gboolean
lf_ui_magic_context(
	LfUiWindows      *w,
	LfUiMagicContext *ctx
){
	memset(ctx, 0, sizeof(*ctx));
	ctx->session = lf_ui_windows_get_session(w);
	if (ctx->session == NULL)
		return FALSE;
	ctx->magic = lf_session_get_magic(ctx->session);
	ctx->registry = ctx->magic != NULL ? lf_magic_get_registry(ctx->magic) : NULL;
	ctx->player = lf_session_get_player(ctx->session);
	if (ctx->player == NULL) {
		lf_ui_magic_context_clear(ctx);
		return FALSE;
	}
	ctx->effects = lf_entity_get_effects(LF_ENTITY(ctx->player));
	ctx->spellbook = lf_entity_get_spellbook(LF_ENTITY(ctx->player));
	return TRUE;
}

void
lf_ui_magic_context_clear(LfUiMagicContext *ctx)
{
	g_clear_object(&ctx->session);
	memset(ctx, 0, sizeof(*ctx));
}

/* ------------------------------------------------------------------ */
/* spell icons (DFU SpellIconCollection)                               */
/* ------------------------------------------------------------------ */

/* the atlas's icon size (width / 20) and rows; 16 and 4 without art */
static void
icon_atlas(
	LfUiWindows *w,
	gint        *dim,
	gint        *rows
){
	g_autofree gchar *source = NULL;
	guint width;
	guint height;

	*dim = LF_UI_MAGIC_ICON_SIZE;
	*rows = (LF_UI_MAGIC_ICON_COUNT + LF_UI_MAGIC_ICONS_PER_ROW - 1) / LF_UI_MAGIC_ICONS_PER_ROW;
	source = g_strdup_printf("classic:%s", LF_UI_MAGIC_ICON_FILE);
	if (lf_ui_win_image_size(w, source, &width, &height) &&
	    width >= LF_UI_MAGIC_ICONS_PER_ROW) {
		*dim = (gint)width / LF_UI_MAGIC_ICONS_PER_ROW;
		*rows = *dim > 0 ? (gint)height / *dim : 0;
	}
}

gint
lf_ui_magic_icon_count(LfUiWindows *w)
{
	gint dim;
	gint rows;

	icon_atlas(w, &dim, &rows);
	return MAX(1, MIN(LF_UI_MAGIC_ICON_COUNT, rows * LF_UI_MAGIC_ICONS_PER_ROW));
}

/*
 * lf_ui_magic_icon_source:
 * LoadClassicSpellIcons: icons run left to right, top to bottom, each
 * dim x dim pixels.
 */
gchar *
lf_ui_magic_icon_source(
	LfUiWindows *w,
	gint         index
){
	gint dim;
	gint rows;
	gint count;

	icon_atlas(w, &dim, &rows);
	count = MAX(1, MIN(LF_UI_MAGIC_ICON_COUNT, rows * LF_UI_MAGIC_ICONS_PER_ROW));
	index %= count;
	if (index < 0)
		index += count;
	return g_strdup_printf("classic:%s#%d,%d,%d,%d", LF_UI_MAGIC_ICON_FILE,
	                       (index % LF_UI_MAGIC_ICONS_PER_ROW) * dim,
	                       (index / LF_UI_MAGIC_ICONS_PER_ROW) * dim, dim, dim);
}

gint
lf_ui_magic_target_row(LfEffectTarget target)
{
	switch (target) {
	case LF_EFFECT_TARGET_CASTER:
		return 0;
	case LF_EFFECT_TARGET_TOUCH:
		return 1;
	case LF_EFFECT_TARGET_SINGLE_AT_RANGE:
		return 2;
	case LF_EFFECT_TARGET_AREA_AROUND_CASTER:
		return 3;
	case LF_EFFECT_TARGET_AREA_AT_RANGE:
		return 4;
	case LF_EFFECT_TARGET_NONE:
	default:
		return -1;
	}
}

gint
lf_ui_magic_element_row(LfEffectElement element)
{
	switch (element) {
	case LF_EFFECT_ELEMENT_FIRE:
		return 0;
	case LF_EFFECT_ELEMENT_COLD:
		return 1;
	case LF_EFFECT_ELEMENT_POISON:
		return 2;
	case LF_EFFECT_ELEMENT_SHOCK:
		return 3;
	case LF_EFFECT_ELEMENT_MAGIC:
		return 4;
	case LF_EFFECT_ELEMENT_NONE:
	default:
		return -1;
	}
}

gchar *
lf_ui_magic_target_source(
	LfEffectTarget target,
	gboolean       selected
){
	gint row;

	row = lf_ui_magic_target_row(target);
	if (row < 0)
		return NULL;
	return g_strdup_printf("classic:%s#0,%d,%d,%d",
	                       selected ? LF_UI_MAGIC_SELECTED_FILE : LF_UI_MAGIC_TARGET_FILE,
	                       row * LF_UI_MAGIC_TARGET_H, LF_UI_MAGIC_TARGET_W, LF_UI_MAGIC_TARGET_H);
}

gchar *
lf_ui_magic_element_source(
	LfEffectElement element,
	gboolean        selected
){
	gint row;

	row = lf_ui_magic_element_row(element);
	if (row < 0)
		return NULL;
	return g_strdup_printf("classic:%s#%d,%d,%d,%d",
	                       selected ? LF_UI_MAGIC_SELECTED_FILE : LF_UI_MAGIC_TARGET_FILE,
	                       LF_UI_MAGIC_ELEMENT_X, row * LF_UI_MAGIC_TARGET_H,
	                       LF_UI_MAGIC_ELEMENT_W, LF_UI_MAGIC_TARGET_H);
}

/* DaggerfallSpellBookWindow.GetTargetTypeDescription (DFU's own labels) */
const gchar *
lf_ui_magic_target_name(LfEffectTarget target)
{
	switch (target) {
	case LF_EFFECT_TARGET_CASTER:
		return "Caster only";
	case LF_EFFECT_TARGET_TOUCH:
		return "By touch";
	case LF_EFFECT_TARGET_SINGLE_AT_RANGE:
		return "Single target at range";
	case LF_EFFECT_TARGET_AREA_AROUND_CASTER:
		return "Area around caster";
	case LF_EFFECT_TARGET_AREA_AT_RANGE:
		return "Area at range";
	case LF_EFFECT_TARGET_NONE:
	default:
		return NULL;
	}
}

/* DaggerfallSpellBookWindow.GetElementDescription */
const gchar *
lf_ui_magic_element_name(LfEffectElement element)
{
	switch (element) {
	case LF_EFFECT_ELEMENT_FIRE:
		return "Fire based";
	case LF_EFFECT_ELEMENT_COLD:
		return "Cold based";
	case LF_EFFECT_ELEMENT_POISON:
		return "Poison based";
	case LF_EFFECT_ELEMENT_SHOCK:
		return "Shock based";
	case LF_EFFECT_ELEMENT_MAGIC:
		return "Magic based";
	case LF_EFFECT_ELEMENT_NONE:
	default:
		return NULL;
	}
}

/* ------------------------------------------------------------------ */
/* text                                                                */
/* ------------------------------------------------------------------ */

/* the session's TEXT.RSC, loaded once per manager; NULL when missing
 * (a missing file is looked for again next time: data may arrive) */
static LfTextRsc *
text_rsc(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GBytes) bytes = NULL;
	LfTextRsc *text;
	LfVfs *vfs;

	text = (LfTextRsc *)g_object_get_data(G_OBJECT(w->ui), TEXT_RSC_KEY);
	if (text != NULL)
		return text;
	session = lf_ui_windows_get_session(w);
	vfs = session != NULL ? lf_session_get_vfs(session) : NULL;
	if (vfs == NULL)
		return NULL;
	bytes = lf_vfs_map_arena2(vfs, "TEXT.RSC", NULL);
	if (bytes == NULL)
		return NULL;
	text = lf_text_rsc_new_from_bytes(bytes, NULL);
	if (text == NULL)
		return NULL;
	g_object_set_data_full(G_OBJECT(w->ui), TEXT_RSC_KEY, text, g_object_unref);
	return text;
}

gchar *
lf_ui_magic_text_record(
	LfUiWindows *w,
	gint         id,
	const gchar *fallback
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GPtrArray) tokens = NULL;
	g_auto(GStrv) lines = NULL;
	LfTextRsc *text;

	if (id < 0)
		return g_strdup(fallback);
	text = text_rsc(w);
	if (text == NULL)
		return g_strdup(fallback);
	tokens = lf_text_rsc_get_tokens(text, (guint)id, NULL);
	if (tokens == NULL)
		return g_strdup(fallback);
	session = lf_ui_windows_get_session(w);
	lines = lf_ui_hud_format_text_tokens(tokens, session);
	if (lines == NULL || lines[0] == NULL)
		return g_strdup(fallback);
	return g_strjoinv("\n", lines);
}

gchar *
lf_ui_magic_expand_effect_macros(
	const gchar            *text,
	const LfEffectSettings *settings
){
	struct {
		const gchar *macro;
		gint         value;
	} macros[11];
	GString *out;
	const gchar *p;
	guint i;

	if (text == NULL)
		return NULL;
	if (settings == NULL)
		return g_strdup(text);

	/* MacroHelper's effect macro table */
	macros[0].macro = "%bdr";  macros[0].value = settings->duration_base;
	macros[1].macro = "%adr";  macros[1].value = settings->duration_plus;
	macros[2].macro = "%cld";  macros[2].value = settings->duration_per_level;
	macros[3].macro = "%bch";  macros[3].value = settings->chance_base;
	macros[4].macro = "%ach";  macros[4].value = settings->chance_plus;
	macros[5].macro = "%clc";  macros[5].value = settings->chance_per_level;
	macros[6].macro = "%1bm";  macros[6].value = settings->magnitude_base_min;
	macros[7].macro = "%2bm";  macros[7].value = settings->magnitude_base_max;
	macros[8].macro = "%1am";  macros[8].value = settings->magnitude_plus_min;
	macros[9].macro = "%2am";  macros[9].value = settings->magnitude_plus_max;
	macros[10].macro = "%clm"; macros[10].value = settings->magnitude_per_level;

	out = g_string_new(NULL);
	p = text;
	while (*p != '\0') {
		gboolean replaced;

		replaced = FALSE;
		if (*p == '%') {
			for (i = 0; i < G_N_ELEMENTS(macros); i++) {
				if (strncmp(p, macros[i].macro, 4) == 0) {
					g_string_append_printf(out, "%d", macros[i].value);
					p += 4;
					replaced = TRUE;
					break;
				}
			}
		}
		if (!replaced) {
			g_string_append_c(out, *p);
			p++;
		}
	}
	return g_string_free(out, FALSE);
}

/* the summary shown when the user's data has no description */
static gchar *
effect_summary(
	LfEffect               *effect,
	const LfEffectSettings *s
){
	const LfEffectProperties *props;
	g_autofree gchar *name = NULL;
	GString *text;

	props = lf_effect_get_properties(effect);
	name = lf_effect_get_display_name(effect);
	text = g_string_new(name);
	if (props->support_duration)
		g_string_append_printf(text, "\nDuration: %d + %d per %d levels", s->duration_base,
		                       s->duration_plus, s->duration_per_level);
	if (props->support_chance)
		g_string_append_printf(text, "\nChance: %d%% + %d%% per %d levels", s->chance_base,
		                       s->chance_plus, s->chance_per_level);
	if (props->support_magnitude)
		g_string_append_printf(text, "\nMagnitude: %d-%d + %d-%d per %d levels",
		                       s->magnitude_base_min, s->magnitude_base_max,
		                       s->magnitude_plus_min, s->magnitude_plus_max,
		                       s->magnitude_per_level);
	return g_string_free(text, FALSE);
}

gchar *
lf_ui_magic_effect_text(
	LfUiWindows            *w,
	LfEffect               *effect,
	const LfEffectSettings *settings,
	gboolean                spellmaker
){
	const LfEffectProperties *props;
	g_autofree gchar *record = NULL;
	gint id;

	g_return_val_if_fail(LF_IS_EFFECT(effect), NULL);

	if (settings == NULL)
		settings = lf_effect_get_settings(effect);
	props = lf_effect_get_properties(effect);
	id = spellmaker ? props->spellmaker_text : props->spellbook_text;
	record = id != LF_EFFECT_TEXT_NONE ? lf_ui_magic_text_record(w, id, NULL) : NULL;
	if (record == NULL)
		return effect_summary(effect, settings);
	return lf_ui_magic_expand_effect_macros(record, settings);
}

/* ------------------------------------------------------------------ */
/* items                                                               */
/* ------------------------------------------------------------------ */

static const LfItemTemplate *
item_template(LfItem *item)
{
	LfItemTemplateTable *templates;

	templates = lf_item_get_templates(item);
	if (templates == NULL)
		return NULL;
	return lf_item_template_table_get_template(templates, lf_item_get_template_index(item));
}

/* ItemHelper.GetItemImage: the inventory texture, else the world one */
gchar *
lf_ui_magic_item_icon_source(LfItem *item)
{
	const LfItemTemplate *template;
	gint archive;
	gint record;

	archive = 0;
	record = 0;
	lf_item_get_inventory_texture(item, &archive, &record);
	if (archive == 0 && record == 0) {
		template = item_template(item);
		if (template != NULL) {
			archive = template->world_texture_archive;
			record = template->world_texture_record;
		}
	}
	return g_strdup_printf("texture:%d/%d/0", archive, record);
}

gboolean
lf_ui_magic_item_is_ingredient(LfItem *item)
{
	const LfItemTemplate *template;

	template = item_template(item);
	return template != NULL && template->is_ingredient;
}

gboolean
lf_ui_magic_item_is_recipe(LfItem *item)
{
	return lf_item_get_group(item) == LF_ITEM_GROUP_MISC_ITEMS &&
	       lf_item_get_template_index(item) == LF_UI_MAGIC_TEMPLATE_POTION_RECIPE &&
	       lf_item_get_potion_recipe(item) != 0;
}

gboolean
lf_ui_magic_item_is_potion(LfItem *item)
{
	return lf_item_get_potion_recipe(item) != 0 && !lf_ui_magic_item_is_recipe(item);
}

/* the icon size inside a list slot (ItemListScroller's scale to fit) */
gchar *
lf_ui_magic_item_icon_fit(
	LfUiWindows *w,
	LfItem      *item,
	gfloat       max_w,
	gfloat       max_h,
	gfloat      *out_w,
	gfloat      *out_h
){
	gchar *source;
	gint archive;
	gint record;
	guint width;
	guint height;
	gfloat scale;

	source = lf_ui_magic_item_icon_source(item);
	archive = 0;
	record = 0;
	width = 0;
	height = 0;
	if (sscanf(source, "texture:%d/%d/", &archive, &record) != 2 ||
	    !lf_ui_win_texture_offset(w, archive, record, NULL, NULL, &width, &height) ||
	    width == 0 || height == 0) {
		if (!lf_ui_win_image_size(w, source, &width, &height) || width == 0 || height == 0) {
			width = (guint)max_w;
			height = (guint)max_h;
		}
	}
	scale = MIN(1.0f, MIN(max_w / (gfloat)width, max_h / (gfloat)height));
	*out_w = floorf((gfloat)width * scale + 0.5f);
	*out_h = floorf((gfloat)height * scale + 0.5f);
	return source;
}

/* the recipe's text key in title case */
gchar *
lf_ui_magic_recipe_name(
	LfEffectRegistry *registry,
	gint              recipe_key
){
	const LfPotionRecipe *recipe;
	gchar *name;
	gboolean word_start;
	gchar *p;

	if (registry == NULL || recipe_key == 0)
		return NULL;
	recipe = lf_effect_registry_get_recipe(registry, recipe_key);
	if (recipe == NULL)
		return NULL;
	name = g_strdup(recipe->name != NULL ? recipe->name : "Unknown powers");
	word_start = TRUE;
	for (p = name; *p != '\0'; p++) {
		if (*p == '_' || *p == '-')
			*p = ' ';
		if (*p == ' ') {
			word_start = TRUE;
			continue;
		}
		if (word_start)
			*p = g_ascii_toupper(*p);
		word_start = FALSE;
	}
	return name;
}

gchar *
lf_ui_magic_sentence(const gchar *message)
{
	GString *text;

	text = g_string_new(message != NULL ? message : "");
	if (text->len > 0)
		text->str[0] = g_ascii_toupper(text->str[0]);
	if (text->len > 0 && text->str[text->len - 1] != '.' && text->str[text->len - 1] != '!' &&
	    text->str[text->len - 1] != '?')
		g_string_append_c(text, '.');
	return g_string_free(text, FALSE);
}

/* ------------------------------------------------------------------ */
/* small frame helpers                                                 */
/* ------------------------------------------------------------------ */

LfUiFrame *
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
){
	LfUiFrame *button;

	if (parent == NULL)
		return NULL;
	button = lf_ui_win_make(w, "Button", name, parent, error);
	if (button == NULL)
		return NULL;
	lf_ui_win_place(button, x, y, width, height);
	lf_ui_win_on_click(button, w, action, id);
	return button;
}

LfUiFrame *
lf_ui_magic_label(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	LfUiJustify   justify,
	GError      **error
){
	LfUiFrame *label;

	if (parent == NULL)
		return NULL;
	label = lf_ui_win_make(w, "FontString", name, parent, error);
	if (label == NULL)
		return NULL;
	lf_ui_frame_set_point(label,
	                      justify == LF_UI_JUSTIFY_CENTER ? LF_UI_POINT_TOP : LF_UI_POINT_TOP_LEFT,
	                      NULL, LF_UI_POINT_TOP_LEFT, x, y);
	lf_ui_font_string_set_justify(LF_UI_FONT_STRING(label), justify);
	return label;
}

LfUiFrame *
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
){
	LfUiFrame *texture;

	if (parent == NULL)
		return NULL;
	texture = lf_ui_win_make(w, "Texture", name, parent, error);
	if (texture == NULL)
		return NULL;
	lf_ui_win_place(texture, x, y, width, height);
	if (source != NULL)
		lf_ui_texture_set_source(LF_UI_TEXTURE(texture), source);
	return texture;
}

void
lf_ui_magic_fit_art(
	LfUiWindows *w,
	const gchar *name,
	const gchar *source
){
	LfUiFrame *frame;
	guint width;
	guint height;

	frame = lf_ui_win_get(w, name, LF_TYPE_UI_TEXTURE);
	if (frame != NULL && lf_ui_win_image_size(w, source, &width, &height) && width > 0 &&
	    height > 0)
		lf_ui_frame_set_size(frame, (gfloat)width, (gfloat)height);
}

/* colours a button's label: normal, selected or dimmed */
static void
color_button(
	LfUiFrame *button,
	gboolean   selected,
	gboolean   dimmed
){
	LfUiFontString *label;
	gfloat r;
	gfloat g;
	gfloat b;

	label = lf_ui_button_get_font_string(LF_UI_BUTTON(button));
	if (label == NULL)
		return;
	r = selected ? LF_UI_MAGIC_SELECTED_R : LF_UI_MAGIC_TEXT_R;
	g = selected ? LF_UI_MAGIC_SELECTED_G : LF_UI_MAGIC_TEXT_G;
	b = selected ? LF_UI_MAGIC_SELECTED_B : LF_UI_MAGIC_TEXT_B;
	if (dimmed) {
		/* Color.Lerp(colour, Color.grey, 0.75) */
		r += (0.5f - r) * LF_UI_MAGIC_DESATURATION;
		g += (0.5f - g) * LF_UI_MAGIC_DESATURATION;
		b += (0.5f - b) * LF_UI_MAGIC_DESATURATION;
	}
	lf_ui_font_string_set_color(label, r, g, b, 1.0f);
}

/* a Button's label anchored left (lists) or centred */
static void
place_button_label(
	LfUiFrame *button,
	gboolean   centred
){
	LfUiFontString *label;

	label = lf_ui_button_get_font_string(LF_UI_BUTTON(button));
	if (label == NULL)
		return;
	lf_ui_frame_clear_all_points(LF_UI_FRAME(label));
	if (centred) {
		lf_ui_frame_set_point(LF_UI_FRAME(label), LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER,
		                      0.0f, 0.0f);
		lf_ui_font_string_set_justify(label, LF_UI_JUSTIFY_CENTER);
	} else {
		lf_ui_frame_set_point(LF_UI_FRAME(label), LF_UI_POINT_LEFT, NULL, LF_UI_POINT_LEFT,
		                      1.0f, 0.0f);
		lf_ui_font_string_set_justify(label, LF_UI_JUSTIFY_LEFT);
	}
}

void
lf_ui_magic_set_button_text(
	LfUiWindows *w,
	const gchar *name,
	const gchar *text
){
	LfUiFrame *button;

	button = lf_ui_win_get(w, name, LF_TYPE_UI_BUTTON);
	if (button == NULL)
		return;
	if (g_strcmp0(lf_ui_button_get_text(LF_UI_BUTTON(button)), text) != 0)
		lf_ui_button_set_text(LF_UI_BUTTON(button), text);
	color_button(button, FALSE, FALSE);
}

gchar *
lf_ui_magic_gold_text(LfUiMagicContext *ctx)
{
	if (ctx == NULL || ctx->player == NULL)
		return g_strdup("0");
	return g_strdup_printf("%d", lf_entity_get_gold(LF_ENTITY(ctx->player)));
}

void
lf_ui_magic_post(
	LfUiMagicContext *ctx,
	const gchar      *text
){
	if (ctx == NULL || ctx->effects == NULL || text == NULL)
		return;
	lf_effect_manager_post_message(ctx->effects, text);
}

gboolean
lf_ui_magic_crafting_allowed(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;
	gboolean allowed;

	session = lf_ui_windows_get_session(w);
	if (session == NULL)
		return FALSE;
	allowed = FALSE;
	g_object_get(lf_session_get_config(session), "debug-spellmaker-anywhere", &allowed, NULL);
	return allowed;
}

/* ------------------------------------------------------------------ */
/* a scrolling text list (DFU ListBox)                                 */
/* ------------------------------------------------------------------ */

void
lf_ui_magic_list_init(
	LfUiMagicList *list,
	const gchar   *prefix,
	guint          rows
){
	list->prefix = g_strdup(prefix);
	list->rows = MAX(rows, 1);
	list->scroll = 0;
	list->selected = -1;
	list->labels = g_ptr_array_new_with_free_func(g_free);
	list->dimmed = g_array_new(FALSE, TRUE, sizeof(gboolean));
}

void
lf_ui_magic_list_clear(LfUiMagicList *list)
{
	g_clear_pointer(&list->prefix, g_free);
	g_clear_pointer(&list->labels, g_ptr_array_unref);
	g_clear_pointer(&list->dimmed, g_array_unref);
}

void
lf_ui_magic_list_reset(LfUiMagicList *list)
{
	g_ptr_array_set_size(list->labels, 0);
	g_array_set_size(list->dimmed, 0);
}

void
lf_ui_magic_list_add(
	LfUiMagicList *list,
	const gchar   *label,
	gboolean       dimmed
){
	g_ptr_array_add(list->labels, g_strdup(label != NULL ? label : ""));
	g_array_append_val(list->dimmed, dimmed);
}

guint
lf_ui_magic_list_count(const LfUiMagicList *list)
{
	return list->labels != NULL ? list->labels->len : 0;
}

const gchar *
lf_ui_magic_list_label(
	const LfUiMagicList *list,
	guint                index
){
	if (list->labels == NULL || index >= list->labels->len)
		return NULL;
	return (const gchar *)g_ptr_array_index(list->labels, index);
}

/* keeps scroll and selection inside the list */
static void
list_clamp(LfUiMagicList *list)
{
	guint count;

	count = lf_ui_magic_list_count(list);
	if (list->selected >= (gint)count)
		list->selected = count > 0 ? (gint)count - 1 : -1;
	if (list->scroll + list->rows > count)
		list->scroll = count > list->rows ? count - list->rows : 0;
}

gint
lf_ui_magic_list_row_index(
	const LfUiMagicList *list,
	gint                 row
){
	guint index;

	if (row < 0 || (guint)row >= list->rows)
		return -1;
	index = list->scroll + (guint)row;
	return index < lf_ui_magic_list_count(list) ? (gint)index : -1;
}

/* ListBox.SelectIndex + ScrollToSelected */
void
lf_ui_magic_list_select(
	LfUiMagicList *list,
	gint           index
){
	guint count;

	count = lf_ui_magic_list_count(list);
	if (index < 0 || (guint)index >= count) {
		list->selected = -1;
		list_clamp(list);
		return;
	}
	list->selected = index;
	if ((guint)index < list->scroll)
		list->scroll = (guint)index;
	else if ((guint)index >= list->scroll + list->rows)
		list->scroll = (guint)index - list->rows + 1;
	list_clamp(list);
}

void
lf_ui_magic_list_scroll(
	LfUiMagicList *list,
	gint           delta
){
	gint scroll;

	scroll = (gint)list->scroll + delta;
	list->scroll = (guint)MAX(scroll, 0);
	list_clamp(list);
}

void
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
){
	guint i;

	for (i = 0; i < list->rows; i++) {
		g_autofree gchar *name = NULL;
		LfUiFrame *row;

		name = g_strdup_printf("%s%u", list->prefix, i);
		row = lf_ui_magic_button(w, parent, name, x, y + row_height * (gfloat)i, width,
		                         row_height, action, row_id + (gint)i, error);
		if (row == NULL)
			return;
	}
}

void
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
){
	g_autofree gchar *up = NULL;
	g_autofree gchar *down = NULL;

	up = g_strdup_printf("%sUp", list->prefix);
	down = g_strdup_printf("%sDown", list->prefix);
	lf_ui_magic_button(w, parent, up, x, up_y, width, height, action, up_id, error);
	lf_ui_magic_button(w, parent, down, x, down_y, width, height, action, down_id, error);
}

void
lf_ui_magic_list_show(
	LfUiWindows   *w,
	LfUiMagicList *list
){
	guint i;

	list_clamp(list);
	for (i = 0; i < list->rows; i++) {
		LfUiFrame *row;
		gint index;

		row = lf_ui_win_getf(w, LF_TYPE_UI_BUTTON, "%s%u", list->prefix, i);
		if (row == NULL)
			continue;
		index = lf_ui_magic_list_row_index(list, (gint)i);
		if (index < 0) {
			if (lf_ui_button_get_text(LF_UI_BUTTON(row)) != NULL)
				lf_ui_button_set_text(LF_UI_BUTTON(row), NULL);
			lf_ui_button_set_enabled(LF_UI_BUTTON(row), FALSE);
			continue;
		}
		if (g_strcmp0(lf_ui_button_get_text(LF_UI_BUTTON(row)),
		              lf_ui_magic_list_label(list, (guint)index)) != 0)
			lf_ui_button_set_text(LF_UI_BUTTON(row), lf_ui_magic_list_label(list, (guint)index));
		/* the label exists once the row has text: rows read left aligned */
		place_button_label(row, FALSE);
		lf_ui_button_set_enabled(LF_UI_BUTTON(row), TRUE);
		color_button(row, index == list->selected,
		             g_array_index(list->dimmed, gboolean, (guint)index));
	}
}

/* ------------------------------------------------------------------ */
/* a message box (DaggerfallMessageBox)                                */
/* ------------------------------------------------------------------ */

void
lf_ui_magic_popup_init(
	LfUiMagicPopup *popup,
	const gchar    *prefix
){
	memset(popup, 0, sizeof(*popup));
	popup->prefix = g_strdup(prefix);
	popup->pending = -1;
}

void
lf_ui_magic_popup_clear(LfUiMagicPopup *popup)
{
	g_clear_pointer(&popup->prefix, g_free);
	g_clear_pointer(&popup->text, g_free);
	g_clear_pointer(&popup->yes_label, g_free);
	g_clear_pointer(&popup->no_label, g_free);
}

/* a labelled button of a widget, its label centred */
static LfUiFrame *
text_button(
	LfUiWindows    *w,
	LfUiFrame      *parent,
	const gchar    *name,
	const gchar    *text,
	gfloat          x,
	gfloat          y,
	gfloat          width,
	LfUiWinAction   action,
	gint            id,
	GError        **error
){
	LfUiFrame *button;

	button = lf_ui_magic_button(w, parent, name, x, y, width, POPUP_BUTTON_H, action, id, error);
	if (button == NULL)
		return NULL;
	lf_ui_button_set_text(LF_UI_BUTTON(button), text);
	place_button_label(button, TRUE);
	color_button(button, FALSE, FALSE);
	return button;
}

void
lf_ui_magic_popup_build(
	LfUiWindows     *w,
	LfUiFrame       *panel,
	LfUiMagicPopup  *popup,
	LfUiWinAction    action,
	gint             yes_id,
	gint             no_id,
	gint             cancel_id,
	GError         **error
){
	g_autofree gchar *name = NULL;
	g_autofree gchar *box_name = NULL;
	g_autofree gchar *text_name = NULL;
	g_autofree gchar *yes_name = NULL;
	g_autofree gchar *no_name = NULL;
	LfUiFrame *backdrop;
	LfUiFrame *box;
	LfUiFrame *text;

	if (panel == NULL || (error != NULL && *error != NULL))
		return;
	name = g_strdup_printf("%sPopup", popup->prefix);
	box_name = g_strdup_printf("%sPopupBox", popup->prefix);
	text_name = g_strdup_printf("%sPopupText", popup->prefix);
	yes_name = g_strdup_printf("%sPopupYes", popup->prefix);
	no_name = g_strdup_printf("%sPopupNo", popup->prefix);

	/* the backdrop swallows clicks on the window behind; a click on it
	 * dismisses a message (ClickAnywhereToClose) */
	backdrop = lf_ui_win_make(w, "Button", name, panel, error);
	if (backdrop == NULL)
		return;
	lf_ui_frame_set_all_points(backdrop, NULL);
	lf_ui_frame_set_level(backdrop, lf_ui_frame_get_level(panel) + LF_UI_MAGIC_LEVEL_POPUP);
	lf_ui_win_on_click(backdrop, w, action, cancel_id);
	lf_ui_frame_hide(backdrop);

	box = lf_ui_win_make(w, "Texture", box_name, backdrop, error);
	if (box == NULL)
		return;
	lf_ui_frame_set_point(box, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER, 0.0f, 0.0f);
	lf_ui_frame_set_size(box, POPUP_W, 40.0f);
	lf_ui_texture_set_color(LF_UI_TEXTURE(box), 0.12f, 0.1f, 0.08f, 0.95f);

	text = lf_ui_win_make(w, "FontString", text_name, box, error);
	if (text == NULL)
		return;
	lf_ui_frame_set_point(text, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f, 5.0f);
	lf_ui_font_string_set_justify(LF_UI_FONT_STRING(text), LF_UI_JUSTIFY_CENTER);

	text_button(w, box, yes_name, "Yes", 40.0f, 26.0f, POPUP_BUTTON_W, action, yes_id, error);
	text_button(w, box, no_name, "No", POPUP_W - 40.0f - POPUP_BUTTON_W, 26.0f, POPUP_BUTTON_W,
	            action, no_id, error);
}

void
lf_ui_magic_popup_message(
	LfUiMagicPopup *popup,
	const gchar    *text,
	gint            pending
){
	popup->kind = LF_UI_MAGIC_POPUP_MESSAGE;
	g_free(popup->text);
	popup->text = g_strdup(text);
	popup->pending = pending;
}

void
lf_ui_magic_popup_question(
	LfUiMagicPopup *popup,
	const gchar    *text,
	const gchar    *yes_label,
	const gchar    *no_label,
	gint            pending
){
	popup->kind = LF_UI_MAGIC_POPUP_QUESTION;
	g_free(popup->text);
	popup->text = g_strdup(text);
	g_free(popup->yes_label);
	popup->yes_label = g_strdup(yes_label != NULL ? yes_label : "Yes");
	g_free(popup->no_label);
	popup->no_label = g_strdup(no_label != NULL ? no_label : "No");
	popup->pending = pending;
}

void
lf_ui_magic_popup_close(LfUiMagicPopup *popup)
{
	popup->kind = LF_UI_MAGIC_POPUP_NONE;
	g_clear_pointer(&popup->text, g_free);
	popup->pending = -1;
}

gboolean
lf_ui_magic_popup_is_open(const LfUiMagicPopup *popup)
{
	return popup->kind != LF_UI_MAGIC_POPUP_NONE;
}

void
lf_ui_magic_popup_show(
	LfUiWindows    *w,
	LfUiMagicPopup *popup
){
	g_autofree gchar *name = NULL;
	g_autofree gchar *box_name = NULL;
	g_autofree gchar *text_name = NULL;
	g_autofree gchar *yes_name = NULL;
	g_autofree gchar *no_name = NULL;
	g_autofree gchar *wrapped = NULL;
	LfUiFrame *box;
	gboolean question;
	guint lines;
	gfloat height;
	const gchar *p;

	name = g_strdup_printf("%sPopup", popup->prefix);
	box_name = g_strdup_printf("%sPopupBox", popup->prefix);
	text_name = g_strdup_printf("%sPopupText", popup->prefix);
	yes_name = g_strdup_printf("%sPopupYes", popup->prefix);
	no_name = g_strdup_printf("%sPopupNo", popup->prefix);
	if (popup->kind == LF_UI_MAGIC_POPUP_NONE) {
		lf_ui_win_set_shown(w, name, FALSE);
		return;
	}
	question = popup->kind == LF_UI_MAGIC_POPUP_QUESTION;
	wrapped = lf_ui_win_wrap(w, popup->text != NULL ? popup->text : "", POPUP_TEXT_W);
	lf_ui_win_set_text(w, text_name, wrapped);

	/* the box grows with the text, plus the button row of a question */
	lines = 1;
	for (p = wrapped; p != NULL && *p != '\0'; p++)
		if (*p == '\n')
			lines++;
	height = 10.0f + POPUP_LINE_H * (gfloat)lines + (question ? POPUP_BUTTON_H + 6.0f : 0.0f);
	box = lf_ui_win_get(w, box_name, LF_TYPE_UI_TEXTURE);
	if (box != NULL)
		lf_ui_frame_set_size(box, POPUP_W, height);
	if (question) {
		LfUiFrame *button;

		button = lf_ui_win_get(w, yes_name, LF_TYPE_UI_BUTTON);
		if (button != NULL)
			lf_ui_win_place(button, 40.0f, height - POPUP_BUTTON_H - 4.0f, POPUP_BUTTON_W,
			                POPUP_BUTTON_H);
		button = lf_ui_win_get(w, no_name, LF_TYPE_UI_BUTTON);
		if (button != NULL)
			lf_ui_win_place(button, POPUP_W - 40.0f - POPUP_BUTTON_W,
			                height - POPUP_BUTTON_H - 4.0f, POPUP_BUTTON_W, POPUP_BUTTON_H);
		lf_ui_magic_set_button_text(w, yes_name, popup->yes_label);
		lf_ui_magic_set_button_text(w, no_name, popup->no_label);
	}
	lf_ui_win_set_shown(w, yes_name, question);
	lf_ui_win_set_shown(w, no_name, question);

	/* a question's box takes its own clicks; a message closes on any */
	if (box != NULL)
		lf_ui_frame_set_mouse_enabled(box, question);
	lf_ui_win_set_shown(w, name, TRUE);
}

/* ------------------------------------------------------------------ */
/* a text prompt (DaggerfallInputMessageBox)                           */
/* ------------------------------------------------------------------ */

void
lf_ui_magic_prompt_init(
	LfUiMagicPrompt *prompt,
	const gchar     *prefix,
	guint            max_chars
){
	memset(prompt, 0, sizeof(*prompt));
	prompt->prefix = g_strdup(prefix);
	prompt->typed = g_string_new(NULL);
	prompt->max_chars = max_chars > 0 ? max_chars : 31;
}

void
lf_ui_magic_prompt_clear(LfUiMagicPrompt *prompt)
{
	g_clear_pointer(&prompt->prefix, g_free);
	g_clear_pointer(&prompt->label, g_free);
	if (prompt->typed != NULL) {
		/* a password typed into a secret prompt does not linger */
		if (prompt->secret && prompt->typed->len > 0)
			memset(prompt->typed->str, 0, prompt->typed->len);
		g_string_free(prompt->typed, TRUE);
	}
	prompt->typed = NULL;
}

/* the closure of the prompt field's OnKeyDown */
typedef struct {
	LfUiWindows           *w;
	LfUiMagicPromptGetter  getter;
	LfUiWinAction          action;
	gint                   ok_id;
	gint                   cancel_id;
} PromptKeys;

static void
prompt_keys_free(gpointer data)
{
	PromptKeys *keys;

	keys = (PromptKeys *)data;
	lf_ui_windows_state_unref(keys->w);
	g_free(keys);
}

/*
 * prompt_on_key:
 * Typing into the prompt: the game hands typed characters over as key
 * names of one character (case kept), plus Backspace, Enter and Escape.
 */
static void
prompt_on_key(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	PromptKeys *keys;
	LfUiWindows *w;
	LfUiMagicPrompt *prompt;
	const gchar *key;

	(void)frame;
	(void)slot;
	keys = (PromptKeys *)user_data;
	w = lf_ui_windows_state_ref(keys->w);
	prompt = keys->getter(w);
	key = args != NULL ? lf_hook_event_get_string(args, "key") : NULL;
	if (prompt == NULL || !prompt->open || key == NULL) {
		lf_ui_windows_state_unref(w);
		return;
	}
	if (g_ascii_strcasecmp(key, "Enter") == 0 || g_ascii_strcasecmp(key, "Return") == 0) {
		keys->action(w, keys->ok_id, NULL);
	} else if (g_ascii_strcasecmp(key, "Escape") == 0) {
		keys->action(w, keys->cancel_id, NULL);
	} else if (g_ascii_strcasecmp(key, "Backspace") == 0) {
		if (prompt->typed->len > 0) {
			const gchar *last;

			last = g_utf8_find_prev_char(prompt->typed->str,
			                             prompt->typed->str + prompt->typed->len);
			g_string_truncate(prompt->typed, last != NULL ? (gsize)(last - prompt->typed->str) : 0);
		}
		lf_ui_magic_prompt_show(w, prompt);
	} else {
		gunichar c;

		c = 0;
		if (g_ascii_strcasecmp(key, "Space") == 0)
			c = ' ';
		else if (g_utf8_validate(key, -1, NULL) && g_utf8_strlen(key, -1) == 1)
			c = g_utf8_get_char(key);
		if (c != 0 && g_unichar_isprint(c) &&
		    (guint)g_utf8_strlen(prompt->typed->str, -1) < prompt->max_chars)
			g_string_append_unichar(prompt->typed, c);
		lf_ui_magic_prompt_show(w, prompt);
	}
	lf_ui_windows_state_unref(w);
}

void
lf_ui_magic_prompt_build(
	LfUiWindows            *w,
	LfUiFrame              *panel,
	LfUiMagicPrompt        *prompt,
	LfUiMagicPromptGetter   getter,
	LfUiWinAction           action,
	gint                    ok_id,
	gint                    cancel_id,
	GError                **error
){
	g_autofree gchar *name = NULL;
	g_autofree gchar *box_name = NULL;
	g_autofree gchar *label_name = NULL;
	g_autofree gchar *field_name = NULL;
	g_autofree gchar *field_bg_name = NULL;
	g_autofree gchar *text_name = NULL;
	g_autofree gchar *ok_name = NULL;
	g_autofree gchar *cancel_name = NULL;
	LfUiFrame *backdrop;
	LfUiFrame *box;
	LfUiFrame *field;
	LfUiFrame *child;
	PromptKeys *keys;

	if (panel == NULL || (error != NULL && *error != NULL))
		return;
	name = g_strdup_printf("%sPrompt", prompt->prefix);
	box_name = g_strdup_printf("%sPromptBox", prompt->prefix);
	label_name = g_strdup_printf("%sPromptLabel", prompt->prefix);
	field_name = g_strdup_printf("%sPromptField", prompt->prefix);
	field_bg_name = g_strdup_printf("%sPromptFieldBackground", prompt->prefix);
	text_name = g_strdup_printf("%sPromptText", prompt->prefix);
	ok_name = g_strdup_printf("%sPromptOk", prompt->prefix);
	cancel_name = g_strdup_printf("%sPromptCancel", prompt->prefix);

	/* a modal backdrop: the window behind takes no clicks */
	backdrop = lf_ui_win_make(w, "Frame", name, panel, error);
	if (backdrop == NULL)
		return;
	lf_ui_frame_set_all_points(backdrop, NULL);
	lf_ui_frame_set_level(backdrop, lf_ui_frame_get_level(panel) + LF_UI_MAGIC_LEVEL_POPUP);
	lf_ui_frame_set_mouse_enabled(backdrop, TRUE);
	lf_ui_frame_hide(backdrop);

	box = lf_ui_win_make(w, "Texture", box_name, backdrop, error);
	if (box == NULL)
		return;
	lf_ui_frame_set_point(box, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER, 0.0f, 0.0f);
	lf_ui_frame_set_size(box, PROMPT_W, PROMPT_H);
	lf_ui_texture_set_color(LF_UI_TEXTURE(box), 0.15f, 0.15f, 0.2f, 0.95f);
	lf_ui_frame_set_mouse_enabled(box, TRUE);

	lf_ui_magic_label(w, box, label_name, 6.0f, 4.0f, LF_UI_JUSTIFY_LEFT, error);

	field = lf_ui_win_make(w, "Frame", field_name, box, error);
	if (field == NULL)
		return;
	lf_ui_win_place(field, 6.0f, 15.0f, PROMPT_W - 12.0f, 10.0f);
	lf_ui_frame_set_keyboard_enabled(field, TRUE);
	lf_ui_frame_set_mouse_enabled(field, TRUE);
	keys = g_new0(PromptKeys, 1);
	keys->w = lf_ui_windows_state_ref(w);
	keys->getter = getter;
	keys->action = action;
	keys->ok_id = ok_id;
	keys->cancel_id = cancel_id;
	lf_ui_frame_set_script(field, LF_UI_SCRIPT_ON_KEY_DOWN, prompt_on_key, keys, prompt_keys_free);

	child = lf_ui_win_make(w, "Texture", field_bg_name, field, error);
	if (child != NULL) {
		lf_ui_frame_set_all_points(child, NULL);
		lf_ui_texture_set_color(LF_UI_TEXTURE(child), 0.35f, 0.35f, 0.35f, 1.0f);
	}
	child = lf_ui_win_make(w, "FontString", text_name, field, error);
	if (child != NULL)
		lf_ui_frame_set_point(child, LF_UI_POINT_LEFT, NULL, LF_UI_POINT_LEFT, 2.0f, 0.0f);

	text_button(w, box, ok_name, "OK", 40.0f, 30.0f, 50.0f, action, ok_id, error);
	text_button(w, box, cancel_name, "Cancel", PROMPT_W - 90.0f, 30.0f, 50.0f, action, cancel_id,
	            error);
}

void
lf_ui_magic_prompt_open(
	LfUiWindows     *w,
	LfUiMagicPrompt *prompt,
	const gchar     *label,
	const gchar     *text
){
	g_autofree gchar *field_name = NULL;
	LfUiFrame *field;

	prompt->open = TRUE;
	g_free(prompt->label);
	prompt->label = g_strdup(label);
	g_string_assign(prompt->typed, text != NULL ? text : "");
	lf_ui_magic_prompt_show(w, prompt);

	/* the field takes the keys at once */
	field_name = g_strdup_printf("%sPromptField", prompt->prefix);
	field = lf_ui_manager_get_frame(w->ui, field_name);
	if (field != NULL)
		lf_ui_manager_set_focus(w->ui, field);
}

void
lf_ui_magic_prompt_close(
	LfUiWindows     *w,
	LfUiMagicPrompt *prompt
){
	g_autofree gchar *field_name = NULL;
	LfUiFrame *field;

	prompt->open = FALSE;
	field_name = g_strdup_printf("%sPromptField", prompt->prefix);
	field = lf_ui_manager_get_frame(w->ui, field_name);

	/* the game's keys (the spellbook toggle) work again */
	if (field != NULL && lf_ui_manager_get_focus(w->ui) == field)
		lf_ui_manager_set_focus(w->ui, NULL);
	lf_ui_magic_prompt_show(w, prompt);
}

const gchar *
lf_ui_magic_prompt_text(LfUiMagicPrompt *prompt)
{
	g_strstrip(prompt->typed->str);
	prompt->typed->len = strlen(prompt->typed->str);
	return prompt->typed->str;
}

void
lf_ui_magic_prompt_show(
	LfUiWindows     *w,
	LfUiMagicPrompt *prompt
){
	g_autofree gchar *name = NULL;
	g_autofree gchar *label_name = NULL;
	g_autofree gchar *text_name = NULL;
	g_autofree gchar *typed = NULL;

	name = g_strdup_printf("%sPrompt", prompt->prefix);
	lf_ui_win_set_shown(w, name, prompt->open);
	if (!prompt->open)
		return;
	label_name = g_strdup_printf("%sPromptLabel", prompt->prefix);
	text_name = g_strdup_printf("%sPromptText", prompt->prefix);
	if (prompt->secret) {
		g_autofree gchar *stars = NULL;

		stars = g_strnfill((gsize)g_utf8_strlen(prompt->typed->str, -1), '*');
		typed = g_strdup_printf("%s_", stars);
	} else {
		typed = g_strdup_printf("%s_", prompt->typed->str);
	}
	lf_ui_win_set_text(w, label_name, prompt->label);
	lf_ui_win_set_text(w, text_name, typed);
}

/* ------------------------------------------------------------------ */
/* a list picker (DaggerfallListPickerWindow)                          */
/* ------------------------------------------------------------------ */

void
lf_ui_magic_picker_init(
	LfUiMagicPicker *picker,
	const gchar     *prefix
){
	g_autofree gchar *rows = NULL;

	memset(picker, 0, sizeof(*picker));
	picker->prefix = g_strdup(prefix);
	picker->purpose = -1;
	rows = g_strdup_printf("%sRow", prefix);
	lf_ui_magic_list_init(&picker->list, rows, LF_UI_MAGIC_PICKER_ROWS);
}

void
lf_ui_magic_picker_clear(LfUiMagicPicker *picker)
{
	g_clear_pointer(&picker->prefix, g_free);
	g_clear_pointer(&picker->title, g_free);
	lf_ui_magic_list_clear(&picker->list);
}

/*
 * lf_ui_magic_picker_build:
 * The picker panel centred in the window (PICK00I0.IMG, its native
 * size), the list at (26, 27) 138 x 72, the arrows at (179, 10) and
 * (179, 108).
 */
void
lf_ui_magic_picker_build(
	LfUiWindows      *w,
	LfUiFrame        *panel,
	LfUiMagicPicker  *picker,
	LfUiWinAction     action,
	gint              row_id,
	gint              cancel_id,
	gint              up_id,
	GError          **error
){
	g_autofree gchar *box_name = NULL;
	g_autofree gchar *title_name = NULL;
	g_autofree gchar *source = NULL;
	LfUiFrame *backdrop;
	LfUiFrame *box;

	if (panel == NULL || (error != NULL && *error != NULL))
		return;
	box_name = g_strdup_printf("%sBox", picker->prefix);
	title_name = g_strdup_printf("%sTitle", picker->prefix);
	source = g_strdup_printf("classic:%s", LF_UI_MAGIC_PICKER_FILE);

	backdrop = lf_ui_win_make(w, "Button", picker->prefix, panel, error);
	if (backdrop == NULL)
		return;
	lf_ui_frame_set_all_points(backdrop, NULL);
	lf_ui_frame_set_level(backdrop, lf_ui_frame_get_level(panel) + LF_UI_MAGIC_LEVEL_OVERLAY);
	lf_ui_win_on_click(backdrop, w, action, cancel_id);
	lf_ui_frame_hide(backdrop);

	box = lf_ui_win_make(w, "Texture", box_name, backdrop, error);
	if (box == NULL)
		return;
	lf_ui_frame_set_point(box, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER, 0.0f, 0.0f);
	lf_ui_frame_set_size(box, LF_UI_MAGIC_PICKER_W, LF_UI_MAGIC_PICKER_H);
	lf_ui_texture_set_source(LF_UI_TEXTURE(box), source);
	lf_ui_frame_set_mouse_enabled(box, TRUE);

	lf_ui_magic_label(w, box, title_name, 26.0f, 14.0f, LF_UI_JUSTIFY_LEFT, error);
	lf_ui_magic_list_build(w, box, &picker->list, 26.0f, 27.0f, 138.0f, 8.0f, action, row_id,
	                       error);
	lf_ui_magic_list_build_arrows(w, box, &picker->list, 179.0f, 10.0f, 108.0f, 9.0f, 9.0f,
	                              action, up_id, up_id + 1, error);
}

void
lf_ui_magic_picker_open(
	LfUiMagicPicker *picker,
	gint             purpose,
	const gchar     *title
){
	picker->open = TRUE;
	picker->purpose = purpose;
	g_free(picker->title);
	picker->title = g_strdup(title);
	lf_ui_magic_list_reset(&picker->list);
	picker->list.scroll = 0;
	picker->list.selected = -1;
}

void
lf_ui_magic_picker_close(LfUiMagicPicker *picker)
{
	picker->open = FALSE;
	picker->purpose = -1;
}

void
lf_ui_magic_picker_show(
	LfUiWindows     *w,
	LfUiMagicPicker *picker
){
	g_autofree gchar *box_name = NULL;
	g_autofree gchar *title_name = NULL;
	g_autofree gchar *source = NULL;

	lf_ui_win_set_shown(w, picker->prefix, picker->open);
	if (!picker->open)
		return;
	box_name = g_strdup_printf("%sBox", picker->prefix);
	title_name = g_strdup_printf("%sTitle", picker->prefix);
	source = g_strdup_printf("classic:%s", LF_UI_MAGIC_PICKER_FILE);
	lf_ui_magic_fit_art(w, box_name, source);
	lf_ui_win_set_text(w, title_name, picker->title);
	lf_ui_magic_list_show(w, &picker->list);
}

/* ------------------------------------------------------------------ */
/* the spell icon picker (SpellIconPickerWindow)                       */
/* ------------------------------------------------------------------ */

void
lf_ui_magic_icon_picker_build(
	LfUiWindows    *w,
	LfUiFrame      *panel,
	const gchar    *prefix,
	LfUiWinAction   action,
	gint            icon_id,
	gint            cancel_id,
	GError        **error
){
	g_autofree gchar *name = NULL;
	g_autofree gchar *box_name = NULL;
	LfUiFrame *backdrop;
	LfUiFrame *box;
	gint i;

	if (panel == NULL || (error != NULL && *error != NULL))
		return;
	name = g_strdup_printf("%sIcons", prefix);
	box_name = g_strdup_printf("%sIconsBox", prefix);

	backdrop = lf_ui_win_make(w, "Button", name, panel, error);
	if (backdrop == NULL)
		return;
	lf_ui_frame_set_all_points(backdrop, NULL);
	lf_ui_frame_set_level(backdrop, lf_ui_frame_get_level(panel) + LF_UI_MAGIC_LEVEL_OVERLAY);
	lf_ui_win_on_click(backdrop, w, action, cancel_id);
	lf_ui_frame_hide(backdrop);

	box = lf_ui_win_make(w, "Texture", box_name, backdrop, error);
	if (box == NULL)
		return;
	lf_ui_frame_set_point(box, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER, 0.0f, 0.0f);
	lf_ui_frame_set_size(box, ICON_PICKER_W, ICON_PICKER_H);
	lf_ui_texture_set_color(LF_UI_TEXTURE(box), 0.05f, 0.05f, 0.08f, 0.95f);
	lf_ui_frame_set_mouse_enabled(box, TRUE);

	/* every classic icon, 12 per row, 22 units apart */
	for (i = 0; i < LF_UI_MAGIC_ICON_COUNT; i++) {
		g_autofree gchar *icon_name = NULL;
		g_autofree gchar *art_name = NULL;
		LfUiFrame *button;
		LfUiFrame *art;
		gfloat x;
		gfloat y;

		icon_name = g_strdup_printf("%sIcon%d", prefix, i);
		art_name = g_strdup_printf("%sIcon%dArt", prefix, i);
		x = 6.0f + ICON_PICKER_SPACING * (gfloat)(i % LF_UI_MAGIC_ICON_PICKER_COLUMNS);
		y = 6.0f + ICON_PICKER_SPACING * (gfloat)(i / LF_UI_MAGIC_ICON_PICKER_COLUMNS);
		button = lf_ui_magic_button(w, box, icon_name, x, y, (gfloat)LF_UI_MAGIC_ICON_SIZE,
		                            (gfloat)LF_UI_MAGIC_ICON_SIZE, action, icon_id + i, error);
		art = lf_ui_win_make(w, "Texture", art_name, button, error);
		if (art == NULL)
			return;
		lf_ui_frame_set_all_points(art, NULL);
	}
}

void
lf_ui_magic_icon_picker_show(
	LfUiWindows *w,
	const gchar *prefix,
	gboolean     open
){
	g_autofree gchar *name = NULL;
	gint count;
	gint i;

	name = g_strdup_printf("%sIcons", prefix);
	lf_ui_win_set_shown(w, name, open);
	if (!open)
		return;
	count = lf_ui_magic_icon_count(w);
	for (i = 0; i < LF_UI_MAGIC_ICON_COUNT; i++) {
		g_autofree gchar *icon_name = NULL;
		g_autofree gchar *art_name = NULL;
		g_autofree gchar *source = NULL;

		icon_name = g_strdup_printf("%sIcon%d", prefix, i);
		art_name = g_strdup_printf("%sIcon%dArt", prefix, i);
		lf_ui_win_set_shown(w, icon_name, i < count);
		if (i >= count)
			continue;
		source = lf_ui_magic_icon_source(w, i);
		lf_ui_win_set_source(w, art_name, source);
	}
}
