/*
 * lf-world-quest-objective.c - the native objective engine of world quests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.2.  The abstract base: the anchor in world coordinates
 * (converted to the engine's floating origin each time it is needed, so
 * a streaming shift never moves a quest), the progress and its signal,
 * the dispatchers to the kinds' methods and the shared placing helpers
 * of lf-world-quest-objective-private.h.
 */

#include "librefall.h"
#include "worldquests/lf-world-quest-objective-private.h"

#include <math.h>
#include <string.h>

typedef struct {
	LfWorldQuestKind      kind;
	LfWorldQuestTemplate *template;
	guint64               uid;
	gdouble               world_x;
	gdouble               world_z;
	gint                  progress;
	gint                  total;
	gchar                *target_name;
	gboolean              materialized;
	/* gaps (G10): a rescue held in a dungeon */
	gboolean              in_dungeon;
	gint                  dungeon_x;
	gint                  dungeon_y;
	gboolean              deep_valid;   /* the spot deep inside, found on the first visit */
	gfloat                deep[3];
	gchar                *deep_space;
} LfWorldQuestObjectivePrivate;

G_DEFINE_ABSTRACT_TYPE_WITH_PRIVATE(LfWorldQuestObjective, lf_world_quest_objective, G_TYPE_OBJECT)

enum {
	SIGNAL_PROGRESSED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
lf_world_quest_objective_finalize(GObject *object)
{
	LfWorldQuestObjectivePrivate *priv;

	priv = (LfWorldQuestObjectivePrivate *)lf_world_quest_objective_get_instance_private(
		LF_WORLD_QUEST_OBJECTIVE(object));
	g_clear_pointer(&priv->template, lf_world_quest_template_unref);
	g_free(priv->target_name);
	g_free(priv->deep_space);
	G_OBJECT_CLASS(lf_world_quest_objective_parent_class)->finalize(object);
}

/* the default description: the template's sentence and the count */
static gchar *
default_describe(LfWorldQuestObjective *self)
{
	LfWorldQuestObjectivePrivate *priv;
	g_autofree gchar *text = NULL;

	priv = (LfWorldQuestObjectivePrivate *)lf_world_quest_objective_get_instance_private(self);
	text = priv->template != NULL ? lf_world_quest_template_format_text(priv->template) : g_strdup("?");
	return g_strdup_printf("%s (%d/%d)", text, priv->progress, priv->total);
}

static void
lf_world_quest_objective_class_init(LfWorldQuestObjectiveClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->finalize = lf_world_quest_objective_finalize;
	klass->describe = default_describe;

	/**
	 * LfWorldQuestObjective::progressed:
	 * @self: the objective
	 * @progress: the new progress
	 *
	 * The progress changed (lf_world_quest_objective_set_progress()).
	 */
	signals[SIGNAL_PROGRESSED] = g_signal_new("progressed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
	                                          NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_INT);
}

static void
lf_world_quest_objective_init(LfWorldQuestObjective *self)
{
	LfWorldQuestObjectivePrivate *priv;

	priv = (LfWorldQuestObjectivePrivate *)lf_world_quest_objective_get_instance_private(self);
	priv->total = 1;
}

static LfWorldQuestObjectivePrivate *
private_of(LfWorldQuestObjective *self)
{
	return (LfWorldQuestObjectivePrivate *)lf_world_quest_objective_get_instance_private(self);
}

/* =========================================================================
 * Construction
 * ========================================================================= */

void
lf_wqo_setup(
	LfWorldQuestObjective *self,
	LfWorldQuestKind       kind,
	LfWorldQuestTemplate  *template,
	guint64                uid,
	gdouble                world_x,
	gdouble                world_z,
	gint                   total
){
	LfWorldQuestObjectivePrivate *priv;

	priv = private_of(self);
	priv->kind = kind;
	priv->template = lf_world_quest_template_ref(template);
	priv->uid = uid;
	priv->world_x = world_x;
	priv->world_z = world_z;
	priv->total = CLAMP(total, 1, LF_WQO_MAX_PIECES);
	priv->progress = 0;
	g_free(priv->target_name);
	priv->target_name = g_strdup(template->target != NULL ? template->target : template->title);
}

LfWorldQuestObjective *
lf_world_quest_objective_new_for_kind(
	LfWorldQuestKind      kind,
	LfWorldQuestTemplate *template,
	guint64               uid,
	gdouble               world_x,
	gdouble               world_z
){
	LfWorldQuestObjective *self;
	gint total;

	g_return_val_if_fail(template != NULL, NULL);

	self = lf_wqo_new_kind(kind);
	/* a person or one elite counts once; nodes, camp foes and waves count each */
	switch (kind) {
	case LF_WORLD_QUEST_KIND_GATHER:
	case LF_WORLD_QUEST_KIND_CLEAR_CAMP:
	case LF_WORLD_QUEST_KIND_DEFEND:
		total = template->count;
		break;
	case LF_WORLD_QUEST_KIND_KILL:
	case LF_WORLD_QUEST_KIND_RESCUE:
	case LF_WORLD_QUEST_KIND_ESCORT:
	case LF_WORLD_QUEST_KIND_DELIVER:
	default:
		total = 1;
		break;
	}
	lf_wqo_setup(self, kind, template, uid, world_x, world_z, total);
	return self;
}

/* =========================================================================
 * Accessors
 * ========================================================================= */

LfWorldQuestKind
lf_world_quest_objective_get_kind(LfWorldQuestObjective *self)
{
	g_return_val_if_fail(LF_IS_WORLD_QUEST_OBJECTIVE(self), LF_WORLD_QUEST_KIND_KILL);
	return private_of(self)->kind;
}

guint64
lf_world_quest_objective_get_uid(LfWorldQuestObjective *self)
{
	g_return_val_if_fail(LF_IS_WORLD_QUEST_OBJECTIVE(self), 0);
	return private_of(self)->uid;
}

LfWorldQuestTemplate *
lf_world_quest_objective_get_template(LfWorldQuestObjective *self)
{
	g_return_val_if_fail(LF_IS_WORLD_QUEST_OBJECTIVE(self), NULL);
	return private_of(self)->template;
}

void
lf_world_quest_objective_get_anchor(
	LfWorldQuestObjective *self,
	gdouble               *world_x,
	gdouble               *world_z
){
	g_return_if_fail(LF_IS_WORLD_QUEST_OBJECTIVE(self));

	if (world_x != NULL)
		*world_x = private_of(self)->world_x;
	if (world_z != NULL)
		*world_z = private_of(self)->world_z;
}

gint
lf_world_quest_objective_get_progress(LfWorldQuestObjective *self)
{
	g_return_val_if_fail(LF_IS_WORLD_QUEST_OBJECTIVE(self), 0);
	return private_of(self)->progress;
}

gint
lf_world_quest_objective_get_total(LfWorldQuestObjective *self)
{
	g_return_val_if_fail(LF_IS_WORLD_QUEST_OBJECTIVE(self), 1);
	return private_of(self)->total;
}

void
lf_world_quest_objective_set_progress(
	LfWorldQuestObjective *self,
	gint                   progress
){
	LfWorldQuestObjectivePrivate *priv;

	g_return_if_fail(LF_IS_WORLD_QUEST_OBJECTIVE(self));

	priv = private_of(self);
	progress = CLAMP(progress, 0, priv->total);
	if (progress == priv->progress)
		return;
	priv->progress = progress;
	g_signal_emit(self, signals[SIGNAL_PROGRESSED], 0, progress);
}

gboolean
lf_world_quest_objective_is_complete(LfWorldQuestObjective *self)
{
	g_return_val_if_fail(LF_IS_WORLD_QUEST_OBJECTIVE(self), FALSE);
	return private_of(self)->progress >= private_of(self)->total;
}

const gchar *
lf_world_quest_objective_get_target_name(LfWorldQuestObjective *self)
{
	g_return_val_if_fail(LF_IS_WORLD_QUEST_OBJECTIVE(self), NULL);
	return private_of(self)->target_name;
}

gboolean
lf_world_quest_objective_is_materialized(LfWorldQuestObjective *self)
{
	g_return_val_if_fail(LF_IS_WORLD_QUEST_OBJECTIVE(self), FALSE);
	return private_of(self)->materialized;
}

void
lf_world_quest_objective_forget_world(LfWorldQuestObjective *self)
{
	g_return_if_fail(LF_IS_WORLD_QUEST_OBJECTIVE(self));
	private_of(self)->materialized = FALSE;
}

gboolean
lf_world_quest_objective_anchor_point(
	LfWorldQuestObjective *self,
	LfSession             *session,
	gfloat                 east,
	gfloat                 north,
	gfloat                *out_position
){
	LfWorldQuestObjectivePrivate *priv;
	LfOverworld *overworld;
	LfWorld *world;
	gfloat height;

	g_return_val_if_fail(LF_IS_WORLD_QUEST_OBJECTIVE(self), FALSE);
	g_return_val_if_fail(out_position != NULL, FALSE);

	priv = private_of(self);
	world = session != NULL ? lf_session_get_world(session) : NULL;
	/* gaps (G10): a dungeon's objective stands deep inside that dungeon only */
	if (priv->in_dungeon) {
		g_autofree gchar *space = NULL;
		gint mx;
		gint my;

		if (world == NULL || lf_world_get_space(world) != LF_SPACE_DUNGEON ||
		    !lf_world_get_map_pixel(world, &mx, &my) || mx != priv->dungeon_x || my != priv->dungeon_y)
			return FALSE;
		space = lf_world_get_space_key(world);
		if (!priv->deep_valid || g_strcmp0(space, priv->deep_space) != 0) {
			LfScene *scene = lf_world_get_scene(world);
			gfloat feet[3];
			gfloat far;
			guint n;
			guint i;

			if (scene == NULL || lf_session_get_player(session) == NULL)
				return FALSE;
			/* the start marker farthest from where the player stands now (the way in) */
			lf_session_get_player_position(session, feet);
			memcpy(priv->deep, feet, sizeof(priv->deep));
			far = -1.0f;
			n = lf_scene_get_marker_count(scene, LF_SCENE_MARKER_START);
			for (i = 0; i < n; i++) {
				gfloat at[3];
				gfloat d;

				if (!lf_scene_get_marker(scene, LF_SCENE_MARKER_START, i, at))
					continue;
				d = (at[0] - feet[0]) * (at[0] - feet[0]) + (at[2] - feet[2]) * (at[2] - feet[2]);
				if (d > far) {
					far = d;
					memcpy(priv->deep, at, sizeof(priv->deep));
				}
			}
			g_free(priv->deep_space);
			priv->deep_space = g_steal_pointer(&space);
			priv->deep_valid = TRUE;
		}
		/* indoors the ring closes in: a third of its distance */
		out_position[0] = priv->deep[0] + east / 3.0f;
		out_position[1] = priv->deep[1];
		out_position[2] = priv->deep[2] - north / 3.0f;
		return TRUE;
	}
	overworld = world != NULL ? lf_world_get_overworld(world) : NULL;
	if (overworld == NULL || lf_world_get_space(world) != LF_SPACE_EXTERIOR)
		return FALSE;
	/* engine X is east, engine -Z is north (lf_streaming_plan_world_to_engine()) */
	lf_streaming_plan_world_to_engine(lf_overworld_get_streaming_plan(overworld), priv->world_x, priv->world_z,
	                                  out_position);
	out_position[0] += east;
	out_position[2] -= north;
	if (lf_overworld_get_ground_height(overworld, out_position[0], out_position[2], &height))
		out_position[1] = height;
	return TRUE;
}

void
lf_wqo_set_dungeon(
	LfWorldQuestObjective *self,
	gint                   map_x,
	gint                   map_y
){
	LfWorldQuestObjectivePrivate *priv;

	priv = private_of(self);
	priv->in_dungeon = TRUE;
	priv->dungeon_x = map_x;
	priv->dungeon_y = map_y;
	priv->deep_valid = FALSE;
}

gboolean
lf_wqo_get_dungeon(
	LfWorldQuestObjective *self,
	gint                  *map_x,
	gint                  *map_y
){
	LfWorldQuestObjectivePrivate *priv;

	priv = private_of(self);
	if (!priv->in_dungeon)
		return FALSE;
	if (map_x != NULL)
		*map_x = priv->dungeon_x;
	if (map_y != NULL)
		*map_y = priv->dungeon_y;
	return TRUE;
}

/* =========================================================================
 * Dispatchers
 * ========================================================================= */

void
lf_world_quest_objective_begin(
	LfWorldQuestObjective *self,
	LfSession             *session
){
	LfWorldQuestObjectiveClass *klass;

	g_return_if_fail(LF_IS_WORLD_QUEST_OBJECTIVE(self));

	klass = LF_WORLD_QUEST_OBJECTIVE_GET_CLASS(self);
	if (klass->begin != NULL)
		klass->begin(self, session);
}

void
lf_world_quest_objective_materialize(
	LfWorldQuestObjective *self,
	LfSession             *session
){
	LfWorldQuestObjectiveClass *klass;
	gfloat probe[3];

	g_return_if_fail(LF_IS_WORLD_QUEST_OBJECTIVE(self));
	g_return_if_fail(LF_IS_SESSION(session));

	/* nothing to place once done, nor where there is no ground */
	if (lf_world_quest_objective_is_complete(self) ||
	    !lf_world_quest_objective_anchor_point(self, session, 0.0f, 0.0f, probe))
		return;
	klass = LF_WORLD_QUEST_OBJECTIVE_GET_CLASS(self);
	if (klass->materialize != NULL)
		klass->materialize(self, session);
	private_of(self)->materialized = TRUE;
}

void
lf_world_quest_objective_dematerialize(
	LfWorldQuestObjective *self,
	LfSession             *session
){
	LfWorldQuestObjectiveClass *klass;

	g_return_if_fail(LF_IS_WORLD_QUEST_OBJECTIVE(self));

	klass = LF_WORLD_QUEST_OBJECTIVE_GET_CLASS(self);
	if (session != NULL && klass->dematerialize != NULL)
		klass->dematerialize(self, session);
	private_of(self)->materialized = FALSE;
}

void
lf_world_quest_objective_update(
	LfWorldQuestObjective *self,
	LfSession             *session,
	gdouble                delta
){
	LfWorldQuestObjectiveClass *klass;

	g_return_if_fail(LF_IS_WORLD_QUEST_OBJECTIVE(self));

	klass = LF_WORLD_QUEST_OBJECTIVE_GET_CLASS(self);
	if (session != NULL && private_of(self)->materialized && !lf_world_quest_objective_is_complete(self) &&
	    klass->update != NULL)
		klass->update(self, session, delta);
}

gboolean
lf_world_quest_objective_handle_event(
	LfWorldQuestObjective *self,
	LfSession             *session,
	LfHookEvent           *event
){
	LfWorldQuestObjectiveClass *klass;

	g_return_val_if_fail(LF_IS_WORLD_QUEST_OBJECTIVE(self), FALSE);
	g_return_val_if_fail(event != NULL, FALSE);

	klass = LF_WORLD_QUEST_OBJECTIVE_GET_CLASS(self);
	if (lf_world_quest_objective_is_complete(self) || klass->handle_event == NULL)
		return FALSE;
	return klass->handle_event(self, session, event);
}

gboolean
lf_world_quest_objective_get_target(
	LfWorldQuestObjective *self,
	LfSession             *session,
	gfloat                *out_position
){
	LfWorldQuestObjectiveClass *klass;

	g_return_val_if_fail(LF_IS_WORLD_QUEST_OBJECTIVE(self), FALSE);
	g_return_val_if_fail(out_position != NULL, FALSE);

	klass = LF_WORLD_QUEST_OBJECTIVE_GET_CLASS(self);
	if (session != NULL && private_of(self)->materialized && klass->get_target != NULL &&
	    klass->get_target(self, session, out_position))
		return TRUE;
	return lf_world_quest_objective_anchor_point(self, session, 0.0f, 0.0f, out_position);
}

gchar *
lf_world_quest_objective_describe(LfWorldQuestObjective *self)
{
	g_return_val_if_fail(LF_IS_WORLD_QUEST_OBJECTIVE(self), NULL);
	return LF_WORLD_QUEST_OBJECTIVE_GET_CLASS(self)->describe(self);
}

GVariant *
lf_world_quest_objective_save_state(LfWorldQuestObjective *self)
{
	LfWorldQuestObjectiveClass *klass;
	GVariantDict dict;

	g_return_val_if_fail(LF_IS_WORLD_QUEST_OBJECTIVE(self), NULL);

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "progress", "i", private_of(self)->progress);
	klass = LF_WORLD_QUEST_OBJECTIVE_GET_CLASS(self);
	if (klass->save != NULL)
		klass->save(self, &dict);
	return g_variant_dict_end(&dict);
}

