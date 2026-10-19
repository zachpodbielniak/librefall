/*
 * lf-item-tooltip-sections.c - the built-in sections of an item tooltip
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every section is an #LfTooltipProvider (lf_section_provider_new()), so
 * a mod can hide it (lf_item_tooltips_set_hidden()), move it
 * (lf_item_tooltips_set_priority()) or add lines before and after it.
 * Priorities run 50, 100, ... 950 in steps of 50: equipped header,
 * name, tier, flags, slot and kind, damage and armour, material,
 * durability, enchantments, affixes, sockets, set, requirements,
 * weight, stack, price, comparison.  Lines carry the id of
 * their section ("name", "slot", ...) unless the section names them.
 */

#include "librefall.h"
#include "tooltip/lf-item-tooltips-private.h"

#include <math.h>
#include <string.h>

/* the tier's colour as 0xRRGGBBAA */
static guint32
tier_color(LfItemTier tier)
{
	gfloat r;
	gfloat g;
	gfloat b;

	lf_item_tier_get_color(tier, &r, &g, &b);
	return ((guint32)(CLAMP(r, 0.0f, 1.0f) * 255.0f + 0.5f) << 24) |
	       ((guint32)(CLAMP(g, 0.0f, 1.0f) * 255.0f + 0.5f) << 16) |
	       ((guint32)(CLAMP(b, 0.0f, 1.0f) * 255.0f + 0.5f) << 8) | 0xFFu;
}

/* "long-blade" -> "Long Blade" */
static gchar *
title_of(const gchar *nick)
{
	gchar *text;
	gboolean start;
	gchar *p;

	text = g_strdup(nick != NULL ? nick : "");
	start = TRUE;
	for (p = text; *p != '\0'; p++) {
		if (*p == '-' || *p == '_')
			*p = ' ';
		if (start && g_ascii_islower(*p))
			*p = g_ascii_toupper(*p);
		start = *p == ' ';
	}
	return text;
}

/* a gold amount with a thousands separator: 12,345 */
static gchar *
format_gold(gint64 gold)
{
	g_autofree gchar *plain = NULL;
	GString *out;
	gsize len;
	gsize i;

	plain = g_strdup_printf("%" G_GINT64_FORMAT, gold < 0 ? -gold : gold);
	len = strlen(plain);
	out = g_string_new(gold < 0 ? "-" : "");
	for (i = 0; i < len; i++) {
		if (i > 0 && (len - i) % 3 == 0)
			g_string_append_c(out, ',');
		g_string_append_c(out, plain[i]);
	}
	return g_string_free(out, FALSE);
}

/* --- equipped header (50) --- */

static void
section_equipped(
	LfTooltipContext *context,
	LrgTooltip       *tooltip,
	gpointer          user_data
){
	(void)user_data;
	if (lf_tooltip_context_get_comparison(context))
		lrg_tooltip_add_line(tooltip, "Currently Equipped", LF_TOOLTIP_COLOR_GREY);
}

/* --- name (100) --- */

static void
section_name(
	LfTooltipContext *context,
	LrgTooltip       *tooltip,
	gpointer          user_data
){
	g_autofree gchar *name = NULL;
	LfItem *item;

	(void)user_data;
	item = lf_tooltip_context_get_item(context);
	name = lf_item_get_name(item);
	lrg_tooltip_add_line(tooltip, name, tier_color(lf_item_get_tier(item)));
}

/* --- tier and item level (150) --- */

static void
section_tier(
	LfTooltipContext *context,
	LrgTooltip       *tooltip,
	gpointer          user_data
){
	LfItem *item;
	LfItemTier tier;
	LrgTooltipLine *line;
	g_autofree gchar *level = NULL;

	(void)user_data;
	item = lf_tooltip_context_get_item(context);
	tier = lf_item_get_tier(item);
	if (tier == LF_ITEM_TIER_NONE)
		return;
	if (lf_item_get_item_level(item) > 0)
		level = g_strdup_printf("Item level %d", lf_item_get_item_level(item));
	line = lrg_tooltip_add_double_line(tooltip,
		lf_item_is_cursed(item) && lf_item_is_identified(item) ? "Cursed" : lf_item_tier_get_label(tier),
		level != NULL ? level : "", tier_color(tier), LF_TOOLTIP_COLOR_GREY);
	if (lf_item_is_cursed(item) && lf_item_is_identified(item))
		lrg_tooltip_line_set_colors(line, LF_TOOLTIP_COLOR_RED, LF_TOOLTIP_COLOR_GREY);
	if (!lf_item_is_identified(item))
		lrg_tooltip_add_line(tooltip, "Unidentified", LF_TOOLTIP_COLOR_RED);
}

