/*
 * lf-quest-world.h - what the quest machine needs from the game
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_QUEST_WORLD_H
#define LF_QUEST_WORLD_H

#include <glib-object.h>
#include "quest/lf-quest.h"

G_BEGIN_DECLS

/**
 * LfQuestSiteKind:
 * @LF_QUEST_SITE_NONE: not bound to a site (the world cannot place it)
 * @LF_QUEST_SITE_BUILDING: a building interior in a town
 * @LF_QUEST_SITE_DUNGEON: a dungeon
 * @LF_QUEST_SITE_EXTERIOR: a town or location exterior
 *
 * What a bound place resource (or a person's home) is.
 */
typedef enum {
	LF_QUEST_SITE_NONE,
	LF_QUEST_SITE_BUILDING,
	LF_QUEST_SITE_DUNGEON,
	LF_QUEST_SITE_EXTERIOR
} LfQuestSiteKind;

GType lf_quest_site_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_QUEST_SITE_KIND (lf_quest_site_kind_get_type())

/**
 * LfQuestEnvironment:
 * @LF_QUEST_ENVIRONMENT_SEASON: the season, index into fall, summer,
 *   spring, winter
 * @LF_QUEST_ENVIRONMENT_WEATHER: the weather, index into sunny, cloudy,
 *   overcast, fog, rain, thunder, snow
 * @LF_QUEST_ENVIRONMENT_CLIMATE: the climate where the player is, index
 *   into desert, desert2, mountain, mountainwoods, rainforest, ocean,
 *   swamp, subtropical, woodlands, hauntedwoodlands
 * @LF_QUEST_ENVIRONMENT_CLIMATE_BASE: the base climate, index into
 *   desert, mountain, temperate, swamp
 *
 * What lf_quest_world_get_environment() reports (the season, weather
 * and climate conditions compare with these indices).
 */
typedef enum {
	LF_QUEST_ENVIRONMENT_SEASON,
	LF_QUEST_ENVIRONMENT_WEATHER,
	LF_QUEST_ENVIRONMENT_CLIMATE,
	LF_QUEST_ENVIRONMENT_CLIMATE_BASE
} LfQuestEnvironment;

GType lf_quest_environment_get_type(void) G_GNUC_CONST;
#define LF_TYPE_QUEST_ENVIRONMENT (lf_quest_environment_get_type())

/**
 * LfQuestMessageKind:
 * @LF_QUEST_MESSAGE_POPUP: a message box (say, saying N, end quest ...)
 * @LF_QUEST_MESSAGE_QUEST_COMPLETE: the "quest complete" box give-pc
 *   shows before offering the reward
 * @LF_QUEST_MESSAGE_NOTE: a notebook entry (journal note)
 * @LF_QUEST_MESSAGE_RUMOR: a rumour for the talk system (rumor mill)
 * @LF_QUEST_MESSAGE_HUD: a short line for the HUD message area
 *
 * How the game should present a quest message.
 */
typedef enum {
	LF_QUEST_MESSAGE_POPUP,
	LF_QUEST_MESSAGE_QUEST_COMPLETE,
	LF_QUEST_MESSAGE_NOTE,
	LF_QUEST_MESSAGE_RUMOR,
	LF_QUEST_MESSAGE_HUD
} LfQuestMessageKind;

GType lf_quest_message_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_QUEST_MESSAGE_KIND (lf_quest_message_kind_get_type())

/**
 * LfQuestResourceFlags:
 * @LF_QUEST_RESOURCE_FLAG_NONE: nothing
 * @LF_QUEST_RESOURCE_FLAG_HIDDEN: hidden (hide npc)
 * @LF_QUEST_RESOURCE_FLAG_MUTED: will not talk (mute npc)
 * @LF_QUEST_RESOURCE_FLAG_DESTROYED: removed for good (destroy npc)
 * @LF_QUEST_RESOURCE_FLAG_QUESTOR: a questor (add as questor)
 * @LF_QUEST_RESOURCE_FLAG_RESTRAINED: a foe that will not attack
 * @LF_QUEST_RESOURCE_FLAG_PERMANENT: an item made ordinary
 *
 * The presentation state of a resource, reported to the world each
 * time it changes.
 */
