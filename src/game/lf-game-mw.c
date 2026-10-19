/*
 * lf-game-mw.c - the Morrowind layer in the game (M14 U14.4)
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * When any of morrowind.bodies, morrowind.first-person or
 * morrowind.npc-bodies is on, the layer opens the player's Morrowind
 * install once (LfMwLayer); without one it says why on the HUD and in
 * the log and the game stays classic.  Every frame the player's race,
 * sex, face, worn armour and clothing and weapon pick the body (rebuilt
 * when any of them changes), the motor's state and the M10 parkour
 * state (or the held map) pick the motion, the melee's ready state
 * draws or sheathes the weapon, and the melee's swings and the
 * player's released spells play attacks and casts.
 *
 * Drawing: the third-person body in the world's 3D pass (the
 * third-person-body feature then skips its sprite); the first-person
 * arms in the UI pass, into their own render target (its own depth
 * buffer, so the arms never sink into a wall) composited over the
 * world in place of the weapon sprite and the parkour hands; the
 * townspeople through the NPC manager's draw function, the nearest
 * MW_MAX_NPC_BODIES within MW_NPC_RANGE metres.
 */

#include "lf-game-private.h"
#include "transmog/lf-transmog-private.h"
#include "util/lf-perf-private.h"
#include <libregnum.h>
#include <raylib.h>
#include <rlgl.h>
#include <math.h>
#include <string.h>

#include "ui/windows/map/lf-ui-map-window.h"
#include "items/lf-items-private.h"

#define MW_STATE_KEY        "lf-game-mw"
#define MW_MAX_NPC_BODIES   (16u)
#define MW_NPC_RANGE        (30.0f)
#define MW_NPC_FORGET_US    (G_USEC_PER_SEC * 5)
/* the eye sits this far behind the first-person skeleton's camera node
 * (Morrowind units), which frames the hands at the bottom of the view */
#define MW_ARMS_EYE_BACK    (10.0f)

typedef struct {
	LfMwActor *actor;
	gint64     seen;
	gint64     stepped;
} NpcBody;

typedef struct {
	LfGame          *game;          /* weak: the game owns this state */
	LfMwLayer       *layer;
	gboolean         tried;
	gchar           *error;

	LfMwActor       *body;
	gchar           *body_key;
	LfMwActor       *arms;
	gchar           *arms_key;

	LfMelee         *melee;         /* weak */
	gulong           swing_handler;
	LfEffectManager *effects;       /* weak */
	gulong           cast_handler;
	LfNpcManager    *npcs;          /* weak */
	LfEntity        *player;        /* weak: gaps G8, its hits raise the shield */
	gulong           damaged_handler;

	GHashTable      *npc_bodies;    /* guint64 load id -> NpcBody */

	RenderTexture2D  arms_target;
	gboolean         have_target;
} MwState;

static void
npc_body_free(gpointer data)
{
	NpcBody *body = (NpcBody *)data;

	g_clear_object(&body->actor);
	g_free(body);
}

static void
disconnect_sources(MwState *state)
{
	if (state->melee != NULL && state->swing_handler != 0)
		g_signal_handler_disconnect(state->melee, state->swing_handler);
	if (state->effects != NULL && state->cast_handler != 0)
		g_signal_handler_disconnect(state->effects, state->cast_handler);
	if (state->melee != NULL)
		g_object_remove_weak_pointer(G_OBJECT(state->melee), (gpointer *)&state->melee);
	if (state->effects != NULL)
		g_object_remove_weak_pointer(G_OBJECT(state->effects), (gpointer *)&state->effects);
	state->melee = NULL;
	state->effects = NULL;
	state->swing_handler = 0;
	state->cast_handler = 0;
	if (state->player != NULL) {
		if (state->damaged_handler != 0)
			g_signal_handler_disconnect(state->player, state->damaged_handler);
		g_object_remove_weak_pointer(G_OBJECT(state->player), (gpointer *)&state->player);
	}
	state->player = NULL;
	state->damaged_handler = 0;
	if (state->npcs != NULL) {
		lf_npc_manager_set_draw_func(state->npcs, NULL, NULL, NULL);
		g_object_remove_weak_pointer(G_OBJECT(state->npcs), (gpointer *)&state->npcs);
		state->npcs = NULL;
	}
}

static void
mw_state_free(gpointer data)
{
	MwState *state = (MwState *)data;

	disconnect_sources(state);
	if (state->have_target && IsWindowReady())
		UnloadRenderTexture(state->arms_target);
	g_clear_object(&state->body);
	g_clear_object(&state->arms);
	g_hash_table_unref(state->npc_bodies);
	g_clear_object(&state->layer);
	g_free(state->body_key);
	g_free(state->arms_key);
	g_free(state->error);
	g_free(state);
}

