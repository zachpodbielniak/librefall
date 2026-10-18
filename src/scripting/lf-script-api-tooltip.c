/*
 * lf-script-api-tooltip.c - lf.tooltip.*: item tooltip lines and sections
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M21 unit U21.3, the WoW
 * GameTooltip hooks for mods: docs/mods/tooltips.org).  The line
 * functions edit the tooltip being built, so they work inside a handler
 * of the "item-tooltip" hook (lf.on("item-tooltip", "fn")) and fail
 * with LF_ERROR_UNSUPPORTED anywhere else.  Indexes are 1-based; a
 * "target" is a line id (string: the first line with it) or an index.
 * Colours are "#RRGGBB", "#RRGGBBAA" or a name: white, grey, green, red,
 * yellow, gold, blue, purple, orange, poor, common, uncommon, rare,
 * epic, legendary, artifact (the item tier colours).
 *
 * The item:
 *   item() -> int                  the uid of the item described
 *   source() -> string             inventory, paper-doll, loot, shop-buy,
 *                                  shop-sell, bank, action-bar, link, other
 *   is_comparison() -> bool        this is the equipped item shown beside
 *                                  the hovered one
 * Lines:
 *   count() -> int
 *   add_line(text[, color[, id]]) -> int
 *   add_double_line(left, right[, left_color[, right_color[, id]]]) -> int
 *   add_wrapped_line(text[, color[, id]]) -> int
 *   add_separator([id]) -> int, add_spacer([id]) -> int
 *   insert_before(target, text[, color[, id]]) -> int,
 *   insert_after(target, text[, color[, id]]) -> int
 *   insert_double_before(target, left, right[, lc[, rc[, id]]]) -> int,
 *   insert_double_after(target, left, right[, lc[, rc[, id]]]) -> int
 *   find(id) -> int                the first line's index, 0 for none
 *   line_left(i) -> string | nil, line_right(i) -> string | nil,
 *   line_id(i) -> string | nil
 *   replace(target, text[, color[, right[, right_color]]]) -> bool
 *   set_color(target, color[, right_color]) -> bool
 *   remove(target) -> int          lines removed (an id removes all)
 * Sections (any time once a session exists, or inside the hook):
 *   sections() -> string           the section ids in build order, comma separated
 *   hide_section(id) -> bool, show_section(id) -> bool,
 *   section_hidden(id) -> bool
 *   set_section_priority(id, n) -> bool
 *   reset_sections() -> nil
 * The compare modifier:
 *   compare_held([held]) -> bool   whether any source holds the comparison;
 *                                  with an argument, holds it for scripts
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

#include <string.h>

/* the service: the one building a tooltip now, else the session's */
static LfItemTooltips *
require_service(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfItemTooltips *service;
	LfSession *session;

	service = lf_item_tooltips_get_current();
	if (service != NULL)
		return service;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	service = lf_item_tooltips_get_for_session(session);
	if (service == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "%s: the session has no item tooltips", name);
	return service;
}

/* the tooltip being built, or LF_ERROR_UNSUPPORTED outside the hook */
static LrgTooltip *
require_tooltip(
	const gchar  *name,
	GError      **error
){
	LfItemTooltips *service;
	LrgTooltip *tooltip;

	service = lf_item_tooltips_get_current();
	tooltip = service != NULL ? lf_item_tooltips_get_building(service) : NULL;
	if (tooltip == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "%s works inside an item-tooltip handler: no tooltip is being built", name);
	return tooltip;
}

/* an argument a script left out in the middle of a call: nil (no value, a NULL pointer or object or string) */
static gboolean
is_nil(const GValue *value)
{
	if (value == NULL || !G_IS_VALUE(value) || G_VALUE_TYPE(value) == G_TYPE_INVALID ||
	    G_VALUE_TYPE(value) == G_TYPE_NONE)
		return TRUE;
	if (G_VALUE_HOLDS_STRING(value))
		return g_value_get_string(value) == NULL;
	if (G_VALUE_HOLDS_POINTER(value))
		return g_value_get_pointer(value) == NULL;
	if (G_VALUE_HOLDS_OBJECT(value))
		return g_value_get_object(value) == NULL;
	return FALSE;
}