typedef enum {
	LF_QUEST_RESOURCE_FLAG_NONE = 0,
	LF_QUEST_RESOURCE_FLAG_HIDDEN = 1 << 0,
	LF_QUEST_RESOURCE_FLAG_MUTED = 1 << 1,
	LF_QUEST_RESOURCE_FLAG_DESTROYED = 1 << 2,
	LF_QUEST_RESOURCE_FLAG_QUESTOR = 1 << 3,
	LF_QUEST_RESOURCE_FLAG_RESTRAINED = 1 << 4,
	LF_QUEST_RESOURCE_FLAG_PERMANENT = 1 << 5
} LfQuestResourceFlags;

GType lf_quest_resource_flags_get_type(void) G_GNUC_CONST;
#define LF_TYPE_QUEST_RESOURCE_FLAGS (lf_quest_resource_flags_get_type())

/**
 * LfQuestFoeCommand:
 * @LF_QUEST_FOE_RESTRAIN: stop the foe's enemies attacking
 * @LF_QUEST_FOE_UNRESTRAIN: let them attack again
 * @LF_QUEST_FOE_REMOVE: remove the foe's spawned enemies
 * @LF_QUEST_FOE_KILL: kill the foe's spawned enemies
 * @LF_QUEST_FOE_CAST_SPELL: cast spell @value (or the custom spell
 *   named by the text) on them
 * @LF_QUEST_FOE_INFIGHTING: @value 1: other enemies may attack them
 * @LF_QUEST_FOE_TEAM: put them in team @value (or the team named by the
 *   text)
 *
 * Orders the machine gives the world about a foe resource.
 */
typedef enum {
	LF_QUEST_FOE_RESTRAIN,
	LF_QUEST_FOE_UNRESTRAIN,
	LF_QUEST_FOE_REMOVE,
	LF_QUEST_FOE_KILL,
	LF_QUEST_FOE_CAST_SPELL,
	LF_QUEST_FOE_INFIGHTING,
	LF_QUEST_FOE_TEAM
} LfQuestFoeCommand;

GType lf_quest_foe_command_get_type(void) G_GNUC_CONST;
#define LF_TYPE_QUEST_FOE_COMMAND (lf_quest_foe_command_get_type())

/**
 * LfQuestTalkKind:
 * @LF_QUEST_TALK_ADD_DIALOG: add topics for a place, person and/or item
 * @LF_QUEST_TALK_DIALOG_LINK: link topics for a place, person and/or item
 * @LF_QUEST_TALK_RUMOR: add a rumour (the message)
 * @LF_QUEST_TALK_ADD_QUESTOR: a person becomes a questor
 * @LF_QUEST_TALK_DROP_QUESTOR: a person stops being a questor
 *
 * Requests for the talk system (M6).
 */
typedef enum {
	LF_QUEST_TALK_ADD_DIALOG,
	LF_QUEST_TALK_DIALOG_LINK,
	LF_QUEST_TALK_RUMOR,
	LF_QUEST_TALK_ADD_QUESTOR,
	LF_QUEST_TALK_DROP_QUESTOR
} LfQuestTalkKind;

GType lf_quest_talk_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_QUEST_TALK_KIND (lf_quest_talk_kind_get_type())

/**
 * LfQuestMediaKind:
 * @LF_QUEST_MEDIA_SOUND: a sound effect (Quests-Sounds / DAGGER.SND id)
 * @LF_QUEST_MEDIA_VIDEO: a video (ANIMnnnn.VID number)
 * @LF_QUEST_MEDIA_SONG: a song by name
 *
 * What lf_quest_world_play_media() plays.
 */
typedef enum {
	LF_QUEST_MEDIA_SOUND,
	LF_QUEST_MEDIA_VIDEO,
	LF_QUEST_MEDIA_SONG
} LfQuestMediaKind;

GType lf_quest_media_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_QUEST_MEDIA_KIND (lf_quest_media_kind_get_type())