static MwState *
get_state(LfGame *game)
{
	MwState *state;

	state = (MwState *)g_object_get_data(G_OBJECT(game), MW_STATE_KEY);
	if (state == NULL) {
		state = g_new0(MwState, 1);
		state->game = game;
		state->npc_bodies = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, npc_body_free);
		g_object_set_data_full(G_OBJECT(game), MW_STATE_KEY, state, mw_state_free);
	}
	return state;
}

static gboolean
option(
	LfGame      *game,
	const gchar *name
){
	gboolean value;

	value = FALSE;
	g_object_get(game->config, name, &value, NULL);
	return value;
}

static gboolean
layer_wanted(LfGame *game)
{
	return option(game, "morrowind-bodies") || option(game, "morrowind-first-person") ||
	       option(game, "morrowind-npc-bodies");
}

/* opens the install once; FALSE (classic) when it cannot */
static gboolean
ensure_layer(
	LfGame  *game,
	MwState *state
){
	g_autoptr(GError) error = NULL;

	if (state->layer != NULL)
		return TRUE;
	if (state->tried)
		return FALSE;
	state->tried = TRUE;
	state->layer = lf_mw_layer_new_from_config(game->config, &error);
	if (state->layer == NULL) {
		state->error = g_strdup(error != NULL ? error->message : "the Morrowind layer is unavailable");
		g_message("%s", state->error);
		if (game->ui != NULL)
			lf_ui_hud_add_message(game->ui, "Morrowind bodies need your Morrowind install: "
			                      "staying with the classic look");
		return FALSE;
	}
	g_message("Morrowind layer: %u races, %u body parts, %u armour, %u clothing, %u weapons",
	          lf_mw_catalog_count(lf_mw_layer_get_catalog(state->layer), "RACE"),
	          lf_mw_catalog_count(lf_mw_layer_get_catalog(state->layer), "BODY"),
	          lf_mw_catalog_count(lf_mw_layer_get_catalog(state->layer), "ARMO"),
	          lf_mw_catalog_count(lf_mw_layer_get_catalog(state->layer), "CLOT"),
	          lf_mw_catalog_count(lf_mw_layer_get_catalog(state->layer), "WEAP"));
	return TRUE;
}

/* --- what the player looks like --- */

typedef struct {
	LfRace       race;
	gboolean     female;
	guint        face;
	GStrv        worn;
	const gchar *weapon_model;
	LfMwStance   stance;
	const gchar *ammo_model;   /* gaps G8: a bow's arrows */
	guint        ammo_count;
} Look;

static void
look_clear(Look *look)
{
	g_clear_pointer(&look->worn, g_strfreev);
}