/* --- quest, unique and marks (200) --- */

static void
section_flags(
	LfTooltipContext *context,
	LrgTooltip       *tooltip,
	gpointer          user_data
){
	LfItem *item;

	(void)user_data;
	item = lf_tooltip_context_get_item(context);
	if (lf_item_get_group(item) == LF_ITEM_GROUP_QUEST_ITEMS || lf_item_get_quest_uid(item) != 0)
		lrg_tooltip_add_line(tooltip, "Quest Item", LF_TOOLTIP_COLOR_YELLOW);
	if (lf_item_is_artifact(item) || lf_item_get_legendary(item) != NULL)
		lrg_tooltip_add_line(tooltip, "Unique", LF_TOOLTIP_COLOR_WHITE);
	if (lf_item_is_locked(item))
		lrg_tooltip_add_line(tooltip, "Locked", LF_TOOLTIP_COLOR_GREY);
	if (lf_item_is_junk(item))
		lrg_tooltip_add_line(tooltip, "Marked as junk", LF_TOOLTIP_COLOR_GREY);
}

/* --- slot and kind (250) --- */

/* where an item is worn, as WoW words it; NULL when it is not worn */
static const gchar *
slot_label(LfItem *item)
{
	if (lf_item_is_two_handed(item))
		return "Two-Hand";
	if (lf_item_is_shield(item))
		return "Off Hand";
	switch (lf_item_get_equip_slot(item)) {
	case LF_EQUIP_SLOT_AMULET0:
	case LF_EQUIP_SLOT_AMULET1:
		return "Neck";
	case LF_EQUIP_SLOT_BRACELET0:
	case LF_EQUIP_SLOT_BRACELET1:
	case LF_EQUIP_SLOT_BRACER0:
	case LF_EQUIP_SLOT_BRACER1:
		return "Wrist";
	case LF_EQUIP_SLOT_RING0:
	case LF_EQUIP_SLOT_RING1:
		return "Finger";
	case LF_EQUIP_SLOT_MARK0:
	case LF_EQUIP_SLOT_MARK1:
		return "Mark";
	case LF_EQUIP_SLOT_CRYSTAL0:
	case LF_EQUIP_SLOT_CRYSTAL1:
		return "Crystal";
	case LF_EQUIP_SLOT_HEAD:
		return "Head";
	case LF_EQUIP_SLOT_RIGHT_ARM:
	case LF_EQUIP_SLOT_LEFT_ARM:
		return "Shoulder";
	case LF_EQUIP_SLOT_CLOAK1:
	case LF_EQUIP_SLOT_CLOAK2:
		return "Back";
	case LF_EQUIP_SLOT_CHEST_CLOTHES:
	case LF_EQUIP_SLOT_CHEST_ARMOR:
		return "Chest";
	case LF_EQUIP_SLOT_RIGHT_HAND:
		return "One-Hand";
	case LF_EQUIP_SLOT_GLOVES:
		return "Hands";
	case LF_EQUIP_SLOT_LEFT_HAND:
		return "Off Hand";
	case LF_EQUIP_SLOT_LEGS_ARMOR:
	case LF_EQUIP_SLOT_LEGS_CLOTHES:
		return "Legs";
	case LF_EQUIP_SLOT_FEET:
		return "Feet";
	default:
		return NULL;
	}
}

