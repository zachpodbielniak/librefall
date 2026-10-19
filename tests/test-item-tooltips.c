/*
 * test-item-tooltips.c - WoW style item tooltips and their extension points (M21, U21.3)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: items come from the synthetic templates (fixtures/
 * lf-test-items.c); the service cases need no session; the script cases
 * run a Lua mod through LfModHost against a session-less service whose
 * hook bus is the host's; the window cases use the synthetic world
 * (fixtures/lf-test-session.c) and the inventory window.
 */

#include <librefall.h>
#include <libregnum.h>

#include <string.h>

#include "fixtures/lf-test-items.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-m3.h"

/* =========================================================================
 * Helpers
 * ========================================================================= */

static LfItem *
make_weapon(
	LfItemTemplateTable *templates,
	gint                 index,
	gint                 material
){
	g_autoptr(GError) error = NULL;
	LfItem *item;

	item = lf_item_new_weapon(templates, index, material, &error);
	g_assert_no_error(error);
	g_assert_nonnull(item);
	return item;
}

static LfItem *
make_armor(
	LfItemTemplateTable *templates,
	gint                 index,
	gint                 material
){
	g_autoptr(GError) error = NULL;
	LfItem *item;

	item = lf_item_new_armor(templates, index, material, &error);
	g_assert_no_error(error);
	g_assert_nonnull(item);
	return item;
}

static LfItem *
make_item(
	LfItemTemplateTable *templates,
	LfItemGroup          group,
	gint                 index
){
	g_autoptr(GError) error = NULL;
	LfItem *item;

	item = lf_item_new(templates, group, index, &error);
	g_assert_no_error(error);
	g_assert_nonnull(item);
	return item;
}

/* builds the tooltip of @item through a bare context */
static LrgTooltip *
build(
	LfItemTooltips *service,
	LfItem         *item,
	LfItem         *compare
){
	g_autoptr(LfTooltipContext) context = NULL;
	g_autoptr(GError) error = NULL;
	LrgTooltip *tooltip;

	context = lf_tooltip_context_new(NULL, item, LF_TOOLTIP_SOURCE_INVENTORY);
	lf_tooltip_context_set_compare_item(context, compare);
	tooltip = lf_item_tooltips_build(service, context, &error);
	g_assert_no_error(error);
	g_assert_nonnull(tooltip);
	return tooltip;
}

/* the first line holding @needle in its left text, or NULL */
static LrgTooltipLine *
find_text(
	LrgTooltip  *tooltip,
	const gchar *needle
){
	guint i;

	for (i = 0; i < lrg_tooltip_get_n_lines(tooltip); i++) {
		LrgTooltipLine *line;
		const gchar *left;

		line = lrg_tooltip_get_line(tooltip, i);
		left = lrg_tooltip_line_get_left(line);
		if (left != NULL && strstr(left, needle) != NULL)
			return line;
	}
	return NULL;
}

/* the first left/right pair whose left text is @left, or NULL */
static LrgTooltipLine *
find_pair(
	LrgTooltip  *tooltip,
	const gchar *left
){
	guint i;

	for (i = 0; i < lrg_tooltip_get_n_lines(tooltip); i++) {
		LrgTooltipLine *line;

		line = lrg_tooltip_get_line(tooltip, i);
		if (lrg_tooltip_line_get_kind(line) == LRG_TOOLTIP_LINE_DOUBLE &&
		    g_strcmp0(lrg_tooltip_line_get_left(line), left) == 0)
			return line;
	}
	return NULL;
}

/* the index of the first line with id @id, asserting it exists */
static guint
index_of(
	LrgTooltip  *tooltip,
	const gchar *id
){
	gint index;

	index = lrg_tooltip_find_line(tooltip, id);
	g_assert_cmpint(index, >=, 0);
	return (guint)index;
}

/* a section adding one marker line */
static void
add_marker(
	LfTooltipContext *context,
	LrgTooltip       *tooltip,
	gpointer          user_data
){
	(void)context;
	lrg_tooltip_add_line(tooltip, (const gchar *)user_data, LF_TOOLTIP_COLOR_WHITE);
}

static guint freed;

static void
count_free(gpointer data)
{
	(void)data;
	freed++;
}

/* =========================================================================
 * The built-in sections
 * ========================================================================= */

static void
test_default_sections(void)
{
	g_autoptr(LfItemTooltips) service = NULL;
	g_auto(GStrv) ids = NULL;

	service = lf_item_tooltips_new();
	ids = lf_item_tooltips_get_provider_ids(service);
	g_assert_cmpstr(ids[0], ==, "equipped");
	g_assert_cmpstr(ids[1], ==, "name");
	g_assert_cmpstr(ids[2], ==, "tier");
	g_assert_cmpstr(ids[3], ==, "flags");
	g_assert_cmpstr(ids[4], ==, "slot");
	g_assert_true(g_strv_contains((const gchar * const *)ids, "price"));
	g_assert_true(g_strv_contains((const gchar * const *)ids, "compare"));
	g_assert_cmpstr(ids[g_strv_length(ids) - 1], ==, "compare");
	g_assert_cmpuint(g_strv_length(ids), ==, 18);
	/* the appearance collection's line (M21 integration) */
	g_assert_true(g_strv_contains((const gchar * const *)ids, "appearance"));
}

static void
test_weapon_lines(void)
{
	g_autoptr(LfItemTooltips) service = NULL;
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfItem) sword = NULL;
	g_autoptr(LrgTooltip) tooltip = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *name = NULL;
	LrgTooltipLine *line;
	gfloat r;
	gfloat g;
	gfloat b;
	guint32 want;

	service = lf_item_tooltips_new();
	templates = lf_ti_template_table();
	sword = make_weapon(templates, 7, 1);
	lf_item_set_tier(sword, LF_ITEM_TIER_EPIC);
	lf_item_set_item_level(sword, 42);
	tooltip = build(service, sword, NULL);
	text = lrg_tooltip_to_string(tooltip);
	g_test_message("%s", text);

	/* the name leads, in the tier's colour */
	name = lf_item_get_name(sword);
	line = lrg_tooltip_get_line(tooltip, 0);
	g_assert_cmpstr(lrg_tooltip_line_get_left(line), ==, name);
	g_assert_cmpstr(lrg_tooltip_line_get_id(line), ==, "name");
	lf_item_tier_get_color(LF_ITEM_TIER_EPIC, &r, &g, &b);
	want = ((guint32)(r * 255.0f + 0.5f) << 24) | ((guint32)(g * 255.0f + 0.5f) << 16) |
	       ((guint32)(b * 255.0f + 0.5f) << 8) | 0xFFu;
	g_assert_cmpuint(lrg_tooltip_line_get_left_color(line), ==, want);

	/* the tier and item level as a left / right pair */
	line = lrg_tooltip_get_line(tooltip, index_of(tooltip, "tier"));
	g_assert_cmpint(lrg_tooltip_line_get_kind(line), ==, LRG_TOOLTIP_LINE_DOUBLE);
	g_assert_cmpstr(lrg_tooltip_line_get_left(line), ==, "Epic");
	g_assert_cmpstr(lrg_tooltip_line_get_right(line), ==, "Item level 42");

	/* the slot and the kind of weapon, the damage range, the weight, the value */
	line = lrg_tooltip_get_line(tooltip, index_of(tooltip, "slot"));
	g_assert_cmpint(lrg_tooltip_line_get_kind(line), ==, LRG_TOOLTIP_LINE_DOUBLE);
	g_assert_nonnull(lrg_tooltip_line_get_left(line));
	g_assert_nonnull(find_text(tooltip, " Damage"));
	g_assert_nonnull(find_text(tooltip, "Durability"));
	line = lrg_tooltip_get_line(tooltip, index_of(tooltip, "weight"));
	g_assert_cmpstr(lrg_tooltip_line_get_left(line), ==, "Weight");
	g_assert_true(g_str_has_suffix(lrg_tooltip_line_get_right(line), " kg"));
	line = lrg_tooltip_get_line(tooltip, index_of(tooltip, "price"));
	g_assert_cmpint(lrg_tooltip_line_get_kind(line), ==, LRG_TOOLTIP_LINE_ICON);
	g_assert_cmpstr(lrg_tooltip_line_get_icon(line), ==, "coin");
	g_assert_true(g_str_has_prefix(lrg_tooltip_line_get_left(line), "Value: "));
	g_assert_cmpuint(lrg_tooltip_line_get_left_color(line), ==, LF_TOOLTIP_COLOR_GOLD);

	/* sections stay in order: name before slot before stats before weight before price */
	g_assert_cmpuint(index_of(tooltip, "name"), <, index_of(tooltip, "slot"));
	g_assert_cmpuint(index_of(tooltip, "slot"), <, index_of(tooltip, "stats"));
	g_assert_cmpuint(index_of(tooltip, "stats"), <, index_of(tooltip, "weight"));
	g_assert_cmpuint(index_of(tooltip, "weight"), <, index_of(tooltip, "price"));
}

