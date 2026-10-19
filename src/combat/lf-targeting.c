/*
 * lf-targeting.c - the player's target, focus and auto-attack (tab targeting)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The tab-targeting unit.  The state is ids only (a kind and an id for
 * the target, the last target, the focus, the mouseover and the cast
 * unit); every question about a unit lists the units afresh
 * (lf_targeting_list_units(): the player, the entity manager, the NPC
 * manager, then the sources, then the sources' amendments) and looks the
 * id up, so nothing here holds an entity that a space change or a load
 * replaced.  A few hundred units at most are listed a handful of times
 * per frame.
 *
 * The macro target (#LfMacroRunner, an entity) follows the target both
 * ways: a target that is an entity becomes the macro target, and a
 * macro target set by `/target`, `/assist` or a script becomes the
 * target.  The `syncing` flag keeps the two from echoing.
 */

#include "librefall.h"
#include "combat/lf-combat-private.h"
#include "physics/lf-physics-private.h"
#include "online/lf-world-game-private.h"

#include <math.h>
#include <string.h>

#define TARGETING_DATA_KEY "lf-targeting"

/* a click is a little more forgiving than a blow */
#define PICK_SLACK (0.15f)

/* a unit body when nothing better is known */
#define DEFAULT_RADIUS (0.35f)
#define DEFAULT_HEIGHT (1.8f)

/* auto-face turns this many degrees a second */
#define FACE_DEGREES_PER_SECOND (540.0f)

G_DEFINE_ENUM_TYPE(LfTargetKind, lf_target_kind,
	G_DEFINE_ENUM_VALUE(LF_TARGET_KIND_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_TARGET_KIND_ENTITY, "entity"),
	G_DEFINE_ENUM_VALUE(LF_TARGET_KIND_NPC, "npc"),
	G_DEFINE_ENUM_VALUE(LF_TARGET_KIND_PEER, "peer"))

G_DEFINE_ENUM_TYPE(LfTargetReaction, lf_target_reaction,
	G_DEFINE_ENUM_VALUE(LF_TARGET_REACTION_HOSTILE, "hostile"),
	G_DEFINE_ENUM_VALUE(LF_TARGET_REACTION_NEUTRAL, "neutral"),
	G_DEFINE_ENUM_VALUE(LF_TARGET_REACTION_FRIENDLY, "friendly"))

G_DEFINE_ENUM_TYPE(LfTargetFilter, lf_target_filter,
	G_DEFINE_ENUM_VALUE(LF_TARGET_FILTER_ANY, "any"),
	G_DEFINE_ENUM_VALUE(LF_TARGET_FILTER_HOSTILE, "hostile"),
	G_DEFINE_ENUM_VALUE(LF_TARGET_FILTER_FRIENDLY, "friendly"))

/* ------------------------------------------------------------------ */
/* LfTargetUnit                                                       */

LfTargetUnit *
lf_target_unit_new(
	LfTargetKind kind,
	guint64      id
){
	LfTargetUnit *unit;

	unit = g_new0(LfTargetUnit, 1);
	unit->kind = kind;
	unit->id = id;
	unit->radius = DEFAULT_RADIUS;
	unit->height = DEFAULT_HEIGHT;
	unit->reaction = LF_TARGET_REACTION_NEUTRAL;
	unit->health = -1.0f;
	unit->target_kind = LF_TARGET_KIND_NONE;
	return unit;
}

LfTargetUnit *
lf_target_unit_copy(const LfTargetUnit *unit)
{
	LfTargetUnit *copy;

	g_return_val_if_fail(unit != NULL, NULL);
	copy = (LfTargetUnit *)g_memdup2(unit, sizeof(*unit));
	copy->name = g_strdup(unit->name);
	copy->rank = g_strdup(unit->rank);
	return copy;
}

void
lf_target_unit_free(LfTargetUnit *unit)
{
	if (unit == NULL)
		return;
	g_free(unit->name);
	g_free(unit->rank);
	g_free(unit);
}

G_DEFINE_BOXED_TYPE(LfTargetUnit, lf_target_unit, lf_target_unit_copy, lf_target_unit_free)

void
lf_target_unit_get_centre(
	const LfTargetUnit *unit,
	gfloat             *out
){
	g_return_if_fail(unit != NULL && out != NULL);
	out[0] = unit->position[0];
	out[1] = unit->position[1] + unit->height * 0.5f;
	out[2] = unit->position[2];
}

/* the player is the one unit with this kind and id */
static gboolean
unit_is_player(const LfTargetUnit *unit)
{
	return unit->kind == LF_TARGET_KIND_ENTITY && unit->id == LF_ENTITY_PLAYER_LOAD_ID;
}

gboolean
lf_target_unit_matches(
	const LfTargetUnit *unit,
	LfTargetFilter      filter
){
	g_return_val_if_fail(unit != NULL, FALSE);
	if (unit->dead)
		return FALSE;
	switch (filter) {
	case LF_TARGET_FILTER_HOSTILE:
		return unit->reaction == LF_TARGET_REACTION_HOSTILE;
	case LF_TARGET_FILTER_FRIENDLY:
		return unit->reaction == LF_TARGET_REACTION_FRIENDLY && !unit_is_player(unit);
	case LF_TARGET_FILTER_ANY:
	default:
		return !unit_is_player(unit);
	}
}

/* ------------------------------------------------------------------ */
/* pure geometry                                                      */

/* the horizontal angle between @forward and eye -> point, degrees */
static gdouble
horizontal_angle(
	const gfloat *eye,
	const gfloat *forward,
	const gfloat *point
){
	gdouble fx;
	gdouble fz;
	gdouble dx;
	gdouble dz;
	gdouble fl;
	gdouble dl;
	gdouble cosine;

	fx = forward[0];
	fz = forward[2];
	dx = (gdouble)point[0] - (gdouble)eye[0];
	dz = (gdouble)point[2] - (gdouble)eye[2];
	fl = sqrt(fx * fx + fz * fz);
	dl = sqrt(dx * dx + dz * dz);
	/* straight up or down, or standing inside: in front */
	if (fl < 1e-6 || dl < 1e-6)
		return 0.0;
	cosine = CLAMP((fx * dx + fz * dz) / (fl * dl), -1.0, 1.0);
	return acos(cosine) * 180.0 / G_PI;
}

static gdouble
distance3(
	const gfloat *a,
	const gfloat *b
){
	gdouble dx;
	gdouble dy;
	gdouble dz;

	dx = (gdouble)a[0] - (gdouble)b[0];
	dy = (gdouble)a[1] - (gdouble)b[1];
	dz = (gdouble)a[2] - (gdouble)b[2];
	return sqrt(dx * dx + dy * dy + dz * dz);
}

gdouble
lf_targeting_tab_score(
	const gfloat *eye,
	const gfloat *forward,
	const gfloat *point,
	gdouble      *out_angle
){
	gdouble angle;
	gdouble score;

	g_return_val_if_fail(eye != NULL && forward != NULL && point != NULL, G_MAXDOUBLE);

	angle = horizontal_angle(eye, forward, point);
	if (out_angle != NULL)
		*out_angle = angle;
	score = distance3(eye, point) + angle * LF_TARGETING_ANGLE_WEIGHT;
	/* behind the cone: after everything in front */
	if (angle > LF_TARGETING_TAB_CONE_DEGREES)
		score += 1000.0;
	return score;
}

gboolean
lf_targeting_ray_hits(
	const LfTargetUnit *unit,
	const gfloat       *origin,
	const gfloat       *direction,
	gfloat             *out_distance
){
	gdouble ox;
	gdouble oz;
	gdouble dx;
	gdouble dz;
	gdouble a;
	gdouble b;
	gdouble c;
	gdouble disc;
	gdouble t;
	gdouble r;
	gdouble y;

	g_return_val_if_fail(unit != NULL && origin != NULL && direction != NULL, FALSE);

	/* --- the circle of the cylinder in the horizontal plane --- */
	r = (gdouble)unit->radius + PICK_SLACK;
	ox = (gdouble)origin[0] - (gdouble)unit->position[0];
	oz = (gdouble)origin[2] - (gdouble)unit->position[2];
	dx = direction[0];
	dz = direction[2];
	a = dx * dx + dz * dz;
	c = ox * ox + oz * oz - r * r;
	if (a < 1e-9) {
		/* straight up or down: inside the circle or not at all */
		if (c > 0.0)
			return FALSE;
		t = 0.0;
	} else {
		b = 2.0 * (ox * dx + oz * dz);
		disc = b * b - 4.0 * a * c;
		if (disc < 0.0)
			return FALSE;
		t = (-b - sqrt(disc)) / (2.0 * a);
		/* the origin inside the circle: where it leaves counts */
		if (t < 0.0)
			t = c <= 0.0 ? 0.0 : (-b + sqrt(disc)) / (2.0 * a);
		if (t < 0.0)
			return FALSE;
	}

	/* --- between the feet and the head there --- */
	y = (gdouble)origin[1] + (gdouble)direction[1] * t;
	if (y < (gdouble)unit->position[1] - PICK_SLACK ||
	    y > (gdouble)unit->position[1] + (gdouble)unit->height + PICK_SLACK) {
		gdouble ty;
		gdouble top;

		/* the ray may enter through the top or the bottom instead */
		if (fabs((gdouble)direction[1]) < 1e-9)
			return FALSE;
		top = y > (gdouble)unit->position[1] + (gdouble)unit->height
		      ? (gdouble)unit->position[1] + (gdouble)unit->height : (gdouble)unit->position[1];
		ty = (top - (gdouble)origin[1]) / (gdouble)direction[1];
		if (ty < 0.0)
			return FALSE;
		ox = (gdouble)origin[0] + dx * ty - (gdouble)unit->position[0];
		oz = (gdouble)origin[2] + dz * ty - (gdouble)unit->position[2];
		if (ox * ox + oz * oz > r * r)
			return FALSE;
		t = ty;
	}
	if (out_distance != NULL)
		*out_distance = (gfloat)t;
	return TRUE;
}