/* what the item is: the weapon's kind, or the group's name */
static gchar *
kind_label(LfItem *item)
{
	switch (lf_item_get_group(item)) {
	case LF_ITEM_GROUP_WEAPONS:
		switch (lf_item_get_weapon_type(item)) {
		case LF_WEAPON_TYPE_LONG_BLADE:
		case LF_WEAPON_TYPE_LONG_BLADE_MAGIC:
			return g_strdup("Sword");
		case LF_WEAPON_TYPE_STAFF:
		case LF_WEAPON_TYPE_STAFF_MAGIC:
			return g_strdup("Staff");
		case LF_WEAPON_TYPE_DAGGER:
		case LF_WEAPON_TYPE_DAGGER_MAGIC:
			return g_strdup("Dagger");
		case LF_WEAPON_TYPE_MACE:
		case LF_WEAPON_TYPE_MACE_MAGIC:
			return g_strdup("Mace");
		case LF_WEAPON_TYPE_FLAIL:
		case LF_WEAPON_TYPE_FLAIL_MAGIC:
			return g_strdup("Flail");
		case LF_WEAPON_TYPE_WARHAMMER:
		case LF_WEAPON_TYPE_WARHAMMER_MAGIC:
			return g_strdup("Warhammer");
		case LF_WEAPON_TYPE_BATTLEAXE:
		case LF_WEAPON_TYPE_BATTLEAXE_MAGIC:
			return g_strdup("Axe");
		case LF_WEAPON_TYPE_BOW:
			return g_strdup("Bow");
		default:
			return g_strdup("Weapon");
		}
	case LF_ITEM_GROUP_ARMOR:
		return g_strdup(lf_item_is_shield(item) ? "Shield" : "Armor");
	case LF_ITEM_GROUP_MENS_CLOTHING:
	case LF_ITEM_GROUP_WOMENS_CLOTHING:
		return g_strdup("Clothing");
	case LF_ITEM_GROUP_JEWELLERY:
		return g_strdup("Jewellery");
	case LF_ITEM_GROUP_MAGIC_ITEMS:
		return g_strdup("Magic item");
	case LF_ITEM_GROUP_ARTIFACTS:
		return g_strdup("Artifact");
	case LF_ITEM_GROUP_GEMS:
		return g_strdup("Gem");
	case LF_ITEM_GROUP_BOOKS:
		return g_strdup("Book");
	case LF_ITEM_GROUP_MAPS:
		return g_strdup("Map");
	case LF_ITEM_GROUP_DRUGS:
		return g_strdup("Consumable");
	case LF_ITEM_GROUP_QUEST_ITEMS:
		return g_strdup("Quest");
	case LF_ITEM_GROUP_CURRENCY:
		return g_strdup("Currency");
	case LF_ITEM_GROUP_PLANT_INGREDIENTS1:
	case LF_ITEM_GROUP_PLANT_INGREDIENTS2:
	case LF_ITEM_GROUP_CREATURE_INGREDIENTS1:
	case LF_ITEM_GROUP_CREATURE_INGREDIENTS2:
	case LF_ITEM_GROUP_CREATURE_INGREDIENTS3:
	case LF_ITEM_GROUP_MISCELLANEOUS_INGREDIENTS1:
	case LF_ITEM_GROUP_MISCELLANEOUS_INGREDIENTS2:
	case LF_ITEM_GROUP_METAL_INGREDIENTS:
		return g_strdup("Reagent");
	case LF_ITEM_GROUP_RELIGIOUS_ITEMS:
		return g_strdup("Religious item");
	case LF_ITEM_GROUP_DEEDS:
		return g_strdup("Deed");
	case LF_ITEM_GROUP_TRANSPORTATION:
		return g_strdup("Transport");
	default:
		return g_strdup("Miscellaneous");
	}
}

static void
section_slot(
	LfTooltipContext *context,
	LrgTooltip       *tooltip,
	gpointer          user_data
){
	g_autofree gchar *kind = NULL;
	const gchar *slot;
	LfItem *item;

	(void)user_data;
	item = lf_tooltip_context_get_item(context);
	kind = kind_label(item);
	slot = slot_label(item);
	if (slot != NULL)
		lrg_tooltip_add_double_line(tooltip, slot, kind, LF_TOOLTIP_COLOR_WHITE, LF_TOOLTIP_COLOR_WHITE);
	else
		lrg_tooltip_add_line(tooltip, kind, LF_TOOLTIP_COLOR_WHITE);
}