/**
 * LfQuestPlayerEffect:
 * @LF_QUEST_EFFECT_DISEASE: give the player disease @value
 * @LF_QUEST_EFFECT_CURE_DISEASE: cure disease @value
 * @LF_QUEST_EFFECT_CURE_VAMPIRISM: cure vampirism
 * @LF_QUEST_EFFECT_CURE_LYCANTHROPY: cure lycanthropy
 * @LF_QUEST_EFFECT_TRAIN_SKILL: train skill @value
 * @LF_QUEST_EFFECT_CRIME: the player is wanted for the crime named by
 *   the text
 * @LF_QUEST_EFFECT_CITY_GUARDS: spawn city guards (@value 1: at once)
 * @LF_QUEST_EFFECT_ENEMIES_HOSTILE: make every enemy hostile
 * @LF_QUEST_EFFECT_ENEMIES_CLEAR: remove every enemy
 * @LF_QUEST_EFFECT_WORLD_UPDATE: apply the "worldupdate" line in the text
 *
 * Effects on the player or the world that need other subsystems.
 */
typedef enum {
	LF_QUEST_EFFECT_DISEASE,
	LF_QUEST_EFFECT_CURE_DISEASE,
	LF_QUEST_EFFECT_CURE_VAMPIRISM,
	LF_QUEST_EFFECT_CURE_LYCANTHROPY,
	LF_QUEST_EFFECT_TRAIN_SKILL,
	LF_QUEST_EFFECT_CRIME,
	LF_QUEST_EFFECT_CITY_GUARDS,
	LF_QUEST_EFFECT_ENEMIES_HOSTILE,
	LF_QUEST_EFFECT_ENEMIES_CLEAR,
	LF_QUEST_EFFECT_WORLD_UPDATE
} LfQuestPlayerEffect;

GType lf_quest_player_effect_get_type(void) G_GNUC_CONST;
#define LF_TYPE_QUEST_PLAYER_EFFECT (lf_quest_player_effect_get_type())

#define LF_TYPE_QUEST_BINDING (lf_quest_binding_get_type())

/**
 * LfQuestBinding:
 * @name: (nullable): the display name ("_symbol_" macros): a person's
 *   name, an item's name, a place's building or dungeon name, a foe's
 *   name
 * @location_name: (nullable): the town or location ("__symbol_")
 * @place_name: (nullable): the building or dungeon the resource is in
 *   ("___symbol_")
 * @region_name: (nullable): the region ("____symbol_")
 * @details: (nullable): the "=symbol_" text, when the world has one
 * @faction_name: (nullable): the "==symbol_" text
 * @site_kind: what the site is; %LF_QUEST_SITE_NONE when unbound
 * @region: region index, -1
 * @location: location index in the region, -1
 * @building: building key or record, -1
 * @map_x: map pixel x, -1
 * @map_y: map pixel y, -1
 * @faction_id: persons: the faction the NPC belongs to, -1
 * @gender: persons: the chosen gender
 * @gold: gold items: the amount
 *
 * How the world realised one quest resource: the site a place resolved
 * to (or a person's home), the names text macros expand to.  The
 * machine fills defaults (names = the symbol, everything else -1 /
 * none) before lf_quest_world_bind_resource().  A boxed type.
 */
typedef struct {
	gchar            *name;
	gchar            *location_name;
	gchar            *place_name;
	gchar            *region_name;
	gchar            *details;
	gchar            *faction_name;
	LfQuestSiteKind   site_kind;
	gint              region;
	gint              location;
	gint              building;
	gint              map_x;
	gint              map_y;
	gint              faction_id;
	LfQuestGender     gender;
	gint              gold;
} LfQuestBinding;

GType
lf_quest_binding_get_type(void) G_GNUC_CONST;

/**
 * lf_quest_binding_init:
 * @binding: (out caller-allocates): the binding to fill
 * @name: (nullable): the default display name
 *
 * Fills @binding with defaults (strings %NULL except @name, integers
 * -1, no site).  Release it with lf_quest_binding_clear().
 */
void
lf_quest_binding_init(
	LfQuestBinding *binding,
	const gchar    *name
);

