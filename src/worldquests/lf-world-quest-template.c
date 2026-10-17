/*
 * lf-world-quest-template.c - world quest kinds, rewards and templates
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.2.  Our own design (no code of Daggerfall Online or World
 * of Warcraft): the enums, the reward and template records, and the
 * YAML reader of data/world-quests.yaml.  The reader builds every
 * template into a staging array and hands it over only when the whole
 * document is valid, so a bad mod file adds nothing.
 */

#include "librefall.h"

#include <yaml-glib.h>
#include <string.h>

/* data/world-quests.yaml as a C string (rules.mk) */
#include "lf-world-quests-data.h"

G_DEFINE_ENUM_TYPE(LfWorldQuestKind, lf_world_quest_kind,
	G_DEFINE_ENUM_VALUE(LF_WORLD_QUEST_KIND_KILL, "kill"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_QUEST_KIND_GATHER, "gather"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_QUEST_KIND_RESCUE, "rescue"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_QUEST_KIND_ESCORT, "escort"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_QUEST_KIND_DELIVER, "deliver"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_QUEST_KIND_CLEAR_CAMP, "clear-camp"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_QUEST_KIND_DEFEND, "defend"))

G_DEFINE_ENUM_TYPE(LfWorldQuestState, lf_world_quest_state,
	G_DEFINE_ENUM_VALUE(LF_WORLD_QUEST_STATE_OFFERED, "offered"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_QUEST_STATE_ACTIVE, "active"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_QUEST_STATE_COMPLETED, "completed"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_QUEST_STATE_EXPIRED, "expired"))

G_DEFINE_ENUM_TYPE(LfWorldQuestRewardKind, lf_world_quest_reward_kind,
	G_DEFINE_ENUM_VALUE(LF_WORLD_QUEST_REWARD_GOLD, "gold"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_QUEST_REWARD_GEAR, "gear"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_QUEST_REWARD_REPUTATION, "reputation"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_QUEST_REWARD_MATERIALS, "materials"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_QUEST_REWARD_MOUNT, "mount"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_QUEST_REWARD_ACHIEVEMENT, "achievement"))

/* =========================================================================
 * Rewards
 * ========================================================================= */

G_DEFINE_BOXED_TYPE(LfWorldQuestReward, lf_world_quest_reward, lf_world_quest_reward_copy,
                    lf_world_quest_reward_free)

LfWorldQuestReward *
lf_world_quest_reward_new(
	LfWorldQuestRewardKind  kind,
	gint                    amount,
	LfItemTier              tier,
	const gchar            *id
){
	LfWorldQuestReward *reward;

	reward = g_new0(LfWorldQuestReward, 1);
	reward->kind = kind;
	reward->amount = amount;
	reward->tier = tier;
	reward->id = g_strdup(id);
	reward->chance = 1000;
	return reward;
}

LfWorldQuestReward *
lf_world_quest_reward_copy(const LfWorldQuestReward *reward)
{
	LfWorldQuestReward *copy;

	g_return_val_if_fail(reward != NULL, NULL);

	copy = lf_world_quest_reward_new(reward->kind, reward->amount, reward->tier, reward->id);
	copy->chance = reward->chance;
	return copy;
}

void
lf_world_quest_reward_free(LfWorldQuestReward *reward)
{
	if (reward == NULL)
		return;
	g_free(reward->id);
	g_free(reward);
}

/* "ash-courser" -> "Ash Courser" */
static gchar *
title_case(const gchar *id)
{
	gchar *text;
	gboolean start;
	gsize i;

	text = g_strdup(id != NULL ? id : "");
	start = TRUE;
	for (i = 0; text[i] != '\0'; i++) {
		if (text[i] == '-' || text[i] == '_') {
			text[i] = ' ';
			start = TRUE;
		} else if (start) {
			text[i] = g_ascii_toupper(text[i]);
			start = FALSE;
		}
	}
	return text;
}