gboolean
lf_targeting_screen_ray(
	const gfloat *eye,
	const gfloat *target,
	gfloat        fovy,
	gint          width,
	gint          height,
	gfloat        x,
	gfloat        y,
	gfloat       *out_direction
){
	gdouble f[3];
	gdouble r[3];
	gdouble u[3];
	gdouble length;
	gdouble half;
	gdouble aspect;
	gdouble nx;
	gdouble ny;
	gdouble d[3];
	guint k;

	g_return_val_if_fail(eye != NULL && target != NULL && out_direction != NULL, FALSE);
	if (width <= 0 || height <= 0 || !(fovy > 0.0f) || fovy >= 180.0f)
		return FALSE;

	/* --- the camera's basis: forward, right, up (world up is +Y) --- */
	for (k = 0; k < 3; k++)
		f[k] = (gdouble)target[k] - (gdouble)eye[k];
	length = sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
	if (length < 1e-9)
		return FALSE;
	for (k = 0; k < 3; k++)
		f[k] /= length;
	/* right = forward x up */
	r[0] = -f[2];
	r[1] = 0.0;
	r[2] = f[0];
	length = sqrt(r[0] * r[0] + r[2] * r[2]);
	if (length < 1e-9)
		return FALSE;
	r[0] /= length;
	r[2] /= length;
	/* up = right x forward */
	u[0] = r[1] * f[2] - r[2] * f[1];
	u[1] = r[2] * f[0] - r[0] * f[2];
	u[2] = r[0] * f[1] - r[1] * f[0];

	/* --- the pixel on the image plane at distance 1 --- */
	half = tan((gdouble)fovy * G_PI / 360.0);
	aspect = (gdouble)width / (gdouble)height;
	nx = (2.0 * ((gdouble)x + 0.5) / (gdouble)width - 1.0) * half * aspect;
	ny = (1.0 - 2.0 * ((gdouble)y + 0.5) / (gdouble)height) * half;
	for (k = 0; k < 3; k++)
		d[k] = f[k] + r[k] * nx + u[k] * ny;
	length = sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
	for (k = 0; k < 3; k++)
		out_direction[k] = (gfloat)(d[k] / length);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* LfTargeting                                                        */

typedef struct {
	guint               id;
	gchar              *owner;
	LfTargetSourceFunc  list;
	LfTargetAmendFunc   amend;
	gpointer            data;
	GDestroyNotify      destroy;
	gboolean            late;     /* amends after the others */
} Source;

typedef struct {
	LfTargetKind kind;
	guint64      id;
} Ref;

/*
 * What the option's keys moved, kept on the configuration (object data,
 * KEY_STATE_KEY) so every session over the same configuration (a load
 * makes a new one) sees one state: applied once, given back once.
 */
typedef struct {
	gboolean    applied;
	GHashTable *saved;   /* action -> GStrv before (NULL: unbound) */
	GHashTable *set;     /* action -> GStrv the option set */
	GPtrArray  *notes;   /* gchar* */
} KeyState;

#define KEY_STATE_KEY "lf-targeting-keys"

static void
key_state_free(gpointer data)
{
	KeyState *state;

	state = (KeyState *)data;
	g_hash_table_unref(state->saved);
	g_hash_table_unref(state->set);
	g_ptr_array_unref(state->notes);
	g_free(state);
}

/* the configuration's key state, made on first use */
static KeyState *
key_state_for(LfConfig *config)
{
	KeyState *state;

	state = (KeyState *)g_object_get_data(G_OBJECT(config), KEY_STATE_KEY);
	if (state != NULL)
		return state;
	state = g_new0(KeyState, 1);
	state->saved = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)g_strfreev);
	state->set = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)g_strfreev);
	state->notes = g_ptr_array_new_with_free_func(g_free);
	g_object_set_data_full(G_OBJECT(config), KEY_STATE_KEY, state, key_state_free);
	return state;
}

struct _LfTargeting {
	GObject        parent_instance;

	LfSession     *session;     /* weak pointer */
	LfHookBus     *hooks;       /* owned, nullable */
	GArray        *hook_ids;    /* guint */
	LfMacroRunner *runner;      /* weak pointer */
	gulong         runner_id;
	GArray        *sources;     /* Source */
	guint          next_source;

	Ref            target;
	Ref            last;
	Ref            focus;
	Ref            mouseover;
	Ref            cast;
	gdouble        cast_left;

	gboolean       attacking;
	gchar         *stop_reason;
	guint          swings;
	gboolean       syncing;

	/* the keys of the option (lf_targeting_apply_keys()) */
	LfConfig      *key_config;  /* owned */
	KeyState      *keys;        /* the configuration's (object data) */
	gulong         notify_id;
};

G_DEFINE_FINAL_TYPE(LfTargeting, lf_targeting, G_TYPE_OBJECT)