gboolean
lf_world_quest_objective_restore_state(
	LfWorldQuestObjective  *self,
	GVariant               *state,
	GError                **error
){
	LfWorldQuestObjectiveClass *klass;
	GVariantDict dict;
	gboolean ok;
	gint progress;

	g_return_val_if_fail(LF_IS_WORLD_QUEST_OBJECTIVE(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "world quest objective: expected a{sv}, got %s",
		            g_variant_get_type_string(state));
		return FALSE;
	}
	g_variant_dict_init(&dict, state);
	if (!g_variant_dict_lookup(&dict, "progress", "i", &progress) || progress < 0 ||
	    progress > private_of(self)->total) {
		g_variant_dict_clear(&dict);
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "world quest objective: progress missing or out of range");
		return FALSE;
	}
	/* the kind reads (and validates) its own fields first; then the progress */
	klass = LF_WORLD_QUEST_OBJECTIVE_GET_CLASS(self);
	ok = klass->restore == NULL || klass->restore(self, &dict, error);
	g_variant_dict_clear(&dict);
	if (!ok)
		return FALSE;
	private_of(self)->progress = progress;
	private_of(self)->materialized = FALSE;
	return TRUE;
}

/* =========================================================================
 * Helpers of the kinds
 * ========================================================================= */

gint
lf_wqo_foe_mobile(
	LfWorldQuestObjective *self,
	guint                  index,
	gint                   fallback
){
	GArray *foes;

	foes = private_of(self)->template->foes;
	if (foes->len == 0)
		return fallback;
	return g_array_index(foes, gint, index % foes->len);
}

