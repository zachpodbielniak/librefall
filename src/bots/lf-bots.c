/*
 * lf-bots.c - the session's bots: companions, the player's brain, budget
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M17 unit U17.2.  Each frame (the pre-update hook, before the agent so
 * a player actor's walk starts the same frame):
 *
 *   bodies    saved companions without a body yet (a load) and those
 *             whose body stayed in the space the player left get a new
 *             class body beside the player, with the last known health
 *             and spell points; fallen companions leave the party
 *   focus     the macro target (`/target`) when it is a living foe,
 *             else the foe the player hit last
 *   step      every bot (its clock, its actor's motor, its rest)
 *   think     at most bots.thinks-per-frame bots, round robin
 *
 * Companions are saved in the "bots" section (version 1); the bodies
 * themselves never enter the space records (lf_entity_set_saved()).
 */

#include "librefall.h"
#include "bots/lf-bots.h"
#include "save/lf-save-migrations-private.h"

#include <math.h>
#include <string.h>

/* object data key on the session */
#define BOTS_KEY "lf-bots"

/* before the agent's tick (LATE + 10) */
#define BOTS_PRIORITY (LF_HOOK_PRIORITY_LATE + 5)

/* the companions' bodies: DFU MobileTypes Knight, Healer, Archer */
#define MOBILE_KNIGHT (145)
#define MOBILE_HEALER (132)
#define MOBILE_ARCHER (141)
#define MOBILE_CLASS_FIRST (128)
#define MOBILE_CLASS_LAST (145)

/* a companion body appears this far behind the player */
#define SPAWN_BEHIND (1.2f)

/* librefall's own companion names */
static const gchar * const companion_names[] = {
	"Aldric", "Bryn", "Corwen", "Dagna", "Elsbet", "Fenrick",
	"Garrow", "Hesta", "Ivar", "Jessamy", "Kael", "Liora"
};

/* a companion saved, waiting for its body */
typedef struct {
	guint             id;
	gchar            *name;
	gint              mobile;
	LfBotRole         role;
	LfBotDifficulty   difficulty;
	LfBotPersonality  personality;
	LfBotCommand      command;
	LfBotLootRule     loot;
	gint              health;     /* -1: full */
	gint              magicka;    /* -1: full */
} Record;

/* a recruited companion */
typedef struct {
	LfBot        *bot;       /* owned (also in bots) */
	LfBodyActor  *actor;     /* owned */
	gint          mobile;
	gint          health;    /* last known */
	gint          magicka;
} Companion;

struct _LfBots {
	GObject           parent_instance;

	LfSession        *session;      /* weak pointer */
	LfHookBus        *hooks;        /* owned, nullable */
	guint             tick_hook;
	guint             damage_hook;
	guint             friendly_hook;
	guint             new_game_hook;
	guint             load_hook;
	gboolean          section_loaded;

	LfBotLocalParty  *party;        /* owned */
	LfPlayerActor    *player_actor; /* owned, the party's leader */
	LfBot            *player_bot;   /* weak: in bots */
	GPtrArray        *bots;         /* LfBot*, owned */
	GPtrArray        *companions;   /* Companion*, owned */
	GPtrArray        *pending;      /* Record*, owned */
	guint             next_id;
	guint             cursor;
	LfEntity         *struck;       /* weak: the foe the player hit last */

	gint64            last_update_us;
	guint             last_thinks;
	guint             guests;       /* G2: the game's own brains (a delve's companion) */
};

/* G2: the mark of a guest bot */
#define GUEST_KEY "lf-bots-guest"

G_DEFINE_FINAL_TYPE(LfBots, lf_bots, G_TYPE_OBJECT)

/* =========================================================================
 * Helpers
 * ========================================================================= */

static void
record_free(gpointer data)
{
	Record *record;

	record = (Record *)data;
	g_free(record->name);
	g_free(record);
}

static void
companion_free(gpointer data)
{
	Companion *companion;

	companion = (Companion *)data;
	g_clear_object(&companion->bot);
	g_clear_object(&companion->actor);
	g_free(companion);
}

static gboolean
config_bool(
	LfBots      *self,
	const gchar *name
){
	LfConfig *config;
	gboolean value;

	config = self->session != NULL ? lf_session_get_config(self->session) : NULL;
	value = FALSE;
	if (config != NULL)
		g_object_get(config, name, &value, NULL);
	return value;
}

static gint
config_int(
	LfBots      *self,
	const gchar *name,
	gint         fallback
){
	LfConfig *config;
	gint value;

	config = self->session != NULL ? lf_session_get_config(self->session) : NULL;
	value = fallback;
	if (config != NULL)
		g_object_get(config, name, &value, NULL);
	return value;
}

/* the difficulty new bots get (bots.difficulty) */
static LfBotDifficulty
config_difficulty(LfBots *self)
{
	LfConfig *config;
	gint value;

	config = self->session != NULL ? lf_session_get_config(self->session) : NULL;
	value = LF_BOT_DIFFICULTY_NORMAL;
	if (config != NULL)
		g_object_get(config, "bots-difficulty", &value, NULL);
	return (LfBotDifficulty)value;
}

static gboolean
bots_running(LfBots *self)
{
	return config_bool(self, "bots-enabled") || config_bool(self, "bots-companions") || self->guests > 0;
}

static Companion *
find_companion(
	LfBots *self,
	LfBot  *bot
){
	guint i;

	for (i = 0; i < self->companions->len; i++) {
		Companion *companion;

		companion = (Companion *)g_ptr_array_index(self->companions, i);
		if (companion->bot == bot)
			return companion;
	}
	return NULL;
}

/* a new bot's id and seed */
static guint64
bot_seed(
	LfBots *self,
	guint   id
){
	guint64 seed;

	seed = self->session != NULL ? (guint64)lf_session_get_seed(self->session) : 0;
	return seed * G_GUINT64_CONSTANT(1000003) + (guint64)id * G_GUINT64_CONSTANT(7919);
}