static gboolean
player_look(
	LfGame  *game,
	MwState *state,
	Look    *out
){
	LfPlayer *player;
	LfEquipTable *equipment;
	LfItem *worn[LF_EQUIP_SLOT_COUNT];
	LfItem *weapon;
	LfMwItemMap *map;
	LfConfig *config;
	guint n;
	guint slot;

	memset(out, 0, sizeof *out);
	player = game->session != NULL ? lf_session_get_player(game->session) : NULL;
	if (player == NULL)
		return FALSE;
	config = lf_session_get_config(game->session);
	out->race = lf_player_get_race(player);
	out->female = lf_entity_get_gender(LF_ENTITY(player)) == LF_MOBILE_GENDER_FEMALE;
	out->face = (guint)MAX(0, lf_player_get_face_index(player));
	map = lf_mw_layer_get_item_map(state->layer);

	/* the worn armour and clothing, in slot order */
	equipment = lf_entity_get_equipment(LF_ENTITY(player));
	n = 0;
	weapon = NULL;
	for (slot = 0; equipment != NULL && slot < LF_EQUIP_SLOT_COUNT; slot++) {
		LfItem *item = lf_equip_table_get_item(equipment, (LfEquipSlot)slot);
		LfItem *preview = lf_transmog_preview_get((LfEquipSlot)slot);

		/* gaps (G10): the collections window's preview is worn in its slot over what is there, and in an
		 * empty one */
		if (preview != NULL && !(slot == LF_EQUIP_SLOT_RIGHT_HAND && lf_item_is_weapon(preview))) {
			worn[n++] = preview;
			continue;
		}
		if (item == NULL)
			continue;
		/* M21 (U21.2): the body wears the transmog looks, a hidden slot nothing */
		if (lf_transmog_is_hidden_item(config, item))
			continue;
		if (slot == LF_EQUIP_SLOT_RIGHT_HAND && lf_item_is_weapon(item))
			weapon = item;
		else
			worn[n++] = lf_transmog_visual_item(config, item);
	}
	out->worn = lf_mw_item_map_get_worn(map, worn, n);

	/* the weapon in the right hand, or fists (gaps: a previewed weapon look stands in the hand, with the
	 * stance of its own kind when nothing is wielded) */
	out->stance = LF_MW_STANCE_HAND_TO_HAND;
	{
		LfItem *preview = lf_transmog_preview_get(LF_EQUIP_SLOT_RIGHT_HAND);

		if (preview != NULL && lf_item_is_weapon(preview) && weapon == NULL)
			weapon = preview;
	}
	if (weapon != NULL) {
		gint template_index = lf_item_get_template_index(weapon);
		LfItem *look = lf_transmog_preview_get(LF_EQUIP_SLOT_RIGHT_HAND) != NULL &&
		               lf_item_is_weapon(lf_transmog_preview_get(LF_EQUIP_SLOT_RIGHT_HAND))
		               ? lf_transmog_preview_get(LF_EQUIP_SLOT_RIGHT_HAND)
		               : lf_transmog_visual_item(config, weapon);

		/* the model is the look's, the stance (the animation) the weapon's */
		out->weapon_model = lf_mw_layer_get_weapon_model(state->layer, lf_item_get_template_index(look),
		                                                 lf_item_get_material(look));
		out->stance = lf_mw_stance_for_weapon(lf_item_get_weapon_type(weapon),
		                                      lf_mw_item_map_get_weapon_kind(map, template_index));
	}

	/* gaps G8: a bow shows the first ordinary arrows carried (the ones
	 * the bow shoots), in the quiver and on the string */
	if (out->stance == LF_MW_STANCE_BOW) {
		LfItemCollection *items = lf_entity_get_items(LF_ENTITY(player));
		guint i;

		for (i = 0; items != NULL && i < lf_item_collection_get_count(items); i++) {
			LfItem *item = lf_item_collection_get_item(items, i);

			if (lf_item_get_group(item) != LF_ITEM_GROUP_WEAPONS ||
			    lf_item_get_template_index(item) != LF_ITEM_TEMPLATE_ARROW ||
			    lf_item_get_quest_uid(item) != 0)
				continue;
			out->ammo_model = lf_mw_layer_get_weapon_model(state->layer, LF_ITEM_TEMPLATE_ARROW,
			                                               lf_item_get_material(item));
			out->ammo_count = (guint)MAX(lf_item_get_stack_count(item), 0);
			break;
		}
	}
	return TRUE;
}

static gchar *
look_key(
	const Look *look,
	gboolean    first_person
){
	g_autofree gchar *worn = NULL;

	worn = look->worn != NULL ? g_strjoinv(",", look->worn) : g_strdup("");
	return g_strdup_printf("%d|%d|%u|%d|%s|%s|%d", (gint)look->race, look->female, look->face,
	                       first_person, worn, look->weapon_model != NULL ? look->weapon_model : "-",
	                       (gint)look->stance);
}

/* builds (or keeps) the actor for @look; NULL when it cannot be built */
static LfMwActor *
refresh_actor(
	MwState     *state,
	LfMwActor  **actor,
	gchar      **key,
	const Look  *look,
	gboolean     first_person
){
	g_autofree gchar *wanted = look_key(look, first_person);
	g_autoptr(GError) error = NULL;
	LfMwActor *built;

	if (*actor != NULL && g_strcmp0(*key, wanted) == 0)
		return *actor;
	g_free(*key);
	*key = g_steal_pointer(&wanted);
	built = lf_mw_layer_create_actor(state->layer, look->race, look->female, first_person,
	                                 look->face, look->face, (const gchar *const *)look->worn, &error);
	if (built == NULL) {
		g_warning("Morrowind %s: %s", first_person ? "arms" : "body", error->message);
		g_clear_object(actor);
		return NULL;
	}
	if (look->weapon_model != NULL &&
	    !lf_mw_actor_set_weapon(built, look->weapon_model, look->stance, &error))
		g_debug("Morrowind weapon %s: %s", look->weapon_model, error->message);
	else if (look->weapon_model == NULL)
		lf_mw_actor_set_weapon(built, NULL, look->stance, NULL);
	g_clear_object(actor);
	*actor = built;
	return built;
}

/* --- events --- */

static void
on_swing(
	LfMelee          *melee,
	LfSwingDirection  direction,
	gpointer          user_data
){
	MwState *state = (MwState *)user_data;

	(void)melee;
	if (state->body != NULL)
		lf_mw_actor_attack(state->body, direction);
	if (state->arms != NULL)
		lf_mw_actor_attack(state->arms, direction);
}

/* the cast effect for a bundle: destruction by element, a spell on the
 * caster without an element is taken as restoration */
