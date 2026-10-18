/*
 * lf-bot.h - a bot brain: roles, difficulty, personality, behaviours
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M17 unit U17.2.  #LfBot is the brain that drives one #LfActor through
 * the actor action layer: it perceives the foes around it and its party
 * (#LfBotParty), and every think picks one behaviour (follow the
 * leader, fight, heal, loot, rest, flee, return to town) by its role
 * (tank, healer, damage), its difficulty (reaction time, aim error,
 * decision quality) and its personality (aggressive, cautious,
 * loot-greedy, chatty).  The same brain drives a companion body
 * offline, the player's own character ("play itself" with a role) and,
 * online, server bots.  Deterministic: its random source is seeded
 * from the session's seed and the bot's id, and it draws only when it
 * re-picks a target or speaks.  See docs/bots/bots.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_BOT_H
#define LF_BOT_H

#include <glib-object.h>

#include "lf-types.h"
#include "bots/lf-actor.h"
#include "bots/lf-bot-party.h"

G_BEGIN_DECLS

/**
 * LF_BOT_THINK_SECONDS:
 *
 * A brain thinks at most this often (its reaction time comes on top
 * for foes it has not noticed yet).
 */
#define LF_BOT_THINK_SECONDS (0.1)

/**
 * LF_BOT_SENSE_RADIUS:
 *
 * Metres around the bot (and around its leader) within which foes are
 * perceived.
 */
#define LF_BOT_SENSE_RADIUS (20.0f)

/**
 * LF_BOT_LOOT_RADIUS:
 *
 * Metres within which a bot loots piles and bodies (twice that with the
 * loot-greedy personality).
 */
#define LF_BOT_LOOT_RADIUS (10.0f)

/**
 * LF_BOT_VALUABLE_VALUE:
 *
 * Gold value from which the "valuables" loot rule takes an item.
 */
#define LF_BOT_VALUABLE_VALUE (50)

/**
 * LfBotRole:
 * @LF_BOT_ROLE_TANK: holds the foes' attention: taunts the foe nearest
 *   the leader (or one that attacks another member), stays in front
 * @LF_BOT_ROLE_HEALER: heals members below the heal threshold with
 *   spells (potions for itself), stays back, fights only when nobody
 *   needs it
 * @LF_BOT_ROLE_DAMAGE: focuses the party's target (else the weakest
 *   foe), kites when it fights at range
 *
 * What a bot does for its party.
 */
typedef enum {
	LF_BOT_ROLE_TANK,
	LF_BOT_ROLE_HEALER,
	LF_BOT_ROLE_DAMAGE
} LfBotRole;

GType lf_bot_role_get_type(void) G_GNUC_CONST;
#define LF_TYPE_BOT_ROLE (lf_bot_role_get_type())

/**
 * LfBotDifficulty:
 * @LF_BOT_DIFFICULTY_EASY: slow to react (0.9 s), 25 degrees of aim
 *   error, the best choice half of the time
 * @LF_BOT_DIFFICULTY_NORMAL: 0.5 s, 12 degrees, three choices in four
 * @LF_BOT_DIFFICULTY_HARD: 0.25 s, 5 degrees, nine in ten
 * @LF_BOT_DIFFICULTY_EXPERT: 0.1 s, 1 degree, always the best
 *
 * Presets of #LfBotSkill.
 */
typedef enum {
	LF_BOT_DIFFICULTY_EASY,
	LF_BOT_DIFFICULTY_NORMAL,
	LF_BOT_DIFFICULTY_HARD,
	LF_BOT_DIFFICULTY_EXPERT
} LfBotDifficulty;

GType lf_bot_difficulty_get_type(void) G_GNUC_CONST;
#define LF_TYPE_BOT_DIFFICULTY (lf_bot_difficulty_get_type())

/**
 * LfBotPersonality:
 * @LF_BOT_PERSONALITY_NONE: plain
 * @LF_BOT_PERSONALITY_AGGRESSIVE: engages farther from the leader, flees
 *   later
 * @LF_BOT_PERSONALITY_CAUTIOUS: engages only near the leader, heals,
 *   rests and flees earlier
 * @LF_BOT_PERSONALITY_LOOT_GREEDY: loots everything, twice as far
 * @LF_BOT_PERSONALITY_CHATTY: says a line on most things it does
 *
 * How a bot behaves within its role (flags).
 */