gchar *
lf_world_quest_reward_describe(const LfWorldQuestReward *reward)
{
	g_autofree gchar *name = NULL;
	g_autofree gchar *base = NULL;

	g_return_val_if_fail(reward != NULL, NULL);

	switch (reward->kind) {
	case LF_WORLD_QUEST_REWARD_GOLD:
		base = g_strdup_printf("%d gold", reward->amount);
		break;
	case LF_WORLD_QUEST_REWARD_GEAR:
		name = g_ascii_strdown(lf_item_tier_get_label(reward->tier), -1);
		base = g_strdup_printf("A%s %s piece of gear",
		                       reward->tier == LF_ITEM_TIER_UNCOMMON || reward->tier == LF_ITEM_TIER_EPIC ? "n" : "",
		                       name);
		break;
	case LF_WORLD_QUEST_REWARD_REPUTATION:
		base = g_strdup_printf("%+d reputation", reward->amount);
		break;
	case LF_WORLD_QUEST_REWARD_MATERIALS:
		base = g_strdup_printf("%d %s", reward->amount, reward->id != NULL ? reward->id : "materials");
		break;
	case LF_WORLD_QUEST_REWARD_MOUNT:
		name = title_case(reward->id);
		base = g_strdup_printf("The mount: %s", name);
		break;
	case LF_WORLD_QUEST_REWARD_ACHIEVEMENT:
	default:
		name = title_case(reward->id);
		base = g_strdup_printf("Achievement: %s", name);
		break;
	}
	if (reward->chance < 1000)
		return g_strdup_printf("%s (%d%% chance)", base, reward->chance / 10);
	return (gchar *)g_steal_pointer(&base);
}

/* =========================================================================
 * Templates
 * ========================================================================= */

G_DEFINE_BOXED_TYPE(LfWorldQuestTemplate, lf_world_quest_template, lf_world_quest_template_ref,
                    lf_world_quest_template_unref)

LfWorldQuestTemplate *
lf_world_quest_template_new(
	const gchar      *id,
	LfWorldQuestKind  kind,
	const gchar      *title
){
	LfWorldQuestTemplate *self;

	g_return_val_if_fail(id != NULL, NULL);
	g_return_val_if_fail(title != NULL, NULL);

	self = g_new0(LfWorldQuestTemplate, 1);
	self->ref_count = 1;
	self->id = g_strdup(id);
	self->kind = kind;
	self->title = g_strdup(title);
	self->text = g_strdup(title);
	self->regions = g_array_new(FALSE, FALSE, sizeof(gint));
	self->climates = g_array_new(FALSE, FALSE, sizeof(gint));
	self->factions = g_array_new(FALSE, FALSE, sizeof(gint));
	self->foes = g_array_new(FALSE, FALSE, sizeof(gint));
	self->rewards = g_ptr_array_new_with_free_func((GDestroyNotify)lf_world_quest_reward_free);
	self->weight = 10;
	self->min_hours = 4;
	self->max_hours = 8;
	self->count = 1;
	self->item_group = -1;
	self->item_index = 0;
	return self;
}

