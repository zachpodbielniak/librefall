/*
 * lf-rumor-mill.c - the rumours townsfolk tell when asked for news
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U6.4 (m6-talk), porting Daggerfall Unity's TalkManager rumour mill
 * (MIT License, Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity): the list of
 * RumorMillEntry records (general rumours with their factions, region,
 * type, flags and time limit; quest rumours with their run and
 * variants), ImportClassicRumor for RUMOR.DAT, AddNonQuestRumor,
 * AddQuestRumorToRumorMill, RemoveQuestRumorsFromRumorMill,
 * RefreshRumorMill, GetValidRumors and WeightedRandomRumor.  The mill
 * keeps texts as written; the talk manager expands a general rumour's
 * faction macros when it is told.  See docs/talk/rumors.org.
 */

#include "talk/lf-talk-private.h"

struct _LfRumorMill {
	GObject    parent_instance;

	GPtrArray *rumors;   /* LfTalkRumor * (owned) */
};

G_DEFINE_FINAL_TYPE(LfRumorMill, lf_rumor_mill, G_TYPE_OBJECT)

static void
rumor_free(gpointer data)
{
	LfTalkRumor *rumor;

	rumor = (LfTalkRumor *)data;
	g_clear_pointer(&rumor->variants, g_ptr_array_unref);
	g_free(rumor);
}

static LfTalkRumor *
rumor_new(gint kind)
{
	LfTalkRumor *rumor;

	rumor = g_new0(LfTalkRumor, 1);
	rumor->kind = kind;
	rumor->region = -1;
	rumor->type = LF_TALK_RUMOR_TYPE_GENERAL;
	rumor->variants = g_ptr_array_new_with_free_func(g_free);
	return rumor;
}

static void
lf_rumor_mill_finalize(GObject *object)
{
	LfRumorMill *self;

	self = LF_RUMOR_MILL(object);
	g_clear_pointer(&self->rumors, g_ptr_array_unref);
	G_OBJECT_CLASS(lf_rumor_mill_parent_class)->finalize(object);
}

static void
lf_rumor_mill_class_init(LfRumorMillClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_rumor_mill_finalize;
}

static void
lf_rumor_mill_init(LfRumorMill *self)
{
	self->rumors = g_ptr_array_new_with_free_func(rumor_free);
}

LfRumorMill *
lf_rumor_mill_new(void)
{
	return (LfRumorMill *)g_object_new(LF_TYPE_RUMOR_MILL, NULL);
}

GPtrArray *
lf_rumor_mill_peek(LfRumorMill *self)
{
	g_return_val_if_fail(LF_IS_RUMOR_MILL(self), NULL);

	return self->rumors;
}

/*
 * lf_rumor_mill_add_records:
 * ImportClassicRumor: quest rumours (flag 4), signs (flag 1) and
 * post-quest greetings (an NPC id) are not imported; a region byte of
 * 0xff means everywhere.
 */
guint
lf_rumor_mill_add_records(
	LfRumorMill *self,
	LfRumorFile *rumors
){
	guint taken;
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_RUMOR_MILL(self), 0);
	g_return_val_if_fail(LF_IS_RUMOR_FILE(rumors), 0);

	taken = 0;
	count = lf_rumor_file_get_count(rumors);
	for (i = 0; i < count; i++) {
		g_autoptr(GPtrArray) tokens = NULL;
		g_autoptr(GPtrArray) variants = NULL;
		g_autoptr(GError) error = NULL;
		const LfRumorRecord *record;
		LfTalkRumor *rumor;

		record = lf_rumor_file_get_record(rumors, i);
		if (record == NULL || (record->flags & 4) != 0 || (record->flags & 1) != 0 ||
		    record->npc_id != 0)
			continue;
		tokens = lf_rumor_record_get_tokens(record, &error);
		if (tokens == NULL) {
			g_debug("rumor mill: RUMOR.DAT record %u: %s", i, error->message);
			continue;
		}
		variants = lf_talk_tokens_to_variants(tokens, " ");
		if (variants->len == 0)
			continue;
		rumor = rumor_new(LF_TALK_RUMOR_COMMON);
		/* the whole record is one rumour (DFU keeps one variant) */
		g_ptr_array_add(rumor->variants, g_strdup((const gchar *)g_ptr_array_index(variants, 0)));
		rumor->faction1 = (gint)record->faction1;
		rumor->faction2 = (gint)record->faction2;
		rumor->type = (gint)record->type;
		rumor->region = record->region == 0xff ? -1 : (gint)record->region;
		rumor->flags = (gint)record->flags;
		rumor->time_limit = record->time_limit;
		g_ptr_array_add(self->rumors, rumor);
		taken++;
	}
	return taken;
}