/* --- damage and armour (300) --- */

static void
section_stats(
	LfTooltipContext *context,
	LrgTooltip       *tooltip,
	gpointer          user_data
){
	g_autofree gchar *text = NULL;
	LfItem *item;

	(void)user_data;
	item = lf_tooltip_context_get_item(context);
	if (lf_item_is_weapon(item)) {
		gint low;
		gint high;

		low = lf_formulas_weapon_min_damage(item);
		high = lf_formulas_weapon_max_damage(item);
		if (high > 0) {
			text = g_strdup_printf("%d - %d Damage", low, high);
			lrg_tooltip_add_line(tooltip, text, LF_TOOLTIP_COLOR_WHITE);
		}
	} else if (lf_item_get_armor_value(item) > 0) {
		text = g_strdup_printf("%d Armor", lf_item_get_armor_value(item));
		lrg_tooltip_add_line(tooltip, text, LF_TOOLTIP_COLOR_WHITE);
	}
}

/* --- material (350) --- */

static const gchar *const material_names[] = {
	"Iron", "Steel", "Silver", "Elven", "Dwarven", "Mithril", "Adamantium", "Ebony", "Orcish", "Daedric"
};

/* armour materials are DFU's 0x0000 leather, 0x0100 chain, then 0x0200 + n * 0x100 */
static const gchar *
material_name(LfItem *item)
{
	gint material;

	material = lf_item_get_material(item);
	if (material < 0)
		return NULL;
	if (lf_item_get_group(item) == LF_ITEM_GROUP_WEAPONS)
		return material < (gint)G_N_ELEMENTS(material_names) ? material_names[material] : NULL;
	if (lf_item_get_group(item) == LF_ITEM_GROUP_ARMOR) {
		gint index;

		if (material == 0)
			return "Leather";
		if (material == 0x100)
			return "Chain";
		index = (material >> 8) - 2;
		if (index >= 0 && index < (gint)G_N_ELEMENTS(material_names))
			return material_names[index];
	}
	return NULL;
}

static void
section_material(
	LfTooltipContext *context,
	LrgTooltip       *tooltip,
	gpointer          user_data
){
	g_autofree gchar *text = NULL;
	const gchar *name;

	(void)user_data;
	name = material_name(lf_tooltip_context_get_item(context));
	if (name == NULL)
		return;
	text = g_strdup_printf("Material: %s", name);
	lrg_tooltip_add_line(tooltip, text, LF_TOOLTIP_COLOR_WHITE);
}

/* --- durability (400) --- */

static void
section_condition(
	LfTooltipContext *context,
	LrgTooltip       *tooltip,
	gpointer          user_data
){
	g_autofree gchar *text = NULL;
	LfItem *item;
	gint max;
	gint now;

	(void)user_data;
	item = lf_tooltip_context_get_item(context);
	max = lf_item_get_max_condition(item);
	now = lf_item_get_condition(item);
	if (max <= 0)
		return;
	text = g_strdup_printf("Durability %d / %d", now, max);
	/* a quarter or less is shown in red, as WoW's broken gear warning */
	lrg_tooltip_add_line(tooltip, text, now * 4 <= max ? LF_TOOLTIP_COLOR_RED : LF_TOOLTIP_COLOR_WHITE);
}

/* --- enchantments and spell effects (450) --- */

