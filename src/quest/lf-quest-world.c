/*
 * lf-quest-world.c - what the quest machine needs from the game
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The interface's wrappers.  Each calls the implementation's member
 * when it has one and otherwise returns the neutral default documented
 * in the header, so a partial world (the M7 session world has no towns
 * yet) is always safe to run quests against.
 */

#include "librefall.h"
#include "quest/lf-quest-world.h"

#include <string.h>

G_DEFINE_ENUM_TYPE(LfQuestSiteKind, lf_quest_site_kind,
	G_DEFINE_ENUM_VALUE(LF_QUEST_SITE_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_SITE_BUILDING, "building"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_SITE_DUNGEON, "dungeon"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_SITE_EXTERIOR, "exterior"))

G_DEFINE_ENUM_TYPE(LfQuestEnvironment, lf_quest_environment,
	G_DEFINE_ENUM_VALUE(LF_QUEST_ENVIRONMENT_SEASON, "season"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_ENVIRONMENT_WEATHER, "weather"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_ENVIRONMENT_CLIMATE, "climate"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_ENVIRONMENT_CLIMATE_BASE, "climate-base"))

G_DEFINE_ENUM_TYPE(LfQuestMessageKind, lf_quest_message_kind,
	G_DEFINE_ENUM_VALUE(LF_QUEST_MESSAGE_POPUP, "popup"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_MESSAGE_QUEST_COMPLETE, "quest-complete"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_MESSAGE_NOTE, "note"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_MESSAGE_RUMOR, "rumor"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_MESSAGE_HUD, "hud"))

G_DEFINE_FLAGS_TYPE(LfQuestResourceFlags, lf_quest_resource_flags,
	G_DEFINE_ENUM_VALUE(LF_QUEST_RESOURCE_FLAG_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_RESOURCE_FLAG_HIDDEN, "hidden"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_RESOURCE_FLAG_MUTED, "muted"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_RESOURCE_FLAG_DESTROYED, "destroyed"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_RESOURCE_FLAG_QUESTOR, "questor"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_RESOURCE_FLAG_RESTRAINED, "restrained"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_RESOURCE_FLAG_PERMANENT, "permanent"))

G_DEFINE_ENUM_TYPE(LfQuestFoeCommand, lf_quest_foe_command,
	G_DEFINE_ENUM_VALUE(LF_QUEST_FOE_RESTRAIN, "restrain"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_FOE_UNRESTRAIN, "unrestrain"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_FOE_REMOVE, "remove"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_FOE_KILL, "kill"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_FOE_CAST_SPELL, "cast-spell"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_FOE_INFIGHTING, "infighting"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_FOE_TEAM, "team"))

G_DEFINE_ENUM_TYPE(LfQuestTalkKind, lf_quest_talk_kind,
	G_DEFINE_ENUM_VALUE(LF_QUEST_TALK_ADD_DIALOG, "add-dialog"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_TALK_DIALOG_LINK, "dialog-link"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_TALK_RUMOR, "rumor"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_TALK_ADD_QUESTOR, "add-questor"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_TALK_DROP_QUESTOR, "drop-questor"))

G_DEFINE_ENUM_TYPE(LfQuestMediaKind, lf_quest_media_kind,
	G_DEFINE_ENUM_VALUE(LF_QUEST_MEDIA_SOUND, "sound"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_MEDIA_VIDEO, "video"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_MEDIA_SONG, "song"))

G_DEFINE_ENUM_TYPE(LfQuestPlayerEffect, lf_quest_player_effect,
	G_DEFINE_ENUM_VALUE(LF_QUEST_EFFECT_DISEASE, "disease"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_EFFECT_CURE_DISEASE, "cure-disease"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_EFFECT_CURE_VAMPIRISM, "cure-vampirism"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_EFFECT_CURE_LYCANTHROPY, "cure-lycanthropy"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_EFFECT_TRAIN_SKILL, "train-skill"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_EFFECT_CRIME, "crime"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_EFFECT_CITY_GUARDS, "city-guards"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_EFFECT_ENEMIES_HOSTILE, "enemies-hostile"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_EFFECT_ENEMIES_CLEAR, "enemies-clear"),
	G_DEFINE_ENUM_VALUE(LF_QUEST_EFFECT_WORLD_UPDATE, "world-update"))

/* --- LfQuestBinding --- */

G_DEFINE_BOXED_TYPE(LfQuestBinding, lf_quest_binding, lf_quest_binding_copy, lf_quest_binding_free)