/* the bot joins the list with its id */
static void
add_bot(
	LfBots *self,
	LfBot  *bot,
	guint   id
){
	lf_bot_set_id(bot, id);
	if (id >= self->next_id)
		self->next_id = id + 1;
	g_ptr_array_add(self->bots, g_object_ref(bot));
}

/* the spot behind the player, inside what the world lets through */
static void
spawn_spot(
	LfBots *self,
	guint   index,
	gfloat *out
){
	LfCollisionWorld *collision;
	gfloat feet[3];
	gfloat chest[3];
	gfloat direction[3];
	gfloat yaw;
	gfloat side;

	lf_session_get_player_position(self->session, feet);
	lf_session_get_player_look(self->session, &yaw, NULL);
	yaw = yaw * (gfloat)G_PI / 180.0f;
	side = ((gfloat)(index % 3u) - 1.0f) * 0.9f;
	out[0] = feet[0] - sinf(yaw) * SPAWN_BEHIND + cosf(yaw) * side;
	out[1] = feet[1];
	out[2] = feet[2] - cosf(yaw) * SPAWN_BEHIND - sinf(yaw) * side;

	/* a wall behind the player: the body appears at the player's feet */
	collision = lf_world_get_collision(lf_session_get_world(self->session));
	if (collision == NULL)
		return;
	memcpy(chest, feet, sizeof(chest));
	chest[1] += 1.0f;
	direction[0] = out[0] - feet[0];
	direction[1] = 0.0f;
	direction[2] = out[2] - feet[2];
	if (lf_collision_world_raycast(collision, chest, direction,
	                               sqrtf(direction[0] * direction[0] + direction[2] * direction[2]) + 0.4f,
	                               NULL))
		memcpy(out, feet, sizeof(gfloat) * 3);
}

/* a class body for a companion: no loot, no gold */
static LfEnemy *
spawn_body(
	LfBots  *self,
	gint     mobile,
	guint    index,
	GError **error
){
	LfEntityManager *manager;
	LfEnemy *body;
	gfloat spot[3];

	manager = lf_session_get_entities(self->session);
	if (manager == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the session has no entities");
		return NULL;
	}
	spawn_spot(self, index, spot);
	body = lf_entity_manager_spawn_enemy(manager, mobile, spot, error);
	if (body == NULL)
		return NULL;
	lf_item_collection_clear(lf_entity_get_items(LF_ENTITY(body)));
	lf_entity_set_gold(LF_ENTITY(body), 0);
	return body;
}

/* the game is far enough for bodies: a world in a space, a player */
static gboolean
can_place(LfBots *self)
{
	LfWorld *world;

	if (self->session == NULL || lf_session_get_player(self->session) == NULL ||
	    lf_session_get_entities(self->session) == NULL)
		return FALSE;
	world = lf_session_get_world(self->session);
	return world != NULL && lf_world_get_space(world) != LF_SPACE_NONE;
}

/* the companion's body gets @health and @magicka (-1: full) */
static void
apply_vitals(
	LfEnemy *body,
	gint     health,
	gint     magicka
){
	LfEntity *entity;

	entity = LF_ENTITY(body);
	if (health > 0)
		lf_entity_set_health(entity, MIN(health, lf_entity_get_max_health(entity)));
	if (magicka >= 0)
		lf_entity_set_magicka(entity, MIN(magicka, lf_entity_get_max_magicka(entity)));
}

/* a companion from a body and a record's settings */
static LfBot *
make_companion(
	LfBots           *self,
	LfEnemy          *body,
	guint             id,
	const gchar      *name,
	gint              mobile,
	LfBotRole         role,
	LfBotDifficulty   difficulty,
	LfBotPersonality  personality
){
	g_autoptr(LfBot) bot = NULL;
	Companion *companion;

	companion = g_new0(Companion, 1);
	companion->actor = lf_body_actor_new(self->session, body, name);
	companion->mobile = mobile;
	companion->health = lf_entity_get_health(LF_ENTITY(body));
	companion->magicka = lf_entity_get_magicka(LF_ENTITY(body));
	bot = lf_bot_new(LF_ACTOR(companion->actor), LF_BOT_PARTY(self->party), role, bot_seed(self, id));
	lf_bot_set_difficulty(bot, difficulty);
	lf_bot_set_personality(bot, personality);
	companion->bot = (LfBot *)g_object_ref(bot);
	g_ptr_array_add(self->companions, companion);
	lf_bot_local_party_add(self->party, LF_ACTOR(companion->actor));
	add_bot(self, bot, id);
	return bot;
}

/* the bot leaves: party, list, a companion's body the world */
static void
drop_bot(
	LfBots   *self,
	LfBot    *bot,
	gboolean  farewell
){
	g_autoptr(LfBot) hold = NULL;
	Companion *companion;

	hold = (LfBot *)g_object_ref(bot);
	if (farewell && config_bool(self, "bots-chat"))
		lf_bot_chat(bot, LF_BOT_CHAT_REASON_FAREWELL, TRUE);
	lf_actor_engage(lf_bot_get_actor(bot), NULL, 0.0f);
	lf_actor_move_to(lf_bot_get_actor(bot), NULL, 0.0f, FALSE);
	companion = find_companion(self, bot);
	if (companion != NULL) {
		LfEnemy *body;

		body = lf_body_actor_get_body(companion->actor);
		lf_body_actor_release(companion->actor);
		lf_bot_local_party_remove(self->party, LF_ACTOR(companion->actor));
		if (self->session != NULL && lf_session_get_entities(self->session) != NULL &&
		    !lf_entity_is_dead(LF_ENTITY(body)))
			lf_entity_manager_remove(lf_session_get_entities(self->session), LF_ENTITY(body));
		g_ptr_array_remove(self->companions, companion);
	} else if (lf_bot_get_actor(bot) != LF_ACTOR(self->player_actor)) {
		lf_bot_local_party_remove(self->party, lf_bot_get_actor(bot));
	}
	if (bot == self->player_bot)
		self->player_bot = NULL;
	if (g_object_get_data(G_OBJECT(bot), GUEST_KEY) != NULL && self->guests > 0)
		self->guests--;
	g_ptr_array_remove(self->bots, bot);
}