/* a colour argument: "#rrggbb[aa]", a name, or the default when absent or nil */
static gboolean
color_arg(
	const gchar   *name,
	guint          n_args,
	const GValue  *args,
	guint          index,
	guint32        fallback,
	guint32       *out,
	GError       **error
){
	static const struct {
		const gchar *name;
		guint32      color;
	} names[] = {
		{ "white", LF_TOOLTIP_COLOR_WHITE }, { "grey", LF_TOOLTIP_COLOR_GREY },
		{ "gray", LF_TOOLTIP_COLOR_GREY }, { "green", LF_TOOLTIP_COLOR_GREEN },
		{ "red", LF_TOOLTIP_COLOR_RED }, { "yellow", LF_TOOLTIP_COLOR_YELLOW },
		{ "gold", LF_TOOLTIP_COLOR_GOLD }, { "blue", 0x0070DDFFu },
		{ "purple", 0xA335EEFFu }, { "orange", 0xFF8000FFu },
		{ "poor", 0x9D9D9DFFu }, { "common", 0xFFFFFFFFu }, { "uncommon", 0x1EFF00FFu },
		{ "rare", 0x0070DDFFu }, { "epic", 0xA335EEFFu }, { "legendary", 0xFF8000FFu },
		{ "artifact", 0xE6CC80FFu }
	};
	const gchar *text;
	guint i;

	*out = fallback;
	if (index >= n_args || is_nil(&args[index]))
		return TRUE;
	text = lf_script_value_get_string(&args[index]);
	if (text == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "%s: argument %u (colour) must be a string such as \"#1eff00\" or \"green\"",
		            name, index + 1);
		return FALSE;
	}
	for (i = 0; i < G_N_ELEMENTS(names); i++)
		if (g_ascii_strcasecmp(text, names[i].name) == 0) {
			*out = names[i].color;
			return TRUE;
		}
	if (!lrg_tooltip_color_parse(text, out)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "%s: '%s' is not a colour (use \"#RRGGBB\", \"#RRGGBBAA\" or a name)", name, text);
		return FALSE;
	}
	return TRUE;
}

/* an optional id argument ("" or absent: none) */
static const gchar *
id_arg(
	const gchar   *name,
	guint          n_args,
	const GValue  *args,
	guint          index,
	GError       **error
){
	const gchar *id;

	if (index >= n_args || is_nil(&args[index]))
		return "";
	id = lf_script_value_get_string(&args[index]);
	if (id == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s: argument %u (id) must be a string",
		            name, index + 1);
	return id;
}

/* a target: a line id or a 1-based index, as a 0-based index; FALSE with an error */
static gboolean
target_arg(
	LrgTooltip    *tooltip,
	const gchar   *name,
	const GValue  *args,
	guint          index,
	guint         *out,
	GError       **error
){
	const gchar *id;
	gint64 number;

	id = lf_script_value_get_string(&args[index]);
	if (id != NULL) {
		gint found;

		found = lrg_tooltip_find_line(tooltip, id);
		if (found < 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: no tooltip line with id '%s'", name, id);
			return FALSE;
		}
		*out = (guint)found;
		return TRUE;
	}
	if (!lf_script_value_get_int64(&args[index], &number)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "%s: argument %u must be a line id or a 1-based index", name, index + 1);
		return FALSE;
	}
	if (number < 1 || number > (gint64)lrg_tooltip_get_n_lines(tooltip)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: no tooltip line %" G_GINT64_FORMAT
		            " (the tooltip has %u)", name, number, lrg_tooltip_get_n_lines(tooltip));
		return FALSE;
	}
	*out = (guint)(number - 1);
	return TRUE;
}

/* --- the item --- */