void
lf_quest_binding_init(
	LfQuestBinding *binding,
	const gchar    *name
){
	g_return_if_fail(binding != NULL);

	memset(binding, 0, sizeof(LfQuestBinding));
	binding->name = g_strdup(name);
	binding->site_kind = LF_QUEST_SITE_NONE;
	binding->region = -1;
	binding->location = -1;
	binding->building = -1;
	binding->map_x = -1;
	binding->map_y = -1;
	binding->faction_id = -1;
	binding->gender = LF_QUEST_GENDER_ANY;
	binding->gold = -1;
}

void
lf_quest_binding_clear(LfQuestBinding *binding)
{
	g_return_if_fail(binding != NULL);

	g_clear_pointer(&binding->name, g_free);
	g_clear_pointer(&binding->location_name, g_free);
	g_clear_pointer(&binding->place_name, g_free);
	g_clear_pointer(&binding->region_name, g_free);
	g_clear_pointer(&binding->details, g_free);
	g_clear_pointer(&binding->faction_name, g_free);
}

LfQuestBinding *
lf_quest_binding_copy(const LfQuestBinding *binding)
{
	LfQuestBinding *copy;

	g_return_val_if_fail(binding != NULL, NULL);

	copy = g_new0(LfQuestBinding, 1);
	*copy = *binding;
	copy->name = g_strdup(binding->name);
	copy->location_name = g_strdup(binding->location_name);
	copy->place_name = g_strdup(binding->place_name);
	copy->region_name = g_strdup(binding->region_name);
	copy->details = g_strdup(binding->details);
	copy->faction_name = g_strdup(binding->faction_name);
	return copy;
}

void
lf_quest_binding_free(LfQuestBinding *binding)
{
	if (binding == NULL)
		return;
	lf_quest_binding_clear(binding);
	g_free(binding);
}

/* --- interface --- */

G_DEFINE_INTERFACE(LfQuestWorld, lf_quest_world, G_TYPE_OBJECT)

static void
lf_quest_world_default_init(LfQuestWorldInterface *iface)
{
	(void)iface;
}

#define IFACE(self) (LF_QUEST_WORLD_GET_IFACE(self))

guint64
lf_quest_world_get_time(LfQuestWorld *self)
{
	g_return_val_if_fail(LF_IS_QUEST_WORLD(self), 0);
	return IFACE(self)->get_time != NULL ? IFACE(self)->get_time(self) : 0;
}

gint
lf_quest_world_get_player_level(LfQuestWorld *self)
{
	g_return_val_if_fail(LF_IS_QUEST_WORLD(self), 1);
	return IFACE(self)->get_player_level != NULL ? IFACE(self)->get_player_level(self) : 1;
}

gint
lf_quest_world_get_player_skill(
	LfQuestWorld *self,
	gint          skill
){
	g_return_val_if_fail(LF_IS_QUEST_WORLD(self), 0);
	return IFACE(self)->get_player_skill != NULL ? IFACE(self)->get_player_skill(self, skill) : 0;
}

gint
lf_quest_world_get_player_attribute(
	LfQuestWorld *self,
	gint          attribute
){
	g_return_val_if_fail(LF_IS_QUEST_WORLD(self), 0);
	return IFACE(self)->get_player_attribute != NULL
		? IFACE(self)->get_player_attribute(self, attribute) : 0;
}

gint
lf_quest_world_get_player_gold(LfQuestWorld *self)
{
	g_return_val_if_fail(LF_IS_QUEST_WORLD(self), 0);
	return IFACE(self)->get_player_gold != NULL ? IFACE(self)->get_player_gold(self) : 0;
}

void
lf_quest_world_set_player_gold(
	LfQuestWorld *self,
	gint          gold
){
	g_return_if_fail(LF_IS_QUEST_WORLD(self));
	if (IFACE(self)->set_player_gold != NULL)
		IFACE(self)->set_player_gold(self, gold);
}

gint
lf_quest_world_get_reputation(
	LfQuestWorld *self,
	gint          faction
){
	g_return_val_if_fail(LF_IS_QUEST_WORLD(self), 0);
	return IFACE(self)->get_reputation != NULL ? IFACE(self)->get_reputation(self, faction) : 0;
}

void
lf_quest_world_change_reputation(
	LfQuestWorld *self,
	gint          faction,
	gint          delta
){
	g_return_if_fail(LF_IS_QUEST_WORLD(self));
	if (IFACE(self)->change_reputation != NULL)
		IFACE(self)->change_reputation(self, faction, delta);
}

void
lf_quest_world_change_legal_reputation(
	LfQuestWorld *self,
	gint          delta
){
	g_return_if_fail(LF_IS_QUEST_WORLD(self));
	if (IFACE(self)->change_legal_reputation != NULL)
		IFACE(self)->change_legal_reputation(self, delta);
}

