/*
 * lf-world-quest-objectives.c - the seven world quest objective kinds
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.2.  Our own design.  Every kind keeps its progress in
 * plain fields (bit sets of the pieces done, load ids of what it placed,
 * an escort's share of the road), so materialize() can run again at any
 * time and place only what is missing: after a load the entity, NPC and
 * loot managers may already hold what was saved with the space; after a
 * change of space nothing is there and everything not done is placed
 * anew.  People and nodes carry LF_WORLD_QUEST_LOAD_ID(uid, slot) (slot
 * 0 the person, 1 .. the nodes); foes keep the dynamic ids the entity
 * manager gives them.
 */

#include "librefall.h"
#include "worldquests/lf-world-quest-objective-private.h"

#include <math.h>
#include <string.h>

#define PERSON_SLOT        (0u)
#define RING_PI            (3.14159265358979)

/* where the n-th of @total pieces stands round the anchor */
static void
ring(
	guint   index,
	guint   total,
	gfloat  radius,
	gfloat *east,
	gfloat *north
){
	gdouble angle;

	angle = 2.0 * RING_PI * (gdouble)index / (gdouble)MAX(total, 1u) + 0.4;
	*east = (gfloat)(cos(angle) * radius);
	*north = (gfloat)(sin(angle) * radius);
}

static guint
bits_set(guint32 bits)
{
	guint n;

	for (n = 0; bits != 0; bits &= bits - 1)
		n++;
	return n;
}

/* the entity-died event's load id, 0 for any other event */
static guint64
died_id(LfHookEvent *event)
{
	if (lf_hook_event_get_point(event) != LF_HOOK_ENTITY_DIED)
		return 0;
	return lf_wqo_event_load_id(event, "load-id");
}

/* the npc-clicked event's load id, 0 for any other event */
static guint64
clicked_id(LfHookEvent *event)
{
	if (lf_hook_event_get_point(event) != LF_HOOK_NPC_CLICKED)
		return 0;
	return lf_wqo_event_load_id(event, "load-id");
}

/* reads an "at" of at most LF_WQO_MAX_PIECES ids into @ids */
static gboolean
lookup_ids(
	GVariantDict  *dict,
	const gchar   *key,
	guint64       *ids,
	GError       **error
){
	g_autoptr(GVariant) list = NULL;
	gsize n;
	gsize i;

	list = g_variant_dict_lookup_value(dict, key, G_VARIANT_TYPE("at"));
	if (list == NULL)
		return TRUE;
	n = g_variant_n_children(list);
	if (n > LF_WQO_MAX_PIECES) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "world quest objective: %s holds %" G_GSIZE_FORMAT
		            " ids", key, n);
		return FALSE;
	}
	for (i = 0; i < n; i++)
		g_variant_get_child(list, i, "t", &ids[i]);
	return TRUE;
}

static GVariant *
ids_variant(
	const guint64 *ids,
	guint          n
){
	return g_variant_new_fixed_array(G_VARIANT_TYPE_UINT64, ids, n, sizeof(guint64));
}

/* the person of slot 0 in the active space: its position */
static gboolean
person_point(
	LfWorldQuestObjective *self,
	LfSession             *session,
	gfloat                *out
){
	LfNpc *npc;

	npc = lf_wqo_find_person(self, session, PERSON_SLOT);
	if (npc == NULL)
		return FALSE;
	lf_npc_get_position(npc, out);
	return TRUE;
}

/* =========================================================================
 * Kill: one named elite
 * ========================================================================= */

struct _LfWorldQuestKill {
	LfWorldQuestObjective parent_instance;

	guint64 foe;
};

G_DEFINE_FINAL_TYPE(LfWorldQuestKill, lf_world_quest_kill, LF_TYPE_WORLD_QUEST_OBJECTIVE)

static void
kill_materialize(
	LfWorldQuestObjective *objective,
	LfSession             *session
){
	LfWorldQuestKill *self;

	self = LF_WORLD_QUEST_KILL(objective);
	if (lf_wqo_find_alive(session, self->foe) != NULL)
		return;
	self->foe = lf_wqo_spawn_foe(objective, session, lf_wqo_foe_mobile(objective, 0, 9), 0.0f, 0.0f,
	                             lf_world_quest_objective_get_target_name(objective), TRUE);
}

static void
kill_dematerialize(
	LfWorldQuestObjective *objective,
	LfSession             *session
){
	LfWorldQuestKill *self;

	self = LF_WORLD_QUEST_KILL(objective);
	if (lf_wqo_find_alive(session, self->foe) != NULL)
		lf_wqo_remove_entity(session, self->foe);
	self->foe = 0;
}

static gboolean
kill_handle_event(
	LfWorldQuestObjective *objective,
	LfSession             *session,
	LfHookEvent           *event
){
	LfWorldQuestKill *self;
	guint64 id;

	(void)session;
	self = LF_WORLD_QUEST_KILL(objective);
	id = died_id(event);
	if (id != 0 && id == self->foe)
		lf_world_quest_objective_set_progress(objective, 1);
	return FALSE;
}

static gboolean
kill_get_target(
	LfWorldQuestObjective *objective,
	LfSession             *session,
	gfloat                *out
){
	LfEntity *foe;

	foe = lf_wqo_find_alive(session, LF_WORLD_QUEST_KILL(objective)->foe);
	if (foe == NULL)
		return FALSE;
	lf_entity_get_position(foe, out);
	return TRUE;
}

static gchar *
kill_describe(LfWorldQuestObjective *objective)
{
	return g_strdup_printf("Defeat %s (%d/1)", lf_world_quest_objective_get_target_name(objective),
	                       lf_world_quest_objective_get_progress(objective));
}

static void
kill_save(
	LfWorldQuestObjective *objective,
	GVariantDict          *dict
){
	g_variant_dict_insert(dict, "foe", "t", LF_WORLD_QUEST_KILL(objective)->foe);
}

static gboolean
kill_restore(
	LfWorldQuestObjective  *objective,
	GVariantDict           *dict,
	GError                **error
){
	guint64 foe;

	(void)error;
	foe = 0;
	g_variant_dict_lookup(dict, "foe", "t", &foe);
	LF_WORLD_QUEST_KILL(objective)->foe = foe;
	return TRUE;
}

static void
lf_world_quest_kill_class_init(LfWorldQuestKillClass *klass)
{
	LfWorldQuestObjectiveClass *objective_class;

	objective_class = LF_WORLD_QUEST_OBJECTIVE_CLASS(klass);
	objective_class->materialize = kill_materialize;
	objective_class->dematerialize = kill_dematerialize;
	objective_class->handle_event = kill_handle_event;
	objective_class->get_target = kill_get_target;
	objective_class->describe = kill_describe;
	objective_class->save = kill_save;
	objective_class->restore = kill_restore;
}