typedef enum {
	LF_BOT_PERSONALITY_NONE = 0,
	LF_BOT_PERSONALITY_AGGRESSIVE = 1 << 0,
	LF_BOT_PERSONALITY_CAUTIOUS = 1 << 1,
	LF_BOT_PERSONALITY_LOOT_GREEDY = 1 << 2,
	LF_BOT_PERSONALITY_CHATTY = 1 << 3
} LfBotPersonality;

GType lf_bot_personality_get_type(void) G_GNUC_CONST;
#define LF_TYPE_BOT_PERSONALITY (lf_bot_personality_get_type())

/**
 * LfBotCommand:
 * @LF_BOT_COMMAND_FOLLOW: follow the leader and fight what comes near it
 * @LF_BOT_COMMAND_ASSIST: follow and fight only the leader's target and
 *   foes that attack the party
 * @LF_BOT_COMMAND_HOLD: stay where the command was given, fight what
 *   comes near
 * @LF_BOT_COMMAND_ATTACK: fight every foe perceived
 * @LF_BOT_COMMAND_REST: stay, rest when nothing threatens
 * @LF_BOT_COMMAND_RETURN: go back to town (a player actor leaves through
 *   #LfAgent; a companion follows its leader there)
 *
 * What the leader (or a script) told the bot.
 */
typedef enum {
	LF_BOT_COMMAND_FOLLOW,
	LF_BOT_COMMAND_ASSIST,
	LF_BOT_COMMAND_HOLD,
	LF_BOT_COMMAND_ATTACK,
	LF_BOT_COMMAND_REST,
	LF_BOT_COMMAND_RETURN
} LfBotCommand;

GType lf_bot_command_get_type(void) G_GNUC_CONST;
#define LF_TYPE_BOT_COMMAND (lf_bot_command_get_type())

/**
 * LfBotBehaviour:
 * @LF_BOT_BEHAVIOUR_IDLE: nothing to do
 * @LF_BOT_BEHAVIOUR_FOLLOW: walking to its place beside the leader
 * @LF_BOT_BEHAVIOUR_FIGHT: fighting its target
 * @LF_BOT_BEHAVIOUR_HEAL: healing (or walking to heal) a member
 * @LF_BOT_BEHAVIOUR_LOOT: walking to or emptying a pile
 * @LF_BOT_BEHAVIOUR_REST: recovering health and spell points
 * @LF_BOT_BEHAVIOUR_FLEE: running from the foes
 * @LF_BOT_BEHAVIOUR_RETURN: on the way back to town
 * @LF_BOT_BEHAVIOUR_DEAD: its body died
 *
 * What a bot does right now (the last think's choice).
 */
typedef enum {
	LF_BOT_BEHAVIOUR_IDLE,
	LF_BOT_BEHAVIOUR_FOLLOW,
	LF_BOT_BEHAVIOUR_FIGHT,
	LF_BOT_BEHAVIOUR_HEAL,
	LF_BOT_BEHAVIOUR_LOOT,
	LF_BOT_BEHAVIOUR_REST,
	LF_BOT_BEHAVIOUR_FLEE,
	LF_BOT_BEHAVIOUR_RETURN,
	LF_BOT_BEHAVIOUR_DEAD
} LfBotBehaviour;

GType lf_bot_behaviour_get_type(void) G_GNUC_CONST;
#define LF_TYPE_BOT_BEHAVIOUR (lf_bot_behaviour_get_type())

/**
 * LfBotLootRule:
 * @LF_BOT_LOOT_RULE_NONE: takes nothing
 * @LF_BOT_LOOT_RULE_GOLD: only gold
 * @LF_BOT_LOOT_RULE_VALUABLES: gold and items worth at least
 *   %LF_BOT_VALUABLE_VALUE
 * @LF_BOT_LOOT_RULE_ALL: everything
 *
 * What a bot takes from piles and bodies once the fight is over.
 */