/**
 * lf_quest_binding_clear:
 * @binding: a binding
 *
 * Frees the strings of a caller-allocated binding.
 */
void
lf_quest_binding_clear(LfQuestBinding *binding);

/**
 * lf_quest_binding_copy:
 * @binding: an #LfQuestBinding
 *
 * Returns: (transfer full): a deep copy
 */
LfQuestBinding *
lf_quest_binding_copy(const LfQuestBinding *binding);

/**
 * lf_quest_binding_free:
 * @binding: (nullable): an #LfQuestBinding
 */
void
lf_quest_binding_free(LfQuestBinding *binding);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfQuestBinding, lf_quest_binding_free)

#define LF_TYPE_QUEST_WORLD (lf_quest_world_get_type())

G_DECLARE_INTERFACE(LfQuestWorld, lf_quest_world, LF, QUEST_WORLD, GObject)

/**
 * LfQuestWorldInterface:
 * @parent_iface: the parent interface
 * @get_time: game time in seconds since year 0 (Daggerfall's
 *   DaggerfallDateTime.ToSeconds)
 * @get_player_level: the player's level
 * @get_player_skill: a skill value (#LfSkill)
 * @get_player_attribute: an attribute value (#LfAttribute)
 * @get_player_gold: gold the player carries
 * @set_player_gold: replaces the player's gold
 * @get_reputation: reputation with a faction
 * @change_reputation: changes reputation with a faction
 * @change_legal_reputation: changes legal reputation in the current
 *   region
 * @get_environment: season, weather or climate index; -1 unknown
 * @is_player_in_town: the player is in a town during the day (reward
 *   offers wait for it)
 * @bind_resource: realise a resource when its quest starts (pick a
 *   site for a place, an NPC for a person, an item); return %FALSE to
 *   leave it unbound
 * @quest_ended: the quest was tombstoned: forget its placed resources
 * @is_player_at: the player is at a bound site
 * @is_player_at_type: the player is in a building (p1 0) or dungeon
 *   (p1 1) of a type (Quests-Places p2/p3)
 * @get_travel_minutes: cautious travel time to a site, -1 unknown
 * @place_resource: put an item, foe or person at a site (spawned when
 *   the player gets there; @marker -1 any)
 * @resource_changed: a resource's #LfQuestResourceFlags changed
 * @player_has_item: the player carries a quest item
 * @give_item: put a quest item in the player's inventory (@target -1)
 *   or a foe's / person's (@target a resource), with a give-pc mode
 * @take_item: take a quest item from the player
 * @spawn_foe: spawn @count enemies of a foe resource near the player
 *   ("send": only in a town); returns how many spawned (0: try later)
 * @foe_command: act on a foe's spawned enemies
 * @show_message: present a message (already macro-expanded lines)
 * @show_prompt: ask a question; answer with
 *   lf_quest_machine_answer_prompt()
 * @talk: talk-system requests (topics, rumours, questors)
 * @escort_face: add or drop a face on the escort bar
 * @reveal: mark a site on the travel map
 * @teleport: move the player into a site
 * @play_media: play a sound, video or song
 * @player_effect: diseases, cures, training, crime, guards, enemies,
 *   world updates
 * @expand_macro: expand a context macro ("%pcn"); %NULL keeps it
 *
 * The game services the quest machine runs against.  Every member is
 * optional: lf_quest_world_*() wrappers return neutral defaults (time
 * 0, level 1, no site, nothing carried) for missing ones, so a world
 * implements what its milestone supports and quests degrade (a place
 * that cannot be bound is never "here") instead of failing.
 * #LfQuestSessionWorld implements it on an #LfSession; the hermetic
 * tests use a scripted fake.  See docs/quests/world.org.
 */
struct _LfQuestWorldInterface {
	GTypeInterface parent_iface;

