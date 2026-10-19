/*
 * lf-professions.c - professions: gathering, crafting, stations, the bag (M13, U13.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The character's professions on libregnum's LrgProfessionState (skills,
 * caps, known recipes), plus what single player adds around it: chosen
 * specialisations, the materials bag, gather nodes placed in the active
 * space with respawn timers keyed by space, stations found in
 * interiors or placed, the craft's timing act, masterworks and M11
 * tiers on everything made.  See docs/professions/professions.org.
 */

#include "librefall.h"
#include "professions/lf-professions-private.h"
#include "save/lf-save-migrations-private.h"
#include "gear/lf-gear-private.h"

#include <math.h>
#include <string.h>

#define PROFESSIONS_DATA_KEY   "lf-professions"
#define PROFESSIONS_HOOK_OWNER "professions"
#define SKINNED_KEY            "lf-professions-skinned"

/* the timing act of a craft: zone width and perfect band */
#define CRAFT_ZONE_WIDTH    (0.22)
#define CRAFT_PERFECT_WIDTH (0.06)
#define CRAFT_ACT_GRACE     (3.0)

/* G1 (U13.1): exterior spots stay this far inside their pixel and this far off a town's blocks */
#define EXTERIOR_SPOT_MARGIN    (8.0f)
#define EXTERIOR_SPOT_CLEARANCE (2.0f * LF_RMB_TILE_SIDE)

enum {
	HOOK_ACTIVATE,
	HOOK_SPACE,
	HOOK_PIXEL,
	HOOK_PRE_UPDATE,
	HOOK_INVENTORY,
	HOOK_ENCUMBRANCE,
	HOOK_NEW_GAME,
	HOOK_LOAD,
	N_HOOKS
};

enum {
	SIGNAL_CHANGED,
	SIGNAL_CRAFTED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* a gather node placed in the active space */
typedef struct {
	gchar  *node;      /* the table's node id */
	gchar  *key;       /* its respawn timer's key: "<space>#<index>" */
	gfloat  position[3];
} PlacedNode;

/* a station placed in the active space */
typedef struct {
	gchar  *station;
	gfloat  position[3];
	gboolean from_world_data;   /* gaps (G10): placed for the interior entered, taken away on leaving it */
} PlacedStation;

struct _LfProfessions {
	GObject              parent_instance;

	LfProfessionsTable  *table;           /* owned */
	LrgProfessionState  *state;           /* owned */
	LfMaterialsBag      *bag;             /* owned */
	GHashTable          *specs;           /* profession -> specialisation id */
	GHashTable          *timers;          /* node key -> GUINT64 ready-at (boxed) */
	GPtrArray           *nodes;           /* PlacedNode* */
	GPtrArray           *stations;        /* PlacedStation* */
	gchar               *bait;

	/* attachment */
	LfSession           *session;         /* weak pointer */
	LfHookBus           *hooks;           /* owned, nullable */
	gchar               *owner;
	guint                hook_ids[N_HOOKS];
	gulong               container_handler;
	gulong               origin_handler;
	LfWorld             *world;           /* weak pointer while connected */

	/* without a session */
	gboolean             enabled;
	guint64              now;
	gint                 building;
	LfGear              *own_gear;        /* owned, lazily */
	LfItemTemplateTable *templates;       /* owned, nullable */
	LfRandom            *own_random;      /* owned, lazily */

	/* the running craft */
	gchar               *crafting;
	LfTimingAct         *act;
	gchar               *last_result;
	gboolean             last_masterwork;
	gchar               *last_gather;
	gboolean             restored;        /* the section loaded in this load */

	/* M18 (U18.2): online professions */
	gboolean                 stations_anywhere;
	LfProfessionsGatherFunc  gather_func;
	/* M18 integration: the placed node a gather is taking, while it does */
	gboolean                 gathering_placed;
	gfloat                   gathering_at[3];
	gpointer                 gather_data;
	GDestroyNotify           gather_notify;
	gboolean                 delegated;   /* the last gather went to the handler */
	/* G1 (U13.1): exterior nodes are streamed with the terrain's pixels */
	GHashTable              *placed_pixels; /* GINT (y * 1000 + x + 1) -> TRUE */
	/* G1 (M18): the container a skinning comes from, while it does */
	LfContainer             *skinning;
};

G_DEFINE_FINAL_TYPE(LfProfessions, lf_professions, G_TYPE_OBJECT)

static void
placed_node_free(gpointer data)
{
	PlacedNode *n;

	n = (PlacedNode *)data;
	g_free(n->node);
	g_free(n->key);
	g_free(n);
}

static void
placed_station_free(gpointer data)
{
	PlacedStation *s;

	s = (PlacedStation *)data;
	g_free(s->station);
	g_free(s);
}

static void
lf_professions_dispose(GObject *object)
{
	LfProfessions *self;
	guint i;

	self = LF_PROFESSIONS(object);
	if (self->hooks != NULL) {
		for (i = 0; i < N_HOOKS; i++)
			if (self->hook_ids[i] != 0)
				lf_hook_bus_disconnect(self->hooks, self->hook_ids[i]);
		memset(self->hook_ids, 0, sizeof(self->hook_ids));
	}
	g_clear_object(&self->hooks);
	if (self->world != NULL) {
		if (self->origin_handler != 0)
			g_signal_handler_disconnect(self->world, self->origin_handler);
		g_object_remove_weak_pointer(G_OBJECT(self->world), (gpointer *)&self->world);
		self->world = NULL;
	}
	self->origin_handler = 0;
	if (self->session != NULL) {
		if (self->container_handler != 0)
			g_signal_handler_disconnect(self->session, self->container_handler);
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	self->container_handler = 0;
	g_clear_object(&self->act);
	g_clear_object(&self->own_gear);
	g_clear_object(&self->templates);
	g_clear_object(&self->own_random);
	if (self->gather_notify != NULL)
		self->gather_notify(self->gather_data);
	self->gather_func = NULL;
	self->gather_data = NULL;
	self->gather_notify = NULL;
	G_OBJECT_CLASS(lf_professions_parent_class)->dispose(object);
}

static void
lf_professions_finalize(GObject *object)
{
	LfProfessions *self;

	self = LF_PROFESSIONS(object);
	g_clear_object(&self->table);
	g_clear_object(&self->state);
	g_clear_object(&self->bag);
	g_hash_table_unref(self->specs);
	g_hash_table_unref(self->timers);
	g_ptr_array_unref(self->nodes);
	g_ptr_array_unref(self->stations);
	g_hash_table_unref(self->placed_pixels);
	g_free(self->bait);
	g_free(self->owner);
	g_free(self->crafting);
	g_free(self->last_result);
	g_free(self->last_gather);
	G_OBJECT_CLASS(lf_professions_parent_class)->finalize(object);
}

static void
lf_professions_class_init(LfProfessionsClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_professions_dispose;
	object_class->finalize = lf_professions_finalize;

	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL,
	                                       NULL, NULL, G_TYPE_NONE, 0);
	signals[SIGNAL_CRAFTED] = g_signal_new("crafted", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL,
	                                       NULL, NULL, G_TYPE_NONE, 3, G_TYPE_STRING, G_TYPE_INT,
	                                       G_TYPE_BOOLEAN);
}

static void
lf_professions_init(LfProfessions *self)
{
	self->bag = lf_materials_bag_new();
	self->specs = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	self->timers = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	self->nodes = g_ptr_array_new_with_free_func(placed_node_free);
	self->stations = g_ptr_array_new_with_free_func(placed_station_free);
	self->placed_pixels = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->enabled = TRUE;
	self->building = -1;
	self->state = lrg_profession_state_new(LRG_PROFESSION_STATE_MAX_PROFESSIONS);
}

LfProfessions *
lf_professions_new(LfProfessionsTable *table)
{
	LfProfessions *self;

	if (table == NULL)
		table = lf_professions_table_get_default();
	if (table == NULL)
		return NULL;
	self = (LfProfessions *)g_object_new(LF_TYPE_PROFESSIONS, NULL);
	self->table = (LfProfessionsTable *)g_object_ref(table);
	return self;
}

/* =========================================================================
 * Helpers
 * ========================================================================= */

static LfConfig *
config_of(LfProfessions *self)
{
	return self->session != NULL ? lf_session_get_config(self->session) : NULL;
}

static gboolean
option_bool(
	LfProfessions *self,
	const gchar   *name,
	gboolean       fallback
){
	LfConfig *config;
	gboolean value;

	config = config_of(self);
	if (config == NULL)
		return fallback;
	value = fallback;
	g_object_get(config, name, &value, NULL);
	return value;
}

static const LfPtData *
data_of(LfProfessions *self)
{
	return lf_professions_table_get_data(self->table);
}

static LfRandom *
random_of(
	LfProfessions *self,
	LfRandom      *given
){
	if (given != NULL)
		return given;
	if (self->session != NULL && lf_session_get_random(self->session) != NULL)
		return lf_session_get_random(self->session);
	if (self->own_random == NULL)
		self->own_random = lf_random_new(13);
	return self->own_random;
}

static LfEntity *
player_of(LfProfessions *self)
{
	LfPlayer *player;

	player = self->session != NULL ? lf_session_get_player(self->session) : NULL;
	return player != NULL ? LF_ENTITY(player) : NULL;
}

static LfGear *
gear_of(LfProfessions *self)
{
	LfGear *gear;

	gear = self->session != NULL ? lf_gear_get_for_session(self->session) : NULL;
	if (gear != NULL)
		return gear;
	if (self->own_gear == NULL)
		self->own_gear = lf_gear_new(NULL);
	return self->own_gear;
}

static LfItemTemplateTable *
templates_of(LfProfessions *self)
{
	if (self->session != NULL && lf_session_get_item_templates(self->session) != NULL)
		return lf_session_get_item_templates(self->session);
	return self->templates;
}

static void
changed(LfProfessions *self)
{
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

static void
message(
	LfProfessions *self,
	const gchar   *text
){
	if (self->session != NULL)
		lf_session_post_message(self->session, text);
}

/* a libregnum progression error as librefall's "not allowed" */
static void
convert_error(
	GError      **error,
	GError       *source,
	const gchar  *what
){
	if (source == NULL)
		return;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s: %s", what, source->message);
}

/* the character's level (1 without one) */
static guint
level_of(LfEntity *entity)
{
	return entity != NULL ? (guint)MAX(1, lf_entity_get_level(entity)) : 1u;
}

/* every recipe definition of the table */
static GPtrArray *
recipe_defs(LfProfessions *self)
{
	const LfPtData *d;
	GPtrArray *defs;
	guint i;

	d = data_of(self);
	defs = g_ptr_array_new();
	for (i = 0; i < d->recipes->len; i++)
		g_ptr_array_add(defs, ((LfPtRecipe *)g_ptr_array_index(d->recipes, i))->def);
	return defs;
}

/* learns starter recipes the skill now reaches */
static void
learn_starters(LfProfessions *self)
{
	g_autoptr(GPtrArray) defs = NULL;

	defs = recipe_defs(self);
	lrg_profession_state_learn_starter_recipes(self->state, defs);
}

/* a skill-up roll on @band */
static guint
skill_up(
	LfProfessions      *self,
	const gchar        *profession,
	const LrgSkillBand *band,
	LfRandom           *random
){
	guint gained;

	gained = lrg_profession_state_try_skill_up(self->state, profession, band, lf_random_double(random));
	if (gained > 0) {
		learn_starters(self);
		if (self->session != NULL) {
			g_autofree gchar *text = NULL;

			text = g_strdup_printf("Your %s skill rises to %u.",
			                       lf_professions_table_get_name(self->table, profession),
			                       lrg_profession_state_get_skill(self->state, profession));
			message(self, text);
		}
	}
	return gained;
}

/* the tier stored for a yield: common, uncommon or rare by the skill */
static LfItemTier
roll_tier(
	LfProfessions *self,
	gint           over,
	LfRandom      *random
){
	const LfPtData *d;
	gdouble scale;
	gdouble rare;
	gdouble uncommon;
	gdouble roll;

	d = data_of(self);
	scale = 1.0 + (gdouble)MAX(over, 0) / 25.0;
	rare = MIN(1000.0, d->gather_rare * scale);
	uncommon = MIN(1000.0 - rare, d->gather_uncommon * scale);
	roll = lf_random_double(random) * 1000.0;
	if (roll < rare)
		return LF_ITEM_TIER_RARE;
	if (roll < rare + uncommon)
		return LF_ITEM_TIER_UNCOMMON;
	return LF_ITEM_TIER_COMMON;
}

/* =========================================================================
 * Options and state
 * ========================================================================= */

LfProfessionsTable *
lf_professions_get_table(LfProfessions *self)
{
	g_return_val_if_fail(LF_IS_PROFESSIONS(self), NULL);
	return self->table;
}

LfMaterialsBag *
lf_professions_get_bag(LfProfessions *self)
{
	g_return_val_if_fail(LF_IS_PROFESSIONS(self), NULL);
	return self->bag;
}

gboolean
lf_professions_is_enabled(LfProfessions *self)
{
	g_return_val_if_fail(LF_IS_PROFESSIONS(self), FALSE);

	if (self->session != NULL)
		return option_bool(self, "professions-enabled", FALSE);
	return self->enabled;
}

void
lf_professions_set_enabled(
	LfProfessions *self,
	gboolean       enabled
){
	g_return_if_fail(LF_IS_PROFESSIONS(self));
	self->enabled = enabled;
}

void
lf_professions_set_item_templates(
	LfProfessions       *self,
	LfItemTemplateTable *templates
){
	g_return_if_fail(LF_IS_PROFESSIONS(self));

	if (templates != NULL)
		g_object_ref(templates);
	g_clear_object(&self->templates);
	self->templates = templates;
}

void
lf_professions_set_time(
	LfProfessions *self,
	guint64        seconds
){
	g_return_if_fail(LF_IS_PROFESSIONS(self));
	self->now = seconds;
}

guint64
lf_professions_get_time(LfProfessions *self)
{
	g_return_val_if_fail(LF_IS_PROFESSIONS(self), 0);

	if (self->session != NULL && lf_session_get_world_time(self->session) != NULL)
		return lf_world_time_to_seconds(lf_session_get_world_time(self->session));
	return self->now;
}

/* =========================================================================
 * Professions, ranks, specialisations, recipes
 * ========================================================================= */

gboolean
lf_professions_learn(
	LfProfessions  *self,
	const gchar    *profession,
	GError        **error
){
	g_autoptr(GError) local = NULL;
	const LfPtProfession *p;

	g_return_val_if_fail(LF_IS_PROFESSIONS(self), FALSE);

	p = lf_professions_table_find_profession(self->table, profession);
	if (p == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no profession \"%s\"", profession != NULL ? profession : "");
		return FALSE;
	}
	if (!lrg_profession_state_learn(self->state, p->def, self->session != NULL ? level_of(player_of(self)) : 1000u,
	                                &local)) {
		convert_error(error, local, p->name);
		return FALSE;
	}
	learn_starters(self);
	changed(self);
	return TRUE;
}

gboolean
lf_professions_unlearn(
	LfProfessions *self,
	const gchar   *profession
){
	g_return_val_if_fail(LF_IS_PROFESSIONS(self), FALSE);

	if (profession == NULL || !lrg_profession_state_unlearn(self->state, profession))
		return FALSE;
	g_hash_table_remove(self->specs, profession);
	changed(self);
	return TRUE;
}

gboolean
lf_professions_knows(
	LfProfessions *self,
	const gchar   *profession
){
	g_return_val_if_fail(LF_IS_PROFESSIONS(self), FALSE);
	return profession != NULL && lrg_profession_state_knows(self->state, profession);
}

gchar **
lf_professions_get_known(LfProfessions *self)
{
	g_autoptr(GPtrArray) known = NULL;
	gchar **ids;
	guint i;

	g_return_val_if_fail(LF_IS_PROFESSIONS(self), NULL);

	known = lrg_profession_state_get_professions(self->state);
	ids = g_new0(gchar *, known->len + 1);
	for (i = 0; i < known->len; i++)
		ids[i] = g_strdup((const gchar *)g_ptr_array_index(known, i));
	return ids;
}

guint
lf_professions_get_skill(
	LfProfessions *self,
	const gchar   *profession
){
	g_return_val_if_fail(LF_IS_PROFESSIONS(self), 0);
	return profession != NULL ? lrg_profession_state_get_skill(self->state, profession) : 0;
}

guint
lf_professions_get_max_skill(
	LfProfessions *self,
	const gchar   *profession
){
	g_return_val_if_fail(LF_IS_PROFESSIONS(self), 0);
	return profession != NULL ? lrg_profession_state_get_max_skill(self->state, profession) : 0;
}

gboolean
lf_professions_set_skill(
	LfProfessions *self,
	const gchar   *profession,
	guint          skill
){
	guint cap;

	g_return_val_if_fail(LF_IS_PROFESSIONS(self), FALSE);

	if (!lf_professions_knows(self, profession))
		return FALSE;
	cap = lrg_profession_state_get_max_skill(self->state, profession);
	lrg_profession_state_set_skill(self->state, profession, MIN(MAX(skill, 1u), cap), cap);
	learn_starters(self);
	changed(self);
	return TRUE;
}

gint
lf_professions_get_rank(
	LfProfessions *self,
	const gchar   *profession
){
	const LfPtProfession *p;

	g_return_val_if_fail(LF_IS_PROFESSIONS(self), -1);

	p = lf_professions_table_find_profession(self->table, profession);
	if (p == NULL || !lf_professions_knows(self, profession))
		return -1;
	return lrg_profession_def_get_tier_for_cap(p->def, lrg_profession_state_get_max_skill(self->state,
	                                                                                     profession));
}

const gchar *
lf_professions_get_rank_name(
	LfProfessions *self,
	const gchar   *profession
){
	const LfPtProfession *p;
	const LrgProfessionTier *tier;
	gint rank;

	g_return_val_if_fail(LF_IS_PROFESSIONS(self), NULL);

	rank = lf_professions_get_rank(self, profession);
	p = lf_professions_table_find_profession(self->table, profession);
	if (rank < 0 || p == NULL)
		return NULL;
	tier = lrg_profession_def_get_tier(p->def, (guint)rank);
	return tier != NULL ? tier->name : NULL;
}

gint
lf_professions_get_train_cost(
	LfProfessions  *self,
	const gchar    *profession,
	guint           level,
	GError        **error
){
	g_autoptr(GError) local = NULL;
	const LfPtProfession *p;
	const LrgProfessionTier *tier;

	g_return_val_if_fail(LF_IS_PROFESSIONS(self), -1);

	p = lf_professions_table_find_profession(self->table, profession);
	if (p == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no profession \"%s\"", profession != NULL ? profession : "");
		return -1;
	}
	tier = NULL;
	if (!lrg_profession_state_can_train(self->state, p->def, level, &tier, &local)) {
		convert_error(error, local, p->name);
		return -1;
	}
	return tier != NULL ? (gint)tier->cost : 0;
}