static void
test_armor_affixes_and_flags(void)
{
	g_autoptr(LfItemTooltips) service = NULL;
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfItem) cuirass = NULL;
	g_autoptr(LfItem) arrows = NULL;
	g_autoptr(LrgTooltip) tooltip = NULL;
	LrgTooltipLine *line;

	service = lf_item_tooltips_new();
	templates = lf_ti_template_table();
	cuirass = make_armor(templates, 0, 0x0201);
	lf_item_set_tier(cuirass, LF_ITEM_TIER_RARE);
	lf_item_add_affix(cuirass, LF_AFFIX_KIND_ARMOR, "warded", -1, 3, NULL);
	lf_item_add_affix(cuirass, LF_AFFIX_KIND_ATTRIBUTE, "ox", LF_ATTRIBUTE_STRENGTH, -2, "curse");
	lf_item_set_socket_count(cuirass, 2);
	lf_item_set_socket(cuirass, 0, "ruby");
	lf_item_set_hone(cuirass, 2);
	lf_item_set_locked(cuirass, TRUE);
	lf_item_set_junk(cuirass, TRUE);
	lf_item_set_condition(cuirass, 1);
	tooltip = build(service, cuirass, NULL);

	g_assert_nonnull(find_text(tooltip, " Armor"));
	/* a gain is green, a loss red */
	line = find_text(tooltip, "+3 armour");
	g_assert_nonnull(line);
	g_assert_cmpuint(lrg_tooltip_line_get_left_color(line), ==, LF_TOOLTIP_COLOR_GREEN);
	line = find_text(tooltip, "-2 Strength");
	g_assert_nonnull(line);
	g_assert_cmpuint(lrg_tooltip_line_get_left_color(line), ==, LF_TOOLTIP_COLOR_RED);
	/* sockets, the hone, the marks */
	g_assert_nonnull(find_text(tooltip, "Ruby"));
	g_assert_nonnull(find_text(tooltip, "Empty Socket"));
	g_assert_nonnull(find_text(tooltip, "Honed +2"));
	g_assert_nonnull(find_text(tooltip, "Locked"));
	/* a locked piece is never junk: unlocked, the mark shows */
	g_assert_null(find_text(tooltip, "Marked as junk"));
	lf_item_set_locked(cuirass, FALSE);
	g_clear_object(&tooltip);
	tooltip = build(service, cuirass, NULL);
	g_assert_null(find_text(tooltip, "Locked"));
	g_assert_nonnull(find_text(tooltip, "Marked as junk"));
	/* a nearly broken piece warns in red */
	line = find_text(tooltip, "Durability 1 /");
	g_assert_nonnull(line);
	g_assert_cmpuint(lrg_tooltip_line_get_left_color(line), ==, LF_TOOLTIP_COLOR_RED);

	/* an unidentified piece keeps its affixes secret */
	lf_item_set_identified(cuirass, FALSE);
	g_clear_object(&tooltip);
	tooltip = build(service, cuirass, NULL);
	g_assert_nonnull(find_text(tooltip, "Unidentified"));
	g_assert_null(find_text(tooltip, "+3 armour"));
	g_assert_null(find_text(tooltip, "Honed"));

	/* a stack shows its size and the whole stack's value */
	arrows = make_weapon(templates, 18, 0);
	lf_item_set_stack_count(arrows, 25);
	g_clear_object(&tooltip);
	tooltip = build(service, arrows, NULL);
	line = lrg_tooltip_get_line(tooltip, index_of(tooltip, "stack"));
	g_assert_cmpstr(lrg_tooltip_line_get_left(line), ==, "Stack");
	g_assert_cmpstr(lrg_tooltip_line_get_right(line), ==, "25");
}

static void
test_price_override_and_quest_item(void)
{
	g_autoptr(LfItemTooltips) service = NULL;
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfItem) item = NULL;
	g_autoptr(LfTooltipContext) context = NULL;
	g_autoptr(LrgTooltip) tooltip = NULL;
	g_autoptr(GError) error = NULL;
	LrgTooltipLine *line;

	service = lf_item_tooltips_new();
	templates = lf_ti_template_table();
	item = make_item(templates, LF_ITEM_GROUP_MISC_ITEMS, 0);
	lf_item_set_quest_uid(item, 77);

	/* a shop shows its own price, with a thousands separator */
	context = lf_tooltip_context_new(NULL, item, LF_TOOLTIP_SOURCE_SHOP_BUY);
	lf_tooltip_context_set_price(context, "Buy Price", 12345);
	tooltip = lf_item_tooltips_build(service, context, &error);
	g_assert_no_error(error);
	g_assert_nonnull(find_text(tooltip, "Quest Item"));
	line = lrg_tooltip_get_line(tooltip, index_of(tooltip, "price"));
	g_assert_cmpstr(lrg_tooltip_line_get_left(line), ==, "Buy Price: 12,345 gold");

	/* a free price is shown too (a gift); a negative one falls back to the value */
	lf_tooltip_context_set_price(context, NULL, 0);
	g_clear_object(&tooltip);
	tooltip = lf_item_tooltips_build(service, context, &error);
	line = lrg_tooltip_get_line(tooltip, index_of(tooltip, "price"));
	g_assert_cmpstr(lrg_tooltip_line_get_left(line), ==, "Sell Price: 0 gold");
}

/* =========================================================================
 * Comparison
 * ========================================================================= */

static void
test_comparison_deltas(void)
{
	g_autoptr(LfItemTooltips) service = NULL;
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfItem) iron = NULL;
	g_autoptr(LfItem) daedric = NULL;
	g_autoptr(LrgTooltip) better = NULL;
	g_autoptr(LrgTooltip) worse = NULL;
	g_autoptr(LrgTooltip) same = NULL;
	g_autoptr(LfTooltipContext) context = NULL;
	g_autoptr(GError) error = NULL;
	LrgTooltipLine *line;
	guint i;

	service = lf_item_tooltips_new();
	templates = lf_ti_template_table();
	/* a dagger and a broadsword: the sword's damage range is higher */
	iron = make_weapon(templates, 0, 0);
	daedric = make_weapon(templates, 7, 0);

	/* a better blade: damage up in green, value up in green */
	better = build(service, daedric, iron);
	g_assert_nonnull(find_text(better, "Compared with"));
	i = index_of(better, "compare");
	g_assert_cmpint(lrg_tooltip_line_get_kind(lrg_tooltip_get_line(better, i)), ==, LRG_TOOLTIP_LINE_SPACER);
	line = NULL;
	for (i = 0; i < lrg_tooltip_get_n_lines(better); i++) {
		LrgTooltipLine *candidate;

		candidate = lrg_tooltip_get_line(better, i);
		if (g_strcmp0(lrg_tooltip_line_get_left(candidate), "Damage") == 0 &&
		    lrg_tooltip_line_get_kind(candidate) == LRG_TOOLTIP_LINE_DOUBLE)
			line = candidate;
	}
	g_assert_nonnull(line);
	g_assert_true(lrg_tooltip_line_get_right(line)[0] == '+');
	g_assert_cmpuint(lrg_tooltip_line_get_right_color(line), ==, LF_TOOLTIP_COLOR_GREEN);

	/* the same comparison the other way round: the deltas turn red */
	worse = build(service, iron, daedric);
	line = NULL;
	for (i = 0; i < lrg_tooltip_get_n_lines(worse); i++) {
		LrgTooltipLine *candidate;

		candidate = lrg_tooltip_get_line(worse, i);
		if (g_strcmp0(lrg_tooltip_line_get_left(candidate), "Damage") == 0 &&
		    lrg_tooltip_line_get_kind(candidate) == LRG_TOOLTIP_LINE_DOUBLE)
			line = candidate;
	}
	g_assert_nonnull(line);
	g_assert_true(lrg_tooltip_line_get_right(line)[0] == '-');
	g_assert_cmpuint(lrg_tooltip_line_get_right_color(line), ==, LF_TOOLTIP_COLOR_RED);

	/* equal items differ in nothing: only the header, no delta lines */
	{
		g_autoptr(LfItem) twin = NULL;
		g_autoptr(LrgTooltip) quiet = NULL;
		g_autoptr(LrgTooltip) same_plain = NULL;

		same_plain = build(service, iron, NULL);
		twin = make_weapon(templates, 0, 0);
		quiet = build(service, iron, twin);
		g_assert_nonnull(find_text(quiet, "Compared with"));
		g_assert_null(find_pair(quiet, "Damage"));
		g_assert_null(find_pair(quiet, "Armor"));
		g_assert_nonnull(find_pair(quiet, "Weight"));   /* the weight section's own pair, not a delta */
		g_assert_cmpstr(lrg_tooltip_line_get_right(find_pair(quiet, "Weight")), ==,
		                lrg_tooltip_line_get_right(find_pair(same_plain, "Weight")));
	}

	/* no compare item, no section */
	same = build(service, iron, NULL);
	g_assert_null(find_text(same, "Compared with"));

	/* the worn item's own tooltip starts with its header */
	context = lf_tooltip_context_new(NULL, iron, LF_TOOLTIP_SOURCE_PAPER_DOLL);
	lf_tooltip_context_set_comparison(context, TRUE);
	g_clear_object(&same);
	same = lf_item_tooltips_build(service, context, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(lrg_tooltip_line_get_left(lrg_tooltip_get_line(same, 0)), ==, "Currently Equipped");
	g_assert_cmpuint(index_of(same, "equipped"), <, index_of(same, "name"));
}