enum {
	SIGNAL_TARGET_CHANGED,
	SIGNAL_FOCUS_CHANGED,
	SIGNAL_ATTACK_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
source_clear(gpointer data)
{
	Source *source;

	source = (Source *)data;
	if (source->destroy != NULL && source->data != NULL)
		source->destroy(source->data);
	g_free(source->owner);
}

static void
detach_runner(LfTargeting *self)
{
	if (self->runner == NULL)
		return;
	if (self->runner_id != 0)
		g_signal_handler_disconnect(self->runner, self->runner_id);
	self->runner_id = 0;
	lf_macro_runner_unregister_owner(self->runner, LF_TARGETING_OWNER);
	g_object_remove_weak_pointer(G_OBJECT(self->runner), (gpointer *)&self->runner);
	self->runner = NULL;
}

static void
lf_targeting_dispose(GObject *object)
{
	LfTargeting *self;
	guint i;

	self = LF_TARGETING(object);
	if (self->hooks != NULL) {
		for (i = 0; i < self->hook_ids->len; i++)
			lf_hook_bus_disconnect(self->hooks, g_array_index(self->hook_ids, guint, i));
	}
	g_array_set_size(self->hook_ids, 0);
	g_clear_object(&self->hooks);
	detach_runner(self);
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	g_array_set_size(self->sources, 0);
	if (self->key_config != NULL && self->notify_id != 0)
		g_signal_handler_disconnect(self->key_config, self->notify_id);
	self->notify_id = 0;
	g_clear_object(&self->key_config);
	G_OBJECT_CLASS(lf_targeting_parent_class)->dispose(object);
}

static void
lf_targeting_finalize(GObject *object)
{
	LfTargeting *self;

	self = LF_TARGETING(object);
	g_array_unref(self->hook_ids);
	g_array_unref(self->sources);
	g_free(self->stop_reason);
	G_OBJECT_CLASS(lf_targeting_parent_class)->finalize(object);
}

static void
lf_targeting_class_init(LfTargetingClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_targeting_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_targeting_finalize;

	/* LfTargeting::target-changed (documented in lf-targeting.h) */
	signals[SIGNAL_TARGET_CHANGED] = g_signal_new("target-changed", G_TYPE_FROM_CLASS(klass),
	                                              G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                              G_TYPE_NONE, 0);
	/* LfTargeting::focus-changed */
	signals[SIGNAL_FOCUS_CHANGED] = g_signal_new("focus-changed", G_TYPE_FROM_CLASS(klass),
	                                             G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                             G_TYPE_NONE, 0);
	/* LfTargeting::attack-changed */
	signals[SIGNAL_ATTACK_CHANGED] = g_signal_new("attack-changed", G_TYPE_FROM_CLASS(klass),
	                                              G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                              G_TYPE_NONE, 1, G_TYPE_BOOLEAN);
}

static void
lf_targeting_init(LfTargeting *self)
{
	self->hook_ids = g_array_new(FALSE, FALSE, sizeof(guint));
	self->sources = g_array_new(FALSE, TRUE, sizeof(Source));
	g_array_set_clear_func(self->sources, source_clear);
	self->next_source = 1;
}

LfSession *
lf_targeting_get_session(LfTargeting *self)
{
	g_return_val_if_fail(LF_IS_TARGETING(self), NULL);
	return self->session;
}

/* a boolean option of the session's configuration */
static gboolean
config_flag(
	LfTargeting *self,
	const gchar *name
){
	gboolean value;

	if (self->session == NULL || lf_session_get_config(self->session) == NULL)
		return FALSE;
	value = FALSE;
	g_object_get(lf_session_get_config(self->session), name, &value, NULL);
	return value;
}

gboolean
lf_targeting_is_enabled(LfTargeting *self)
{
	g_return_val_if_fail(LF_IS_TARGETING(self), FALSE);
	return config_flag(self, "combat-tab-targeting");
}

static void
post(
	LfTargeting *self,
	const gchar *text
){
	if (self->session != NULL && text != NULL)
		lf_session_post_message(self->session, text);
}

/* ------------------------------------------------------------------ */
/* sources                                                            */

guint
lf_targeting_add_source(
	LfTargeting        *self,
	const gchar        *owner,
	LfTargetSourceFunc  list_func,
	LfTargetAmendFunc   amend_func,
	gpointer            user_data,
	GDestroyNotify      destroy
){
	Source source;

	g_return_val_if_fail(LF_IS_TARGETING(self), 0);

	memset(&source, 0, sizeof(source));
	source.id = self->next_source++;
	source.owner = g_strdup(owner);
	source.list = list_func;
	source.amend = amend_func;
	source.data = user_data;
	source.destroy = destroy;
	g_array_append_val(self->sources, source);
	return source.id;
}

void
lf_targeting_set_source_late(
	LfTargeting *self,
	guint        id,
	gboolean     late
){
	guint i;

	g_return_if_fail(LF_IS_TARGETING(self));
	for (i = 0; i < self->sources->len; i++)
		if (g_array_index(self->sources, Source, i).id == id)
			g_array_index(self->sources, Source, i).late = late;
}

gboolean
lf_targeting_remove_source(
	LfTargeting *self,
	guint        id
){
	guint i;

	g_return_val_if_fail(LF_IS_TARGETING(self), FALSE);
	for (i = 0; i < self->sources->len; i++) {
		if (g_array_index(self->sources, Source, i).id == id) {
			g_array_remove_index(self->sources, i);
			return TRUE;
		}
	}
	return FALSE;
}

guint
lf_targeting_remove_owner(
	LfTargeting *self,
	const gchar *owner
){
	guint removed;
	guint i;

	g_return_val_if_fail(LF_IS_TARGETING(self), 0);
	g_return_val_if_fail(owner != NULL, 0);
	removed = 0;
	for (i = self->sources->len; i > 0; i--) {
		if (g_strcmp0(g_array_index(self->sources, Source, i - 1).owner, owner) == 0) {
			g_array_remove_index(self->sources, i - 1);
			removed++;
		}
	}
	return removed;
}

/* ------------------------------------------------------------------ */
/* the units                                                          */

/* how an entity stands toward the player */
static LfTargetReaction
entity_reaction(LfEntity *entity)
{
	if (LF_IS_PLAYER(entity))
		return LF_TARGET_REACTION_FRIENDLY;
	if (LF_IS_ENEMY(entity)) {
		if (lf_enemy_is_defender(LF_ENEMY(entity)))
			return LF_TARGET_REACTION_FRIENDLY;
		if (lf_enemy_is_hostile(LF_ENEMY(entity)))
			return LF_TARGET_REACTION_HOSTILE;
	}
	if (lf_entity_get_team(entity) == LF_MOBILE_TEAM_PLAYER_ALLY)
		return LF_TARGET_REACTION_FRIENDLY;
	return LF_TARGET_REACTION_NEUTRAL;
}

static LfTargetUnit *
entity_unit(LfEntity *entity)
{
	LfTargetUnit *unit;
	gint max;

	unit = lf_target_unit_new(LF_TARGET_KIND_ENTITY,
	                          LF_IS_PLAYER(entity) ? LF_ENTITY_PLAYER_LOAD_ID : lf_entity_get_load_id(entity));
	unit->name = g_strdup(lf_entity_get_name(entity));
	lf_entity_get_position(entity, unit->position);
	unit->radius = LF_ENEMY_AI_RADIUS;
	unit->height = LF_MELEE_TARGET_HEIGHT;
	unit->reaction = entity_reaction(entity);
	unit->dead = lf_entity_is_dead(entity) || lf_entity_get_health(entity) <= 0;
	unit->member = LF_IS_PLAYER(entity);
	max = lf_entity_get_max_health(entity);
	unit->health = max > 0 ? CLAMP((gfloat)lf_entity_get_health(entity) / (gfloat)max, 0.0f, 1.0f) : -1.0f;
	unit->level = lf_entity_get_level(entity);
	if (LF_IS_ENEMY(entity)) {
		LfEnemyAi *ai;
		LfEntity *aimed;

		if (lf_enemy_get_rank(LF_ENEMY(entity)) != LF_FOE_RANK_PLAIN)
			unit->rank = g_strdup(lf_foe_rank_get_label(lf_enemy_get_rank(LF_ENEMY(entity))));
		/* target-of-target: what the foe's mind chases */
		ai = lf_enemy_get_ai(LF_ENEMY(entity));
		aimed = ai != NULL ? lf_enemy_ai_get_target(ai) : NULL;
		if (aimed != NULL && aimed != entity) {
			unit->target_kind = LF_TARGET_KIND_ENTITY;
			unit->target_id = LF_IS_PLAYER(aimed) ? LF_ENTITY_PLAYER_LOAD_ID : lf_entity_get_load_id(aimed);
		}
	}
	return unit;
}

GPtrArray *
lf_targeting_list_units(LfTargeting *self)
{
	GPtrArray *units;
	LfEntityManager *entities;
	LfNpcManager *npcs;
	LfPlayer *player;
	guint pass;
	guint i;

	g_return_val_if_fail(LF_IS_TARGETING(self), NULL);

	units = g_ptr_array_new_with_free_func((GDestroyNotify)lf_target_unit_free);
	if (self->session == NULL)
		return units;

	/* --- the player, then the entities --- */
	player = lf_session_get_player(self->session);
	if (player != NULL)
		g_ptr_array_add(units, entity_unit(LF_ENTITY(player)));
	entities = lf_session_get_entities(self->session);
	for (i = 0; entities != NULL && i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity;

		entity = lf_entity_manager_get_entity(entities, i);
		if (entity == NULL || LF_IS_PLAYER(entity) || lf_entity_get_load_id(entity) == LF_ENTITY_PLAYER_LOAD_ID)
			continue;
		g_ptr_array_add(units, entity_unit(entity));
	}

	/* --- the people of the space --- */
	npcs = lf_session_get_npcs(self->session);
	for (i = 0; npcs != NULL && i < lf_npc_manager_get_count(npcs); i++) {
		LfTargetUnit *unit;
		LfNpc *npc;

		npc = lf_npc_manager_get_npc(npcs, i);
		if (npc == NULL)
			continue;
		unit = lf_target_unit_new(LF_TARGET_KIND_NPC, lf_npc_get_load_id(npc));
		unit->name = g_strdup(lf_npc_get_name(npc));
		lf_npc_get_position(npc, unit->position);
		unit->dead = lf_npc_is_dead(npc);
		g_ptr_array_add(units, unit);
	}

	/* --- the sources' units, then their amendments --- */
	for (i = 0; i < self->sources->len; i++) {
		Source *source;

		source = &g_array_index(self->sources, Source, i);
		if (source->list != NULL)
			source->list(self, units, source->data);
	}
	/* the late ones see what the others amended (realm ids) */
	for (pass = 0; pass < 2; pass++) {
		for (i = 0; i < self->sources->len; i++) {
			Source *source;
			guint k;

			source = &g_array_index(self->sources, Source, i);
			if (source->amend == NULL || source->late != (pass == 1))
				continue;
			for (k = 0; k < units->len; k++)
				source->amend(self, (LfTargetUnit *)g_ptr_array_index(units, k), source->data);
		}
	}
	return units;
}

/* the unit of @kind and @id in @units (transfer none) */
static LfTargetUnit *
find_in(
	GPtrArray    *units,
	LfTargetKind  kind,
	guint64       id
){
	guint i;

	if (kind == LF_TARGET_KIND_NONE)
		return NULL;
	for (i = 0; i < units->len; i++) {
		LfTargetUnit *unit;

		unit = (LfTargetUnit *)g_ptr_array_index(units, i);
		if (unit->kind == kind && unit->id == id)
			return unit;
	}
	return NULL;
}

/*
 * The unit of the realm's entity @realm_id among @units (transfer none).
 * A foe of a realm-run room goes through the world game's one map of
 * realm ids to puppets (lf_world_game_find_body(), the same lookup
 * lf_multibox_assist() uses), so the targeting and the group's /assist
 * always land on the same body; the other players (peers) carry their
 * realm id themselves.
 */
static LfTargetUnit *
find_realm_in(
	LfTargeting *self,
	GPtrArray   *units,
	guint64      realm_id
){
	LfEntity *body;
	guint i;

	if (realm_id == 0)
		return NULL;
	body = self->session != NULL ? lf_world_game_find_body(self->session, realm_id) : NULL;
	if (body != NULL) {
		LfTargetUnit *unit;

		unit = find_in(units, LF_TARGET_KIND_ENTITY, lf_entity_get_load_id(body));
		if (unit != NULL)
			return unit;
	}
	for (i = 0; i < units->len; i++) {
		LfTargetUnit *candidate;

		candidate = (LfTargetUnit *)g_ptr_array_index(units, i);
		if (candidate->realm_id == realm_id)
			return candidate;
	}
	return NULL;
}

/* what @unit targets among @units (transfer none): by kind and id, else
 * by the realm's id */
static LfTargetUnit *
find_target_of(
	LfTargeting        *self,
	GPtrArray          *units,
	const LfTargetUnit *unit
){
	LfTargetUnit *of;

	if (unit == NULL)
		return NULL;
	of = find_in(units, unit->target_kind, unit->target_id);
	if (of != NULL || unit->target_realm_id == 0)
		return of;
	return find_realm_in(self, units, unit->target_realm_id);
}

LfTargetUnit *
lf_targeting_find_unit(
	LfTargeting  *self,
	LfTargetKind  kind,
	guint64       id
){
	g_autoptr(GPtrArray) units = NULL;
	LfTargetUnit *unit;

	g_return_val_if_fail(LF_IS_TARGETING(self), NULL);
	if (kind == LF_TARGET_KIND_NONE)
		return NULL;
	units = lf_targeting_list_units(self);
	unit = find_in(units, kind, id);
	return unit != NULL ? lf_target_unit_copy(unit) : NULL;
}

LfTargetUnit *
lf_targeting_find_realm_unit(
	LfTargeting *self,
	guint64      realm_id
){
	g_autoptr(GPtrArray) units = NULL;
	LfTargetUnit *unit;

	g_return_val_if_fail(LF_IS_TARGETING(self), NULL);
	if (realm_id == 0)
		return NULL;
	units = lf_targeting_list_units(self);
	unit = find_realm_in(self, units, realm_id);
	return unit != NULL ? lf_target_unit_copy(unit) : NULL;
}

/* ------------------------------------------------------------------ */
/* the player's view                                                  */

/* the eye and the view direction; FALSE without a player */
static gboolean
player_view(
	LfTargeting *self,
	gfloat      *eye,
	gfloat      *forward
){
	if (self->session == NULL)
		return FALSE;
	return lf_session_get_player_ray(self->session, eye, forward);
}

/* the collision world sight is checked against (nullable) */
static LfCollisionWorld *
collision_of(LfTargeting *self)
{
	LfPlayerMotor *motor;

	motor = self->session != NULL ? lf_session_get_player_motor(self->session) : NULL;
	return motor != NULL ? lf_player_motor_get_collision_world(motor) : NULL;
}

/* no wall between @eye and @point */
static gboolean
sees(
	LfTargeting  *self,
	const gfloat *eye,
	const gfloat *point
){
	LfCollisionWorld *collision;
	LfCollisionHit hit;
	gfloat dir[3];
	gfloat length;

	collision = collision_of(self);
	if (collision == NULL)
		return TRUE;
	dir[0] = point[0] - eye[0];
	dir[1] = point[1] - eye[1];
	dir[2] = point[2] - eye[2];
	length = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
	if (length < 1e-4f)
		return TRUE;
	dir[0] /= length;
	dir[1] /= length;
	dir[2] /= length;
	if (!lf_collision_world_raycast_solid(collision, eye, dir, length, &hit))
		return TRUE;
	return hit.distance >= length - 0.05f;
}

/* ------------------------------------------------------------------ */
/* the target                                                         */

static gboolean
ref_equal(
	const Ref    *ref,
	LfTargetKind  kind,
	guint64       id
){
	return ref->kind == kind && (kind == LF_TARGET_KIND_NONE || ref->id == id);
}

/* the macro target follows an entity target (none for the others) */
static void
sync_runner(
	LfTargeting  *self,
	LfTargetKind  kind,
	guint64       id
){
	LfEntityManager *entities;
	LfEntity *entity;

	if (self->runner == NULL || self->session == NULL)
		return;
	entity = NULL;
	if (kind == LF_TARGET_KIND_ENTITY) {
		entities = lf_session_get_entities(self->session);
		if (id == LF_ENTITY_PLAYER_LOAD_ID && lf_session_get_player(self->session) != NULL)
			entity = LF_ENTITY(lf_session_get_player(self->session));
		else if (entities != NULL)
			entity = lf_entity_manager_find(entities, id);
	}
	/* a peer or a person: the macro target is left alone when it is none
	 * already (the multibox's party target hangs off a cleared one) */
	if (entity == NULL && lf_macro_runner_get_target(self->runner) == NULL)
		return;
	self->syncing = TRUE;
	lf_macro_runner_set_target(self->runner, entity);
	self->syncing = FALSE;
}

/* the new target without checks; the old one becomes the last */
static void
assign_target(
	LfTargeting  *self,
	LfTargetKind  kind,
	guint64       id,
	gboolean      sync
){
	if (ref_equal(&self->target, kind, id))
		return;
	if (self->target.kind != LF_TARGET_KIND_NONE)
		self->last = self->target;
	self->target.kind = kind;
	self->target.id = kind != LF_TARGET_KIND_NONE ? id : 0;
	if (self->attacking)
		lf_targeting_stop_attack(self, kind == LF_TARGET_KIND_NONE ? "cleared" : "changed");
	if (sync)
		sync_runner(self, kind, id);
	g_signal_emit(self, signals[SIGNAL_TARGET_CHANGED], 0);
}

gboolean
lf_targeting_set_target(
	LfTargeting  *self,
	LfTargetKind  kind,
	guint64       id
){
	g_autoptr(LfTargetUnit) unit = NULL;

	g_return_val_if_fail(LF_IS_TARGETING(self), FALSE);

	if (kind == LF_TARGET_KIND_NONE) {
		assign_target(self, LF_TARGET_KIND_NONE, 0, TRUE);
		return TRUE;
	}
	unit = lf_targeting_find_unit(self, kind, id);
	if (unit == NULL)
		return FALSE;
	assign_target(self, kind, id, TRUE);
	return TRUE;
}

gboolean
lf_targeting_clear_target(LfTargeting *self)
{
	gboolean had;

	g_return_val_if_fail(LF_IS_TARGETING(self), FALSE);
	had = self->target.kind != LF_TARGET_KIND_NONE;
	if (self->attacking)
		lf_targeting_stop_attack(self, "cleared");
	assign_target(self, LF_TARGET_KIND_NONE, 0, TRUE);
	return had;
}

gboolean
lf_targeting_get_target(
	LfTargeting  *self,
	LfTargetKind *kind,
	guint64      *id
){
	g_return_val_if_fail(LF_IS_TARGETING(self), FALSE);
	if (kind != NULL)
		*kind = self->target.kind;
	if (id != NULL)
		*id = self->target.id;
	return self->target.kind != LF_TARGET_KIND_NONE;
}

LfTargetUnit *
lf_targeting_get_target_unit(LfTargeting *self)
{
	g_return_val_if_fail(LF_IS_TARGETING(self), NULL);
	return lf_targeting_find_unit(self, self->target.kind, self->target.id);
}

LfTargetUnit *
lf_targeting_get_target_of_target(LfTargeting *self)
{
	g_autoptr(GPtrArray) units = NULL;
	LfTargetUnit *target;
	LfTargetUnit *of;

	g_return_val_if_fail(LF_IS_TARGETING(self), NULL);
	units = lf_targeting_list_units(self);
	target = find_in(units, self->target.kind, self->target.id);
	if (target == NULL)
		return NULL;
	of = find_target_of(self, units, target);
	return of != NULL ? lf_target_unit_copy(of) : NULL;
}

gboolean
lf_targeting_target_last(LfTargeting *self)
{
	Ref last;

	g_return_val_if_fail(LF_IS_TARGETING(self), FALSE);
	last = self->last;
	if (last.kind == LF_TARGET_KIND_NONE)
		return FALSE;
	return lf_targeting_set_target(self, last.kind, last.id);
}

/* --- Tab --- */

typedef struct {
	LfTargetUnit *unit;
	gdouble       score;
} Scored;

static gint
compare_scored(
	gconstpointer a,
	gconstpointer b
){
	const Scored *x;
	const Scored *y;

	x = (const Scored *)a;
	y = (const Scored *)b;
	if (x->score < y->score)
		return -1;
	if (x->score > y->score)
		return 1;
	/* ties: the lower id first, so the order is stable */
	if (x->unit->id < y->unit->id)
		return -1;
	return x->unit->id > y->unit->id ? 1 : 0;
}

GPtrArray *
lf_targeting_order(
	LfTargeting    *self,
	LfTargetFilter  filter
){
	g_autoptr(GPtrArray) units = NULL;
	g_autoptr(GArray) scored = NULL;
	GPtrArray *order;
	gfloat eye[3];
	gfloat forward[3];
	guint i;

	g_return_val_if_fail(LF_IS_TARGETING(self), NULL);

	order = g_ptr_array_new_with_free_func((GDestroyNotify)lf_target_unit_free);
	if (!player_view(self, eye, forward))
		return order;
	units = lf_targeting_list_units(self);
	scored = g_array_new(FALSE, FALSE, sizeof(Scored));
	for (i = 0; i < units->len; i++) {
		LfTargetUnit *unit;
		Scored entry;
		gfloat centre[3];

		unit = (LfTargetUnit *)g_ptr_array_index(units, i);
		if (!lf_target_unit_matches(unit, filter))
			continue;
		lf_target_unit_get_centre(unit, centre);
		if (distance3(eye, centre) > LF_TARGETING_TAB_RANGE)
			continue;
		if (!sees(self, eye, centre))
			continue;
		entry.unit = unit;
		entry.score = lf_targeting_tab_score(eye, forward, centre, NULL);
		g_array_append_val(scored, entry);
	}
	g_array_sort(scored, compare_scored);
	for (i = 0; i < scored->len; i++)
		g_ptr_array_add(order, lf_target_unit_copy(g_array_index(scored, Scored, i).unit));
	return order;
}

gboolean
lf_targeting_cycle(
	LfTargeting    *self,
	LfTargetFilter  filter,
	gboolean        backwards
){
	g_autoptr(GPtrArray) order = NULL;
	LfTargetUnit *next;
	guint i;

	g_return_val_if_fail(LF_IS_TARGETING(self), FALSE);

	order = lf_targeting_order(self, filter);
	if (order->len == 0)
		return FALSE;
	/* --- where the target is in the order --- */
	for (i = 0; i < order->len; i++) {
		LfTargetUnit *unit;

		unit = (LfTargetUnit *)g_ptr_array_index(order, i);
		if (ref_equal(&self->target, unit->kind, unit->id))
			break;
	}
	if (i == order->len)
		next = (LfTargetUnit *)g_ptr_array_index(order, backwards ? order->len - 1 : 0);
	else if (backwards)
		next = (LfTargetUnit *)g_ptr_array_index(order, i == 0 ? order->len - 1 : i - 1);
	else
		next = (LfTargetUnit *)g_ptr_array_index(order, (i + 1) % order->len);
	assign_target(self, next->kind, next->id, TRUE);
	return TRUE;
}

/* --- picking --- */

LfTargetUnit *
lf_targeting_pick(
	LfTargeting  *self,
	const gfloat *origin,
	const gfloat *direction
){
	g_autoptr(GPtrArray) units = NULL;
	LfTargetUnit *best;
	gfloat best_distance;
	guint i;

	g_return_val_if_fail(LF_IS_TARGETING(self), NULL);
	g_return_val_if_fail(origin != NULL && direction != NULL, NULL);

	units = lf_targeting_list_units(self);
	best = NULL;
	best_distance = (gfloat)LF_TARGETING_PICK_RANGE;
	for (i = 0; i < units->len; i++) {
		LfTargetUnit *unit;
		gfloat distance;

		unit = (LfTargetUnit *)g_ptr_array_index(units, i);
		if (unit_is_player(unit) || unit->dead)
			continue;
		if (!lf_targeting_ray_hits(unit, origin, direction, &distance) || distance > best_distance)
			continue;
		best = unit;
		best_distance = distance;
	}
	if (best == NULL)
		return NULL;
	/* a wall before the unit takes the click */
	{
		gfloat at[3];

		at[0] = origin[0] + direction[0] * best_distance;
		at[1] = origin[1] + direction[1] * best_distance;
		at[2] = origin[2] + direction[2] * best_distance;
		if (!sees(self, origin, at))
			return NULL;
	}
	return lf_target_unit_copy(best);
}

gboolean
lf_targeting_click(
	LfTargeting  *self,
	const gfloat *origin,
	const gfloat *direction
){
	g_autoptr(LfTargetUnit) unit = NULL;
	gfloat eye[3];
	gfloat dir[3];

	g_return_val_if_fail(LF_IS_TARGETING(self), FALSE);

	if (origin == NULL || direction == NULL) {
		if (!player_view(self, eye, dir))
			return FALSE;
		origin = eye;
		direction = dir;
	}
	unit = lf_targeting_pick(self, origin, direction);
	if (unit == NULL || ref_equal(&self->target, unit->kind, unit->id))
		return FALSE;
	assign_target(self, unit->kind, unit->id, TRUE);
	return TRUE;
}

LfTargetUnit *
lf_targeting_get_mouseover_unit(LfTargeting *self)
{
	g_return_val_if_fail(LF_IS_TARGETING(self), NULL);
	return lf_targeting_find_unit(self, self->mouseover.kind, self->mouseover.id);
}

/* ------------------------------------------------------------------ */
/* the focus                                                          */

static void
assign_focus(
	LfTargeting  *self,
	LfTargetKind  kind,
	guint64       id
){
	if (ref_equal(&self->focus, kind, id))
		return;
	self->focus.kind = kind;
	self->focus.id = kind != LF_TARGET_KIND_NONE ? id : 0;
	g_signal_emit(self, signals[SIGNAL_FOCUS_CHANGED], 0);
}

gboolean
lf_targeting_set_focus(
	LfTargeting  *self,
	LfTargetKind  kind,
	guint64       id
){
	g_autoptr(LfTargetUnit) unit = NULL;

	g_return_val_if_fail(LF_IS_TARGETING(self), FALSE);
	if (kind == LF_TARGET_KIND_NONE) {
		assign_focus(self, LF_TARGET_KIND_NONE, 0);
		return TRUE;
	}
	unit = lf_targeting_find_unit(self, kind, id);
	if (unit == NULL)
		return FALSE;
	assign_focus(self, kind, id);
	return TRUE;
}

gboolean
lf_targeting_focus_target(LfTargeting *self)
{
	g_return_val_if_fail(LF_IS_TARGETING(self), FALSE);
	if (self->target.kind == LF_TARGET_KIND_NONE)
		return FALSE;
	return lf_targeting_set_focus(self, self->target.kind, self->target.id);
}

gboolean
lf_targeting_clear_focus(LfTargeting *self)
{
	gboolean had;

	g_return_val_if_fail(LF_IS_TARGETING(self), FALSE);
	had = self->focus.kind != LF_TARGET_KIND_NONE;
	assign_focus(self, LF_TARGET_KIND_NONE, 0);
	return had;
}

gboolean
lf_targeting_get_focus(
	LfTargeting  *self,
	LfTargetKind *kind,
	guint64      *id
){
	g_return_val_if_fail(LF_IS_TARGETING(self), FALSE);
	if (kind != NULL)
		*kind = self->focus.kind;
	if (id != NULL)
		*id = self->focus.id;
	return self->focus.kind != LF_TARGET_KIND_NONE;
}

LfTargetUnit *
lf_targeting_get_focus_unit(LfTargeting *self)
{
	g_return_val_if_fail(LF_IS_TARGETING(self), NULL);
	return lf_targeting_find_unit(self, self->focus.kind, self->focus.id);
}

gboolean
lf_targeting_target_focus(LfTargeting *self)
{
	g_return_val_if_fail(LF_IS_TARGETING(self), FALSE);
	if (self->focus.kind == LF_TARGET_KIND_NONE)
		return FALSE;
	return lf_targeting_set_target(self, self->focus.kind, self->focus.id);
}

/* ------------------------------------------------------------------ */
/* resolving macro units                                              */

/* "party1" .. "party4": the slot, 0 for none */
static gint
party_slot_of(const gchar *token)
{
	guint64 slot;

	if (g_ascii_strncasecmp(token, "party", 5) != 0 ||
	    !g_ascii_string_to_unsigned(token + 5, 10, 1, 4, &slot, NULL))
		return 0;
	return (gint)slot;
}

LfTargetUnit *
lf_targeting_resolve(
	LfTargeting *self,
	const gchar *token
){
	g_autoptr(GPtrArray) units = NULL;
	g_autofree gchar *wanted = NULL;
	LfTargetUnit *unit;
	LfTargetUnit *best;
	gdouble best_distance;
	gfloat feet[3];
	gint slot;
	guint i;

	g_return_val_if_fail(LF_IS_TARGETING(self), NULL);
	if (token == NULL || *token == '\0')
		return NULL;

	units = lf_targeting_list_units(self);
	/* --- the slots --- */
	if (g_ascii_strcasecmp(token, "target") == 0)
		unit = find_in(units, self->target.kind, self->target.id);
	else if (g_ascii_strcasecmp(token, "focus") == 0)
		unit = find_in(units, self->focus.kind, self->focus.id);
	else if (g_ascii_strcasecmp(token, "mouseover") == 0)
		unit = find_in(units, self->mouseover.kind, self->mouseover.id);
	else if (g_ascii_strcasecmp(token, "player") == 0 || g_ascii_strcasecmp(token, "self") == 0)
		unit = find_in(units, LF_TARGET_KIND_ENTITY, LF_ENTITY_PLAYER_LOAD_ID);
	else if (g_ascii_strcasecmp(token, "targettarget") == 0 || g_ascii_strcasecmp(token, "focustarget") == 0) {
		const Ref *of;

		of = g_ascii_strcasecmp(token, "targettarget") == 0 ? &self->target : &self->focus;
		unit = find_in(units, of->kind, of->id);
		unit = find_target_of(self, units, unit);
	} else if ((slot = party_slot_of(token)) > 0) {
		unit = NULL;
		for (i = 0; i < units->len && unit == NULL; i++) {
			if (((LfTargetUnit *)g_ptr_array_index(units, i))->party_slot == slot)
				unit = (LfTargetUnit *)g_ptr_array_index(units, i);
		}
	} else {
		/* --- a name: the nearest living unit whose name holds it --- */
		wanted = g_utf8_casefold(token, -1);
		best = NULL;
		best_distance = G_MAXDOUBLE;
		memset(feet, 0, sizeof(feet));
		if (self->session != NULL)
			lf_session_get_player_position(self->session, feet);
		for (i = 0; i < units->len; i++) {
			g_autofree gchar *folded = NULL;
			LfTargetUnit *candidate;
			gdouble distance;

			candidate = (LfTargetUnit *)g_ptr_array_index(units, i);
			if (candidate->name == NULL || candidate->dead || unit_is_player(candidate))
				continue;
			folded = g_utf8_casefold(candidate->name, -1);
			if (strstr(folded, wanted) == NULL)
				continue;
			distance = distance3(feet, candidate->position);
			if (distance < best_distance) {
				best = candidate;
				best_distance = distance;
			}
		}
		unit = best;
	}
	return unit != NULL ? lf_target_unit_copy(unit) : NULL;
}

/* ------------------------------------------------------------------ */
/* auto-attack                                                        */

gboolean
lf_targeting_in_reach(
	LfTargeting        *self,
	const LfTargetUnit *unit,
	gboolean           *out_facing
){
	gfloat eye[3];
	gfloat forward[3];
	gfloat dx;
	gfloat dz;
	gfloat horizontal;
	gfloat surface;
	gfloat reach;
	gfloat centre[3];

	if (out_facing != NULL)
		*out_facing = FALSE;
	g_return_val_if_fail(LF_IS_TARGETING(self), FALSE);
	g_return_val_if_fail(unit != NULL, FALSE);
	if (!player_view(self, eye, forward))
		return FALSE;
	lf_target_unit_get_centre(unit, centre);
	if (out_facing != NULL)
		*out_facing = horizontal_angle(eye, forward, centre) <= LF_TARGETING_FACING_DEGREES;
	/* the swing's own test: the cylinder's surface within reach, the eye
	 * between its feet and its head (plus reach) */
	reach = LF_MELEE_REACH + LF_MELEE_SPHERE_RADIUS;
	dx = unit->position[0] - eye[0];
	dz = unit->position[2] - eye[2];
	horizontal = sqrtf(dx * dx + dz * dz);
	surface = MAX(horizontal - unit->radius, 0.0f);
	if (surface > reach)
		return FALSE;
	return eye[1] >= unit->position[1] - reach && eye[1] <= unit->position[1] + unit->height + reach;
}

/* the entity of an entity unit (transfer none) */
static LfEntity *
unit_entity(
	LfTargeting        *self,
	const LfTargetUnit *unit
){
	LfEntityManager *entities;

	if (unit == NULL || unit->kind != LF_TARGET_KIND_ENTITY || self->session == NULL ||
	    unit_is_player(unit))
		return NULL;
	entities = lf_session_get_entities(self->session);
	return entities != NULL ? lf_entity_manager_find(entities, unit->id) : NULL;
}

gboolean
lf_targeting_start_attack(
	LfTargeting  *self,
	GError      **error
){
	g_autoptr(LfTargetUnit) unit = NULL;
	LfMelee *melee;

	g_return_val_if_fail(LF_IS_TARGETING(self), FALSE);

	if (!lf_targeting_is_enabled(self)) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		                    "auto-attack needs tab targeting (combat.tab-targeting)");
		return FALSE;
	}
	if (self->session == NULL || lf_session_is_player_dead(self->session)) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the dead do not fight");
		return FALSE;
	}
	unit = lf_targeting_get_target_unit(self);
	if (unit == NULL || unit->dead || unit->reaction != LF_TARGET_REACTION_HOSTILE ||
	    unit_entity(self, unit) == NULL) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_FOUND, "you have no enemy targeted");
		return FALSE;
	}
	/* the weapon comes out as Daggerfall draws it on an attack */
	melee = lf_session_get_melee(self->session);
	if (melee != NULL && !lf_melee_is_ready(melee))
		lf_melee_toggle_ready(melee);
	if (!self->attacking) {
		self->attacking = TRUE;
		g_signal_emit(self, signals[SIGNAL_ATTACK_CHANGED], 0, TRUE);
	}
	return TRUE;
}