gboolean
lf_professions_train(
	LfProfessions  *self,
	const gchar    *profession,
	LfEntity       *payer,
	GError        **error
){
	g_autoptr(GError) local = NULL;
	const LfPtProfession *p;
	guint level;
	gint cost;

	g_return_val_if_fail(LF_IS_PROFESSIONS(self), FALSE);

	level = payer != NULL ? level_of(payer) : 1000u;
	cost = lf_professions_get_train_cost(self, profession, level, error);
	if (cost < 0)
		return FALSE;
	p = lf_professions_table_find_profession(self->table, profession);
	if (payer != NULL && lf_entity_get_gold(payer) < cost) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s: the next rank costs %d gold", p->name, cost);
		return FALSE;
	}
	if (!lrg_profession_state_train(self->state, p->def, level, &local)) {
		convert_error(error, local, p->name);
		return FALSE;
	}
	if (payer != NULL)
		lf_entity_set_gold(payer, lf_entity_get_gold(payer) - cost);
	learn_starters(self);
	changed(self);
	return TRUE;
}

gboolean
lf_professions_specialise(
	LfProfessions  *self,
	const gchar    *profession,
	const gchar    *specialisation,
	GError        **error
){
	const LfPtSpec *spec;
	gint rank;

	g_return_val_if_fail(LF_IS_PROFESSIONS(self), FALSE);

	spec = lf_professions_table_find_spec(self->table, profession, specialisation);
	if (spec == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s has no specialisation \"%s\"",
		            profession != NULL ? profession : "", specialisation != NULL ? specialisation : "");
		return FALSE;
	}
	rank = lf_professions_get_rank(self, profession);
	if (rank < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "learn %s first",
		            lf_professions_table_get_name(self->table, profession));
		return FALSE;
	}
	if (g_hash_table_contains(self->specs, profession)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "you already specialised as a %s",
		            lf_professions_table_get_name(self->table, profession));
		return FALSE;
	}
	if ((guint)rank < spec->rank) {
		const LfPtProfession *p = lf_professions_table_find_profession(self->table, profession);
		const LrgProfessionTier *needed = lrg_profession_def_get_tier(p->def, spec->rank);

		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "a %s needs the rank of %s", spec->name,
		            needed != NULL && needed->name != NULL ? needed->name : "?");
		return FALSE;
	}
	g_hash_table_insert(self->specs, g_strdup(profession), g_strdup(specialisation));
	changed(self);
	return TRUE;
}

const gchar *
lf_professions_get_specialisation(
	LfProfessions *self,
	const gchar   *profession
){
	g_return_val_if_fail(LF_IS_PROFESSIONS(self), NULL);
	return profession != NULL ? (const gchar *)g_hash_table_lookup(self->specs, profession) : NULL;
}

gboolean
lf_professions_learn_recipe(
	LfProfessions  *self,
	const gchar    *recipe,
	LfEntity       *payer,
	GError        **error
){
	g_autoptr(GError) local = NULL;
	const LfPtRecipe *r;

	g_return_val_if_fail(LF_IS_PROFESSIONS(self), FALSE);

	r = lf_professions_table_find_recipe(self->table, recipe);
	if (r == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no recipe \"%s\"", recipe != NULL ? recipe : "");
		return FALSE;
	}
	if (r->spec != NULL && g_strcmp0(lf_professions_get_specialisation(self, r->profession), r->spec) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s is a %s's recipe", r->name,
		            lf_professions_table_find_spec(self->table, r->profession, r->spec)->name);
		return FALSE;
	}
	if (payer != NULL && lf_entity_get_gold(payer) < r->cost) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s costs %d gold", r->name, r->cost);
		return FALSE;
	}
	if (!lrg_profession_state_learn_recipe(self->state, r->def, &local)) {
		convert_error(error, local, r->name);
		return FALSE;
	}
	if (payer != NULL)
		lf_entity_set_gold(payer, lf_entity_get_gold(payer) - r->cost);
	changed(self);
	return TRUE;
}

gboolean
lf_professions_knows_recipe(
	LfProfessions *self,
	const gchar   *recipe
){
	g_return_val_if_fail(LF_IS_PROFESSIONS(self), FALSE);
	return recipe != NULL && lrg_profession_state_knows_recipe(self->state, recipe);
}

gchar **
lf_professions_get_recipes(
	LfProfessions *self,
	const gchar   *profession
){
	g_auto(GStrv) all = NULL;
	GPtrArray *known;
	guint i;

	g_return_val_if_fail(LF_IS_PROFESSIONS(self), NULL);

	/* the table's order (by skill), filtered to what is known */
	all = lf_professions_table_get_recipe_ids(self->table, profession);
	known = g_ptr_array_new();
	for (i = 0; all[i] != NULL; i++)
		if (lrg_profession_state_knows_recipe(self->state, all[i]))
			g_ptr_array_add(known, g_strdup(all[i]));
	g_ptr_array_add(known, NULL);
	return (gchar **)g_ptr_array_free(known, FALSE);
}

/* =========================================================================
 * Gathering
 * ========================================================================= */

/* one yield through profession-gathered: may change count and tier */
static gint
emit_gathered(
	LfProfessions *self,
	const LfPtNode *node,
	const gchar   *material,
	LfItemTier    *tier,
	gint           count
){
	g_autoptr(LfHookEvent) event = NULL;
	const gchar *nick;
	gint value;

	if (self->hooks == NULL)
		return count;
	event = lf_hook_event_new(LF_HOOK_PROFESSION_GATHERED);
	lf_hook_event_set_string(event, "profession", node->profession);
	lf_hook_event_set_string(event, "node", node->id);
	lf_hook_event_set_string(event, "material", material);
	lf_hook_event_set_string(event, "tier", lf_enum_to_nick(LF_TYPE_ITEM_TIER, (gint)*tier));
	lf_hook_event_set_int(event, "count", count);
	lf_hook_bus_emit(self->hooks, event);
	nick = lf_hook_event_get_string(event, "tier");
	if (nick != NULL && lf_enum_from_nick(LF_TYPE_ITEM_TIER, nick, &value) && value > LF_ITEM_TIER_NONE &&
	    value < LF_ITEM_TIER_COUNT)
		*tier = (LfItemTier)value;
	return (gint)CLAMP(lf_hook_event_get_int(event, "count", count), 0, 10000);
}