static void
test_compare_modifier_sources(void)
{
	g_autoptr(LfItemTooltips) service = NULL;

	service = lf_item_tooltips_new();
	g_assert_false(lf_item_tooltips_get_compare_held(service));
	lf_item_tooltips_set_compare_held(service, "keyboard", TRUE);
	g_assert_true(lf_item_tooltips_get_compare_held(service));
	/* a second source holding it keeps it held after the first lets go */
	lf_item_tooltips_set_compare_held(service, "pad", TRUE);
	lf_item_tooltips_set_compare_held(service, "keyboard", FALSE);
	g_assert_true(lf_item_tooltips_get_compare_held(service));
	lf_item_tooltips_set_compare_held(service, "pad", FALSE);
	g_assert_false(lf_item_tooltips_get_compare_held(service));
	/* letting go of a source that never held it changes nothing */
	lf_item_tooltips_set_compare_held(service, "nothing", FALSE);
	g_assert_false(lf_item_tooltips_get_compare_held(service));
}

/* =========================================================================
 * Providers: order, hiding, failures
 * ========================================================================= */

static void
test_provider_ordering(void)
{
	g_autoptr(LfItemTooltips) service = NULL;
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfItem) item = NULL;
	g_autoptr(LrgTooltip) tooltip = NULL;
	g_auto(GStrv) ids = NULL;
	g_autoptr(GError) error = NULL;

	service = lf_item_tooltips_new();
	templates = lf_ti_template_table();
	item = make_weapon(templates, 7, 1);
	lf_item_set_tier(item, LF_ITEM_TIER_RARE);

	/* a section between the name (100) and the tier (150) */
	g_assert_true(lf_item_tooltips_add_section(service, "mod.between", 125, "mod", add_marker, "BETWEEN",
	                                           NULL, &error));
	g_assert_no_error(error);
	/* a first one and a last one; equal priorities keep the order they were added */
	g_assert_true(lf_item_tooltips_add_section(service, "mod.first", -10, "mod", add_marker, "FIRST", NULL, &error));
	g_assert_true(lf_item_tooltips_add_section(service, "mod.last", 100000, "mod", add_marker, "LAST", NULL, &error));
	g_assert_true(lf_item_tooltips_add_section(service, "mod.tie-a", 125, "other", add_marker, "TIE A", NULL, &error));
	g_assert_true(lf_item_tooltips_add_section(service, "mod.tie-b", 125, "other", add_marker, "TIE B", NULL, &error));
	tooltip = build(service, item, NULL);
	g_assert_cmpuint(index_of(tooltip, "mod.first"), ==, 0);
	g_assert_cmpuint(index_of(tooltip, "name"), <, index_of(tooltip, "mod.between"));
	g_assert_cmpuint(index_of(tooltip, "mod.between"), <, index_of(tooltip, "mod.tie-a"));
	g_assert_cmpuint(index_of(tooltip, "mod.tie-a"), <, index_of(tooltip, "mod.tie-b"));
	g_assert_cmpuint(index_of(tooltip, "mod.tie-b"), <, index_of(tooltip, "tier"));
	g_assert_cmpuint(index_of(tooltip, "mod.last"), ==, lrg_tooltip_get_n_lines(tooltip) - 1);
	/* a section's lines carry its id */
	g_assert_cmpstr(lrg_tooltip_line_get_id(find_text(tooltip, "BETWEEN")), ==, "mod.between");

	/* the ids list shows the same order */
	ids = lf_item_tooltips_get_provider_ids(service);
	g_assert_cmpstr(ids[0], ==, "mod.first");
	g_assert_cmpstr(ids[g_strv_length(ids) - 1], ==, "mod.last");

	/* a mod moves a built-in section: the price section ahead of the name */
	g_assert_true(lf_item_tooltips_set_priority(service, "price", 60));
	g_clear_object(&tooltip);
	tooltip = build(service, item, NULL);
	g_assert_cmpuint(index_of(tooltip, "price"), <, index_of(tooltip, "name"));
	g_assert_cmpuint(index_of(tooltip, "mod.first"), <, index_of(tooltip, "price"));

	/* hiding leaves a section out, and reset puts everything back */
	g_assert_true(lf_item_tooltips_set_hidden(service, "weight", TRUE));
	g_assert_true(lf_item_tooltips_is_hidden(service, "weight"));
	g_clear_object(&tooltip);
	tooltip = build(service, item, NULL);
	g_assert_cmpint(lrg_tooltip_find_line(tooltip, "weight"), ==, -1);
	lf_item_tooltips_reset_sections(service);
	g_assert_false(lf_item_tooltips_is_hidden(service, "weight"));
	g_clear_object(&tooltip);
	tooltip = build(service, item, NULL);
	g_assert_cmpint(lrg_tooltip_find_line(tooltip, "weight"), >=, 0);
	g_assert_cmpuint(index_of(tooltip, "name"), <, index_of(tooltip, "price"));

	/* a hidden id that no section has yet applies when one is added */
	g_assert_true(lf_item_tooltips_set_hidden(service, "mod.later", TRUE));
	g_assert_true(lf_item_tooltips_add_section(service, "mod.later", 10, NULL, add_marker, "LATER", NULL, &error));
	g_clear_object(&tooltip);
	tooltip = build(service, item, NULL);
	g_assert_null(find_text(tooltip, "LATER"));

	/* removing by id and by owner */
	g_assert_true(lf_item_tooltips_remove_provider(service, "mod.later"));
	g_assert_false(lf_item_tooltips_remove_provider(service, "mod.later"));
	g_assert_false(lf_item_tooltips_remove_provider(service, NULL));
	g_assert_cmpuint(lf_item_tooltips_remove_owner(service, "mod"), ==, 3);
	g_assert_cmpuint(lf_item_tooltips_remove_owner(service, "mod"), ==, 0);
	g_assert_cmpuint(lf_item_tooltips_remove_owner(service, NULL), ==, 0);
	g_clear_object(&tooltip);
	tooltip = build(service, item, NULL);
	g_assert_null(find_text(tooltip, "FIRST"));
	g_assert_nonnull(find_text(tooltip, "TIE A"));
}