gboolean
lf_targeting_stop_attack(
	LfTargeting *self,
	const gchar *reason
){
	g_return_val_if_fail(LF_IS_TARGETING(self), FALSE);
	if (!self->attacking)
		return FALSE;
	self->attacking = FALSE;
	g_free(self->stop_reason);
	self->stop_reason = g_strdup(reason != NULL ? reason : "stopped");
	g_signal_emit(self, signals[SIGNAL_ATTACK_CHANGED], 0, FALSE);
	return TRUE;
}

gboolean
lf_targeting_is_attacking(LfTargeting *self)
{
	g_return_val_if_fail(LF_IS_TARGETING(self), FALSE);
	return self->attacking;
}

const gchar *
lf_targeting_get_stop_reason(LfTargeting *self)
{
	g_return_val_if_fail(LF_IS_TARGETING(self), NULL);
	return self->stop_reason;
}

guint
lf_targeting_get_swing_count(LfTargeting *self)
{
	g_return_val_if_fail(LF_IS_TARGETING(self), 0);
	return self->swings;
}

/* auto-face: turns the view toward @point, at most @delta's worth */
static void
face(
	LfTargeting  *self,
	const gfloat *point,
	gdouble       delta
){
	gfloat yaw;
	gfloat pitch;
	gfloat feet[3];
	gfloat wanted;
	gfloat diff;
	gfloat step;

	lf_session_get_player_look(self->session, &yaw, &pitch);
	lf_session_get_player_position(self->session, feet);
	if (fabsf(point[0] - feet[0]) < 1e-4f && fabsf(point[2] - feet[2]) < 1e-4f)
		return;
	/* forward is (sin yaw, ., cos yaw) */
	wanted = (gfloat)(atan2((gdouble)(point[0] - feet[0]), (gdouble)(point[2] - feet[2])) * 180.0 / G_PI);
	diff = fmodf(wanted - yaw + 540.0f, 360.0f) - 180.0f;
	step = FACE_DEGREES_PER_SECOND * (gfloat)MAX(delta, 0.0);
	/* a zero frame (tests, a paused step) turns all the way */
	if (step <= 0.0f || fabsf(diff) <= step)
		yaw += diff;
	else
		yaw += diff > 0.0f ? step : -step;
	lf_session_set_player_look(self->session, yaw, pitch);
}