static gboolean
host_tooltip_item(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfItemTooltips *service;
	LfTooltipContext *context;

	(void)scripting;
	(void)args;
	(void)user_data;
	if (!lf_script_check_arity("lf.tooltip.item", n_args, 0, 0, error) ||
	    require_tooltip("lf.tooltip.item", error) == NULL)
		return FALSE;
	service = lf_item_tooltips_get_current();
	context = lf_item_tooltips_get_building_context(service);
	lf_script_return_int(return_value, (gint64)lf_item_get_uid(lf_tooltip_context_get_item(context)));
	return TRUE;
}

static gboolean
host_tooltip_source(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfTooltipContext *context;

	(void)scripting;
	(void)args;
	(void)user_data;
	if (!lf_script_check_arity("lf.tooltip.source", n_args, 0, 0, error) ||
	    require_tooltip("lf.tooltip.source", error) == NULL)
		return FALSE;
	context = lf_item_tooltips_get_building_context(lf_item_tooltips_get_current());
	lf_script_return_string(return_value,
	                        lf_enum_to_nick(LF_TYPE_TOOLTIP_SOURCE, (gint)lf_tooltip_context_get_source(context)));
	return TRUE;
}

static gboolean
host_tooltip_is_comparison(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfTooltipContext *context;

	(void)scripting;
	(void)args;
	(void)user_data;
	if (!lf_script_check_arity("lf.tooltip.is_comparison", n_args, 0, 0, error) ||
	    require_tooltip("lf.tooltip.is_comparison", error) == NULL)
		return FALSE;
	context = lf_item_tooltips_get_building_context(lf_item_tooltips_get_current());
	lf_script_return_boolean(return_value, lf_tooltip_context_get_comparison(context));
	return TRUE;
}

/* --- reading --- */

static gboolean
host_tooltip_count(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LrgTooltip *tooltip;

	(void)scripting;
	(void)args;
	(void)user_data;
	if (!lf_script_check_arity("lf.tooltip.count", n_args, 0, 0, error))
		return FALSE;
	tooltip = require_tooltip("lf.tooltip.count", error);
	if (tooltip == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lrg_tooltip_get_n_lines(tooltip));
	return TRUE;
}

static gboolean
host_tooltip_find(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LrgTooltip *tooltip;
	const gchar *id;

	(void)scripting;
	(void)user_data;
	if (!lf_script_check_arity("lf.tooltip.find", n_args, 1, 1, error))
		return FALSE;
	tooltip = require_tooltip("lf.tooltip.find", error);
	id = tooltip != NULL ? lf_script_require_string("lf.tooltip.find", args, 0, error) : NULL;
	if (id == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lrg_tooltip_find_line(tooltip, id) + 1);
	return TRUE;
}

/* line_left, line_right and line_id share one body */
static gboolean
line_text(
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	const gchar   *name,
	gint           which,
	GError       **error
){
	LrgTooltip *tooltip;
	LrgTooltipLine *line;
	const gchar *text;
	gint64 index;

	if (!lf_script_check_arity(name, n_args, 1, 1, error))
		return FALSE;
	tooltip = require_tooltip(name, error);
	if (tooltip == NULL)
		return FALSE;
	if (!lf_script_value_get_int64(&args[0], &index)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s: argument 1 must be a 1-based line index", name);
		return FALSE;
	}
	line = index >= 1 ? lrg_tooltip_get_line(tooltip, (guint)(index - 1)) : NULL;
	if (line == NULL)
		return TRUE;
	if (which == 0)
		text = lrg_tooltip_line_get_left(line);
	else if (which == 1)
		text = lrg_tooltip_line_get_right(line);
	else
		text = lrg_tooltip_line_get_id(line);
	if (text != NULL && text[0] != '\0')
		lf_script_return_string(return_value, text);
	return TRUE;
}

static gboolean
host_tooltip_line_left(
	LrgScripting *scripting, guint n_args, const GValue *args, GValue *return_value,
	gpointer user_data, GError **error
){
	(void)scripting;
	(void)user_data;
	return line_text(n_args, args, return_value, "lf.tooltip.line_left", 0, error);
}