/* =========================================================================
 * Public: bots
 * ========================================================================= */

gint
lf_bots_role_get_mobile(LfBotRole role)
{
	switch (role) {
	case LF_BOT_ROLE_TANK:
		return MOBILE_KNIGHT;
	case LF_BOT_ROLE_HEALER:
		return MOBILE_HEALER;
	case LF_BOT_ROLE_DAMAGE:
	default:
		return MOBILE_ARCHER;
	}
}

LfBotLocalParty *
lf_bots_get_party(LfBots *self)
{
	g_return_val_if_fail(LF_IS_BOTS(self), NULL);
	return self->party;
}

LfBot *
lf_bots_recruit(
	LfBots            *self,
	LfBotRole          role,
	LfBotDifficulty    difficulty,
	LfBotPersonality   personality,
	gint               mobile_id,
	const gchar       *name,
	GError           **error
){
	g_autoptr(LfEnemy) body = NULL;
	LfBot *bot;
	guint id;
	gint limit;

	g_return_val_if_fail(LF_IS_BOTS(self), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (!config_bool(self, "bots-companions")) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "companions are off (bots.companions)");
		return NULL;
	}
	limit = config_int(self, "bots-max-companions", 3);
	if ((gint)(self->companions->len + self->pending->len) >= limit) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the party is full (%d companions)", limit);
		return NULL;
	}
	if (mobile_id < 0)
		mobile_id = lf_bots_role_get_mobile(role);
	if (mobile_id < MOBILE_CLASS_FIRST || mobile_id > MOBILE_CLASS_LAST) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "mobile %d is no class (%d .. %d)", mobile_id,
		            MOBILE_CLASS_FIRST, MOBILE_CLASS_LAST);
		return NULL;
	}
	if (!can_place(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "no game to join");
		return NULL;
	}
	id = self->next_id;
	body = spawn_body(self, mobile_id, self->companions->len, error);
	if (body == NULL)
		return NULL;
	g_object_ref(body);
	if (name == NULL || *name == '\0')
		name = companion_names[(id - 1u) % G_N_ELEMENTS(companion_names)];
	bot = make_companion(self, body, id, name, mobile_id, role, difficulty, personality);
	if (config_bool(self, "bots-chat"))
		lf_bot_chat(bot, LF_BOT_CHAT_REASON_GREETING, TRUE);
	return bot;
}

LfBot *
lf_bots_attach_player(
	LfBots     *self,
	LfBotRole   role,
	GError    **error
){
	g_autoptr(LfBot) bot = NULL;

	g_return_val_if_fail(LF_IS_BOTS(self), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (!config_bool(self, "bots-enabled")) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "bots are off (bots.enabled)");
		return NULL;
	}
	if (self->player_bot != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the player already has a brain (bot %u)",
		            lf_bot_get_id(self->player_bot));
		return NULL;
	}
	if (self->session == NULL || lf_session_get_player(self->session) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "no player");
		return NULL;
	}
	bot = lf_bot_new(LF_ACTOR(self->player_actor), LF_BOT_PARTY(self->party), role,
	                 bot_seed(self, self->next_id));
	lf_bot_set_difficulty(bot, config_difficulty(self));
	add_bot(self, bot, self->next_id);
	self->player_bot = bot;
	return bot;
}

LfBot *
lf_bots_add(
	LfBots     *self,
	LfActor    *actor,
	LfBotRole   role,
	GError    **error
){
	g_autoptr(LfBot) bot = NULL;

	g_return_val_if_fail(LF_IS_BOTS(self), NULL);
	g_return_val_if_fail(LF_IS_ACTOR(actor), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (!config_bool(self, "bots-enabled")) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "bots are off (bots.enabled)");
		return NULL;
	}
	bot = lf_bot_new(actor, LF_BOT_PARTY(self->party), role, bot_seed(self, self->next_id));
	lf_bot_set_difficulty(bot, config_difficulty(self));
	if (actor != LF_ACTOR(self->player_actor))
		lf_bot_local_party_add(self->party, actor);
	add_bot(self, bot, self->next_id);
	return bot;
}

LfBot *
lf_bots_add_guest(
	LfBots    *self,
	LfActor   *actor,
	LfBotRole  role
){
	g_autoptr(LfBot) bot = NULL;

	g_return_val_if_fail(LF_IS_BOTS(self), NULL);
	g_return_val_if_fail(LF_IS_ACTOR(actor), NULL);

	/* the game's own companion: whatever the bots' options say */
	bot = lf_bot_new(actor, LF_BOT_PARTY(self->party), role, bot_seed(self, self->next_id));
	lf_bot_set_difficulty(bot, config_difficulty(self));
	g_object_set_data(G_OBJECT(bot), GUEST_KEY, GINT_TO_POINTER(1));
	if (actor != LF_ACTOR(self->player_actor))
		lf_bot_local_party_add(self->party, actor);
	add_bot(self, bot, self->next_id);
	self->guests++;
	return bot;
}

gboolean
lf_bots_remove(
	LfBots *self,
	guint   id
){
	LfBot *bot;

	g_return_val_if_fail(LF_IS_BOTS(self), FALSE);

	bot = lf_bots_find(self, id);
	if (bot == NULL)
		return FALSE;
	drop_bot(self, bot, TRUE);
	return TRUE;
}

void
lf_bots_clear(LfBots *self)
{
	g_return_if_fail(LF_IS_BOTS(self));

	while (self->bots->len > 0)
		drop_bot(self, (LfBot *)g_ptr_array_index(self->bots, self->bots->len - 1), FALSE);
	g_ptr_array_set_size(self->pending, 0);
	g_clear_weak_pointer(&self->struck);
	lf_bot_local_party_set_focus(self->party, NULL);
	self->cursor = 0;
}

guint
lf_bots_get_count(LfBots *self)
{
	g_return_val_if_fail(LF_IS_BOTS(self), 0);
	return self->bots->len;
}

LfBot *
lf_bots_get_bot(
	LfBots *self,
	guint   index
){
	g_return_val_if_fail(LF_IS_BOTS(self), NULL);
	return index < self->bots->len ? (LfBot *)g_ptr_array_index(self->bots, index) : NULL;
}

