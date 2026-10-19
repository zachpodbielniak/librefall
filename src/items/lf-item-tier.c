/*
 * lf-item-tier.c - gear tiers and affix kinds (M11)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M11 unit U11.1.  The enums' registrations and the tiers' colours
 * (World of Warcraft's item quality colours) and labels.
 */

#include "librefall.h"

G_DEFINE_ENUM_TYPE(LfItemTier, lf_item_tier,
	G_DEFINE_ENUM_VALUE(LF_ITEM_TIER_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_ITEM_TIER_POOR, "poor"),
	G_DEFINE_ENUM_VALUE(LF_ITEM_TIER_COMMON, "common"),
	G_DEFINE_ENUM_VALUE(LF_ITEM_TIER_UNCOMMON, "uncommon"),
	G_DEFINE_ENUM_VALUE(LF_ITEM_TIER_RARE, "rare"),
	G_DEFINE_ENUM_VALUE(LF_ITEM_TIER_EPIC, "epic"),
	G_DEFINE_ENUM_VALUE(LF_ITEM_TIER_LEGENDARY, "legendary"),
	G_DEFINE_ENUM_VALUE(LF_ITEM_TIER_ARTIFACT, "artifact"))

G_DEFINE_ENUM_TYPE(LfAffixKind, lf_affix_kind,
	G_DEFINE_ENUM_VALUE(LF_AFFIX_KIND_DAMAGE, "damage"),
	G_DEFINE_ENUM_VALUE(LF_AFFIX_KIND_ARMOR, "armor"),
	G_DEFINE_ENUM_VALUE(LF_AFFIX_KIND_ATTRIBUTE, "attribute"),
	G_DEFINE_ENUM_VALUE(LF_AFFIX_KIND_SKILL, "skill"),
	G_DEFINE_ENUM_VALUE(LF_AFFIX_KIND_LIGHTNESS, "lightness"),
	G_DEFINE_ENUM_VALUE(LF_AFFIX_KIND_DURABILITY, "durability"),
	G_DEFINE_ENUM_VALUE(LF_AFFIX_KIND_WORTH, "worth"),
	G_DEFINE_ENUM_VALUE(LF_AFFIX_KIND_RESISTANCE, "resistance"))

G_DEFINE_ENUM_TYPE(LfGearSource, lf_gear_source,
	G_DEFINE_ENUM_VALUE(LF_GEAR_SOURCE_CORPSE, "corpse"),
	G_DEFINE_ENUM_VALUE(LF_GEAR_SOURCE_TREASURE, "treasure"),
	G_DEFINE_ENUM_VALUE(LF_GEAR_SOURCE_BOSS, "boss"),
	G_DEFINE_ENUM_VALUE(LF_GEAR_SOURCE_SCRIPT, "script"))

/* the quality colours as 0xRRGGBB, by tier */
static const guint32 tier_colors[LF_ITEM_TIER_COUNT] = {
	0xffffff,   /* none: the classic text colour */
	0x9d9d9d,   /* poor */
	0xffffff,   /* common */
	0x1eff00,   /* uncommon */
	0x0070dd,   /* rare */
	0xa335ee,   /* epic */
	0xff8000,   /* legendary */
	0xe6cc80    /* artifact */
};

static const gchar * const tier_labels[LF_ITEM_TIER_COUNT] = {
	"", "Poor", "Common", "Uncommon", "Rare", "Epic", "Legendary", "Artifact"
};

void
lf_item_tier_get_color(
	LfItemTier  tier,
	gfloat     *out_r,
	gfloat     *out_g,
	gfloat     *out_b
){
	guint32 rgb;

	rgb = (guint)tier < LF_ITEM_TIER_COUNT ? tier_colors[tier] : tier_colors[0];
	if (out_r != NULL)
		*out_r = (gfloat)((rgb >> 16) & 0xffu) / 255.0f;
	if (out_g != NULL)
		*out_g = (gfloat)((rgb >> 8) & 0xffu) / 255.0f;
	if (out_b != NULL)
		*out_b = (gfloat)(rgb & 0xffu) / 255.0f;
}

const gchar *
lf_item_tier_get_label(LfItemTier tier)
{
	return (guint)tier < LF_ITEM_TIER_COUNT ? tier_labels[tier] : "";
}

gboolean
lf_item_tier_from_nick(
	const gchar *nick,
	LfItemTier  *out_tier
){
	gint value;

	g_return_val_if_fail(out_tier != NULL, FALSE);

	if (nick == NULL || !lf_enum_from_nick(LF_TYPE_ITEM_TIER, nick, &value))
		return FALSE;
	*out_tier = (LfItemTier)value;
	return TRUE;
}