static gboolean
host_tooltip_line_right(
	LrgScripting *scripting, guint n_args, const GValue *args, GValue *return_value,
	gpointer user_data, GError **error
){
	(void)scripting;
	(void)user_data;
	return line_text(n_args, args, return_value, "lf.tooltip.line_right", 1, error);
}

static gboolean
host_tooltip_line_id(
	LrgScripting *scripting, guint n_args, const GValue *args, GValue *return_value,
	gpointer user_data, GError **error
){
	(void)scripting;
	(void)user_data;
	return line_text(n_args, args, return_value, "lf.tooltip.line_id", 2, error);
}

/* --- adding --- */

/* add_line, add_wrapped_line: (text[, color[, id]]) */
static gboolean
add_text(
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	const gchar   *name,
	gboolean       wrapped,
	GError       **error
){
	LrgTooltip *tooltip;
	LrgTooltipLine *line;
	const gchar *text;
	const gchar *id;
	guint32 color;

	if (!lf_script_check_arity(name, n_args, 1, 3, error))
		return FALSE;
	tooltip = require_tooltip(name, error);
	text = tooltip != NULL ? lf_script_require_string(name, args, 0, error) : NULL;
	if (text == NULL || !color_arg(name, n_args, args, 1, LF_TOOLTIP_COLOR_WHITE, &color, error))
		return FALSE;
	id = id_arg(name, n_args, args, 2, error);
	if (id == NULL)
		return FALSE;
	line = wrapped ? lrg_tooltip_add_wrapped_line(tooltip, text, color)
	               : lrg_tooltip_add_line(tooltip, text, color);
	lrg_tooltip_line_set_id(line, id);
	lf_script_return_int(return_value, (gint64)lrg_tooltip_get_n_lines(tooltip));
	return TRUE;
}

static gboolean
host_tooltip_add_line(
	LrgScripting *scripting, guint n_args, const GValue *args, GValue *return_value,
	gpointer user_data, GError **error
){
	(void)scripting;
	(void)user_data;
	return add_text(n_args, args, return_value, "lf.tooltip.add_line", FALSE, error);
}

static gboolean
host_tooltip_add_wrapped_line(
	LrgScripting *scripting, guint n_args, const GValue *args, GValue *return_value,
	gpointer user_data, GError **error
){
	(void)scripting;
	(void)user_data;
	return add_text(n_args, args, return_value, "lf.tooltip.add_wrapped_line", TRUE, error);
}

/* a double line from args [first, first + 2) with colours and an id after */
static LrgTooltipLine *
make_double(
	const gchar   *name,
	guint          n_args,
	const GValue  *args,
	guint          first,
	GError       **error
){
	LrgTooltipLine *line;
	const gchar *left;
	const gchar *right;
	const gchar *id;
	guint32 lc;
	guint32 rc;

	left = lf_script_require_string(name, args, first, error);
	right = left != NULL ? lf_script_require_string(name, args, first + 1, error) : NULL;
	if (right == NULL ||
	    !color_arg(name, n_args, args, first + 2, LF_TOOLTIP_COLOR_WHITE, &lc, error) ||
	    !color_arg(name, n_args, args, first + 3, LF_TOOLTIP_COLOR_WHITE, &rc, error))
		return NULL;
	id = id_arg(name, n_args, args, first + 4, error);
	if (id == NULL)
		return NULL;
	line = lrg_tooltip_line_new(LRG_TOOLTIP_LINE_DOUBLE);
	lrg_tooltip_line_set_left(line, left);
	lrg_tooltip_line_set_right(line, right);
	lrg_tooltip_line_set_colors(line, lc, rc);
	lrg_tooltip_line_set_id(line, id);
	return line;
}