LfEntity *
lf_wqo_find_alive(
	LfSession *session,
	guint64    load_id
){
	LfEntityManager *entities;
	LfEntity *entity;

	if (load_id == 0 || session == NULL)
		return NULL;
	entities = lf_session_get_entities(session);
	entity = entities != NULL ? lf_entity_manager_find(entities, load_id) : NULL;
	return entity != NULL && !lf_entity_is_dead(entity) ? entity : NULL;
}

guint64
lf_wqo_spawn_foe(
	LfWorldQuestObjective *self,
	LfSession             *session,
	gint                   mobile_id,
	gfloat                 east,
	gfloat                 north,
	const gchar           *name,
	gboolean               elite
){
	g_autoptr(GError) error = NULL;
	LfEntityManager *entities;
	LfEnemy *enemy;
	gfloat feet[3];

	entities = lf_session_get_entities(session);
	if (entities == NULL || !lf_world_quest_objective_anchor_point(self, session, east, north, feet))
		return 0;
	enemy = lf_entity_manager_spawn_enemy(entities, mobile_id, feet, &error);
	if (enemy == NULL) {
		g_message("world quests: foe %d: %s", mobile_id, error != NULL ? error->message : "not spawned");
		return 0;
	}
	lf_entity_set_position(LF_ENTITY(enemy), feet);
	lf_enemy_set_hostile(enemy, TRUE);
	/* the named elite: an elite through LfFoes when it has not rolled one */
	if (elite && lf_foes_get_for_session(session) != NULL && lf_enemy_get_rank(enemy) == LF_FOE_RANK_PLAIN)
		lf_foes_promote(lf_foes_get_for_session(session), enemy, LF_FOE_RANK_ELITE, 0);
	if (name != NULL && *name != '\0')
		lf_entity_set_name(LF_ENTITY(enemy), name);
	return lf_entity_get_load_id(LF_ENTITY(enemy));
}