/* one frame of auto-attack */
static void
attack_step(
	LfTargeting *self,
	gdouble      delta
){
	g_autoptr(LfTargetUnit) unit = NULL;
	LfMelee *melee;
	gboolean facing;
	gboolean in_reach;
	gfloat centre[3];

	if (!self->attacking)
		return;
	if (!lf_targeting_is_enabled(self)) {
		lf_targeting_stop_attack(self, "disabled");
		return;
	}
	if (self->session == NULL || lf_session_is_player_dead(self->session)) {
		lf_targeting_stop_attack(self, "player-dead");
		return;
	}
	unit = lf_targeting_get_target_unit(self);
	if (unit == NULL) {
		lf_targeting_stop_attack(self, "cleared");
		return;
	}
	if (unit->dead) {
		lf_targeting_stop_attack(self, "dead");
		return;
	}
	if (unit->reaction != LF_TARGET_REACTION_HOSTILE) {
		lf_targeting_stop_attack(self, "not-hostile");
		return;
	}
	melee = lf_session_get_melee(self->session);
	if (melee == NULL)
		return;

	lf_target_unit_get_centre(unit, centre);
	if (config_flag(self, "combat-tab-targeting-auto-face"))
		face(self, centre, delta);

	/* a swing (or a shot) at a time: the next when the last one ended,
	 * which is Daggerfall's own swing timing */
	if (lf_melee_is_swinging(melee) || !lf_melee_is_ready(melee))
		return;
	/* a spell readied waits for its own release */
	if (lf_session_get_player(self->session) != NULL &&
	    lf_effect_manager_get_ready_spell(lf_entity_get_effects(LF_ENTITY(lf_session_get_player(self->session)))) != NULL)
		return;

	if (lf_melee_get_weapon_type(melee) == LF_WEAPON_TYPE_BOW) {
		gfloat eye[3];
		gfloat forward[3];

		/* auto-shot: arrows at the target within range, in sight, in front */
		if (!config_flag(self, "combat-tab-targeting-auto-shot") || !player_view(self, eye, forward))
			return;
		if (distance3(eye, centre) > LF_TARGETING_SHOOT_RANGE || !sees(self, eye, centre) ||
		    horizontal_angle(eye, forward, centre) > LF_TARGETING_FACING_DEGREES)
			return;
		if (lf_melee_attack(melee, LF_SWING_DIRECTION_NONE))
			self->swings++;
		return;
	}

	in_reach = lf_targeting_in_reach(self, unit, &facing);
	if (!in_reach || !facing)
		return;
	if (lf_melee_attack(melee, LF_SWING_DIRECTION_NONE))
		self->swings++;
}

