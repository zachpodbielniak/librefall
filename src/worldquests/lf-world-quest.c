/*
 * lf-world-quest.c - one world quest of a region's board
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.2.  A plain record object: the template, the spot, the
 * clock, the state, the objective of its kind and a copy of the
 * template's rewards.  #LfWorldQuests decides when the state changes.
 */

#include "librefall.h"

struct _LfWorldQuest {
	GObject                parent_instance;

	guint64                uid;
	LfWorldQuestTemplate  *template;
	LfWorldQuestSpot       spot;
	gchar                 *region_name;
	gchar                 *location_name;
	gchar                 *title;
	guint64                started;
	guint64                expires;
	LfWorldQuestState      state;
	LfWorldQuestObjective *objective;
	GPtrArray             *rewards;
};

G_DEFINE_FINAL_TYPE(LfWorldQuest, lf_world_quest, G_TYPE_OBJECT)

static void
lf_world_quest_finalize(GObject *object)
{
	LfWorldQuest *self;

	self = LF_WORLD_QUEST(object);
	g_clear_pointer(&self->template, lf_world_quest_template_unref);
	g_free(self->region_name);
	g_free(self->location_name);
	g_free(self->title);
	g_clear_object(&self->objective);
	g_ptr_array_unref(self->rewards);
	G_OBJECT_CLASS(lf_world_quest_parent_class)->finalize(object);
}

static void
lf_world_quest_class_init(LfWorldQuestClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_world_quest_finalize;
}

static void
lf_world_quest_init(LfWorldQuest *self)
{
	self->rewards = g_ptr_array_new_with_free_func((GDestroyNotify)lf_world_quest_reward_free);
}

LfWorldQuest *
lf_world_quest_new(
	guint64                 uid,
	LfWorldQuestTemplate   *template,
	const LfWorldQuestSpot *spot,
	const gchar            *region_name,
	const gchar            *location_name,
	guint64                 started,
	guint64                 expires
){
	g_autoptr(LfWorldQuestTemplate) own = NULL;
	LfWorldQuest *self;
	guint i;

	g_return_val_if_fail(template != NULL, NULL);
	g_return_val_if_fail(spot != NULL, NULL);

	self = (LfWorldQuest *)g_object_new(LF_TYPE_WORLD_QUEST, NULL);
	self->uid = uid;
	self->spot = *spot;
	self->region_name = g_strdup(region_name != NULL ? region_name : "");
	self->location_name = g_strdup(location_name);
	self->started = started;
	self->expires = MAX(expires, started);
	self->state = LF_WORLD_QUEST_STATE_OFFERED;

	/* a town's quests without a named target speak of the town ("%s") */
	if (template->target == NULL && location_name != NULL) {
		own = lf_world_quest_template_new(template->id, template->kind, template->title);
		g_free(own->text);
		own->text = g_strdup(template->text);
		own->target = g_strdup(location_name);
		own->owner = g_strdup(template->owner);
		g_array_append_vals(own->foes, template->foes->data, template->foes->len);
		own->count = template->count;
		own->item_group = template->item_group;
		own->item_index = template->item_index;
		own->min_hours = template->min_hours;
		own->max_hours = template->max_hours;
		for (i = 0; i < template->rewards->len; i++)
			g_ptr_array_add(own->rewards, lf_world_quest_reward_copy(
				(const LfWorldQuestReward *)g_ptr_array_index(template->rewards, i)));
		self->template = lf_world_quest_template_ref(own);
	} else {
		self->template = lf_world_quest_template_ref(template);
	}
	self->title = g_strdup(self->template->title);
	self->objective = lf_world_quest_objective_new_for_kind(self->template->kind, self->template, uid,
	                                                        spot->world_x, spot->world_z);
	for (i = 0; i < self->template->rewards->len; i++)
		g_ptr_array_add(self->rewards, lf_world_quest_reward_copy(
			(const LfWorldQuestReward *)g_ptr_array_index(self->template->rewards, i)));
	return self;
}