static void
section_magic(
	LfTooltipContext *context,
	LrgTooltip       *tooltip,
	gpointer          user_data
){
	g_autoptr(GPtrArray) settings = NULL;
	LfEffectRegistry *registry;
	LfSession *session;
	LfMagic *magic;
	LfItem *item;
	guint i;

	(void)user_data;
	item = lf_tooltip_context_get_item(context);
	/* an unidentified item keeps its magic secret, as the name does */
	if (!lf_item_is_identified(item))
		return;
	session = lf_tooltip_context_get_session(context);
	magic = session != NULL ? lf_session_get_magic(session) : NULL;
	registry = magic != NULL ? lf_magic_get_registry(magic) : NULL;
	/* the effect registry names the enchantments; without one (no session) only the fact shows */
	if (registry == NULL) {
		if (lf_item_is_enchanted(item))
			lrg_tooltip_add_line(tooltip, "Enchanted", LF_TOOLTIP_COLOR_GREEN);
	} else {
		settings = lf_enchant_get_item_settings(item, registry);
		for (i = 0; settings != NULL && i < settings->len; i++) {
			LfEnchantmentSettings *entry;
			g_autofree gchar *text = NULL;
			const gchar *primary;

			entry = (LfEnchantmentSettings *)g_ptr_array_index(settings, i);
			primary = entry->primary_display_name != NULL ? entry->primary_display_name : entry->effect_key;
			if (primary == NULL || primary[0] == '\0')
				continue;
			if (entry->secondary_display_name != NULL && entry->secondary_display_name[0] != '\0')
				text = g_strdup_printf("%s: %s", primary, entry->secondary_display_name);
			else
				text = g_strdup(primary);
			lrg_tooltip_add_line(tooltip, text, LF_TOOLTIP_COLOR_GREEN);
		}
	}
	if (lf_item_get_poison(item) != LF_POISON_NONE) {
		g_autofree gchar *kind = NULL;
		g_autofree gchar *text = NULL;

		kind = title_of(lf_enum_to_nick(LF_TYPE_POISON, (gint)lf_item_get_poison(item)));
		text = g_strdup_printf("Coated with %s", kind);
		lrg_tooltip_add_line(tooltip, text, LF_TOOLTIP_COLOR_RED);
	}
}

/* --- affixes (500) --- */

static gchar *
affix_text(
	LfAffixKind kind,
	gint        param,
	gint        value
){
	g_autofree gchar *name = NULL;

	switch (kind) {
	case LF_AFFIX_KIND_DAMAGE:
		return g_strdup_printf("%+d%% damage", value);
	case LF_AFFIX_KIND_ARMOR:
		return g_strdup_printf("%+d armour", value);
	case LF_AFFIX_KIND_ATTRIBUTE:
		name = title_of(lf_enum_to_nick(LF_TYPE_ATTRIBUTE, param));
		return g_strdup_printf("%+d %s", value, name);
	case LF_AFFIX_KIND_SKILL:
		name = title_of(lf_enum_to_nick(LF_TYPE_SKILL, param));
		return g_strdup_printf("%+d %s", value, name);
	case LF_AFFIX_KIND_LIGHTNESS:
		return g_strdup_printf("%d%% lighter", value);
	case LF_AFFIX_KIND_DURABILITY:
		return g_strdup_printf("%+d%% durability", value);
	case LF_AFFIX_KIND_RESISTANCE:
		name = title_of(lf_enum_to_nick(LF_TYPE_RESIST_ELEMENT, param));
		return g_strdup_printf("%+d %s resistance", value, name);
	case LF_AFFIX_KIND_WORTH:
	default:
		return g_strdup_printf("%+d%% worth", value);
	}
}

static void
section_affixes(
	LfTooltipContext *context,
	LrgTooltip       *tooltip,
	gpointer          user_data
){
	LfItem *item;
	guint i;

	(void)user_data;
	item = lf_tooltip_context_get_item(context);
	if (!lf_item_is_identified(item))
		return;
	for (i = 0; i < lf_item_get_affix_count(item); i++) {
		g_autofree gchar *text = NULL;
		const gchar *source;
		LfAffixKind kind;
		gint param;
		gint value;

		lf_item_get_affix(item, i, &kind, NULL, &param, &value, &source);
		/* the tier's own worth is the quality, not a line (as the classic text) */
		if (g_strcmp0(source, "tier") == 0)
			continue;
		text = affix_text(kind, param, value);
		lrg_tooltip_add_line(tooltip, text, value < 0 ? LF_TOOLTIP_COLOR_RED : LF_TOOLTIP_COLOR_GREEN);
	}
	if (lf_item_get_hone(item) > 0) {
		g_autofree gchar *text = g_strdup_printf("Honed +%d", lf_item_get_hone(item));

		lrg_tooltip_add_line(tooltip, text, LF_TOOLTIP_COLOR_GREEN);
	}
}