gint
lf_quest_world_get_environment(
	LfQuestWorld       *self,
	LfQuestEnvironment  what
){
	g_return_val_if_fail(LF_IS_QUEST_WORLD(self), -1);
	return IFACE(self)->get_environment != NULL ? IFACE(self)->get_environment(self, what) : -1;
}

gboolean
lf_quest_world_is_player_in_town(LfQuestWorld *self)
{
	g_return_val_if_fail(LF_IS_QUEST_WORLD(self), TRUE);
	return IFACE(self)->is_player_in_town != NULL ? IFACE(self)->is_player_in_town(self) : TRUE;
}

gboolean
lf_quest_world_bind_resource(
	LfQuestWorld    *self,
	LfQuest         *quest,
	guint64          uid,
	guint            resource,
	LfQuestBinding  *binding,
	GError         **error
){
	g_return_val_if_fail(LF_IS_QUEST_WORLD(self), FALSE);
	g_return_val_if_fail(binding != NULL, FALSE);

	if (IFACE(self)->bind_resource == NULL)
		return FALSE;
	return IFACE(self)->bind_resource(self, quest, uid, resource, binding, error);
}

void
lf_quest_world_quest_ended(
	LfQuestWorld *self,
	LfQuest      *quest,
	guint64       uid
){
	g_return_if_fail(LF_IS_QUEST_WORLD(self));
	if (IFACE(self)->quest_ended != NULL)
		IFACE(self)->quest_ended(self, quest, uid);
}

gboolean
lf_quest_world_is_player_at(
	LfQuestWorld         *self,
	const LfQuestBinding *site
){
	g_return_val_if_fail(LF_IS_QUEST_WORLD(self), FALSE);

	if (site == NULL || site->site_kind == LF_QUEST_SITE_NONE || IFACE(self)->is_player_at == NULL)
		return FALSE;
	return IFACE(self)->is_player_at(self, site);
}

gboolean
lf_quest_world_is_player_at_type(
	LfQuestWorld *self,
	gint          p1,
	gint          p2,
	gint          p3
){
	g_return_val_if_fail(LF_IS_QUEST_WORLD(self), FALSE);
	return IFACE(self)->is_player_at_type != NULL
		? IFACE(self)->is_player_at_type(self, p1, p2, p3) : FALSE;
}

gint
lf_quest_world_get_travel_minutes(
	LfQuestWorld         *self,
	const LfQuestBinding *site
){
	g_return_val_if_fail(LF_IS_QUEST_WORLD(self), -1);
	return IFACE(self)->get_travel_minutes != NULL
		? IFACE(self)->get_travel_minutes(self, site) : -1;
}

void
lf_quest_world_place_resource(
	LfQuestWorld         *self,
	LfQuest              *quest,
	guint64               uid,
	guint                 resource,
	const LfQuestBinding *site,
	gint                  marker
){
	g_return_if_fail(LF_IS_QUEST_WORLD(self));
	if (IFACE(self)->place_resource != NULL)
		IFACE(self)->place_resource(self, quest, uid, resource, site, marker);
}

void
lf_quest_world_resource_changed(
	LfQuestWorld *self,
	LfQuest      *quest,
	guint64       uid,
	guint         resource,
	guint         flags
){
	g_return_if_fail(LF_IS_QUEST_WORLD(self));
	if (IFACE(self)->resource_changed != NULL)
		IFACE(self)->resource_changed(self, quest, uid, resource, flags);
}

gboolean
lf_quest_world_player_has_item(
	LfQuestWorld *self,
	LfQuest      *quest,
	guint64       uid,
	guint         item
){
	g_return_val_if_fail(LF_IS_QUEST_WORLD(self), FALSE);
	return IFACE(self)->player_has_item != NULL
		? IFACE(self)->player_has_item(self, quest, uid, item) : FALSE;
}

void
lf_quest_world_give_item(
	LfQuestWorld      *self,
	LfQuest           *quest,
	guint64            uid,
	guint              item,
	gint               target,
	LfQuestGivePcMode  mode
){
	g_return_if_fail(LF_IS_QUEST_WORLD(self));
	if (IFACE(self)->give_item != NULL)
		IFACE(self)->give_item(self, quest, uid, item, target, mode);
}

void
lf_quest_world_take_item(
	LfQuestWorld *self,
	LfQuest      *quest,
	guint64       uid,
	guint         item
){
	g_return_if_fail(LF_IS_QUEST_WORLD(self));
	if (IFACE(self)->take_item != NULL)
		IFACE(self)->take_item(self, quest, uid, item);
}