static const gchar *
effect_for_bundle(LfEffectBundle *bundle)
{
	const LfEffectBundleSettings *settings = lf_effect_bundle_get_settings(bundle);
	LfEffectElement element;
	LfSkill school;

	element = settings != NULL ? settings->element : LF_EFFECT_ELEMENT_MAGIC;
	school = LF_SKILL_DESTRUCTION;
	if (settings != NULL && settings->target == LF_EFFECT_TARGET_CASTER &&
	    (element == LF_EFFECT_ELEMENT_MAGIC || element == LF_EFFECT_ELEMENT_NONE))
		school = LF_SKILL_RESTORATION;
	return lf_mw_effect_get_mesh(school, element, LF_MW_EFFECT_CAST);
}

static void
on_spell_released(
	LfEffectManager *effects,
	LfEffectBundle  *bundle,
	gpointer         user_data
){
	MwState *state = (MwState *)user_data;
	const gchar *mesh;

	(void)effects;
	mesh = option(state->game, "morrowind-spell-effects") ? effect_for_bundle(bundle) : NULL;
	if (state->body != NULL)
		lf_mw_actor_cast(state->body, mesh);
	if (state->arms != NULL)
		lf_mw_actor_cast(state->arms, mesh);
}

/* gaps G8: a blow (or a script's damage) on a player with a shield and
 * a drawn weapon raises the shield over the walk */
static void
on_player_damaged(
	LfEntity       *entity,
	gint            amount,
	LfDamageSource  source,
	LfEntity       *attacker,
	gpointer        user_data
){
	MwState *state = (MwState *)user_data;

	(void)entity;
	(void)amount;
	(void)attacker;
	if (state->body == NULL || !lf_mw_actor_get_weapon_drawn(state->body))
		return;
	if (source == LF_DAMAGE_SOURCE_MELEE || source == LF_DAMAGE_SOURCE_HAND_TO_HAND ||
	    source == LF_DAMAGE_SOURCE_RANGED || source == LF_DAMAGE_SOURCE_SCRIPT)
		lf_mw_actor_block(state->body);
}

static gboolean draw_npc(LfNpc *npc, LfMobileNpc *walker, const gfloat *eye, gpointer user_data);

/* follows the session's melee, the player's magic and the NPC manager */
static void
connect_sources(
	LfGame  *game,
	MwState *state
){
	LfMelee *melee;
	LfEffectManager *effects;
	LfNpcManager *npcs;
	LfPlayer *player;

	melee = lf_session_get_melee(game->session);
	player = lf_session_get_player(game->session);
	effects = player != NULL ? lf_entity_get_effects(LF_ENTITY(player)) : NULL;
	npcs = option(game, "morrowind-npc-bodies") ? lf_session_get_npcs(game->session) : NULL;
	if (melee == state->melee && effects == state->effects && npcs == state->npcs &&
	    (LfEntity *)player == state->player)
		return;
	disconnect_sources(state);
	if (npcs == NULL)
		g_hash_table_remove_all(state->npc_bodies);
	if (melee != NULL) {
		state->melee = melee;
		g_object_add_weak_pointer(G_OBJECT(melee), (gpointer *)&state->melee);
		state->swing_handler = g_signal_connect(melee, "swing", G_CALLBACK(on_swing), state);
	}
	if (effects != NULL) {
		state->effects = effects;
		g_object_add_weak_pointer(G_OBJECT(effects), (gpointer *)&state->effects);
		state->cast_handler = g_signal_connect(effects, "spell-released",
		                                       G_CALLBACK(on_spell_released), state);
	}
	if (player != NULL) {
		state->player = LF_ENTITY(player);
		g_object_add_weak_pointer(G_OBJECT(player), (gpointer *)&state->player);
		state->damaged_handler = g_signal_connect(player, "damaged", G_CALLBACK(on_player_damaged), state);
	}
	if (npcs != NULL) {
		state->npcs = npcs;
		g_object_add_weak_pointer(G_OBJECT(npcs), (gpointer *)&state->npcs);
		lf_npc_manager_set_draw_func(npcs, draw_npc, state, NULL);
	}
}

/* --- motion --- */