static void
lf_world_quest_kill_init(LfWorldQuestKill *self)
{
	(void)self;
}

guint64
lf_world_quest_kill_get_foe(LfWorldQuestKill *self)
{
	g_return_val_if_fail(LF_IS_WORLD_QUEST_KILL(self), 0);
	return self->foe;
}

/* =========================================================================
 * Gather: nodes round the anchor
 * ========================================================================= */

struct _LfWorldQuestGather {
	LfWorldQuestObjective parent_instance;

	guint32 collected;   /* bit n: node n taken */
};

G_DEFINE_FINAL_TYPE(LfWorldQuestGather, lf_world_quest_gather, LF_TYPE_WORLD_QUEST_OBJECTIVE)

static guint64
node_id(
	LfWorldQuestObjective *objective,
	guint                  node
){
	return LF_WORLD_QUEST_LOAD_ID(lf_world_quest_objective_get_uid(objective), node + 1u);
}

/* the node's item: the template's, else a plant ingredient, else a coin */
static LfItem *
node_item(
	LfWorldQuestObjective *objective,
	LfSession             *session
){
	g_autoptr(GError) error = NULL;
	LfWorldQuestTemplate *template;
	LfItemTemplateTable *templates;
	LfItem *item;

	templates = lf_session_get_item_templates(session);
	if (templates == NULL)
		return NULL;
	template = lf_world_quest_objective_get_template(objective);
	item = NULL;
	if (template->item_group >= 0)
		item = lf_item_new(templates, (LfItemGroup)template->item_group, template->item_index, &error);
	if (item == NULL) {
		g_clear_error(&error);
		item = lf_item_new(templates, LF_ITEM_GROUP_PLANT_INGREDIENTS1, 0, &error);
	}
	if (item == NULL)
		item = lf_item_new_gold(templates, 1);
	if (item != NULL && template->target != NULL)
		lf_item_set_custom_name(item, template->target);
	return item;
}

static void
gather_materialize(
	LfWorldQuestObjective *objective,
	LfSession             *session
){
	LfWorldQuestGather *self;
	LfLootSystem *loot;
	guint total;
	guint i;

	self = LF_WORLD_QUEST_GATHER(objective);
	loot = lf_session_get_loot(session);
	if (loot == NULL)
		return;
	total = (guint)lf_world_quest_objective_get_total(objective);
	for (i = 0; i < total; i++) {
		g_autoptr(LfContainer) node = NULL;
		g_autoptr(LfItem) item = NULL;
		gfloat feet[3];
		gfloat east;
		gfloat north;

		if ((self->collected & (1u << i)) != 0 || lf_loot_system_find(loot, node_id(objective, i)) != NULL)
			continue;
		/* scattered: alternate nodes on an inner and an outer ring */
		ring(i, total, (i % 2 == 0) ? 9.0f : 16.0f, &east, &north);
		if (!lf_world_quest_objective_anchor_point(objective, session, east, north, feet))
			return;
		item = node_item(objective, session);
		if (item == NULL)
			return;
		node = lf_container_new(LF_CONTAINER_KIND_RANDOM_TREASURE, node_id(objective, i), feet);
		lf_item_collection_add(lf_container_get_items(node), item);
		lf_loot_system_add(loot, node);
	}
}

static void
gather_dematerialize(
	LfWorldQuestObjective *objective,
	LfSession             *session
){
	LfLootSystem *loot;
	guint i;

	/* the loot system keeps its piles; the quest's nodes are emptied */
	loot = lf_session_get_loot(session);
	for (i = 0; loot != NULL && i < (guint)lf_world_quest_objective_get_total(objective); i++) {
		LfContainer *node;

		node = lf_loot_system_find(loot, node_id(objective, i));
		if (node != NULL)
			lf_item_collection_clear(lf_container_get_items(node));
	}
}

static gboolean
gather_handle_event(
	LfWorldQuestObjective *objective,
	LfSession             *session,
	LfHookEvent           *event
){
	LfWorldQuestGather *self;
	guint64 container;
	guint i;

	(void)session;
	if (lf_hook_event_get_point(event) != LF_HOOK_ITEM_PICKED_UP)
		return FALSE;
	self = LF_WORLD_QUEST_GATHER(objective);
	container = lf_wqo_event_load_id(event, "container-load-id");
	for (i = 0; i < (guint)lf_world_quest_objective_get_total(objective); i++) {
		if (container == node_id(objective, i)) {
			self->collected |= 1u << i;
			lf_world_quest_objective_set_progress(objective, (gint)bits_set(self->collected));
			break;
		}
	}
	return FALSE;
}

static gboolean
gather_get_target(
	LfWorldQuestObjective *objective,
	LfSession             *session,
	gfloat                *out
){
	LfWorldQuestGather *self;
	LfLootSystem *loot;
	gfloat feet[3];
	gfloat best;
	gboolean found;
	guint i;

	self = LF_WORLD_QUEST_GATHER(objective);
	loot = lf_session_get_loot(session);
	if (loot == NULL)
		return FALSE;
	lf_session_get_player_position(session, feet);
	best = G_MAXFLOAT;
	found = FALSE;
	for (i = 0; i < (guint)lf_world_quest_objective_get_total(objective); i++) {
		LfContainer *node;
		gfloat where[3];

		if ((self->collected & (1u << i)) != 0)
			continue;
		node = lf_loot_system_find(loot, node_id(objective, i));
		if (node == NULL)
			continue;
		lf_container_get_position(node, where);
		if (lf_wqo_distance2(where, feet) < best) {
			best = lf_wqo_distance2(where, feet);
			memcpy(out, where, sizeof(where));
			found = TRUE;
		}
	}
	return found;
}

static gchar *
gather_describe(LfWorldQuestObjective *objective)
{
	return g_strdup_printf("Gather %s (%d/%d)", lf_world_quest_objective_get_target_name(objective),
	                       lf_world_quest_objective_get_progress(objective),
	                       lf_world_quest_objective_get_total(objective));
}

static void
gather_save(
	LfWorldQuestObjective *objective,
	GVariantDict          *dict
){
	g_variant_dict_insert(dict, "collected", "u", LF_WORLD_QUEST_GATHER(objective)->collected);
}