void
lf_rumor_mill_add_rumor(
	LfRumorMill *self,
	gint         faction1,
	gint         faction2,
	gint         region,
	gint         type,
	gint         flags,
	guint32      time_limit,
	gint         text_id,
	const gchar *text
){
	LfTalkRumor *rumor;

	g_return_if_fail(LF_IS_RUMOR_MILL(self));
	g_return_if_fail(text != NULL);

	rumor = rumor_new(LF_TALK_RUMOR_COMMON);
	rumor->faction1 = faction1;
	rumor->faction2 = faction2;
	rumor->region = region;
	rumor->type = type;
	rumor->flags = flags;
	rumor->time_limit = time_limit;
	rumor->text_id = text_id;
	g_ptr_array_add(rumor->variants, g_strdup(text));
	g_ptr_array_add(self->rumors, rumor);
}

/*
 * lf_rumor_mill_add_quest_rumor:
 * AddQuestRumorToRumorMill: the lines are one variant of the quest's
 * rumour; a second call for the same run adds a variant.
 */
void
lf_rumor_mill_add_quest_rumor(
	LfRumorMill        *self,
	guint64             uid,
	const gchar *const *lines
){
	g_autofree gchar *text = NULL;
	LfTalkRumor *rumor;
	guint i;

	g_return_if_fail(LF_IS_RUMOR_MILL(self));
	g_return_if_fail(lines != NULL);

	text = g_strjoinv(" ", (gchar **)lines);
	if (text[0] == '\0')
		return;
	for (i = 0; i < self->rumors->len; i++) {
		rumor = (LfTalkRumor *)g_ptr_array_index(self->rumors, i);
		if (rumor->kind == LF_TALK_RUMOR_QUEST && rumor->quest_uid == uid) {
			g_ptr_array_add(rumor->variants, g_steal_pointer(&text));
			return;
		}
	}
	rumor = rumor_new(LF_TALK_RUMOR_QUEST);
	rumor->quest_uid = uid;
	rumor->flags = 8;
	g_ptr_array_add(rumor->variants, g_steal_pointer(&text));
	g_ptr_array_add(self->rumors, rumor);
}

guint
lf_rumor_mill_remove_quest(
	LfRumorMill *self,
	guint64      uid
){
	guint removed;
	guint i;

	g_return_val_if_fail(LF_IS_RUMOR_MILL(self), 0);

	removed = 0;
	for (i = self->rumors->len; i > 0; i--) {
		LfTalkRumor *rumor;

		rumor = (LfTalkRumor *)g_ptr_array_index(self->rumors, i - 1);
		if (rumor->kind == LF_TALK_RUMOR_QUEST && rumor->quest_uid == uid) {
			g_ptr_array_remove_index(self->rumors, i - 1);
			removed++;
		}
	}
	return removed;
}