static gboolean
host_tooltip_add_double_line(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_autoptr(LrgTooltipLine) line = NULL;
	LrgTooltip *tooltip;

	(void)scripting;
	(void)user_data;
	if (!lf_script_check_arity("lf.tooltip.add_double_line", n_args, 2, 5, error))
		return FALSE;
	tooltip = require_tooltip("lf.tooltip.add_double_line", error);
	if (tooltip == NULL)
		return FALSE;
	line = make_double("lf.tooltip.add_double_line", n_args, args, 0, error);
	if (line == NULL)
		return FALSE;
	lrg_tooltip_insert_line(tooltip, G_MAXUINT, line);
	lf_script_return_int(return_value, (gint64)lrg_tooltip_get_n_lines(tooltip));
	return TRUE;
}

/* add_separator and add_spacer: ([id]) */
static gboolean
add_rule(
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	const gchar   *name,
	gboolean       separator,
	GError       **error
){
	LrgTooltip *tooltip;
	LrgTooltipLine *line;
	const gchar *id;

	if (!lf_script_check_arity(name, n_args, 0, 1, error))
		return FALSE;
	tooltip = require_tooltip(name, error);
	id = tooltip != NULL ? id_arg(name, n_args, args, 0, error) : NULL;
	if (id == NULL)
		return FALSE;
	line = separator ? lrg_tooltip_add_separator(tooltip) : lrg_tooltip_add_spacer(tooltip);
	lrg_tooltip_line_set_id(line, id);
	lf_script_return_int(return_value, (gint64)lrg_tooltip_get_n_lines(tooltip));
	return TRUE;
}

static gboolean
host_tooltip_add_separator(
	LrgScripting *scripting, guint n_args, const GValue *args, GValue *return_value,
	gpointer user_data, GError **error
){
	(void)scripting;
	(void)user_data;
	return add_rule(n_args, args, return_value, "lf.tooltip.add_separator", TRUE, error);
}

static gboolean
host_tooltip_add_spacer(
	LrgScripting *scripting, guint n_args, const GValue *args, GValue *return_value,
	gpointer user_data, GError **error
){
	(void)scripting;
	(void)user_data;
	return add_rule(n_args, args, return_value, "lf.tooltip.add_spacer", FALSE, error);
}

/* --- inserting --- */

/* insert_before and insert_after of a single text line: (target, text[, color[, id]]) */
static gboolean
insert_text(
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	const gchar   *name,
	gboolean       after,
	GError       **error
){
	g_autoptr(LrgTooltipLine) line = NULL;
	LrgTooltip *tooltip;
	const gchar *text;
	const gchar *id;
	guint32 color;
	guint target;

	if (!lf_script_check_arity(name, n_args, 2, 4, error))
		return FALSE;
	tooltip = require_tooltip(name, error);
	if (tooltip == NULL || !target_arg(tooltip, name, args, 0, &target, error))
		return FALSE;
	text = lf_script_require_string(name, args, 1, error);
	if (text == NULL || !color_arg(name, n_args, args, 2, LF_TOOLTIP_COLOR_WHITE, &color, error))
		return FALSE;
	id = id_arg(name, n_args, args, 3, error);
	if (id == NULL)
		return FALSE;
	line = lrg_tooltip_line_new(LRG_TOOLTIP_LINE_TEXT);
	lrg_tooltip_line_set_left(line, text);
	lrg_tooltip_line_set_colors(line, color, color);
	lrg_tooltip_line_set_id(line, id);
	lrg_tooltip_insert_line(tooltip, after ? target + 1 : target, line);
	lf_script_return_int(return_value, (gint64)(after ? target + 2 : target + 1));
	return TRUE;
}

static gboolean
host_tooltip_insert_before(
	LrgScripting *scripting, guint n_args, const GValue *args, GValue *return_value,
	gpointer user_data, GError **error
){
	(void)scripting;
	(void)user_data;
	return insert_text(n_args, args, return_value, "lf.tooltip.insert_before", FALSE, error);
}

static gboolean
host_tooltip_insert_after(
	LrgScripting *scripting, guint n_args, const GValue *args, GValue *return_value,
	gpointer user_data, GError **error
){
	(void)scripting;
	(void)user_data;
	return insert_text(n_args, args, return_value, "lf.tooltip.insert_after", TRUE, error);
}