/* --- sockets (520) --- */

static void
section_sockets(
	LfTooltipContext *context,
	LrgTooltip       *tooltip,
	gpointer          user_data
){
	LfItem *item;
	guint i;

	(void)user_data;
	item = lf_tooltip_context_get_item(context);
	if (!lf_item_is_identified(item))
		return;
	for (i = 0; i < lf_item_get_socket_count(item); i++) {
		g_autofree gchar *gem = NULL;
		g_autofree gchar *text = NULL;
		const gchar *id;

		id = lf_item_get_socket(item, i);
		if (id != NULL && id[0] != '\0') {
			gem = title_of(id);
			text = g_strdup(gem);
			lrg_tooltip_add_line(tooltip, text, LF_TOOLTIP_COLOR_WHITE);
		} else {
			lrg_tooltip_add_line(tooltip, "Empty Socket", LF_TOOLTIP_COLOR_GREY);
		}
	}
}

/* --- set (540) --- */

static void
section_set(
	LfTooltipContext *context,
	LrgTooltip       *tooltip,
	gpointer          user_data
){
	g_autofree gchar *text = NULL;
	const gchar *set_id;
	const gchar *name;
	LfSession *session;
	LfGear *gear;
	LfItem *item;
	guint worn;

	(void)user_data;
	item = lf_tooltip_context_get_item(context);
	set_id = lf_item_get_set_id(item);
	if (set_id == NULL || !lf_item_is_identified(item))
		return;
	session = lf_tooltip_context_get_session(context);
	gear = session != NULL ? lf_gear_get_for_session(session) : NULL;
	name = gear != NULL ? lf_gear_table_get_set_name(lf_gear_get_table(gear), set_id) : NULL;
	worn = 0;
	if (gear != NULL && lf_session_get_player(session) != NULL)
		worn = lf_gear_count_set_pieces(gear, LF_ENTITY(lf_session_get_player(session)), set_id);
	if (worn > 0)
		text = g_strdup_printf("Set: %s (%u worn)", name != NULL ? name : set_id, worn);
	else
		text = g_strdup_printf("Set: %s", name != NULL ? name : set_id);
	lrg_tooltip_add_line(tooltip, text, LF_TOOLTIP_COLOR_YELLOW);

	/* the set's bonus line per tier: green once the worn pieces reach it
	 * (an unworn set shows them all grey) */
	if (gear != NULL) {
		guint count;
		guint i;

		count = lf_gear_get_set_bonus_count(gear, set_id);
		for (i = 0; i < count; i++) {
			g_autofree gchar *bonus = NULL;
			g_autofree gchar *line = NULL;
			gint pieces;

			bonus = lf_gear_describe_set_bonus(gear, set_id, i, &pieces);
			if (bonus == NULL)
				continue;
			line = g_strdup_printf("(%d) %s", pieces, bonus);
			lrg_tooltip_add_line(tooltip, line, worn >= (guint)pieces ? LF_TOOLTIP_COLOR_GREEN : LF_TOOLTIP_COLOR_GREY);
		}
	}
}

/* --- requirements (600) --- */

static void
section_requirements(
	LfTooltipContext *context,
	LrgTooltip       *tooltip,
	gpointer          user_data
){
	LfSession *session;
	LfPlayer *player;
	LfCareer *career;
	LfItem *item;
	guint bit;

	(void)user_data;
	item = lf_tooltip_context_get_item(context);
	session = lf_tooltip_context_get_session(context);
	player = session != NULL ? lf_session_get_player(session) : NULL;
	career = player != NULL ? lf_entity_get_career(LF_ENTITY(player)) : NULL;
	if (career == NULL || !lf_item_is_weapon(item))
		return;
	/* a class forbidden a weapon group, or a weapon material (DFU's
	 * ForbiddenProficiencies and ForbiddenMaterials), is shown in red */
	bit = lf_formulas_weapon_template_proficiency(lf_item_get_template_index(item));
	if (bit != 0 && (career->forbidden_proficiencies & bit) != 0)
		lrg_tooltip_add_line(tooltip, "Your class is forbidden this weapon", LF_TOOLTIP_COLOR_RED);
	if (lf_item_get_material(item) >= 0 && lf_item_get_material(item) < 31 &&
	    (career->forbidden_materials & (1u << lf_item_get_material(item))) != 0) {
		g_autofree gchar *text = NULL;
		const gchar *name;

		name = material_name(item);
		text = g_strdup_printf("Your class is forbidden %s weapons", name != NULL ? name : "this material");
		lrg_tooltip_add_line(tooltip, text, LF_TOOLTIP_COLOR_RED);
	}
}