LfWorldQuestTemplate *
lf_world_quest_template_ref(LfWorldQuestTemplate *self)
{
	g_return_val_if_fail(self != NULL, NULL);

	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_world_quest_template_unref(LfWorldQuestTemplate *self)
{
	if (self == NULL || !g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_free(self->id);
	g_free(self->owner);
	g_free(self->title);
	g_free(self->text);
	g_free(self->target);
	g_array_unref(self->regions);
	g_array_unref(self->climates);
	g_array_unref(self->factions);
	g_array_unref(self->foes);
	g_ptr_array_unref(self->rewards);
	g_free(self);
}

/* an empty list allows anything; -1 (unknown) fits any list */
static gboolean
list_allows(
	GArray *list,
	gint    value
){
	guint i;

	if (list->len == 0 || value < 0)
		return TRUE;
	for (i = 0; i < list->len; i++)
		if (g_array_index(list, gint, i) == value)
			return TRUE;
	return FALSE;
}

gboolean
lf_world_quest_template_fits(
	const LfWorldQuestTemplate *self,
	gint                        region,
	gint                        climate,
	gint                        faction
){
	g_return_val_if_fail(self != NULL, FALSE);

	return self->weight > 0 && list_allows(self->regions, region) && list_allows(self->climates, climate) &&
	       list_allows(self->factions, faction);
}

gchar *
lf_world_quest_template_format_text(const LfWorldQuestTemplate *self)
{
	const gchar *hole;

	g_return_val_if_fail(self != NULL, NULL);

	/* only the first "%s" is the target: no printf on mod text */
	hole = strstr(self->text, "%s");
	if (hole == NULL)
		return g_strdup(self->text);
	return g_strdup_printf("%.*s%s%s", (gint)(hole - self->text), self->text,
	                       self->target != NULL ? self->target : "", hole + 2);
}

/* =========================================================================
 * The YAML reader
 * ========================================================================= */

/* a scalar member as text, NULL when absent or not a scalar */
static const gchar *
member_text(
	YamlMapping *map,
	const gchar *key
){
	YamlNode *node;

	if (!yaml_mapping_has_member(map, key))
		return NULL;
	node = yaml_mapping_get_member(map, key);
	if (node == NULL || yaml_node_get_node_type(node) != YAML_NODE_SCALAR)
		return NULL;
	return yaml_node_get_scalar(node);
}

/* a whole decimal number */
static gboolean
parse_int(
	const gchar *text,
	gint        *out
){
	gint64 value;
	gchar *end;

	if (text == NULL || *text == '\0')
		return FALSE;
	value = g_ascii_strtoll(text, &end, 10);
	if (*end != '\0' || value < G_MININT || value > G_MAXINT)
		return FALSE;
	*out = (gint)value;
	return TRUE;
}

/* an integer member with a fallback; FALSE when present but not a number */
static gboolean
member_int(
	YamlMapping *map,
	const gchar *key,
	gint         fallback,
	gint        *out
){
	const gchar *text;

	*out = fallback;
	if (!yaml_mapping_has_member(map, key))
		return TRUE;
	text = member_text(map, key);
	return parse_int(text, out);
}

/* a list member of numbers, or (with @enum_type) of nicks */
static gboolean
member_list(
	YamlMapping  *map,
	const gchar  *key,
	GType         enum_type,
	GArray       *out,
	GError      **error,
	const gchar  *where
){
	YamlNode *node;
	YamlSequence *list;
	guint i;

	if (!yaml_mapping_has_member(map, key))
		return TRUE;
	node = yaml_mapping_get_member(map, key);
	if (node == NULL || yaml_node_get_node_type(node) == YAML_NODE_NULL)
		return TRUE;
	if (yaml_node_get_node_type(node) != YAML_NODE_SEQUENCE) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: %s must be a list", where, key);
		return FALSE;
	}
	list = yaml_node_get_sequence(node);
	for (i = 0; i < yaml_sequence_get_length(list); i++) {
		YamlNode *element;
		const gchar *text;
		gint value;

		element = yaml_sequence_get_element(list, i);
		text = element != NULL && yaml_node_get_node_type(element) == YAML_NODE_SCALAR
		       ? yaml_node_get_scalar(element) : NULL;
		if (enum_type != G_TYPE_INVALID) {
			if (text == NULL || !lf_enum_from_nick(enum_type, text, &value)) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: unknown %s \"%s\"", where, key,
				            text != NULL ? text : "?");
				return FALSE;
			}
		} else if (!parse_int(text, &value)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: %s holds \"%s\", not a number", where, key,
			            text != NULL ? text : "?");
			return FALSE;
		}
		g_array_append_val(out, value);
	}
	return TRUE;
}