LfBot *
lf_bots_find(
	LfBots *self,
	guint   id
){
	guint i;

	g_return_val_if_fail(LF_IS_BOTS(self), NULL);

	for (i = 0; i < self->bots->len; i++) {
		LfBot *bot;

		bot = (LfBot *)g_ptr_array_index(self->bots, i);
		if (lf_bot_get_id(bot) == id)
			return bot;
	}
	return NULL;
}

LfBot *
lf_bots_find_by_name(
	LfBots      *self,
	const gchar *name
){
	guint i;

	g_return_val_if_fail(LF_IS_BOTS(self), NULL);

	for (i = 0; name != NULL && i < self->bots->len; i++) {
		LfBot *bot;

		bot = (LfBot *)g_ptr_array_index(self->bots, i);
		if (g_ascii_strcasecmp(lf_actor_get_name(lf_bot_get_actor(bot)), name) == 0)
			return bot;
	}
	return NULL;
}

gboolean
lf_bots_is_companion(
	LfBots *self,
	LfBot  *bot
){
	g_return_val_if_fail(LF_IS_BOTS(self), FALSE);
	return bot != NULL && find_companion(self, bot) != NULL;
}

guint
lf_bots_command_all(
	LfBots       *self,
	LfBotCommand  command
){
	guint i;

	g_return_val_if_fail(LF_IS_BOTS(self), 0);

	for (i = 0; i < self->bots->len; i++)
		lf_bot_set_command((LfBot *)g_ptr_array_index(self->bots, i), command);
	return self->bots->len;
}

/* =========================================================================
 * The frame
 * ========================================================================= */

/* saved companions without a body get one */
static void
place_pending(LfBots *self)
{
	while (self->pending->len > 0 && can_place(self)) {
		g_autoptr(GError) error = NULL;
		g_autoptr(LfEnemy) body = NULL;
		Record *record;

		record = (Record *)g_ptr_array_index(self->pending, 0);
		body = spawn_body(self, record->mobile, self->companions->len, &error);
		if (body == NULL) {
			g_message("bots: %s stays behind: %s", record->name, error->message);
		} else {
			LfBot *bot;

			g_object_ref(body);
			apply_vitals(body, record->health, record->magicka);
			bot = make_companion(self, body, record->id, record->name, record->mobile, record->role,
			                     record->difficulty, record->personality);
			lf_bot_set_command(bot, record->command);
			lf_bot_set_loot_rule(bot, record->loot);
		}
		g_ptr_array_remove_index(self->pending, 0);
	}
}

/* fallen companions leave; those left in another space get a new body */
static void
keep_bodies(LfBots *self)
{
	LfEntityManager *manager;
	guint i;

	manager = lf_session_get_entities(self->session);
	i = 0;
	while (i < self->companions->len) {
		Companion *companion;
		LfEnemy *body;

		companion = (Companion *)g_ptr_array_index(self->companions, i);
		body = lf_body_actor_get_body(companion->actor);
		if (lf_entity_is_dead(LF_ENTITY(body))) {
			g_autofree gchar *text = NULL;

			text = g_strdup_printf("%s has fallen.", lf_actor_get_name(LF_ACTOR(companion->actor)));
			lf_session_post_message(self->session, text);
			drop_bot(self, companion->bot, FALSE);
			continue;
		}
		if (manager != NULL && can_place(self) &&
		    lf_entity_manager_find(manager, lf_entity_get_load_id(LF_ENTITY(body))) != LF_ENTITY(body)) {
			g_autoptr(GError) error = NULL;
			g_autoptr(LfEnemy) fresh = NULL;

			fresh = spawn_body(self, companion->mobile, i, &error);
			if (fresh == NULL) {
				g_debug("bots: no new body for %s: %s", lf_actor_get_name(LF_ACTOR(companion->actor)),
				        error->message);
			} else {
				g_object_ref(fresh);
				apply_vitals(fresh, companion->health, companion->magicka);
				lf_body_actor_set_body(companion->actor, fresh);
			}
		}
		body = lf_body_actor_get_body(companion->actor);
		companion->health = lf_entity_get_health(LF_ENTITY(body));
		companion->magicka = lf_entity_get_magicka(LF_ENTITY(body));
		i++;
	}
}

/* the party's focus: the macro target, else the foe the player hit */
static void
update_focus(LfBots *self)
{
	LfMacroRunner *runner;
	LfEntity *focus;

	runner = lf_macro_runner_get_for_session(self->session);
	focus = runner != NULL ? lf_macro_runner_get_target(runner) : NULL;
	if (focus == NULL || lf_entity_is_dead(focus) || !LF_IS_ENEMY(focus))
		focus = self->struck;
	if (focus != NULL && lf_entity_is_dead(focus))
		focus = NULL;
	lf_bot_local_party_set_focus(self->party, focus);
}

void
lf_bots_update(
	LfBots  *self,
	gdouble  delta
){
	g_autoptr(LfBots) hold = NULL;
	gint64 started;
	guint budget;
	guint thinks;
	guint visited;
	guint i;

	g_return_if_fail(LF_IS_BOTS(self));

	self->last_thinks = 0;
	if (self->session == NULL || !bots_running(self) || !isfinite(delta) || delta <= 0.0)
		return;
	hold = (LfBots *)g_object_ref(self);
	started = g_get_monotonic_time();

	place_pending(self);
	keep_bodies(self);
	update_focus(self);

	/* --- every bot steps --- */
	for (i = 0; i < self->bots->len; i++)
		lf_bot_step((LfBot *)g_ptr_array_index(self->bots, i), delta);

	/* --- a few think: a count keeps a seeded run the same --- */
	budget = (guint)MAX(config_int(self, "bots-thinks-per-frame", 8), 1);
	thinks = 0;
	for (visited = 0; visited < self->bots->len && thinks < budget; visited++) {
		LfBot *bot;

		if (self->cursor >= self->bots->len)
			self->cursor = 0;
		bot = (LfBot *)g_ptr_array_index(self->bots, self->cursor);
		self->cursor++;
		if (!lf_bot_wants_think(bot))
			continue;
		lf_bot_think(bot);
		thinks++;
	}
	self->last_thinks = thinks;
	self->last_update_us = g_get_monotonic_time() - started;
}