gboolean
lf_wqo_remove_entity(
	LfSession *session,
	guint64    load_id
){
	LfEntityManager *entities;
	LfEntity *entity;

	if (load_id == 0 || session == NULL)
		return FALSE;
	entities = lf_session_get_entities(session);
	entity = entities != NULL ? lf_entity_manager_find(entities, load_id) : NULL;
	return entity != NULL && lf_entity_manager_remove(entities, entity);
}

LfNpc *
lf_wqo_find_person(
	LfWorldQuestObjective *self,
	LfSession             *session,
	guint                  slot
){
	LfNpcManager *npcs;

	npcs = session != NULL ? lf_session_get_npcs(session) : NULL;
	if (npcs == NULL)
		return NULL;
	return lf_npc_manager_find(npcs, LF_WORLD_QUEST_LOAD_ID(private_of(self)->uid, slot));
}

LfNpc *
lf_wqo_place_person(
	LfWorldQuestObjective *self,
	LfSession             *session,
	guint                  slot,
	const gchar           *name,
	gfloat                 east,
	gfloat                 north
){
	g_autoptr(LfNpc) npc = NULL;
	LfNpcManager *npcs;
	LfNpc *there;
	gfloat feet[3];
	gint region;
	gint race;

	npcs = lf_session_get_npcs(session);
	if (npcs == NULL)
		return NULL;
	there = lf_wqo_find_person(self, session, slot);
	if (there != NULL)
		return there;
	if (!lf_world_quest_objective_anchor_point(self, session, east, north, feet))
		return NULL;
	region = private_of(self)->template->regions->len > 0
	         ? g_array_index(private_of(self)->template->regions, gint, 0) : -1;
	race = region >= 0 && lf_maps_file_get_region_race((guint)region) == 1 ? (gint)LF_RACE_REDGUARD
	                                                                         : (gint)LF_RACE_BRETON;
	npc = lf_npc_new(LF_NPC_KIND_STATIC, LF_WORLD_QUEST_LOAD_ID(private_of(self)->uid, slot));
	lf_npc_set_name(npc, name);
	/* a commoner's billboard (TEXTURE.182), a plain portrait */
	lf_npc_set_appearance(npc, (LfRace)race, LF_MOBILE_GENDER_MALE, 182,
	                      (gint)(private_of(self)->uid % 8), -1);
	lf_npc_set_service(npc, LF_NPC_SERVICE_TALK);
	lf_npc_set_position(npc, feet);
	lf_npc_manager_add(npcs, npc);
	return lf_npc_manager_find(npcs, LF_WORLD_QUEST_LOAD_ID(private_of(self)->uid, slot));
}

