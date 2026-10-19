/*
 * lf-actor.h - what a bot brain drives: a player-capable body
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M17 unit U17.2.  #LfActor is the controller target of an #LfBot: the
 * small action layer every player-capable body offers (walk to a point,
 * engage a foe, take from a pile, say a line), plus the actions built
 * on the body's #LfEntity that every actor shares (taunt, heal with a
 * spell, drink a healing potion).  #LfPlayerActor drives the session's
 * own player through the same paths lf.player and #LfAgent take;
 * #LfBodyActor drives a companion body (an #LfEnemy on a commanded
 * #LfEnemyAi); the online server implements it for its server-side
 * player entities.  See docs/bots/bots.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ACTOR_H
#define LF_ACTOR_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"
#include "items/lf-container.h"
#include "items/lf-item.h"

G_BEGIN_DECLS

/**
 * LF_ACTOR_HEAL_RANGE:
 *
 * Metres within which lf_actor_cast_heal() reaches its target (the
 * spell is priced as a spell at range).
 */
#define LF_ACTOR_HEAL_RANGE (12.0f)

/**
 * LfBotPile:
 *
 * What a brain sees of a pile or a body it may loot (U17.3): an id, a
 * position, the body's owner (a slain foe; %NULL for a pile), and its
 * items (an id, a name, a gold value, whether it is gold).  In a
 * session it wraps an #LfContainer and its #LfItem<!-- -->s; on the
 * server it describes a container of a server-run room.  Reference
 * counted.
 */
typedef struct _LfBotPile LfBotPile;

#define LF_TYPE_BOT_PILE (lf_bot_pile_get_type())

GType lf_bot_pile_get_type(void) G_GNUC_CONST;

/**
 * lf_bot_pile_new:
 * @id: the pile's id (a load id, a replicated entity id)
 * @position: (array fixed-size=3): where it lies
 * @owner: (nullable): the body it is (a slain foe), referenced
 *
 * Returns: (transfer full): an empty pile
 */
LfBotPile *
lf_bot_pile_new(
	guint64       id,
	const gfloat *position,
	LfEntity     *owner
);

/**
 * lf_bot_pile_ref:
 * @self: an #LfBotPile
 *
 * Returns: (transfer full): @self
 */
LfBotPile *
lf_bot_pile_ref(LfBotPile *self);

/**
 * lf_bot_pile_unref:
 * @self: (transfer full): an #LfBotPile
 */
void
lf_bot_pile_unref(LfBotPile *self);

/**
 * lf_bot_pile_add_item:
 * @self: an #LfBotPile
 * @item_id: the item's id within the pile (an item uid; 0 for the gold
 *   of a server container)
 * @name: the item's name
 * @value: its gold value (gold: the amount)
 * @currency: whether it is gold
 * @item: (nullable): the session's item
 */
void
lf_bot_pile_add_item(
	LfBotPile   *self,
	guint64      item_id,
	const gchar *name,
	gint         value,
	gboolean     currency,
	LfItem      *item
);

/**
 * lf_bot_pile_get_id:
 * @self: an #LfBotPile
 *
 * Returns: the pile's id
 */
guint64
lf_bot_pile_get_id(LfBotPile *self);

/**
 * lf_bot_pile_get_position:
 * @self: an #LfBotPile
 * @out_position: (out caller-allocates) (array fixed-size=3): where it lies
 */
void
lf_bot_pile_get_position(
	LfBotPile *self,
	gfloat    *out_position
);

/**
 * lf_bot_pile_get_owner:
 * @self: an #LfBotPile
 *
 * Returns: (transfer none) (nullable): the body it is
 */
LfEntity *
lf_bot_pile_get_owner(LfBotPile *self);

/**
 * lf_bot_pile_set_container:
 * @self: an #LfBotPile
 * @container: (nullable): the session's container (referenced)
 */
void
lf_bot_pile_set_container(
	LfBotPile   *self,
	LfContainer *container
);

/**
 * lf_bot_pile_get_container:
 * @self: an #LfBotPile
 *
 * Returns: (transfer none) (nullable): the session's container
 */
LfContainer *
lf_bot_pile_get_container(LfBotPile *self);

/**
 * lf_bot_pile_get_count:
 * @self: an #LfBotPile
 *
 * Returns: the items
 */
guint
lf_bot_pile_get_count(LfBotPile *self);

