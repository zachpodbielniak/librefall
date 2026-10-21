/*
 * lf-hud.c - the session's modern HUD models
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.4.  Object data of the session (HUD_DATA_KEY).  The raw
 * tooltip of the last look is kept to tell a change (the hook runs only
 * then); the transformed one is what the HUD shows.  Hook handlers run
 * late so the damage and pickup they report are final.
 */

#include "librefall.h"

#include <string.h>

#define HUD_DATA_KEY "lf-hud"

struct _LfHud {
	GObject             parent_instance;

	LfSession          *session;    /* weak pointer */
	LfHookBus          *hooks;      /* owned */
	GArray             *hook_ids;   /* guint */
	LfHudLayout        *layout;     /* owned */
	LfQuickLoot        *loot;       /* owned */
	LfTargetFrame      *target;     /* owned */
	LfPickupFeed       *feed;       /* owned */
	LfHitNumbers       *numbers;    /* owned */
	LfInteractionWheel *wheel;      /* owned */
	LfWorldTooltip     *raw;        /* the last look's, owned, nullable */
	LfWorldTooltip     *tooltip;    /* after the hook, owned, nullable */
	gboolean            looking;    /* the last tick looked */
	gint                last_health;/* the player's health at the last update, -1 unknown (the heal numbers) */
	gulong              miss_id;    /* LfMelee::miss */
	LfMelee            *melee;      /* the melee the miss handler is on, weak */
};

G_DEFINE_FINAL_TYPE(LfHud, lf_hud, G_TYPE_OBJECT)

