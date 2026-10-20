/*
 * lf-script-api-player-actions.c - lf.player.*: every action a player has
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.7.  The rest of lf.player, listed in the player module's
 * table (lf-script-api-player.c) so they nest as lf.player.*.  Together
 * with M2's movement and M3's melee they cover what the player does:
 *
 *   run(on), walk(yaw[, run]), turn(degrees), rise(amount)
 *                         movement latches: run, walk along a heading,
 *                         turn the look, swim or levitate up (> 0) and
 *                         down (< 0)
 *   face_entity(id), attack_at(id[, direction])
 *                         look at a foe (its chest), swing at it
 *   cast(spell[, target_id]) -> bool
 *                         a spell by name or "#N" (the spellbook's
 *                         index), aimed at a target when given
 *   use_item(what), equip(what), unequip(what) -> bool
 *                         an item by uid ("123", "#123") or name
 *   loot([container_id]) -> int
 *                         takes everything from a container (without an
 *                         id: the nearest body or treasure pile within
 *                         reach)
 *   talk(npc_id), ask(caption[, tone]) -> answer, topics([question]) -> text
 *   buy(what[, count]) -> int, sell(what) -> bool
 *                         in the shop the player stands in
 *   rest(hours[, mode]) -> bool
 *                         mode: for-hours (default), loiter, until-healed
 *   travel(place[, region[, options]]) -> bool (interrupted)
 *                         fast travel; options "fast", "camp", "foot"
 *                         (comma separated) change the popup's defaults
 *   answer(button) -> bool, message() -> text|nil
 *                         the message box showing (windowed)
 *   play_itself_task(task_id), autoplay() -> bool, stop_playing()
 *                         "play itself" (lf-agent.h); Lua's
 *                         lf.player.play_itself(fn) spawns fn and hands
 *                         it the game
 *
 * Daggerfall has no blocking (DFU neither), so there is no block().
 * Levitation is the spell's: cast("Levitate") then fly_to().
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"
#include "economy/lf-economy-private.h"

#include <math.h>
#include <string.h>

#define ACTION_HOST(fn) \
	G_GNUC_INTERNAL gboolean fn(LrgScripting *scripting, guint n_args, const GValue *args, \
	                            GValue *return_value, gpointer user_data, GError **error)

/* the loot() reach without an id, metres */
#define LOOT_REACH (2.5f)

/* the session, after checking the argument count */
static LfSession *
session_for(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	GError      **error
){
	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	return lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
}