guint
lf_rumor_mill_expire(
	LfRumorMill *self,
	guint32      now
){
	guint removed;
	guint i;

	g_return_val_if_fail(LF_IS_RUMOR_MILL(self), 0);

	removed = 0;
	for (i = self->rumors->len; i > 0; i--) {
		LfTalkRumor *rumor;

		rumor = (LfTalkRumor *)g_ptr_array_index(self->rumors, i - 1);
		if (rumor->kind == LF_TALK_RUMOR_COMMON && rumor->time_limit != 0 && rumor->time_limit < now) {
			g_ptr_array_remove_index(self->rumors, i - 1);
			removed++;
		}
	}
	return removed;
}

void
lf_rumor_mill_clear(LfRumorMill *self)
{
	g_return_if_fail(LF_IS_RUMOR_MILL(self));

	g_ptr_array_set_size(self->rumors, 0);
}

guint
lf_rumor_mill_get_count(LfRumorMill *self)
{
	g_return_val_if_fail(LF_IS_RUMOR_MILL(self), 0);

	return self->rumors->len;
}

/* a faction flagged 1 is talked about less (DFU: skipped on a 75 roll) */
static gboolean
faction_is_quiet(
	LfFactionTable *factions,
	gint            faction
){
	const LfFactionData *data;

	if (factions == NULL || faction == 0)
		return FALSE;
	data = lf_faction_table_get_faction(factions, faction);
	return data != NULL && (data->flags & 1) == 1;
}

/*
 * lf_rumor_mill_pick_rumor:
 * GetValidRumors (not reading a sign) then WeightedRandomRumor's
 * reservoir walk: each rumour replaces the choice with probability
 * weight / (weights so far).
 */
const LfTalkRumor *
lf_rumor_mill_pick_rumor(
	LfRumorMill    *self,
	LfRandom       *random,
	gint            region,
	gint            quest_weight,
	LfFactionTable *factions
){
	const LfTalkRumor *selected;
	gint total;
	guint i;

	g_return_val_if_fail(LF_IS_RUMOR_MILL(self), NULL);
	g_return_val_if_fail(LF_IS_RANDOM(random), NULL);

	selected = NULL;
	total = 0;
	quest_weight = CLAMP(quest_weight, 1, 100);
	for (i = 0; i < self->rumors->len; i++) {
		const LfTalkRumor *rumor;
		gint weight;

		rumor = (const LfTalkRumor *)g_ptr_array_index(self->rumors, i);
		if (rumor->variants->len == 0)
			continue;
		if (rumor->kind == LF_TALK_RUMOR_COMMON) {
			if (rumor->region != -1 && region != -1 && rumor->region != region)
				continue;
			if ((rumor->flags & 1) == 1)
				continue;
			if ((rumor->faction1 != 0 || rumor->faction2 != 0 || rumor->type != LF_TALK_RUMOR_TYPE_GENERAL) &&
			    (faction_is_quiet(factions, rumor->faction1) || faction_is_quiet(factions, rumor->faction2)) &&
			    lf_random_success_roll(random, 75))
				continue;
		}
		weight = rumor->kind == LF_TALK_RUMOR_QUEST ? quest_weight : 1;
		if (lf_random_range(random, 0, total + weight) >= total)
			selected = rumor;
		total += weight;
	}
	return selected;
}

gchar *
lf_rumor_mill_pick(
	LfRumorMill *self,
	LfRandom    *random,
	gint         region,
	gint         quest_weight
){
	const LfTalkRumor *rumor;
	guint variant;

	g_return_val_if_fail(LF_IS_RUMOR_MILL(self), NULL);
	g_return_val_if_fail(LF_IS_RANDOM(random), NULL);

	rumor = lf_rumor_mill_pick_rumor(self, random, region, quest_weight, NULL);
	if (rumor == NULL)
		return NULL;
	/* DFU: a general rumour's first variant, a quest rumour's at random */
	variant = rumor->kind == LF_TALK_RUMOR_QUEST && rumor->variants->len > 1
	          ? (guint)lf_random_range(random, 0, (gint)rumor->variants->len) : 0;
	return g_strdup((const gchar *)g_ptr_array_index(rumor->variants, variant));
}