/**
 * lf_bot_pile_get_item:
 * @self: an #LfBotPile
 * @index: 0 .. count - 1
 * @out_value: (out) (optional): its gold value
 * @out_currency: (out) (optional): whether it is gold
 *
 * Returns: the item's id (0 when @index is out of range and no item
 *   has id 0)
 */
guint64
lf_bot_pile_get_item(
	LfBotPile *self,
	guint      index,
	gint      *out_value,
	gboolean  *out_currency
);

/**
 * lf_bot_pile_get_item_name:
 * @self: an #LfBotPile
 * @index: 0 .. count - 1
 *
 * Returns: (transfer none) (nullable): its name
 */
const gchar *
lf_bot_pile_get_item_name(
	LfBotPile *self,
	guint      index
);

/**
 * lf_bot_pile_find_item:
 * @self: an #LfBotPile
 * @item_id: an item id
 *
 * Returns: (transfer none) (nullable): the session's item of that id
 */
LfItem *
lf_bot_pile_find_item(
	LfBotPile *self,
	guint64    item_id
);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfBotPile, lf_bot_pile_unref)

#define LF_TYPE_ACTOR (lf_actor_get_type())

G_DECLARE_INTERFACE(LfActor, lf_actor, LF, ACTOR, GObject)

/**
 * LfActorInterface:
 * @parent_iface: the parent interface
 * @get_name: the name a bot shows (chat lines, lists)
 * @get_entity: the body: health, magicka, team, inventory, effects
 * @get_session: the session the body lives in
 * @move_to: walk (or run) to a point until within the tolerance; a
 *   %NULL point stops walking
 * @engage: fight @target (%NULL: stop fighting) with an aim error in
 *   degrees (the difficulty's)
 * @get_engaged: the foe engaged, %NULL for none
 * @tick: one step of the actor's own motor (may be %NULL)
 * @take: takes @item from @container into the actor's (or its party
 *   leader's) inventory
 * @say: shows a line the bot says (may be %NULL: the message line)
 * @closes_in: %TRUE when engage() walks up to the foe by itself (a
 *   companion body's AI pursues); %FALSE (or %NULL) when the brain
 *   walks the actor there with move_to() (the player)
 * @list_bodies: the bodies the actor could sense (transfer container);
 *   %NULL: the session's entities (U17.3: a server body senses its room)
 * @is_hostile: whether a body fights the actor's side by itself; %NULL:
 *   a hostile #LfEnemy
 * @get_foe_target: whom a foe fights; %NULL: its #LfEnemyAi target
 * @list_piles: the piles and bodies around (#LfBotPile, transfer
 *   container); %NULL: the session's loot system
 * @take_from_pile: takes one item (by its id) of a pile; %NULL: take()
 *   with the pile's container and item
 * @taunt: the tank's taunt; %NULL: the body's (lf_actor_taunt())
 * @get_heal_cost: the heal spell's spell points; %NULL: the game's cost
 * @cast_heal: the heal spell; %NULL: the body's (lf_actor_cast_heal())
 * @set_resting: the bot starts (%TRUE) or stops resting; an actor that
 *   implements it recovers by itself (a server body rests the realm's
 *   way); %NULL: the brain restores a companion body
 *
 * The action layer a bot brain uses.  Implementations keep the intent
 * (the point, the foe) until it changes; the brain sets it again every
 * think.
 */
struct _LfActorInterface {
	GTypeInterface parent_iface;

	const gchar *(*get_name)    (LfActor      *self);
	LfEntity    *(*get_entity)  (LfActor      *self);
	LfSession   *(*get_session) (LfActor      *self);
	void         (*move_to)     (LfActor      *self,
	                             const gfloat *point,
	                             gfloat        tolerance,
	                             gboolean      run);
	void         (*engage)      (LfActor      *self,
	                             LfEntity     *target,
	                             gfloat        aim_error);
	LfEntity    *(*get_engaged) (LfActor      *self);
	void         (*tick)        (LfActor      *self,
	                             gdouble       delta);
	gboolean     (*take)        (LfActor      *self,
	                             LfContainer  *container,
	                             LfItem       *item);
	void         (*say)         (LfActor      *self,
	                             const gchar  *line);
	gboolean     (*closes_in)   (LfActor      *self);