/* one reward mapping */
static LfWorldQuestReward *
parse_reward(
	YamlMapping  *map,
	const gchar  *where,
	GError      **error
){
	g_autoptr(LfWorldQuestReward) reward = NULL;
	const gchar *kind_text;
	const gchar *tier_text;
	gint kind;
	gint tier;

	kind_text = member_text(map, "kind");
	if (kind_text == NULL || !lf_enum_from_nick(LF_TYPE_WORLD_QUEST_REWARD_KIND, kind_text, &kind)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: unknown reward kind \"%s\"", where,
		            kind_text != NULL ? kind_text : "");
		return NULL;
	}
	reward = lf_world_quest_reward_new((LfWorldQuestRewardKind)kind, 0, LF_ITEM_TIER_NONE,
	                                   member_text(map, "id"));
	if (!member_int(map, "amount", 0, &reward->amount) || !member_int(map, "chance", 1000, &reward->chance) ||
	    reward->chance < 0 || reward->chance > 1000) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: a %s reward's amount or chance is wrong",
		            where, kind_text);
		return NULL;
	}
	tier_text = member_text(map, "tier");
	if (reward->kind == LF_WORLD_QUEST_REWARD_GEAR) {
		if (tier_text == NULL)
			tier_text = "uncommon";
		if (!lf_enum_from_nick(LF_TYPE_ITEM_TIER, tier_text, &tier) || tier < (gint)LF_ITEM_TIER_POOR ||
		    tier > (gint)LF_ITEM_TIER_LEGENDARY) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: unknown gear tier \"%s\"", where, tier_text);
			return NULL;
		}
		reward->tier = (LfItemTier)tier;
	}
	if ((reward->kind == LF_WORLD_QUEST_REWARD_MOUNT || reward->kind == LF_WORLD_QUEST_REWARD_ACHIEVEMENT ||
	     reward->kind == LF_WORLD_QUEST_REWARD_MATERIALS) && (reward->id == NULL || *reward->id == '\0')) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: a %s reward needs an id", where, kind_text);
		return NULL;
	}
	if ((reward->kind == LF_WORLD_QUEST_REWARD_GOLD || reward->kind == LF_WORLD_QUEST_REWARD_MATERIALS) &&
	    reward->amount <= 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: a %s reward needs a positive amount", where,
		            kind_text);
		return NULL;
	}
	return (LfWorldQuestReward *)g_steal_pointer(&reward);
}

/* one template mapping */
static LfWorldQuestTemplate *
parse_template(
	YamlMapping  *map,
	guint         index,
	const gchar  *owner,
	GError      **error
){
	g_autoptr(LfWorldQuestTemplate) self = NULL;
	g_autofree gchar *where = NULL;
	const gchar *id;
	const gchar *kind_text;
	const gchar *title;
	YamlNode *node;
	gint kind;

	id = member_text(map, "id");
	if (id == NULL || *id == '\0') {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "world quest template %u has no id", index);
		return NULL;
	}
	where = g_strdup_printf("world quest template \"%s\"", id);
	kind_text = member_text(map, "kind");
	if (kind_text == NULL || !lf_enum_from_nick(LF_TYPE_WORLD_QUEST_KIND, kind_text, &kind)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: unknown kind \"%s\"", where,
		            kind_text != NULL ? kind_text : "");
		return NULL;
	}
	title = member_text(map, "title");
	if (title == NULL || *title == '\0') {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s has no title", where);
		return NULL;
	}
	self = lf_world_quest_template_new(id, (LfWorldQuestKind)kind, title);
	self->owner = g_strdup(owner);
	if (member_text(map, "text") != NULL) {
		g_free(self->text);
		self->text = g_strdup(member_text(map, "text"));
	}
	self->target = g_strdup(member_text(map, "target"));
	if (!member_int(map, "weight", 10, &self->weight) || self->weight < 0 ||
	    !member_int(map, "count", 1, &self->count) || self->count < 1 || self->count > 16) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: weight or count is wrong (count 1 .. 16)", where);
		return NULL;
	}
	if (!member_list(map, "regions", G_TYPE_INVALID, self->regions, error, where) ||
	    !member_list(map, "climates", LF_TYPE_CLIMATE, self->climates, error, where) ||
	    !member_list(map, "factions", G_TYPE_INVALID, self->factions, error, where) ||
	    !member_list(map, "foes", G_TYPE_INVALID, self->foes, error, where))
		return NULL;

	/* hours: [min, max] */
	if (yaml_mapping_has_member(map, "hours")) {
		g_autoptr(GArray) hours = g_array_new(FALSE, FALSE, sizeof(gint));

		if (!member_list(map, "hours", G_TYPE_INVALID, hours, error, where))
			return NULL;
		if (hours->len != 2 || g_array_index(hours, gint, 0) < 1 ||
		    g_array_index(hours, gint, 1) < g_array_index(hours, gint, 0) ||
		    g_array_index(hours, gint, 1) > 24 * 14) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: hours must be [min, max], 1 .. 336", where);
			return NULL;
		}
		self->min_hours = g_array_index(hours, gint, 0);
		self->max_hours = g_array_index(hours, gint, 1);
	}
	/* item: [group, index] */
	if (yaml_mapping_has_member(map, "item")) {
		g_autoptr(GArray) item = g_array_new(FALSE, FALSE, sizeof(gint));

		if (!member_list(map, "item", G_TYPE_INVALID, item, error, where))
			return NULL;
		if (item->len != 2 || g_array_index(item, gint, 0) < 0 || g_array_index(item, gint, 1) < 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: item must be [group, index]", where);
			return NULL;
		}
		self->item_group = g_array_index(item, gint, 0);
		self->item_index = g_array_index(item, gint, 1);
	}
	/* rewards */
	node = yaml_mapping_has_member(map, "rewards") ? yaml_mapping_get_member(map, "rewards") : NULL;
	if (node != NULL && yaml_node_get_node_type(node) == YAML_NODE_SEQUENCE) {
		YamlSequence *list;
		guint i;

		list = yaml_node_get_sequence(node);
		for (i = 0; i < yaml_sequence_get_length(list); i++) {
			YamlNode *element;
			LfWorldQuestReward *reward;

			element = yaml_sequence_get_element(list, i);
			if (element == NULL || yaml_node_get_node_type(element) != YAML_NODE_MAPPING) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: reward %u is not a mapping", where, i);
				return NULL;
			}
			reward = parse_reward(yaml_node_get_mapping(element), where, error);
			if (reward == NULL)
				return NULL;
			g_ptr_array_add(self->rewards, reward);
		}
	} else if (node != NULL && yaml_node_get_node_type(node) != YAML_NODE_NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: rewards must be a list", where);
		return NULL;
	}
	return (LfWorldQuestTemplate *)g_steal_pointer(&self);
}