enum {
	SIGNAL_TOOLTIP_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
lf_hud_dispose(GObject *object)
{
	LfHud *self;
	guint i;

	self = LF_HUD(object);
	if (self->hooks != NULL) {
		for (i = 0; i < self->hook_ids->len; i++)
			lf_hook_bus_disconnect(self->hooks, g_array_index(self->hook_ids, guint, i));
	}
	g_array_set_size(self->hook_ids, 0);
	if (self->melee != NULL) {
		if (self->miss_id != 0)
			g_signal_handler_disconnect(self->melee, self->miss_id);
		g_object_remove_weak_pointer(G_OBJECT(self->melee), (gpointer *)&self->melee);
		self->melee = NULL;
		self->miss_id = 0;
	}
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	g_clear_object(&self->hooks);
	g_clear_object(&self->layout);
	g_clear_object(&self->loot);
	g_clear_object(&self->target);
	g_clear_object(&self->feed);
	g_clear_object(&self->numbers);
	g_clear_object(&self->wheel);
	g_clear_pointer(&self->raw, lf_world_tooltip_free);
	g_clear_pointer(&self->tooltip, lf_world_tooltip_free);
	G_OBJECT_CLASS(lf_hud_parent_class)->dispose(object);
}

static void
lf_hud_finalize(GObject *object)
{
	g_array_unref(LF_HUD(object)->hook_ids);
	G_OBJECT_CLASS(lf_hud_parent_class)->finalize(object);
}

static void
lf_hud_class_init(LfHudClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_hud_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_hud_finalize;

	signals[SIGNAL_TOOLTIP_CHANGED] = g_signal_new("tooltip-changed", G_TYPE_FROM_CLASS(klass),
	                                               G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                               G_TYPE_NONE, 0);
}

static void
lf_hud_init(LfHud *self)
{
	self->hook_ids = g_array_new(FALSE, FALSE, sizeof(guint));
	self->layout = lf_hud_layout_new();
	self->target = lf_target_frame_new();
	self->feed = lf_pickup_feed_new();
	self->numbers = lf_hit_numbers_new();
	self->wheel = lf_interaction_wheel_new();
	self->last_health = -1;
}

gboolean
lf_hud_is_enabled(
	LfHud       *self,
	const gchar *key
){
	g_return_val_if_fail(LF_IS_HUD(self), FALSE);
	g_return_val_if_fail(key != NULL, FALSE);

	if (self->session == NULL)
		return FALSE;
	return lf_config_get_hud_piece(lf_session_get_config(self->session), key);
}

/* --- the tooltip and what follows the crosshair --- */

/* a string field, or @fallback when absent */
static const gchar *
event_string(
	LfHookEvent *event,
	const gchar *key,
	const gchar *fallback
){
	const gchar *value;

	value = lf_hook_event_get_string(event, key);
	return value != NULL ? value : fallback;
}

/* the raw tooltip through LF_HOOK_WORLD_TOOLTIP; NULL when hidden */
static LfWorldTooltip *
transform_tooltip(
	LfHud                *self,
	const LfWorldTooltip *raw,
	LfActivationMode      mode
){
	g_autoptr(LfHookEvent) event = NULL;
	LfWorldTooltip *result;
	const gchar *nick;

	result = lf_world_tooltip_copy(raw);
	if (self->hooks == NULL || lf_hook_bus_get_handler_count(self->hooks, LF_HOOK_WORLD_TOOLTIP) == 0)
		return result;
	event = lf_hook_event_new(LF_HOOK_WORLD_TOOLTIP);
	nick = lf_enum_to_nick(LF_TYPE_WORLD_TOOLTIP_KIND, (gint)raw->kind);
	lf_hook_event_set_string(event, "kind", nick != NULL ? nick : "none");
	lf_hook_event_set_string(event, "title", raw->title);
	lf_hook_event_set_string(event, "action", raw->action != NULL ? raw->action : "");
	lf_hook_event_set_string(event, "detail", raw->detail != NULL ? raw->detail : "");
	lf_hook_event_set_int(event, "load-id", (gint64)raw->load_id);
	lf_hook_event_set_double(event, "distance", (gdouble)raw->distance);
	lf_hook_event_set_boolean(event, "in-reach", raw->in_reach);
	nick = lf_enum_to_nick(LF_TYPE_ACTIVATION_MODE, (gint)mode);
	lf_hook_event_set_string(event, "mode", nick != NULL ? nick : "grab");
	lf_hook_event_set_boolean(event, "hide", FALSE);
	lf_hook_bus_emit(self->hooks, event);

	if (lf_hook_event_get_boolean(event, "hide", FALSE)) {
		lf_world_tooltip_free(result);
		return NULL;
	}
	g_free(result->title);
	result->title = g_strdup(event_string(event, "title", raw->title));
	g_free(result->action);
	result->action = g_strdup(event_string(event, "action", ""));
	g_free(result->detail);
	result->detail = g_strdup(event_string(event, "detail", ""));
	/* empty strings are no line */
	if (result->action != NULL && *result->action == '\0')
		g_clear_pointer(&result->action, g_free);
	if (result->detail != NULL && *result->detail == '\0')
		g_clear_pointer(&result->detail, g_free);
	return result;
}

/* a new raw tooltip: the hook only when the target or texts changed */
static void
set_tooltip(
	LfHud          *self,
	LfWorldTooltip *raw,
	LfActivationMode mode
){
	gboolean same;

	same = lf_world_tooltip_same_target(raw, self->raw);
	if (same) {
		/* the same thing: only the distance and the point move */
		if (raw != NULL && self->tooltip != NULL) {
			self->tooltip->distance = raw->distance;
			memcpy(self->tooltip->position, raw->position, sizeof(raw->position));
		}
		lf_world_tooltip_free(raw);
		return;
	}
	g_clear_pointer(&self->raw, lf_world_tooltip_free);
	g_clear_pointer(&self->tooltip, lf_world_tooltip_free);
	self->raw = raw;
	if (raw != NULL)
		self->tooltip = transform_tooltip(self, raw, mode);
	g_signal_emit(self, signals[SIGNAL_TOOLTIP_CHANGED], 0);
}

/* one look along the player's ray; the target frame's timers advance by @delta */
static void
look(
	LfHud   *self,
	gdouble  delta
){
	LfActivation *activation;
	LfActivationMode mode;
	LfWorldTooltip *raw;
	LfLootSystem *loot;
	LfEntityManager *entities;
	LfContainer *container;
	LfEntity *foe;
	gfloat eye[3];
	gfloat dir[3];

	if (self->session == NULL || !lf_session_get_player_ray(self->session, eye, dir))
		return;
	activation = lf_session_get_activation(self->session);
	mode = activation != NULL ? lf_activation_get_mode(activation) : LF_ACTIVATION_MODE_GRAB;
	raw = lf_world_tooltip_resolve(self->session, eye, dir, mode);

	/* --- the plaque: a body or pile within reach --- */
	container = NULL;
	loot = lf_session_get_loot(self->session);
	if (raw != NULL && raw->in_reach && loot != NULL &&
	    (raw->kind == LF_WORLD_TOOLTIP_KIND_CORPSE || raw->kind == LF_WORLD_TOOLTIP_KIND_LOOT))
		container = lf_loot_system_find(loot, raw->load_id);
	/* shelves and house containers belong to someone: their window
	 * keeps the crime rules, the plaque only loots */
	if (container != NULL && lf_container_get_kind(container) != LF_CONTAINER_KIND_RANDOM_TREASURE &&
	    lf_container_get_kind(container) != LF_CONTAINER_KIND_CORPSE &&
	    lf_container_get_kind(container) != LF_CONTAINER_KIND_DROPPED_LOOT)
		container = NULL;
	if (self->loot != NULL)
		lf_quick_loot_set_container(self->loot, container);

	/* --- the target frame: the foe looked at --- */
	foe = NULL;
	entities = lf_session_get_entities(self->session);
	if (raw != NULL && raw->kind == LF_WORLD_TOOLTIP_KIND_ENEMY && entities != NULL)
		foe = lf_entity_manager_find(entities, raw->load_id);
	lf_target_frame_update(self->target, foe, delta);

	set_tooltip(self, raw, mode);
}

void
lf_hud_look(LfHud *self)
{
	g_return_if_fail(LF_IS_HUD(self));
	look(self, 0.0);
}

/* gaps (G10): a green number where the player's health came back (ui.hit-number-heals) */
static void
note_health(LfHud *self)
{
	LfPlayer *player;
	gfloat feet[3];
	gboolean wanted;
	gint health;

	player = self->session != NULL ? lf_session_get_player(self->session) : NULL;
	if (player == NULL) {
		self->last_health = -1;
		return;
	}
	health = lf_entity_get_health(LF_ENTITY(player));
	if (self->last_health >= 0 && health > self->last_health) {
		wanted = FALSE;
		g_object_get(lf_session_get_config(self->session), "ui-hit-number-heals", &wanted, NULL);
		if (wanted) {
			gfloat eye[3];
			gfloat dir[3];

			/* a step and a half before the eyes, a little under them: at the
			 * player's own feet the number would stand inside the first-person
			 * camera and never show */
			if (lf_session_get_player_ray(self->session, eye, dir)) {
				feet[0] = eye[0] + dir[0] * 1.5f;
				feet[1] = eye[1] - 0.35f - LF_HIT_NUMBERS_HEAD_HEIGHT;
				feet[2] = eye[2] + dir[2] * 1.5f;
			} else {
				lf_session_get_player_position(self->session, feet);
			}
			lf_hit_numbers_add_heal(self->numbers, health - self->last_health, feet);
		}
	}
	self->last_health = health;
}

/* gaps (G10): the player's swing missed: a grey number on the foe, or in front of the player for thin air */
static void
on_melee_miss(
	LfMelee  *melee,
	LfEntity *target,
	gpointer  user_data
){
	LfHud *self;
	gfloat where[3];
	gboolean wanted;

	(void)melee;
	self = LF_HUD(user_data);
	if (self->session == NULL)
		return;
	wanted = FALSE;
	g_object_get(lf_session_get_config(self->session), "ui-hit-number-misses", &wanted, NULL);
	if (!wanted || !lf_hud_is_enabled(self, "ui-hit-numbers"))
		return;
	if (target != NULL) {
		lf_entity_get_position(target, where);
	} else {
		gfloat eye[3];
		gfloat dir[3];

		if (!lf_session_get_player_ray(self->session, eye, dir))
			return;
		/* two metres ahead, down to the feet */
		where[0] = eye[0] + dir[0] * 2.0f;
		where[1] = eye[1] - 1.6f;
		where[2] = eye[2] + dir[2] * 2.0f;
	}
	lf_hit_numbers_add_miss(self->numbers, where);
}

void
lf_hud_update(
	LfHud   *self,
	gdouble  delta
){
	gboolean looking;

	g_return_if_fail(LF_IS_HUD(self));

	if (self->session == NULL)
		return;
	if (!(delta > 0.0))
		delta = 0.0;
	lf_hit_numbers_update(self->numbers, delta);
	lf_pickup_feed_update(self->feed, delta);
	note_health(self);

	looking = lf_hud_is_enabled(self, "ui-world-tooltips") || lf_hud_is_enabled(self, "ui-quick-loot") ||
	       lf_hud_is_enabled(self, "ui-target-frame");
	if (looking) {
		look(self, delta);
	} else if (self->looking) {
		/* switched off: nothing follows the crosshair any more */
		if (self->loot != NULL)
			lf_quick_loot_set_container(self->loot, NULL);
		set_tooltip(self, NULL, LF_ACTIVATION_MODE_GRAB);
		lf_target_frame_clear(self->target);
	}
	self->looking = looking;
}

/* --- hooks --- */

static gboolean
on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	lf_hud_update(LF_HUD(user_data), lf_hook_event_get_double(event, "delta", 0.0));
	return FALSE;
}