	/* U17.3: how a body outside a session senses and acts */
	GPtrArray   *(*list_bodies)    (LfActor     *self);
	gboolean     (*is_hostile)     (LfActor     *self,
	                                LfEntity    *body);
	LfEntity    *(*get_foe_target) (LfActor     *self,
	                                LfEntity    *foe);
	GPtrArray   *(*list_piles)     (LfActor     *self);
	gboolean     (*take_from_pile) (LfActor     *self,
	                                LfBotPile   *pile,
	                                guint64      item_id);
	gboolean     (*taunt)          (LfActor     *self,
	                                LfEntity    *foe);
	gint         (*get_heal_cost)  (LfActor     *self);
	gint         (*cast_heal)      (LfActor     *self,
	                                LfEntity    *target,
	                                GError     **error);
	void         (*set_resting)    (LfActor     *self,
	                                gboolean     resting);

	/*< private >*/
	gpointer padding[8];
};

/**
 * lf_actor_get_name:
 * @self: an #LfActor
 *
 * Returns: (transfer none): the name
 */
const gchar *
lf_actor_get_name(LfActor *self);

/**
 * lf_actor_get_entity:
 * @self: an #LfActor
 *
 * Returns: (transfer none) (nullable): the body
 */
LfEntity *
lf_actor_get_entity(LfActor *self);

/**
 * lf_actor_get_session:
 * @self: an #LfActor
 *
 * Returns: (transfer none) (nullable): the session
 */
LfSession *
lf_actor_get_session(LfActor *self);

/**
 * lf_actor_move_to:
 * @self: an #LfActor
 * @point: (array fixed-size=3) (nullable): the destination, %NULL to stand
 * @tolerance: metres (flat) that count as arrived
 * @run: run instead of walking
 */
void
lf_actor_move_to(
	LfActor      *self,
	const gfloat *point,
	gfloat        tolerance,
	gboolean      run
);

/**
 * lf_actor_engage:
 * @self: an #LfActor
 * @target: (nullable): the foe, %NULL to stop fighting
 * @aim_error: degrees of aim error (0 .. 90)
 */
void
lf_actor_engage(
	LfActor  *self,
	LfEntity *target,
	gfloat    aim_error
);

/**
 * lf_actor_get_engaged:
 * @self: an #LfActor
 *
 * Returns: (transfer none) (nullable): the foe engaged
 */
LfEntity *
lf_actor_get_engaged(LfActor *self);

/**
 * lf_actor_tick:
 * @self: an #LfActor
 * @delta: seconds
 *
 * One step of the actor's motor (the player actor's swings); the bot
 * calls it every frame, its own thinking only every reaction step.
 */
void
lf_actor_tick(
	LfActor *self,
	gdouble  delta
);

/**
 * lf_actor_take:
 * @self: an #LfActor
 * @container: a pile or a body
 * @item: an item of @container
 *
 * Returns: %TRUE when @item left @container
 */
gboolean
lf_actor_take(
	LfActor     *self,
	LfContainer *container,
	LfItem      *item
);

/**
 * lf_actor_say:
 * @self: an #LfActor
 * @line: what the bot says
 *
 * Shows "Name: line" (the implementation's own channel, else the
 * session's message line).
 */
void
lf_actor_say(
	LfActor     *self,
	const gchar *line
);

/**
 * lf_actor_closes_in:
 * @self: an #LfActor
 *
 * Returns: %TRUE when engage() approaches the foe by itself
 */
gboolean
lf_actor_closes_in(LfActor *self);

/**
 * lf_actor_list_bodies:
 * @self: an #LfActor
 *
 * The bodies the actor could sense, friends and foes alike (the brain
 * filters them by range and side).
 *
 * Returns: (transfer container) (element-type LfEntity): the bodies
 */
GPtrArray *
lf_actor_list_bodies(LfActor *self);

/**
 * lf_actor_is_hostile:
 * @self: an #LfActor
 * @body: a body it senses
 *
 * Returns: %TRUE when @body fights the actor's side by itself (a
 *   hostile enemy; on the server, a foe of the room)
 */
gboolean
lf_actor_is_hostile(
	LfActor  *self,
	LfEntity *body
);

/**
 * lf_actor_get_foe_target:
 * @self: an #LfActor
 * @foe: a body it senses
 *
 * Returns: (transfer none) (nullable): whom @foe fights
 */
LfEntity *
lf_actor_get_foe_target(
	LfActor  *self,
	LfEntity *foe
);