static gboolean
gather_restore(
	LfWorldQuestObjective  *objective,
	GVariantDict           *dict,
	GError                **error
){
	guint32 collected;

	collected = 0;
	g_variant_dict_lookup(dict, "collected", "u", &collected);
	if ((collected >> lf_world_quest_objective_get_total(objective)) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "world quest gather: node %u of %d",
		            (guint)g_bit_nth_msf(collected, -1), lf_world_quest_objective_get_total(objective));
		return FALSE;
	}
	LF_WORLD_QUEST_GATHER(objective)->collected = collected;
	return TRUE;
}

static void
lf_world_quest_gather_class_init(LfWorldQuestGatherClass *klass)
{
	LfWorldQuestObjectiveClass *objective_class;

	objective_class = LF_WORLD_QUEST_OBJECTIVE_CLASS(klass);
	objective_class->materialize = gather_materialize;
	objective_class->dematerialize = gather_dematerialize;
	objective_class->handle_event = gather_handle_event;
	objective_class->get_target = gather_get_target;
	objective_class->describe = gather_describe;
	objective_class->save = gather_save;
	objective_class->restore = gather_restore;
}

static void
lf_world_quest_gather_init(LfWorldQuestGather *self)
{
	(void)self;
}

gboolean
lf_world_quest_gather_is_collected(
	LfWorldQuestGather *self,
	guint               node
){
	g_return_val_if_fail(LF_IS_WORLD_QUEST_GATHER(self), FALSE);
	return node < 32 && (self->collected & (1u << node)) != 0;
}

/* =========================================================================
 * Shared by the camp, the rescue's guards: a ring of foes
 * ========================================================================= */

/* spawns every foe of @n not downed and not standing; returns how many stand */
static guint
place_ring(
	LfWorldQuestObjective *objective,
	LfSession             *session,
	guint64               *ids,
	guint                  n,
	guint32                downed,
	gfloat                 radius,
	gint                   fallback
){
	guint standing;
	guint i;

	standing = 0;
	for (i = 0; i < n; i++) {
		gfloat east;
		gfloat north;

		if ((downed & (1u << i)) != 0)
			continue;
		if (lf_wqo_find_alive(session, ids[i]) == NULL) {
			ring(i, n, radius, &east, &north);
			ids[i] = lf_wqo_spawn_foe(objective, session, lf_wqo_foe_mobile(objective, i, fallback), east, north,
			                          NULL, FALSE);
		}
		if (ids[i] != 0)
			standing++;
	}
	return standing;
}

/* takes away the ring's standing foes */
static void
remove_ring(
	LfSession *session,
	guint64   *ids,
	guint      n
){
	guint i;

	for (i = 0; i < n; i++) {
		if (lf_wqo_find_alive(session, ids[i]) != NULL)
			lf_wqo_remove_entity(session, ids[i]);
		ids[i] = 0;
	}
}

/* a death among the ring: its bit, TRUE when it was one of them */
static gboolean
ring_death(
	LfHookEvent *event,
	guint64     *ids,
	guint        n,
	guint32     *downed
){
	guint64 id;
	guint i;

	id = died_id(event);
	if (id == 0)
		return FALSE;
	for (i = 0; i < n; i++) {
		if (ids[i] == id && (*downed & (1u << i)) == 0) {
			*downed |= 1u << i;
			return TRUE;
		}
	}
	return FALSE;
}

/* =========================================================================
 * Rescue: a captive and guards
 * ========================================================================= */

struct _LfWorldQuestRescue {
	LfWorldQuestObjective parent_instance;

	guint64 guards[LF_WQO_MAX_PIECES];
	guint32 downed;
};

G_DEFINE_FINAL_TYPE(LfWorldQuestRescue, lf_world_quest_rescue, LF_TYPE_WORLD_QUEST_OBJECTIVE)

static guint
guard_count(LfWorldQuestObjective *objective)
{
	return (guint)CLAMP(lf_world_quest_objective_get_template(objective)->count, 1, LF_WQO_MAX_PIECES);
}

static void
rescue_materialize(
	LfWorldQuestObjective *objective,
	LfSession             *session
){
	LfWorldQuestRescue *self;

	self = LF_WORLD_QUEST_RESCUE(objective);
	lf_wqo_place_person(objective, session, PERSON_SLOT, lf_world_quest_objective_get_target_name(objective),
	                    0.0f, 0.0f);
	place_ring(objective, session, self->guards, guard_count(objective), self->downed, 6.0f, 136);
}

static void
rescue_dematerialize(
	LfWorldQuestObjective *objective,
	LfSession             *session
){
	lf_wqo_remove_person(objective, session, PERSON_SLOT);
	remove_ring(session, LF_WORLD_QUEST_RESCUE(objective)->guards, guard_count(objective));
}

static gboolean
rescue_handle_event(
	LfWorldQuestObjective *objective,
	LfSession             *session,
	LfHookEvent           *event
){
	LfWorldQuestRescue *self;
	g_autofree gchar *line = NULL;
	guint64 id;

	self = LF_WORLD_QUEST_RESCUE(objective);
	if (ring_death(event, self->guards, guard_count(objective), &self->downed))
		return FALSE;
	id = clicked_id(event);
	if (id == 0 || id != LF_WORLD_QUEST_LOAD_ID(lf_world_quest_objective_get_uid(objective), PERSON_SLOT))
		return FALSE;
	/* the captive comes along only once the guards are down */
	if (lf_world_quest_rescue_get_guards_left(self) > 0) {
		line = g_strdup_printf("%s: \"Not while the guards still stand!\"",
		                       lf_world_quest_objective_get_target_name(objective));
		if (session != NULL)
			lf_session_post_message(session, line);
		return TRUE;
	}
	line = g_strdup_printf("%s is free.", lf_world_quest_objective_get_target_name(objective));
	if (session != NULL) {
		lf_session_post_message(session, line);
		lf_wqo_remove_person(objective, session, PERSON_SLOT);
	}
	lf_world_quest_objective_set_progress(objective, 1);
	return TRUE;
}

static gboolean
rescue_get_target(
	LfWorldQuestObjective *objective,
	LfSession             *session,
	gfloat                *out
){
	LfWorldQuestRescue *self;

	self = LF_WORLD_QUEST_RESCUE(objective);
	if (lf_wqo_nearest_alive(session, self->guards, guard_count(objective), out))
		return TRUE;
	return person_point(objective, session, out);
}