	guint64  (*get_time)               (LfQuestWorld *self);
	gint     (*get_player_level)       (LfQuestWorld *self);
	gint     (*get_player_skill)       (LfQuestWorld *self,
	                                    gint          skill);
	gint     (*get_player_attribute)   (LfQuestWorld *self,
	                                    gint          attribute);
	gint     (*get_player_gold)        (LfQuestWorld *self);
	void     (*set_player_gold)        (LfQuestWorld *self,
	                                    gint          gold);
	gint     (*get_reputation)         (LfQuestWorld *self,
	                                    gint          faction);
	void     (*change_reputation)      (LfQuestWorld *self,
	                                    gint          faction,
	                                    gint          delta);
	void     (*change_legal_reputation)(LfQuestWorld *self,
	                                    gint          delta);
	gint     (*get_environment)        (LfQuestWorld       *self,
	                                    LfQuestEnvironment  what);
	gboolean (*is_player_in_town)      (LfQuestWorld *self);
	gboolean (*bind_resource)          (LfQuestWorld    *self,
	                                    LfQuest         *quest,
	                                    guint64          uid,
	                                    guint            resource,
	                                    LfQuestBinding  *binding,
	                                    GError         **error);
	void     (*quest_ended)            (LfQuestWorld *self,
	                                    LfQuest      *quest,
	                                    guint64       uid);
	gboolean (*is_player_at)           (LfQuestWorld         *self,
	                                    const LfQuestBinding *site);
	gboolean (*is_player_at_type)      (LfQuestWorld *self,
	                                    gint          p1,
	                                    gint          p2,
	                                    gint          p3);
	gint     (*get_travel_minutes)     (LfQuestWorld         *self,
	                                    const LfQuestBinding *site);
	void     (*place_resource)         (LfQuestWorld         *self,
	                                    LfQuest              *quest,
	                                    guint64               uid,
	                                    guint                 resource,
	                                    const LfQuestBinding *site,
	                                    gint                  marker);
	void     (*resource_changed)       (LfQuestWorld *self,
	                                    LfQuest      *quest,
	                                    guint64       uid,
	                                    guint         resource,
	                                    guint         flags);
	gboolean (*player_has_item)        (LfQuestWorld *self,
	                                    LfQuest      *quest,
	                                    guint64       uid,
	                                    guint         item);
	void     (*give_item)              (LfQuestWorld      *self,
	                                    LfQuest           *quest,
	                                    guint64            uid,
	                                    guint              item,
	                                    gint               target,
	                                    LfQuestGivePcMode  mode);
	void     (*take_item)              (LfQuestWorld *self,
	                                    LfQuest      *quest,
	                                    guint64       uid,
	                                    guint         item);
	gint     (*spawn_foe)              (LfQuestWorld *self,
	                                    LfQuest      *quest,
	                                    guint64       uid,
	                                    guint         foe,
	                                    gint          count,
	                                    gboolean      send);
	void     (*foe_command)            (LfQuestWorld      *self,
	                                    LfQuest           *quest,
	                                    guint64            uid,
	                                    guint              foe,
	                                    LfQuestFoeCommand  command,
	                                    gint               value,
	                                    const gchar       *text);
	void     (*show_message)           (LfQuestWorld        *self,
	                                    LfQuest             *quest,
	                                    guint64              uid,
	                                    LfQuestMessageKind   kind,
	                                    guint                message,
	                                    const gchar * const *lines);
	void     (*show_prompt)            (LfQuestWorld        *self,
	                                    LfQuest             *quest,
	                                    guint64              uid,
	                                    guint                prompt,
	                                    guint                message,
	                                    const gchar * const *lines,
	                                    const gint          *buttons,
	                                    guint                n_buttons);
	void     (*talk)                   (LfQuestWorld    *self,
	                                    LfQuest         *quest,
	                                    guint64          uid,
	                                    LfQuestTalkKind  kind,
	                                    gint             place,
	                                    gint             person,
	                                    gint             item,
	                                    guint            message);
	void     (*escort_face)            (LfQuestWorld *self,
	                                    LfQuest      *quest,
	                                    guint64       uid,
	                                    guint         resource,
	                                    gboolean      add);
	void     (*reveal)                 (LfQuestWorld         *self,
	                                    const LfQuestBinding *site,
	                                    gboolean              read_map);
	gboolean (*teleport)               (LfQuestWorld         *self,
	                                    const LfQuestBinding *site,
	                                    gint                  marker);
	void     (*play_media)             (LfQuestWorld     *self,
	                                    LfQuestMediaKind  kind,
	                                    gint              id,
	                                    const gchar      *name);
	void     (*player_effect)          (LfQuestWorld        *self,
	                                    LfQuestPlayerEffect  effect,
	                                    gint                 value,
	                                    const gchar         *text);
	gchar *  (*expand_macro)           (LfQuestWorld *self,
	                                    LfQuest      *quest,
	                                    guint64       uid,
	                                    const gchar  *macro);
};