/* ------------------------------------------------------------------ */
/* aiming                                                             */

void
lf_targeting_set_cast_unit(
	LfTargeting  *self,
	LfTargetKind  kind,
	guint64       id
){
	g_return_if_fail(LF_IS_TARGETING(self));
	self->cast.kind = kind;
	self->cast.id = kind != LF_TARGET_KIND_NONE ? id : 0;
	self->cast_left = kind != LF_TARGET_KIND_NONE ? LF_TARGETING_CAST_UNIT_SECONDS : 0.0;
}

gboolean
lf_targeting_get_aim(
	LfTargeting  *self,
	const gfloat *origin,
	gfloat       *direction,
	gfloat        range
){
	g_autoptr(LfTargetUnit) unit = NULL;
	gfloat centre[3];
	gfloat dir[3];
	gfloat length;

	g_return_val_if_fail(LF_IS_TARGETING(self), FALSE);
	g_return_val_if_fail(origin != NULL && direction != NULL, FALSE);

	if (!lf_targeting_is_enabled(self))
		return FALSE;
	if (self->cast.kind != LF_TARGET_KIND_NONE)
		unit = lf_targeting_find_unit(self, self->cast.kind, self->cast.id);
	if (unit == NULL)
		unit = lf_targeting_get_target_unit(self);
	if (unit == NULL || unit->dead || unit_is_player(unit))
		return FALSE;
	lf_target_unit_get_centre(unit, centre);
	dir[0] = centre[0] - origin[0];
	dir[1] = centre[1] - origin[1];
	dir[2] = centre[2] - origin[2];
	length = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
	if (length < 1e-4f || length > range || !sees(self, origin, centre))
		return FALSE;
	direction[0] = dir[0] / length;
	direction[1] = dir[1] / length;
	direction[2] = dir[2] / length;
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* the frame                                                          */

void
lf_targeting_update(
	LfTargeting *self,
	gdouble      delta
){
	g_autoptr(LfTargetUnit) target = NULL;
	LfMelee *melee;
	gfloat eye[3];
	gfloat dir[3];

	g_return_if_fail(LF_IS_TARGETING(self));
	if (self->session == NULL)
		return;
	if (!(delta > 0.0))
		delta = 0.0;

	/* --- the cast unit runs out --- */
	if (self->cast.kind != LF_TARGET_KIND_NONE) {
		self->cast_left -= delta;
		if (self->cast_left <= 0.0)
			lf_targeting_set_cast_unit(self, LF_TARGET_KIND_NONE, 0);
	}

	/* --- a target that left the world goes (a dead one stays: loot) --- */
	if (self->target.kind != LF_TARGET_KIND_NONE) {
		target = lf_targeting_get_target_unit(self);
		if (target == NULL)
			lf_targeting_clear_target(self);
	}
	if (self->focus.kind != LF_TARGET_KIND_NONE) {
		g_autoptr(LfTargetUnit) focus = NULL;

		focus = lf_targeting_get_focus_unit(self);
		if (focus == NULL)
			lf_targeting_clear_focus(self);
	}

	melee = lf_session_get_melee(self->session);
	if (!lf_targeting_is_enabled(self)) {
		if (melee != NULL)
			lf_melee_set_aim_target(melee, NULL);
		if (self->attacking)
			lf_targeting_stop_attack(self, "disabled");
		self->mouseover.kind = LF_TARGET_KIND_NONE;
		return;
	}

	/* --- the mouseover follows the crosshair --- */
	self->mouseover.kind = LF_TARGET_KIND_NONE;
	self->mouseover.id = 0;
	if (player_view(self, eye, dir)) {
		g_autoptr(LfTargetUnit) under = NULL;

		under = lf_targeting_pick(self, eye, dir);
		if (under != NULL) {
			self->mouseover.kind = under->kind;
			self->mouseover.id = under->id;
		}
	}

	/* --- swings prefer a hostile entity target --- */
	if (melee != NULL) {
		LfEntity *entity;

		entity = target != NULL && !target->dead && target->reaction == LF_TARGET_REACTION_HOSTILE
		         ? unit_entity(self, target) : NULL;
		lf_melee_set_aim_target(melee, entity);
	}

	attack_step(self, delta);
}

/* ------------------------------------------------------------------ */
/* the macro target, both ways                                        */

static void
on_runner_target(
	LfMacroRunner *runner,
	LfEntity      *target,
	gpointer       user_data
){
	LfTargeting *self;

	(void)runner;
	self = LF_TARGETING(user_data);
	if (self->syncing)
		return;
	if (target != NULL) {
		assign_target(self, LF_TARGET_KIND_ENTITY,
		              LF_IS_PLAYER(target) ? LF_ENTITY_PLAYER_LOAD_ID : lf_entity_get_load_id(target),
		              FALSE);
		return;
	}
	/* a cleared macro target clears an entity target (/cleartarget); a
	 * peer or a person stays */
	if (self->target.kind == LF_TARGET_KIND_ENTITY)
		assign_target(self, LF_TARGET_KIND_NONE, 0, FALSE);
}

/* ------------------------------------------------------------------ */
/* slash commands                                                     */

/* the unit an argument names: empty for @fallback */
static LfTargetUnit *
argument_unit(
	LfTargeting *self,
	const gchar *argument,
	const gchar *fallback
){
	return lf_targeting_resolve(self, argument != NULL && *argument != '\0' ? argument : fallback);
}

static gboolean
cmd_targetfriend(
	LfMacroRunner  *runner,
	const gchar    *command,
	const gchar    *argument,
	gpointer        user_data,
	GError        **error
){
	(void)runner;
	(void)command;
	(void)argument;
	(void)error;
	if (!lf_targeting_cycle(LF_TARGETING(user_data), LF_TARGET_FILTER_FRIENDLY, FALSE))
		post(LF_TARGETING(user_data), LF_TR("There is no friend to target."));
	return TRUE;
}

static gboolean
cmd_targetlasttarget(
	LfMacroRunner  *runner,
	const gchar    *command,
	const gchar    *argument,
	gpointer        user_data,
	GError        **error
){
	(void)runner;
	(void)command;
	(void)argument;
	(void)error;
	if (!lf_targeting_target_last(LF_TARGETING(user_data)))
		post(LF_TARGETING(user_data), LF_TR("Your last target is gone."));
	return TRUE;
}

static gboolean
cmd_focus(
	LfMacroRunner  *runner,
	const gchar    *command,
	const gchar    *argument,
	gpointer        user_data,
	GError        **error
){
	g_autoptr(LfTargetUnit) unit = NULL;
	LfTargeting *self;

	(void)runner;
	(void)command;
	(void)error;
	self = LF_TARGETING(user_data);
	unit = argument_unit(self, argument, "target");
	if (unit == NULL) {
		post(self, LF_TR("There is no one to focus."));
		return TRUE;
	}
	lf_targeting_set_focus(self, unit->kind, unit->id);
	return TRUE;
}

static gboolean
cmd_clearfocus(
	LfMacroRunner  *runner,
	const gchar    *command,
	const gchar    *argument,
	gpointer        user_data,
	GError        **error
){
	(void)runner;
	(void)command;
	(void)argument;
	(void)error;
	lf_targeting_clear_focus(LF_TARGETING(user_data));
	return TRUE;
}

static gboolean
cmd_targetfocus(
	LfMacroRunner  *runner,
	const gchar    *command,
	const gchar    *argument,
	gpointer        user_data,
	GError        **error
){
	(void)runner;
	(void)command;
	(void)argument;
	(void)error;
	if (!lf_targeting_target_focus(LF_TARGETING(user_data)))
		post(LF_TARGETING(user_data), LF_TR("You have no focus."));
	return TRUE;
}

static gboolean
cmd_startattack(
	LfMacroRunner  *runner,
	const gchar    *command,
	const gchar    *argument,
	gpointer        user_data,
	GError        **error
){
	g_autoptr(GError) refused = NULL;
	LfTargeting *self;

	(void)runner;
	(void)command;
	(void)error;
	self = LF_TARGETING(user_data);
	/* "/startattack [@focus]": that unit first */
	if (argument != NULL && *argument != '\0') {
		g_autoptr(LfTargetUnit) unit = NULL;

		unit = lf_targeting_resolve(self, argument);
		if (unit != NULL && !ref_equal(&self->target, unit->kind, unit->id))
			lf_targeting_set_target(self, unit->kind, unit->id);
	}
	if (!lf_targeting_start_attack(self, &refused))
		post(self, refused->message);
	return TRUE;
}

static gboolean
cmd_stopattack(
	LfMacroRunner  *runner,
	const gchar    *command,
	const gchar    *argument,
	gpointer        user_data,
	GError        **error
){
	(void)runner;
	(void)command;
	(void)argument;
	(void)error;
	lf_targeting_stop_attack(LF_TARGETING(user_data), "stopped");
	return TRUE;
}

gboolean
lf_targeting_assist(
	LfTargeting  *self,
	const gchar  *name,
	GError      **error
){
	g_autoptr(LfTargetUnit) unit = NULL;
	g_autoptr(LfTargetUnit) of = NULL;
	LfMultibox *multibox;

	g_return_val_if_fail(LF_IS_TARGETING(self), FALSE);

	/* --- by id: the unit's own target (a foe's mind, a player's
	 * replicated target) --- */
	unit = argument_unit(self, name, "target");
	if (unit != NULL && (unit->target_kind != LF_TARGET_KIND_NONE || unit->target_realm_id != 0)) {
		g_autoptr(GPtrArray) units = NULL;
		LfTargetUnit *found;

		units = lf_targeting_list_units(self);
		found = find_target_of(self, units, unit);
		of = found != NULL ? lf_target_unit_copy(found) : NULL;
	}
	if (of != NULL && !unit_is_player(of)) {
		assign_target(self, of->kind, of->id, TRUE);
		return TRUE;
	}

	/* --- the group's way (M16): what a member told its group --- */
	multibox = self->session != NULL ? lf_multibox_get_for_session(self->session) : NULL;
	if (multibox != NULL) {
		const gchar *member;

		/* "/assist" on a member target: that member */
		member = name;
		if ((member == NULL || *member == '\0') && unit != NULL && unit->kind == LF_TARGET_KIND_PEER)
			member = unit->name;
		return lf_multibox_assist(multibox, member, error);
	}
	if (unit == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "/assist: there is no '%s' here",
		            name != NULL && *name != '\0' ? name : "target");
	else
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "/assist: %s has no target",
		            unit->name != NULL ? unit->name : "it");
	return FALSE;
}