static gboolean
on_damage_applied(
	LfHookEvent *event,
	gpointer     user_data
){
	LfHud *self;
	LfEntityManager *entities;
	LfEntity *target;
	guint64 target_id;
	gint64 attacker_id;
	gint64 amount;
	gint64 max_health;
	gfloat feet[3];

	self = LF_HUD(user_data);
	/* a god-mode cancel is the blow that did not land: no flash, no number */
	if (lf_hook_event_get_boolean(event, "god-mode", FALSE))
		return FALSE;
	if (self->session == NULL)
		return FALSE;
	target_id = (guint64)lf_hook_event_get_int(event, "target-load-id", 0);
	attacker_id = lf_hook_event_get_int(event, "attacker-load-id", -1);
	amount = lf_hook_event_get_int(event, "amount", 0);
	entities = lf_session_get_entities(self->session);

	/* --- the player was hurt: the flash --- */
	if (target_id == LF_ENTITY_PLAYER_LOAD_ID) {
		max_health = lf_hook_event_get_int(event, "max-health", 0);
		if (lf_hud_is_enabled(self, "ui-damage-flash") && max_health > 0)
			lf_hit_numbers_flash(self->numbers, (gfloat)amount / (gfloat)max_health);
		return FALSE;
	}

	/* --- the player hit something: the number and the target --- */
	if (attacker_id != (gint64)LF_ENTITY_PLAYER_LOAD_ID)
		return FALSE;
	if (lf_hud_is_enabled(self, "ui-hit-numbers")) {
		feet[0] = (gfloat)lf_hook_event_get_double(event, "x", 0.0);
		feet[1] = (gfloat)lf_hook_event_get_double(event, "y", 0.0);
		feet[2] = (gfloat)lf_hook_event_get_double(event, "z", 0.0);
		lf_hit_numbers_add(self->numbers, (gint)amount, feet,
		                   lf_hook_event_get_boolean(event, "fatal", FALSE));
	}
	target = entities != NULL ? lf_entity_manager_find(entities, target_id) : NULL;
	if (target != NULL && lf_hud_is_enabled(self, "ui-target-frame"))
		lf_target_frame_note_hit(self->target, target);
	return FALSE;
}