gint
lf_professions_gather(
	LfProfessions  *self,
	const gchar    *node,
	LfRandom       *random,
	GError        **error
){
	g_autoptr(GError) local = NULL;
	const LfPtNode *n;
	const LfPtData *d;
	GString *lines;
	gint over;
	gint total;
	guint i;

	g_return_val_if_fail(LF_IS_PROFESSIONS(self), -1);

	n = lf_professions_table_find_node(self->table, node);
	if (n == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no gather node \"%s\"", node != NULL ? node : "");
		return -1;
	}
	/* M18: online, the realm rolls the yield (the handler sends it) */
	self->delegated = FALSE;
	if (self->gather_func != NULL && self->gather_func(self, n->id, self->gather_data)) {
		self->delegated = TRUE;
		g_clear_pointer(&self->last_gather, g_free);
		return 0;
	}
	if (!lrg_profession_state_can_gather(self->state, n->def, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "it needs %s %d",
		            lf_professions_table_get_name(self->table, n->profession), n->skill);
		return -1;
	}
	random = random_of(self, random);
	d = data_of(self);

	/* --- the yields: chance, count, the skill's extra unit, the tier --- */
	over = (gint)lrg_profession_state_get_skill(self->state, n->profession) - n->skill;
	lines = g_string_new(NULL);
	total = 0;
	for (i = 0; i < n->yields->len; i++) {
		const LfPtYield *y;
		LfItemTier tier;
		gint count;
		gint bonus;

		y = (const LfPtYield *)g_ptr_array_index(n->yields, i);
		if (lf_random_double(random) * 1000.0 >= (gdouble)y->chance)
			continue;
		count = lf_random_range_inclusive(random, y->lo, y->hi);
		bonus = MIN(d->gather_skill_cap, MAX(over, 0) * d->gather_per_skill);
		if (lf_random_double(random) * 1000.0 < (gdouble)bonus)
			count++;
		tier = roll_tier(self, over, random);
		count = emit_gathered(self, n, y->material, &tier, count);
		if (count <= 0)
			continue;
		lf_materials_bag_add(self->bag, y->material, tier, count);
		total += count;
		g_string_append_printf(lines, "%s%s %s %d", lines->len > 0 ? "\n" : "", y->material,
		                       lf_enum_to_nick(LF_TYPE_ITEM_TIER, (gint)tier), count);
	}
	g_free(self->last_gather);
	self->last_gather = g_string_free(lines, FALSE);

	skill_up(self, n->profession, lrg_gather_node_def_get_band(n->def), random);
	changed(self);
	return total;
}

const gchar *
lf_professions_get_last_gather(LfProfessions *self)
{
	g_return_val_if_fail(LF_IS_PROFESSIONS(self), NULL);
	return self->last_gather;
}

/* the space part of a node key */
static gchar *
space_key_of(LfProfessions *self)
{
	LfWorld *world;

	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	return world != NULL ? lf_world_get_space_key(world) : g_strdup("none");
}

gint
lf_professions_add_node(
	LfProfessions *self,
	const gchar   *node,
	const gfloat  *position
){
	g_autofree gchar *space = NULL;
	const LfPtNode *n;
	PlacedNode *placed;

	g_return_val_if_fail(LF_IS_PROFESSIONS(self), -1);
	g_return_val_if_fail(position != NULL, -1);

	n = lf_professions_table_find_node(self->table, node);
	if (n == NULL)
		return -1;
	space = space_key_of(self);
	placed = g_new0(PlacedNode, 1);
	placed->node = g_strdup(n->id);
	placed->key = g_strdup_printf("%s#%u", space, self->nodes->len);
	memcpy(placed->position, position, sizeof(placed->position));
	g_ptr_array_add(self->nodes, placed);
	changed(self);
	return (gint)self->nodes->len - 1;
}

void
lf_professions_clear_nodes(LfProfessions *self)
{
	g_return_if_fail(LF_IS_PROFESSIONS(self));

	if (self->nodes->len == 0)
		return;
	g_ptr_array_set_size(self->nodes, 0);
	changed(self);
}

guint
lf_professions_get_node_count(LfProfessions *self)
{
	g_return_val_if_fail(LF_IS_PROFESSIONS(self), 0);
	return self->nodes->len;
}

/* world seconds until a node key grows back (0: ready) */
static guint64
respawn_left(
	LfProfessions *self,
	const gchar   *key
){
	const guint64 *ready_at;
	guint64 now;

	ready_at = (const guint64 *)g_hash_table_lookup(self->timers, key);
	if (ready_at == NULL)
		return 0;
	now = lf_professions_get_time(self);
	return *ready_at > now ? *ready_at - now : 0;
}

gboolean
lf_professions_get_node(
	LfProfessions  *self,
	guint           index,
	const gchar   **out_node,
	gfloat         *position,
	gboolean       *out_ready,
	guint64        *out_respawn
){
	const PlacedNode *n;
	guint64 left;

	g_return_val_if_fail(LF_IS_PROFESSIONS(self), FALSE);

	if (index >= self->nodes->len)
		return FALSE;
	n = (const PlacedNode *)g_ptr_array_index(self->nodes, index);
	left = respawn_left(self, n->key);
	if (out_node != NULL)
		*out_node = n->node;
	if (position != NULL)
		memcpy(position, n->position, sizeof(n->position));
	if (out_ready != NULL)
		*out_ready = left == 0;
	if (out_respawn != NULL)
		*out_respawn = left;
	return TRUE;
}

gint
lf_professions_gather_node(
	LfProfessions  *self,
	guint           index,
	LfRandom       *random,
	GError        **error
){
	const PlacedNode *placed;
	const LfPtNode *n;
	guint64 *ready_at;
	guint64 left;
	gint gathered;

	g_return_val_if_fail(LF_IS_PROFESSIONS(self), -1);

	if (index >= self->nodes->len) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no gather node %u here", index);
		return -1;
	}
	placed = (const PlacedNode *)g_ptr_array_index(self->nodes, index);
	left = respawn_left(self, placed->key);
	if (left > 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "it grows back in %" G_GUINT64_FORMAT " hours",
		            (left + 3599) / 3600);
		return -1;
	}
	/* the gather handler may ask where the node stands */
	self->gathering_placed = TRUE;
	memcpy(self->gathering_at, placed->position, sizeof(self->gathering_at));
	gathered = lf_professions_gather(self, placed->node, random, error);
	self->gathering_placed = FALSE;
	if (gathered < 0)
		return -1;
	n = lf_professions_table_find_node(self->table, placed->node);
	ready_at = g_new(guint64, 1);
	*ready_at = lf_professions_get_time(self) + (guint64)llround(n->respawn_hours * 3600.0);
	g_hash_table_insert(self->timers, g_strdup(placed->key), ready_at);
	changed(self);
	return gathered;
}

gint
lf_professions_find_node(
	LfProfessions *self,
	const gfloat  *eye,
	const gfloat  *direction
){
	gfloat best_t;
	gint best;
	guint i;

	g_return_val_if_fail(LF_IS_PROFESSIONS(self), -1);
	g_return_val_if_fail(eye != NULL && direction != NULL, -1);

	best = -1;
	best_t = G_MAXFLOAT;
	for (i = 0; i < self->nodes->len; i++) {
		const PlacedNode *n;
		gfloat centre[3];
		gfloat t;
		gfloat dx;
		gfloat dy;
		gfloat dz;
		gfloat len;

		n = (const PlacedNode *)g_ptr_array_index(self->nodes, i);
		if (respawn_left(self, n->key) > 0)
			continue;
		/* the flat's middle, half a metre up */
		centre[0] = n->position[0] - eye[0];
		centre[1] = n->position[1] + 0.5f - eye[1];
		centre[2] = n->position[2] - eye[2];
		len = sqrtf(direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2]);
		if (len <= 0.0f)
			return -1;
		t = (centre[0] * direction[0] + centre[1] * direction[1] + centre[2] * direction[2]) / len;
		if (t < 0.0f || t > LF_PROFESSIONS_REACH + 0.5f)
			continue;
		dx = centre[0] - direction[0] / len * t;
		dy = centre[1] - direction[1] / len * t;
		dz = centre[2] - direction[2] / len * t;
		if (dx * dx + dy * dy + dz * dz > 0.8f * 0.8f)
			continue;
		if (t < best_t) {
			best_t = t;
			best = (gint)i;
		}
	}
	return best;
}

gint
lf_professions_skin(
	LfProfessions  *self,
	gint            mobile,
	LfRandom       *random,
	GError        **error
){
	const LfPtData *d;
	guint i;
	guint j;

	g_return_val_if_fail(LF_IS_PROFESSIONS(self), -1);

	d = data_of(self);
	for (i = 0; i < d->nodes->len; i++) {
		const LfPtNode *n = (const LfPtNode *)g_ptr_array_index(d->nodes, i);

		if ((n->places & LF_PT_PLACE_CORPSE) == 0)
			continue;
		for (j = 0; j < n->mobiles->len; j++)
			if (g_array_index(n->mobiles, gint, j) == mobile)
				return lf_professions_gather(self, n->id, random, error);
	}
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "nothing skins foe %d", mobile);
	return -1;
}

void
lf_professions_translate(
	LfProfessions *self,
	const gfloat  *offset
){
	guint i;

	g_return_if_fail(LF_IS_PROFESSIONS(self));
	g_return_if_fail(offset != NULL);

	for (i = 0; i < self->nodes->len; i++) {
		PlacedNode *n = (PlacedNode *)g_ptr_array_index(self->nodes, i);

		n->position[0] += offset[0];
		n->position[1] += offset[1];
		n->position[2] += offset[2];
	}
	for (i = 0; i < self->stations->len; i++) {
		PlacedStation *s = (PlacedStation *)g_ptr_array_index(self->stations, i);

		s->position[0] += offset[0];
		s->position[1] += offset[1];
		s->position[2] += offset[2];
	}
}

/* =========================================================================
 * Stations
 * ========================================================================= */

void
lf_professions_set_building(
	LfProfessions *self,
	gint           building_type
){
	g_return_if_fail(LF_IS_PROFESSIONS(self));
	self->building = building_type;
}

gboolean
lf_professions_add_station(
	LfProfessions *self,
	const gchar   *station,
	const gfloat  *position
){
	PlacedStation *s;

	g_return_val_if_fail(LF_IS_PROFESSIONS(self), FALSE);
	g_return_val_if_fail(position != NULL, FALSE);

	if (lf_professions_table_find_station(self->table, station) == NULL)
		return FALSE;
	s = g_new0(PlacedStation, 1);
	s->station = g_strdup(station);
	memcpy(s->position, position, sizeof(s->position));
	g_ptr_array_add(self->stations, s);
	changed(self);
	return TRUE;
}

/* the interior's building type the player stands in, -1 outside */
static gint
building_here(LfProfessions *self)
{
	LfWorld *world;
	gint type;

	if (self->session == NULL)
		return self->building;
	world = lf_session_get_world(self->session);
	type = -1;
	if (world == NULL || !lf_world_get_interior(world, NULL, &type))
		return -1;
	return type;
}

gboolean
lf_professions_station_available(
	LfProfessions *self,
	const gchar   *station
){
	const LfPtStation *s;
	gfloat feet[3];
	gint building;
	guint i;

	g_return_val_if_fail(LF_IS_PROFESSIONS(self), FALSE);

	if (station == NULL)
		return TRUE;
	s = lf_professions_table_find_station(self->table, station);
	if (s == NULL)
		return FALSE;
	if (self->stations_anywhere || option_bool(self, "professions-stations-anywhere", FALSE))
		return TRUE;
	building = building_here(self);
	if (building >= 0 && building < 64 && (s->buildings & (G_GUINT64_CONSTANT(1) << building)) != 0)
		return TRUE;
	/* a placed station in reach */
	if (self->stations->len == 0)
		return FALSE;
	if (self->session == NULL || lf_session_get_player(self->session) == NULL)
		return FALSE;
	lf_session_get_player_position(self->session, feet);
	for (i = 0; i < self->stations->len; i++) {
		const PlacedStation *p = (const PlacedStation *)g_ptr_array_index(self->stations, i);
		gfloat dx = p->position[0] - feet[0];
		gfloat dy = p->position[1] - feet[1];
		gfloat dz = p->position[2] - feet[2];

		if (g_strcmp0(p->station, station) == 0 &&
		    dx * dx + dy * dy + dz * dz <= LF_PROFESSIONS_REACH * LF_PROFESSIONS_REACH)
			return TRUE;
	}
	return FALSE;
}