/* insert_double_before and insert_double_after: (target, left, right[, lc[, rc[, id]]]) */
static gboolean
insert_double(
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	const gchar   *name,
	gboolean       after,
	GError       **error
){
	g_autoptr(LrgTooltipLine) line = NULL;
	LrgTooltip *tooltip;
	guint target;

	if (!lf_script_check_arity(name, n_args, 3, 6, error))
		return FALSE;
	tooltip = require_tooltip(name, error);
	if (tooltip == NULL || !target_arg(tooltip, name, args, 0, &target, error))
		return FALSE;
	line = make_double(name, n_args, args, 1, error);
	if (line == NULL)
		return FALSE;
	lrg_tooltip_insert_line(tooltip, after ? target + 1 : target, line);
	lf_script_return_int(return_value, (gint64)(after ? target + 2 : target + 1));
	return TRUE;
}

static gboolean
host_tooltip_insert_double_before(
	LrgScripting *scripting, guint n_args, const GValue *args, GValue *return_value,
	gpointer user_data, GError **error
){
	(void)scripting;
	(void)user_data;
	return insert_double(n_args, args, return_value, "lf.tooltip.insert_double_before", FALSE, error);
}

static gboolean
host_tooltip_insert_double_after(
	LrgScripting *scripting, guint n_args, const GValue *args, GValue *return_value,
	gpointer user_data, GError **error
){
	(void)scripting;
	(void)user_data;
	return insert_double(n_args, args, return_value, "lf.tooltip.insert_double_after", TRUE, error);
}

/* --- editing --- */