static void
test_provider_failures(void)
{
	g_autoptr(LfItemTooltips) service = NULL;
	g_autoptr(GError) error = NULL;

	service = lf_item_tooltips_new();

	/* an empty or missing id */
	g_assert_false(lf_item_tooltips_add_section(service, "", 1, NULL, add_marker, "x", NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_item_tooltips_add_section(service, NULL, 1, NULL, add_marker, "x", NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* a duplicate id (a built-in one too) */
	g_assert_false(lf_item_tooltips_add_section(service, "name", 1, NULL, add_marker, "x", NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_true(lf_item_tooltips_add_section(service, "mine", 1, NULL, add_marker, "x", NULL, &error));
	g_assert_false(lf_item_tooltips_add_section(service, "mine", 1, NULL, add_marker, "y", NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	/* no function: refused, and the data the caller handed over is freed */
	freed = 0;
	g_assert_false(lf_item_tooltips_add_section(service, "nofunc", 1, NULL, NULL, "x", count_free, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_cmpuint(freed, ==, 1);

	/* a refused duplicate frees its data too, an accepted section frees it with the service */
	g_assert_false(lf_item_tooltips_add_section(service, "mine", 1, NULL, add_marker, "z", count_free, &error));
	g_clear_error(&error);
	g_assert_cmpuint(freed, ==, 2);
	g_assert_true(lf_item_tooltips_add_section(service, "kept", 1, NULL, add_marker, "z", count_free, &error));
	g_assert_cmpuint(freed, ==, 2);
	g_assert_true(lf_item_tooltips_remove_provider(service, "kept"));
	g_assert_cmpuint(freed, ==, 3);

	/* hide and priority on an empty id */
	g_assert_false(lf_item_tooltips_set_hidden(service, "", TRUE));
	g_assert_false(lf_item_tooltips_set_hidden(service, NULL, TRUE));
	g_assert_false(lf_item_tooltips_set_priority(service, "", 1));
	g_assert_false(lf_item_tooltips_is_hidden(service, NULL));
}

/* a section that tries to build another tooltip */
static LfItemTooltips *reentrant_service;
static LfItem *reentrant_item;
static gboolean reentrant_refused;

static void
section_reenter(
	LfTooltipContext *context,
	LrgTooltip       *tooltip,
	gpointer          user_data
){
	g_autoptr(GError) error = NULL;
	LrgTooltip *inner;

	(void)user_data;
	g_assert_true(lf_item_tooltips_get_building(reentrant_service) == tooltip);
	g_assert_true(lf_item_tooltips_get_building_context(reentrant_service) == context);
	g_assert_true(lf_item_tooltips_get_current() == reentrant_service);
	inner = lf_item_tooltips_build(reentrant_service, context, &error);
	reentrant_refused = inner == NULL && g_error_matches(error, LF_ERROR, LF_ERROR_FAILED);
	g_clear_object(&inner);
}

static void
test_reentrancy_and_signal(void)
{
	g_autoptr(LfItemTooltips) service = NULL;
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfItem) item = NULL;
	g_autoptr(LrgTooltip) tooltip = NULL;
	g_autoptr(GError) error = NULL;

	service = lf_item_tooltips_new();
	templates = lf_ti_template_table();
	item = make_weapon(templates, 0, 0);
	reentrant_service = service;
	reentrant_item = item;
	g_assert_null(lf_item_tooltips_get_building(service));
	g_assert_null(lf_item_tooltips_get_current());
	g_assert_true(lf_item_tooltips_add_section(service, "mod.reenter", 10, NULL, section_reenter, NULL, NULL, &error));
	tooltip = build(service, item, NULL);
	g_assert_true(reentrant_refused);
	/* outside a build nothing is being built */
	g_assert_null(lf_item_tooltips_get_building(service));
	g_assert_null(lf_item_tooltips_get_current());
}

static void
on_built(
	LfItemTooltips   *service,
	LfTooltipContext *context,
	LrgTooltip       *tooltip,
	gpointer          user_data
){
	(void)service;
	(*(guint *)user_data)++;
	g_assert_true(LF_IS_TOOLTIP_CONTEXT(context));
	lrg_tooltip_add_line(tooltip, "FROM SIGNAL", LF_TOOLTIP_COLOR_WHITE);
}

static gboolean
hook_adds_line(
	LfHookEvent *event,
	gpointer     user_data
){
	LfItemTooltips *service;
	LrgTooltip *tooltip;

	service = LF_ITEM_TOOLTIPS(user_data);
	tooltip = lf_item_tooltips_get_building(service);
	g_assert_nonnull(tooltip);
	g_assert_cmpint(lf_hook_event_get_point(event), ==, LF_HOOK_ITEM_TOOLTIP);
	g_assert_cmpstr(lf_hook_event_get_string(event, "source"), ==, "inventory");
	g_assert_cmpstr(lf_hook_event_get_string(event, "tier"), ==, "none");
	g_assert_cmpstr(lf_hook_event_get_string(event, "group"), ==, "weapons");
	g_assert_false(lf_hook_event_get_boolean(event, "comparison", TRUE));
	g_assert_cmpint(lf_hook_event_get_int(event, "lines", -1), ==, (gint64)lrg_tooltip_get_n_lines(tooltip));
	lrg_tooltip_add_double_line(tooltip, "Hooked", "yes", LF_TOOLTIP_COLOR_YELLOW, LF_TOOLTIP_COLOR_WHITE);
	return FALSE;
}

static void
test_hook_and_signal(void)
{
	g_autoptr(LfItemTooltips) service = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfItem) item = NULL;
	g_autoptr(LrgTooltip) tooltip = NULL;
	guint built;

	service = lf_item_tooltips_new();
	hooks = lf_hook_bus_new();
	lf_item_tooltips_set_hooks(service, hooks);
	templates = lf_ti_template_table();
	item = make_weapon(templates, 0, 0);
	built = 0;
	lf_hook_bus_connect_full(hooks, LF_HOOK_ITEM_TOOLTIP, "test", hook_adds_line, service, NULL, 0);
	g_signal_connect(service, "built", G_CALLBACK(on_built), &built);
	tooltip = build(service, item, NULL);
	/* the hook's line, then the signal's, after every section */
	g_assert_cmpuint(built, ==, 1);
	g_assert_cmpuint(lrg_tooltip_get_n_lines(tooltip), >, 3);
	g_assert_cmpstr(lrg_tooltip_line_get_left(lrg_tooltip_get_line(tooltip, lrg_tooltip_get_n_lines(tooltip) - 2)),
	                ==, "Hooked");
	g_assert_cmpstr(lrg_tooltip_line_get_left(lrg_tooltip_get_line(tooltip, lrg_tooltip_get_n_lines(tooltip) - 1)),
	                ==, "FROM SIGNAL");
	g_assert_cmpuint(lf_hook_bus_get_handler_count(hooks, LF_HOOK_ITEM_TOOLTIP), ==, 1);
	g_assert_cmpint(lf_hook_point_get_reduction(LF_HOOK_ITEM_TOOLTIP), ==, LF_HOOK_REDUCTION_BROADCAST);
}

/* =========================================================================
 * A script mod adds, edits and removes lines
 * ========================================================================= */

typedef struct {
	LfConfig  *config;
	LfHookBus *hooks;
	LfVfs     *vfs;
	LfModHost *host;
} Fixture;

static void
fixture_setup(
	Fixture       *f,
	gconstpointer  data
){
	g_autofree gchar *arena2 = NULL;

	(void)data;
	arena2 = g_build_filename(g_get_user_data_dir(), "ARENA2", NULL);
	g_assert_cmpint(g_mkdir_with_parents(arena2, 0700), ==, 0);
	f->config = lf_config_new();
	f->hooks = lf_hook_bus_new();
	f->vfs = lf_vfs_new(arena2);
	f->host = lf_mod_host_new(f->config, f->hooks, f->vfs);
}

static void
fixture_teardown(
	Fixture       *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->host);
	g_clear_object(&f->vfs);
	g_clear_object(&f->hooks);
	g_clear_object(&f->config);
}

/* writes a one-file Lua mod and loads it; returns its scripting */
static LrgScripting *
load_lua_mod(
	Fixture     *f,
	const gchar *id,
	const gchar *source
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *root = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *manifest = NULL;
	g_autofree gchar *path = NULL;

	root = g_build_filename(g_get_user_data_dir(), "librefall", "mods", NULL);
	dir = g_build_filename(root, id, NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	manifest = g_strdup_printf("id: %s\nversion: 0.1.0\ntype: script\nentry_point: main.lua\n", id);
	path = g_build_filename(dir, "mod.yaml", NULL);
	g_assert_true(g_file_set_contents(path, manifest, -1, &error));
	g_free(path);
	path = g_build_filename(dir, "main.lua", NULL);
	g_assert_true(g_file_set_contents(path, source, -1, &error));
	lf_mod_host_discover(f->host, &error);
	g_assert_no_error(error);
	g_assert_true(lf_mod_host_load_all(f->host, &error));
	g_assert_no_error(error);
	return LRG_SCRIPTING(lf_mod_host_get_scripting(f->host, id));
}

static gchar *
lua_string(
	LrgScripting *scripting,
	const gchar  *name
){
	GValue value = G_VALUE_INIT;
	gchar *text;

	g_assert_true(lrg_scripting_get_global(scripting, name, &value, NULL));
	text = g_strdup(g_value_get_string(&value));
	g_value_unset(&value);
	return text;
}

static gint64
lua_int(
	LrgScripting *scripting,
	const gchar  *name
){
	GValue value = G_VALUE_INIT;
	gint64 number;

	g_assert_true(lrg_scripting_get_global(scripting, name, &value, NULL));
	number = g_value_get_int64(&value);
	g_value_unset(&value);
	return number;
}

static gboolean
lua_bool(
	LrgScripting *scripting,
	const gchar  *name
){
	GValue value = G_VALUE_INIT;
	gboolean result;

	g_assert_true(lrg_scripting_get_global(scripting, name, &value, NULL));
	result = g_value_get_boolean(&value);
	g_value_unset(&value);
	return result;
}

static const gchar tooltip_mod[] =
	"lf.on('item-tooltip', 'on_tip')\n"
	"function on_tip(ev)\n"
	"  seen_item = lf.tooltip.item()\n"
	"  seen_source = lf.tooltip.source()\n"
	"  seen_comparison = lf.tooltip.is_comparison()\n"
	"  before = lf.tooltip.count()\n"
	"  -- appended lines, a pair, flavour text, a rule\n"
	"  idx_add = lf.tooltip.add_line('Mod line', '#ff8000', 'mod.one')\n"
	"  idx_double = lf.tooltip.add_double_line('Left', 'Right', 'green', '#0070dd', 'mod.two')\n"
	"  lf.tooltip.add_wrapped_line('Some flavour text that wraps.', 'grey', 'mod.flavour')\n"
	"  lf.tooltip.add_separator('mod.rule')\n"
	"  -- next to a built-in section\n"
	"  ins_after = lf.tooltip.insert_after('name', 'After the name', 'yellow', 'mod.after')\n"
	"  ins_before = lf.tooltip.insert_before('slot', 'Before the slot', nil, 'mod.before')\n"
	"  lf.tooltip.insert_double_after('mod.after', 'Pair', 'inserted', 'white', 'red', 'mod.pair')\n"
	"  -- edits\n"
	"  replaced = lf.tooltip.replace('mod.one', 'Edited line', 'red')\n"
	"  recoloured = lf.tooltip.set_color('mod.two', 'gold', 'gold')\n"
	"  lf.tooltip.replace('mod.rule', 'Was a rule')\n"
	"  found = lf.tooltip.find('mod.two')\n"
	"  left_of = lf.tooltip.line_left(found)\n"
	"  right_of = lf.tooltip.line_right(found)\n"
	"  id_of = lf.tooltip.line_id(found)\n"
	"  -- removals: a built-in section's line by id, and one by index\n"
	"  removed_weight = lf.tooltip.remove('weight')\n"
	"  removed_none = lf.tooltip.remove('no.such.line')\n"
	"  -- sections\n"
	"  lf.tooltip.hide_section('price')\n"
	"  hidden_price = lf.tooltip.section_hidden('price')\n"
	"  lf.tooltip.set_section_priority('stack', 10)\n"
	"  sections = lf.tooltip.sections()\n"
	"  after = lf.tooltip.count()\n"
	"end\n";

static void
test_script_mod_edits_lines(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfItemTooltips) service = NULL;
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfItem) item = NULL;
	g_autoptr(LrgTooltip) tooltip = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *source = NULL;
	LrgScripting *scripting;
	LrgTooltipLine *line;
	guint expected_before;

	(void)data;
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(), LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	service = lf_item_tooltips_new();
	lf_item_tooltips_set_hooks(service, f->hooks);
	templates = lf_ti_template_table();
	item = make_weapon(templates, 7, 1);
	/* the built-in lines of this item, before any mod runs */
	{
		g_autoptr(LrgTooltip) plain = NULL;

		plain = build(service, item, NULL);
		expected_before = lrg_tooltip_get_n_lines(plain);
	}
	scripting = load_lua_mod(f, "tooltip-mod", tooltip_mod);

	tooltip = build(service, item, NULL);
	text = lrg_tooltip_to_string(tooltip);
	g_test_message("%s", text);

	/* what the handler saw */
	g_assert_cmpint(lua_int(scripting, "seen_item"), ==, (gint64)lf_item_get_uid(item));
	source = lua_string(scripting, "seen_source");
	g_assert_cmpstr(source, ==, "inventory");
	g_assert_false(lua_bool(scripting, "seen_comparison"));
	g_assert_cmpint(lua_int(scripting, "before"), ==, (gint64)expected_before);

	/* appended lines: the indexes it was given are 1-based and right */
	g_assert_cmpint(lua_int(scripting, "idx_add"), ==, lua_int(scripting, "before") + 1);
	g_assert_cmpint(lua_int(scripting, "idx_double"), ==, lua_int(scripting, "before") + 2);

	/* the edited and recoloured lines */
	line = lrg_tooltip_get_line(tooltip, index_of(tooltip, "mod.one"));
	g_assert_cmpstr(lrg_tooltip_line_get_left(line), ==, "Edited line");
	g_assert_cmpuint(lrg_tooltip_line_get_left_color(line), ==, LF_TOOLTIP_COLOR_RED);
	line = lrg_tooltip_get_line(tooltip, index_of(tooltip, "mod.two"));
	g_assert_cmpstr(lrg_tooltip_line_get_left(line), ==, "Left");
	g_assert_cmpstr(lrg_tooltip_line_get_right(line), ==, "Right");
	g_assert_cmpuint(lrg_tooltip_line_get_left_color(line), ==, LF_TOOLTIP_COLOR_GOLD);
	g_assert_cmpuint(lrg_tooltip_line_get_right_color(line), ==, LF_TOOLTIP_COLOR_GOLD);
	line = lrg_tooltip_get_line(tooltip, index_of(tooltip, "mod.flavour"));
	g_assert_true(lrg_tooltip_line_get_wrap(line));
	/* a rule replaced by text becomes a text line */
	line = lrg_tooltip_get_line(tooltip, index_of(tooltip, "mod.rule"));
	g_assert_cmpint(lrg_tooltip_line_get_kind(line), ==, LRG_TOOLTIP_LINE_TEXT);
	g_assert_cmpstr(lrg_tooltip_line_get_left(line), ==, "Was a rule");

	/* inserted next to the built-ins */
	g_assert_cmpuint(index_of(tooltip, "mod.after"), ==, index_of(tooltip, "name") + 1);
	g_assert_cmpuint(index_of(tooltip, "mod.pair"), ==, index_of(tooltip, "mod.after") + 1);
	g_assert_cmpuint(index_of(tooltip, "mod.before") + 1, ==, index_of(tooltip, "slot"));
	g_assert_cmpint(lrg_tooltip_line_get_kind(lrg_tooltip_get_line(tooltip, index_of(tooltip, "mod.pair"))),
	                ==, LRG_TOOLTIP_LINE_DOUBLE);

	/* what it read back */
	g_assert_cmpint(lua_int(scripting, "found"), >, 0);
	g_free(text);
	text = lua_string(scripting, "left_of");
	g_assert_cmpstr(text, ==, "Left");
	g_free(text);
	text = lua_string(scripting, "right_of");
	g_assert_cmpstr(text, ==, "Right");
	g_free(text);
	text = lua_string(scripting, "id_of");
	g_assert_cmpstr(text, ==, "mod.two");

	/* removals: the weight went, a missing id removed nothing */
	g_assert_cmpint(lua_int(scripting, "removed_weight"), ==, 1);
	g_assert_cmpint(lua_int(scripting, "removed_none"), ==, 0);
	g_assert_cmpint(lrg_tooltip_find_line(tooltip, "weight"), ==, -1);

	/* the price section was hidden for this and every later tooltip */
	g_assert_true(lua_bool(scripting, "hidden_price"));
	g_assert_true(lf_item_tooltips_is_hidden(service, "price"));
	g_assert_cmpint(lrg_tooltip_find_line(tooltip, "price"), >=, 0);   /* already built this time */
	lf_item_tooltips_reset_sections(service);

	g_assert_true(lf_mod_host_unload_mod(f->host, "tooltip-mod"));
	g_assert_cmpuint(lf_hook_bus_get_handler_count(f->hooks, LF_HOOK_ITEM_TOOLTIP), ==, 0);
}

static const gchar bad_input_mod[] =
	"failed = 0\n"
	"succeeded = ''\n"
	"function try(name, ...)\n"
	"  local ok, err = pcall(...)\n"
	"  if ok then succeeded = succeeded .. name .. ' ' else failed = failed + 1 end\n"
	"  return ok, tostring(err)\n"
	"end\n"
	"outside_ok = pcall(lf.tooltip.add_line, 'outside')\n"
	"lf.on('item-tooltip', 'on_tip')\n"
	"function on_tip(ev)\n"
	"  local _, err\n"
	"  _, err_color = try('bad_color', lf.tooltip.add_line, 'x', 'not-a-colour')\n"
	"  try('short_hex', lf.tooltip.add_line, 'x', '#fff')\n"
	"  try('color_type', lf.tooltip.add_line, 'x', 12)\n"
	"  try('text_type', lf.tooltip.add_line, 42)\n"
	"  try('no_args', lf.tooltip.add_line)\n"
	"  try('too_many', lf.tooltip.add_line, 'a', 'white', 'id', 'extra')\n"
	"  try('id_type', lf.tooltip.add_line, 'a', 'white', 5)\n"
	"  try('double_missing', lf.tooltip.add_double_line, 'only left')\n"
	"  _, err_target = try('unknown_target', lf.tooltip.insert_after, 'no.such.id', 'x')\n"
	"  try('index_zero', lf.tooltip.insert_before, 0, 'x')\n"
	"  _, err_index = try('index_big', lf.tooltip.replace, 9999, 'x')\n"
	"  try('target_type', lf.tooltip.set_color, true, 'red')\n"
	"  try('set_color_bad', lf.tooltip.set_color, 'name', 'purple-ish')\n"
	"  try('priority_type', lf.tooltip.set_section_priority, 'price', 'high')\n"
	"  try('hide_type', lf.tooltip.hide_section, 7)\n"
	"  try('line_left_type', lf.tooltip.line_left, 'a')\n"
	"  line_is_nil = (lf.tooltip.line_left(9999) == nil)\n"
	"  find_none = lf.tooltip.find('nothing')\n"
	"  count_after = lf.tooltip.count()\n"
	"end\n";

static void
test_script_mod_bad_input(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfItemTooltips) service = NULL;
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfItem) item = NULL;
	g_autoptr(LrgTooltip) tooltip = NULL;
	g_autoptr(LrgTooltip) plain = NULL;
	LrgScripting *scripting;
	guint expected;

	(void)data;
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(), LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	service = lf_item_tooltips_new();
	lf_item_tooltips_set_hooks(service, f->hooks);
	templates = lf_ti_template_table();
	item = make_weapon(templates, 7, 1);
	plain = build(service, item, NULL);
	expected = lrg_tooltip_get_n_lines(plain);
	scripting = load_lua_mod(f, "bad-tooltip-mod", bad_input_mod);

	/* outside a handler no tooltip is being built: the call fails, nothing crashes */
	g_assert_false(lua_bool(scripting, "outside_ok"));

	tooltip = build(service, item, NULL);
	/* every bad call failed cleanly (16 of them) and added nothing */
	{
		g_autofree gchar *worked = lua_string(scripting, "succeeded");
		g_autofree gchar *color_error = lua_string(scripting, "err_color");
		g_autofree gchar *target_error = lua_string(scripting, "err_target");
		g_autofree gchar *index_error = lua_string(scripting, "err_index");

		g_assert_cmpstr(worked, ==, "");
		g_assert_cmpint(lua_int(scripting, "failed"), ==, 16);
		g_assert_nonnull(strstr(color_error, "not a colour"));
		g_assert_nonnull(strstr(target_error, "no.such.id"));
		g_assert_nonnull(strstr(index_error, "9999"));
	}
	g_assert_cmpint(lua_int(scripting, "count_after"), ==, (gint64)expected);
	g_assert_cmpuint(lrg_tooltip_get_n_lines(tooltip), ==, expected);
	g_assert_cmpint(lua_int(scripting, "find_none"), ==, 0);
	/* an out-of-range line reads as nil */
	g_assert_true(lua_bool(scripting, "line_is_nil"));
	/* the section state was not changed by the bad calls */
	g_assert_false(lf_item_tooltips_is_hidden(service, "price"));
	g_assert_true(lf_mod_host_unload_mod(f->host, "bad-tooltip-mod"));
}

static const gchar raising_mod[] =
	"lf.on('item-tooltip', 'on_tip')\n"
	"function on_tip(ev)\n"
	"  lf.tooltip.add_line('Before the error', 'green', 'mod.before-error')\n"
	"  error('a broken mod')\n"
	"  lf.tooltip.add_line('Never added', 'green', 'mod.after-error')\n"
	"end\n";

static void
test_script_mod_raises(
	Fixture       *f,
	gconstpointer  data
){
	g_autoptr(LfItemTooltips) service = NULL;
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfItem) item = NULL;
	g_autoptr(LrgTooltip) tooltip = NULL;
	g_autoptr(LrgTooltip) again = NULL;

	(void)data;
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(), LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	service = lf_item_tooltips_new();
	lf_item_tooltips_set_hooks(service, f->hooks);
	templates = lf_ti_template_table();
	item = make_weapon(templates, 7, 1);
	load_lua_mod(f, "raising-mod", raising_mod);

	/* the error is reported by the hook bus; the tooltip is still built, with the line made before it */
	g_test_expect_message("Librefall", G_LOG_LEVEL_MESSAGE, "*item-tooltip handler on_tip failed*a broken mod*");
	tooltip = build(service, item, NULL);
	g_test_assert_expected_messages();
	g_assert_cmpint(lrg_tooltip_find_line(tooltip, "mod.before-error"), >=, 0);
	g_assert_cmpint(lrg_tooltip_find_line(tooltip, "mod.after-error"), ==, -1);
	g_assert_cmpint(lrg_tooltip_find_line(tooltip, "name"), ==, 0);
	/* and the service is usable again at once */
	g_test_expect_message("Librefall", G_LOG_LEVEL_MESSAGE, "*item-tooltip handler on_tip failed*");
	again = build(service, item, NULL);
	g_test_assert_expected_messages();
	g_assert_null(lf_item_tooltips_get_building(service));
	g_assert_true(lf_mod_host_unload_mod(f->host, "raising-mod"));
}

/* the built-in tooltip-extras mod: the price per kilogram, the appearance placeholder, price first */
static void
test_builtin_tooltip_extras(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfModHost) host = NULL;
	g_autoptr(LfItemTooltips) service = NULL;
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfItem) sword = NULL;
	g_autoptr(LfItem) gold = NULL;
	g_autoptr(LrgTooltip) tooltip = NULL;
	g_autoptr(LrgTooltip) worn = NULL;
	g_autoptr(LfTooltipContext) context = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *tree = NULL;
	LfModSettings *settings;
	LrgTooltipLine *line;
	gint price;
	gint extra;

	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(), LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	config = lf_config_new();
	hooks = lf_hook_bus_new();
	host = lf_mod_host_new(config, hooks, NULL);
	tree = g_build_filename(LF_DEV_PROJECT_DIR, "data", "mods", NULL);
	lf_mod_host_add_bundled_search_path(host, tree);
	g_assert_cmpuint(lf_mod_host_discover(host, &error), >, 0);
	g_assert_true(lf_mod_host_load_all(host, &error));
	service = lf_item_tooltips_new();
	lf_item_tooltips_set_hooks(service, hooks);
	templates = lf_ti_template_table();
	sword = make_weapon(templates, 7, 1);

	/* off until switched on */
	tooltip = build(service, sword, NULL);
	g_assert_null(find_text(tooltip, "gold per kg"));
	g_clear_object(&tooltip);

	g_assert_true(lf_mod_host_set_builtin_enabled(host, "tooltip-extras", TRUE, &error));
	g_assert_no_error(error);
	tooltip = build(service, sword, NULL);
	/* the price per kilogram sits right under the price line */
	line = find_text(tooltip, " gold per kg");
	g_assert_nonnull(line);
	g_assert_cmpstr(lrg_tooltip_line_get_id(line), ==, "tooltip-extras.per-kg");
	g_assert_cmpuint(index_of(tooltip, "tooltip-extras.per-kg"), ==, index_of(tooltip, "price") + 1);
	g_assert_cmpuint(lrg_tooltip_line_get_left_color(line), ==, LF_TOOLTIP_COLOR_GREY);
	/* value * stack / weight: 780 gold over 1.25 kg */
	g_assert_cmpstr(lrg_tooltip_line_get_left(line), ==, "624.0 gold per kg");
	/* the appearance line is off by default */
	g_assert_null(find_text(tooltip, "Appearance not collected"));
	g_clear_object(&tooltip);

	/* the setting turns the placeholder on, for worn gear only */
	settings = lf_mod_host_get_settings(host);
	g_assert_true(lf_mod_settings_set_text(settings, "tooltip-extras", "appearance", "true", &error));
	tooltip = build(service, sword, NULL);
	g_assert_nonnull(find_text(tooltip, "Appearance not collected"));
	g_clear_object(&tooltip);
	gold = lf_item_new_gold(templates, 50);
	g_assert_nonnull(gold);
	tooltip = build(service, gold, NULL);
	g_assert_null(find_text(tooltip, "Appearance not collected"));
	g_clear_object(&tooltip);

	/* the worn item beside the hovered one is left alone */
	context = lf_tooltip_context_new(NULL, sword, LF_TOOLTIP_SOURCE_PAPER_DOLL);
	lf_tooltip_context_set_comparison(context, TRUE);
	worn = lf_item_tooltips_build(service, context, &error);
	g_assert_no_error(error);
	g_assert_null(find_text(worn, "gold per kg"));
	g_assert_null(find_text(worn, "Appearance not collected"));

	/* price first: the section moves for the tooltips after the setting changed */
	g_assert_true(lf_mod_settings_set_text(settings, "tooltip-extras", "price-first", "true", &error));
	g_clear_object(&tooltip);
	tooltip = build(service, sword, NULL);   /* the hook applies the order... */
	g_clear_object(&tooltip);
	tooltip = build(service, sword, NULL);   /* ...the next tooltip has it */
	price = (gint)index_of(tooltip, "price");
	extra = (gint)index_of(tooltip, "name");
	g_assert_cmpint(price, <, extra);
	/* and back again */
	g_assert_true(lf_mod_settings_set_text(settings, "tooltip-extras", "price-first", "false", &error));
	g_clear_object(&tooltip);
	tooltip = build(service, sword, NULL);
	g_clear_object(&tooltip);
	tooltip = build(service, sword, NULL);
	g_assert_cmpint((gint)index_of(tooltip, "name"), <, (gint)index_of(tooltip, "price"));

	/* switched off, it adds nothing again */
	g_assert_true(lf_mod_host_set_builtin_enabled(host, "tooltip-extras", FALSE, &error));
	g_clear_object(&tooltip);
	tooltip = build(service, sword, NULL);
	g_assert_null(find_text(tooltip, "gold per kg"));
}