static LfMwMotion
player_motion(
	LfGame *game,
	gfloat *out_phase
){
	LfPlayerMotor *motor;
	gfloat velocity[3];
	gfloat speed;

	*out_phase = 0.0f;
	motor = lf_session_get_player_motor(game->session);
	if (motor == NULL)
		return LF_MW_MOTION_IDLE;
	switch (lf_player_motor_get_mode(motor)) {
	case LF_MOTOR_MODE_PARKOUR:
		*out_phase = lf_player_motor_get_parkour_progress(motor);
		return lf_mw_motion_for_parkour(lf_player_motor_get_parkour_state(motor));
	case LF_MOTOR_MODE_SWIM:
		lf_player_motor_get_velocity(motor, velocity);
		speed = sqrtf(velocity[0] * velocity[0] + velocity[2] * velocity[2]);
		return speed > 0.3f ? LF_MW_MOTION_SWIM : LF_MW_MOTION_SWIM_IDLE;
	case LF_MOTOR_MODE_CLIMB:
	case LF_MOTOR_MODE_RAPPEL:
		*out_phase = fmodf((gfloat)((gdouble)g_get_monotonic_time() / 1e6), 1.0f);
		return LF_MW_MOTION_CLIMB;
	case LF_MOTOR_MODE_HANG:
		return LF_MW_MOTION_HANG;
	default:
		break;
	}
	switch (lf_player_motor_get_state(motor)) {
	case LF_MOTOR_STATE_WALK:
		return LF_MW_MOTION_WALK;
	case LF_MOTOR_STATE_RUN:
		return LF_MW_MOTION_RUN;
	case LF_MOTOR_STATE_SNEAK:
	case LF_MOTOR_STATE_CROUCH:
		return LF_MW_MOTION_SNEAK;
	case LF_MOTOR_STATE_JUMP:
	case LF_MOTOR_STATE_FALL:
		return LF_MW_MOTION_JUMP;
	default:
		return LF_MW_MOTION_IDLE;
	}
}

static void
step_actor(
	LfMwActor  *actor,
	LfMwMotion  motion,
	gfloat      phase,
	gboolean    drawn,
	gboolean    sheathing,
	gdouble     delta
){
	lf_mw_actor_set_weapon_drawn(actor, drawn);
	lf_mw_actor_set_sheathing(actor, sheathing);
	/* attacks and casts finish before the motion takes over again */
	if (lf_mw_actor_get_motion(actor) != LF_MW_MOTION_ATTACK &&
	    lf_mw_actor_get_motion(actor) != LF_MW_MOTION_CAST)
		lf_mw_actor_play(actor, motion);
	lf_mw_actor_set_pose_phase(actor, phase);
	lf_mw_actor_advance(actor, (gfloat)delta);
	lf_mw_actor_update_pose(actor);
}

void
lf_game_update_mw(
	LfGame  *game,
	gdouble  delta
){
	MwState *state;
	LfHeldMap *held;
	LfMwMotion motion;
	gboolean drawn;
	gfloat phase;
	Look look;

	g_return_if_fail(LF_IS_GAME(game));

	if (game->session == NULL)
		return;
	if (!layer_wanted(game)) {
		/* switched off: back to the classic sprites everywhere */
		state = (MwState *)g_object_get_data(G_OBJECT(game), MW_STATE_KEY);
		if (state != NULL) {
			disconnect_sources(state);
			g_clear_object(&state->body);
			g_clear_object(&state->arms);
			g_hash_table_remove_all(state->npc_bodies);
		}
		return;
	}
	state = get_state(game);
	if (!ensure_layer(game, state))
		return;
	connect_sources(game, state);
	if (!player_look(game, state, &look))
		return;

	motion = player_motion(game, &phase);
	held = game->ui != NULL ? lf_ui_map_window_get_held_map(game->ui) : NULL;
	if (held != NULL && lf_held_map_is_visible(held) &&
	    (motion == LF_MW_MOTION_IDLE || motion == LF_MW_MOTION_WALK))
		motion = LF_MW_MOTION_HOLD_MAP;
	drawn = lf_session_get_melee(game->session) != NULL && lf_melee_is_ready(lf_session_get_melee(game->session));

	if (option(game, "morrowind-bodies")) {
		if (refresh_actor(state, &state->body, &state->body_key, &look, FALSE) != NULL) {
			/* gaps (G10): photo mode's pose on the third-person body */
			LfPhoto *photo = lf_photo_get_for_session(game->session);

			lf_mw_actor_set_body_pose(state->body, photo != NULL ? lf_photo_get_pose(photo) : LF_BODY_POSE_STAND);
			/* gaps G8: the arrows carried */
			lf_mw_actor_set_ammo(state->body, look.ammo_model, NULL);
			lf_mw_actor_set_ammo_count(state->body, look.ammo_count);
			step_actor(state->body, motion, phase, drawn, option(game, "morrowind-sheathing"), delta);
		}
	} else
		g_clear_object(&state->body);
	if (option(game, "morrowind-first-person")) {
		if (refresh_actor(state, &state->arms, &state->arms_key, &look, TRUE) != NULL)
			step_actor(state->arms, motion, phase, drawn, FALSE, delta);
	} else
		g_clear_object(&state->arms);
	look_clear(&look);
}

