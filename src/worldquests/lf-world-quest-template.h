/*
 * lf-world-quest-template.h - world quest kinds, rewards and templates
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.2 (docs/quests/world-quests.org).  A world quest is
 * rolled from an #LfWorldQuestTemplate: what is asked (#LfWorldQuestKind),
 * where it may appear (regions, climates, the region's faction), how
 * long it stays on the board (game hours), what it pays
 * (#LfWorldQuestReward).  The built-in templates are data/world-quests.yaml
 * (our own text); mods add theirs with lf.worldquests.add_templates().
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_WORLD_QUEST_TEMPLATE_H
#define LF_WORLD_QUEST_TEMPLATE_H

#include <glib-object.h>

#include "items/lf-item-tier.h"

G_BEGIN_DECLS

/**
 * LfWorldQuestKind:
 * @LF_WORLD_QUEST_KIND_KILL: defeat a named elite at a spot
 * @LF_WORLD_QUEST_KIND_GATHER: collect a number of nodes in an area
 * @LF_WORLD_QUEST_KIND_RESCUE: free a captive from a guarded camp
 * @LF_WORLD_QUEST_KIND_ESCORT: walk a person along a stretch of road
 * @LF_WORLD_QUEST_KIND_DELIVER: carry a parcel to a person in a town
 * @LF_WORLD_QUEST_KIND_CLEAR_CAMP: defeat every foe of a camp
 * @LF_WORLD_QUEST_KIND_DEFEND: hold a town's gate against waves of foes
 *
 * What a world quest asks.  The nicks are the YAML's "kind" values.
 */
typedef enum {
	LF_WORLD_QUEST_KIND_KILL,
	LF_WORLD_QUEST_KIND_GATHER,
	LF_WORLD_QUEST_KIND_RESCUE,
	LF_WORLD_QUEST_KIND_ESCORT,
	LF_WORLD_QUEST_KIND_DELIVER,
	LF_WORLD_QUEST_KIND_CLEAR_CAMP,
	LF_WORLD_QUEST_KIND_DEFEND
} LfWorldQuestKind;

GType lf_world_quest_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_WORLD_QUEST_KIND (lf_world_quest_kind_get_type())

/**
 * LfWorldQuestState:
 * @LF_WORLD_QUEST_STATE_OFFERED: on the board, not taken up
 * @LF_WORLD_QUEST_STATE_ACTIVE: taken up (accepted, or the player came
 *   to its spot): in the quest log
 * @LF_WORLD_QUEST_STATE_COMPLETED: done, rewards handed out
 * @LF_WORLD_QUEST_STATE_EXPIRED: its time ran out
 *
 * Where a world quest stands.
 */
typedef enum {
	LF_WORLD_QUEST_STATE_OFFERED,
	LF_WORLD_QUEST_STATE_ACTIVE,
	LF_WORLD_QUEST_STATE_COMPLETED,
	LF_WORLD_QUEST_STATE_EXPIRED
} LfWorldQuestState;

GType lf_world_quest_state_get_type(void) G_GNUC_CONST;
#define LF_TYPE_WORLD_QUEST_STATE (lf_world_quest_state_get_type())

/**
 * LfWorldQuestRewardKind:
 * @LF_WORLD_QUEST_REWARD_GOLD: gold pieces (@amount)
 * @LF_WORLD_QUEST_REWARD_GEAR: a weapon or armour piece of @tier at the
 *   player's level (M11 gear tiers)
 * @LF_WORLD_QUEST_REWARD_REPUTATION: @amount reputation with @id's
 *   faction (a faction id), or the region's people without one
 * @LF_WORLD_QUEST_REWARD_MATERIALS: @amount of the profession material
 *   @id (the M11 materials bag until U13.1's professions take it)
 * @LF_WORLD_QUEST_REWARD_MOUNT: the rare mount @id, recorded for the M10
 *   steeds to honour
 * @LF_WORLD_QUEST_REWARD_ACHIEVEMENT: unlocks the achievement @id
 *
 * What a world quest pays.
 */
typedef enum {
	LF_WORLD_QUEST_REWARD_GOLD,
	LF_WORLD_QUEST_REWARD_GEAR,
	LF_WORLD_QUEST_REWARD_REPUTATION,
	LF_WORLD_QUEST_REWARD_MATERIALS,
	LF_WORLD_QUEST_REWARD_MOUNT,
	LF_WORLD_QUEST_REWARD_ACHIEVEMENT
} LfWorldQuestRewardKind;

GType lf_world_quest_reward_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_WORLD_QUEST_REWARD_KIND (lf_world_quest_reward_kind_get_type())

#define LF_TYPE_WORLD_QUEST_REWARD (lf_world_quest_reward_get_type())

/**
 * LfWorldQuestReward:
 * @kind: what is paid
 * @amount: gold, reputation points or material count (unused for gear,
 *   mounts and achievements)
 * @tier: the gear's tier (%LF_ITEM_TIER_NONE otherwise)
 * @id: (nullable): the faction id (decimal), material, mount or
 *   achievement id
 * @chance: per mille the reward is paid at all (1000: always)
 *
 * One reward of a world quest.  A boxed type.
 */
typedef struct {
	LfWorldQuestRewardKind  kind;
	gint                    amount;
	LfItemTier              tier;
	gchar                  *id;
	gint                    chance;
} LfWorldQuestReward;

GType
lf_world_quest_reward_get_type(void) G_GNUC_CONST;

/**
 * lf_world_quest_reward_new:
 * @kind: what is paid
 * @amount: the amount
 * @tier: the gear tier
 * @id: (nullable): the id
 *
 * Returns: (transfer full): a reward paid always
 */