/* =========================================================================
 * The windows: hover an item, compare with what is worn
 * ========================================================================= */

typedef struct {
	LfTsWorld    world;
	LfSession   *session;
	LfUiManager *ui;
	LfItemTemplateTable *templates;
} Wt;

static void
wt_setup(
	Wt            *t,
	gconstpointer  data
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;

	(void)data;
	lf_ts_world_setup(&t->world);
	lf_tm_add_m3_data(t->world.arena2);
	saves = g_build_filename(t->world.root, "saves", NULL);
	g_object_set(t->world.config, "debug-seed", 7, "saves-dir", saves, NULL);
	t->session = lf_ts_world_new_session(&t->world);
	options = lf_new_game_options_new_from_config(t->world.config);
	g_assert_true(lf_new_game_start(t->session, options, &error));
	g_assert_no_error(error);
	t->ui = lf_ui_manager_new(t->world.config, t->world.hooks);
	g_assert_true(lf_ui_windows_install(t->ui, t->session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(t->ui, 320, 200);
	t->templates = lf_ti_template_table();
}

static void
wt_teardown(
	Wt            *t,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&t->templates);
	g_clear_object(&t->ui);
	g_clear_object(&t->session);
	lf_ts_world_teardown(&t->world);
}

/* one UI frame */
static void
wt_tick(Wt *t)
{
	lf_ui_manager_update(t->ui, 1.0 / 60.0);
	lf_ui_manager_layout(t->ui, 320, 200);
	lf_ui_manager_update(t->ui, 1.0 / 60.0);
}

/* rests the pointer on the middle of a named frame */
static void
wt_hover(
	Wt          *t,
	const gchar *frame_name
){
	LfUiFrame *frame;
	LfUiRect rect;

	frame = lf_ui_manager_get_frame(t->ui, frame_name);
	g_assert_nonnull(frame);
	g_assert_true(lf_ui_frame_get_rect(frame, &rect));
	lf_ui_item_tooltip_set_pointer(t->ui, rect.x + rect.width * 0.5f, rect.y + rect.height * 0.5f);
	lf_ui_manager_pointer_move(t->ui, rect.x + rect.width * 0.5f, rect.y + rect.height * 0.5f);
	wt_tick(t);
}

static void
test_window_hover_and_compare(
	Wt            *t,
	gconstpointer  data
){
	g_autoptr(LfItem) iron = NULL;
	g_autoptr(LfItem) daedric = NULL;
	g_autofree gchar *text = NULL;
	LfItemTooltips *service;
	LfEntity *player;
	LfItem *shown;
	LfUiRect main_rect;
	LfUiRect other_rect;
	guint count;

	(void)data;
	player = LF_ENTITY(lf_session_get_player(t->session));
	service = lf_item_tooltips_get_for_session(t->session);
	g_assert_nonnull(service);
	g_assert_nonnull(lf_item_tooltips_get_for_session(t->session));
	/* the sections of a session's service are the same built-in set */
	{
		g_auto(GStrv) ids = lf_item_tooltips_get_provider_ids(service);

		g_assert_cmpuint(g_strv_length(ids), ==, 18);
	}

	/* the worn dagger, and a broadsword carried (the starting kit cleared first) */
	lf_equip_table_clear(lf_entity_get_equipment(player));
	lf_item_collection_clear(lf_entity_get_items(player));
	iron = make_weapon(t->templates, 0, 0);
	daedric = make_weapon(t->templates, 7, 9);
	lf_item_collection_add(lf_entity_get_items(player), iron);
	g_assert_cmpint(lf_equip_table_equip(lf_entity_get_equipment(player), iron, NULL), !=, LF_EQUIP_SLOT_NONE);
	lf_item_collection_add(lf_entity_get_items(player), daedric);

	g_assert_true(lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_INVENTORY));
	wt_tick(t);

	/* off by default: hovering shows nothing and the classic info box stays the way */
	wt_hover(t, "InventoryWindowLocalItem0");
	g_assert_null(lf_ui_item_tooltip_get_shown(t->ui, &count));
	g_assert_cmpuint(count, ==, 0);

	/* on: the carried blade's tooltip */
	g_object_set(t->world.config, "ui-item-tooltips", TRUE, NULL);
	wt_hover(t, "InventoryWindowLocalItem0");
	shown = lf_ui_item_tooltip_get_shown(t->ui, &count);
	g_assert_true(shown == daedric);
	g_assert_cmpuint(count, ==, 1);
	g_assert_nonnull(lf_ui_manager_get_frame(t->ui, LF_UI_ITEM_TOOLTIP_NAME));
	text = lf_ui_item_tooltip_get_text(t->ui, 0);
	g_assert_nonnull(strstr(text, "Damage"));
	g_assert_nonnull(strstr(text, "Value: "));
	g_assert_null(strstr(text, "Compared with"));
	g_assert_null(lf_ui_item_tooltip_get_text(t->ui, 1));
	/* on the screen */
	g_assert_true(lf_ui_item_tooltip_get_rect(t->ui, 0, &main_rect));
	g_assert_cmpfloat(main_rect.x, >=, 0.0f);
	g_assert_cmpfloat(main_rect.y, >=, 0.0f);
	g_assert_cmpfloat(main_rect.x + main_rect.width, <=, 320.0f);
	g_assert_cmpfloat(main_rect.y + main_rect.height, <=, 200.0f);

	/* holding the compare key: the worn blade beside it, deltas in the main one */
	lf_item_tooltips_set_compare_held(service, "keyboard", TRUE);
	wt_tick(t);
	shown = lf_ui_item_tooltip_get_shown(t->ui, &count);
	g_assert_true(shown == daedric);
	g_assert_cmpuint(count, ==, 2);
	g_free(text);
	text = lf_ui_item_tooltip_get_text(t->ui, 0);
	g_assert_nonnull(strstr(text, "Compared with"));
	g_free(text);
	text = lf_ui_item_tooltip_get_text(t->ui, 1);
	g_assert_true(g_str_has_prefix(text, "Currently Equipped"));
	g_assert_true(lf_ui_item_tooltip_get_rect(t->ui, 0, &main_rect));
	g_assert_true(lf_ui_item_tooltip_get_rect(t->ui, 1, &other_rect));
	/* neither off screen, and no overlap: side by side with the tops level, or stacked when too wide */
	g_assert_cmpfloat(other_rect.x + other_rect.width, <=, 320.0f);
	g_assert_cmpfloat(other_rect.y + other_rect.height, <=, 200.0f);
	g_assert_cmpfloat(other_rect.x, >=, 0.0f);
	g_assert_true(main_rect.x + main_rect.width <= other_rect.x || other_rect.x + other_rect.width <= main_rect.x ||
	              main_rect.y + main_rect.height <= other_rect.y || other_rect.y + other_rect.height <= main_rect.y);
	if (main_rect.x != other_rect.x)
		g_assert_cmpfloat(main_rect.y, ==, other_rect.y);

	/* letting go brings back the single tooltip */
	lf_item_tooltips_set_compare_held(service, "keyboard", FALSE);
	wt_tick(t);
	lf_ui_item_tooltip_get_shown(t->ui, &count);
	g_assert_cmpuint(count, ==, 1);

	/* a mod's section shows in the window's tooltip, and a hidden built-in one does not */
	{
		g_autoptr(GError) error = NULL;
		guint frame;

		g_assert_true(lf_item_tooltips_add_section(service, "mod.window", 125, "mod", add_marker, "WINDOW LINE",
		                                           NULL, &error));
		lf_item_tooltips_set_hidden(service, "weight", TRUE);
		/* the cached tooltip is rebuilt within half a second (a second of frames) */
		for (frame = 0; frame < 40; frame++)
			wt_tick(t);
		g_free(text);
		text = lf_ui_item_tooltip_get_text(t->ui, 0);
		g_assert_nonnull(strstr(text, "WINDOW LINE"));
		g_assert_null(strstr(text, "Weight"));
	}

	/* pointing away hides it; so does turning the option off */
	{
		LfUiFrame *tabs;
		LfUiRect rect;

		tabs = lf_ui_manager_get_frame(t->ui, "InventoryWindowLocalItem3");
		g_assert_nonnull(tabs);
		g_assert_true(lf_ui_frame_get_rect(tabs, &rect));
		lf_ui_manager_pointer_move(t->ui, rect.x + 1.0f, rect.y + 1.0f);
		wt_tick(t);
		g_assert_null(lf_ui_item_tooltip_get_shown(t->ui, &count));
		g_assert_cmpuint(count, ==, 0);
	}
	wt_hover(t, "InventoryWindowLocalItem0");
	g_assert_nonnull(lf_ui_item_tooltip_get_shown(t->ui, NULL));
	g_object_set(t->world.config, "ui-item-tooltips", FALSE, NULL);
	wt_tick(t);
	g_assert_null(lf_ui_item_tooltip_get_shown(t->ui, &count));
}