static gchar *
rescue_describe(LfWorldQuestObjective *objective)
{
	LfWorldQuestRescue *self;

	self = LF_WORLD_QUEST_RESCUE(objective);
	if (lf_world_quest_rescue_get_guards_left(self) > 0)
		return g_strdup_printf("Defeat the guards holding %s (%u/%u)",
		                       lf_world_quest_objective_get_target_name(objective), bits_set(self->downed),
		                       guard_count(objective));
	return g_strdup_printf("Free %s (%d/1)", lf_world_quest_objective_get_target_name(objective),
	                       lf_world_quest_objective_get_progress(objective));
}

static void
rescue_save(
	LfWorldQuestObjective *objective,
	GVariantDict          *dict
){
	LfWorldQuestRescue *self;

	self = LF_WORLD_QUEST_RESCUE(objective);
	g_variant_dict_insert(dict, "downed", "u", self->downed);
	g_variant_dict_insert_value(dict, "foes", ids_variant(self->guards, guard_count(objective)));
}

static gboolean
rescue_restore(
	LfWorldQuestObjective  *objective,
	GVariantDict           *dict,
	GError                **error
){
	LfWorldQuestRescue *self;
	guint64 ids[LF_WQO_MAX_PIECES];
	guint32 downed;

	self = LF_WORLD_QUEST_RESCUE(objective);
	memset(ids, 0, sizeof(ids));
	downed = 0;
	g_variant_dict_lookup(dict, "downed", "u", &downed);
	if (!lookup_ids(dict, "foes", ids, error))
		return FALSE;
	if ((downed >> guard_count(objective)) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "world quest rescue: more guards down than it has");
		return FALSE;
	}
	self->downed = downed;
	memcpy(self->guards, ids, sizeof(ids));
	return TRUE;
}

static void
lf_world_quest_rescue_class_init(LfWorldQuestRescueClass *klass)
{
	LfWorldQuestObjectiveClass *objective_class;

	objective_class = LF_WORLD_QUEST_OBJECTIVE_CLASS(klass);
	objective_class->materialize = rescue_materialize;
	objective_class->dematerialize = rescue_dematerialize;
	objective_class->handle_event = rescue_handle_event;
	objective_class->get_target = rescue_get_target;
	objective_class->describe = rescue_describe;
	objective_class->save = rescue_save;
	objective_class->restore = rescue_restore;
}

static void
lf_world_quest_rescue_init(LfWorldQuestRescue *self)
{
	(void)self;
}

gint
lf_world_quest_rescue_get_guards_left(LfWorldQuestRescue *self)
{
	g_return_val_if_fail(LF_IS_WORLD_QUEST_RESCUE(self), 0);
	return (gint)guard_count(LF_WORLD_QUEST_OBJECTIVE(self)) - (gint)bits_set(self->downed);
}

/* =========================================================================
 * Escort: a traveller along a stretch of road
 * ========================================================================= */

struct _LfWorldQuestEscort {
	LfWorldQuestObjective parent_instance;

	gdouble  fraction;
	gboolean ambushed;
	guint64  ambush[LF_WQO_MAX_PIECES];

	/* the stretch, resolved once in the world (not saved: the same
	 * road and the same uid give the same stretch again) */
	gboolean resolved;
	gboolean on_road;
	gfloat   dir_east;
	gfloat   dir_north;
	gfloat   length;
	gfloat   speed;
};

G_DEFINE_FINAL_TYPE(LfWorldQuestEscort, lf_world_quest_escort, LF_TYPE_WORLD_QUEST_OBJECTIVE)

/* the compass bits clockwise from north and their unit vectors (east, north) */
static const struct {
	guint  bit;
	gfloat east;
	gfloat north;
} ARMS[] = {
	{ LF_ROAD_DIR_N, 0.0f, 1.0f },
	{ LF_ROAD_DIR_NE, 0.70710678f, 0.70710678f },
	{ LF_ROAD_DIR_E, 1.0f, 0.0f },
	{ LF_ROAD_DIR_SE, 0.70710678f, -0.70710678f },
	{ LF_ROAD_DIR_S, 0.0f, -1.0f },
	{ LF_ROAD_DIR_SW, -0.70710678f, -0.70710678f },
	{ LF_ROAD_DIR_W, -1.0f, 0.0f },
	{ LF_ROAD_DIR_NW, -0.70710678f, 0.70710678f }
};

gboolean
lf_world_quest_escort_heading(
	guint    arms,
	guint64  pick,
	gfloat  *east,
	gfloat  *north
){
	guint set;
	guint want;
	guint i;

	g_return_val_if_fail(east != NULL && north != NULL, FALSE);

	set = 0;
	for (i = 0; i < G_N_ELEMENTS(ARMS); i++)
		if (arms & ARMS[i].bit)
			set++;
	if (set == 0)
		return FALSE;
	want = (guint)(pick % set);
	for (i = 0; i < G_N_ELEMENTS(ARMS); i++) {
		if (!(arms & ARMS[i].bit))
			continue;
		if (want-- == 0) {
			*east = ARMS[i].east;
			*north = ARMS[i].north;
			return TRUE;
		}
	}
	return FALSE;
}

/* the road network the world knows (living's, else the journey's, built when needed); NULL for none */
LfRoadNetwork *
lf_wqo_escort_roads(LfSession *session)
{
	g_autoptr(GError) error = NULL;
	LfLiving *living;
	LfJourney *journey;

	living = session != NULL ? lf_living_get_for_session(session) : NULL;
	if (living != NULL && lf_living_get_roads(living) != NULL)
		return lf_living_get_roads(living);
	journey = session != NULL ? lf_journey_get_for_session(session) : NULL;
	if (journey == NULL)
		return NULL;
	if (lf_journey_get_roads(journey) != NULL)
		return lf_journey_get_roads(journey);
	return lf_journey_ensure_roads(journey, &error);
}

/*
 * escort_resolve:
 * The stretch of an escort: when the anchor's map pixel carries a road
 * or a track (the board puts escorts on one), the walk follows one of
 * that pixel's arms from the pixel's centre for
 * LF_WORLD_QUEST_ESCORT_ROAD_LENGTH metres, at the road pace; without a
 * road network, or on open ground, it is the straight stretch north
 * east of the anchor.
 */