/* --- drawing --- */

/* the matrix taking a Morrowind root (units, Z up, facing +Y) to the
 * world: its X along the engine's right of @yaw, Y along the forward
 * (pitched by @pitch), Z along up, scaled to metres by @scale, with
 * @pivot (a root-space point) landing on @at */
static void
placement(
	const gfloat *at,
	gfloat        yaw,
	gfloat        pitch,
	gfloat        scale,
	const gfloat *pivot,
	GrlMatrix    *out
){
	gfloat k;
	gfloat f[3];
	gfloat r[3];
	gfloat u[3];
	gfloat cp;
	gfloat m[16];

	k = scale / LF_MW_UNITS_PER_METRE;
	cp = cosf(pitch * (gfloat)G_PI / 180.0f);
	f[0] = sinf(yaw * (gfloat)G_PI / 180.0f) * cp;
	f[1] = sinf(pitch * (gfloat)G_PI / 180.0f);
	f[2] = cosf(yaw * (gfloat)G_PI / 180.0f) * cp;
	r[0] = -cosf(yaw * (gfloat)G_PI / 180.0f);
	r[1] = 0.0f;
	r[2] = sinf(yaw * (gfloat)G_PI / 180.0f);
	/* up = right x forward */
	u[0] = r[1] * f[2] - r[2] * f[1];
	u[1] = r[2] * f[0] - r[0] * f[2];
	u[2] = r[0] * f[1] - r[1] * f[0];
	m[0] = r[0] * k;
	m[1] = r[1] * k;
	m[2] = r[2] * k;
	m[3] = 0.0f;
	m[4] = f[0] * k;
	m[5] = f[1] * k;
	m[6] = f[2] * k;
	m[7] = 0.0f;
	m[8] = u[0] * k;
	m[9] = u[1] * k;
	m[10] = u[2] * k;
	m[11] = 0.0f;
	m[12] = at[0] - (m[0] * pivot[0] + m[4] * pivot[1] + m[8] * pivot[2]);
	m[13] = at[1] - (m[1] * pivot[0] + m[5] * pivot[1] + m[9] * pivot[2]);
	m[14] = at[2] - (m[2] * pivot[0] + m[6] * pivot[1] + m[10] * pivot[2]);
	m[15] = 1.0f;
	/* GrlMatrix names its fields by column-major index */
	out->m0 = m[0];   out->m1 = m[1];   out->m2 = m[2];   out->m3 = m[3];
	out->m4 = m[4];   out->m5 = m[5];   out->m6 = m[6];   out->m7 = m[7];
	out->m8 = m[8];   out->m9 = m[9];   out->m10 = m[10]; out->m11 = m[11];
	out->m12 = m[12]; out->m13 = m[13]; out->m14 = m[14]; out->m15 = m[15];
}

/* the race's height for @actor's plan */
static gfloat
race_scale(
	MwState   *state,
	LfMwActor *actor
){
	LfMwBodyPlan *plan = lf_mw_actor_get_plan(actor);
	LfMwRace *race = lf_mw_catalog_get_race(lf_mw_layer_get_catalog(state->layer),
	                                        lf_mw_body_plan_get_race(plan));

	if (race == NULL)
		return 1.0f;
	return lf_mw_body_plan_is_female(plan) ? race->height_female : race->height_male;
}

gboolean
lf_game_mw_draws_body(LfGame *game)
{
	MwState *state;

	g_return_val_if_fail(LF_IS_GAME(game), FALSE);
	state = (MwState *)g_object_get_data(G_OBJECT(game), MW_STATE_KEY);
	return state != NULL && state->body != NULL;
}

void
lf_game_draw_world_mw(
	LfGame       *game,
	const gfloat *eye
){
	static const gfloat origin[3] = { 0.0f, 0.0f, 0.0f };
	MwState *state;
	GrlMatrix model;
	gfloat feet[3];
	gfloat yaw;

	g_return_if_fail(LF_IS_GAME(game));
	(void)eye;

	state = (MwState *)g_object_get_data(G_OBJECT(game), MW_STATE_KEY);
	if (state == NULL || state->body == NULL)
		return;
	if (lf_camera_rig_get_mode(game->rig) != LF_CAMERA_MODE_THIRD_PERSON ||
	    !lf_camera_rig_get_body_visible(game->rig))
		return;
	lf_camera_rig_get_player_position(game->rig, feet);
	lf_camera_rig_get_look(game->rig, &yaw, NULL);
	/* gaps (G10): a seated pose brings the hips down to the ground */
	feet[1] -= lf_mw_body_pose_get_drop(lf_mw_actor_get_body_pose(state->body)) * LF_PLAYER_MOTOR_STANDING_HEIGHT *
	           race_scale(state, state->body);
	placement(feet, yaw, 0.0f, race_scale(state, state->body), origin, &model);
	lf_perf_begin(LF_PERF_MW);
	lf_mw_actor_draw(state->body, &model);
	lf_perf_end(LF_PERF_MW);
}