static gboolean
on_item_picked_up(
	LfHookEvent *event,
	gpointer     user_data
){
	LfHud *self;
	gint group;

	self = LF_HUD(user_data);
	if (!lf_hud_is_enabled(self, "ui-pickup-feed"))
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_ITEM_GROUP, event_string(event, "group", ""), &group))
		group = -1;
	lf_pickup_feed_push(self->feed, lf_hook_event_get_string(event, "name"),
	                    lf_hook_event_get_int(event, "count", 1), (LfItemGroup)group);
	return FALSE;
}

/* a new space, a load, a new game: nothing shown belongs any more */
static gboolean
on_reset(
	LfHookEvent *event,
	gpointer     user_data
){
	LfHud *self;

	(void)event;
	self = LF_HUD(user_data);
	lf_hit_numbers_clear(self->numbers);
	lf_pickup_feed_clear(self->feed);
	lf_target_frame_clear(self->target);
	if (self->loot != NULL)
		lf_quick_loot_set_container(self->loot, NULL);
	set_tooltip(self, NULL, LF_ACTIVATION_MODE_GRAB);
	if (lf_interaction_wheel_is_open(self->wheel))
		lf_interaction_wheel_close(self->wheel, FALSE, NULL);
	return FALSE;
}

static void
connect_hook(
	LfHud       *self,
	LfHookPoint  point,
	LfHookFunc   func,
	gint         priority
){
	guint id;

	id = lf_hook_bus_connect_full(self->hooks, point, LF_HUD_HOOK_OWNER, func, self, NULL, priority);
	g_array_append_val(self->hook_ids, id);
}

/* --- attach --- */