gint64
lf_bots_get_last_update_us(LfBots *self)
{
	g_return_val_if_fail(LF_IS_BOTS(self), 0);
	return self->last_update_us;
}

guint
lf_bots_get_last_thinks(LfBots *self)
{
	g_return_val_if_fail(LF_IS_BOTS(self), 0);
	return self->last_thinks;
}

/* =========================================================================
 * Saving
 * ========================================================================= */

GVariant *
lf_bots_save_state(LfBots *self)
{
	GVariantBuilder state;
	GVariantBuilder list;
	guint i;

	g_return_val_if_fail(LF_IS_BOTS(self), NULL);

	g_variant_builder_init(&list, G_VARIANT_TYPE("av"));
	for (i = 0; i < self->companions->len; i++) {
		GVariantBuilder entry;
		Companion *companion;
		LfBot *bot;
		LfEntity *body;

		companion = (Companion *)g_ptr_array_index(self->companions, i);
		bot = companion->bot;
		body = LF_ENTITY(lf_body_actor_get_body(companion->actor));
		g_variant_builder_init(&entry, G_VARIANT_TYPE_VARDICT);
		g_variant_builder_add(&entry, "{sv}", "id", g_variant_new_uint32(lf_bot_get_id(bot)));
		g_variant_builder_add(&entry, "{sv}", "name",
		                      g_variant_new_string(lf_actor_get_name(LF_ACTOR(companion->actor))));
		g_variant_builder_add(&entry, "{sv}", "mobile", g_variant_new_int32(companion->mobile));
		g_variant_builder_add(&entry, "{sv}", "role",
		                      g_variant_new_string(lf_enum_to_nick(LF_TYPE_BOT_ROLE, (gint)lf_bot_get_role(bot))));
		g_variant_builder_add(&entry, "{sv}", "difficulty",
		                      g_variant_new_string(lf_enum_to_nick(LF_TYPE_BOT_DIFFICULTY,
		                                                           (gint)lf_bot_get_difficulty(bot))));
		g_variant_builder_add(&entry, "{sv}", "personality", g_variant_new_uint32((guint32)lf_bot_get_personality(bot)));
		g_variant_builder_add(&entry, "{sv}", "command",
		                      g_variant_new_string(lf_enum_to_nick(LF_TYPE_BOT_COMMAND,
		                                                           (gint)lf_bot_get_command(bot))));
		g_variant_builder_add(&entry, "{sv}", "loot",
		                      g_variant_new_string(lf_enum_to_nick(LF_TYPE_BOT_LOOT_RULE,
		                                                           (gint)lf_bot_get_loot_rule(bot))));
		g_variant_builder_add(&entry, "{sv}", "health", g_variant_new_int32(lf_entity_get_health(body)));
		g_variant_builder_add(&entry, "{sv}", "magicka", g_variant_new_int32(lf_entity_get_magicka(body)));
		g_variant_builder_add(&list, "v", g_variant_builder_end(&entry));
	}
	/* companions still waiting for their bodies are kept as they were */
	for (i = 0; i < self->pending->len; i++) {
		GVariantBuilder entry;
		Record *record;

		record = (Record *)g_ptr_array_index(self->pending, i);
		g_variant_builder_init(&entry, G_VARIANT_TYPE_VARDICT);
		g_variant_builder_add(&entry, "{sv}", "id", g_variant_new_uint32(record->id));
		g_variant_builder_add(&entry, "{sv}", "name", g_variant_new_string(record->name));
		g_variant_builder_add(&entry, "{sv}", "mobile", g_variant_new_int32(record->mobile));
		g_variant_builder_add(&entry, "{sv}", "role",
		                      g_variant_new_string(lf_enum_to_nick(LF_TYPE_BOT_ROLE, (gint)record->role)));
		g_variant_builder_add(&entry, "{sv}", "difficulty",
		                      g_variant_new_string(lf_enum_to_nick(LF_TYPE_BOT_DIFFICULTY, (gint)record->difficulty)));
		g_variant_builder_add(&entry, "{sv}", "personality", g_variant_new_uint32((guint32)record->personality));
		g_variant_builder_add(&entry, "{sv}", "command",
		                      g_variant_new_string(lf_enum_to_nick(LF_TYPE_BOT_COMMAND, (gint)record->command)));
		g_variant_builder_add(&entry, "{sv}", "loot",
		                      g_variant_new_string(lf_enum_to_nick(LF_TYPE_BOT_LOOT_RULE, (gint)record->loot)));
		g_variant_builder_add(&entry, "{sv}", "health", g_variant_new_int32(record->health));
		g_variant_builder_add(&entry, "{sv}", "magicka", g_variant_new_int32(record->magicka));
		g_variant_builder_add(&list, "v", g_variant_builder_end(&entry));
	}
	g_variant_builder_init(&state, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&state, "{sv}", "next-id", g_variant_new_uint32(self->next_id));
	g_variant_builder_add(&state, "{sv}", "companions", g_variant_builder_end(&list));
	return g_variant_ref_sink(g_variant_builder_end(&state));
}

/* an integer of any width */
static gboolean
dict_int(
	GVariant    *dict,
	const gchar *key,
	gint64      *out
){
	g_autoptr(GVariant) value = NULL;

	value = g_variant_lookup_value(dict, key, NULL);
	if (value == NULL)
		return FALSE;
	while (g_variant_is_of_type(value, G_VARIANT_TYPE_VARIANT)) {
		GVariant *inner;

		inner = g_variant_get_variant(value);
		g_variant_unref(value);
		value = inner;
	}
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT32))
		*out = g_variant_get_int32(value);
	else if (g_variant_is_of_type(value, G_VARIANT_TYPE_UINT32))
		*out = g_variant_get_uint32(value);
	else if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT64))
		*out = g_variant_get_int64(value);
	else if (g_variant_is_of_type(value, G_VARIANT_TYPE_UINT64))
		*out = (gint64)g_variant_get_uint64(value);
	else if (g_variant_is_of_type(value, G_VARIANT_TYPE_DOUBLE))
		*out = (gint64)g_variant_get_double(value);
	else
		return FALSE;
	return TRUE;
}