/* =========================================================================
 * Crafting
 * ========================================================================= */

/* LrgItemCountFunc over the bag */
static guint
bag_count(
	const gchar *item_id,
	gpointer     user_data
){
	return (guint)MAX(0, lf_materials_bag_get_total(LF_MATERIALS_BAG(user_data), item_id));
}

gboolean
lf_professions_can_craft(
	LfProfessions  *self,
	const gchar    *recipe,
	GError        **error
){
	g_autoptr(GError) local = NULL;
	const LfPtRecipe *r;
	guint i;

	g_return_val_if_fail(LF_IS_PROFESSIONS(self), FALSE);

	r = lf_professions_table_find_recipe(self->table, recipe);
	if (r == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no recipe \"%s\"", recipe != NULL ? recipe : "");
		return FALSE;
	}
	if (!lrg_profession_state_knows_recipe(self->state, r->id)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "you do not know %s", r->name);
		return FALSE;
	}
	if (!lf_professions_station_available(self, r->station)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s needs a %s", r->name,
		            lf_professions_table_get_name(self->table, r->station));
		return FALSE;
	}
	if (!lrg_profession_state_can_craft(self->state, r->def, 1, bag_count, self->bag, &local)) {
		/* name the first missing reagent */
		for (i = 0; i < r->reagents->len; i++) {
			const LfPtYield *y = (const LfPtYield *)g_ptr_array_index(r->reagents, i);

			if (lf_materials_bag_get_total(self->bag, y->material) < y->lo) {
				g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s needs %d %s (you have %d)", r->name,
				            y->lo, lf_professions_table_get_name(self->table, y->material),
				            lf_materials_bag_get_total(self->bag, y->material));
				return FALSE;
			}
		}
		convert_error(error, local, r->name);
		return FALSE;
	}
	return TRUE;
}

gint
lf_professions_get_masterwork_chance(
	LfProfessions *self,
	const gchar   *recipe,
	LfTimingGrade  grade
){
	const LfPtRecipe *r;
	const LfPtData *d;
	const LfPtSpec *spec;
	const gchar *chosen;
	gint chance;
	gint over;

	g_return_val_if_fail(LF_IS_PROFESSIONS(self), 0);

	r = lf_professions_table_find_recipe(self->table, recipe);
	if (r == NULL || grade == LF_TIMING_GRADE_MISS)
		return 0;
	d = data_of(self);
	over = MAX(0, (gint)lf_professions_get_skill(self, r->profession) - r->skill);
	chance = d->mw_base + over * d->mw_per_skill;
	/* the specialisation: its own recipes fully, the rest of its craft by half */
	chosen = lf_professions_get_specialisation(self, r->profession);
	spec = lf_professions_table_find_spec(self->table, r->profession, chosen);
	if (spec != NULL)
		chance += r->spec != NULL && g_strcmp0(r->spec, spec->id) == 0 ? spec->masterwork : spec->masterwork / 2;
	chance = MIN(chance, d->mw_cap);
	if (grade == LF_TIMING_GRADE_PERFECT)
		chance = chance * d->mw_perfect / 100;
	return CLAMP(chance, 0, 1000);
}

/* the potion recipe key of a potion-recipes.yaml name, 0 for none */
static gint
potion_key(
	LfEffectRegistry *registry,
	const gchar      *name
){
	g_autoptr(GArray) keys = NULL;
	guint i;

	keys = lf_effect_registry_get_recipe_keys(registry);
	for (i = 0; i < keys->len; i++) {
		const LfPotionRecipe *recipe;

		recipe = lf_effect_registry_get_recipe(registry, g_array_index(keys, gint, i));
		if (recipe != NULL && g_strcmp0(recipe->name, name) == 0)
			return g_array_index(keys, gint, i);
	}
	return 0;
}

/* makes the item of an item, potion or gem product (before reagents go) */
static LfItem *
make_product_item(
	LfProfessions     *self,
	const LfPtRecipe  *r,
	gint               count,
	GError           **error
){
	LfItemTemplateTable *templates;
	LfItem *item;

	templates = templates_of(self);
	if (templates == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s: there is no item data", r->name);
		return NULL;
	}
	item = NULL;
	switch (r->product) {
	case LF_PT_PRODUCT_ITEM:
		if (r->group == LF_ITEM_GROUP_WEAPONS && r->material >= 0)
			item = lf_item_new_weapon(templates, r->index, r->material, error);
		else if (r->group == LF_ITEM_GROUP_ARMOR && r->material >= 0)
			item = lf_item_new_armor(templates, r->index, r->material, error);
		else
			item = lf_item_new(templates, (LfItemGroup)r->group, r->index, error);
		if (item != NULL && count > 1)
			lf_item_set_stack_count(item, count);
		return item;
	case LF_PT_PRODUCT_POTION: {
		LfEffectRegistry *registry;
		gint key;

		registry = self->session != NULL && lf_session_get_magic(self->session) != NULL
		           ? lf_magic_get_registry(lf_session_get_magic(self->session)) : NULL;
		key = registry != NULL ? potion_key(registry, r->product_id) : 0;
		if (key == 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: no potion \"%s\"", r->name, r->product_id);
			return NULL;
		}
		return lf_potion_create_item(registry, templates, key, count, error);
	}
	case LF_PT_PRODUCT_GEM: {
		const LfGearGem *gem;

		gem = lf_gear_table_find_gem(lf_gear_get_table(gear_of(self)), r->product_id);
		if (gem == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: no gem \"%s\"", r->name, r->product_id);
			return NULL;
		}
		item = lf_item_new(templates, LF_ITEM_GROUP_GEMS, gem->index, error);
		if (item != NULL && count > 1)
			lf_item_set_stack_count(item, count);
		return item;
	}
	case LF_PT_PRODUCT_MATERIAL:
	default:
		return NULL;
	}
}

static void
set_last_result(
	LfProfessions *self,
	const gchar   *text
){
	g_free(self->last_result);
	self->last_result = g_strdup(text);
}

LfItemTier
lf_professions_craft(
	LfProfessions  *self,
	const gchar    *recipe,
	LfTimingGrade   grade,
	LfEntity       *player,
	LfRandom       *random,
	LfItem        **out_item,
	GError        **error
){
	g_autoptr(LfItem) made = NULL;
	g_autoptr(LfHookEvent) event = NULL;
	g_autofree gchar *text = NULL;
	const LfPtRecipe *r;
	const LfPtSpec *spec;
	LfItem *stack;
	LfItemTier tier;
	gboolean masterwork;
	gboolean doubled;
	gint tier_sum;
	gint units;
	gint count;
	guint i;

	g_return_val_if_fail(LF_IS_PROFESSIONS(self), LF_ITEM_TIER_NONE);

	if (out_item != NULL)
		*out_item = NULL;
	if (!lf_professions_can_craft(self, recipe, error))
		return LF_ITEM_TIER_NONE;
	r = lf_professions_table_find_recipe(self->table, recipe);
	random = random_of(self, random);
	if (grade == LF_TIMING_GRADE_NONE)
		grade = LF_TIMING_GRADE_GOOD;
	if (r->product != LF_PT_PRODUCT_MATERIAL && player == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s: no one to receive it", r->name);
		return LF_ITEM_TIER_NONE;
	}

	/* --- the rolls: masterwork, a specialist's double --- */
	masterwork = lf_random_double(random) * 1000.0 <
	             (gdouble)lf_professions_get_masterwork_chance(self, recipe, grade);
	spec = lf_professions_table_find_spec(self->table, r->profession,
	                                      lf_professions_get_specialisation(self, r->profession));
	doubled = spec != NULL && spec->doubled > 0 && lf_random_double(random) * 1000.0 < (gdouble)spec->doubled;
	count = r->count * (doubled ? 2 : 1);

	/* --- the item first: a product that cannot be made takes nothing --- */
	if (r->product != LF_PT_PRODUCT_MATERIAL) {
		made = make_product_item(self, r, count, error);
		if (made == NULL)
			return LF_ITEM_TIER_NONE;
	}

	/* --- the reagents, best tiers first; the product's tier is their mean --- */
	tier_sum = 0;
	units = 0;
	for (i = 0; i < r->reagents->len; i++) {
		const LfPtYield *y = (const LfPtYield *)g_ptr_array_index(r->reagents, i);
		gint sum;

		if (!lf_materials_bag_take(self->bag, y->material, y->lo, &sum))
			g_assert_not_reached();   /* lf_professions_can_craft() checked */
		tier_sum += sum;
		units += y->lo;
	}
	tier = (LfItemTier)((tier_sum + units / 2) / MAX(units, 1));
	if (grade == LF_TIMING_GRADE_MISS && tier > LF_ITEM_TIER_POOR)
		tier--;
	if (masterwork && tier < LF_ITEM_TIER_LEGENDARY)
		tier++;
	tier = CLAMP(tier, LF_ITEM_TIER_POOR, LF_ITEM_TIER_LEGENDARY);

	/* --- the product --- */
	stack = NULL;
	if (r->product == LF_PT_PRODUCT_MATERIAL) {
		lf_materials_bag_add(self->bag, r->product_id, tier, count);
	} else {
		gint item_level;

		item_level = CLAMP(1 + r->skill / 5, 1, 100);
		if (r->product != LF_PT_PRODUCT_ITEM ||
		    !lf_gear_apply_tier(gear_of(self), made, tier, item_level, random)) {
			lf_item_set_tier(made, tier);
			lf_item_set_item_level(made, item_level);
		}
		stack = lf_item_collection_add(lf_entity_get_items(player), made);
		if (out_item != NULL)
			*out_item = stack;
	}
	self->last_masterwork = masterwork;
	skill_up(self, r->profession, lrg_recipe_def_get_band(r->def), random);

	/* --- tell everyone --- */
	text = g_strdup_printf("%s%s (%s)%s", r->name, doubled ? " x2" : "", lf_item_tier_get_label(tier),
	                       masterwork ? ", masterwork!" : "");
	set_last_result(self, text);
	if (self->hooks != NULL) {
		event = lf_hook_event_new(LF_HOOK_PROFESSION_CRAFTED);
		lf_hook_event_set_string(event, "recipe", r->id);
		lf_hook_event_set_string(event, "profession", r->profession);
		lf_hook_event_set_string(event, "product", r->product_id);
		lf_hook_event_set_string(event, "tier", lf_enum_to_nick(LF_TYPE_ITEM_TIER, (gint)tier));
		lf_hook_event_set_string(event, "grade", lf_enum_to_nick(LF_TYPE_TIMING_GRADE, (gint)grade));
		lf_hook_event_set_boolean(event, "masterwork", masterwork);
		lf_hook_event_set_int(event, "count", count);
		if (stack != NULL)
			lf_hook_event_set_subject(event, G_OBJECT(stack));
		lf_hook_bus_emit(self->hooks, event);
	}
	g_signal_emit(self, signals[SIGNAL_CRAFTED], 0, r->id, (gint)tier, masterwork);
	changed(self);
	return tier;
}

gboolean
lf_professions_get_last_masterwork(LfProfessions *self)
{
	g_return_val_if_fail(LF_IS_PROFESSIONS(self), FALSE);
	return self->last_masterwork;
}

/* =========================================================================
 * M18 (U18.2): crafts decided elsewhere than where the item is made
 * ========================================================================= */

void
lf_professions_set_stations_anywhere(
	LfProfessions *self,
	gboolean       anywhere
){
	g_return_if_fail(LF_IS_PROFESSIONS(self));
	self->stations_anywhere = anywhere;
}

void
lf_professions_set_gather_handler(
	LfProfessions            *self,
	LfProfessionsGatherFunc   func,
	gpointer                  user_data,
	GDestroyNotify            notify
){
	g_return_if_fail(LF_IS_PROFESSIONS(self));

	if (self->gather_notify != NULL)
		self->gather_notify(self->gather_data);
	self->gather_func = func;
	self->gather_data = user_data;
	self->gather_notify = notify;
}