/* --- weight (800) --- */

static void
section_weight(
	LfTooltipContext *context,
	LrgTooltip       *tooltip,
	gpointer          user_data
){
	g_autofree gchar *text = NULL;
	gdouble weight;

	(void)user_data;
	weight = lf_item_get_weight(lf_tooltip_context_get_item(context));
	if (weight <= 0.0)
		return;
	text = g_strdup_printf("%.2f kg", weight);
	lrg_tooltip_add_double_line(tooltip, "Weight", text, LF_TOOLTIP_COLOR_GREY, LF_TOOLTIP_COLOR_WHITE);
}

/* --- stack (850) --- */

static void
section_stack(
	LfTooltipContext *context,
	LrgTooltip       *tooltip,
	gpointer          user_data
){
	g_autofree gchar *text = NULL;
	LfItem *item;

	(void)user_data;
	item = lf_tooltip_context_get_item(context);
	if (lf_item_get_stack_count(item) <= 1 || lf_item_get_group(item) == LF_ITEM_GROUP_CURRENCY)
		return;
	text = g_strdup_printf("%d", lf_item_get_stack_count(item));
	lrg_tooltip_add_double_line(tooltip, "Stack", text, LF_TOOLTIP_COLOR_GREY, LF_TOOLTIP_COLOR_WHITE);
}

/* --- value and price (900) --- */

static void
section_price(
	LfTooltipContext *context,
	LrgTooltip       *tooltip,
	gpointer          user_data
){
	g_autofree gchar *amount = NULL;
	g_autofree gchar *text = NULL;
	const gchar *label;
	LrgTooltipLine *line;
	LfItem *item;
	gint64 gold;
	gint price;

	(void)user_data;
	item = lf_tooltip_context_get_item(context);
	if (lf_item_get_group(item) == LF_ITEM_GROUP_CURRENCY)
		return;
	price = lf_tooltip_context_get_price(context, &label);
	if (price >= 0) {
		gold = price;
		if (label == NULL || label[0] == '\0')
			label = "Sell Price";
	} else {
		gold = (gint64)lf_item_get_value(item) * (gint64)MAX(lf_item_get_stack_count(item), 1);
		label = "Value";
	}
	amount = format_gold(gold);
	text = g_strdup_printf("%s: %s gold", label, amount);
	line = lrg_tooltip_add_icon_line(tooltip, "coin", text, LF_TOOLTIP_COLOR_GOLD);
	lrg_tooltip_line_set_id(line, "price");
}

/* --- comparison deltas (950) --- */

/* one signed difference as a double line; zero adds nothing */
static void
add_delta(
	LrgTooltip  *tooltip,
	const gchar *label,
	gdouble      delta,
	gboolean     higher_is_better,
	const gchar *unit,
	gint         decimals
){
	g_autofree gchar *text = NULL;
	gdouble limit;
	gboolean good;

	limit = decimals > 0 ? 0.5 / pow(10.0, decimals) : 0.5;
	if (fabs(delta) < limit)
		return;
	text = g_strdup_printf("%+.*f%s", decimals, delta, unit);
	good = higher_is_better ? delta > 0.0 : delta < 0.0;
	lrg_tooltip_add_double_line(tooltip, label, text, LF_TOOLTIP_COLOR_GREY,
	                            good ? LF_TOOLTIP_COLOR_GREEN : LF_TOOLTIP_COLOR_RED);
}