/* a string's enum value; FALSE for a missing key or an unknown nick */
static gboolean
dict_enum(
	GVariant    *dict,
	const gchar *key,
	GType        type,
	gint        *out
){
	g_autoptr(GVariant) value = NULL;

	value = g_variant_lookup_value(dict, key, NULL);
	while (value != NULL && g_variant_is_of_type(value, G_VARIANT_TYPE_VARIANT)) {
		GVariant *inner;

		inner = g_variant_get_variant(value);
		g_variant_unref(value);
		value = inner;
	}
	return value != NULL && g_variant_is_of_type(value, G_VARIANT_TYPE_STRING) &&
	       lf_enum_from_nick(type, g_variant_get_string(value, NULL), out);
}

/* one saved companion; NULL (and a message) when it does not parse */
static Record *
parse_record(GVariant *entry)
{
	g_autoptr(GVariant) dict = NULL;
	g_autoptr(GVariant) name = NULL;
	Record *record;
	gint64 number;
	gint value;

	dict = g_variant_is_of_type(entry, G_VARIANT_TYPE_VARIANT) ? g_variant_get_variant(entry)
	                                                           : g_variant_ref(entry);
	if (!g_variant_is_of_type(dict, G_VARIANT_TYPE_VARDICT))
		return NULL;
	record = g_new0(Record, 1);
	record->health = -1;
	record->magicka = -1;
	name = g_variant_lookup_value(dict, "name", G_VARIANT_TYPE_STRING);
	record->name = g_strdup(name != NULL ? g_variant_get_string(name, NULL) : "");
	if (!dict_int(dict, "id", &number) || number <= 0 || number > G_MAXUINT || *record->name == '\0')
		goto bad;
	record->id = (guint)number;
	if (!dict_int(dict, "mobile", &number) || number < MOBILE_CLASS_FIRST || number > MOBILE_CLASS_LAST)
		goto bad;
	record->mobile = (gint)number;
	if (!dict_enum(dict, "role", LF_TYPE_BOT_ROLE, &value))
		goto bad;
	record->role = (LfBotRole)value;
	record->difficulty = dict_enum(dict, "difficulty", LF_TYPE_BOT_DIFFICULTY, &value)
	                     ? (LfBotDifficulty)value : LF_BOT_DIFFICULTY_NORMAL;
	record->command = dict_enum(dict, "command", LF_TYPE_BOT_COMMAND, &value)
	                  ? (LfBotCommand)value : LF_BOT_COMMAND_FOLLOW;
	record->loot = dict_enum(dict, "loot", LF_TYPE_BOT_LOOT_RULE, &value)
	               ? (LfBotLootRule)value : LF_BOT_LOOT_RULE_VALUABLES;
	if (dict_int(dict, "personality", &number))
		record->personality = (LfBotPersonality)((guint)number & 0x0fu);
	if (dict_int(dict, "health", &number))
		record->health = (gint)CLAMP(number, -1, G_MAXINT);
	if (dict_int(dict, "magicka", &number))
		record->magicka = (gint)CLAMP(number, -1, G_MAXINT);
	return record;

bad:
	g_message("bots: a saved companion does not parse; left behind");
	record_free(record);
	return NULL;
}

gboolean
lf_bots_restore_state(
	LfBots    *self,
	GVariant  *state,
	GError   **error
){
	g_autoptr(GVariant) list = NULL;
	gint64 next;
	gsize i;

	g_return_val_if_fail(LF_IS_BOTS(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "bots: the section is no dictionary");
		return FALSE;
	}
	lf_bots_clear(self);
	self->next_id = 1;
	if (dict_int(state, "next-id", &next) && next > 0 && next < G_MAXUINT)
		self->next_id = (guint)next;
	list = g_variant_lookup_value(state, "companions", G_VARIANT_TYPE("av"));
	for (i = 0; list != NULL && i < g_variant_n_children(list); i++) {
		g_autoptr(GVariant) entry = NULL;
		Record *record;

		entry = g_variant_get_child_value(list, i);
		record = parse_record(entry);
		if (record == NULL)
			continue;
		if (record->id >= self->next_id)
			self->next_id = record->id + 1;
		g_ptr_array_add(self->pending, record);
	}
	return TRUE;
}

/* =========================================================================
 * Hooks, the save section, the slash command
 * ========================================================================= */

static gboolean
on_tick(
	LfHookEvent *event,
	gpointer     user_data
){
	LfBots *self;
	gdouble delta;

	self = LF_BOTS(user_data);
	if (self->session == NULL)
		return FALSE;
	delta = lf_hook_event_get_double(event, "delta", lf_session_get_fixed_dt(self->session));
	if (!isfinite(delta) || delta <= 0.0)
		delta = 1.0 / 60.0;
	lf_bots_update(self, delta);
	return FALSE;
}

/* no friendly fire inside the party: a member's blow (a swing that
 * caught a companion standing in front of the player, a stray arrow)
 * does nothing to another member (late: after every other transform) */
static gboolean
on_friendly_fire(
	LfHookEvent *event,
	gpointer     user_data
){
	LfBots *self;
	LfBotParty *party;
	GObject *subject;
	gint64 attacker;
	guint i;

	self = LF_BOTS(user_data);
	subject = lf_hook_event_get_subject(event);
	/* absent when nobody struck; the id's sign means nothing (run-time
	 * ids are negative as a gint64) */
	attacker = lf_hook_event_get_int(event, "attacker-load-id", 0);
	party = LF_BOT_PARTY(self->party);
	if (self->companions->len == 0 || subject == NULL || !LF_IS_ENTITY(subject) ||
	    !lf_hook_event_has_field(event, "attacker-load-id") ||
	    !lf_bot_party_has_entity(party, LF_ENTITY(subject)))
		return FALSE;
	for (i = 0; i < lf_bot_party_get_size(party); i++) {
		LfActor *member;
		LfEntity *body;

		member = lf_bot_party_get_member(party, i);
		body = member != NULL ? lf_actor_get_entity(member) : NULL;
		if (body != NULL && (gint64)lf_entity_get_load_id(body) == attacker && body != LF_ENTITY(subject)) {
			lf_hook_event_set_int(event, "amount", 0);
			return FALSE;
		}
	}
	return FALSE;
}