gboolean
lf_professions_get_last_delegated(LfProfessions *self)
{
	g_return_val_if_fail(LF_IS_PROFESSIONS(self), FALSE);
	return self->delegated;
}

/*
 * lf_professions_roll_craft:
 * The same rolls as lf_professions_craft() in the same order (the
 * masterwork, a specialist's double, the reagents' tiers), without the
 * item: the realm server decides a craft and the player's game makes the
 * item later from the recipe, tier, count and a seed.
 */
LfItemTier
lf_professions_roll_craft(
	LfProfessions  *self,
	const gchar    *recipe,
	LfTimingGrade   grade,
	LfRandom       *random,
	gint           *out_count,
	gboolean       *out_masterwork,
	GError        **error
){
	g_autofree gchar *text = NULL;
	const LfPtRecipe *r;
	const LfPtSpec *spec;
	LfItemTier tier;
	gboolean masterwork;
	gboolean doubled;
	gint tier_sum;
	gint units;
	gint count;
	guint i;

	g_return_val_if_fail(LF_IS_PROFESSIONS(self), LF_ITEM_TIER_NONE);

	if (out_count != NULL)
		*out_count = 0;
	if (out_masterwork != NULL)
		*out_masterwork = FALSE;
	if (!lf_professions_can_craft(self, recipe, error))
		return LF_ITEM_TIER_NONE;
	r = lf_professions_table_find_recipe(self->table, recipe);
	random = random_of(self, random);
	if (grade == LF_TIMING_GRADE_NONE)
		grade = LF_TIMING_GRADE_GOOD;

	/* --- the rolls, as lf_professions_craft() --- */
	masterwork = lf_random_double(random) * 1000.0 <
	             (gdouble)lf_professions_get_masterwork_chance(self, recipe, grade);
	spec = lf_professions_table_find_spec(self->table, r->profession,
	                                      lf_professions_get_specialisation(self, r->profession));
	doubled = spec != NULL && spec->doubled > 0 && lf_random_double(random) * 1000.0 < (gdouble)spec->doubled;
	count = r->count * (doubled ? 2 : 1);

	/* --- the reagents, best tiers first; their mean is the tier --- */
	tier_sum = 0;
	units = 0;
	for (i = 0; i < r->reagents->len; i++) {
		const LfPtYield *y = (const LfPtYield *)g_ptr_array_index(r->reagents, i);
		gint sum;

		if (!lf_materials_bag_take(self->bag, y->material, y->lo, &sum))
			g_assert_not_reached();   /* lf_professions_can_craft() checked */
		tier_sum += sum;
		units += y->lo;
	}
	tier = (LfItemTier)((tier_sum + units / 2) / MAX(units, 1));
	if (grade == LF_TIMING_GRADE_MISS && tier > LF_ITEM_TIER_POOR)
		tier--;
	if (masterwork && tier < LF_ITEM_TIER_LEGENDARY)
		tier++;
	tier = CLAMP(tier, LF_ITEM_TIER_POOR, LF_ITEM_TIER_LEGENDARY);
	if (r->product == LF_PT_PRODUCT_MATERIAL)
		lf_materials_bag_add(self->bag, r->product_id, tier, count);
	self->last_masterwork = masterwork;
	skill_up(self, r->profession, lrg_recipe_def_get_band(r->def), random);

	text = g_strdup_printf("%s%s (%s)%s", r->name, doubled ? " x2" : "", lf_item_tier_get_label(tier),
	                       masterwork ? ", masterwork!" : "");
	set_last_result(self, text);
	changed(self);
	if (out_count != NULL)
		*out_count = count;
	if (out_masterwork != NULL)
		*out_masterwork = masterwork;
	return tier;
}

LfItem *
lf_professions_make_product(
	LfProfessions  *self,
	const gchar    *recipe,
	LfItemTier      tier,
	gint            count,
	guint64         seed,
	GError        **error
){
	g_autoptr(LfRandom) random = NULL;
	const LfPtRecipe *r;
	LfItem *made;
	gint item_level;

	g_return_val_if_fail(LF_IS_PROFESSIONS(self), NULL);

	r = lf_professions_table_find_recipe(self->table, recipe);
	if (r == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no recipe \"%s\"", recipe != NULL ? recipe : "");
		return NULL;
	}
	if (r->product == LF_PT_PRODUCT_MATERIAL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s makes a material, not an item", r->name);
		return NULL;
	}
	if (tier <= LF_ITEM_TIER_NONE || tier > LF_ITEM_TIER_LEGENDARY || count < 1 || count > 1000) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: a product of tier %d, count %d", r->name,
		            (gint)tier, count);
		return NULL;
	}
	made = make_product_item(self, r, count, error);
	if (made == NULL)
		return NULL;
	/* the seed makes the affixes the same wherever the item is made */
	random = lf_random_new(seed);
	item_level = CLAMP(1 + r->skill / 5, 1, 100);
	if (r->product != LF_PT_PRODUCT_ITEM || !lf_gear_apply_tier(gear_of(self), made, tier, item_level, random)) {
		lf_item_set_tier(made, tier);
		lf_item_set_item_level(made, item_level);
	}
	return made;
}

/* finishes the running craft with @grade (the player from the session) */
static void
finish_craft(
	LfProfessions *self,
	LfTimingGrade  grade
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *recipe = NULL;
	LfItemTier tier;

	recipe = g_steal_pointer(&self->crafting);
	g_clear_object(&self->act);
	if (recipe == NULL)
		return;
	tier = lf_professions_craft(self, recipe, grade, player_of(self), NULL, NULL, &error);
	if (tier == LF_ITEM_TIER_NONE) {
		set_last_result(self, error->message);
		message(self, error->message);
		changed(self);
		return;
	}
	message(self, self->last_result);
}

gboolean
lf_professions_begin_craft(
	LfProfessions  *self,
	const gchar    *recipe,
	GError        **error
){
	const LfPtRecipe *r;
	LfRandom *random;
	gdouble speed;
	gdouble start;
	gint over;

	g_return_val_if_fail(LF_IS_PROFESSIONS(self), FALSE);

	if (self->crafting != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "you are already making %s",
		            lf_professions_table_get_name(self->table, self->crafting));
		return FALSE;
	}
	if (!lf_professions_can_craft(self, recipe, error))
		return FALSE;
	r = lf_professions_table_find_recipe(self->table, recipe);
	self->crafting = g_strdup(r->id);
	if (!option_bool(self, "professions-timing-acts", TRUE)) {
		finish_craft(self, LF_TIMING_GRADE_GOOD);
		return TRUE;
	}
	/* a harder recipe for the skill sweeps faster */
	random = random_of(self, NULL);
	over = MAX(0, (gint)lf_professions_get_skill(self, r->profession) - r->skill);
	speed = MAX(0.35, 0.9 - (gdouble)MIN(over, 50) / 100.0);
	start = 0.2 + lf_random_double(random) * (0.8 - CRAFT_ZONE_WIDTH - 0.2);
	self->act = lf_timing_act_new(speed, start, CRAFT_ZONE_WIDTH, CRAFT_PERFECT_WIDTH, r->time + CRAFT_ACT_GRACE);
	changed(self);
	return TRUE;
}

LfTimingAct *
lf_professions_get_craft_act(LfProfessions *self)
{
	g_return_val_if_fail(LF_IS_PROFESSIONS(self), NULL);
	return self->act;
}

const gchar *
lf_professions_get_crafting(LfProfessions *self)
{
	g_return_val_if_fail(LF_IS_PROFESSIONS(self), NULL);
	return self->crafting;
}

LfTimingGrade
lf_professions_strike(LfProfessions *self)
{
	LfTimingGrade grade;

	g_return_val_if_fail(LF_IS_PROFESSIONS(self), LF_TIMING_GRADE_NONE);

	if (self->crafting == NULL || self->act == NULL)
		return LF_TIMING_GRADE_NONE;
	grade = lf_timing_act_strike(self->act);
	finish_craft(self, grade);
	return grade;
}

void
lf_professions_cancel_craft(LfProfessions *self)
{
	g_return_if_fail(LF_IS_PROFESSIONS(self));

	if (self->crafting == NULL)
		return;
	g_clear_pointer(&self->crafting, g_free);
	g_clear_object(&self->act);
	changed(self);
}

const gchar *
lf_professions_get_last_result(LfProfessions *self)
{
	g_return_val_if_fail(LF_IS_PROFESSIONS(self), NULL);
	return self->last_result;
}

void
lf_professions_update(
	LfProfessions *self,
	gdouble        delta
){
	g_return_if_fail(LF_IS_PROFESSIONS(self));

	if (self->act == NULL)
		return;
	lf_timing_act_update(self->act, delta);
	if (lf_timing_act_is_finished(self->act))
		finish_craft(self, lf_timing_act_get_grade(self->act));
}

/* =========================================================================
 * The bag
 * ========================================================================= */

gdouble
lf_professions_get_bag_weight(LfProfessions *self)
{
	LfConfig *config;
	gdouble factor;
	gdouble weight;
	const gchar *material;
	gint count;
	guint i;

	g_return_val_if_fail(LF_IS_PROFESSIONS(self), 0.0);

	config = config_of(self);
	factor = 0.0;
	if (config != NULL)
		g_object_get(config, "professions-bag-weight", &factor, NULL);
	if (factor <= 0.0)
		return 0.0;
	weight = 0.0;
	for (i = 0; lf_materials_bag_get_stack(self->bag, i, &material, NULL, &count); i++)
		weight += lf_professions_table_get_material_weight(self->table, material) * (gdouble)count;
	return weight * factor;
}

/* the live bundles of a meal's timed effects carry this name prefix: one meal's buffs at a time */
#define MEAL_BUNDLE_PREFIX "Well fed: "

/*
 * apply_meal_buffs:
 * A meal's timed effects (data/tables/professions.yaml food.buffs) go on
 * the player as one potion-like bundle named "Well fed: <meal>", each a
 * magic effect of the table's key at the table's magnitude and rounds (a
 * round is a game minute), both raised 25 % a tier above common like the
 * healing.  Eating again replaces the last meal's bundle, so buffs never
 * stack beyond one meal; the bundle lives in the player's effect manager,
 * whose state the player's save keeps.  An effect key the registry does
 * not know is skipped with a message (a mod's table, a typo).
 */
static void
apply_meal_buffs(
	LfProfessions      *self,
	const LfPtMaterial *m,
	LfEntity           *player,
	gint                scale
){
	g_autoptr(LfEffectBundleSettings) settings = NULL;
	g_autoptr(LfEffectBundle) bundle = NULL;
	g_autofree gchar *title = NULL;
	LfEffectManager *manager;
	LfEffectRegistry *registry;
	LfMagic *magic;
	guint i;
	guint added;

	manager = lf_entity_get_effects(player);
	magic = self->session != NULL ? lf_session_get_magic(self->session) : NULL;
	if (m->food_buffs == NULL || manager == NULL || magic == NULL)
		return;
	registry = lf_magic_get_registry(magic);

	/* --- the last meal's buffs end first --- */
	for (i = lf_effect_manager_get_bundle_count(manager); i > 0; i--) {
		LfLiveBundle *live;

		live = lf_effect_manager_get_bundle(manager, i - 1);
		if (live != NULL && lf_live_bundle_get_name(live) != NULL &&
		    g_str_has_prefix(lf_live_bundle_get_name(live), MEAL_BUNDLE_PREFIX))
			lf_effect_manager_remove_bundle(manager, live);
	}

	/* --- one bundle with every effect of the meal --- */
	title = g_strconcat(MEAL_BUNDLE_PREFIX, m->name, NULL);
	settings = lf_effect_bundle_settings_new(LF_BUNDLE_TYPE_POTION, LF_EFFECT_TARGET_CASTER,
	                                         LF_EFFECT_ELEMENT_NONE);
	lf_effect_bundle_settings_set_name(settings, title);
	added = 0;
	for (i = 0; i < m->food_buffs->len; i++) {
		const LfPtBuff *b;
		LfEffectSettings values;
		gint magnitude;
		gint rounds;

		b = (const LfPtBuff *)g_ptr_array_index(m->food_buffs, i);
		if (!lf_effect_registry_has_key(registry, b->effect)) {
			g_message("professions: %s: the meal's effect \"%s\" is unknown", m->id, b->effect);
			continue;
		}
		magnitude = MAX(1, b->magnitude * scale / 100);
		rounds = MAX(1, b->rounds * scale / 100);
		lf_effect_settings_init_default(&values);
		lf_effect_settings_set_duration(&values, rounds, 0, 1);
		lf_effect_settings_set_chance(&values, 100, 0, 1);
		lf_effect_settings_set_magnitude(&values, magnitude, magnitude, 0, 0, 1);
		lf_effect_bundle_settings_add_effect(settings, b->effect, &values);
		added++;
	}
	if (added == 0)
		return;
	bundle = lf_effect_bundle_new(settings, player);
	(void)lf_effect_manager_assign_bundle(manager, bundle,
	                                      LF_ASSIGN_FLAGS_BYPASS_SAVING_THROWS | LF_ASSIGN_FLAGS_BYPASS_CHANCE);
	/* the constant effects run now, so the attributes show the meal at once (the session's
	 * tick does the same every frame) */
	lf_effect_manager_update(manager, 0.0);
}