gint
lf_quest_world_spawn_foe(
	LfQuestWorld *self,
	LfQuest      *quest,
	guint64       uid,
	guint         foe,
	gint          count,
	gboolean      send
){
	g_return_val_if_fail(LF_IS_QUEST_WORLD(self), 0);
	return IFACE(self)->spawn_foe != NULL
		? IFACE(self)->spawn_foe(self, quest, uid, foe, count, send) : 0;
}

void
lf_quest_world_foe_command(
	LfQuestWorld      *self,
	LfQuest           *quest,
	guint64            uid,
	guint              foe,
	LfQuestFoeCommand  command,
	gint               value,
	const gchar       *text
){
	g_return_if_fail(LF_IS_QUEST_WORLD(self));
	if (IFACE(self)->foe_command != NULL)
		IFACE(self)->foe_command(self, quest, uid, foe, command, value, text);
}

void
lf_quest_world_show_message(
	LfQuestWorld        *self,
	LfQuest             *quest,
	guint64              uid,
	LfQuestMessageKind   kind,
	guint                message,
	const gchar * const *lines
){
	g_return_if_fail(LF_IS_QUEST_WORLD(self));
	if (IFACE(self)->show_message != NULL)
		IFACE(self)->show_message(self, quest, uid, kind, message, lines);
}

void
lf_quest_world_show_prompt(
	LfQuestWorld        *self,
	LfQuest             *quest,
	guint64              uid,
	guint                prompt,
	guint                message,
	const gchar * const *lines,
	const gint          *buttons,
	guint                n_buttons
){
	g_return_if_fail(LF_IS_QUEST_WORLD(self));
	if (IFACE(self)->show_prompt != NULL)
		IFACE(self)->show_prompt(self, quest, uid, prompt, message, lines, buttons, n_buttons);
}

void
lf_quest_world_talk(
	LfQuestWorld    *self,
	LfQuest         *quest,
	guint64          uid,
	LfQuestTalkKind  kind,
	gint             place,
	gint             person,
	gint             item,
	guint            message
){
	g_return_if_fail(LF_IS_QUEST_WORLD(self));
	if (IFACE(self)->talk != NULL)
		IFACE(self)->talk(self, quest, uid, kind, place, person, item, message);
}

void
lf_quest_world_escort_face(
	LfQuestWorld *self,
	LfQuest      *quest,
	guint64       uid,
	guint         resource,
	gboolean      add
){
	g_return_if_fail(LF_IS_QUEST_WORLD(self));
	if (IFACE(self)->escort_face != NULL)
		IFACE(self)->escort_face(self, quest, uid, resource, add);
}

void
lf_quest_world_reveal(
	LfQuestWorld         *self,
	const LfQuestBinding *site,
	gboolean              read_map
){
	g_return_if_fail(LF_IS_QUEST_WORLD(self));
	if (IFACE(self)->reveal != NULL && site != NULL)
		IFACE(self)->reveal(self, site, read_map);
}

gboolean
lf_quest_world_teleport(
	LfQuestWorld         *self,
	const LfQuestBinding *site,
	gint                  marker
){
	g_return_val_if_fail(LF_IS_QUEST_WORLD(self), FALSE);

	if (site == NULL || site->site_kind == LF_QUEST_SITE_NONE || IFACE(self)->teleport == NULL)
		return FALSE;
	return IFACE(self)->teleport(self, site, marker);
}

void
lf_quest_world_play_media(
	LfQuestWorld     *self,
	LfQuestMediaKind  kind,
	gint              id,
	const gchar      *name
){
	g_return_if_fail(LF_IS_QUEST_WORLD(self));
	if (IFACE(self)->play_media != NULL)
		IFACE(self)->play_media(self, kind, id, name);
}

void
lf_quest_world_player_effect(
	LfQuestWorld        *self,
	LfQuestPlayerEffect  effect,
	gint                 value,
	const gchar         *text
){
	g_return_if_fail(LF_IS_QUEST_WORLD(self));
	if (IFACE(self)->player_effect != NULL)
		IFACE(self)->player_effect(self, effect, value, text);
}

gchar *
lf_quest_world_expand_macro(
	LfQuestWorld *self,
	LfQuest      *quest,
	guint64       uid,
	const gchar  *macro
){
	g_return_val_if_fail(LF_IS_QUEST_WORLD(self), NULL);
	return IFACE(self)->expand_macro != NULL
		? IFACE(self)->expand_macro(self, quest, uid, macro) : NULL;
}