typedef enum {
	LF_BOT_LOOT_RULE_NONE,
	LF_BOT_LOOT_RULE_GOLD,
	LF_BOT_LOOT_RULE_VALUABLES,
	LF_BOT_LOOT_RULE_ALL
} LfBotLootRule;

GType lf_bot_loot_rule_get_type(void) G_GNUC_CONST;
#define LF_TYPE_BOT_LOOT_RULE (lf_bot_loot_rule_get_type())

/**
 * LfBotChatReason:
 * @LF_BOT_CHAT_REASON_GREETING: joined the party
 * @LF_BOT_CHAT_REASON_ENGAGE: picked a new foe
 * @LF_BOT_CHAT_REASON_TAUNT: taunted a foe
 * @LF_BOT_CHAT_REASON_KILL: its foe died
 * @LF_BOT_CHAT_REASON_HEAL: healed a member
 * @LF_BOT_CHAT_REASON_HURT: fell below the heal threshold
 * @LF_BOT_CHAT_REASON_FLEE: started to flee
 * @LF_BOT_CHAT_REASON_LOOT: took something
 * @LF_BOT_CHAT_REASON_REST: started to rest
 * @LF_BOT_CHAT_REASON_COMMAND: acknowledged a command
 * @LF_BOT_CHAT_REASON_FAREWELL: left the party
 *
 * Why a bot speaks (the %LF_HOOK_BOT_CHAT "reason").
 */
typedef enum {
	LF_BOT_CHAT_REASON_GREETING,
	LF_BOT_CHAT_REASON_ENGAGE,
	LF_BOT_CHAT_REASON_TAUNT,
	LF_BOT_CHAT_REASON_KILL,
	LF_BOT_CHAT_REASON_HEAL,
	LF_BOT_CHAT_REASON_HURT,
	LF_BOT_CHAT_REASON_FLEE,
	LF_BOT_CHAT_REASON_LOOT,
	LF_BOT_CHAT_REASON_REST,
	LF_BOT_CHAT_REASON_COMMAND,
	LF_BOT_CHAT_REASON_FAREWELL
} LfBotChatReason;

GType lf_bot_chat_reason_get_type(void) G_GNUC_CONST;
#define LF_TYPE_BOT_CHAT_REASON (lf_bot_chat_reason_get_type())

/**
 * LfBotSkill:
 * @reaction: seconds before a new foe is noticed
 * @aim_error: degrees of aim error (0 .. 90)
 * @decision: 0 .. 1, the chance a re-picked target is the best one
 *   (else one of the others at random)
 *
 * What a difficulty means.
 */
typedef struct {
	gdouble reaction;
	gfloat  aim_error;
	gdouble decision;
} LfBotSkill;

/**
 * lf_bot_difficulty_get_skill:
 * @difficulty: a difficulty
 * @out_skill: (out caller-allocates): its skill
 */
void
lf_bot_difficulty_get_skill(
	LfBotDifficulty  difficulty,
	LfBotSkill      *out_skill
);

#define LF_TYPE_BOT (lf_bot_get_type())

G_DECLARE_FINAL_TYPE(LfBot, lf_bot, LF, BOT, GObject)

/**
 * lf_bot_new:
 * @actor: the body to drive (referenced)
 * @party: (nullable): its party (referenced); %NULL for a bot alone
 * @role: its role
 * @seed: the random seed (#LfBots uses the session's seed and the id)
 *
 * A bot of normal difficulty, plain personality, following, looting
 * valuables.
 *
 * Returns: (transfer full): the bot
 */
LfBot *
lf_bot_new(
	LfActor    *actor,
	LfBotParty *party,
	LfBotRole   role,
	guint64     seed
);

/**
 * lf_bot_get_actor:
 * @self: an #LfBot
 *
 * Returns: (transfer none): the actor it drives
 */
LfActor *
lf_bot_get_actor(LfBot *self);

/**
 * lf_bot_get_party:
 * @self: an #LfBot
 *
 * Returns: (transfer none) (nullable): its party
 */
LfBotParty *
lf_bot_get_party(LfBot *self);

/**
 * lf_bot_set_party:
 * @self: an #LfBot
 * @party: (nullable): the new party
 */