gboolean
lf_professions_eat(
	LfProfessions  *self,
	const gchar    *material,
	LfEntity       *player,
	GError        **error
){
	const LfPtMaterial *m;
	LfItemTier tier;
	gint sum;
	gint scale;

	g_return_val_if_fail(LF_IS_PROFESSIONS(self), FALSE);
	g_return_val_if_fail(LF_IS_ENTITY(player), FALSE);

	m = lf_professions_table_find_material(self->table, material);
	if (m == NULL || !m->food) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s is not food",
		            m != NULL ? m->name : (material != NULL ? material : "that"));
		return FALSE;
	}
	if (!lf_materials_bag_take(self->bag, m->id, 1, &sum)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "you have no %s", m->name);
		return FALSE;
	}
	/* a better meal restores more: +25 %% a tier above common */
	tier = (LfItemTier)sum;
	scale = 100 + 25 * MAX(0, (gint)tier - (gint)LF_ITEM_TIER_COMMON);
	lf_entity_set_health(player, MIN(lf_entity_get_max_health(player),
	                                 lf_entity_get_health(player) + m->food_health * scale / 100));
	lf_entity_set_fatigue(player, MIN(lf_entity_get_max_fatigue(player),
	                                  lf_entity_get_fatigue(player) + m->food_fatigue * 64 * scale / 100));
	/* the meal's timed effects: real, saved, ending on the game clock */
	apply_meal_buffs(self, m, player, scale);
	/* M13 integration (U13.1 x U13.7): with survival on, a meal from the
	 * bag also answers hunger and thirst by survival.yaml's bag-foods row
	 * (a material without a row, or survival off, changes no need) */
	if (self->session != NULL && lf_survival_get_for_session(self->session) != NULL)
		(void)lf_survival_eat_bag_food(lf_survival_get_for_session(self->session), m->id);
	changed(self);
	return TRUE;
}

guint
lf_professions_note_practice(
	LfProfessions *self,
	const gchar   *profession,
	guint          difficulty,
	LfRandom      *random
){
	g_autoptr(LrgSkillBand) band = NULL;

	g_return_val_if_fail(LF_IS_PROFESSIONS(self), 0);

	if (!lf_professions_knows(self, profession))
		return 0;
	band = lrg_skill_band_new_default(difficulty);
	return skill_up(self, profession, band, random_of(self, random));
}

const gchar *
lf_professions_get_bait(LfProfessions *self)
{
	g_return_val_if_fail(LF_IS_PROFESSIONS(self), NULL);
	return self->bait;
}

gboolean
lf_professions_set_bait(
	LfProfessions  *self,
	const gchar    *bait,
	GError        **error
){
	const LfPtMaterial *m;

	g_return_val_if_fail(LF_IS_PROFESSIONS(self), FALSE);

	if (bait != NULL) {
		m = lf_professions_table_find_material(self->table, bait);
		if (m == NULL || !m->bait) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s is not bait", bait);
			return FALSE;
		}
	}
	g_free(self->bait);
	self->bait = g_strdup(bait);
	changed(self);
	return TRUE;
}

/* =========================================================================
 * State
 * ========================================================================= */

GVariant *
lf_professions_save_state(LfProfessions *self)
{
	g_autoptr(GVariant) profession_state = NULL;
	GVariantBuilder state;
	GVariantBuilder specs;
	GVariantBuilder timers;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	guint64 now;

	g_return_val_if_fail(LF_IS_PROFESSIONS(self), NULL);

	g_variant_builder_init(&state, G_VARIANT_TYPE_VARDICT);
	profession_state = lrg_profession_state_to_variant(self->state);
	g_variant_builder_add(&state, "{sv}", "state", profession_state);
	g_variant_builder_init(&specs, G_VARIANT_TYPE("a{ss}"));
	g_hash_table_iter_init(&iter, self->specs);
	while (g_hash_table_iter_next(&iter, &key, &value))
		g_variant_builder_add(&specs, "{ss}", (const gchar *)key, (const gchar *)value);
	g_variant_builder_add(&state, "{sv}", "specialisations", g_variant_builder_end(&specs));
	g_variant_builder_add(&state, "{sv}", "bag", lf_materials_bag_save_state(self->bag));
	/* only timers still running are worth keeping */
	now = lf_professions_get_time(self);
	g_variant_builder_init(&timers, G_VARIANT_TYPE("a{st}"));
	g_hash_table_iter_init(&iter, self->timers);
	while (g_hash_table_iter_next(&iter, &key, &value))
		if (*(const guint64 *)value > now)
			g_variant_builder_add(&timers, "{st}", (const gchar *)key, *(const guint64 *)value);
	g_variant_builder_add(&state, "{sv}", "nodes", g_variant_builder_end(&timers));
	g_variant_builder_add(&state, "{sv}", "bait", g_variant_new_string(self->bait != NULL ? self->bait : ""));
	return g_variant_builder_end(&state);
}

gboolean
lf_professions_restore_state(
	LfProfessions  *self,
	GVariant       *state,
	GError        **error
){
	g_autoptr(GVariant) profession_state = NULL;
	g_autoptr(GVariant) specs = NULL;
	g_autoptr(GVariant) bag = NULL;
	g_autoptr(GVariant) timers = NULL;
	g_autoptr(GVariant) bait = NULL;
	g_autoptr(LrgProfessionState) restored = NULL;
	g_autoptr(LfMaterialsBag) check_bag = NULL;
	g_autoptr(GError) local = NULL;
	const LfPtData *d;
	GVariantIter iter;
	const gchar *key;
	const gchar *text;
	guint64 when;

	g_return_val_if_fail(LF_IS_PROFESSIONS(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "professions: the state is not a{sv}");
		return FALSE;
	}
	d = data_of(self);

	/* --- check everything --- */
	profession_state = g_variant_lookup_value(state, "state", G_VARIANT_TYPE(LRG_PROFESSION_STATE_VARIANT_TYPE));
	if (profession_state != NULL) {
		restored = lrg_profession_state_new_from_variant_full(profession_state, d->profession_defs, d->recipe_defs,
		                                                      &local);
		if (restored == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "professions: %s", local->message);
			return FALSE;
		}
	} else {
		restored = lrg_profession_state_new(LRG_PROFESSION_STATE_MAX_PROFESSIONS);
	}
	specs = g_variant_lookup_value(state, "specialisations", G_VARIANT_TYPE("a{ss}"));
	if (specs != NULL) {
		g_variant_iter_init(&iter, specs);
		while (g_variant_iter_next(&iter, "{&s&s}", &key, &text))
			if (lf_professions_table_find_spec(self->table, key, text) == NULL ||
			    !lrg_profession_state_knows(restored, key)) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "professions: bad specialisation %s of %s", text, key);
				return FALSE;
			}
	}
	bag = g_variant_lookup_value(state, "bag", NULL);
	check_bag = lf_materials_bag_new();
	if (bag != NULL && !lf_materials_bag_restore_state(check_bag, bag, error))
		return FALSE;
	timers = g_variant_lookup_value(state, "nodes", G_VARIANT_TYPE("a{st}"));
	bait = g_variant_lookup_value(state, "bait", G_VARIANT_TYPE_STRING);
	text = bait != NULL ? g_variant_get_string(bait, NULL) : "";
	if (text[0] != '\0' && (lf_professions_table_find_material(self->table, text) == NULL ||
	                        !lf_professions_table_find_material(self->table, text)->bait)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "professions: bad bait \"%s\"", text);
		return FALSE;
	}

	/* --- then apply --- */
	g_clear_object(&self->state);
	self->state = g_steal_pointer(&restored);
	g_hash_table_remove_all(self->specs);
	if (specs != NULL) {
		g_variant_iter_init(&iter, specs);
		while (g_variant_iter_next(&iter, "{&s&s}", &key, &text))
			g_hash_table_insert(self->specs, g_strdup(key), g_strdup(text));
	}
	if (bag != NULL)
		lf_materials_bag_restore_state(self->bag, bag, NULL);
	else
		lf_materials_bag_clear(self->bag);
	g_hash_table_remove_all(self->timers);
	if (timers != NULL) {
		g_variant_iter_init(&iter, timers);
		while (g_variant_iter_next(&iter, "{&st}", &key, &when)) {
			guint64 *ready_at = g_new(guint64, 1);

			*ready_at = when;
			g_hash_table_insert(self->timers, g_strdup(key), ready_at);
		}
	}
	g_free(self->bait);
	self->bait = bait != NULL && g_variant_get_string(bait, NULL)[0] != '\0'
	             ? g_strdup(g_variant_get_string(bait, NULL)) : NULL;
	lf_professions_cancel_craft(self);
	changed(self);
	return TRUE;
}

void
lf_professions_reset(LfProfessions *self)
{
	g_return_if_fail(LF_IS_PROFESSIONS(self));

	g_clear_object(&self->state);
	self->state = lrg_profession_state_new(LRG_PROFESSION_STATE_MAX_PROFESSIONS);
	g_hash_table_remove_all(self->specs);
	g_hash_table_remove_all(self->timers);
	lf_materials_bag_clear(self->bag);
	g_clear_pointer(&self->bait, g_free);
	g_clear_pointer(&self->last_result, g_free);
	g_clear_pointer(&self->last_gather, g_free);
	lf_professions_cancel_craft(self);
	changed(self);
}

/* =========================================================================
 * The session: nodes in the world, activation, corpses, hooks
 * ========================================================================= */

/* the nodes that may grow at @place in @climate */
static GPtrArray *
candidates(
	LfProfessions *self,
	guint          place,
	gint           climate
){
	const LfPtData *d;
	GPtrArray *out;
	guint i;

	d = data_of(self);
	out = g_ptr_array_new();
	for (i = 0; i < d->nodes->len; i++) {
		const LfPtNode *n = (const LfPtNode *)g_ptr_array_index(d->nodes, i);

		if ((n->places & place) == 0 || n->archive < 0)
			continue;
		if (n->climates != 0 && (climate < 0 || (n->climates & (1u << climate)) == 0))
			continue;
		g_ptr_array_add(out, (gpointer)n);
	}
	return out;
}

/* a seeded stream for the nodes of @key (the same kinds every visit) */
static LfRandom *
stream_for(
	LfProfessions *self,
	const gchar   *key
){
	return lf_random_new((guint64)g_str_hash(key) ^ (guint64)lf_session_get_seed(self->session) ^
	                     G_GUINT64_CONSTANT(0x5f3759df));
}