static void
section_compare(
	LfTooltipContext *context,
	LrgTooltip       *tooltip,
	gpointer          user_data
){
	g_autofree gchar *other_name = NULL;
	g_autofree gchar *title = NULL;
	LfItem *item;
	LfItem *other;

	(void)user_data;
	item = lf_tooltip_context_get_item(context);
	other = lf_tooltip_context_get_compare_item(context);
	if (other == NULL)
		return;
	other_name = lf_item_get_name(other);
	title = g_strdup_printf("Compared with %s", other_name);
	lrg_tooltip_add_spacer(tooltip);
	/* wrapped, so a long name never widens the tooltip past what it shows */
	lrg_tooltip_add_wrapped_line(tooltip, title, LF_TOOLTIP_COLOR_GREY);
	if (lf_item_is_weapon(item) && lf_item_is_weapon(other)) {
		gdouble mine;
		gdouble theirs;

		mine = (lf_formulas_weapon_min_damage(item) + lf_formulas_weapon_max_damage(item)) / 2.0;
		theirs = (lf_formulas_weapon_min_damage(other) + lf_formulas_weapon_max_damage(other)) / 2.0;
		add_delta(tooltip, "Damage", mine - theirs, TRUE, "", 1);
	}
	add_delta(tooltip, "Armor", (gdouble)(lf_item_get_armor_value(item) - lf_item_get_armor_value(other)),
	          TRUE, "", 0);
	add_delta(tooltip, "Durability", (gdouble)(lf_item_get_max_condition(item) - lf_item_get_max_condition(other)),
	          TRUE, "", 0);
	add_delta(tooltip, "Weight", lf_item_get_weight(item) - lf_item_get_weight(other), FALSE, " kg", 2);
	add_delta(tooltip, "Value", (gdouble)lf_item_get_value(item) - (gdouble)lf_item_get_value(other),
	          TRUE, " gold", 0);
}

/* --- registration --- */

/*
 * section_appearance:
 * M21 integration (U21.2 -> U21.3): "Appearance collected" or
 * "Appearance not collected" (lf_transmog_describe_item(), translated)
 * for a wearable item while the appearance collection runs
 * (transmog.enabled); no line without a session's LfTransmog, for an
 * item without an appearance, or on the worn item shown beside the
 * hovered one (it is worn, so collected).
 */
#define APPEARANCE_COLOR (0xA335EEFFu)

static void
section_appearance(
	LfTooltipContext *context,
	LrgTooltip       *tooltip,
	gpointer          user_data
){
	g_autofree gchar *text = NULL;
	LfSession *session;
	LfTransmog *transmog;

	(void)user_data;
	if (lf_tooltip_context_get_comparison(context))
		return;
	session = lf_tooltip_context_get_session(context);
	transmog = session != NULL ? lf_transmog_get_for_session(session) : NULL;
	if (transmog == NULL)
		return;
	text = lf_transmog_describe_item(transmog, lf_tooltip_context_get_item(context));
	if (text != NULL)
		lrg_tooltip_add_line(tooltip, text, APPEARANCE_COLOR);
}

typedef struct {
	const gchar          *id;
	gint                  priority;
	LfTooltipSectionFunc  func;
} Builtin;

static const Builtin builtins[] = {
	{ "equipped",     50, section_equipped },
	{ "name",        100, section_name },
	{ "tier",        150, section_tier },
	{ "flags",       200, section_flags },
	{ "slot",        250, section_slot },
	{ "stats",       300, section_stats },
	{ "material",    350, section_material },
	{ "condition",   400, section_condition },
	{ "magic",       450, section_magic },
	{ "affixes",     500, section_affixes },
	{ "sockets",     520, section_sockets },
	{ "set",         540, section_set },
	{ "appearance",  560, section_appearance },
	{ "requirements", 600, section_requirements },
	{ "weight",      800, section_weight },
	{ "stack",       850, section_stack },
	{ "price",       900, section_price },
	{ "compare",     950, section_compare }
};

void
lf_item_tooltips_register_builtin(LfItemTooltips *self)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS(builtins); i++) {
		g_autoptr(GError) error = NULL;

		if (!lf_item_tooltips_add_section(self, builtins[i].id, builtins[i].priority, NULL,
		                                  builtins[i].func, NULL, NULL, &error))
			g_warning("tooltip section '%s': %s", builtins[i].id, error->message);
	}
}