GPtrArray *
lf_world_quest_templates_parse(
	const gchar  *text,
	gssize        length,
	const gchar  *owner,
	GError      **error
){
	g_autoptr(YamlParser) parser = NULL;
	g_autoptr(GPtrArray) staged = NULL;
	g_autoptr(GHashTable) ids = NULL;
	g_autoptr(GError) local = NULL;
	YamlNode *root_node;
	YamlMapping *root;
	YamlNode *list_node;
	YamlSequence *list;
	gint version;
	guint i;

	g_return_val_if_fail(text != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	parser = yaml_parser_new();
	if (!yaml_parser_load_from_data(parser, text, length, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "world quest templates: %s", local->message);
		return NULL;
	}
	root_node = yaml_parser_get_root(parser);
	if (root_node == NULL || yaml_node_get_node_type(root_node) != YAML_NODE_MAPPING) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "world quest templates: expected a mapping");
		return NULL;
	}
	root = yaml_node_get_mapping(root_node);
	if (!member_int(root, "version", 1, &version) || version != 1) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "world quest templates: version %d is not 1", version);
		return NULL;
	}
	staged = g_ptr_array_new_with_free_func((GDestroyNotify)lf_world_quest_template_unref);
	ids = g_hash_table_new(g_str_hash, g_str_equal);
	list_node = yaml_mapping_has_member(root, "templates") ? yaml_mapping_get_member(root, "templates") : NULL;
	if (list_node == NULL || yaml_node_get_node_type(list_node) == YAML_NODE_NULL)
		return (GPtrArray *)g_steal_pointer(&staged);
	if (yaml_node_get_node_type(list_node) != YAML_NODE_SEQUENCE) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "world quest templates: templates must be a list");
		return NULL;
	}
	list = yaml_node_get_sequence(list_node);
	for (i = 0; i < yaml_sequence_get_length(list); i++) {
		LfWorldQuestTemplate *template;
		YamlNode *element;

		element = yaml_sequence_get_element(list, i);
		if (element == NULL || yaml_node_get_node_type(element) != YAML_NODE_MAPPING) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "world quest template %u is not a mapping", i);
			return NULL;
		}
		template = parse_template(yaml_node_get_mapping(element), i, owner, error);
		if (template == NULL)
			return NULL;
		g_ptr_array_add(staged, template);
		if (g_hash_table_contains(ids, template->id)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "world quest template \"%s\" is listed twice",
			            template->id);
			return NULL;
		}
		g_hash_table_add(ids, template->id);
	}
	return (GPtrArray *)g_steal_pointer(&staged);
}

const gchar *
lf_world_quest_templates_builtin_text(void)
{
	return lf_world_quests_catalogue;
}