static gboolean
cmd_assist(
	LfMacroRunner  *runner,
	const gchar    *command,
	const gchar    *argument,
	gpointer        user_data,
	GError        **error
){
	(void)runner;
	(void)command;
	return lf_targeting_assist(LF_TARGETING(user_data), argument, error);
}

static const struct {
	const gchar        *name;
	LfSlashCommandFunc  func;
	const gchar        *help;
} commands[] = {
	{ "targetfriend", cmd_targetfriend, "/targetfriend - target the nearest friendly unit in front" },
	{ "targetlasttarget", cmd_targetlasttarget, "/targetlasttarget - target your last target again" },
	{ "focus", cmd_focus, "/focus [unit] - make your target (or the unit) your focus" },
	{ "clearfocus", cmd_clearfocus, "/clearfocus - forget your focus" },
	{ "targetfocus", cmd_targetfocus, "/targetfocus - target your focus" },
	{ "startattack", cmd_startattack, "/startattack [unit] - auto-attack your target (tab targeting)" },
	{ "stopattack", cmd_stopattack, "/stopattack - stop auto-attacking" },
	{ "assist", cmd_assist, "/assist [name] - target what your target (or a member of your group) targets" }
};

static void
attach_runner(LfTargeting *self)
{
	LfMacroRunner *runner;
	guint i;

	runner = lf_macro_runner_get_for_session(self->session);
	if (runner == NULL || runner == self->runner)
		return;
	detach_runner(self);
	self->runner = runner;
	g_object_add_weak_pointer(G_OBJECT(runner), (gpointer *)&self->runner);
	self->runner_id = g_signal_connect(runner, "target-changed", G_CALLBACK(on_runner_target), self);
	for (i = 0; i < G_N_ELEMENTS(commands); i++) {
		g_autoptr(GError) error = NULL;

		if (lf_macro_runner_has_command(runner, commands[i].name))
			continue;
		if (!lf_macro_runner_register_command(runner, commands[i].name, commands[i].help, LF_TARGETING_OWNER,
		                                      commands[i].func, self, NULL, &error))
			g_warning("targeting: /%s: %s", commands[i].name, error->message);
	}
}

/* ------------------------------------------------------------------ */
/* the option's keys                                                  */

/*
 * What the option binds, in order.  A key another action holds moves
 * that action to @moved_to when nothing holds it (else the key is only
 * taken, and a note says so); an action the player bound already on the
 * same device (keyboard and mouse, or the pad) keeps its own key.  The
 * pad's rows apply only when the pad is bound for the world (the "Use
 * controller" preset: Jump has a pad key).
 */
static const struct {
	const gchar *action;
	const gchar *key;
	const gchar *moved_to;
	gboolean     pad;
} key_rules[] = {
	{ "target-next",     "Tab",                  "KP0",                 FALSE },
	{ "auto-attack",     "MouseRight",           NULL,                  FALSE },
	{ "focus-target",    "MouseSide",            NULL,                  FALSE },
	{ "target-next",     "PadRightStick",        "PadRB+PadRightStick", TRUE },
	{ "target-previous", "PadLB+PadRightStick",  NULL,                  TRUE },
	{ "auto-attack",     "PadRB+PadLeftStick",   NULL,                  TRUE },
	{ "focus-target",    "PadLB+PadLeftStick",   NULL,                  TRUE }
};

static gboolean
key_is_pad(const gchar *key)
{
	return g_str_has_prefix(key, "Pad");
}

/* @keys holds @key */
static gboolean
keys_have(
	const gchar * const *keys,
	const gchar         *key
){
	return keys != NULL && g_strv_contains(keys, key);
}