static void
escort_resolve(
	LfWorldQuestEscort    *self,
	LfWorldQuestObjective *objective,
	LfSession             *session
){
	LfRoadNetwork *roads;
	gdouble world_x;
	gdouble world_z;
	gint map_x;
	gint map_y;
	guint arms;

	if (self->resolved)
		return;
	self->resolved = TRUE;
	self->on_road = FALSE;
	self->dir_east = 0.70710678f;
	self->dir_north = 0.70710678f;
	self->length = LF_WORLD_QUEST_ESCORT_LENGTH;
	self->speed = LF_WORLD_QUEST_ESCORT_SPEED;

	roads = lf_wqo_escort_roads(session);
	if (roads == NULL)
		return;
	lf_world_quest_objective_get_anchor(objective, &world_x, &world_z);
	lf_map_coords_world_coord_to_map_pixel((gint)world_x, (gint)world_z, &map_x, &map_y);
	arms = (guint)lf_road_network_get_mask(roads, map_x, map_y, LF_ROAD_KIND_ROAD) |
	       (guint)lf_road_network_get_mask(roads, map_x, map_y, LF_ROAD_KIND_TRACK);
	if (!lf_world_quest_escort_heading(arms, lf_world_quest_objective_get_uid(objective), &self->dir_east,
	                                   &self->dir_north))
		return;
	self->on_road = TRUE;
	self->length = LF_WORLD_QUEST_ESCORT_ROAD_LENGTH;
	self->speed = LF_WORLD_QUEST_ESCORT_ROAD_SPEED;
}

/* where @fraction of the stretch is, east and north of the anchor */
static void
road_offset(
	LfWorldQuestEscort *self,
	gdouble             fraction,
	gfloat             *east,
	gfloat             *north
){
	*east = (gfloat)(fraction * self->length * self->dir_east);
	*north = (gfloat)(fraction * self->length * self->dir_north);
}

static guint
ambush_count(LfWorldQuestObjective *objective)
{
	return (guint)CLAMP(lf_world_quest_objective_get_template(objective)->count, 1, LF_WQO_MAX_PIECES);
}

static void
escort_materialize(
	LfWorldQuestObjective *objective,
	LfSession             *session
){
	LfWorldQuestEscort *self;
	gfloat east;
	gfloat north;

	self = LF_WORLD_QUEST_ESCORT(objective);
	escort_resolve(self, objective, session);
	road_offset(self, self->fraction, &east, &north);
	lf_wqo_place_person(objective, session, PERSON_SLOT, lf_world_quest_objective_get_target_name(objective), east,
	                    north);
}

static void
escort_dematerialize(
	LfWorldQuestObjective *objective,
	LfSession             *session
){
	lf_wqo_remove_person(objective, session, PERSON_SLOT);
	remove_ring(session, LF_WORLD_QUEST_ESCORT(objective)->ambush, ambush_count(objective));
}

static void
escort_update(
	LfWorldQuestObjective *objective,
	LfSession             *session,
	gdouble                delta
){
	LfWorldQuestEscort *self;
	LfNpc *npc;
	gfloat where[3];
	gfloat feet[3];
	gfloat east;
	gfloat north;
	guint i;

	self = LF_WORLD_QUEST_ESCORT(objective);
	npc = lf_wqo_find_person(objective, session, PERSON_SLOT);
	if (npc == NULL)
		return;
	/* the traveller waits out an ambush */
	for (i = 0; self->ambushed && i < ambush_count(objective); i++)
		if (lf_wqo_find_alive(session, self->ambush[i]) != NULL)
			return;
	lf_npc_get_position(npc, where);
	lf_session_get_player_position(session, feet);
	if (lf_wqo_distance2(where, feet) > LF_WORLD_QUEST_ESCORT_LEASH * LF_WORLD_QUEST_ESCORT_LEASH)
		return;

	escort_resolve(self, objective, session);
	self->fraction = MIN(1.0, self->fraction + delta * self->speed / self->length);
	road_offset(self, self->fraction, &east, &north);
	if (lf_world_quest_objective_anchor_point(objective, session, east, north, where))
		lf_npc_set_position(npc, where);

	/* halfway: an ambush from ahead on the road */
	if (!self->ambushed && self->fraction >= 0.5) {
		self->ambushed = TRUE;
		for (i = 0; i < ambush_count(objective); i++) {
			gfloat ahead_east;
			gfloat ahead_north;

			road_offset(self, MIN(1.0, self->fraction + 0.12), &ahead_east, &ahead_north);
			self->ambush[i] = lf_wqo_spawn_foe(objective, session, lf_wqo_foe_mobile(objective, i, 136),
			                                   ahead_east + (gfloat)i * 2.0f, ahead_north - (gfloat)i * 2.0f,
			                                   NULL, FALSE);
		}
		lf_session_post_message(session, "An ambush!");
	}
	if (self->fraction >= 1.0) {
		g_autofree gchar *line = NULL;

		line = g_strdup_printf("%s: \"This is far enough. My thanks.\"",
		                       lf_world_quest_objective_get_target_name(objective));
		lf_session_post_message(session, line);
		lf_wqo_remove_person(objective, session, PERSON_SLOT);
		lf_world_quest_objective_set_progress(objective, 1);
	}
}

static gboolean
escort_handle_event(
	LfWorldQuestObjective *objective,
	LfSession             *session,
	LfHookEvent           *event
){
	guint64 id;

	/* clicking the traveller only says where they are going */
	id = clicked_id(event);
	if (id == 0 || id != LF_WORLD_QUEST_LOAD_ID(lf_world_quest_objective_get_uid(objective), PERSON_SLOT))
		return FALSE;
	if (session != NULL)
		lf_session_post_message(session, "\"Stay close and I'll keep walking.\"");
	return TRUE;
}

static gboolean
escort_get_target(
	LfWorldQuestObjective *objective,
	LfSession             *session,
	gfloat                *out
){
	LfWorldQuestEscort *self;

	self = LF_WORLD_QUEST_ESCORT(objective);
	if (self->ambushed && lf_wqo_nearest_alive(session, self->ambush, ambush_count(objective), out))
		return TRUE;
	return person_point(objective, session, out);
}

static gchar *
escort_describe(LfWorldQuestObjective *objective)
{
	return g_strdup_printf("Escort %s (%d%% of the way)", lf_world_quest_objective_get_target_name(objective),
	                       (gint)(LF_WORLD_QUEST_ESCORT(objective)->fraction * 100.0 + 0.5));
}

static void
escort_save(
	LfWorldQuestObjective *objective,
	GVariantDict          *dict
){
	LfWorldQuestEscort *self;

	self = LF_WORLD_QUEST_ESCORT(objective);
	g_variant_dict_insert(dict, "fraction", "d", self->fraction);
	g_variant_dict_insert(dict, "ambushed", "b", self->ambushed);
	g_variant_dict_insert_value(dict, "foes", ids_variant(self->ambush, ambush_count(objective)));
}