/* the foe the player hits becomes the party's focus */
static gboolean
on_damage(
	LfHookEvent *event,
	gpointer     user_data
){
	LfBots *self;
	GObject *subject;
	LfPlayer *player;
	gint64 attacker;

	self = LF_BOTS(user_data);
	player = self->session != NULL ? lf_session_get_player(self->session) : NULL;
	subject = lf_hook_event_get_subject(event);
	attacker = lf_hook_event_get_int(event, "attacker-load-id", -1);
	if (player == NULL || subject == NULL || !LF_IS_ENEMY(subject) ||
	    attacker != (gint64)lf_entity_get_load_id(LF_ENTITY(player)) ||
	    lf_entity_get_team(LF_ENTITY(subject)) == LF_MOBILE_TEAM_PLAYER_ALLY)
		return FALSE;
	g_set_weak_pointer(&self->struck, LF_ENTITY(subject));
	return FALSE;
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_bots_clear(LF_BOTS(user_data));
	LF_BOTS(user_data)->next_id = 1;
	return FALSE;
}

/* a save without the section had no companions */
static gboolean
on_load(
	LfHookEvent *event,
	gpointer     user_data
){
	LfBots *self;

	(void)event;
	self = LF_BOTS(user_data);
	if (!self->section_loaded)
		lf_bots_clear(self);
	self->section_loaded = FALSE;
	return FALSE;
}

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_bots_save_state(LF_BOTS(user_data));
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GError) local = NULL;
	LfBots *self;

	(void)error;
	self = LF_BOTS(user_data);
	self->section_loaded = TRUE;
	/* a broken section costs the companions, never the character */
	if (!lf_bots_restore_state(self, state, &local)) {
		g_message("bots: save section skipped: %s", local->message);
		lf_bots_clear(self);
	}
	return TRUE;
}

/* one line of /companion's answer */
static void
post(
	LfBots      *self,
	const gchar *text
){
	if (self->session != NULL)
		lf_session_post_message(self->session, text);
}

/*
 * /companion [list]                                 the companions
 * /companion recruit [tank|healer|damage] [difficulty] [personality,...]
 * /companion dismiss [name|all]
 * /companion follow|assist|hold|attack|rest|return [name]
 */
static gboolean
cmd_companion(
	LfMacroRunner  *runner,
	const gchar    *command,
	const gchar    *argument,
	gpointer        user_data,
	GError        **error
){
	g_auto(GStrv) words = NULL;
	LfBots *self;
	const gchar *verb;
	gint value;
	guint i;

	(void)runner;
	(void)command;
	(void)error;
	self = LF_BOTS(user_data);
	words = g_strsplit_set(argument != NULL ? g_strstrip((gchar *)argument) : "", " \t", -1);
	verb = words[0] != NULL && *words[0] != '\0' ? words[0] : "list";

	if (g_ascii_strcasecmp(verb, "list") == 0) {
		if (self->companions->len == 0)
			post(self, "You have no companions.");
		for (i = 0; i < self->companions->len; i++) {
			g_autofree gchar *text = NULL;
			Companion *companion;

			companion = (Companion *)g_ptr_array_index(self->companions, i);
			text = g_strdup_printf("%s: %s, %s, %d%% health",
			                       lf_actor_get_name(LF_ACTOR(companion->actor)),
			                       lf_enum_to_nick(LF_TYPE_BOT_ROLE, (gint)lf_bot_get_role(companion->bot)),
			                       lf_enum_to_nick(LF_TYPE_BOT_COMMAND, (gint)lf_bot_get_command(companion->bot)),
			                       (gint)(lf_actor_get_health_fraction(LF_ACTOR(companion->actor)) * 100.0 + 0.5));
			post(self, text);
		}
		return TRUE;
	}
	if (g_ascii_strcasecmp(verb, "recruit") == 0) {
		g_autoptr(GError) refused = NULL;
		LfBotRole role;
		LfBotDifficulty difficulty;
		LfBotPersonality personality;

		role = LF_BOT_ROLE_DAMAGE;
		difficulty = config_difficulty(self);
		personality = LF_BOT_PERSONALITY_NONE;
		for (i = 1; words[i] != NULL; i++) {
			g_auto(GStrv) flags = NULL;
			guint j;

			if (*words[i] == '\0')
				continue;
			if (lf_enum_from_nick(LF_TYPE_BOT_ROLE, words[i], &value)) {
				role = (LfBotRole)value;
				continue;
			}
			if (lf_enum_from_nick(LF_TYPE_BOT_DIFFICULTY, words[i], &value)) {
				difficulty = (LfBotDifficulty)value;
				continue;
			}
			flags = g_strsplit(words[i], ",", -1);
			for (j = 0; flags[j] != NULL; j++) {
				GFlagsClass *klass;
				GFlagsValue *flag;

				klass = (GFlagsClass *)g_type_class_ref(LF_TYPE_BOT_PERSONALITY);
				flag = g_flags_get_value_by_nick(klass, flags[j]);
				if (flag != NULL)
					personality |= (LfBotPersonality)flag->value;
				g_type_class_unref(klass);
			}
		}
		if (lf_bots_recruit(self, role, difficulty, personality, -1, NULL, &refused) == NULL)
			post(self, refused->message);
		return TRUE;
	}
	if (g_ascii_strcasecmp(verb, "dismiss") == 0) {
		LfBot *bot;

		if (words[1] == NULL || g_ascii_strcasecmp(words[1], "all") == 0) {
			while (self->companions->len > 0)
				drop_bot(self, ((Companion *)g_ptr_array_index(self->companions, 0))->bot, TRUE);
			return TRUE;
		}
		bot = lf_bots_find_by_name(self, words[1]);
		if (bot == NULL || !lf_bots_is_companion(self, bot))
			post(self, "No companion of that name.");
		else
			drop_bot(self, bot, TRUE);
		return TRUE;
	}
	if (lf_enum_from_nick(LF_TYPE_BOT_COMMAND, verb, &value)) {
		LfBot *bot;

		if (words[1] != NULL && *words[1] != '\0') {
			bot = lf_bots_find_by_name(self, words[1]);
			if (bot == NULL) {
				post(self, "No companion of that name.");
				return TRUE;
			}
			lf_bot_set_command(bot, (LfBotCommand)value);
			if (config_bool(self, "bots-chat"))
				lf_bot_chat(bot, LF_BOT_CHAT_REASON_COMMAND, TRUE);
			return TRUE;
		}
		for (i = 0; i < self->companions->len; i++) {
			Companion *companion;

			companion = (Companion *)g_ptr_array_index(self->companions, i);
			lf_bot_set_command(companion->bot, (LfBotCommand)value);
			if (i == 0 && config_bool(self, "bots-chat"))
				lf_bot_chat(companion->bot, LF_BOT_CHAT_REASON_COMMAND, TRUE);
		}
		return TRUE;
	}
	post(self, "/companion list|recruit [role] [difficulty]|dismiss [name|all]|"
	           "follow|assist|hold|attack|rest|return [name]");
	return TRUE;
}