/* @keys holds a key of the pad (or, !@pad, of the keyboard or mouse) */
static gboolean
keys_have_device(
	const gchar * const *keys,
	gboolean             pad
){
	guint i;

	for (i = 0; keys != NULL && keys[i] != NULL; i++)
		if (key_is_pad(keys[i]) == pad)
			return TRUE;
	return FALSE;
}

/* remembers @action's keys before the option touched them (once) */
static void
remember_keys(
	LfTargeting *self,
	LfConfig    *config,
	const gchar *action
){
	const gchar * const *keys;

	if (g_hash_table_contains(self->keys->saved, action))
		return;
	keys = lf_config_get_binding(config, action);
	g_hash_table_insert(self->keys->saved, g_strdup(action), keys != NULL ? g_strdupv((gchar **)keys) : NULL);
}

/* sets @action's keys and remembers them as the option's */
static void
set_keys(
	LfTargeting         *self,
	LfConfig            *config,
	const gchar         *action,
	const gchar * const *keys
){
	lf_config_set_binding(config, action, keys != NULL && keys[0] != NULL ? keys : NULL);
	keys = lf_config_get_binding(config, action);
	g_hash_table_replace(self->keys->set, g_strdup(action), keys != NULL ? g_strdupv((gchar **)keys) : NULL);
}

/* @keys without @drop, plus @add (nullable) */
static GStrv
keys_edit(
	const gchar * const *keys,
	const gchar         *drop,
	const gchar         *add
){
	GPtrArray *out;
	guint i;

	out = g_ptr_array_new();
	for (i = 0; keys != NULL && keys[i] != NULL; i++)
		if (drop == NULL || strcmp(keys[i], drop) != 0)
			g_ptr_array_add(out, g_strdup(keys[i]));
	if (add != NULL && !keys_have(keys, add))
		g_ptr_array_add(out, g_strdup(add));
	g_ptr_array_add(out, NULL);
	return (GStrv)g_ptr_array_free(out, FALSE);
}

/* the action holding @key other than @except (transfer full), or NULL */
static gchar *
holder_of(
	LfConfig    *config,
	const gchar *key,
	const gchar *except
){
	g_auto(GStrv) actions = NULL;
	guint i;

	actions = lf_config_list_actions(config);
	for (i = 0; actions != NULL && actions[i] != NULL; i++) {
		if (except != NULL && strcmp(actions[i], except) == 0)
			continue;
		if (keys_have(lf_config_get_binding(config, actions[i]), key))
			return g_strdup(actions[i]);
	}
	return NULL;
}

static void
apply_rules(
	LfTargeting *self,
	LfConfig    *config
){
	gboolean pad_bound;
	guint i;

	pad_bound = keys_have_device(lf_config_get_binding(config, "jump"), TRUE);
	for (i = 0; i < G_N_ELEMENTS(key_rules); i++) {
		const gchar *action;
		const gchar *key;
		const gchar * const *own;
		gchar *holder;

		action = key_rules[i].action;
		key = key_rules[i].key;
		if (key_rules[i].pad && !pad_bound)
			continue;
		own = lf_config_get_binding(config, action);
		if (keys_have(own, key))
			continue;
		/* the player's own key for this action on this device stays */
		if (keys_have_device(own, key_rules[i].pad) && !g_hash_table_contains(self->keys->set, action))
			continue;

		/* --- whoever holds the key moves (or only loses it) --- */
		while ((holder = holder_of(config, key, action)) != NULL) {
			g_auto(GStrv) moved = NULL;
			g_autofree gchar *taken = NULL;
			const gchar *to;

			to = key_rules[i].moved_to;
			taken = to != NULL ? holder_of(config, to, holder) : NULL;
			if (taken != NULL)
				to = NULL;
			remember_keys(self, config, holder);
			moved = keys_edit(lf_config_get_binding(config, holder), key, to);
			set_keys(self, config, holder, (const gchar * const *)moved);
			if (to != NULL)
				g_ptr_array_add(self->keys->notes, g_strdup_printf("%s: %s -> %s", holder, key, to));
			else
				g_ptr_array_add(self->keys->notes, g_strdup_printf("%s: %s unbound", holder, key));
			g_free(holder);
		}

		/* --- the action takes it --- */
		{
			g_auto(GStrv) taken = NULL;

			remember_keys(self, config, action);
			taken = keys_edit(lf_config_get_binding(config, action), NULL, key);
			set_keys(self, config, action, (const gchar * const *)taken);
		}
	}
}

/* every action back to its keys, where the option's keys are still on it */
static void
restore_keys(
	LfTargeting *self,
	LfConfig    *config
){
	GHashTableIter iter;
	gpointer key;
	gpointer value;

	g_hash_table_iter_init(&iter, self->keys->saved);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		const gchar * const *now;
		const gchar * const *set;

		now = lf_config_get_binding(config, (const gchar *)key);
		set = (const gchar * const *)g_hash_table_lookup(self->keys->set, key);
		/* the player rebound it meanwhile: theirs stays */
		if (!((now == NULL && set == NULL) ||
		      (now != NULL && set != NULL && g_strv_equal((const gchar * const *)now, set))))
			continue;
		lf_config_set_binding(config, (const gchar *)key, (const gchar * const *)value);
	}
	g_hash_table_remove_all(self->keys->saved);
	g_hash_table_remove_all(self->keys->set);
	g_ptr_array_set_size(self->keys->notes, 0);
}

gboolean
lf_targeting_apply_keys(
	LfTargeting *self,
	gboolean     on
){
	LfConfig *config;

	g_return_val_if_fail(LF_IS_TARGETING(self), FALSE);

	config = self->key_config;
	if (config == NULL || self->keys == NULL)
		return FALSE;
	if (!on) {
		if (!self->keys->applied)
			return FALSE;
		restore_keys(self, config);
		self->keys->applied = FALSE;
		return TRUE;
	}
	if (self->keys->applied)
		return FALSE;
	apply_rules(self, config);
	self->keys->applied = TRUE;
	return TRUE;
}

gchar **
lf_targeting_get_key_notes(LfTargeting *self)
{
	GPtrArray *out;
	guint i;

	g_return_val_if_fail(LF_IS_TARGETING(self), NULL);
	out = g_ptr_array_new();
	for (i = 0; self->keys != NULL && i < self->keys->notes->len; i++)
		g_ptr_array_add(out, g_strdup((const gchar *)g_ptr_array_index(self->keys->notes, i)));
	g_ptr_array_add(out, NULL);
	return (gchar **)g_ptr_array_free(out, FALSE);
}

/* the option turned on or off in play: its keys follow */
static void
on_option(
	GObject    *config,
	GParamSpec *pspec,
	gpointer    user_data
){
	LfTargeting *self;

	(void)config;
	(void)pspec;
	self = LF_TARGETING(user_data);
	/* the keys move; what they displaced goes to the message line */
	if (lf_targeting_apply_keys(self, lf_targeting_is_enabled(self)) && lf_targeting_is_enabled(self)) {
		guint i;

		for (i = 0; self->keys != NULL && i < self->keys->notes->len; i++) {
			g_autofree gchar *line = NULL;

			line = g_strdup_printf(LF_TR("Tab targeting keys: %s"),
			                       (const gchar *)g_ptr_array_index(self->keys->notes, i));
			post(self, line);
		}
	}
	if (!lf_targeting_is_enabled(self)) {
		lf_targeting_clear_target(self);
		lf_targeting_clear_focus(self);
	}
}

/* ------------------------------------------------------------------ */
/* hooks and attach                                                   */

static gboolean
on_pre_update(
	LfHookEvent *event,
	gpointer     user_data
){
	lf_targeting_update(LF_TARGETING(user_data), lf_hook_event_get_double(event, "delta", 0.0));
	return FALSE;
}

/* a new space, a load, a new game: the ids belong to the old world */
static gboolean
on_reset(
	LfHookEvent *event,
	gpointer     user_data
){
	LfTargeting *self;

	(void)event;
	self = LF_TARGETING(user_data);
	lf_targeting_clear_target(self);
	lf_targeting_clear_focus(self);
	self->last.kind = LF_TARGET_KIND_NONE;
	self->mouseover.kind = LF_TARGET_KIND_NONE;
	lf_targeting_set_cast_unit(self, LF_TARGET_KIND_NONE, 0);
	return FALSE;
}

static void
connect_hook(
	LfTargeting *self,
	LfHookPoint  point,
	LfHookFunc   func
){
	guint id;

	id = lf_hook_bus_connect_full(self->hooks, point, LF_TARGETING_OWNER, func, self, NULL,
	                              LF_HOOK_PRIORITY_DEFAULT);
	g_array_append_val(self->hook_ids, id);
}

LfTargeting *
lf_targeting_attach(LfSession *session)
{
	LfTargeting *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_targeting_get_for_session(session);
	if (self != NULL) {
		attach_runner(self);
		return self;
	}
	self = (LfTargeting *)g_object_new(LF_TYPE_TARGETING, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), TARGETING_DATA_KEY, self, g_object_unref);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		connect_hook(self, LF_HOOK_PRE_UPDATE, on_pre_update);
		connect_hook(self, LF_HOOK_SPACE_CHANGED, on_reset);
		connect_hook(self, LF_HOOK_LOAD, on_reset);
		connect_hook(self, LF_HOOK_NEW_GAME, on_reset);
	}
	attach_runner(self);
	/* the option's keys now, and whenever it changes */
	if (lf_session_get_config(session) != NULL) {
		self->key_config = (LfConfig *)g_object_ref(lf_session_get_config(session));
		self->keys = key_state_for(self->key_config);
		self->notify_id = g_signal_connect(self->key_config, "notify::combat-tab-targeting",
		                                   G_CALLBACK(on_option), self);
		if (lf_targeting_is_enabled(self))
			lf_targeting_apply_keys(self, TRUE);
	}
	return self;
}

LfTargeting *
lf_targeting_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfTargeting *)g_object_get_data(G_OBJECT(session), TARGETING_DATA_KEY);
}