/* argument @index as text: a string, or a number spelled as one */
static gchar *
text_arg(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	GError       **error
){
	gchar *text;

	text = lf_script_value_to_text(&args[index]);
	if (text == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: argument %u must be a name or an id", name, index + 1);
	return text;
}

/* the script's latch: handed over now and before every tick (lf-script-api-player.c) */
static void
push_latch(LfScriptApi *self)
{
	lf_script_api_player_latch(self);
}

/* --- movement latches --- */

ACTION_HOST(lf_script_player_run)
{
	LfScriptApi *self;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (session_for(user_data, "lf.player.run", n_args, 1, 1, error) == NULL)
		return FALSE;
	self->input.run = lf_script_value_is_truthy(&args[0]);
	push_latch(self);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

ACTION_HOST(lf_script_player_walk)
{
	LfScriptApi *self;
	gdouble yaw;
	gfloat pitch;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (session_for(user_data, "lf.player.walk", n_args, 1, 2, error) == NULL ||
	    !lf_script_require_number("lf.player.walk", args, 0, &yaw, error))
		return FALSE;
	if (!isfinite(yaw)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.player.walk: the heading must be finite");
		return FALSE;
	}
	lf_session_get_player_look(self->session, NULL, &pitch);
	lf_session_set_player_look(self->session, (gfloat)fmod(yaw, 360.0), pitch);
	self->walking = FALSE;
	self->flying = FALSE;
	self->input.forward = 1.0f;
	self->input.right = 0.0f;
	if (n_args == 2)
		self->input.run = lf_script_value_is_truthy(&args[1]);
	push_latch(self);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

ACTION_HOST(lf_script_player_turn)
{
	LfScriptApi *self;
	gdouble degrees;
	gfloat yaw;
	gfloat pitch;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (session_for(user_data, "lf.player.turn", n_args, 1, 1, error) == NULL ||
	    !lf_script_require_number("lf.player.turn", args, 0, &degrees, error))
		return FALSE;
	if (!isfinite(degrees)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.player.turn: the angle must be finite");
		return FALSE;
	}
	lf_session_get_player_look(self->session, &yaw, &pitch);
	yaw = (gfloat)fmod((gdouble)yaw + degrees, 360.0);
	if (yaw < 0.0f)
		yaw += 360.0f;
	lf_session_set_player_look(self->session, yaw, pitch);
	lf_script_return_double(return_value, (gdouble)yaw);
	return TRUE;
}

ACTION_HOST(lf_script_player_rise)
{
	LfScriptApi *self;
	gdouble amount;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	if (session_for(user_data, "lf.player.rise", n_args, 1, 1, error) == NULL ||
	    !lf_script_require_number("lf.player.rise", args, 0, &amount, error))
		return FALSE;
	if (!isfinite(amount)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.player.rise: the amount must be finite");
		return FALSE;
	}
	self->input.up = (gfloat)CLAMP(amount, -1.0, 1.0);
	push_latch(self);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* --- foes --- */

/* the entity of argument @index */
static LfEntity *
entity_arg(
	LfSession     *session,
	const gchar   *name,
	const GValue  *args,
	guint          index,
	GError       **error
){
	LfEntityManager *entities;
	LfEntity *entity;
	guint64 load_id;

	if (!lf_script_require_load_id(name, args, index, &load_id, error))
		return NULL;
	entities = lf_session_get_entities(session);
	entity = entities != NULL ? lf_entity_manager_find(entities, load_id) : NULL;
	if (entity == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: no entity %" G_GUINT64_FORMAT, name, load_id);
	return entity;
}

/* turns the look from the eye to @entity's chest */
static void
face_entity(
	LfSession *session,
	LfEntity  *entity
){
	LfPlayerMotor *motor;
	gfloat eye[3];
	gfloat target[3];
	gdouble dx;
	gdouble dy;
	gdouble dz;

	lf_entity_get_position(entity, target);
	target[1] += 0.9f;
	motor = lf_session_get_player_motor(session);
	if (motor != NULL) {
		lf_player_motor_get_eye_position(motor, eye);
	} else {
		lf_session_get_player_position(session, eye);
		eye[1] += LF_PLAYER_MOTOR_STANDING_HEIGHT - LF_PLAYER_MOTOR_EYE_OFFSET;
	}
	dx = (gdouble)(target[0] - eye[0]);
	dy = (gdouble)(target[1] - eye[1]);
	dz = (gdouble)(target[2] - eye[2]);
	if (fabs(dx) + fabs(dz) < 1e-4)
		return;
	lf_session_set_player_look(session, (gfloat)(atan2(dx, dz) * 180.0 / G_PI),
	                           (gfloat)(atan2(dy, sqrt(dx * dx + dz * dz)) * 180.0 / G_PI));
}

ACTION_HOST(lf_script_player_face_entity)
{
	LfSession *session;
	LfEntity *entity;

	(void)scripting;
	session = session_for(user_data, "lf.player.face_entity", n_args, 1, 1, error);
	entity = session != NULL ? entity_arg(session, "lf.player.face_entity", args, 0, error) : NULL;
	if (entity == NULL)
		return FALSE;
	face_entity(session, entity);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

ACTION_HOST(lf_script_player_attack_at)
{
	LfSession *session;
	LfEntity *entity;
	LfMelee *melee;
	gint direction;

	(void)scripting;
	session = session_for(user_data, "lf.player.attack_at", n_args, 1, 2, error);
	entity = session != NULL ? entity_arg(session, "lf.player.attack_at", args, 0, error) : NULL;
	if (entity == NULL)
		return FALSE;
	melee = lf_session_get_melee(session);
	if (melee == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "lf.player.attack_at: the session has no melee");
		return FALSE;
	}
	if (!lf_script_optional_nick("lf.player.attack_at", LF_TYPE_SWING_DIRECTION, args, n_args, 1,
	                             LF_SWING_DIRECTION_DOWN, &direction, error))
		return FALSE;
	face_entity(session, entity);
	if (!lf_melee_is_ready(melee))
		lf_melee_toggle_ready(melee);
	lf_script_return_boolean(return_value, lf_melee_attack(melee, (LfSwingDirection)direction));
	return TRUE;
}

/* --- magic and items --- */

ACTION_HOST(lf_script_player_cast)
{
	g_autofree gchar *what = NULL;
	LfSession *session;
	LfEffectBundleSettings *spell;

	(void)scripting;
	session = session_for(user_data, "lf.player.cast", n_args, 1, 2, error);
	if (session == NULL)
		return FALSE;
	what = text_arg("lf.player.cast", args, 0, error);
	if (what == NULL)
		return FALSE;
	spell = lf_player_actions_find_spell(session, what);
	if (spell == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.player.cast: the player has no spell '%s'", what);
		return FALSE;
	}
	/* aimed: Daggerfall's spells leave along the look */
	if (n_args == 2 && G_IS_VALUE(&args[1]) &&
	    !(G_VALUE_HOLDS_POINTER(&args[1]) && g_value_get_pointer(&args[1]) == NULL)) {
		LfEntity *target;

		target = entity_arg(session, "lf.player.cast", args, 1, error);
		if (target == NULL)
			return FALSE;
		face_entity(session, target);
	}
	if (!lf_player_actions_cast_spell(session, spell, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* the carried item of argument 0 */
static LfItem *
carried_arg(
	LfSession     *session,
	const gchar   *name,
	const GValue  *args,
	GError       **error
){
	g_autofree gchar *what = NULL;
	LfItem *item;

	what = text_arg(name, args, 0, error);
	if (what == NULL)
		return NULL;
	item = lf_player_actions_find_item(session, what);
	if (item == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: the player carries no '%s'", name, what);
	return item;
}

ACTION_HOST(lf_script_player_use_item)
{
	LfSession *session;
	LfItem *item;

	(void)scripting;
	session = session_for(user_data, "lf.player.use_item", n_args, 1, 1, error);
	item = session != NULL ? carried_arg(session, "lf.player.use_item", args, error) : NULL;
	if (item == NULL || !lf_player_actions_use_item(session, item, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* the player's equipment table */
static LfEquipTable *
equipment(
	LfSession    *session,
	const gchar  *name,
	GError      **error
){
	LfPlayer *player;
	LfEquipTable *table;

	player = lf_session_get_player(session);
	table = player != NULL ? lf_entity_get_equipment(LF_ENTITY(player)) : NULL;
	if (table == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: the session has no player", name);
	return table;
}

ACTION_HOST(lf_script_player_equip)
{
	g_autoptr(GPtrArray) unequipped = NULL;
	LfSession *session;
	LfEquipTable *table;
	LfItem *item;

	(void)scripting;
	session = session_for(user_data, "lf.player.equip", n_args, 1, 1, error);
	item = session != NULL ? carried_arg(session, "lf.player.equip", args, error) : NULL;
	table = item != NULL ? equipment(session, "lf.player.equip", error) : NULL;
	if (table == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_equip_table_equip(table, item, &unequipped));
	lf_player_actions_notify_inventory(session, "equip", item);
	return TRUE;
}

ACTION_HOST(lf_script_player_unequip)
{
	LfSession *session;
	LfEquipTable *table;
	LfItem *item;

	(void)scripting;
	session = session_for(user_data, "lf.player.unequip", n_args, 1, 1, error);
	item = session != NULL ? carried_arg(session, "lf.player.unequip", args, error) : NULL;
	table = item != NULL ? equipment(session, "lf.player.unequip", error) : NULL;
	if (table == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_equip_table_unequip(table, item));
	lf_player_actions_notify_inventory(session, "unequip", item);
	return TRUE;
}

ACTION_HOST(lf_script_player_loot)
{
	LfSession *session;
	LfLootSystem *loot;
	LfContainer *container;

	(void)scripting;
	session = session_for(user_data, "lf.player.loot", n_args, 0, 1, error);
	if (session == NULL)
		return FALSE;
	loot = lf_session_get_loot(session);
	if (loot == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "lf.player.loot: the session has no loot");
		return FALSE;
	}
	container = NULL;
	if (n_args == 1) {
		guint64 load_id;

		if (!lf_script_require_load_id("lf.player.loot", args, 0, &load_id, error))
			return FALSE;
		container = lf_loot_system_find(loot, load_id);
	} else {
		gfloat feet[3];
		gfloat best;
		guint i;

		/* the nearest body or treasure pile within reach (no shop
		 * shelves: a crime; no dropped items: the player's own) */
		lf_session_get_player_position(session, feet);
		best = LOOT_REACH;
		for (i = 0; i < lf_loot_system_get_count(loot); i++) {
			LfContainer *candidate;
			LfContainerKind kind;
			gfloat position[3];
			gfloat distance;

			candidate = lf_loot_system_get_container(loot, i);
			kind = candidate != NULL ? lf_container_get_kind(candidate) : LF_CONTAINER_KIND_SHOP_SHELVES;
			if (kind != LF_CONTAINER_KIND_CORPSE && kind != LF_CONTAINER_KIND_RANDOM_TREASURE)
				continue;
			lf_container_get_position(candidate, position);
			distance = sqrtf((position[0] - feet[0]) * (position[0] - feet[0]) +
			                 (position[2] - feet[2]) * (position[2] - feet[2]));
			if (distance <= best) {
				best = distance;
				container = candidate;
			}
		}
	}
	if (container == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.player.loot: nothing to loot here");
		return FALSE;
	}
	lf_script_return_int(return_value, (gint64)lf_loot_system_take_all(loot, container));
	return TRUE;
}

/* --- people --- */

ACTION_HOST(lf_script_player_talk)
{
	LfSession *session;
	LfNpc *npc;
	gfloat position[3];
	guint64 load_id;

	(void)scripting;
	session = session_for(user_data, "lf.player.talk", n_args, 1, 1, error);
	if (session == NULL || !lf_script_require_load_id("lf.player.talk", args, 0, &load_id, error))
		return FALSE;
	npc = lf_session_get_npcs(session) != NULL ? lf_npc_manager_find(lf_session_get_npcs(session), load_id) : NULL;
	if (npc == NULL || lf_session_get_talk(session) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.player.talk: no such person");
		return FALSE;
	}
	/* look at them, as a player clicking them does */
	lf_npc_get_position(npc, position);
	position[1] += 1.6f;
	{
		gfloat feet[3];
		gdouble dx;
		gdouble dz;

		lf_session_get_player_position(session, feet);
		dx = (gdouble)(position[0] - feet[0]);
		dz = (gdouble)(position[2] - feet[2]);
		if (fabs(dx) + fabs(dz) > 1e-4)
			lf_session_set_player_look(session, (gfloat)(atan2(dx, dz) * 180.0 / G_PI), 0.0f);
	}
	if (!lf_talk_manager_begin(lf_session_get_talk(session), npc, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/*
 * every topic of every question in the open conversation (owned).
 * get_topics() frees its topics with the array, so the elements are
 * stolen into the array this returns (the same bug as librefallctl
 * topics, Forgejo #8).
 */
static GPtrArray *
all_topics(
	LfTalkManager *talk,
	gint           only
){
	g_autoptr(GEnumClass) questions = NULL;
	GPtrArray *all;
	guint i;

	all = g_ptr_array_new_with_free_func((GDestroyNotify)lf_talk_topic_free);
	questions = (GEnumClass *)g_type_class_ref(LF_TYPE_TALK_QUESTION);
	for (i = 0; i < questions->n_values; i++) {
		g_autoptr(GPtrArray) topics = NULL;
		gint question;

		question = questions->values[i].value;
		if (question == LF_TALK_QUESTION_NONE || (only >= 0 && question != only))
			continue;
		topics = lf_talk_manager_get_topics(talk, (LfTalkQuestion)question);
		/* extend_and_steal frees the source array after moving its elements */
		if (topics != NULL)
			g_ptr_array_extend_and_steal(all, (GPtrArray *)g_steal_pointer(&topics));
	}
	return all;
}

ACTION_HOST(lf_script_player_topics)
{
	g_autoptr(GPtrArray) topics = NULL;
	g_autoptr(GString) text = NULL;
	LfSession *session;
	gint only;
	guint i;

	(void)scripting;
	session = session_for(user_data, "lf.player.topics", n_args, 0, 1, error);
	if (session == NULL || lf_session_get_talk(session) == NULL)
		return session == NULL ? FALSE : (lf_script_return_string(return_value, ""), TRUE);
	only = -1;
	if (n_args == 1 && !lf_script_optional_nick("lf.player.topics", LF_TYPE_TALK_QUESTION, args, n_args, 0,
	                                           -1, &only, error))
		return FALSE;
	topics = all_topics(lf_session_get_talk(session), only);
	text = g_string_new(NULL);
	for (i = 0; i < topics->len; i++) {
		const LfTalkTopic *topic;

		topic = (const LfTalkTopic *)g_ptr_array_index(topics, i);
		if (topic->caption == NULL)
			continue;
		if (text->len > 0)
			g_string_append_c(text, '|');
		g_string_append(text, topic->caption);
	}
	lf_script_return_string(return_value, text->str);
	return TRUE;
}

ACTION_HOST(lf_script_player_ask)
{
	g_autoptr(GPtrArray) topics = NULL;
	g_autofree gchar *answer = NULL;
	LfSession *session;
	const gchar *caption;
	const LfTalkTopic *found;
	gint tone;
	guint i;

	(void)scripting;
	session = session_for(user_data, "lf.player.ask", n_args, 1, 2, error);
	if (session == NULL)
		return FALSE;
	caption = lf_script_require_string("lf.player.ask", args, 0, error);
	if (caption == NULL ||
	    !lf_script_optional_nick("lf.player.ask", LF_TYPE_TALK_TONE, args, n_args, 1, LF_TALK_TONE_NORMAL,
	                             &tone, error))
		return FALSE;
	if (lf_session_get_talk(session) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "lf.player.ask: no conversation");
		return FALSE;
	}
	topics = all_topics(lf_session_get_talk(session), -1);
	found = NULL;
	for (i = 0; i < topics->len && found == NULL; i++) {
		const LfTalkTopic *topic;

		topic = (const LfTalkTopic *)g_ptr_array_index(topics, i);
		if (topic->caption != NULL && g_ascii_strcasecmp(topic->caption, caption) == 0)
			found = topic;
	}
	if (found == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.player.ask: no topic '%s'", caption);
		return FALSE;
	}
	answer = lf_talk_manager_ask(lf_session_get_talk(session), found, (LfTalkTone)tone, error);
	if (answer == NULL)
		return FALSE;
	lf_script_return_string(return_value, answer);
	return TRUE;
}

/* --- shops --- */

/* the shop of the building the player is in */
static LfShop *
current_shop(
	LfSession    *session,
	const gchar  *name,
	GError      **error
){
	LfShop *shop;
	gint key;

	key = lf_economy_current_building_key(session);
	shop = key != LF_BUILDING_KEY_NONE && lf_session_get_economy(session) != NULL
	       ? lf_economy_get_shop(lf_session_get_economy(session), key) : NULL;
	if (shop == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: the player is not in a shop", name);
	return shop;
}

ACTION_HOST(lf_script_player_buy)
{
	g_autoptr(GPtrArray) basket = NULL;
	g_autofree gchar *what = NULL;
	LfSession *session;
	LfShop *shop;
	LfItemCollection *stock;
	gdouble count;
	guint i;

	(void)scripting;
	session = session_for(user_data, "lf.player.buy", n_args, 1, 2, error);
	shop = session != NULL ? current_shop(session, "lf.player.buy", error) : NULL;
	if (shop == NULL)
		return FALSE;
	what = text_arg("lf.player.buy", args, 0, error);
	if (what == NULL)
		return FALSE;
	count = 1.0;
	if (n_args == 2 && !lf_script_require_number("lf.player.buy", args, 1, &count, error))
		return FALSE;
	if (count < 1.0 || count > 100.0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.player.buy: count must be 1 .. 100");
		return FALSE;
	}

	/* --- the goods: by uid, else the first of that name, as many as asked --- */
	stock = lf_shop_get_stock(shop, session);
	basket = g_ptr_array_new();
	for (i = 0; stock != NULL && i < lf_item_collection_get_count(stock) && basket->len < (guint)count; i++) {
		LfItem *item;
		g_autofree gchar *uid = NULL;
		g_autofree gchar *name = NULL;

		item = lf_item_collection_get_item(stock, i);
		uid = g_strdup_printf("%" G_GUINT64_FORMAT, lf_item_get_uid(item));
		name = lf_item_get_name(item);   /* (transfer full) */
		if (g_strcmp0(uid, what[0] == '#' ? what + 1 : what) == 0 ||
		    (name != NULL && g_ascii_strcasecmp(name, what) == 0))
			g_ptr_array_add(basket, item);
	}
	if (basket->len == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.player.buy: the shop has no '%s'", what);
		return FALSE;
	}
	if (!lf_shop_buy(shop, session, basket, error))
		return FALSE;
	lf_script_return_int(return_value, (gint64)basket->len);
	return TRUE;
}

ACTION_HOST(lf_script_player_sell)
{
	g_autoptr(GPtrArray) basket = NULL;
	LfSession *session;
	LfShop *shop;
	LfItem *item;

	(void)scripting;
	session = session_for(user_data, "lf.player.sell", n_args, 1, 1, error);
	shop = session != NULL ? current_shop(session, "lf.player.sell", error) : NULL;
	item = shop != NULL ? carried_arg(session, "lf.player.sell", args, error) : NULL;
	if (item == NULL)
		return FALSE;
	basket = g_ptr_array_new();
	g_ptr_array_add(basket, item);
	if (!lf_shop_sell(shop, session, basket, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

/* --- time --- */

ACTION_HOST(lf_script_player_rest)
{
	LfSession *session;
	gdouble hours;
	gint mode;

	(void)scripting;
	session = session_for(user_data, "lf.player.rest", n_args, 1, 2, error);
	if (session == NULL || !lf_script_require_number("lf.player.rest", args, 0, &hours, error) ||
	    !lf_script_optional_nick("lf.player.rest", LF_TYPE_REST_MODE, args, n_args, 1, LF_REST_MODE_FOR_HOURS,
	                             &mode, error))
		return FALSE;
	if (!isfinite(hours) || hours < 0.0 || hours > 999.0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "lf.player.rest: hours must be 0 .. 999");
		return FALSE;
	}
	if (lf_session_get_rest(session) == NULL ||
	    !lf_rest_start(lf_session_get_rest(session), session, (LfRestMode)mode, (gint)hours, error))
		return FALSE;
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

ACTION_HOST(lf_script_player_travel)
{
	g_auto(GStrv) words = NULL;
	LfTravelOptions options;
	LfTravelResult result;
	LfSession *session;
	const gchar *place;
	const gchar *region;
	const gchar *choices;
	guint i;

	(void)scripting;
	session = session_for(user_data, "lf.player.travel", n_args, 1, 3, error);
	if (session == NULL)
		return FALSE;
	place = lf_script_require_string("lf.player.travel", args, 0, error);
	if (place == NULL)
		return FALSE;
	region = n_args > 1 ? lf_script_value_get_string(&args[1]) : NULL;
	choices = n_args > 2 ? lf_script_value_get_string(&args[2]) : NULL;

	/* --- the popup's choices --- */
	lf_travel_options_init(&options);
	lf_travel_fill_player_options(lf_travel_get_for_session(session), session, &options);
	words = g_strsplit(choices != NULL ? choices : "", ",", -1);
	for (i = 0; words[i] != NULL; i++) {
		g_strstrip(words[i]);
		if (words[i][0] == '\0')
			continue;
		if (g_ascii_strcasecmp(words[i], "fast") == 0 || g_ascii_strcasecmp(words[i], "reckless") == 0)
			options.speed_cautious = FALSE;
		else if (g_ascii_strcasecmp(words[i], "cautious") == 0)
			options.speed_cautious = TRUE;
		else if (g_ascii_strcasecmp(words[i], "camp") == 0)
			options.sleep_inn = FALSE;
		else if (g_ascii_strcasecmp(words[i], "inn") == 0)
			options.sleep_inn = TRUE;
		else if (g_ascii_strcasecmp(words[i], "foot") == 0 || g_ascii_strcasecmp(words[i], "horse") == 0)
			options.travel_ship = FALSE;
		else if (g_ascii_strcasecmp(words[i], "ship") == 0)
			options.travel_ship = TRUE;
		else {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "lf.player.travel: unknown option '%s' (fast, cautious, camp, inn, foot, ship)",
			            words[i]);
			return FALSE;
		}
	}
	if (!lf_travel_to_location(lf_travel_get_for_session(session), session, region, place, &options,
	                           &result, error))
		return FALSE;
	lf_script_return_boolean(return_value, result.interrupted);
	return TRUE;
}

/* --- windows --- */

/* the game's UI, LF_ERROR_UNSUPPORTED headless */
static LfUiManager *
ui_for(
	gpointer      user_data,
	const gchar  *name,
	GError      **error
){
	LfGame *game;

	game = lf_script_api_require_game(LF_SCRIPT_API(user_data), name, error);
	return game != NULL ? lf_game_get_ui(game) : NULL;
}

ACTION_HOST(lf_script_player_answer)
{
	LfUiManager *ui;
	gint64 button;

	(void)scripting;
	if (!lf_script_check_arity("lf.player.answer", n_args, 1, 1, error))
		return FALSE;
	ui = ui_for(user_data, "lf.player.answer", error);
	if (ui == NULL)
		return FALSE;
	if (!lf_script_value_get_int64(&args[0], &button) || button < -1 || button > 32) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "lf.player.answer: a button index (0 ..), or -1 to dismiss");
		return FALSE;
	}
	if (lf_ui_message_box_get_count(ui) == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.player.answer: no message box is showing");
		return FALSE;
	}
	lf_script_return_boolean(return_value, lf_ui_message_box_answer(ui, (gint)button));
	return TRUE;
}

ACTION_HOST(lf_script_player_message)
{
	g_autofree gchar *joined = NULL;
	LfUiManager *ui;
	const gchar * const *lines;

	(void)scripting;
	(void)args;
	if (!lf_script_check_arity("lf.player.message", n_args, 0, 0, error))
		return FALSE;
	ui = ui_for(user_data, "lf.player.message", error);
	if (ui == NULL)
		return FALSE;
	if (lf_ui_message_box_get_count(ui) == 0)
		return TRUE;
	lines = (const gchar * const *)lf_ui_message_box_get_lines(ui);
	joined = lines != NULL ? g_strjoinv("\n", (gchar **)lines) : g_strdup("");
	lf_script_return_string(return_value, joined);
	return TRUE;
}

/* --- play itself --- */

/* the game came back (after the task's last step): drop this script's latch */
static void
on_control_released(
	LfAgent  *agent,
	gpointer  user_data
){
	LfScriptApi *self;

	(void)agent;
	self = LF_SCRIPT_API(user_data);
	memset(&self->input, 0, sizeof(self->input));
	self->walking = FALSE;
	self->flying = FALSE;
	self->jump_pending = FALSE;
	if (self->session != NULL)
		lf_session_set_player_input(self->session, NULL);
}

void
lf_script_api_forget_autoplay(LfScriptApi *self)
{
	if (self->autoplay_agent != NULL) {
		LfAgent *agent;

		agent = self->autoplay_agent;
		if (self->autoplay_handler != 0)
			g_signal_handler_disconnect(agent, self->autoplay_handler);
		g_object_remove_weak_pointer(G_OBJECT(agent), (gpointer *)&self->autoplay_agent);
		/* a script that goes away while it plays gives the game back */
		if (lf_agent_is_autoplay(agent) && g_strcmp0(lf_agent_get_autoplay_owner(agent), self->owner) == 0)
			lf_agent_end_autoplay(agent, "stopped");
	}
	self->autoplay_agent = NULL;
	self->autoplay_handler = 0;
}

ACTION_HOST(lf_script_player_play_itself_task)
{
	LfScriptApi *self;
	LfSession *session;
	LfAgent *agent;
	gint64 task;

	(void)scripting;
	self = LF_SCRIPT_API(user_data);
	session = session_for(user_data, "lf.player.play_itself_task", n_args, 1, 1, error);
	if (session == NULL)
		return FALSE;
	if (!lf_script_value_get_int64(&args[0], &task) || task < 0 || task > G_MAXUINT) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "lf.player.play_itself_task: a task id (lf.spawn), 0 for none");
		return FALSE;
	}
	agent = lf_agent_ensure_for_session(session);
	if (self->autoplay_agent != agent) {
		lf_script_api_forget_autoplay(self);
		self->autoplay_agent = agent;
		g_object_add_weak_pointer(G_OBJECT(agent), (gpointer *)&self->autoplay_agent);
		self->autoplay_handler = g_signal_connect(agent, "control-released",
		                                          G_CALLBACK(on_control_released), self);
	}
	lf_agent_begin_autoplay(agent, self->owner, (guint)task);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

ACTION_HOST(lf_script_player_autoplay)
{
	LfSession *session;
	LfAgent *agent;

	(void)scripting;
	(void)args;
	session = session_for(user_data, "lf.player.autoplay", n_args, 0, 0, error);
	if (session == NULL)
		return FALSE;
	agent = lf_agent_get_for_session(session);
	lf_script_return_boolean(return_value, agent != NULL && lf_agent_is_autoplay(agent));
	return TRUE;
}

ACTION_HOST(lf_script_player_stop_playing)
{
	LfSession *session;
	LfAgent *agent;

	(void)scripting;
	(void)args;
	session = session_for(user_data, "lf.player.stop_playing", n_args, 0, 0, error);
	if (session == NULL)
		return FALSE;
	agent = lf_agent_get_for_session(session);
	if (agent != NULL)
		lf_agent_end_autoplay(agent, "stopped");
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}