static gboolean
host_tooltip_replace(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LrgTooltip *tooltip;
	LrgTooltipLine *line;
	const gchar *text;
	guint32 lc;
	guint32 rc;
	guint target;

	(void)scripting;
	(void)user_data;
	if (!lf_script_check_arity("lf.tooltip.replace", n_args, 2, 5, error))
		return FALSE;
	tooltip = require_tooltip("lf.tooltip.replace", error);
	if (tooltip == NULL || !target_arg(tooltip, "lf.tooltip.replace", args, 0, &target, error))
		return FALSE;
	line = lrg_tooltip_get_line(tooltip, target);
	text = lf_script_require_string("lf.tooltip.replace", args, 1, error);
	lc = lrg_tooltip_line_get_left_color(line);
	rc = lrg_tooltip_line_get_right_color(line);
	if (text == NULL || !color_arg("lf.tooltip.replace", n_args, args, 2, lc, &lc, error))
		return FALSE;
	if (n_args > 3) {
		const gchar *right;

		right = lf_script_require_string("lf.tooltip.replace", args, 3, error);
		if (right == NULL || !color_arg("lf.tooltip.replace", n_args, args, 4, rc, &rc, error))
			return FALSE;
		lrg_tooltip_line_set_right(line, right);
	}
	/* a rule or spacer becomes a text line; a text line given a right side, a pair */
	if (lrg_tooltip_line_get_kind(line) == LRG_TOOLTIP_LINE_SEPARATOR ||
	    lrg_tooltip_line_get_kind(line) == LRG_TOOLTIP_LINE_SPACER)
		lrg_tooltip_line_set_kind(line, LRG_TOOLTIP_LINE_TEXT);
	if (n_args > 3 && lrg_tooltip_line_get_kind(line) == LRG_TOOLTIP_LINE_TEXT)
		lrg_tooltip_line_set_kind(line, LRG_TOOLTIP_LINE_DOUBLE);
	lrg_tooltip_line_set_left(line, text);
	lrg_tooltip_line_set_colors(line, lc, rc);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

static gboolean
host_tooltip_set_color(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LrgTooltip *tooltip;
	LrgTooltipLine *line;
	guint32 lc;
	guint32 rc;
	guint target;

	(void)scripting;
	(void)user_data;
	if (!lf_script_check_arity("lf.tooltip.set_color", n_args, 2, 3, error))
		return FALSE;
	tooltip = require_tooltip("lf.tooltip.set_color", error);
	if (tooltip == NULL || !target_arg(tooltip, "lf.tooltip.set_color", args, 0, &target, error))
		return FALSE;
	line = lrg_tooltip_get_line(tooltip, target);
	if (!color_arg("lf.tooltip.set_color", n_args, args, 1, 0, &lc, error) ||
	    !color_arg("lf.tooltip.set_color", n_args, args, 2, lc, &rc, error))
		return FALSE;
	lrg_tooltip_line_set_colors(line, lc, rc);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

static gboolean
host_tooltip_remove(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LrgTooltip *tooltip;
	const gchar *id;
	guint target;

	(void)scripting;
	(void)user_data;
	if (!lf_script_check_arity("lf.tooltip.remove", n_args, 1, 1, error))
		return FALSE;
	tooltip = require_tooltip("lf.tooltip.remove", error);
	if (tooltip == NULL)
		return FALSE;
	/* an id removes every line with it (a missing id removes nothing, no error) */
	id = lf_script_value_get_string(&args[0]);
	if (id != NULL) {
		lf_script_return_int(return_value, (gint64)lrg_tooltip_remove_by_id(tooltip, id));
		return TRUE;
	}
	if (!target_arg(tooltip, "lf.tooltip.remove", args, 0, &target, error))
		return FALSE;
	lrg_tooltip_remove_line(tooltip, target);
	lf_script_return_int(return_value, 1);
	return TRUE;
}

/* --- sections --- */

static gboolean
host_tooltip_sections(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	g_auto(GStrv) ids = NULL;
	g_autofree gchar *joined = NULL;
	LfItemTooltips *service;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.tooltip.sections", n_args, 0, 0, error))
		return FALSE;
	service = require_service(user_data, "lf.tooltip.sections", error);
	if (service == NULL)
		return FALSE;
	ids = lf_item_tooltips_get_provider_ids(service);
	joined = g_strjoinv(",", ids);
	lf_script_return_string(return_value, joined);
	return TRUE;
}

/* hide_section, show_section: (id) */
static gboolean
section_visibility(
	gpointer       user_data,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	const gchar   *name,
	gboolean       hidden,
	GError       **error
){
	LfItemTooltips *service;
	const gchar *id;

	if (!lf_script_check_arity(name, n_args, 1, 1, error))
		return FALSE;
	service = require_service(user_data, name, error);
	id = service != NULL ? lf_script_require_string(name, args, 0, error) : NULL;
	if (id == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_item_tooltips_set_hidden(service, id, hidden));
	return TRUE;
}

static gboolean
host_tooltip_hide_section(
	LrgScripting *scripting, guint n_args, const GValue *args, GValue *return_value,
	gpointer user_data, GError **error
){
	(void)scripting;
	return section_visibility(user_data, n_args, args, return_value, "lf.tooltip.hide_section", TRUE, error);
}

static gboolean
host_tooltip_show_section(
	LrgScripting *scripting, guint n_args, const GValue *args, GValue *return_value,
	gpointer user_data, GError **error
){
	(void)scripting;
	return section_visibility(user_data, n_args, args, return_value, "lf.tooltip.show_section", FALSE, error);
}

static gboolean
host_tooltip_section_hidden(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfItemTooltips *service;
	const gchar *id;

	(void)scripting;
	if (!lf_script_check_arity("lf.tooltip.section_hidden", n_args, 1, 1, error))
		return FALSE;
	service = require_service(user_data, "lf.tooltip.section_hidden", error);
	id = service != NULL ? lf_script_require_string("lf.tooltip.section_hidden", args, 0, error) : NULL;
	if (id == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_item_tooltips_is_hidden(service, id));
	return TRUE;
}

static gboolean
host_tooltip_set_section_priority(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfItemTooltips *service;
	const gchar *id;
	gint64 priority;

	(void)scripting;
	if (!lf_script_check_arity("lf.tooltip.set_section_priority", n_args, 2, 2, error))
		return FALSE;
	service = require_service(user_data, "lf.tooltip.set_section_priority", error);
	id = service != NULL ? lf_script_require_string("lf.tooltip.set_section_priority", args, 0, error) : NULL;
	if (id == NULL)
		return FALSE;
	if (!lf_script_value_get_int64(&args[1], &priority)) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_FAILED,
		                    "lf.tooltip.set_section_priority: argument 2 (priority) must be a number");
		return FALSE;
	}
	lf_script_return_boolean(return_value,
	                         lf_item_tooltips_set_priority(service, id, (gint)CLAMP(priority, (gint64)-1000000, (gint64)1000000)));
	return TRUE;
}