/**
 * lf_quest_world_get_time:
 * @self: an #LfQuestWorld
 *
 * Returns: game seconds since year 0; 0 without an implementation
 */
guint64
lf_quest_world_get_time(LfQuestWorld *self);

/**
 * lf_quest_world_get_player_level:
 * @self: an #LfQuestWorld
 *
 * Returns: the player's level; 1 without an implementation
 */
gint
lf_quest_world_get_player_level(LfQuestWorld *self);

/**
 * lf_quest_world_get_player_skill:
 * @self: an #LfQuestWorld
 * @skill: an #LfSkill
 *
 * Returns: the skill's value; 0 without an implementation
 */
gint
lf_quest_world_get_player_skill(
	LfQuestWorld *self,
	gint          skill
);

/**
 * lf_quest_world_get_player_attribute:
 * @self: an #LfQuestWorld
 * @attribute: an #LfAttribute
 *
 * Returns: the attribute's value; 0 without an implementation
 */
gint
lf_quest_world_get_player_attribute(
	LfQuestWorld *self,
	gint          attribute
);

/**
 * lf_quest_world_get_player_gold:
 * @self: an #LfQuestWorld
 *
 * Returns: the player's gold; 0 without an implementation
 */
gint
lf_quest_world_get_player_gold(LfQuestWorld *self);

/**
 * lf_quest_world_set_player_gold:
 * @self: an #LfQuestWorld
 * @gold: the new amount
 */
void
lf_quest_world_set_player_gold(
	LfQuestWorld *self,
	gint          gold
);

/**
 * lf_quest_world_get_reputation:
 * @self: an #LfQuestWorld
 * @faction: a faction id
 *
 * Returns: the reputation; 0 without an implementation
 */
gint
lf_quest_world_get_reputation(
	LfQuestWorld *self,
	gint          faction
);

/**
 * lf_quest_world_change_reputation:
 * @self: an #LfQuestWorld
 * @faction: a faction id
 * @delta: the change
 */
void
lf_quest_world_change_reputation(
	LfQuestWorld *self,
	gint          faction,
	gint          delta
);

/**
 * lf_quest_world_change_legal_reputation:
 * @self: an #LfQuestWorld
 * @delta: the change
 */
void
lf_quest_world_change_legal_reputation(
	LfQuestWorld *self,
	gint          delta
);

/**
 * lf_quest_world_get_environment:
 * @self: an #LfQuestWorld
 * @what: which index
 *
 * Returns: the index (see #LfQuestEnvironment), -1 unknown
 */
gint
lf_quest_world_get_environment(
	LfQuestWorld       *self,
	LfQuestEnvironment  what
);

/**
 * lf_quest_world_is_player_in_town:
 * @self: an #LfQuestWorld
 *
 * Returns: %TRUE when a reward offer may be shown; %TRUE without an
 *   implementation
 */
gboolean
lf_quest_world_is_player_in_town(LfQuestWorld *self);

/**
 * lf_quest_world_bind_resource:
 * @self: an #LfQuestWorld
 * @quest: the quest
 * @uid: the quest run
 * @resource: a resource index
 * @binding: (inout): defaults on entry, the result on
 *   return
 * @error: return location for a #GError
 *
 * Returns: %TRUE when the resource was bound; %FALSE (no error) leaves
 *   it unbound; %FALSE with an error stops the quest from starting
 */