static void
test_window_accessory_and_install_twice(
	Wt            *t,
	gconstpointer  data
){
	g_autoptr(LfItem) ring = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *text = NULL;
	LfEntity *player;
	guint count;

	(void)data;
	player = LF_ENTITY(lf_session_get_player(t->session));
	g_object_set(t->world.config, "ui-item-tooltips", TRUE, NULL);
	lf_equip_table_clear(lf_entity_get_equipment(player));
	lf_item_collection_clear(lf_entity_get_items(player));
	ring = make_item(t->templates, LF_ITEM_GROUP_JEWELLERY, 2);
	lf_item_collection_add(lf_entity_get_items(player), ring);
	g_assert_cmpint(lf_equip_table_equip(lf_entity_get_equipment(player), ring, NULL), !=, LF_EQUIP_SLOT_NONE);
	g_assert_true(lf_ui_windows_open(t->ui, LF_UI_WINDOW_KIND_INVENTORY));
	wt_tick(t);

	/* the accessory button of the worn ring */
	{
		g_autofree gchar *name = g_strdup_printf("InventoryWindowAccessory%d", (gint)lf_equip_table_get_slot(
			lf_entity_get_equipment(player), ring));

		wt_hover(t, name);
	}
	g_assert_true(lf_ui_item_tooltip_get_shown(t->ui, &count) == ring);
	g_assert_cmpuint(count, ==, 1);
	text = lf_ui_item_tooltip_get_text(t->ui, 0);
	g_assert_nonnull(strstr(text, "Finger"));

	/* the overlay is installed once per manager */
	g_assert_false(lf_ui_item_tooltip_install(t->ui, t->session, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
}

static void
test_input_action_catalogued(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfKeyBindings) bindings = NULL;
	const gchar * const *keys;
	gboolean enabled;

	/* the option exists and defaults to the classic info box */
	config = lf_config_new();
	g_object_get(config, "ui-item-tooltips", &enabled, NULL);
	g_assert_false(enabled);

	/* the compare action is catalogued and unbound: a pad layer can bind a button to it */
	bindings = lf_key_bindings_new(config);
	g_assert_nonnull(lf_key_bindings_get_label(bindings, "item-tooltip-compare"));
	keys = lf_key_bindings_get_keys(bindings, "item-tooltip-compare");
	g_assert_true(keys == NULL || keys[0] == NULL);
}

/* a section that adds one line */
static void
section_marker(
	LfTooltipContext *context,
	LrgTooltip       *tooltip,
	gpointer          user_data
){
	(void)context;
	(void)user_data;
	lrg_tooltip_add_line(tooltip, "a mod's line", LF_TOOLTIP_COLOR_WHITE);
}

/* how many sections @service builds */
static guint
section_count(LfItemTooltips *service)
{
	g_auto(GStrv) ids = lf_item_tooltips_get_provider_ids(service);

	return g_strv_length(ids);
}

/*
 * test_unload_removes_sections:
 * M21 integration: unloading a mod takes the item tooltip sections it
 * owns out of the session's service (LfModHost's release of a mod), and
 * leaves the built-in ones.
 */
static void
test_unload_removes_sections(
	Wt            *t,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfModHost) host = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	LfItemTooltips *service;
	guint before;

	(void)data;
	if (!lrg_scripting_manager_is_available(lrg_scripting_manager_get_default(), LRG_SCRIPT_LANGUAGE_LUA)) {
		g_test_skip("the lua scripting backend is not built into libregnum");
		return;
	}
	service = lf_item_tooltips_attach(t->session);
	before = section_count(service);
	dir = g_build_filename(g_get_user_data_dir(), "librefall", "mods", "sectioned", NULL);
	g_assert_cmpint(g_mkdir_with_parents(dir, 0700), ==, 0);
	path = g_build_filename(dir, "mod.yaml", NULL);
	g_assert_true(g_file_set_contents(path, "id: sectioned\nversion: 0.1.0\ntype: script\nentry_point: main.lua\n",
	                                  -1, &error));
	g_free(path);
	path = g_build_filename(dir, "main.lua", NULL);
	g_assert_true(g_file_set_contents(path, "-- nothing\n", -1, &error));
	host = lf_mod_host_new(t->world.config, t->world.hooks, NULL);
	lf_mod_host_set_session(host, t->session);
	lf_mod_host_discover(host, &error);
	g_assert_no_error(error);
	g_assert_true(lf_mod_host_load_all(host, &error));
	g_assert_no_error(error);
	g_assert_true(lf_mod_host_is_loaded(host, "sectioned"));

	g_assert_true(lf_item_tooltips_add_section(service, "sectioned.marker", 700, "sectioned", section_marker,
	                                           NULL, NULL, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(section_count(service), ==, before + 1);
	g_assert_true(lf_mod_host_unload_mod(host, "sectioned"));
	g_assert_cmpuint(section_count(service), ==, before);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/item-tooltips/sections/default", test_default_sections);
	g_test_add_func("/item-tooltips/lines/weapon", test_weapon_lines);
	g_test_add_func("/item-tooltips/lines/armor-affixes-flags", test_armor_affixes_and_flags);
	g_test_add_func("/item-tooltips/lines/price-and-quest", test_price_override_and_quest_item);
	g_test_add_func("/item-tooltips/compare/deltas", test_comparison_deltas);
	g_test_add_func("/item-tooltips/compare/modifier-sources", test_compare_modifier_sources);
	g_test_add_func("/item-tooltips/providers/ordering", test_provider_ordering);
	g_test_add_func("/item-tooltips/providers/failures", test_provider_failures);
	g_test_add_func("/item-tooltips/providers/reentrancy", test_reentrancy_and_signal);
	g_test_add_func("/item-tooltips/hook-and-signal", test_hook_and_signal);
	g_test_add("/item-tooltips/script/edits-lines", Fixture, NULL, fixture_setup, test_script_mod_edits_lines,
	           fixture_teardown);
	g_test_add("/item-tooltips/script/bad-input", Fixture, NULL, fixture_setup, test_script_mod_bad_input,
	           fixture_teardown);
	g_test_add_func("/item-tooltips/builtin/tooltip-extras", test_builtin_tooltip_extras);
	g_test_add("/item-tooltips/script/raising-handler", Fixture, NULL, fixture_setup, test_script_mod_raises,
	           fixture_teardown);
	g_test_add("/item-tooltips/window/hover-and-compare", Wt, NULL, wt_setup, test_window_hover_and_compare,
	           wt_teardown);
	g_test_add("/item-tooltips/window/accessory", Wt, NULL, wt_setup, test_window_accessory_and_install_twice,
	           wt_teardown);
	g_test_add_func("/item-tooltips/option-and-action", test_input_action_catalogued);
	g_test_add("/item-tooltips/mods/unload-removes-sections", Wt, NULL, wt_setup, test_unload_removes_sections,
	           wt_teardown);
	return g_test_run();
}