LfWorldQuestReward *
lf_world_quest_reward_new(
	LfWorldQuestRewardKind  kind,
	gint                    amount,
	LfItemTier              tier,
	const gchar            *id
);

/**
 * lf_world_quest_reward_copy:
 * @reward: a reward
 *
 * Returns: (transfer full): a copy
 */
LfWorldQuestReward *
lf_world_quest_reward_copy(const LfWorldQuestReward *reward);

/**
 * lf_world_quest_reward_free:
 * @reward: (nullable): a reward
 */
void
lf_world_quest_reward_free(LfWorldQuestReward *reward);

/**
 * lf_world_quest_reward_describe:
 * @reward: a reward
 *
 * Returns: (transfer full): the reward in words ("120 gold", "A rare
 *   piece of gear", "+5 reputation", "3 iron ore", "The mount: Ash
 *   Courser", "Achievement: Warden of the Roads")
 */
gchar *
lf_world_quest_reward_describe(const LfWorldQuestReward *reward);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfWorldQuestReward, lf_world_quest_reward_free)

#define LF_TYPE_WORLD_QUEST_TEMPLATE (lf_world_quest_template_get_type())

/**
 * LfWorldQuestTemplate:
 * @id: a stable id ("grey-pelt"); unique among the loaded templates
 * @owner: (nullable): who added it ("builtin", a mod id)
 * @kind: what is asked
 * @title: the board's and the log's title
 * @text: the objective's sentence; "%s" stands for @target
 * @target: (nullable): the elite's, captive's, traveller's or recipient's
 *   name, or the gathered thing ("Grimfang", "wolfsbane")
 * @regions: (element-type gint): regions it may roll in (empty: any)
 * @climates: (element-type gint): #LfClimate values of the spot it
 *   needs (empty: any)
 * @factions: (element-type gint): faction ids of the region's people it
 *   needs (empty: any)
 * @weight: relative odds among the templates that fit
 * @min_hours: the shortest time on the board, game hours
 * @max_hours: the longest
 * @count: how many (nodes to gather, foes of a camp, guards, waves)
 * @foes: (element-type gint): mobile ids of its foes (the elite, the
 *   camp, the guards, the waves, an escort's ambush)
 * @item_group: gathered nodes' or the parcel's #LfItemGroup (-1: the
 *   kind's default)
 * @item_index: the item's index in its group
 * @rewards: (element-type LfWorldQuestReward): what it pays
 *
 * One world quest template.  A reference-counted boxed type.
 */
typedef struct {
	/*< private >*/
	gint        ref_count;

	/*< public >*/
	gchar            *id;
	gchar            *owner;
	LfWorldQuestKind  kind;
	gchar            *title;
	gchar            *text;
	gchar            *target;
	GArray           *regions;
	GArray           *climates;
	GArray           *factions;
	gint              weight;
	gint              min_hours;
	gint              max_hours;
	gint              count;
	GArray           *foes;
	gint              item_group;
	gint              item_index;
	GPtrArray        *rewards;
} LfWorldQuestTemplate;

GType
lf_world_quest_template_get_type(void) G_GNUC_CONST;

/**
 * lf_world_quest_template_new:
 * @id: the id
 * @kind: the kind
 * @title: the title
 *
 * Returns: (transfer full): a template of weight 10, 4 .. 8 hours,
 *   count 1, no restrictions, foes or rewards
 */
LfWorldQuestTemplate *
lf_world_quest_template_new(
	const gchar      *id,
	LfWorldQuestKind  kind,
	const gchar      *title
);

/**
 * lf_world_quest_template_ref:
 * @self: a template
 *
 * Returns: (transfer full): @self
 */
LfWorldQuestTemplate *
lf_world_quest_template_ref(LfWorldQuestTemplate *self);

/**
 * lf_world_quest_template_unref:
 * @self: (transfer full): a template
 */
void
lf_world_quest_template_unref(LfWorldQuestTemplate *self);

/**
 * lf_world_quest_template_fits:
 * @self: a template
 * @region: a region index
 * @climate: the spot's #LfClimate (-1: unknown, fits any)
 * @faction: the region's people's faction id (-1: unknown, fits any)
 *
 * Returns: %TRUE when the template may roll there
 */
gboolean
lf_world_quest_template_fits(
	const LfWorldQuestTemplate *self,
	gint                        region,
	gint                        climate,
	gint                        faction
);

/**
 * lf_world_quest_template_format_text:
 * @self: a template
 *
 * Returns: (transfer full): @text with "%s" replaced by @target
 */
gchar *
lf_world_quest_template_format_text(const LfWorldQuestTemplate *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfWorldQuestTemplate, lf_world_quest_template_unref)

/**
 * lf_world_quest_templates_parse:
 * @text: a templates document (YAML: "version: 1", "templates:" list;
 *   docs/quests/world-quests.org, "Templates")
 * @length: its length, -1 for NUL-terminated
 * @owner: (nullable): the owner the templates get
 * @error: return location for a #GError
 *
 * Parses and validates every template before returning any: an unknown
 * kind, reward kind, climate or tier, a missing id or title, hours out
 * of order, a negative count or a document of another version is
 * %LF_ERROR_INVALID_DATA naming the template.
 *
 * Returns: (transfer container) (element-type LfWorldQuestTemplate)
 *   (nullable): the templates, %NULL on error
 */
GPtrArray *
lf_world_quest_templates_parse(
	const gchar  *text,
	gssize        length,
	const gchar  *owner,
	GError      **error
);

/**
 * lf_world_quest_templates_builtin_text:
 *
 * Returns: (transfer none): data/world-quests.yaml as built into the
 *   library
 */
const gchar *
lf_world_quest_templates_builtin_text(void);

G_END_DECLS

#endif /* LF_WORLD_QUEST_TEMPLATE_H */