/* the first-person arms' pivot: the skeleton's camera node in its bind
 * pose, so the eye sits where Morrowind puts its camera */
static void
arms_pivot(
	LfMwActor *arms,
	gfloat    *out
){
	LfMwSkeleton *skeleton = lf_mw_actor_get_skeleton(arms);
	gint node;

	node = lf_mw_skeleton_find_node(skeleton, "Camera");
	if (node < 0)
		node = lf_mw_skeleton_find_node(skeleton, "Bip01 Head");
	if (node < 0) {
		out[0] = 0.0f;
		out[1] = 0.0f;
		out[2] = 120.0f;
		return;
	}
	memcpy(out, lf_mw_skeleton_get_bind_world(skeleton, (guint)node) + 12, 3 * sizeof(gfloat));
	out[1] -= MW_ARMS_EYE_BACK;
}

gboolean
lf_game_draw_ui_mw(
	LfGame *game,
	gint    width,
	gint    height
){
	MwState *state;
	Camera3D camera;
	LrgCamera3D *game_camera;
	GrlMatrix model;
	gfloat eye[3];
	gfloat target[3];
	gfloat pivot[3];
	gfloat yaw;
	gfloat pitch;
	Rectangle source;

	g_return_val_if_fail(LF_IS_GAME(game), FALSE);

	state = (MwState *)g_object_get_data(G_OBJECT(game), MW_STATE_KEY);
	if (state == NULL || state->arms == NULL || width <= 0 || height <= 0)
		return FALSE;
	if (lf_camera_rig_get_mode(game->rig) != LF_CAMERA_MODE_FIRST_PERSON)
		return FALSE;

	/* the arms' own target, resized with the window */
	if (state->have_target && (state->arms_target.texture.width != width ||
	                           state->arms_target.texture.height != height)) {
		UnloadRenderTexture(state->arms_target);
		state->have_target = FALSE;
	}
	if (!state->have_target) {
		state->arms_target = LoadRenderTexture(width, height);
		state->have_target = state->arms_target.id != 0;
		if (!state->have_target)
			return FALSE;
	}

	lf_camera_rig_get_eye(game->rig, eye);
	lf_camera_rig_get_target(game->rig, target);
	lf_camera_rig_get_look(game->rig, &yaw, &pitch);
	memset(&camera, 0, sizeof camera);
	camera.position = (Vector3){ eye[0], eye[1], eye[2] };
	camera.target = (Vector3){ target[0], target[1], target[2] };
	camera.up = (Vector3){ 0.0f, 1.0f, 0.0f };
	game_camera = game->window != NULL
	              ? lrg_game_3d_template_get_camera(LRG_GAME_3D_TEMPLATE(game->window)) : NULL;
	camera.fovy = game_camera != NULL ? lrg_camera3d_get_fovy(game_camera) : 60.0f;
	camera.projection = CAMERA_PERSPECTIVE;

	arms_pivot(state->arms, pivot);
	placement(eye, yaw, pitch, 1.0f, pivot, &model);

	lf_perf_begin(LF_PERF_MW);
	BeginTextureMode(state->arms_target);
	ClearBackground((Color){ 0, 0, 0, 0 });
	BeginMode3D(camera);
	lf_mw_actor_draw(state->arms, &model);
	EndMode3D();
	EndTextureMode();

	/* render targets are stored upside down */
	source = (Rectangle){ 0.0f, 0.0f, (gfloat)width, -(gfloat)height };
	DrawTextureRec(state->arms_target.texture, source, (Vector2){ 0.0f, 0.0f }, WHITE);
	lf_perf_end(LF_PERF_MW);
	return TRUE;
}

/* --- townspeople --- */