static gboolean
host_tooltip_reset_sections(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfItemTooltips *service;

	(void)scripting;
	(void)args;
	(void)return_value;
	if (!lf_script_check_arity("lf.tooltip.reset_sections", n_args, 0, 0, error))
		return FALSE;
	service = require_service(user_data, "lf.tooltip.reset_sections", error);
	if (service == NULL)
		return FALSE;
	lf_item_tooltips_reset_sections(service);
	return TRUE;
}

/* compare_held([held]) -> bool: holds the comparison for scripts ("script" source) */
static gboolean
host_tooltip_compare_held(
	LrgScripting  *scripting,
	guint          n_args,
	const GValue  *args,
	GValue        *return_value,
	gpointer       user_data,
	GError       **error
){
	LfItemTooltips *service;

	(void)scripting;
	if (!lf_script_check_arity("lf.tooltip.compare_held", n_args, 0, 1, error))
		return FALSE;
	service = require_service(user_data, "lf.tooltip.compare_held", error);
	if (service == NULL)
		return FALSE;
	if (n_args == 1)
		lf_item_tooltips_set_compare_held(service, "script", lf_script_value_is_truthy(&args[0]));
	lf_script_return_boolean(return_value, lf_item_tooltips_get_compare_held(service));
	return TRUE;
}

const LfHostFunction lf_script_api_tooltip_functions[] = {
	{ "lf_tooltip_item", host_tooltip_item },
	{ "lf_tooltip_source", host_tooltip_source },
	{ "lf_tooltip_is_comparison", host_tooltip_is_comparison },
	{ "lf_tooltip_count", host_tooltip_count },
	{ "lf_tooltip_add_line", host_tooltip_add_line },
	{ "lf_tooltip_add_double_line", host_tooltip_add_double_line },
	{ "lf_tooltip_add_wrapped_line", host_tooltip_add_wrapped_line },
	{ "lf_tooltip_add_separator", host_tooltip_add_separator },
	{ "lf_tooltip_add_spacer", host_tooltip_add_spacer },
	{ "lf_tooltip_insert_before", host_tooltip_insert_before },
	{ "lf_tooltip_insert_after", host_tooltip_insert_after },
	{ "lf_tooltip_insert_double_before", host_tooltip_insert_double_before },
	{ "lf_tooltip_insert_double_after", host_tooltip_insert_double_after },
	{ "lf_tooltip_find", host_tooltip_find },
	{ "lf_tooltip_line_left", host_tooltip_line_left },
	{ "lf_tooltip_line_right", host_tooltip_line_right },
	{ "lf_tooltip_line_id", host_tooltip_line_id },
	{ "lf_tooltip_replace", host_tooltip_replace },
	{ "lf_tooltip_set_color", host_tooltip_set_color },
	{ "lf_tooltip_remove", host_tooltip_remove },
	{ "lf_tooltip_sections", host_tooltip_sections },
	{ "lf_tooltip_hide_section", host_tooltip_hide_section },
	{ "lf_tooltip_show_section", host_tooltip_show_section },
	{ "lf_tooltip_section_hidden", host_tooltip_section_hidden },
	{ "lf_tooltip_set_section_priority", host_tooltip_set_section_priority },
	{ "lf_tooltip_reset_sections", host_tooltip_reset_sections },
	{ "lf_tooltip_compare_held", host_tooltip_compare_held },
	{ NULL, NULL }
};