/**
 * lf_actor_list_piles:
 * @self: an #LfActor
 *
 * Returns: (transfer container) (element-type LfBotPile): the piles and
 *   bodies around (each referenced by the array)
 */
GPtrArray *
lf_actor_list_piles(LfActor *self);

/**
 * lf_actor_take_from_pile:
 * @self: an #LfActor
 * @pile: a pile of lf_actor_list_piles()
 * @item_id: one of its item ids
 *
 * Returns: %TRUE when the item left the pile
 */
gboolean
lf_actor_take_from_pile(
	LfActor   *self,
	LfBotPile *pile,
	guint64    item_id
);

/**
 * lf_actor_set_resting:
 * @self: an #LfActor
 * @resting: whether the bot rests now
 */
void
lf_actor_set_resting(
	LfActor  *self,
	gboolean  resting
);

/**
 * lf_actor_rests_itself:
 * @self: an #LfActor
 *
 * Returns: %TRUE when the actor recovers by itself while resting (it
 *   implements set_resting), so the brain leaves its health alone
 */
gboolean
lf_actor_rests_itself(LfActor *self);

/* --- shared actions, built on the body --- */

/**
 * lf_actor_get_position:
 * @self: an #LfActor
 * @out_feet: (out caller-allocates) (array fixed-size=3): the feet
 *
 * Returns: %FALSE without a body (@out_feet zeroed)
 */
gboolean
lf_actor_get_position(
	LfActor *self,
	gfloat  *out_feet
);

/**
 * lf_actor_is_alive:
 * @self: an #LfActor
 *
 * Returns: %TRUE when the actor has a living body
 */
gboolean
lf_actor_is_alive(LfActor *self);

/**
 * lf_actor_get_health_fraction:
 * @self: an #LfActor
 *
 * Returns: health / maximum health, 0 without a living body
 */
gdouble
lf_actor_get_health_fraction(LfActor *self);

/**
 * lf_actor_taunt:
 * @self: an #LfActor
 * @foe: an enemy
 *
 * The tank's taunt: @foe's AI turns on the actor's body at once (its
 * target and the position it knows), whatever it fought before.
 *
 * Returns: %TRUE when @foe now targets the actor; %FALSE for a dead or
 *   non-enemy foe or an actor without a body
 */
gboolean
lf_actor_taunt(
	LfActor  *self,
	LfEntity *foe
);

/**
 * lf_actor_get_heal_cost:
 * @self: an #LfActor
 *
 * Returns: the spell points lf_actor_cast_heal() costs the actor, -1
 *   without a body or a magic registry
 */
gint
lf_actor_get_heal_cost(LfActor *self);

/**
 * lf_actor_cast_heal:
 * @self: an #LfActor (the caster)
 * @target: who is healed (the caster itself, a party member)
 * @error: return location for a #GError
 *
 * A Heal-Health spell (the strongest one of the caster's own spellbook,
 * G2; else the realm's Mend: magnitude 5 .. 10, plus 1 .. 3 per caster
 * level, at range), paid in the caster's spell points (the game's cost
 * formula, lf_magic_total_costs(), at range) and assigned to the
 * target's effect manager as a caster-only bundle, without saving
 * throw, reflection or resistance (a friend's spell is welcome; the
 * effect's own healing applies).
 *
 * Returns: the health restored (0 or more); -1 with %LF_ERROR_NOT_ALLOWED
 *   (a dead caster or target, too few spell points, out of range) or
 *   %LF_ERROR_UNSUPPORTED (no magic registry)
 */
gint
lf_actor_cast_heal(
	LfActor   *self,
	LfEntity  *target,
	GError   **error
);

/**
 * lf_actor_find_healing_potion:
 * @self: an #LfActor
 *
 * Returns: (transfer none) (nullable): a carried potion whose recipe
 *   heals health
 */
LfItem *
lf_actor_find_healing_potion(LfActor *self);

/**
 * lf_actor_drink_potion:
 * @self: an #LfActor
 * @potion: a carried potion
 * @error: return location for a #GError
 *
 * lf_potion_drink() on the actor's own effect manager: one bottle less.
 *
 * Returns: %TRUE when drunk
 */
gboolean
lf_actor_drink_potion(
	LfActor  *self,
	LfItem   *potion,
	GError  **error
);

G_END_DECLS

#endif /* LF_ACTOR_H */