/* =========================================================================
 * GObject
 * ========================================================================= */

static void
lf_bots_dispose(GObject *object)
{
	LfBots *self;

	self = LF_BOTS(object);
	if (self->hooks != NULL) {
		if (self->tick_hook != 0)
			lf_hook_bus_disconnect(self->hooks, self->tick_hook);
		if (self->damage_hook != 0)
			lf_hook_bus_disconnect(self->hooks, self->damage_hook);
		if (self->friendly_hook != 0)
			lf_hook_bus_disconnect(self->hooks, self->friendly_hook);
		if (self->new_game_hook != 0)
			lf_hook_bus_disconnect(self->hooks, self->new_game_hook);
		if (self->load_hook != 0)
			lf_hook_bus_disconnect(self->hooks, self->load_hook);
	}
	self->tick_hook = 0;
	self->damage_hook = 0;
	self->friendly_hook = 0;
	self->new_game_hook = 0;
	self->load_hook = 0;
	g_clear_object(&self->hooks);
	if (self->bots != NULL)
		g_ptr_array_set_size(self->bots, 0);
	if (self->companions != NULL)
		g_ptr_array_set_size(self->companions, 0);
	self->player_bot = NULL;
	g_clear_object(&self->party);
	g_clear_object(&self->player_actor);
	g_clear_weak_pointer(&self->struck);
	if (self->session != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
	self->session = NULL;
	G_OBJECT_CLASS(lf_bots_parent_class)->dispose(object);
}

static void
lf_bots_finalize(GObject *object)
{
	LfBots *self;

	self = LF_BOTS(object);
	g_ptr_array_unref(self->bots);
	g_ptr_array_unref(self->companions);
	g_ptr_array_unref(self->pending);
	G_OBJECT_CLASS(lf_bots_parent_class)->finalize(object);
}

static void
lf_bots_class_init(LfBotsClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_bots_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_bots_finalize;
}

static void
lf_bots_init(LfBots *self)
{
	self->bots = g_ptr_array_new_with_free_func(g_object_unref);
	self->companions = g_ptr_array_new_with_free_func(companion_free);
	self->pending = g_ptr_array_new_with_free_func(record_free);
	self->next_id = 1;
}

LfBots *
lf_bots_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfBots *)g_object_get_data(G_OBJECT(session), BOTS_KEY);
}

LfBots *
lf_bots_attach(LfSession *session)
{
	LfBots *self;
	LfSaveGame *save;
	LfMacroRunner *runner;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_bots_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfBots *)g_object_new(LF_TYPE_BOTS, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	self->player_actor = lf_player_actor_new(session);
	self->party = lf_bot_local_party_new(LF_ACTOR(self->player_actor));
	g_object_set_data_full(G_OBJECT(session), BOTS_KEY, self, g_object_unref);

	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->tick_hook = lf_hook_bus_connect_full(self->hooks, LF_HOOK_PRE_UPDATE, LF_BOTS_OWNER, on_tick,
		                                           self, NULL, BOTS_PRIORITY);
		self->damage_hook = lf_hook_bus_connect_full(self->hooks, LF_HOOK_DAMAGE_APPLIED, LF_BOTS_OWNER,
		                                             on_damage, self, NULL, 0);
		self->friendly_hook = lf_hook_bus_connect_full(self->hooks, LF_HOOK_DAMAGE, LF_BOTS_OWNER,
		                                               on_friendly_fire, self, NULL, 1000000);
		self->new_game_hook = lf_hook_bus_connect_full(self->hooks, LF_HOOK_NEW_GAME, LF_BOTS_OWNER,
		                                               on_new_game, self, NULL, 0);
		self->load_hook = lf_hook_bus_connect_full(self->hooks, LF_HOOK_LOAD, LF_BOTS_OWNER, on_load,
		                                           self, NULL, 0);
	}
	save = lf_session_get_save_game(session);
	if (save != NULL)
		lf_save_game_register_section(save, LF_BOTS_SAVE_SECTION, LF_SAVE_VERSION_BOTS, section_save,
		                              section_load, g_object_ref(self), g_object_unref);
	runner = lf_macro_runner_get_for_session(session);
	if (runner != NULL) {
		g_autoptr(GError) error = NULL;

		if (!lf_macro_runner_register_command(runner, "companion",
		                                      "/companion list|recruit|dismiss|follow|assist|hold|attack|rest|return"
		                                      " - your bot companions (bots.companions)",
		                                      LF_BOTS_OWNER, cmd_companion, self, NULL, &error))
			g_debug("bots: no /companion: %s", error->message);
	}
	return self;
}