static gboolean
escort_restore(
	LfWorldQuestObjective  *objective,
	GVariantDict           *dict,
	GError                **error
){
	LfWorldQuestEscort *self;
	guint64 ids[LF_WQO_MAX_PIECES];
	gdouble fraction;
	gboolean ambushed;

	self = LF_WORLD_QUEST_ESCORT(objective);
	memset(ids, 0, sizeof(ids));
	fraction = 0.0;
	ambushed = FALSE;
	g_variant_dict_lookup(dict, "fraction", "d", &fraction);
	g_variant_dict_lookup(dict, "ambushed", "b", &ambushed);
	if (!(fraction >= 0.0 && fraction <= 1.0)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "world quest escort: fraction %g out of 0 .. 1",
		            fraction);
		return FALSE;
	}
	if (!lookup_ids(dict, "foes", ids, error))
		return FALSE;
	self->fraction = fraction;
	self->ambushed = ambushed;
	memcpy(self->ambush, ids, sizeof(ids));
	return TRUE;
}

static void
lf_world_quest_escort_class_init(LfWorldQuestEscortClass *klass)
{
	LfWorldQuestObjectiveClass *objective_class;

	objective_class = LF_WORLD_QUEST_OBJECTIVE_CLASS(klass);
	objective_class->materialize = escort_materialize;
	objective_class->dematerialize = escort_dematerialize;
	objective_class->update = escort_update;
	objective_class->handle_event = escort_handle_event;
	objective_class->get_target = escort_get_target;
	objective_class->describe = escort_describe;
	objective_class->save = escort_save;
	objective_class->restore = escort_restore;
}

static void
lf_world_quest_escort_init(LfWorldQuestEscort *self)
{
	(void)self;
}

gdouble
lf_world_quest_escort_get_fraction(LfWorldQuestEscort *self)
{
	g_return_val_if_fail(LF_IS_WORLD_QUEST_ESCORT(self), 0.0);
	return self->fraction;
}

gboolean
lf_world_quest_escort_get_on_road(LfWorldQuestEscort *self)
{
	g_return_val_if_fail(LF_IS_WORLD_QUEST_ESCORT(self), FALSE);
	return self->resolved && self->on_road;
}

gfloat
lf_world_quest_escort_get_length(LfWorldQuestEscort *self)
{
	g_return_val_if_fail(LF_IS_WORLD_QUEST_ESCORT(self), 0.0f);
	return self->resolved ? self->length : LF_WORLD_QUEST_ESCORT_LENGTH;
}

/* =========================================================================
 * Deliver: a parcel for a person at the town's gate
 * ========================================================================= */

struct _LfWorldQuestDeliver {
	LfWorldQuestObjective parent_instance;

	guint64 parcel;
};

G_DEFINE_FINAL_TYPE(LfWorldQuestDeliver, lf_world_quest_deliver, LF_TYPE_WORLD_QUEST_OBJECTIVE)

static LfItemCollection *
player_items(LfSession *session)
{
	LfPlayer *player;

	player = session != NULL ? lf_session_get_player(session) : NULL;
	return player != NULL ? lf_entity_get_items(LF_ENTITY(player)) : NULL;
}

static void
deliver_begin(
	LfWorldQuestObjective *objective,
	LfSession             *session
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfItem) item = NULL;
	g_autofree gchar *name = NULL;
	g_autofree gchar *line = NULL;
	LfWorldQuestDeliver *self;
	LfWorldQuestTemplate *template;
	LfItemTemplateTable *templates;
	LfItemCollection *items;
	LfItem *held;

	self = LF_WORLD_QUEST_DELIVER(objective);
	items = player_items(session);
	templates = session != NULL ? lf_session_get_item_templates(session) : NULL;
	if (self->parcel != 0 || items == NULL || templates == NULL)
		return;
	template = lf_world_quest_objective_get_template(objective);
	item = lf_item_new(templates, template->item_group >= 0 ? (LfItemGroup)template->item_group
	                                                       : LF_ITEM_GROUP_MISC_ITEMS,
	                   template->item_group >= 0 ? template->item_index : 8, &error);
	if (item == NULL) {
		g_clear_error(&error);
		item = lf_item_new(templates, LF_ITEM_GROUP_MISC_ITEMS, 0, &error);
	}
	if (item == NULL) {
		g_message("world quests: no parcel item: %s", error != NULL ? error->message : "?");
		return;
	}
	/* its own name keeps it out of any stack */
	name = g_strdup_printf("Parcel for %s", lf_world_quest_objective_get_target_name(objective));
	lf_item_set_custom_name(item, name);
	held = lf_item_collection_add(items, item);
	self->parcel = lf_item_get_uid(held);
	line = g_strdup_printf("You take the %s.", name);
	lf_session_post_message(session, line);
}

static void
deliver_materialize(
	LfWorldQuestObjective *objective,
	LfSession             *session
){
	lf_wqo_place_person(objective, session, PERSON_SLOT, lf_world_quest_objective_get_target_name(objective),
	                    0.0f, 0.0f);
}

static void
deliver_dematerialize(
	LfWorldQuestObjective *objective,
	LfSession             *session
){
	lf_wqo_remove_person(objective, session, PERSON_SLOT);
}

static gboolean
deliver_handle_event(
	LfWorldQuestObjective *objective,
	LfSession             *session,
	LfHookEvent           *event
){
	g_autofree gchar *line = NULL;
	LfWorldQuestDeliver *self;
	LfItemCollection *items;
	LfItem *parcel;
	guint64 id;

	self = LF_WORLD_QUEST_DELIVER(objective);
	id = clicked_id(event);
	if (id == 0 || id != LF_WORLD_QUEST_LOAD_ID(lf_world_quest_objective_get_uid(objective), PERSON_SLOT))
		return FALSE;
	items = player_items(session);
	parcel = items != NULL && self->parcel != 0 ? lf_item_collection_find(items, self->parcel) : NULL;
	if (parcel == NULL) {
		line = g_strdup_printf("%s: \"You don't have my parcel?\"",
		                       lf_world_quest_objective_get_target_name(objective));
		if (session != NULL)
			lf_session_post_message(session, line);
		return TRUE;
	}
	lf_item_collection_remove(items, parcel);
	self->parcel = 0;
	line = g_strdup_printf("%s takes the parcel.", lf_world_quest_objective_get_target_name(objective));
	lf_session_post_message(session, line);
	lf_wqo_remove_person(objective, session, PERSON_SLOT);
	lf_world_quest_objective_set_progress(objective, 1);
	return TRUE;
}

static gboolean
deliver_get_target(
	LfWorldQuestObjective *objective,
	LfSession             *session,
	gfloat                *out
){
	return person_point(objective, session, out);
}