void
lf_bot_set_party(
	LfBot      *self,
	LfBotParty *party
);

/**
 * lf_bot_get_id:
 * @self: an #LfBot
 *
 * Returns: the id #LfBots gave it (0 before)
 */
guint
lf_bot_get_id(LfBot *self);

/**
 * lf_bot_set_id:
 * @self: an #LfBot
 * @id: its id
 */
void
lf_bot_set_id(
	LfBot *self,
	guint  id
);

/**
 * lf_bot_get_role:
 * @self: an #LfBot
 *
 * Returns: its role
 */
LfBotRole
lf_bot_get_role(LfBot *self);

/**
 * lf_bot_set_role:
 * @self: an #LfBot
 * @role: a role
 */
void
lf_bot_set_role(
	LfBot     *self,
	LfBotRole  role
);

/**
 * lf_bot_get_difficulty:
 * @self: an #LfBot
 *
 * Returns: its difficulty preset (the last set)
 */
LfBotDifficulty
lf_bot_get_difficulty(LfBot *self);

/**
 * lf_bot_set_difficulty:
 * @self: an #LfBot
 * @difficulty: a preset; its #LfBotSkill replaces the skill
 */
void
lf_bot_set_difficulty(
	LfBot           *self,
	LfBotDifficulty  difficulty
);

/**
 * lf_bot_get_skill:
 * @self: an #LfBot
 * @out_skill: (out caller-allocates): the skill
 */
void
lf_bot_get_skill(
	LfBot      *self,
	LfBotSkill *out_skill
);

/**
 * lf_bot_set_skill:
 * @self: an #LfBot
 * @skill: a skill (clamped: reaction 0 .. 5 s, aim 0 .. 90 degrees,
 *   decision 0 .. 1)
 */
void
lf_bot_set_skill(
	LfBot            *self,
	const LfBotSkill *skill
);

/**
 * lf_bot_get_personality:
 * @self: an #LfBot
 *
 * Returns: its personality flags
 */
LfBotPersonality
lf_bot_get_personality(LfBot *self);

/**
 * lf_bot_set_personality:
 * @self: an #LfBot
 * @personality: flags (aggressive and cautious together cancel out)
 */
void
lf_bot_set_personality(
	LfBot            *self,
	LfBotPersonality  personality
);

/**
 * lf_bot_get_command:
 * @self: an #LfBot
 *
 * Returns: its command
 */
LfBotCommand
lf_bot_get_command(LfBot *self);

/**
 * lf_bot_set_command:
 * @self: an #LfBot
 * @command: a command (hold and rest keep the bot's position now)
 */
void
lf_bot_set_command(
	LfBot        *self,
	LfBotCommand  command
);

/**
 * lf_bot_set_hold_point:
 * @self: an #LfBot
 * @point: (array fixed-size=3) (nullable): where a holding bot stands,
 *   %NULL for none
 *
 * Moves the place of %LF_BOT_COMMAND_HOLD (and %LF_BOT_COMMAND_REST),
 * which lf_bot_set_command() puts where the bot stood: the bot walks
 * there and fights the foes near it (U17.3: a server crew's leader
 * hunts a room this way).
 */
void
lf_bot_set_hold_point(
	LfBot        *self,
	const gfloat *point
);

/**
 * lf_bot_get_loot_rule:
 * @self: an #LfBot
 *
 * Returns: its loot rule (loot-greedy bots take everything regardless)
 */
LfBotLootRule
lf_bot_get_loot_rule(LfBot *self);

/**
 * lf_bot_set_loot_rule:
 * @self: an #LfBot
 * @rule: a rule
 */
void
lf_bot_set_loot_rule(
	LfBot         *self,
	LfBotLootRule  rule
);

/**
 * lf_bot_get_flee_threshold:
 * @self: an #LfBot
 *
 * Returns: the health fraction below which it flees (0.25; cautious
 *   0.4, aggressive 0.12)
 */
gdouble
lf_bot_get_flee_threshold(LfBot *self);

/**
 * lf_bot_get_heal_threshold:
 * @self: an #LfBot
 *
 * Returns: the health fraction below which a member is healed (0.6;
 *   cautious 0.75, aggressive 0.5)
 */