/* places a dungeon's veins on the floors under its foes' spawn points */
static void
place_dungeon(
	LfProfessions *self,
	const gchar   *space
){
	g_autoptr(GPtrArray) kinds = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(GArray) order = NULL;
	LfCollisionWorld *collision;
	LfScene *scene;
	LfWorld *world;
	guint spawns;
	guint placed;
	guint i;

	world = lf_session_get_world(self->session);
	scene = lf_world_get_scene(world);
	collision = lf_world_get_collision(world);
	kinds = candidates(self, LF_PT_PLACE_DUNGEON, -1);
	if (scene == NULL || kinds->len == 0)
		return;
	spawns = lf_scene_get_spawn_count(scene);
	if (spawns == 0)
		return;
	random = stream_for(self, space);
	/* a seeded shuffle of the spawn points */
	order = g_array_sized_new(FALSE, FALSE, sizeof(guint), spawns);
	for (i = 0; i < spawns; i++)
		g_array_append_val(order, i);
	for (i = spawns - 1; i > 0; i--) {
		guint j = (guint)lf_random_range_inclusive(random, 0, (gint)i);
		guint t = g_array_index(order, guint, i);

		g_array_index(order, guint, i) = g_array_index(order, guint, j);
		g_array_index(order, guint, j) = t;
	}
	placed = 0;
	for (i = 0; i < spawns && placed < LF_PROFESSIONS_NODES_PER_SPACE; i++) {
		const LfSceneSpawn *spawn;
		const LfPtNode *n;
		gfloat at[3];
		gfloat ground;

		spawn = lf_scene_get_spawn(scene, g_array_index(order, guint, i));
		n = (const LfPtNode *)g_ptr_array_index(kinds, (guint)lf_random_range(random, 0, (gint)kinds->len));
		if (spawn == NULL)
			continue;
		memcpy(at, spawn->position, sizeof(at));
		at[1] += 0.5f;
		if (collision != NULL && lf_collision_world_probe_ground(collision, at, 4.0f, &ground))
			at[1] = ground;
		else
			at[1] -= 0.5f;
		lf_professions_add_node(self, n->id, at);
		placed++;
	}
}

/* the climate of a map pixel for its nodes */
static gint
climate_at(
	LfProfessions *self,
	gint           map_x,
	gint           map_y
){
	LfWorld *world;
	gint climate;

	world = lf_session_get_world(self->session);
	if (world == NULL || lf_world_get_maps(world) == NULL)
		return LF_WEATHER_CLIMATE_WOODLANDS;
	climate = lf_maps_file_get_climate_index(lf_world_get_maps(world), map_x, map_y);
	return climate < 0 ? LF_WEATHER_CLIMATE_WOODLANDS : (gint)lf_weather_climate_from_world(climate);
}

GArray *
lf_professions_exterior_spots(
	LfOverworld *overworld,
	gint         map_x,
	gint         map_y
){
	g_autofree gchar *key = NULL;
	g_autoptr(LfRandom) random = NULL;
	GArray *spots;
	gfloat frame[3];
	gfloat rect[4];
	gboolean has_rect;
	guint tries;

	g_return_val_if_fail(LF_IS_OVERWORLD(overworld), NULL);

	spots = g_array_new(FALSE, FALSE, sizeof(gfloat));
	if (!lf_overworld_is_pixel_loaded(overworld, map_x, map_y))
		return spots;
	lf_overworld_get_pixel_frame_origin(overworld, map_x, map_y, frame);
	has_rect = lf_overworld_get_pixel_location_rect(overworld, map_x, map_y, EXTERIOR_SPOT_CLEARANCE, rect);
	/*
	 * A stream of the pixel alone (no game seed): every game and the
	 * realm find the same spots.  Both coordinates are drawn on every
	 * try, so a rejected try never shifts the ones after it.
	 */
	key = g_strdup_printf("px%d,%d", map_x, map_y);
	random = lf_random_new((guint64)g_str_hash(key) ^ G_GUINT64_CONSTANT(0x6a09e667f3bcc908));
	for (tries = 0; tries < LF_PROFESSIONS_NODES_PER_PIXEL * 4 && spots->len / 3 < LF_PROFESSIONS_NODES_PER_PIXEL;
	     tries++) {
		gfloat at[3];
		guint record;

		/* the pixel runs east (+X) and north (-Z) from its fixed frame */
		at[0] = frame[0] + lf_random_float_range(random, EXTERIOR_SPOT_MARGIN,
		                                         LF_TERRAIN_SIZE - EXTERIOR_SPOT_MARGIN);
		at[2] = frame[2] - lf_random_float_range(random, EXTERIOR_SPOT_MARGIN,
		                                         LF_TERRAIN_SIZE - EXTERIOR_SPOT_MARGIN);
		/* not in the streets of a town, never on the water */
		if (has_rect && at[0] >= rect[0] && at[0] <= rect[2] && at[2] >= rect[1] && at[2] <= rect[3])
			continue;
		if (!lf_overworld_get_ground_height(overworld, at[0], at[2], &at[1]))
			continue;
		if (lf_overworld_get_tile_at(overworld, at[0], at[2], &record) && record == 0)
			continue;
		at[0] -= frame[0];
		at[1] -= frame[1];
		at[2] -= frame[2];
		g_array_append_vals(spots, at, 3);
	}
	return spots;
}

/*
 * place_pixel:
 * G1 (U13.1): the nodes of one loaded map pixel on its spots
 * (lf_professions_exterior_spots(), the realm's spots too); the kinds by
 * the pixel's climate from the game's stream.  Keys px<x>,<y>#<n>.
 */
static void
place_pixel(
	LfProfessions *self,
	LfOverworld   *overworld,
	gint           map_x,
	gint           map_y
){
	g_autoptr(GPtrArray) kinds = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(GArray) spots = NULL;
	g_autofree gchar *key = NULL;
	gfloat frame[3];
	guint i;

	g_hash_table_insert(self->placed_pixels, GINT_TO_POINTER(map_y * 1000 + map_x + 1), GINT_TO_POINTER(TRUE));
	kinds = candidates(self, LF_PT_PLACE_EXTERIOR, climate_at(self, map_x, map_y));
	if (kinds->len == 0)
		return;
	spots = lf_professions_exterior_spots(overworld, map_x, map_y);
	lf_overworld_get_pixel_frame_origin(overworld, map_x, map_y, frame);
	key = g_strdup_printf("px%d,%d", map_x, map_y);
	random = stream_for(self, key);
	for (i = 0; i + 3 <= spots->len; i += 3) {
		const LfPtNode *n;
		PlacedNode *p;
		gfloat at[3];

		n = (const LfPtNode *)g_ptr_array_index(kinds, (guint)lf_random_range(random, 0, (gint)kinds->len));
		at[0] = frame[0] + g_array_index(spots, gfloat, i);
		at[1] = frame[1] + g_array_index(spots, gfloat, i + 1);
		at[2] = frame[2] + g_array_index(spots, gfloat, i + 2);
		lf_professions_add_node(self, n->id, at);
		/* exterior nodes are keyed by the map pixel, not the space */
		p = (PlacedNode *)g_ptr_array_index(self->nodes, self->nodes->len - 1);
		g_free(p->key);
		p->key = g_strdup_printf("%s#%u", key, i / 3);
	}
}

/*
 * stream_exterior:
 * G1 (U13.1): the nodes go with the terrain: every loaded pixel of the
 * 3 x 3 round the player gets its nodes once, and the nodes of pixels
 * that left that square go.  Returns whether anything changed.
 */
static gboolean
stream_exterior(LfProfessions *self)
{
	GHashTableIter iter;
	gpointer key;
	LfOverworld *overworld;
	LfWorld *world;
	gboolean changed_any;
	gint map_x;
	gint map_y;
	gint dx;
	gint dy;
	guint i;

	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	overworld = world != NULL ? lf_world_get_overworld(world) : NULL;
	if (overworld == NULL || lf_world_get_space(world) != LF_SPACE_EXTERIOR ||
	    !lf_world_get_map_pixel(world, &map_x, &map_y))
		return FALSE;
	changed_any = FALSE;
	/* the pixels that left the square: their nodes go */
	g_hash_table_iter_init(&iter, self->placed_pixels);
	while (g_hash_table_iter_next(&iter, &key, NULL)) {
		gint id;
		gint px;
		gint py;

		id = GPOINTER_TO_INT(key) - 1;
		px = id % 1000;
		py = id / 1000;
		if (ABS(px - map_x) <= 1 && ABS(py - map_y) <= 1)
			continue;
		{
			g_autofree gchar *prefix = g_strdup_printf("px%d,%d#", px, py);

			for (i = self->nodes->len; i > 0; i--) {
				const PlacedNode *n = (const PlacedNode *)g_ptr_array_index(self->nodes, i - 1);

				if (g_str_has_prefix(n->key, prefix))
					g_ptr_array_remove_index(self->nodes, i - 1);
			}
		}
		g_hash_table_iter_remove(&iter);
		changed_any = TRUE;
	}
	/* the loaded pixels of the square that have none yet */
	for (dy = -1; dy <= 1; dy++) {
		for (dx = -1; dx <= 1; dx++) {
			gint px;
			gint py;

			px = map_x + dx;
			py = map_y + dy;
			if (px < 0 || py < 0 || px >= 1000 || py >= 500 ||
			    g_hash_table_contains(self->placed_pixels, GINT_TO_POINTER(py * 1000 + px + 1)) ||
			    !lf_overworld_is_pixel_loaded(overworld, px, py))
				continue;
			place_pixel(self, overworld, px, py);
			changed_any = TRUE;
		}
	}
	return changed_any;
}

/* places herbs, wood and stone outside: the nodes of the loaded pixels round the player */
static void
place_exterior(LfProfessions *self)
{
	if (lf_session_get_player(self->session) == NULL)
		return;
	stream_exterior(self);
}

/* the space changed (or the map pixel): place its nodes */
static void
place_nodes(LfProfessions *self)
{
	g_autofree gchar *space = NULL;
	LfWorld *world;

	g_ptr_array_set_size(self->stations, 0);
	g_ptr_array_set_size(self->nodes, 0);
	g_hash_table_remove_all(self->placed_pixels);
	if (self->session == NULL || !lf_professions_is_enabled(self) ||
	    !option_bool(self, "professions-gather-nodes", TRUE))
		goto done;
	world = lf_session_get_world(self->session);
	if (world == NULL)
		goto done;
	space = lf_world_get_space_key(world);
	switch (lf_world_get_space(world)) {
	case LF_SPACE_DUNGEON:
		place_dungeon(self, space);
		break;
	case LF_SPACE_EXTERIOR:
		place_exterior(self);
		break;
	case LF_SPACE_NONE:
	case LF_SPACE_INTERIOR:
	default:
		break;
	}
done:
	changed(self);
}

/*
 * place_world_stations:
 * Gaps (G10): the world-data station records (`stations-NAME.json`) of
 * the interior the player stands in are placed as stations; the ones of
 * the space left go.  Unknown station ids are skipped with a warning.
 */
static void
place_world_stations(LfProfessions *self)
{
	g_autoptr(GPtrArray) records = NULL;
	LfBuildingKey key;
	LfLocation *location;
	LfWorld *world;
	LfWorldData *data;
	gboolean removed;
	guint i;

	removed = FALSE;
	i = 0;
	while (i < self->stations->len) {
		PlacedStation *p = (PlacedStation *)g_ptr_array_index(self->stations, i);

		if (p->from_world_data) {
			g_ptr_array_remove_index(self->stations, i);
			removed = TRUE;
		} else {
			i++;
		}
	}
	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	if (world == NULL || lf_session_get_vfs(self->session) == NULL || !lf_world_get_interior(world, &key, NULL)) {
		if (removed)
			changed(self);
		return;
	}
	data = lf_world_data_get_for_vfs(lf_session_get_vfs(self->session));
	location = lf_world_get_location(world);
	records = lf_world_data_list_stations(data, lf_world_get_block_name(world), key.record,
	                                      location != NULL ? lf_location_get_name(location) : NULL);
	for (i = 0; i < records->len; i++) {
		const LfWorldDataStation *st = (const LfWorldDataStation *)g_ptr_array_index(records, i);
		PlacedStation *p;

		if (lf_professions_table_find_station(self->table, st->station) == NULL) {
			g_warning("world data: no crafting station \"%s\" (its record is skipped)", st->station);
			continue;
		}
		p = g_new0(PlacedStation, 1);
		p->station = g_strdup(st->station);
		lf_world_data_station_to_engine(st, p->position);
		p->from_world_data = TRUE;
		g_ptr_array_add(self->stations, p);
	}
	if (removed || records->len > 0)
		changed(self);
}

static gboolean
on_space(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_professions_cancel_craft(LF_PROFESSIONS(user_data));
	place_nodes(LF_PROFESSIONS(user_data));
	/* gaps (G10): the world data's stations of the interior entered */
	place_world_stations(LF_PROFESSIONS(user_data));
	return FALSE;
}

static gboolean
on_pixel(
	LfHookEvent *event,
	gpointer     user_data
){
	LfProfessions *self;
	LfWorld *world;

	(void)event;
	self = LF_PROFESSIONS(user_data);
	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	/* G1 (U13.1): the square of pixels moved with the player: stream, keep the rest */
	if (world != NULL && lf_world_get_space(world) == LF_SPACE_EXTERIOR && lf_professions_is_enabled(self) &&
	    option_bool(self, "professions-gather-nodes", TRUE) && stream_exterior(self))
		changed(self);
	return FALSE;
}