static gchar *
deliver_describe(LfWorldQuestObjective *objective)
{
	return g_strdup_printf("Deliver the parcel to %s (%d/1)", lf_world_quest_objective_get_target_name(objective),
	                       lf_world_quest_objective_get_progress(objective));
}

static void
deliver_save(
	LfWorldQuestObjective *objective,
	GVariantDict          *dict
){
	g_variant_dict_insert(dict, "parcel", "t", LF_WORLD_QUEST_DELIVER(objective)->parcel);
}

static gboolean
deliver_restore(
	LfWorldQuestObjective  *objective,
	GVariantDict           *dict,
	GError                **error
){
	guint64 parcel;

	(void)error;
	parcel = 0;
	g_variant_dict_lookup(dict, "parcel", "t", &parcel);
	LF_WORLD_QUEST_DELIVER(objective)->parcel = parcel;
	return TRUE;
}

static void
lf_world_quest_deliver_class_init(LfWorldQuestDeliverClass *klass)
{
	LfWorldQuestObjectiveClass *objective_class;

	objective_class = LF_WORLD_QUEST_OBJECTIVE_CLASS(klass);
	objective_class->begin = deliver_begin;
	objective_class->materialize = deliver_materialize;
	objective_class->dematerialize = deliver_dematerialize;
	objective_class->handle_event = deliver_handle_event;
	objective_class->get_target = deliver_get_target;
	objective_class->describe = deliver_describe;
	objective_class->save = deliver_save;
	objective_class->restore = deliver_restore;
}

static void
lf_world_quest_deliver_init(LfWorldQuestDeliver *self)
{
	(void)self;
}

guint64
lf_world_quest_deliver_get_parcel(LfWorldQuestDeliver *self)
{
	g_return_val_if_fail(LF_IS_WORLD_QUEST_DELIVER(self), 0);
	return self->parcel;
}

/* =========================================================================
 * Clear a camp: every foe round the anchor
 * ========================================================================= */

struct _LfWorldQuestClearCamp {
	LfWorldQuestObjective parent_instance;

	guint64 foes[LF_WQO_MAX_PIECES];
	guint32 downed;
};

G_DEFINE_FINAL_TYPE(LfWorldQuestClearCamp, lf_world_quest_clear_camp, LF_TYPE_WORLD_QUEST_OBJECTIVE)

static void
camp_materialize(
	LfWorldQuestObjective *objective,
	LfSession             *session
){
	LfWorldQuestClearCamp *self;

	self = LF_WORLD_QUEST_CLEAR_CAMP(objective);
	place_ring(objective, session, self->foes, (guint)lf_world_quest_objective_get_total(objective), self->downed,
	           7.0f, 7);
}

static void
camp_dematerialize(
	LfWorldQuestObjective *objective,
	LfSession             *session
){
	remove_ring(session, LF_WORLD_QUEST_CLEAR_CAMP(objective)->foes,
	            (guint)lf_world_quest_objective_get_total(objective));
}

static gboolean
camp_handle_event(
	LfWorldQuestObjective *objective,
	LfSession             *session,
	LfHookEvent           *event
){
	LfWorldQuestClearCamp *self;

	(void)session;
	self = LF_WORLD_QUEST_CLEAR_CAMP(objective);
	if (ring_death(event, self->foes, (guint)lf_world_quest_objective_get_total(objective), &self->downed))
		lf_world_quest_objective_set_progress(objective, (gint)bits_set(self->downed));
	return FALSE;
}

static gboolean
camp_get_target(
	LfWorldQuestObjective *objective,
	LfSession             *session,
	gfloat                *out
){
	return lf_wqo_nearest_alive(session, LF_WORLD_QUEST_CLEAR_CAMP(objective)->foes,
	                            (guint)lf_world_quest_objective_get_total(objective), out);
}

static gchar *
camp_describe(LfWorldQuestObjective *objective)
{
	g_autofree gchar *text = NULL;

	text = lf_world_quest_template_format_text(lf_world_quest_objective_get_template(objective));
	return g_strdup_printf("%s (%d/%d)", text, lf_world_quest_objective_get_progress(objective),
	                       lf_world_quest_objective_get_total(objective));
}

static void
camp_save(
	LfWorldQuestObjective *objective,
	GVariantDict          *dict
){
	LfWorldQuestClearCamp *self;

	self = LF_WORLD_QUEST_CLEAR_CAMP(objective);
	g_variant_dict_insert(dict, "downed", "u", self->downed);
	g_variant_dict_insert_value(dict, "foes",
	                            ids_variant(self->foes, (guint)lf_world_quest_objective_get_total(objective)));
}

static gboolean
camp_restore(
	LfWorldQuestObjective  *objective,
	GVariantDict           *dict,
	GError                **error
){
	LfWorldQuestClearCamp *self;
	guint64 ids[LF_WQO_MAX_PIECES];
	guint32 downed;

	self = LF_WORLD_QUEST_CLEAR_CAMP(objective);
	memset(ids, 0, sizeof(ids));
	downed = 0;
	g_variant_dict_lookup(dict, "downed", "u", &downed);
	if (!lookup_ids(dict, "foes", ids, error))
		return FALSE;
	if ((downed >> lf_world_quest_objective_get_total(objective)) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "world quest camp: more foes down than it has");
		return FALSE;
	}
	self->downed = downed;
	memcpy(self->foes, ids, sizeof(ids));
	return TRUE;
}

static void
lf_world_quest_clear_camp_class_init(LfWorldQuestClearCampClass *klass)
{
	LfWorldQuestObjectiveClass *objective_class;

	objective_class = LF_WORLD_QUEST_OBJECTIVE_CLASS(klass);
	objective_class->materialize = camp_materialize;
	objective_class->dematerialize = camp_dematerialize;
	objective_class->handle_event = camp_handle_event;
	objective_class->get_target = camp_get_target;
	objective_class->describe = camp_describe;
	objective_class->save = camp_save;
	objective_class->restore = camp_restore;
}

static void
lf_world_quest_clear_camp_init(LfWorldQuestClearCamp *self)
{
	(void)self;
}

/* =========================================================================
 * Defend: waves at the gate
 * ========================================================================= */

#define WAVE_MAX (6u)

struct _LfWorldQuestDefend {
	LfWorldQuestObjective parent_instance;

	guint64  wave[WAVE_MAX];
	guint    wave_size;
	gboolean wave_up;
	gdouble  pause;
};