guint64
lf_world_quest_get_uid(LfWorldQuest *self)
{
	g_return_val_if_fail(LF_IS_WORLD_QUEST(self), 0);
	return self->uid;
}

LfWorldQuestTemplate *
lf_world_quest_get_template(LfWorldQuest *self)
{
	g_return_val_if_fail(LF_IS_WORLD_QUEST(self), NULL);
	return self->template;
}

const LfWorldQuestSpot *
lf_world_quest_get_spot(LfWorldQuest *self)
{
	g_return_val_if_fail(LF_IS_WORLD_QUEST(self), NULL);
	return &self->spot;
}

const gchar *
lf_world_quest_get_region_name(LfWorldQuest *self)
{
	g_return_val_if_fail(LF_IS_WORLD_QUEST(self), NULL);
	return self->region_name;
}

const gchar *
lf_world_quest_get_location_name(LfWorldQuest *self)
{
	g_return_val_if_fail(LF_IS_WORLD_QUEST(self), NULL);
	return self->location_name;
}

const gchar *
lf_world_quest_get_title(LfWorldQuest *self)
{
	g_return_val_if_fail(LF_IS_WORLD_QUEST(self), NULL);
	return self->title;
}

LfWorldQuestState
lf_world_quest_get_state(LfWorldQuest *self)
{
	g_return_val_if_fail(LF_IS_WORLD_QUEST(self), LF_WORLD_QUEST_STATE_EXPIRED);
	return self->state;
}

void
lf_world_quest_set_state(
	LfWorldQuest      *self,
	LfWorldQuestState  state
){
	g_return_if_fail(LF_IS_WORLD_QUEST(self));
	self->state = state;
}

guint64
lf_world_quest_get_started(LfWorldQuest *self)
{
	g_return_val_if_fail(LF_IS_WORLD_QUEST(self), 0);
	return self->started;
}

guint64
lf_world_quest_get_expires(LfWorldQuest *self)
{
	g_return_val_if_fail(LF_IS_WORLD_QUEST(self), 0);
	return self->expires;
}

guint64
lf_world_quest_get_time_left(
	LfWorldQuest *self,
	guint64       now
){
	g_return_val_if_fail(LF_IS_WORLD_QUEST(self), 0);
	return now >= self->expires ? 0 : self->expires - now;
}

LfWorldQuestObjective *
lf_world_quest_get_objective(LfWorldQuest *self)
{
	g_return_val_if_fail(LF_IS_WORLD_QUEST(self), NULL);
	return self->objective;
}

GPtrArray *
lf_world_quest_get_rewards(LfWorldQuest *self)
{
	g_return_val_if_fail(LF_IS_WORLD_QUEST(self), NULL);
	return self->rewards;
}

gchar *
lf_world_quest_describe_rewards(LfWorldQuest *self)
{
	GString *text;
	guint i;

	g_return_val_if_fail(LF_IS_WORLD_QUEST(self), NULL);

	text = g_string_new(NULL);
	for (i = 0; i < self->rewards->len; i++) {
		g_autofree gchar *one = NULL;

		one = lf_world_quest_reward_describe((const LfWorldQuestReward *)g_ptr_array_index(self->rewards, i));
		if (text->len > 0)
			g_string_append(text, ", ");
		g_string_append(text, one);
	}
	if (text->len == 0)
		g_string_append(text, "nothing");
	return g_string_free(text, FALSE);
}

gchar *
lf_world_quest_format_time_left(guint64 seconds)
{
	guint64 hours;
	guint64 minutes;

	if (seconds == 0)
		return g_strdup("expired");
	hours = seconds / 3600;
	minutes = (seconds % 3600) / 60;
	if (hours == 0)
		return g_strdup_printf("%" G_GUINT64_FORMAT "m", MAX(minutes, (guint64)1));
	return g_strdup_printf("%" G_GUINT64_FORMAT "h %02" G_GUINT64_FORMAT "m", hours, minutes);
}