gdouble
lf_bot_get_heal_threshold(LfBot *self);

/**
 * lf_bot_step:
 * @self: an #LfBot
 * @delta: seconds
 *
 * Advances the bot's clock, ticks its actor's motor and, while resting,
 * restores a companion body's health and spell points.  Cheap: #LfBots
 * steps every bot every frame.
 */
void
lf_bot_step(
	LfBot   *self,
	gdouble  delta
);

/**
 * lf_bot_wants_think:
 * @self: an #LfBot
 *
 * Returns: %TRUE when %LF_BOT_THINK_SECONDS passed since its last think
 */
gboolean
lf_bot_wants_think(LfBot *self);

/**
 * lf_bot_think:
 * @self: an #LfBot
 *
 * One decision: perceive, then flee, heal, fight, loot, rest, return
 * or follow, in that order of need; the actor gets the intent.
 */
void
lf_bot_think(LfBot *self);

/**
 * lf_bot_get_behaviour:
 * @self: an #LfBot
 *
 * Returns: what it does now
 */
LfBotBehaviour
lf_bot_get_behaviour(LfBot *self);

/**
 * lf_bot_get_target:
 * @self: an #LfBot
 *
 * Returns: (transfer none) (nullable): the foe it fights, or the member
 *   it heals
 */
LfEntity *
lf_bot_get_target(LfBot *self);

/**
 * lf_bot_get_destination:
 * @self: an #LfBot
 * @out_point: (out caller-allocates) (array fixed-size=3) (optional):
 *   where it walks
 *
 * Returns: %TRUE when the last think gave the actor a point to walk to
 */
gboolean
lf_bot_get_destination(
	LfBot  *self,
	gfloat *out_point
);

/**
 * lf_bot_has_noticed:
 * @self: an #LfBot
 * @foe: an entity
 *
 * Returns: %TRUE when @foe has been perceived for the reaction time
 */
gboolean
lf_bot_has_noticed(
	LfBot    *self,
	LfEntity *foe
);

/**
 * lf_bot_get_time:
 * @self: an #LfBot
 *
 * Returns: the bot's clock in seconds (lf_bot_step()'s sum)
 */
gdouble
lf_bot_get_time(LfBot *self);

/**
 * lf_bot_get_kills:
 * @self: an #LfBot
 *
 * Returns: foes it fought that died
 */
guint
lf_bot_get_kills(LfBot *self);

/**
 * lf_bot_get_heals:
 * @self: an #LfBot
 *
 * Returns: heals cast and healing potions drunk
 */
guint
lf_bot_get_heals(LfBot *self);

/**
 * lf_bot_get_taunts:
 * @self: an #LfBot
 *
 * Returns: successful taunts
 */
guint
lf_bot_get_taunts(LfBot *self);

/**
 * lf_bot_get_looted:
 * @self: an #LfBot
 *
 * Returns: item stacks it took
 */
guint
lf_bot_get_looted(LfBot *self);

/**
 * lf_bot_get_lines:
 * @self: an #LfBot
 *
 * Returns: chat lines it said (or a %LF_HOOK_BOT_CHAT handler took)
 */
guint
lf_bot_get_lines(LfBot *self);

/**
 * lf_bot_get_thinks:
 * @self: an #LfBot
 *
 * Returns: lf_bot_think() calls
 */
guint
lf_bot_get_thinks(LfBot *self);

/**
 * lf_bot_chat:
 * @self: an #LfBot
 * @reason: why it speaks
 * @force: speak even if not chatty and within the chat pause
 *
 * Picks one of the bot's lines for @reason (librefall's own text),
 * emits %LF_HOOK_BOT_CHAT ("bot", "name", "reason", "line"; consumable:
 * a handler that consumes it speaks instead), else says it through the
 * actor.  Chatty bots speak on most reasons, others only when forced
 * (commands, greetings) or fleeing; at most one unforced line every 6
 * seconds.
 *
 * Returns: %TRUE when a line was said or taken by a handler
 */
gboolean
lf_bot_chat(
	LfBot           *self,
	LfBotChatReason  reason,
	gboolean         force
);

G_END_DECLS

#endif /* LF_BOT_H */