G_DEFINE_FINAL_TYPE(LfWorldQuestDefend, lf_world_quest_defend, LF_TYPE_WORLD_QUEST_OBJECTIVE)

/* the next wave: two foes, one more per wave held, from the road south */
static void
spawn_wave(
	LfWorldQuestObjective *objective,
	LfSession             *session
){
	LfWorldQuestDefend *self;
	guint held;
	guint i;

	self = LF_WORLD_QUEST_DEFEND(objective);
	held = (guint)lf_world_quest_objective_get_progress(objective);
	self->wave_size = MIN(WAVE_MAX, 2u + held);
	for (i = 0; i < self->wave_size; i++)
		self->wave[i] = lf_wqo_spawn_foe(objective, session, lf_wqo_foe_mobile(objective, held + i, 7),
		                                 ((gfloat)i - (gfloat)self->wave_size * 0.5f) * 3.0f, -22.0f, NULL, FALSE);
	self->wave_up = TRUE;
	if (held > 0)
		lf_session_post_message(session, "Another wave comes up the road!");
}

static guint
wave_alive(
	LfWorldQuestDefend *self,
	LfSession          *session
){
	guint alive;
	guint i;

	alive = 0;
	for (i = 0; i < self->wave_size; i++)
		if (lf_wqo_find_alive(session, self->wave[i]) != NULL)
			alive++;
	return alive;
}

static void
defend_materialize(
	LfWorldQuestObjective *objective,
	LfSession             *session
){
	LfWorldQuestDefend *self;

	/* a wave that stood when the player left comes again whole */
	self = LF_WORLD_QUEST_DEFEND(objective);
	if (self->wave_up && wave_alive(self, session) > 0)
		return;
	self->wave_up = FALSE;
	self->pause = 0.0;
	spawn_wave(objective, session);
}

static void
defend_dematerialize(
	LfWorldQuestObjective *objective,
	LfSession             *session
){
	LfWorldQuestDefend *self;

	self = LF_WORLD_QUEST_DEFEND(objective);
	remove_ring(session, self->wave, self->wave_size);
	self->wave_size = 0;
	self->wave_up = FALSE;
}

static void
defend_update(
	LfWorldQuestObjective *objective,
	LfSession             *session,
	gdouble                delta
){
	LfWorldQuestDefend *self;

	self = LF_WORLD_QUEST_DEFEND(objective);
	if (self->wave_up) {
		if (wave_alive(self, session) > 0)
			return;
		/* the wave is held */
		self->wave_up = FALSE;
		self->wave_size = 0;
		self->pause = LF_WORLD_QUEST_DEFEND_PAUSE;
		lf_world_quest_objective_set_progress(objective, lf_world_quest_objective_get_progress(objective) + 1);
		return;
	}
	self->pause -= delta;
	if (self->pause <= 0.0)
		spawn_wave(objective, session);
}

static gboolean
defend_get_target(
	LfWorldQuestObjective *objective,
	LfSession             *session,
	gfloat                *out
){
	LfWorldQuestDefend *self;

	self = LF_WORLD_QUEST_DEFEND(objective);
	return lf_wqo_nearest_alive(session, self->wave, self->wave_size, out);
}

static gchar *
defend_describe(LfWorldQuestObjective *objective)
{
	return g_strdup_printf("Hold the gate: waves %d/%d", lf_world_quest_objective_get_progress(objective),
	                       lf_world_quest_objective_get_total(objective));
}

static void
defend_save(
	LfWorldQuestObjective *objective,
	GVariantDict          *dict
){
	g_variant_dict_insert(dict, "pause", "d", LF_WORLD_QUEST_DEFEND(objective)->pause);
}

static gboolean
defend_restore(
	LfWorldQuestObjective  *objective,
	GVariantDict           *dict,
	GError                **error
){
	gdouble pause;

	(void)error;
	pause = 0.0;
	g_variant_dict_lookup(dict, "pause", "d", &pause);
	/* the wave that stood is placed again on the next materialize */
	LF_WORLD_QUEST_DEFEND(objective)->pause = CLAMP(pause, 0.0, LF_WORLD_QUEST_DEFEND_PAUSE);
	LF_WORLD_QUEST_DEFEND(objective)->wave_up = FALSE;
	LF_WORLD_QUEST_DEFEND(objective)->wave_size = 0;
	return TRUE;
}

static void
lf_world_quest_defend_class_init(LfWorldQuestDefendClass *klass)
{
	LfWorldQuestObjectiveClass *objective_class;

	objective_class = LF_WORLD_QUEST_OBJECTIVE_CLASS(klass);
	objective_class->materialize = defend_materialize;
	objective_class->dematerialize = defend_dematerialize;
	objective_class->update = defend_update;
	objective_class->get_target = defend_get_target;
	objective_class->describe = defend_describe;
	objective_class->save = defend_save;
	objective_class->restore = defend_restore;
}

static void
lf_world_quest_defend_init(LfWorldQuestDefend *self)
{
	(void)self;
}

guint
lf_world_quest_defend_get_wave_alive(LfWorldQuestDefend *self)
{
	g_return_val_if_fail(LF_IS_WORLD_QUEST_DEFEND(self), 0);

	/* the size of the wave standing (deaths are counted on the update) */
	return self->wave_up ? self->wave_size : 0;
}

/* =========================================================================
 * The factory
 * ========================================================================= */

LfWorldQuestObjective *
lf_wqo_new_kind(LfWorldQuestKind kind)
{
	GType type;

	switch (kind) {
	case LF_WORLD_QUEST_KIND_GATHER:
		type = LF_TYPE_WORLD_QUEST_GATHER;
		break;
	case LF_WORLD_QUEST_KIND_RESCUE:
		type = LF_TYPE_WORLD_QUEST_RESCUE;
		break;
	case LF_WORLD_QUEST_KIND_ESCORT:
		type = LF_TYPE_WORLD_QUEST_ESCORT;
		break;
	case LF_WORLD_QUEST_KIND_DELIVER:
		type = LF_TYPE_WORLD_QUEST_DELIVER;
		break;
	case LF_WORLD_QUEST_KIND_CLEAR_CAMP:
		type = LF_TYPE_WORLD_QUEST_CLEAR_CAMP;
		break;
	case LF_WORLD_QUEST_KIND_DEFEND:
		type = LF_TYPE_WORLD_QUEST_DEFEND;
		break;
	case LF_WORLD_QUEST_KIND_KILL:
	default:
		type = LF_TYPE_WORLD_QUEST_KILL;
		break;
	}
	return (LfWorldQuestObjective *)g_object_new(type, NULL);
}