/* the activate key on a node gathers it */
static gboolean
on_activate(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autoptr(GError) error = NULL;
	LfProfessions *self;
	gfloat eye[3];
	gfloat direction[3];
	gint index;
	gint gathered;

	(void)event;
	self = LF_PROFESSIONS(user_data);
	if (self->session == NULL || !lf_professions_is_enabled(self) || self->nodes->len == 0 ||
	    !lf_session_get_player_ray(self->session, eye, direction))
		return FALSE;
	index = lf_professions_find_node(self, eye, direction);
	if (index < 0)
		return FALSE;
	gathered = lf_professions_gather_node(self, (guint)index, NULL, &error);
	if (gathered < 0) {
		message(self, error->message);
	} else if (self->delegated) {
		message(self, "You gather for the realm.");
	} else {
		g_autofree gchar *text = NULL;

		text = gathered > 0 ? g_strdup_printf("You gather %d units.", gathered) : g_strdup("You find nothing.");
		message(self, text);
	}
	return TRUE;
}

/* a beast's body opened: skin it once */
static void
on_container_opened(
	LfSession   *session,
	LfContainer *container,
	gpointer     user_data
){
	g_autoptr(GError) error = NULL;
	LfProfessions *self;
	LfEntity *entity;
	gint gathered;
	gint mobile;

	(void)session;
	self = LF_PROFESSIONS(user_data);
	if (!lf_professions_is_enabled(self) || !option_bool(self, "professions-auto-skin", TRUE) ||
	    g_object_get_data(G_OBJECT(container), SKINNED_KEY) != NULL)
		return;
	/* G1 (M18): a body the realm holds is a pile that names its beast */
	mobile = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(container), LF_PROFESSIONS_BODY_MOBILE_KEY)) - 1;
	if (mobile < 0) {
		if (lf_container_get_kind(container) != LF_CONTAINER_KIND_CORPSE)
			return;
		entity = lf_container_get_entity(container);
		if (entity == NULL || !LF_IS_ENEMY(entity))
			return;
		mobile = lf_enemy_get_mobile_id(LF_ENEMY(entity));
	}
	if (!lf_professions_knows(self, "skinning"))
		return;
	g_object_set_data(G_OBJECT(container), SKINNED_KEY, GINT_TO_POINTER(1));
	/* the gather handler may ask which body it is */
	self->skinning = container;
	gathered = lf_professions_skin(self, mobile, NULL, &error);
	self->skinning = NULL;
	if (gathered == 0 && self->delegated) {
		message(self, "You skin the body for the realm.");
	} else if (gathered > 0) {
		g_autofree gchar *text = g_strdup_printf("You skin the body: %d units.", gathered);

		message(self, text);
	} else if (gathered < 0 && !g_error_matches(error, LF_ERROR, LF_ERROR_NOT_FOUND)) {
		message(self, error->message);
	}
}

static void
on_origin_shifted(
	LfWorld  *world,
	gfloat    x,
	gfloat    y,
	gfloat    z,
	gpointer  user_data
){
	gfloat offset[3];

	(void)world;
	offset[0] = x;
	offset[1] = y;
	offset[2] = z;
	lf_professions_translate(LF_PROFESSIONS(user_data), offset);
}

static gboolean
on_pre_update(
	LfHookEvent *event,
	gpointer     user_data
){
	LfProfessions *self;
	gdouble delta;

	self = LF_PROFESSIONS(user_data);
	delta = lf_hook_event_get_double(event, "delta", 0.0);
	if (delta <= 0.0 && self->session != NULL)
		delta = lf_session_get_fixed_dt(self->session);
	lf_professions_update(self, delta);
	/* G1 (U13.1): neighbouring pixels load after the pixel change: their nodes follow */
	if (lf_professions_is_enabled(self) && option_bool(self, "professions-gather-nodes", TRUE) &&
	    stream_exterior(self))
		changed(self);
	return FALSE;
}

gboolean
lf_professions_enchant_masterwork(
	LfProfessions *self,
	LfItem        *item,
	LfRandom      *random
){
	g_autoptr(LfHookEvent) event = NULL;
	const LfPtData *d;
	LfItemTier tier;
	gint chance;
	gint skill;

	g_return_val_if_fail(LF_IS_PROFESSIONS(self), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);

	if (!lf_professions_is_enabled(self) || !option_bool(self, "professions-enchant-masterwork", FALSE))
		return FALSE;
	tier = lf_item_get_tier(item);
	if (tier == LF_ITEM_TIER_NONE)
		tier = LF_ITEM_TIER_COMMON;
	if (tier >= LF_ITEM_TIER_LEGENDARY)
		return FALSE;
	d = data_of(self);
	skill = (gint)lf_professions_get_skill(self, "enchanting");
	chance = MIN(d->mw_base + MAX(0, skill - 10) * d->mw_per_skill, d->mw_cap);
	random = random_of(self, random);
	if (random == NULL || lf_random_double(random) * 1000.0 >= (gdouble)chance)
		return FALSE;
	lf_item_set_tier(item, (LfItemTier)(tier + 1));
	message(self, "Masterwork enchanting: the item gleams brighter.");
	if (self->hooks != NULL) {
		event = lf_hook_event_new(LF_HOOK_PROFESSION_CRAFTED);
		lf_hook_event_set_string(event, "recipe", "enchant");
		lf_hook_event_set_string(event, "profession", "enchanting");
		lf_hook_event_set_string(event, "product", "enchanted-item");
		lf_hook_event_set_string(event, "tier", lf_enum_to_nick(LF_TYPE_ITEM_TIER, (gint)(tier + 1)));
		lf_hook_event_set_boolean(event, "masterwork", TRUE);
		lf_hook_event_set_int(event, "count", 1);
		lf_hook_event_set_subject(event, G_OBJECT(item));
		lf_hook_bus_emit(self->hooks, event);
	}
	changed(self);
	return TRUE;
}

/* the potion maker brews for alchemy, the item maker for enchanting */
static gboolean
on_inventory(
	LfHookEvent *event,
	gpointer     user_data
){
	LfProfessions *self;
	const gchar *reason;
	const gchar *profession;
	guint skill;

	self = LF_PROFESSIONS(user_data);
	reason = lf_hook_event_get_string(event, "reason");
	if (!lf_professions_is_enabled(self) || reason == NULL)
		return FALSE;
	profession = g_strcmp0(reason, "brew") == 0 ? "alchemy" : g_strcmp0(reason, "enchant") == 0 ? "enchanting" : NULL;
	if (profession == NULL)
		return FALSE;
	/* work at the skill counts as yellow: it usually teaches */
	skill = lf_professions_get_skill(self, profession);
	lf_professions_note_practice(self, profession, skill > 15 ? skill - 15 : 0, NULL);
	/* gaps (G10): the enchanted item may come out a tier better */
	if (g_strcmp0(reason, "enchant") == 0 && self->session != NULL && lf_session_get_player(self->session) != NULL) {
		const gchar *uid = lf_hook_event_get_string(event, "uid");
		LfItem *item;

		item = uid != NULL ? lf_item_collection_find(lf_entity_get_items(LF_ENTITY(lf_session_get_player(self->session))),
		                                              g_ascii_strtoull(uid, NULL, 10)) : NULL;
		if (item != NULL)
			lf_professions_enchant_masterwork(self, item, NULL);
	}
	return FALSE;
}

/* the bag's weight (professions.bag-weight) against encumbrance */
static gboolean
on_encumbrance(
	LfHookEvent *event,
	gpointer     user_data
){
	LfProfessions *self;
	gdouble weight;
	gint64 value;

	self = LF_PROFESSIONS(user_data);
	if (!lf_professions_is_enabled(self))
		return FALSE;
	weight = lf_professions_get_bag_weight(self);
	if (weight <= 0.0)
		return FALSE;
	value = lf_hook_event_get_int(event, "value", 0);
	lf_hook_event_set_int(event, "value", MAX(0, value - (gint64)ceil(weight)));
	return FALSE;
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_professions_reset(LF_PROFESSIONS(user_data));
	return FALSE;
}

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_professions_save_state(LF_PROFESSIONS(user_data));
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GError) local = NULL;

	(void)error;
	/* a broken section costs the professions, never the character */
	LF_PROFESSIONS(user_data)->restored = TRUE;
	if (!lf_professions_restore_state(LF_PROFESSIONS(user_data), state, &local))
		g_message("professions: save section skipped: %s", local->message);
	return TRUE;
}

/* a save without the section (older than M13): no professions, but the
 * bag keeps what the gear section's old materials put in it */
static gboolean
on_load(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autoptr(GVariant) bag = NULL;
	LfProfessions *self;

	(void)event;
	self = LF_PROFESSIONS(user_data);
	if (!self->restored) {
		bag = lf_materials_bag_save_state(self->bag);
		g_variant_ref_sink(bag);
		lf_professions_reset(self);
		lf_materials_bag_restore_state(self->bag, bag, NULL);
	}
	self->restored = FALSE;
	place_nodes(self);
	return FALSE;
}

LfProfessions *
lf_professions_attach(LfSession *session)
{
	LfProfessions *self;
	LfSaveGame *save;
	LfWorld *world;
	LfGear *gear;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_professions_get_for_session(session);
	if (self != NULL)
		return self;
	self = lf_professions_new(NULL);
	if (self == NULL)
		return NULL;
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), PROFESSIONS_DATA_KEY, self, g_object_unref);

	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->owner = g_strdup(PROFESSIONS_HOOK_OWNER);
		self->hook_ids[HOOK_ACTIVATE] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_ACTIVATE, self->owner,
		                                                         on_activate, self, NULL, 0);
		self->hook_ids[HOOK_SPACE] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_SPACE_CHANGED, self->owner,
		                                                      on_space, self, NULL, 0);
		self->hook_ids[HOOK_PIXEL] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_MAP_PIXEL_CHANGED, self->owner,
		                                                      on_pixel, self, NULL, 0);
		self->hook_ids[HOOK_PRE_UPDATE] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_PRE_UPDATE, self->owner,
		                                                           on_pre_update, self, NULL, 0);
		self->hook_ids[HOOK_INVENTORY] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_INVENTORY_CHANGED,
		                                                          self->owner, on_inventory, self, NULL, 0);
		self->hook_ids[HOOK_ENCUMBRANCE] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_FORMULA_ENCUMBRANCE,
		                                                            self->owner, on_encumbrance, self, NULL, 0);
		self->hook_ids[HOOK_NEW_GAME] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_NEW_GAME, self->owner,
		                                                         on_new_game, self, NULL, 0);
		self->hook_ids[HOOK_LOAD] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_LOAD, self->owner, on_load,
		                                                     self, NULL, 0);
	}
	self->container_handler = g_signal_connect(session, "container-opened", G_CALLBACK(on_container_opened),
	                                           self);
	world = lf_session_get_world(session);
	if (world != NULL) {
		self->world = world;
		g_object_add_weak_pointer(G_OBJECT(world), (gpointer *)&self->world);
		self->origin_handler = g_signal_connect(world, "origin-shifted", G_CALLBACK(on_origin_shifted), self);
	}
	/* U11.1's salvage and reforging keep their materials in our bag */
	gear = lf_gear_get_for_session(session);
	if (gear != NULL)
		lf_gear_set_materials_bag(gear, self->bag);
	save = lf_session_get_save_game(session);
	if (save != NULL)
		lf_save_game_register_section(save, LF_PROFESSIONS_SAVE_SECTION, LF_SAVE_VERSION_PROFESSIONS,
		                              section_save, section_load, g_object_ref(self), g_object_unref);
	return self;
}

LfProfessions *
lf_professions_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfProfessions *)g_object_get_data(G_OBJECT(session), PROFESSIONS_DATA_KEY);
}

gboolean
lf_professions_get_gathering_position(
	LfProfessions *self,
	gfloat        *out_position
){
	g_return_val_if_fail(LF_IS_PROFESSIONS(self), FALSE);
	g_return_val_if_fail(out_position != NULL, FALSE);

	if (!self->gathering_placed)
		return FALSE;
	memcpy(out_position, self->gathering_at, 3 * sizeof(gfloat));
	return TRUE;
}

LfContainer *
lf_professions_get_skinning_container(LfProfessions *self)
{
	g_return_val_if_fail(LF_IS_PROFESSIONS(self), NULL);
	return self->skinning;
}