/* --- saves --- */

#define RUMOR_TUPLE "(itiiiiiuias)"

GVariant *
lf_rumor_mill_save_state(LfRumorMill *self)
{
	GVariantBuilder builder;
	GVariantBuilder list;
	guint i;

	g_return_val_if_fail(LF_IS_RUMOR_MILL(self), NULL);

	g_variant_builder_init(&list, G_VARIANT_TYPE("a" RUMOR_TUPLE));
	for (i = 0; i < self->rumors->len; i++) {
		const LfTalkRumor *rumor;
		GVariantBuilder texts;
		guint j;

		rumor = (const LfTalkRumor *)g_ptr_array_index(self->rumors, i);
		g_variant_builder_init(&texts, G_VARIANT_TYPE_STRING_ARRAY);
		for (j = 0; j < rumor->variants->len; j++)
			g_variant_builder_add(&texts, "s", (const gchar *)g_ptr_array_index(rumor->variants, j));
		g_variant_builder_add(&list, RUMOR_TUPLE, rumor->kind, rumor->quest_uid, rumor->faction1,
		                      rumor->faction2, rumor->region, rumor->type, rumor->flags,
		                      rumor->time_limit, rumor->text_id, &texts);
	}
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version",
	                      g_variant_new_uint32(LF_RUMOR_MILL_STATE_VERSION));
	g_variant_builder_add(&builder, "{sv}", "rumors", g_variant_builder_end(&list));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/*
 * lf_rumor_mill_restore_state:
 * Staged: every record is checked before the mill changes; a bad state
 * leaves the mill as it was.
 */
gboolean
lf_rumor_mill_restore_state(
	LfRumorMill  *self,
	GVariant     *state,
	GError      **error
){
	g_autoptr(GVariant) list = NULL;
	g_autoptr(GPtrArray) staged = NULL;
	GVariantIter iter;
	guint32 version;
	gint kind;
	guint64 uid;
	gint faction1;
	gint faction2;
	gint region;
	gint type;
	gint flags;
	guint32 time_limit;
	gint text_id;
	GVariantIter *texts;

	g_return_val_if_fail(LF_IS_RUMOR_MILL(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf_rumor_mill_restore_state: state is not a{sv}");
		return FALSE;
	}
	if (!g_variant_lookup(state, "version", "u", &version) || version != LF_RUMOR_MILL_STATE_VERSION) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "rumor mill: unsupported state version");
		return FALSE;
	}
	list = g_variant_lookup_value(state, "rumors", G_VARIANT_TYPE("a" RUMOR_TUPLE));
	staged = g_ptr_array_new_with_free_func(rumor_free);
	if (list != NULL) {
		g_variant_iter_init(&iter, list);
		while (g_variant_iter_next(&iter, RUMOR_TUPLE, &kind, &uid, &faction1, &faction2, &region,
		                           &type, &flags, &time_limit, &text_id, &texts)) {
			LfTalkRumor *rumor;
			gchar *text;

			if (kind != LF_TALK_RUMOR_COMMON && kind != LF_TALK_RUMOR_QUEST) {
				g_variant_iter_free(texts);
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "rumor mill: bad rumour kind %d", kind);
				return FALSE;
			}
			rumor = rumor_new(kind);
			rumor->quest_uid = uid;
			rumor->faction1 = faction1;
			rumor->faction2 = faction2;
			rumor->region = region;
			rumor->type = type;
			rumor->flags = flags;
			rumor->time_limit = time_limit;
			rumor->text_id = text_id;
			while (g_variant_iter_next(texts, "s", &text))
				g_ptr_array_add(rumor->variants, text);
			g_variant_iter_free(texts);
			g_ptr_array_add(staged, rumor);
		}
	}
	g_ptr_array_unref(self->rumors);
	self->rumors = (GPtrArray *)g_steal_pointer(&staged);
	return TRUE;
}