void
lf_wqo_remove_person(
	LfWorldQuestObjective *self,
	LfSession             *session,
	guint                  slot
){
	LfNpc *npc;

	npc = lf_wqo_find_person(self, session, slot);
	if (npc != NULL)
		lf_npc_manager_remove(lf_session_get_npcs(session), npc);
}

guint64
lf_wqo_event_load_id(
	LfHookEvent *event,
	const gchar *field
){
	return (guint64)lf_hook_event_get_int(event, field, 0);
}

gfloat
lf_wqo_distance2(
	const gfloat *a,
	const gfloat *b
){
	return (a[0] - b[0]) * (a[0] - b[0]) + (a[2] - b[2]) * (a[2] - b[2]);
}

gboolean
lf_wqo_nearest_alive(
	LfSession     *session,
	const guint64 *ids,
	guint          n,
	gfloat        *out_position
){
	gfloat feet[3];
	gfloat best;
	gboolean found;
	guint i;

	lf_session_get_player_position(session, feet);
	best = G_MAXFLOAT;
	found = FALSE;
	for (i = 0; i < n; i++) {
		LfEntity *entity;
		gfloat where[3];
		gfloat d;

		entity = lf_wqo_find_alive(session, ids[i]);
		if (entity == NULL)
			continue;
		lf_entity_get_position(entity, where);
		d = lf_wqo_distance2(where, feet);
		if (d < best) {
			best = d;
			memcpy(out_position, where, sizeof(where));
			found = TRUE;
		}
	}
	return found;
}