LfHud *
lf_hud_attach(LfSession *session)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	LfHud *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_hud_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfHud *)g_object_new(LF_TYPE_HUD, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	if (lf_session_get_loot(session) != NULL)
		self->loot = lf_quick_loot_new(lf_session_get_loot(session));
	g_object_set_data_full(G_OBJECT(session), HUD_DATA_KEY, self, g_object_unref);

	/* --- the account's layout --- */
	path = lf_profile_build_config_path(lf_profile_get_active(), LF_HUD_LAYOUT_FILE_NAME);
	lf_hud_layout_set_path(self->layout, path);
	if (!lf_hud_layout_load(self->layout, &error))
		g_warning("HUD layout %s: %s (the default layout is used)", path, error->message);

	/* gaps (G10): the melee's misses */
	if (lf_session_get_melee(session) != NULL) {
		self->melee = lf_session_get_melee(session);
		g_object_add_weak_pointer(G_OBJECT(self->melee), (gpointer *)&self->melee);
		self->miss_id = g_signal_connect(self->melee, "miss", G_CALLBACK(on_melee_miss), self);
	}
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		connect_hook(self, LF_HOOK_POST_UPDATE, on_post_update, LF_HOOK_PRIORITY_LATE);
		connect_hook(self, LF_HOOK_DAMAGE_APPLIED, on_damage_applied, LF_HOOK_PRIORITY_LATE);
		connect_hook(self, LF_HOOK_ITEM_PICKED_UP, on_item_picked_up, LF_HOOK_PRIORITY_LATE);
		connect_hook(self, LF_HOOK_SPACE_CHANGED, on_reset, LF_HOOK_PRIORITY_LATE);
		connect_hook(self, LF_HOOK_LOAD, on_reset, LF_HOOK_PRIORITY_LATE);
		connect_hook(self, LF_HOOK_NEW_GAME, on_reset, LF_HOOK_PRIORITY_LATE);
	}
	return self;
}

LfHud *
lf_hud_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfHud *)g_object_get_data(G_OBJECT(session), HUD_DATA_KEY);
}

/* --- getters --- */

const LfWorldTooltip *
lf_hud_get_tooltip(LfHud *self)
{
	g_return_val_if_fail(LF_IS_HUD(self), NULL);
	return self->tooltip;
}

LfHudLayout *
lf_hud_get_layout(LfHud *self)
{
	g_return_val_if_fail(LF_IS_HUD(self), NULL);
	return self->layout;
}

LfQuickLoot *
lf_hud_get_quick_loot(LfHud *self)
{
	g_return_val_if_fail(LF_IS_HUD(self), NULL);
	if (self->loot == NULL)
		self->loot = lf_quick_loot_new(NULL);
	return self->loot;
}

LfTargetFrame *
lf_hud_get_target_frame(LfHud *self)
{
	g_return_val_if_fail(LF_IS_HUD(self), NULL);
	return self->target;
}

LfPickupFeed *
lf_hud_get_pickup_feed(LfHud *self)
{
	g_return_val_if_fail(LF_IS_HUD(self), NULL);
	return self->feed;
}

LfHitNumbers *
lf_hud_get_hit_numbers(LfHud *self)
{
	g_return_val_if_fail(LF_IS_HUD(self), NULL);
	return self->numbers;
}

LfInteractionWheel *
lf_hud_get_interaction_wheel(LfHud *self)
{
	g_return_val_if_fail(LF_IS_HUD(self), NULL);
	return self->wheel;
}

/* --- the wheel --- */

gboolean
lf_hud_open_wheel(LfHud *self)
{
	LfActivation *activation;

	g_return_val_if_fail(LF_IS_HUD(self), FALSE);

	activation = self->session != NULL ? lf_session_get_activation(self->session) : NULL;
	if (activation == NULL)
		return FALSE;
	lf_interaction_wheel_open(self->wheel, lf_activation_get_mode(activation));
	return TRUE;
}

gboolean
lf_hud_close_wheel(
	LfHud    *self,
	gboolean  apply
){
	g_autofree gchar *text = NULL;
	LfActivation *activation;
	LfActivationMode mode;
	gint index;

	g_return_val_if_fail(LF_IS_HUD(self), FALSE);

	activation = self->session != NULL ? lf_session_get_activation(self->session) : NULL;
	if (!lf_interaction_wheel_close(self->wheel, apply, &mode) || activation == NULL)
		return FALSE;
	lf_activation_set_mode(activation, mode);
	index = lf_interaction_wheel_get_index_of(mode);
	text = g_strdup_printf("%s mode.", index >= 0 ? lf_interaction_wheel_get_label((guint)index) : "Grab");
	lf_session_post_message(self->session, text);
	/* the tooltip's action follows the mode at once */
	g_clear_pointer(&self->raw, lf_world_tooltip_free);
	return TRUE;
}