gboolean
lf_quest_world_bind_resource(
	LfQuestWorld    *self,
	LfQuest         *quest,
	guint64          uid,
	guint            resource,
	LfQuestBinding  *binding,
	GError         **error
);

/**
 * lf_quest_world_quest_ended:
 * @self: an #LfQuestWorld
 * @quest: the quest
 * @uid: the quest run
 */
void
lf_quest_world_quest_ended(
	LfQuestWorld *self,
	LfQuest      *quest,
	guint64       uid
);

/**
 * lf_quest_world_is_player_at:
 * @self: an #LfQuestWorld
 * @site: a bound site
 *
 * Returns: %TRUE when the player is there; %FALSE for an unbound site
 *   or without an implementation
 */
gboolean
lf_quest_world_is_player_at(
	LfQuestWorld         *self,
	const LfQuestBinding *site
);

/**
 * lf_quest_world_is_player_at_type:
 * @self: an #LfQuestWorld
 * @p1: 0 building, 1 dungeon
 * @p2: building or dungeon type
 * @p3: detail
 *
 * Returns: %TRUE when the player is in such a place
 */
gboolean
lf_quest_world_is_player_at_type(
	LfQuestWorld *self,
	gint          p1,
	gint          p2,
	gint          p3
);

/**
 * lf_quest_world_get_travel_minutes:
 * @self: an #LfQuestWorld
 * @site: a bound site
 *
 * Returns: cautious travel time in minutes, -1 when unknown
 */
gint
lf_quest_world_get_travel_minutes(
	LfQuestWorld         *self,
	const LfQuestBinding *site
);

/**
 * lf_quest_world_place_resource:
 * @self: an #LfQuestWorld
 * @quest: the quest
 * @uid: the quest run
 * @resource: an item, foe or person resource
 * @site: where
 * @marker: the quest marker, -1 any
 */
void
lf_quest_world_place_resource(
	LfQuestWorld         *self,
	LfQuest              *quest,
	guint64               uid,
	guint                 resource,
	const LfQuestBinding *site,
	gint                  marker
);

/**
 * lf_quest_world_resource_changed:
 * @self: an #LfQuestWorld
 * @quest: the quest
 * @uid: the quest run
 * @resource: a resource index
 * @flags: the resource's #LfQuestResourceFlags
 */
void
lf_quest_world_resource_changed(
	LfQuestWorld *self,
	LfQuest      *quest,
	guint64       uid,
	guint         resource,
	guint         flags
);

/**
 * lf_quest_world_player_has_item:
 * @self: an #LfQuestWorld
 * @quest: the quest
 * @uid: the quest run
 * @item: an item resource
 *
 * Returns: %TRUE when the player carries it
 */
gboolean
lf_quest_world_player_has_item(
	LfQuestWorld *self,
	LfQuest      *quest,
	guint64       uid,
	guint         item
);

/**
 * lf_quest_world_give_item:
 * @self: an #LfQuestWorld
 * @quest: the quest
 * @uid: the quest run
 * @item: an item resource
 * @target: -1 for the player, else a foe or person resource
 * @mode: how the player receives it
 */
void
lf_quest_world_give_item(
	LfQuestWorld      *self,
	LfQuest           *quest,
	guint64            uid,
	guint              item,
	gint               target,
	LfQuestGivePcMode  mode
);

/**
 * lf_quest_world_take_item:
 * @self: an #LfQuestWorld
 * @quest: the quest
 * @uid: the quest run
 * @item: an item resource
 */
void
lf_quest_world_take_item(
	LfQuestWorld *self,
	LfQuest      *quest,
	guint64       uid,
	guint         item
);

/**
 * lf_quest_world_spawn_foe:
 * @self: an #LfQuestWorld
 * @quest: the quest
 * @uid: the quest run
 * @foe: a foe resource
 * @count: how many
 * @send: "send": only where the player is in a location
 *
 * Returns: how many spawned; 0 means try again on a later tick
 */
gint
lf_quest_world_spawn_foe(
	LfQuestWorld *self,
	LfQuest      *quest,
	guint64       uid,
	guint         foe,
	gint          count,
	gboolean      send
);