static gboolean
draw_npc(
	LfNpc        *npc,
	LfMobileNpc  *walker,
	const gfloat *eye,
	gpointer      user_data
){
	static const gfloat origin[3] = { 0.0f, 0.0f, 0.0f };
	MwState *state = (MwState *)user_data;
	NpcBody *body;
	GrlMatrix model;
	gfloat feet[3];
	gfloat dx;
	gfloat dz;
	gint64 now;
	guint64 id;
	gdouble delta;

	if (state->layer == NULL)
		return FALSE;
	lf_npc_get_position(npc, feet);
	dx = feet[0] - eye[0];
	dz = feet[2] - eye[2];
	if (dx * dx + dz * dz > MW_NPC_RANGE * MW_NPC_RANGE)
		return FALSE;
	now = g_get_monotonic_time();
	id = lf_npc_get_load_id(npc);
	body = (NpcBody *)g_hash_table_lookup(state->npc_bodies, &id);
	if (body == NULL) {
		g_autoptr(GError) error = NULL;
		LfMwActor *actor;
		LfRace race;
		LfPlayer *player;
		GHashTableIter iter;
		gpointer value;
		guint64 *key;

		/* forget people not drawn for a while; keep the count bounded */
		g_hash_table_iter_init(&iter, state->npc_bodies);
		while (g_hash_table_iter_next(&iter, NULL, &value))
			if (now - ((NpcBody *)value)->seen > MW_NPC_FORGET_US)
				g_hash_table_iter_remove(&iter);
		if (g_hash_table_size(state->npc_bodies) >= MW_MAX_NPC_BODIES)
			return FALSE;
		/* the person's own race when it has one, else the player's */
		race = lf_npc_get_race(npc);
		player = state->game->session != NULL ? lf_session_get_player(state->game->session) : NULL;
		if (race == LF_RACE_NONE && player != NULL)
			race = lf_player_get_race(player);
		/* everyday clothes, varied by the person: a shirt, trousers or
		 * a skirt, shoes (Morrowind's common sets 01 .. 05) */
		{
			gboolean female = lf_npc_get_gender(npc) == LF_MOBILE_GENDER_FEMALE;
			g_autofree gchar *shirt = g_strdup_printf("common_shirt_0%u", (guint)(id % 5) + 1);
			g_autofree gchar *legs = g_strdup_printf(female && id % 2 == 0 ? "common_skirt_0%u"
			                                         : "common_pants_0%u", (guint)((id / 5) % 5) + 1);
			g_autofree gchar *shoes = g_strdup_printf("common_shoes_0%u", (guint)((id / 25) % 5) + 1);
			const gchar *outfit[4];

			outfit[0] = shirt;
			outfit[1] = legs;
			outfit[2] = shoes;
			outfit[3] = NULL;
			actor = lf_mw_layer_create_actor(state->layer, race, female, FALSE, (guint)(id % 7),
			                                 (guint)(id % 5), outfit, &error);
		}
		if (actor == NULL)
			return FALSE;
		body = g_new0(NpcBody, 1);
		body->actor = actor;
		body->stepped = now;
		key = g_new(guint64, 1);
		*key = id;
		g_hash_table_insert(state->npc_bodies, key, body);
	}
	lf_perf_begin(LF_PERF_MW);
	body->seen = now;
	delta = (gdouble)(now - body->stepped) / 1e6;
	body->stepped = now;
	lf_mw_actor_play(body->actor, lf_mobile_npc_is_walking(walker) ? LF_MW_MOTION_WALK : LF_MW_MOTION_IDLE);
	lf_mw_actor_advance(body->actor, (gfloat)MIN(delta, 0.25));
	lf_mw_actor_update_pose(body->actor);
	placement(feet, lf_mobile_npc_get_yaw(walker), 0.0f, race_scale(state, body->actor), origin, &model);
	lf_mw_actor_draw(body->actor, &model);
	lf_perf_end(LF_PERF_MW);
	return TRUE;
}

void
lf_game_shutdown_mw(LfGame *game)
{
	MwState *state;

	g_return_if_fail(LF_IS_GAME(game));
	state = (MwState *)g_object_get_data(G_OBJECT(game), MW_STATE_KEY);
	if (state == NULL)
		return;
	/* GPU objects go before the window: the whole state does */
	g_object_set_data(G_OBJECT(game), MW_STATE_KEY, NULL);
}

LfMwActor *
lf_game_mw_get_actor(
	LfGame   *game,
	gboolean  first_person
){
	MwState *state;

	g_return_val_if_fail(LF_IS_GAME(game), NULL);
	state = (MwState *)g_object_get_data(G_OBJECT(game), MW_STATE_KEY);
	if (state == NULL)
		return NULL;
	return first_person ? state->arms : state->body;
}

const gchar *
lf_game_mw_get_error(LfGame *game)
{
	MwState *state;

	g_return_val_if_fail(LF_IS_GAME(game), NULL);
	state = (MwState *)g_object_get_data(G_OBJECT(game), MW_STATE_KEY);
	return state != NULL ? state->error : NULL;
}

guint
lf_game_mw_count_npc_bodies(LfGame *game)
{
	MwState *state;

	g_return_val_if_fail(LF_IS_GAME(game), 0);
	state = (MwState *)g_object_get_data(G_OBJECT(game), MW_STATE_KEY);
	return state != NULL ? g_hash_table_size(state->npc_bodies) : 0;
}