/**
 * lf_quest_world_foe_command:
 * @self: an #LfQuestWorld
 * @quest: the quest
 * @uid: the quest run
 * @foe: a foe resource
 * @command: what to do
 * @value: the command's number
 * @text: (nullable): the command's text
 */
void
lf_quest_world_foe_command(
	LfQuestWorld      *self,
	LfQuest           *quest,
	guint64            uid,
	guint              foe,
	LfQuestFoeCommand  command,
	gint               value,
	const gchar       *text
);

/**
 * lf_quest_world_show_message:
 * @self: an #LfQuestWorld
 * @quest: the quest
 * @uid: the quest run
 * @kind: how to present it
 * @message: the message id
 * @lines: (array zero-terminated=1): the expanded text ("<ce>" marks
 *   kept)
 */
void
lf_quest_world_show_message(
	LfQuestWorld        *self,
	LfQuest             *quest,
	guint64              uid,
	LfQuestMessageKind   kind,
	guint                message,
	const gchar * const *lines
);

/**
 * lf_quest_world_show_prompt:
 * @self: an #LfQuestWorld
 * @quest: the quest
 * @uid: the quest run
 * @prompt: the prompt id to answer with
 * @message: the question's message id
 * @lines: (array zero-terminated=1): the expanded question
 * @buttons: (array length=n_buttons): the button ids (yes/no prompts
 *   use 0 yes and 1 no)
 * @n_buttons: number of buttons
 */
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
);

/**
 * lf_quest_world_talk:
 * @self: an #LfQuestWorld
 * @quest: the quest
 * @uid: the quest run
 * @kind: the request
 * @place: a place resource, -1
 * @person: a person resource, -1
 * @item: an item resource, -1
 * @message: a message id (rumours), 0
 */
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
);

/**
 * lf_quest_world_escort_face:
 * @self: an #LfQuestWorld
 * @quest: the quest
 * @uid: the quest run
 * @resource: a person or foe resource
 * @add: %TRUE to add, %FALSE to drop
 */
void
lf_quest_world_escort_face(
	LfQuestWorld *self,
	LfQuest      *quest,
	guint64       uid,
	guint         resource,
	gboolean      add
);

/**
 * lf_quest_world_reveal:
 * @self: an #LfQuestWorld
 * @site: a bound site
 * @read_map: also add a "read map" note
 */
void
lf_quest_world_reveal(
	LfQuestWorld         *self,
	const LfQuestBinding *site,
	gboolean              read_map
);

/**
 * lf_quest_world_teleport:
 * @self: an #LfQuestWorld
 * @site: a bound site
 * @marker: the quest marker, -1 the first
 *
 * Returns: %TRUE when the player was moved
 */
gboolean
lf_quest_world_teleport(
	LfQuestWorld         *self,
	const LfQuestBinding *site,
	gint                  marker
);

/**
 * lf_quest_world_play_media:
 * @self: an #LfQuestWorld
 * @kind: sound, video or song
 * @id: the number, -1 when only a name is known
 * @name: (nullable): the name
 */
void
lf_quest_world_play_media(
	LfQuestWorld     *self,
	LfQuestMediaKind  kind,
	gint              id,
	const gchar      *name
);

/**
 * lf_quest_world_player_effect:
 * @self: an #LfQuestWorld
 * @effect: the effect
 * @value: its number
 * @text: (nullable): its text
 */
void
lf_quest_world_player_effect(
	LfQuestWorld        *self,
	LfQuestPlayerEffect  effect,
	gint                 value,
	const gchar         *text
);

/**
 * lf_quest_world_expand_macro:
 * @self: an #LfQuestWorld
 * @quest: the quest
 * @uid: the quest run
 * @macro: a context macro with its '%' ("%pcn")
 *
 * Returns: (transfer full) (nullable): the expansion, or %NULL to keep
 *   the macro as written
 */
gchar *
lf_quest_world_expand_macro(
	LfQuestWorld *self,
	LfQuest      *quest,
	guint64       uid,
	const gchar  *macro
);

G_END_DECLS

#endif /* LF_QUEST_WORLD_H */
