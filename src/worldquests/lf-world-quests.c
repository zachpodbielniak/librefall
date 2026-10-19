/*
 * lf-world-quests.c - the regions' world quest boards
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.2.  Our own design after World of Warcraft's world quests
 * and emissaries and Daggerfall Online's rolling objectives (no code of
 * either).  Five parts:
 *
 *   templates  the built-in data/world-quests.yaml and the mods' own;
 *   rolling    one board per region, each slot a quest rolled from a
 *              seed mixed with the region, the slot, its generation and
 *              the game day (roll_slot()), its spot chosen from the
 *              region's locations (choose_spot());
 *   the clock  expiry and replacement (lf_world_quests_update()), the
 *              emissary's day;
 *   the world  attached to a session: taking up quests at their spot,
 *              placing their objectives when the player comes near,
 *              routing deaths, pick-ups and clicks to them, completing
 *              them with their rewards, the quest log's objective source
 *              and the save section.
 */

#include "librefall.h"
#include "save/lf-save-migrations-private.h"
#include "worldquests/lf-world-quest-objective-private.h"

#include <math.h>
#include <string.h>

#define WORLD_QUESTS_DATA_KEY "lf-world-quests"
#define STATE_VERSION         (2u)
#define BOARD_MAX             (8u)
#define ROLL_ATTEMPTS         (8u)
#define SPOT_ATTEMPTS         (16u)

/* world units: a map pixel, an RMB block, a metre */
#define PIXEL_UNITS           (32768.0)
#define BLOCK_UNITS           (4096.0)
#define METRE_UNITS           (40.0)

/* the emissary's bonus besides its gold: a rare piece */
#define EMISSARY_TIER         (LF_ITEM_TIER_RARE)

/* hook handlers the attached boards connect */
enum {
	HOOK_POST_UPDATE,
	HOOK_ENTITY_DIED,
	HOOK_PICKED_UP,
	HOOK_NPC_CLICKED,
	HOOK_SPACE_CHANGED,
	HOOK_LOAD,
	HOOK_NEW_GAME,
	N_HOOKS
};

/* one region's board: a quest per slot */
typedef struct {
	gint          region;
	LfWorldQuest *slots[BOARD_MAX];
	guint         generations[BOARD_MAX];
	guint         size;
} Board;

/* the emissary's count of one region on its day */
typedef struct {
	gint     region;
	guint    count;
	gboolean paid;
} Emissary;

struct _LfWorldQuests {
	GObject      parent_instance;

	LfConfig    *config;      /* owned, nullable */
	LfMapsFile  *maps;        /* owned, nullable */
	LfSession   *session;     /* weak, NULL headless */
	LfHookBus   *hooks;       /* owned, nullable */
	guint        hook_ids[N_HOOKS];

	guint64      seed;
	guint64      serial;      /* uids handed out */
	GPtrArray   *templates;   /* LfWorldQuestTemplate */
	GPtrArray   *boards;      /* Board, sorted by region */
	GArray      *pending;     /* guint64: quests whose objective was met */
	guint64      day;         /* the emissary's game day */
	GArray      *emissary;    /* Emissary */
	GPtrArray   *mounts;      /* gchar *: every rare mount earned */
	GPtrArray   *mounts_pending; /* gchar *: earned, not yet in the player's stable */
	GHashTable  *materials;   /* gchar * -> GINT_TO_POINTER(count): paid headless */
	guint        completed;
};

static void lf_world_quests_source_init(LfQuestObjectiveSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(LfWorldQuests, lf_world_quests, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_QUEST_OBJECTIVE_SOURCE, lf_world_quests_source_init))

enum {
	SIGNAL_STARTED,
	SIGNAL_COMPLETED,
	SIGNAL_EXPIRED,
	SIGNAL_BOARD_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
board_free(gpointer data)
{
	Board *board;
	guint i;

	board = (Board *)data;
	for (i = 0; i < BOARD_MAX; i++)
		g_clear_object(&board->slots[i]);
	g_free(board);
}

static void
disconnect_hooks(LfWorldQuests *self)
{
	guint i;

	for (i = 0; i < N_HOOKS; i++) {
		if (self->hooks != NULL && self->hook_ids[i] != 0)
			lf_hook_bus_disconnect(self->hooks, self->hook_ids[i]);
		self->hook_ids[i] = 0;
	}
}

static void
lf_world_quests_dispose(GObject *object)
{
	LfWorldQuests *self;

	self = LF_WORLD_QUESTS(object);
	disconnect_hooks(self);
	g_clear_object(&self->hooks);
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	g_clear_object(&self->config);
	g_clear_object(&self->maps);
	G_OBJECT_CLASS(lf_world_quests_parent_class)->dispose(object);
}

static void
lf_world_quests_finalize(GObject *object)
{
	LfWorldQuests *self;

	self = LF_WORLD_QUESTS(object);
	g_ptr_array_unref(self->templates);
	g_ptr_array_unref(self->boards);
	g_array_unref(self->pending);
	g_array_unref(self->emissary);
	g_ptr_array_unref(self->mounts);
	g_ptr_array_unref(self->mounts_pending);
	g_hash_table_unref(self->materials);
	G_OBJECT_CLASS(lf_world_quests_parent_class)->finalize(object);
}

static void
lf_world_quests_class_init(LfWorldQuestsClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_world_quests_dispose;
	object_class->finalize = lf_world_quests_finalize;

	signals[SIGNAL_STARTED] = g_signal_new("started", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL,
	                                       NULL, G_TYPE_NONE, 1, LF_TYPE_WORLD_QUEST);
	signals[SIGNAL_COMPLETED] = g_signal_new("completed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL,
	                                         NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_WORLD_QUEST);
	signals[SIGNAL_EXPIRED] = g_signal_new("expired", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL,
	                                       NULL, G_TYPE_NONE, 1, LF_TYPE_WORLD_QUEST);
	signals[SIGNAL_BOARD_CHANGED] = g_signal_new("board-changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
	                                             NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_INT);
}

static void
lf_world_quests_init(LfWorldQuests *self)
{
	self->templates = g_ptr_array_new_with_free_func((GDestroyNotify)lf_world_quest_template_unref);
	self->boards = g_ptr_array_new_with_free_func(board_free);
	self->pending = g_array_new(FALSE, FALSE, sizeof(guint64));
	self->emissary = g_array_new(FALSE, FALSE, sizeof(Emissary));
	self->mounts = g_ptr_array_new_with_free_func(g_free);
	self->mounts_pending = g_ptr_array_new_with_free_func(g_free);
	self->materials = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
}

/* =========================================================================
 * Small helpers
 * ========================================================================= */

/* splitmix64: one well-mixed word from another */
static guint64
mix(guint64 x)
{
	x += G_GUINT64_CONSTANT(0x9E3779B97F4A7C15);
	x = (x ^ (x >> 30)) * G_GUINT64_CONSTANT(0xBF58476D1CE4E5B9);
	x = (x ^ (x >> 27)) * G_GUINT64_CONSTANT(0x94D049BB133111EB);
	return x ^ (x >> 31);
}

static gint
config_int(
	LfWorldQuests *self,
	const gchar   *key,
	gint           fallback
){
	gint value;

	if (self->config == NULL)
		return fallback;
	value = fallback;
	g_object_get(self->config, key, &value, NULL);
	return value;
}

static gboolean
config_bool(
	LfWorldQuests *self,
	const gchar   *key,
	gboolean       fallback
){
	gboolean value;

	if (self->config == NULL)
		return fallback;
	value = fallback;
	g_object_get(self->config, key, &value, NULL);
	return value;
}

/* game seconds now (0 headless) */
static guint64
session_now(LfWorldQuests *self)
{
	LfWorldTime *clock;

	clock = self->session != NULL ? lf_session_get_world_time(self->session) : NULL;
	return clock != NULL ? (guint64)lf_world_time_to_seconds(clock) : 0;
}

static Board *
find_board(
	LfWorldQuests *self,
	gint           region
){
	guint i;

	for (i = 0; i < self->boards->len; i++) {
		Board *board;

		board = (Board *)g_ptr_array_index(self->boards, i);
		if (board->region == region)
			return board;
	}
	return NULL;
}

static gint
compare_boards(
	gconstpointer a,
	gconstpointer b
){
	const Board *x;
	const Board *y;

	x = *(const Board * const *)a;
	y = *(const Board * const *)b;
	return x->region < y->region ? -1 : (x->region > y->region ? 1 : 0);
}

static Emissary *
find_emissary(
	LfWorldQuests *self,
	gint           region,
	gboolean       create
){
	Emissary fresh;
	guint i;

	for (i = 0; i < self->emissary->len; i++)
		if (g_array_index(self->emissary, Emissary, i).region == region)
			return &g_array_index(self->emissary, Emissary, i);
	if (!create)
		return NULL;
	fresh.region = region;
	fresh.count = 0;
	fresh.paid = FALSE;
	g_array_append_val(self->emissary, fresh);
	return &g_array_index(self->emissary, Emissary, self->emissary->len - 1);
}

static void
source_changed(LfWorldQuests *self)
{
	lf_quest_objective_source_changed(LF_QUEST_OBJECTIVE_SOURCE(self));
}

/* the quest log's guidance of the session, when there is one */
static LfQuestGuidance *
guidance_of(LfWorldQuests *self)
{
	return self->session != NULL ? lf_quest_guidance_get_for_session(self->session) : NULL;
}

/* =========================================================================
 * Construction
 * ========================================================================= */

static void
load_builtin(LfWorldQuests *self)
{
	g_autoptr(GError) error = NULL;

	if (lf_world_quests_add_templates(self, lf_world_quest_templates_builtin_text(), LF_WORLD_QUESTS_BUILTIN_OWNER,
	                                  &error) == 0 && error != NULL)
		g_warning("world quests: the built-in templates: %s", error->message);
}

LfWorldQuests *
lf_world_quests_new(
	LfConfig   *config,
	LfMapsFile *maps,
	guint64     seed
){
	LfWorldQuests *self;

	self = (LfWorldQuests *)g_object_new(LF_TYPE_WORLD_QUESTS, NULL);
	self->config = config != NULL ? (LfConfig *)g_object_ref(config) : NULL;
	self->maps = maps != NULL ? (LfMapsFile *)g_object_ref(maps) : NULL;
	self->seed = seed;
	load_builtin(self);
	return self;
}

LfSession *
lf_world_quests_get_session(LfWorldQuests *self)
{
	g_return_val_if_fail(LF_IS_WORLD_QUESTS(self), NULL);
	return self->session;
}

gboolean
lf_world_quests_is_enabled(LfWorldQuests *self)
{
	g_return_val_if_fail(LF_IS_WORLD_QUESTS(self), FALSE);
	return config_bool(self, "worldquests-enabled", TRUE);
}

guint64
lf_world_quests_get_seed(LfWorldQuests *self)
{
	g_return_val_if_fail(LF_IS_WORLD_QUESTS(self), 0);
	return self->seed;
}

/* =========================================================================
 * Templates
 * ========================================================================= */

LfWorldQuestTemplate *
lf_world_quests_find_template(
	LfWorldQuests *self,
	const gchar   *id
){
	guint i;

	g_return_val_if_fail(LF_IS_WORLD_QUESTS(self), NULL);
	g_return_val_if_fail(id != NULL, NULL);

	for (i = 0; i < self->templates->len; i++) {
		LfWorldQuestTemplate *template;

		template = (LfWorldQuestTemplate *)g_ptr_array_index(self->templates, i);
		if (strcmp(template->id, id) == 0)
			return template;
	}
	return NULL;
}

guint
lf_world_quests_add_templates(
	LfWorldQuests  *self,
	const gchar    *text,
	const gchar    *owner,
	GError        **error
){
	g_autoptr(GPtrArray) parsed = NULL;
	guint i;

	g_return_val_if_fail(LF_IS_WORLD_QUESTS(self), 0);
	g_return_val_if_fail(text != NULL, 0);
	g_return_val_if_fail(error == NULL || *error == NULL, 0);

	parsed = lf_world_quest_templates_parse(text, -1, owner, error);
	if (parsed == NULL)
		return 0;
	/* staged: an id loaded already refuses the whole document */
	for (i = 0; i < parsed->len; i++) {
		LfWorldQuestTemplate *template;

		template = (LfWorldQuestTemplate *)g_ptr_array_index(parsed, i);
		if (lf_world_quests_find_template(self, template->id) != NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "world quest template \"%s\" is loaded already",
			            template->id);
			return 0;
		}
	}
	for (i = 0; i < parsed->len; i++)
		g_ptr_array_add(self->templates,
		                lf_world_quest_template_ref((LfWorldQuestTemplate *)g_ptr_array_index(parsed, i)));
	return parsed->len;
}

guint
lf_world_quests_remove_owner(
	LfWorldQuests *self,
	const gchar   *owner
){
	guint removed;
	guint i;

	g_return_val_if_fail(LF_IS_WORLD_QUESTS(self), 0);
	g_return_val_if_fail(owner != NULL, 0);

	removed = 0;
	for (i = self->templates->len; i > 0; i--) {
		LfWorldQuestTemplate *template;

		template = (LfWorldQuestTemplate *)g_ptr_array_index(self->templates, i - 1);
		if (g_strcmp0(template->owner, owner) == 0) {
			g_ptr_array_remove_index(self->templates, i - 1);
			removed++;
		}
	}
	return removed;
}

GPtrArray *
lf_world_quests_get_templates(LfWorldQuests *self)
{
	GPtrArray *out;
	guint i;

	g_return_val_if_fail(LF_IS_WORLD_QUESTS(self), NULL);

	out = g_ptr_array_new_with_free_func((GDestroyNotify)lf_world_quest_template_unref);
	for (i = 0; i < self->templates->len; i++)
		g_ptr_array_add(out, lf_world_quest_template_ref(
			(LfWorldQuestTemplate *)g_ptr_array_index(self->templates, i)));
	return out;
}

/* =========================================================================
 * Rolling
 * ========================================================================= */

guint
lf_world_quests_get_board_size(LfWorldQuests *self)
{
	g_return_val_if_fail(LF_IS_WORLD_QUESTS(self), 0);
	return (guint)CLAMP(config_int(self, "worldquests-board-size", 4), 1, (gint)BOARD_MAX);
}

/* the region's people's faction, -1 unknown */
static gint
region_faction(
	LfWorldQuests *self,
	gint           region
){
	LfFactionTable *factions;

	factions = self->session != NULL ? lf_session_get_factions(self->session) : NULL;
	if (factions == NULL || region < 0 || region >= LF_REGION_COUNT)
		return -1;
	return lf_faction_table_get_region_faction(factions, region);
}

static gboolean
is_town(LfLocationType type)
{
	return type == LF_LOCATION_TYPE_TOWN_CITY || type == LF_LOCATION_TYPE_TOWN_HAMLET ||
	       type == LF_LOCATION_TYPE_TOWN_VILLAGE;
}

/* a location of @locations stands at the pixel */
static gboolean
pixel_has_location(
	const LfLocationSummary *locations,
	guint                    n,
	gint                     x,
	gint                     y
){
	guint i;

	for (i = 0; i < n; i++)
		if (locations[i].map_pixel_x == x && locations[i].map_pixel_y == y)
			return TRUE;
	return FALSE;
}

/*
 * snap_to_road:
 * An escort stands on one of M10's roads: the nearest road or track pixel
 * within 4 pixels that holds no location, at its centre (a road's arms
 * leave its pixel's centre); the first pass keeps to the quest's @region,
 * the second may cross its border.  Nothing changes without a road
 * network (or when no such pixel lies near): the objective then walks
 * its straight fallback.
 */
static void
snap_to_road(
	LfWorldQuests          *self,
	LfWorldQuestSpot       *spot,
	gint                    region,
	const LfLocationSummary *locations,
	guint                   n
){
	LfRoadNetwork *roads;
	gint pass;
	gint radius;
	gint dx;
	gint dy;

	roads = self->session != NULL ? lf_wqo_escort_roads(self->session) : NULL;
	if (roads == NULL)
		return;
	for (pass = 0; pass < 2; pass++) {
		for (radius = 0; radius <= 4; radius++) {
			for (dy = -radius; dy <= radius; dy++) {
				for (dx = -radius; dx <= radius; dx++) {
					gint world_x;
					gint world_z;
					gint x;
					gint y;

					if (MAX(ABS(dx), ABS(dy)) != radius)
						continue;
					x = spot->map_x + dx;
					y = spot->map_y + dy;
					if (lf_road_network_get_kind(roads, x, y) == LF_ROAD_KIND_NONE ||
					    pixel_has_location(locations, n, x, y) ||
					    (pass == 0 && lf_maps_file_get_region_for_map_pixel(self->maps, x, y) != region))
						continue;
					spot->map_x = x;
					spot->map_y = y;
					lf_map_coords_map_pixel_to_world_coord(x, y, &world_x, &world_z);
					spot->world_x = (gdouble)world_x + PIXEL_UNITS * 0.5;
					spot->world_z = (gdouble)world_z + PIXEL_UNITS * 0.5;
					return;
				}
			}
		}
	}
}

/*
 * choose_spot:
 * Where a quest of @kind stands in @region: a delivery or a defence at
 * the south gate of one of its towns (25 m outside the town's blocks,
 * which are centred in their pixel); anything else in the wild: a map
 * pixel of the region next to one of its locations without a location
 * of its own, else the outskirts corner of a location's pixel.  Without
 * map data, the middle of a pixel named by the region.
 */
/* gaps (G10): the location types a captive is held in */
static gboolean
is_dungeon_location(LfLocationType type)
{
	return type == LF_LOCATION_TYPE_DUNGEON_LABYRINTH || type == LF_LOCATION_TYPE_DUNGEON_KEEP ||
	       type == LF_LOCATION_TYPE_DUNGEON_RUIN || type == LF_LOCATION_TYPE_GRAVEYARD ||
	       type == LF_LOCATION_TYPE_COVEN;
}

/*
 * mark_dungeon:
 * Gaps (G10): a rescue whose spot is a dungeon location (rolled with
 * worldquests.dungeon-rescues, or loaded so) is held inside it: its
 * objective stands there (lf_wqo_set_dungeon()).  The spot's location is
 * saved already, so the save layout is unchanged.
 */
static void
mark_dungeon(
	LfWorldQuests *self,
	LfWorldQuest  *quest
){
	const LfWorldQuestSpot *spot;
	g_autoptr(LfRegion) info = NULL;
	const LfLocationSummary *locations;
	guint n;

	if (quest == NULL)
		return;
	spot = lf_world_quest_get_spot(quest);
	if (lf_world_quest_get_template(quest)->kind != LF_WORLD_QUEST_KIND_RESCUE ||
	    self->maps == NULL || spot->location < 0 || spot->region < 0 ||
	    (guint)spot->region >= lf_maps_file_get_region_count(self->maps))
		return;
	info = lf_maps_file_get_region(self->maps, (guint)spot->region, NULL);
	locations = info != NULL ? lf_region_get_locations(info, &n) : NULL;
	if (locations == NULL || (guint)spot->location >= n ||
	    !is_dungeon_location(locations[spot->location].location_type))
		return;
	lf_wqo_set_dungeon(lf_world_quest_get_objective(quest), spot->map_x, spot->map_y);
}

static gboolean
choose_spot(
	LfWorldQuests     *self,
	gint               region,
	LfWorldQuestKind   kind,
	LfRandom          *random,
	LfWorldQuestSpot  *spot,
	gchar            **location_name
){
	g_autoptr(LfRegion) info = NULL;
	const LfLocationSummary *locations;
	const LfLocationSummary *chosen;
	gboolean town;
	gint world_x;
	gint world_z;
	guint n;
	guint i;

	spot->region = region;
	spot->location = -1;
	spot->climate = -1;
	*location_name = NULL;
	town = kind == LF_WORLD_QUEST_KIND_DELIVER || kind == LF_WORLD_QUEST_KIND_DEFEND;

	/* --- no map data: a pixel named by the region --- */
	if (self->maps == NULL) {
		spot->map_x = 10 + region * 3;
		spot->map_y = 100;
		lf_map_coords_map_pixel_to_world_coord(spot->map_x, spot->map_y, &world_x, &world_z);
		spot->world_x = (gdouble)world_x + PIXEL_UNITS * 0.5;
		spot->world_z = (gdouble)world_z + PIXEL_UNITS * 0.5;
		if (town)
			*location_name = g_strdup_printf("Town %d", region);
		return TRUE;
	}
	if (region < 0 || (guint)region >= lf_maps_file_get_region_count(self->maps))
		return FALSE;
	info = lf_maps_file_get_region(self->maps, (guint)region, NULL);
	locations = info != NULL ? lf_region_get_locations(info, &n) : NULL;
	if (locations == NULL || n == 0)
		return FALSE;

	/* --- gaps (G10): a rescue held in one of the region's dungeons --- */
	if (kind == LF_WORLD_QUEST_KIND_RESCUE && config_bool(self, "worldquests-dungeon-rescues", FALSE)) {
		guint dungeons;
		guint pick;

		dungeons = 0;
		for (i = 0; i < n; i++)
			if (is_dungeon_location(locations[i].location_type))
				dungeons++;
		if (dungeons > 0) {
			pick = (guint)lf_random_range(random, 0, (gint)dungeons);
			for (i = 0; i < n; i++) {
				if (!is_dungeon_location(locations[i].location_type))
					continue;
				if (pick-- > 0)
					continue;
				spot->map_x = locations[i].map_pixel_x;
				spot->map_y = locations[i].map_pixel_y;
				spot->location = (gint)i;
				lf_map_coords_map_pixel_to_world_coord(spot->map_x, spot->map_y, &world_x, &world_z);
				spot->world_x = (gdouble)world_x + PIXEL_UNITS * 0.5;
				spot->world_z = (gdouble)world_z + PIXEL_UNITS * 0.5;
				spot->climate = lf_maps_file_get_climate_index(self->maps, spot->map_x, spot->map_y);
				*location_name = g_strdup(locations[i].name);
				return TRUE;
			}
		}
	}

	/* --- a location to start from: a town when the kind needs one --- */
	chosen = NULL;
	for (i = 0; i < SPOT_ATTEMPTS && chosen == NULL; i++) {
		const LfLocationSummary *candidate;

		candidate = &locations[lf_random_range(random, 0, (gint)n)];
		if (!town || is_town(candidate->location_type))
			chosen = candidate;
	}
	for (i = 0; town && chosen == NULL && i < n; i++)
		if (is_town(locations[i].location_type))
			chosen = &locations[i];
	if (chosen == NULL)
		return FALSE;
	lf_map_coords_map_pixel_to_world_coord(chosen->map_pixel_x, chosen->map_pixel_y, &world_x, &world_z);

	if (town) {
		g_autoptr(LfLocation) location = NULL;
		gdouble height;
		guint index;

		index = (guint)(chosen - locations);
		location = lf_maps_file_get_location(self->maps, (guint)region, index, NULL);
		height = location != NULL ? (gdouble)lf_location_get_height(location) : 4.0;
		spot->map_x = chosen->map_pixel_x;
		spot->map_y = chosen->map_pixel_y;
		spot->location = (gint)index;
		spot->world_x = (gdouble)world_x + PIXEL_UNITS * 0.5;
		spot->world_z = (gdouble)world_z + PIXEL_UNITS * 0.5 - height * BLOCK_UNITS * 0.5 - 25.0 * METRE_UNITS;
		*location_name = g_strdup(chosen->name);
	} else {
		gboolean found;

		/* the wild next to it */
		found = FALSE;
		for (i = 0; i < SPOT_ATTEMPTS && !found; i++) {
			gint x;
			gint y;

			x = chosen->map_pixel_x + lf_random_range_inclusive(random, -2, 2);
			y = chosen->map_pixel_y + lf_random_range_inclusive(random, -2, 2);
			if ((x == chosen->map_pixel_x && y == chosen->map_pixel_y) ||
			    lf_maps_file_get_region_for_map_pixel(self->maps, x, y) != region ||
			    pixel_has_location(locations, n, x, y))
				continue;
			spot->map_x = x;
			spot->map_y = y;
			lf_map_coords_map_pixel_to_world_coord(x, y, &world_x, &world_z);
			spot->world_x = (gdouble)world_x + PIXEL_UNITS * 0.5 +
			                (gdouble)lf_random_range_inclusive(random, -6000, 6000);
			spot->world_z = (gdouble)world_z + PIXEL_UNITS * 0.5 +
			                (gdouble)lf_random_range_inclusive(random, -6000, 6000);
			found = TRUE;
		}
		/* else the outskirts of the location's own pixel */
		if (!found) {
			spot->map_x = chosen->map_pixel_x;
			spot->map_y = chosen->map_pixel_y;
			spot->world_x = (gdouble)world_x + 3000.0 + (gdouble)lf_random_range_inclusive(random, 0, 1500);
			spot->world_z = (gdouble)world_z + 3000.0 + (gdouble)lf_random_range_inclusive(random, 0, 1500);
		}
	}
	if (kind == LF_WORLD_QUEST_KIND_ESCORT && !town)
		snap_to_road(self, spot, region, locations, n);
	spot->climate = lf_maps_file_get_climate_index(self->maps, spot->map_x, spot->map_y);
	return TRUE;
}

/* the region's name for the log */
static const gchar *
region_name(
	LfWorldQuests *self,
	gint           region
){
	const gchar *name;

	name = self->maps != NULL && region >= 0 ? lf_maps_file_get_region_name((guint)region) : NULL;
	return name != NULL ? name : "";
}

/* a template already on another slot of the board */
static gboolean
on_board(
	Board                *board,
	guint                 slot,
	LfWorldQuestTemplate *template
){
	guint i;

	for (i = 0; i < board->size; i++)
		if (i != slot && board->slots[i] != NULL &&
		    strcmp(lf_world_quest_get_template(board->slots[i])->id, template->id) == 0)
			return TRUE;
	return FALSE;
}

/*
 * roll_slot:
 * The quest of @board's @slot at its current generation, appearing at
 * @now: drawn from the templates that fit the region and its faction
 * (not already on another slot when others fit), weighted, then a spot
 * whose climate the template accepts.  Deterministic: the same seed,
 * region, slot, generation and day roll the same quest.
 */
static LfWorldQuest *
roll_slot(
	LfWorldQuests *self,
	Board         *board,
	guint          slot,
	guint64        now
){
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(GPtrArray) candidates = NULL;
	guint64 day;
	gint faction;
	guint attempt;
	guint i;

	day = now / LF_WORLD_QUESTS_DAY;
	random = lf_random_new(mix(self->seed ^ mix((guint64)(board->region + 1)) ^ mix(((guint64)slot + 1) << 8) ^
	                           mix((guint64)board->generations[slot] * 31 + 7) ^ mix(day + 11)));
	faction = region_faction(self, board->region);

	/* --- the templates that fit, without the board's own when others do --- */
	candidates = g_ptr_array_new();
	for (i = 0; i < self->templates->len; i++) {
		LfWorldQuestTemplate *template;

		template = (LfWorldQuestTemplate *)g_ptr_array_index(self->templates, i);
		if (lf_world_quest_template_fits(template, board->region, -1, faction) && !on_board(board, slot, template))
			g_ptr_array_add(candidates, template);
	}
	if (candidates->len == 0) {
		for (i = 0; i < self->templates->len; i++) {
			LfWorldQuestTemplate *template;

			template = (LfWorldQuestTemplate *)g_ptr_array_index(self->templates, i);
			if (lf_world_quest_template_fits(template, board->region, -1, faction))
				g_ptr_array_add(candidates, template);
		}
	}

	for (attempt = 0; attempt < ROLL_ATTEMPTS && candidates->len > 0; attempt++) {
		g_autofree gchar *location_name = NULL;
		LfWorldQuestTemplate *template;
		LfWorldQuestSpot spot;
		guint64 hours;
		gint total;
		gint pick;

		/* --- a template by weight --- */
		total = 0;
		for (i = 0; i < candidates->len; i++)
			total += ((LfWorldQuestTemplate *)g_ptr_array_index(candidates, i))->weight;
		if (total <= 0)
			break;
		pick = lf_random_range(random, 0, total);
		template = NULL;
		for (i = 0; i < candidates->len; i++) {
			template = (LfWorldQuestTemplate *)g_ptr_array_index(candidates, i);
			pick -= template->weight;
			if (pick < 0)
				break;
		}

		/* --- its spot, in a climate it accepts --- */
		memset(&spot, 0, sizeof(spot));
		spot.slot = (gint)slot;
		spot.generation = board->generations[slot];
		spot.faction = faction;
		if (!choose_spot(self, board->region, template->kind, random, &spot, &location_name) ||
		    !lf_world_quest_template_fits(template, board->region, spot.climate, faction)) {
			g_ptr_array_remove(candidates, template);
			continue;
		}
		hours = (guint64)lf_random_range_inclusive(random, template->min_hours, template->max_hours);
		self->serial++;
		{
			LfWorldQuest *quest;

			quest = lf_world_quest_new(LF_QUEST_OBJECTIVE_SOURCE_UID_BASE + self->serial, template, &spot,
			                           region_name(self, board->region), location_name, now, now + hours * 3600);
			mark_dungeon(self, quest);
			return quest;
		}
	}
	return NULL;
}

/* the quest's objective met: completed on the next update (outside the
 * hook that reported it) */
static void
on_progressed(
	LfWorldQuestObjective *objective,
	gint                   progress,
	gpointer               user_data
){
	LfWorldQuests *self;
	guint64 uid;

	(void)progress;
	self = LF_WORLD_QUESTS(user_data);
	if (lf_world_quest_objective_is_complete(objective)) {
		uid = lf_world_quest_objective_get_uid(objective);
		g_array_append_val(self->pending, uid);
	}
	source_changed(self);
}

/* puts @quest in its slot (taking the reference) */
static void
place_quest(
	LfWorldQuests *self,
	Board         *board,
	guint          slot,
	LfWorldQuest  *quest
){
	g_clear_object(&board->slots[slot]);
	board->slots[slot] = quest;
	if (quest != NULL)
		g_signal_connect_object(lf_world_quest_get_objective(quest), "progressed", G_CALLBACK(on_progressed),
		                        self, (GConnectFlags)0);
}

gboolean
lf_world_quests_roll_board(
	LfWorldQuests *self,
	gint           region,
	guint64        now
){
	Board *board;
	guint size;
	guint slot;
	gboolean any;

	g_return_val_if_fail(LF_IS_WORLD_QUESTS(self), FALSE);

	if (region < 0)
		return FALSE;
	if (find_board(self, region) != NULL) {
		lf_world_quests_update(self, now);
		return TRUE;
	}
	board = g_new0(Board, 1);
	board->region = region;
	size = lf_world_quests_get_board_size(self);
	board->size = size;
	any = FALSE;
	for (slot = 0; slot < size; slot++) {
		LfWorldQuest *quest;

		quest = roll_slot(self, board, slot, now);
		place_quest(self, board, slot, quest);
		any |= quest != NULL;
	}
	if (!any) {
		board_free(board);
		return FALSE;
	}
	g_ptr_array_add(self->boards, board);
	g_ptr_array_sort(self->boards, compare_boards);
	g_signal_emit(self, signals[SIGNAL_BOARD_CHANGED], 0, region);
	source_changed(self);
	return TRUE;
}

GPtrArray *
lf_world_quests_get_board(
	LfWorldQuests *self,
	gint           region
){
	GPtrArray *out;
	Board *board;
	guint i;

	g_return_val_if_fail(LF_IS_WORLD_QUESTS(self), NULL);

	out = g_ptr_array_new_with_free_func(g_object_unref);
	board = find_board(self, region);
	for (i = 0; board != NULL && i < board->size; i++)
		if (board->slots[i] != NULL)
			g_ptr_array_add(out, g_object_ref(board->slots[i]));
	return out;
}

GArray *
lf_world_quests_get_regions(LfWorldQuests *self)
{
	GArray *out;
	guint i;

	g_return_val_if_fail(LF_IS_WORLD_QUESTS(self), NULL);

	out = g_array_new(FALSE, FALSE, sizeof(gint));
	for (i = 0; i < self->boards->len; i++)
		g_array_append_val(out, ((Board *)g_ptr_array_index(self->boards, i))->region);
	return out;
}

LfWorldQuest *
lf_world_quests_find(
	LfWorldQuests *self,
	guint64        uid
){
	guint b;
	guint i;

	g_return_val_if_fail(LF_IS_WORLD_QUESTS(self), NULL);

	for (b = 0; b < self->boards->len; b++) {
		Board *board;

		board = (Board *)g_ptr_array_index(self->boards, b);
		for (i = 0; i < board->size; i++)
			if (board->slots[i] != NULL && lf_world_quest_get_uid(board->slots[i]) == uid)
				return board->slots[i];
	}
	return NULL;
}

GPtrArray *
lf_world_quests_get_active(LfWorldQuests *self)
{
	GPtrArray *out;
	guint b;
	guint i;

	g_return_val_if_fail(LF_IS_WORLD_QUESTS(self), NULL);

	out = g_ptr_array_new_with_free_func(g_object_unref);
	for (b = 0; b < self->boards->len; b++) {
		Board *board;

		board = (Board *)g_ptr_array_index(self->boards, b);
		for (i = 0; i < board->size; i++)
			if (board->slots[i] != NULL && lf_world_quest_get_state(board->slots[i]) == LF_WORLD_QUEST_STATE_ACTIVE)
				g_ptr_array_add(out, g_object_ref(board->slots[i]));
	}
	return out;
}

/* =========================================================================
 * Hooks and messages
 * ========================================================================= */

static LfHookEvent *
quest_event(
	LfHookPoint   point,
	LfWorldQuest *quest
){
	const LfWorldQuestSpot *spot;
	LfHookEvent *event;

	spot = lf_world_quest_get_spot(quest);
	event = lf_hook_event_new(point);
	lf_hook_event_set_int(event, "uid", (gint64)lf_world_quest_get_uid(quest));
	lf_hook_event_set_string(event, "template", lf_world_quest_get_template(quest)->id);
	lf_hook_event_set_string(event, "kind",
	                         lf_enum_to_nick(LF_TYPE_WORLD_QUEST_KIND, (gint)lf_world_quest_get_template(quest)->kind));
	lf_hook_event_set_string(event, "title", lf_world_quest_get_title(quest));
	lf_hook_event_set_int(event, "region", spot->region);
	lf_hook_event_set_string(event, "region-name", lf_world_quest_get_region_name(quest));
	lf_hook_event_set_int(event, "map-x", spot->map_x);
	lf_hook_event_set_int(event, "map-y", spot->map_y);
	lf_hook_event_set_object(event, "quest", G_OBJECT(quest));
	return event;
}

static void
post(
	LfWorldQuests *self,
	const gchar   *text
){
	if (self->session != NULL)
		lf_session_post_message(self->session, text);
}

/* =========================================================================
 * Taking up, expiry
 * ========================================================================= */

gboolean
lf_world_quests_start(
	LfWorldQuests  *self,
	guint64         uid,
	GError        **error
){
	g_autoptr(LfHookEvent) event = NULL;
	g_autofree gchar *line = NULL;
	LfQuestGuidance *guidance;
	LfWorldQuest *quest;

	g_return_val_if_fail(LF_IS_WORLD_QUESTS(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	quest = lf_world_quests_find(self, uid);
	if (quest == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no world quest %" G_GUINT64_FORMAT, uid);
		return FALSE;
	}
	if (!lf_world_quests_is_enabled(self) || lf_world_quest_get_state(quest) != LF_WORLD_QUEST_STATE_OFFERED) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s is not on offer", lf_world_quest_get_title(quest));
		return FALSE;
	}
	lf_world_quest_set_state(quest, LF_WORLD_QUEST_STATE_ACTIVE);
	lf_world_quest_objective_begin(lf_world_quest_get_objective(quest), self->session);
	if (self->hooks != NULL) {
		event = quest_event(LF_HOOK_WORLD_QUEST_STARTED, quest);
		lf_hook_bus_emit(self->hooks, event);
	}
	g_signal_emit(self, signals[SIGNAL_STARTED], 0, quest);
	source_changed(self);
	guidance = guidance_of(self);
	if (guidance != NULL && (self->session == NULL || self->config == NULL ||
	                         config_bool(self, "quests-auto-track", TRUE)))
		lf_quest_guidance_set_tracked(guidance, uid, TRUE);
	line = g_strdup_printf("World quest: %s", lf_world_quest_get_title(quest));
	post(self, line);
	return TRUE;
}

/* an unfinished quest that was taken up runs out of time */
static void
expire(
	LfWorldQuests *self,
	LfWorldQuest  *quest
){
	g_autoptr(LfHookEvent) event = NULL;
	g_autofree gchar *line = NULL;
	gboolean active;

	active = lf_world_quest_get_state(quest) == LF_WORLD_QUEST_STATE_ACTIVE;
	if (lf_world_quest_get_state(quest) == LF_WORLD_QUEST_STATE_COMPLETED)
		return;
	lf_world_quest_set_state(quest, LF_WORLD_QUEST_STATE_EXPIRED);
	if (!active)
		return;
	if (self->session != NULL)
		lf_world_quest_objective_dematerialize(lf_world_quest_get_objective(quest), self->session);
	if (self->hooks != NULL) {
		event = quest_event(LF_HOOK_WORLD_QUEST_EXPIRED, quest);
		lf_hook_bus_emit(self->hooks, event);
	}
	g_signal_emit(self, signals[SIGNAL_EXPIRED], 0, quest);
	line = g_strdup_printf("World quest expired: %s", lf_world_quest_get_title(quest));
	post(self, line);
}

/* the completions the objectives reported */
static void
run_pending(LfWorldQuests *self)
{
	while (self->pending->len > 0) {
		guint64 uid;
		LfWorldQuest *quest;

		uid = g_array_index(self->pending, guint64, 0);
		g_array_remove_index(self->pending, 0);
		quest = lf_world_quests_find(self, uid);
		if (quest != NULL && lf_world_quest_get_state(quest) == LF_WORLD_QUEST_STATE_ACTIVE)
			lf_world_quests_complete(self, uid, NULL);
	}
}

guint
lf_world_quests_update(
	LfWorldQuests *self,
	guint64        now
){
	guint replaced;
	guint b;

	g_return_val_if_fail(LF_IS_WORLD_QUESTS(self), 0);

	run_pending(self);
	if (self->mounts_pending->len > 0)
		(void)lf_world_quests_grant_mounts(self);

	/* --- a new day: the emissary's counts start again --- */
	if (now / LF_WORLD_QUESTS_DAY != self->day) {
		self->day = now / LF_WORLD_QUESTS_DAY;
		g_array_set_size(self->emissary, 0);
	}

	/* --- every slot whose quest ran out rolls its next generation --- */
	replaced = 0;
	for (b = 0; b < self->boards->len; b++) {
		Board *board;
		gboolean changed;
		guint slot;

		board = (Board *)g_ptr_array_index(self->boards, b);
		changed = FALSE;
		for (slot = 0; slot < board->size; slot++) {
			guint guard;

			/* several generations at once after a long rest, a few at most */
			for (guard = 0; guard < 64 && board->slots[slot] != NULL &&
			     now >= lf_world_quest_get_expires(board->slots[slot]); guard++) {
				guint64 when;

				when = lf_world_quest_get_expires(board->slots[slot]);
				expire(self, board->slots[slot]);
				board->generations[slot]++;
				place_quest(self, board, slot, roll_slot(self, board, slot, when));
				replaced++;
				changed = TRUE;
			}
		}
		if (changed)
			g_signal_emit(self, signals[SIGNAL_BOARD_CHANGED], 0, board->region);
	}
	if (replaced > 0)
		source_changed(self);
	return replaced;
}

/* =========================================================================
 * Completion and rewards
 * ========================================================================= */

static LfPlayer *
player_of(LfWorldQuests *self)
{
	return self->session != NULL ? lf_session_get_player(self->session) : NULL;
}

/* a weapon or armour piece of @tier at the player's level */
static gchar *
give_gear(
	LfWorldQuests *self,
	LfItemTier     tier,
	LfRandom      *random
){
	g_autoptr(LfItem) item = NULL;
	LfItemTemplateTable *templates;
	LfItemGroup group;
	LfPlayer *player;
	LfGear *gear;
	gint count;
	gint level;

	player = player_of(self);
	templates = self->session != NULL ? lf_session_get_item_templates(self->session) : NULL;
	if (player == NULL || templates == NULL)
		return NULL;
	group = lf_random_range(random, 0, 2) == 0 ? LF_ITEM_GROUP_WEAPONS : LF_ITEM_GROUP_ARMOR;
	count = (gint)lf_item_template_table_get_group_count(templates, group);
	if (count <= 0)
		return NULL;
	item = lf_item_new(templates, group, lf_random_range(random, 0, count), NULL);
	if (item == NULL)
		return NULL;
	level = MAX(1, lf_entity_get_level(LF_ENTITY(player)));
	gear = lf_gear_get_for_session(self->session);
	if (gear != NULL && lf_gear_is_eligible(gear, item))
		lf_gear_apply_tier(gear, item, tier, level, random);
	lf_item_collection_add(lf_entity_get_items(LF_ENTITY(player)), item);
	/* lf_item_get_name() is already (transfer full) */
	return lf_item_get_name(item);
}

/* one reward, unless its chance fails; FALSE when it was not paid */
static gboolean
pay(
	LfWorldQuests            *self,
	LfWorldQuest             *quest,
	const LfWorldQuestReward *reward,
	LfRandom                 *random
){
	LfFactionTable *factions;
	LfPlayer *player;
	gint region;
	gint faction;

	if (reward->chance < 1000 && lf_random_range(random, 0, 1000) >= reward->chance)
		return FALSE;
	player = player_of(self);
	region = lf_world_quest_get_spot(quest)->region;
	switch (reward->kind) {
	case LF_WORLD_QUEST_REWARD_GOLD:
		if (player != NULL)
			lf_entity_set_gold(LF_ENTITY(player), lf_entity_get_gold(LF_ENTITY(player)) + reward->amount);
		return TRUE;
	case LF_WORLD_QUEST_REWARD_GEAR: {
		g_autofree gchar *name = NULL;

		name = give_gear(self, reward->tier, random);
		return name != NULL || self->session == NULL;
	}
	case LF_WORLD_QUEST_REWARD_REPUTATION:
		factions = self->session != NULL ? lf_session_get_factions(self->session) : NULL;
		if (factions == NULL)
			return self->session == NULL;
		faction = reward->id != NULL ? (gint)g_ascii_strtoll(reward->id, NULL, 10) : region_faction(self, region);
		if (faction > 0)
			lf_faction_table_change_reputation(factions, faction, reward->amount, TRUE, "world-quest");
		else if (region >= 0 && region < LF_REGION_COUNT)
			lf_faction_table_change_legal_reputation(factions, region, reward->amount, "world-quest");
		return TRUE;
	case LF_WORLD_QUEST_REWARD_MATERIALS: {
		LfGear *gear;

		/* the M11 materials bag; headless, the boards keep the count */
		gear = self->session != NULL ? lf_gear_get_for_session(self->session) : NULL;
		if (gear != NULL) {
			lf_gear_add_material(gear, reward->id, reward->amount);
		} else {
			gint held;

			held = GPOINTER_TO_INT(g_hash_table_lookup(self->materials, reward->id));
			g_hash_table_insert(self->materials, g_strdup(reward->id), GINT_TO_POINTER(held + reward->amount));
		}
		return TRUE;
	}
	case LF_WORLD_QUEST_REWARD_MOUNT: {
		guint i;

		for (i = 0; i < self->mounts->len; i++)
			if (strcmp((const gchar *)g_ptr_array_index(self->mounts, i), reward->id) == 0)
				return TRUE;
		g_ptr_array_add(self->mounts, g_strdup(reward->id));
		/* the steeds honour it now, or as soon as they can (steeds.enabled,
		 * a free stall): the id waits in the pending list, which is saved */
		g_ptr_array_add(self->mounts_pending, g_strdup(reward->id));
		lf_world_quests_grant_mounts(self);
		return TRUE;
	}
	case LF_WORLD_QUEST_REWARD_ACHIEVEMENT: {
		LfAchievements *achievements;

		achievements = self->session != NULL ? lf_achievements_get_for_session(self->session) : NULL;
		if (achievements != NULL)
			lf_achievements_unlock(achievements, reward->id);
		return TRUE;
	}
	default:
		return FALSE;
	}
}

/* the emissary's count of the quest's region; its bonus once a day */
static gboolean
count_emissary(
	LfWorldQuests *self,
	LfWorldQuest  *quest,
	LfRandom      *random
){
	g_autofree gchar *line = NULL;
	LfPlayer *player;
	Emissary *emissary;
	guint needed;

	needed = lf_world_quests_get_emissary_count(self);
	emissary = find_emissary(self, lf_world_quest_get_spot(quest)->region, TRUE);
	emissary->count++;
	if (needed == 0 || emissary->paid || emissary->count < needed)
		return FALSE;
	emissary->paid = TRUE;
	player = player_of(self);
	if (player != NULL)
		lf_entity_set_gold(LF_ENTITY(player), lf_entity_get_gold(LF_ENTITY(player)) +
		                   MAX(0, config_int(self, "worldquests-emissary-gold", 500)));
	g_free(give_gear(self, EMISSARY_TIER, random));
	line = g_strdup_printf("Emissary of %s: %u world quests today. A bonus is yours.",
	                       lf_world_quest_get_region_name(quest), emissary->count);
	post(self, line);
	return TRUE;
}

gboolean
lf_world_quests_complete(
	LfWorldQuests  *self,
	guint64         uid,
	GError        **error
){
	g_autoptr(LfHookEvent) event = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autofree gchar *rewards = NULL;
	g_autofree gchar *line = NULL;
	LfWorldQuestObjective *objective;
	LfQuestGuidance *guidance;
	LfWorldQuest *quest;
	gboolean bonus;
	GString *paid;
	guint i;

	g_return_val_if_fail(LF_IS_WORLD_QUESTS(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	quest = lf_world_quests_find(self, uid);
	if (quest == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no world quest %" G_GUINT64_FORMAT, uid);
		return FALSE;
	}
	if (lf_world_quest_get_state(quest) != LF_WORLD_QUEST_STATE_ACTIVE) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s is not under way", lf_world_quest_get_title(quest));
		return FALSE;
	}
	g_object_ref(quest);
	objective = lf_world_quest_get_objective(quest);
	lf_world_quest_set_state(quest, LF_WORLD_QUEST_STATE_COMPLETED);
	if (self->session != NULL)
		lf_world_quest_objective_dematerialize(objective, self->session);
	guidance = guidance_of(self);
	if (guidance != NULL)
		lf_quest_guidance_set_tracked(guidance, uid, FALSE);

	/* --- the rewards, drawn from the quest's own stream --- */
	random = lf_random_new(mix(self->seed ^ uid));
	paid = g_string_new(NULL);
	for (i = 0; i < lf_world_quest_get_rewards(quest)->len; i++) {
		const LfWorldQuestReward *reward;

		reward = (const LfWorldQuestReward *)g_ptr_array_index(lf_world_quest_get_rewards(quest), i);
		if (pay(self, quest, reward, random)) {
			LfWorldQuestReward plain;
			g_autofree gchar *text = NULL;

			plain = *reward;
			plain.chance = 1000;
			text = lf_world_quest_reward_describe(&plain);
			if (paid->len > 0)
				g_string_append(paid, ", ");
			g_string_append(paid, text);
		}
	}
	rewards = g_string_free(paid, FALSE);
	self->completed++;
	bonus = count_emissary(self, quest, random);

	if (self->hooks != NULL) {
		event = quest_event(LF_HOOK_WORLD_QUEST_COMPLETED, quest);
		lf_hook_event_set_string(event, "rewards", rewards);
		lf_hook_event_set_boolean(event, "emissary", bonus);
		lf_hook_event_set_int(event, "completed", self->completed);
		lf_hook_bus_emit(self->hooks, event);
	}
	g_signal_emit(self, signals[SIGNAL_COMPLETED], 0, quest);
	source_changed(self);
	line = g_strdup_printf("World quest complete: %s%s%s", lf_world_quest_get_title(quest),
	                       rewards[0] != '\0' ? ". " : "", rewards);
	post(self, line);
	g_object_unref(quest);
	return TRUE;
}

/* =========================================================================
 * The emissary, the totals
 * ========================================================================= */

guint
lf_world_quests_get_emissary_count(LfWorldQuests *self)
{
	g_return_val_if_fail(LF_IS_WORLD_QUESTS(self), 0);
	return (guint)MAX(0, config_int(self, "worldquests-emissary-count", 3));
}

guint
lf_world_quests_get_emissary_progress(
	LfWorldQuests *self,
	gint           region
){
	Emissary *emissary;

	g_return_val_if_fail(LF_IS_WORLD_QUESTS(self), 0);
	emissary = find_emissary(self, region, FALSE);
	return emissary != NULL ? emissary->count : 0;
}

gboolean
lf_world_quests_is_emissary_paid(
	LfWorldQuests *self,
	gint           region
){
	Emissary *emissary;

	g_return_val_if_fail(LF_IS_WORLD_QUESTS(self), FALSE);
	emissary = find_emissary(self, region, FALSE);
	return emissary != NULL && emissary->paid;
}

guint64
lf_world_quests_get_emissary_day(LfWorldQuests *self)
{
	g_return_val_if_fail(LF_IS_WORLD_QUESTS(self), 0);
	return self->day;
}

guint
lf_world_quests_get_completed_total(LfWorldQuests *self)
{
	g_return_val_if_fail(LF_IS_WORLD_QUESTS(self), 0);
	return self->completed;
}

gchar **
lf_world_quests_get_mounts(LfWorldQuests *self)
{
	GStrvBuilder *builder;
	guint i;

	g_return_val_if_fail(LF_IS_WORLD_QUESTS(self), NULL);

	builder = g_strv_builder_new();
	for (i = 0; i < self->mounts->len; i++)
		g_strv_builder_add(builder, (const gchar *)g_ptr_array_index(self->mounts, i));
	/* g_strv_builder_end() + unref, not g_strv_builder_unref_to_strv()
	 * (GLib 2.82): the AppImage builds against GLib 2.80 (tooling lane) */
	{
		gchar **strv = g_strv_builder_end(builder);

		g_strv_builder_unref(builder);
		return strv;
	}
}

gchar **
lf_world_quests_get_pending_mounts(LfWorldQuests *self)
{
	GStrvBuilder *builder;
	guint i;

	g_return_val_if_fail(LF_IS_WORLD_QUESTS(self), NULL);

	builder = g_strv_builder_new();
	for (i = 0; i < self->mounts_pending->len; i++)
		g_strv_builder_add(builder, (const gchar *)g_ptr_array_index(self->mounts_pending, i));
	/* g_strv_builder_end() + unref, not g_strv_builder_unref_to_strv()
	 * (GLib 2.82): the AppImage builds against GLib 2.80 (tooling lane) */
	{
		gchar **strv = g_strv_builder_end(builder);

		g_strv_builder_unref(builder);
		return strv;
	}
}

/*
 * lf_world_quests_grant_mounts:
 * Every earned mount still pending becomes a rare horse in the player's
 * stable (lf_steed_new_rare(), owned through lf_steeds_add()).  A refusal
 * (steeds off, every stall taken) leaves the id pending: the next update
 * tries again, so no mount is ever lost.
 */
guint
lf_world_quests_grant_mounts(LfWorldQuests *self)
{
	LfSteeds *steeds;
	guint granted;

	g_return_val_if_fail(LF_IS_WORLD_QUESTS(self), 0);

	steeds = self->session != NULL ? lf_steeds_get_for_session(self->session) : NULL;
	if (steeds == NULL || !lf_steeds_is_enabled(steeds))
		return 0;
	granted = 0;
	while (self->mounts_pending->len > 0) {
		g_autoptr(GError) error = NULL;
		g_autoptr(LfSteed) horse = NULL;
		g_autofree gchar *line = NULL;
		const gchar *id;

		id = (const gchar *)g_ptr_array_index(self->mounts_pending, 0);
		horse = lf_steed_new_rare(id);
		if (horse == NULL || lf_steeds_add(steeds, horse, &error) == 0) {
			g_message("world quests: the mount %s waits: %s", id, error != NULL ? error->message : "bad id");
			break;
		}
		line = g_strdup_printf("%s is yours: a rare mount waits among your steeds.", horse->name);
		lf_session_post_message(self->session, line);
		g_ptr_array_remove_index(self->mounts_pending, 0);
		granted++;
	}
	if (granted > 0)
		source_changed(self);
	return granted;
}

gchar **
lf_world_quests_get_materials(LfWorldQuests *self)
{
	g_autoptr(GList) keys = NULL;
	GStrvBuilder *builder;
	GList *l;

	g_return_val_if_fail(LF_IS_WORLD_QUESTS(self), NULL);

	builder = g_strv_builder_new();
	keys = g_list_sort(g_hash_table_get_keys(self->materials), (GCompareFunc)strcmp);
	for (l = keys; l != NULL; l = l->next) {
		g_autofree gchar *pair = NULL;

		pair = g_strdup_printf("%s=%d", (const gchar *)l->data,
		                       GPOINTER_TO_INT(g_hash_table_lookup(self->materials, l->data)));
		g_strv_builder_add(builder, pair);
	}
	/* g_strv_builder_end() + unref, not g_strv_builder_unref_to_strv()
	 * (GLib 2.82): the AppImage builds against GLib 2.80 (tooling lane) */
	{
		gchar **strv = g_strv_builder_end(builder);

		g_strv_builder_unref(builder);
		return strv;
	}
}

/* =========================================================================
 * The quest log's objective source
 * ========================================================================= */

static gboolean
source_owns(
	LfQuestObjectiveSource *source,
	guint64                 uid
){
	LfWorldQuest *quest;

	quest = lf_world_quests_find(LF_WORLD_QUESTS(source), uid);
	return quest != NULL && lf_world_quest_get_state(quest) == LF_WORLD_QUEST_STATE_ACTIVE;
}

static guint64 *
source_list_uids(
	LfQuestObjectiveSource *source,
	guint                  *n_uids
){
	g_autoptr(GPtrArray) active = NULL;
	guint64 *uids;
	guint i;

	active = lf_world_quests_get_active(LF_WORLD_QUESTS(source));
	uids = g_new0(guint64, MAX(active->len, 1u));
	for (i = 0; i < active->len; i++)
		uids[i] = lf_world_quest_get_uid((LfWorldQuest *)g_ptr_array_index(active, i));
	*n_uids = active->len;
	return uids;
}

/* the objective as the guidance reads it: an exterior site at the spot */
static LfQuestObjective *
make_objective(LfWorldQuest *quest)
{
	const LfWorldQuestSpot *spot;
	LfWorldQuestObjective *objective;
	LfQuestObjective *o;

	spot = lf_world_quest_get_spot(quest);
	objective = lf_world_quest_get_objective(quest);
	o = g_new0(LfQuestObjective, 1);
	o->uid = lf_world_quest_get_uid(quest);
	o->quest = g_strdup(lf_world_quest_get_template(quest)->id);
	switch (lf_world_quest_get_template(quest)->kind) {
	case LF_WORLD_QUEST_KIND_KILL:
	case LF_WORLD_QUEST_KIND_CLEAR_CAMP:
	case LF_WORLD_QUEST_KIND_DEFEND:
		o->kind = LF_QUEST_OBJECTIVE_DEFEAT;
		break;
	case LF_WORLD_QUEST_KIND_GATHER:
		o->kind = LF_QUEST_OBJECTIVE_GET_ITEM;
		break;
	case LF_WORLD_QUEST_KIND_DELIVER:
		o->kind = LF_QUEST_OBJECTIVE_DELIVER;
		break;
	case LF_WORLD_QUEST_KIND_RESCUE:
	case LF_WORLD_QUEST_KIND_ESCORT:
	default:
		o->kind = LF_QUEST_OBJECTIVE_TALK_TO;
		break;
	}
	o->task = g_strdup(lf_enum_to_nick(LF_TYPE_WORLD_QUEST_KIND, (gint)lf_world_quest_get_template(quest)->kind));
	o->resource = NULL;
	o->target_name = g_strdup(lf_world_quest_objective_get_target_name(objective));
	o->text = lf_world_quest_objective_describe(objective);
	lf_quest_binding_init(&o->site, NULL);
	o->site.site_kind = LF_QUEST_SITE_EXTERIOR;
	o->site.region = spot->region;
	o->site.location = spot->location;
	o->site.map_x = spot->map_x;
	o->site.map_y = spot->map_y;
	g_free(o->site.name);
	o->site.name = g_strdup(lf_world_quest_get_title(quest));
	g_free(o->site.region_name);
	o->site.region_name = g_strdup(lf_world_quest_get_region_name(quest));
	g_free(o->site.location_name);
	o->site.location_name = g_strdup(lf_world_quest_get_location_name(quest) != NULL
	                                 ? lf_world_quest_get_location_name(quest) : lf_world_quest_get_title(quest));
	o->count = lf_world_quest_objective_get_progress(objective);
	o->total = lf_world_quest_objective_get_total(objective);
	o->carried = FALSE;
	return o;
}

static LfQuestLogItem *
source_get_log_item(
	LfQuestObjectiveSource *source,
	guint64                 uid
){
	g_autofree gchar *rewards = NULL;
	g_autofree gchar *text = NULL;
	LfWorldQuests *self;
	LfWorldQuest *quest;
	LfQuestLogItem *item;
	guint64 now;

	self = LF_WORLD_QUESTS(source);
	quest = lf_world_quests_find(self, uid);
	if (quest == NULL || lf_world_quest_get_state(quest) != LF_WORLD_QUEST_STATE_ACTIVE)
		return NULL;
	now = session_now(self);
	item = g_new0(LfQuestLogItem, 1);
	item->uid = uid;
	item->quest = g_strdup(lf_world_quest_get_template(quest)->id);
	item->title = g_strdup(lf_world_quest_get_title(quest));
	item->zone = g_strdup(LF_WORLD_QUESTS_ZONE);
	item->started = lf_world_quest_get_started(quest);
	item->deadline = (gint)MIN(lf_world_quest_get_time_left(quest, now), (guint64)G_MAXINT);
	text = lf_world_quest_template_format_text(lf_world_quest_get_template(quest));
	rewards = lf_world_quest_describe_rewards(quest);
	item->journal = g_strdup_printf("%s (%s).  Rewards: %s.", text,
	                                lf_world_quest_get_region_name(quest)[0] != '\0'
	                                ? lf_world_quest_get_region_name(quest) : "the wilds", rewards);
	item->objectives = g_ptr_array_new_with_free_func((GDestroyNotify)lf_quest_objective_free);
	g_ptr_array_add(item->objectives, make_objective(quest));
	return item;
}

static gboolean
source_get_target(
	LfQuestObjectiveSource *source,
	guint64                 uid,
	const LfQuestObjective *objective,
	gfloat                 *out_position
){
	LfWorldQuests *self;
	LfWorldQuest *quest;

	(void)objective;
	self = LF_WORLD_QUESTS(source);
	quest = lf_world_quests_find(self, uid);
	if (quest == NULL || self->session == NULL)
		return FALSE;
	return lf_world_quest_objective_get_target(lf_world_quest_get_objective(quest), self->session, out_position);
}

/* the offers of every board (`worldquests.show-offers`) */
static GPtrArray *
source_get_map_marks(LfQuestObjectiveSource *source)
{
	LfWorldQuests *self;
	GPtrArray *marks;
	guint b;
	guint i;

	self = LF_WORLD_QUESTS(source);
	marks = g_ptr_array_new_with_free_func((GDestroyNotify)lf_quest_objective_free);
	if (!lf_world_quests_is_enabled(self) || !config_bool(self, "worldquests-show-offers", TRUE))
		return marks;
	for (b = 0; b < self->boards->len; b++) {
		Board *board;

		board = (Board *)g_ptr_array_index(self->boards, b);
		for (i = 0; i < board->size; i++) {
			LfWorldQuestState state;

			if (board->slots[i] == NULL)
				continue;
			state = lf_world_quest_get_state(board->slots[i]);
			if (state == LF_WORLD_QUEST_STATE_OFFERED || state == LF_WORLD_QUEST_STATE_ACTIVE)
				g_ptr_array_add(marks, make_objective(board->slots[i]));
		}
	}
	return marks;
}

static void
lf_world_quests_source_init(LfQuestObjectiveSourceInterface *iface)
{
	iface->owns = source_owns;
	iface->list_uids = source_list_uids;
	iface->get_log_item = source_get_log_item;
	iface->get_target = source_get_target;
	iface->get_map_marks = source_get_map_marks;
}

/* =========================================================================
 * Persistence
 * ========================================================================= */

static GVariant *
quest_to_variant(LfWorldQuest *quest)
{
	const LfWorldQuestSpot *spot;
	GVariantDict dict;

	spot = lf_world_quest_get_spot(quest);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "uid", "t", lf_world_quest_get_uid(quest));
	g_variant_dict_insert(&dict, "template", "s", lf_world_quest_get_template(quest)->id);
	g_variant_dict_insert(&dict, "state", "s",
	                      lf_enum_to_nick(LF_TYPE_WORLD_QUEST_STATE, (gint)lf_world_quest_get_state(quest)));
	g_variant_dict_insert(&dict, "started", "t", lf_world_quest_get_started(quest));
	g_variant_dict_insert(&dict, "expires", "t", lf_world_quest_get_expires(quest));
	g_variant_dict_insert(&dict, "map", "(ii)", spot->map_x, spot->map_y);
	g_variant_dict_insert(&dict, "anchor", "(dd)", spot->world_x, spot->world_z);
	g_variant_dict_insert(&dict, "location", "i", spot->location);
	g_variant_dict_insert(&dict, "climate", "i", spot->climate);
	g_variant_dict_insert(&dict, "faction", "i", spot->faction);
	g_variant_dict_insert(&dict, "location-name", "s",
	                      lf_world_quest_get_location_name(quest) != NULL ? lf_world_quest_get_location_name(quest) : "");
	g_variant_dict_insert_value(&dict, "objective",
	                            lf_world_quest_objective_save_state(lf_world_quest_get_objective(quest)));
	return g_variant_dict_end(&dict);
}

GVariant *
lf_world_quests_save_state(LfWorldQuests *self)
{
	GVariantBuilder boards;
	GVariantBuilder emissary;
	GVariantBuilder mounts;
	GVariantBuilder mounts_pending;
	GVariantBuilder materials;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	GVariantDict dict;
	guint b;
	guint i;

	g_return_val_if_fail(LF_IS_WORLD_QUESTS(self), NULL);

	g_variant_builder_init(&boards, G_VARIANT_TYPE("av"));
	for (b = 0; b < self->boards->len; b++) {
		GVariantBuilder slots;
		GVariantDict board_dict;
		Board *board;

		board = (Board *)g_ptr_array_index(self->boards, b);
		g_variant_builder_init(&slots, G_VARIANT_TYPE("a(uv)"));
		for (i = 0; i < board->size; i++)
			g_variant_builder_add(&slots, "(uv)", board->generations[i],
			                      board->slots[i] != NULL ? quest_to_variant(board->slots[i])
			                                              : g_variant_new_boolean(FALSE));
		g_variant_dict_init(&board_dict, NULL);
		g_variant_dict_insert(&board_dict, "region", "i", board->region);
		g_variant_dict_insert_value(&board_dict, "slots", g_variant_builder_end(&slots));
		g_variant_builder_add(&boards, "v", g_variant_dict_end(&board_dict));
	}
	g_variant_builder_init(&emissary, G_VARIANT_TYPE("a(iub)"));
	for (i = 0; i < self->emissary->len; i++) {
		const Emissary *e;

		e = &g_array_index(self->emissary, Emissary, i);
		g_variant_builder_add(&emissary, "(iub)", e->region, e->count, e->paid);
	}
	g_variant_builder_init(&mounts, G_VARIANT_TYPE("as"));
	for (i = 0; i < self->mounts->len; i++)
		g_variant_builder_add(&mounts, "s", (const gchar *)g_ptr_array_index(self->mounts, i));
	g_variant_builder_init(&mounts_pending, G_VARIANT_TYPE("as"));
	for (i = 0; i < self->mounts_pending->len; i++)
		g_variant_builder_add(&mounts_pending, "s", (const gchar *)g_ptr_array_index(self->mounts_pending, i));
	g_variant_builder_init(&materials, G_VARIANT_TYPE("a{si}"));
	g_hash_table_iter_init(&iter, self->materials);
	while (g_hash_table_iter_next(&iter, &key, &value))
		g_variant_builder_add(&materials, "{si}", (const gchar *)key, GPOINTER_TO_INT(value));

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "version", "u", STATE_VERSION);
	g_variant_dict_insert(&dict, "seed", "t", self->seed);
	g_variant_dict_insert(&dict, "serial", "t", self->serial);
	g_variant_dict_insert(&dict, "day", "t", self->day);
	g_variant_dict_insert_value(&dict, "boards", g_variant_builder_end(&boards));
	g_variant_dict_insert_value(&dict, "emissary", g_variant_builder_end(&emissary));
	g_variant_dict_insert_value(&dict, "mounts", g_variant_builder_end(&mounts));
	g_variant_dict_insert_value(&dict, "mounts-pending", g_variant_builder_end(&mounts_pending));
	g_variant_dict_insert_value(&dict, "materials", g_variant_builder_end(&materials));
	g_variant_dict_insert(&dict, "completed", "u", self->completed);
	return g_variant_dict_end(&dict);
}

/*
 * quest_from_variant:
 * A saved quest; *out NULL (and TRUE) for one whose template is no longer
 * loaded (its slot rolls again).  FALSE with an error for a malformed
 * one.
 */
static gboolean
quest_from_variant(
	LfWorldQuests  *self,
	GVariant       *state,
	gint            region,
	gint            slot,
	guint           generation,
	LfWorldQuest  **out,
	GError        **error
){
	g_autoptr(LfWorldQuest) quest = NULL;
	g_autoptr(GVariant) objective = NULL;
	LfWorldQuestTemplate *template;
	LfWorldQuestSpot spot;
	GVariantDict dict;
	const gchar *id;
	const gchar *state_nick;
	const gchar *location_name;
	guint64 uid;
	guint64 started;
	guint64 expires;
	gint state_value;
	gboolean ok;

	*out = NULL;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT))
		return TRUE;   /* an empty slot */
	g_variant_dict_init(&dict, state);
	memset(&spot, 0, sizeof(spot));
	spot.region = region;
	spot.slot = slot;
	spot.generation = generation;
	ok = g_variant_dict_lookup(&dict, "uid", "t", &uid) && g_variant_dict_lookup(&dict, "template", "&s", &id) &&
	     g_variant_dict_lookup(&dict, "state", "&s", &state_nick) &&
	     g_variant_dict_lookup(&dict, "started", "t", &started) &&
	     g_variant_dict_lookup(&dict, "expires", "t", &expires) &&
	     g_variant_dict_lookup(&dict, "map", "(ii)", &spot.map_x, &spot.map_y) &&
	     g_variant_dict_lookup(&dict, "anchor", "(dd)", &spot.world_x, &spot.world_z) &&
	     g_variant_dict_lookup(&dict, "location", "i", &spot.location) &&
	     g_variant_dict_lookup(&dict, "climate", "i", &spot.climate) &&
	     g_variant_dict_lookup(&dict, "faction", "i", &spot.faction) &&
	     g_variant_dict_lookup(&dict, "location-name", "&s", &location_name) &&
	     lf_enum_from_nick(LF_TYPE_WORLD_QUEST_STATE, state_nick, &state_value) &&
	     uid >= LF_QUEST_OBJECTIVE_SOURCE_UID_BASE;
	objective = ok ? g_variant_dict_lookup_value(&dict, "objective", G_VARIANT_TYPE_VARDICT) : NULL;
	if (!ok || objective == NULL) {
		g_variant_dict_clear(&dict);
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "world quests: a quest of region %d slot %d is malformed",
		            region, slot);
		return FALSE;
	}
	template = lf_world_quests_find_template(self, id);
	if (template == NULL) {
		g_message("world quests: template \"%s\" is gone; region %d slot %d rolls again", id, region, slot);
		g_variant_dict_clear(&dict);
		return TRUE;
	}
	quest = lf_world_quest_new(uid, template, &spot, region_name(self, region),
	                           location_name[0] != '\0' ? location_name : NULL, started, expires);
	g_variant_dict_clear(&dict);
	/* gaps (G10): a rescue held in a dungeon */
	mark_dungeon(self, quest);
	if (!lf_world_quest_objective_restore_state(lf_world_quest_get_objective(quest), objective, error))
		return FALSE;
	lf_world_quest_set_state(quest, (LfWorldQuestState)state_value);
	*out = (LfWorldQuest *)g_steal_pointer(&quest);
	return TRUE;
}

gboolean
lf_world_quests_restore_state(
	LfWorldQuests  *self,
	GVariant       *state,
	GError        **error
){
	g_autoptr(GPtrArray) staged = NULL;
	g_autoptr(GVariant) boards = NULL;
	g_autoptr(GVariant) emissary = NULL;
	g_autoptr(GVariant) mounts = NULL;
	g_autoptr(GVariant) mounts_pending = NULL;
	g_autoptr(GVariant) materials = NULL;
	GVariantDict dict;
	GVariantIter iter;
	guint64 seed;
	guint64 serial;
	guint64 day;
	guint32 version;
	guint32 completed;
	gboolean ok;
	gsize b;

	g_return_val_if_fail(LF_IS_WORLD_QUESTS(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "world quests: expected a{sv}, got %s",
		            g_variant_get_type_string(state));
		return FALSE;
	}
	g_variant_dict_init(&dict, state);
	ok = g_variant_dict_lookup(&dict, "version", "u", &version) && version == STATE_VERSION &&
	     g_variant_dict_lookup(&dict, "seed", "t", &seed) && g_variant_dict_lookup(&dict, "serial", "t", &serial) &&
	     g_variant_dict_lookup(&dict, "day", "t", &day) && g_variant_dict_lookup(&dict, "completed", "u", &completed);
	boards = g_variant_dict_lookup_value(&dict, "boards", G_VARIANT_TYPE("av"));
	emissary = g_variant_dict_lookup_value(&dict, "emissary", G_VARIANT_TYPE("a(iub)"));
	mounts = g_variant_dict_lookup_value(&dict, "mounts", G_VARIANT_TYPE("as"));
	mounts_pending = g_variant_dict_lookup_value(&dict, "mounts-pending", G_VARIANT_TYPE("as"));
	materials = g_variant_dict_lookup_value(&dict, "materials", G_VARIANT_TYPE("a{si}"));
	g_variant_dict_clear(&dict);
	if (!ok || boards == NULL || emissary == NULL || mounts == NULL || mounts_pending == NULL ||
	    materials == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "world quests: the section is incomplete");
		return FALSE;
	}

	/* --- stage every board before touching the live ones --- */
	staged = g_ptr_array_new_with_free_func(board_free);
	for (b = 0; b < g_variant_n_children(boards); b++) {
		g_autoptr(GVariant) boxed = NULL;
		g_autoptr(GVariant) board_state = NULL;
		g_autoptr(GVariant) slots = NULL;
		GVariantDict board_dict;
		Board *board;
		gint region;
		gsize i;

		boxed = g_variant_get_child_value(boards, b);
		board_state = g_variant_get_variant(boxed);
		if (!g_variant_is_of_type(board_state, G_VARIANT_TYPE_VARDICT)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "world quests: board %" G_GSIZE_FORMAT " is malformed",
			            b);
			return FALSE;
		}
		g_variant_dict_init(&board_dict, board_state);
		ok = g_variant_dict_lookup(&board_dict, "region", "i", &region);
		slots = g_variant_dict_lookup_value(&board_dict, "slots", G_VARIANT_TYPE("a(uv)"));
		g_variant_dict_clear(&board_dict);
		if (!ok || slots == NULL || g_variant_n_children(slots) > BOARD_MAX || region < 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "world quests: board %" G_GSIZE_FORMAT " is malformed",
			            b);
			return FALSE;
		}
		board = g_new0(Board, 1);
		board->region = region;
		board->size = (guint)g_variant_n_children(slots);
		g_ptr_array_add(staged, board);
		for (i = 0; i < board->size; i++) {
			g_autoptr(GVariant) quest_state = NULL;
			LfWorldQuest *quest;
			guint32 generation;

			g_variant_get_child(slots, i, "(uv)", &generation, &quest_state);
			board->generations[i] = generation;
			if (!quest_from_variant(self, quest_state, region, (gint)i, generation, &quest, error))
				return FALSE;
			board->slots[i] = quest;
		}
	}

	/* --- apply --- */
	g_ptr_array_set_size(self->boards, 0);
	for (b = 0; b < staged->len; b++) {
		Board *board;
		guint i;

		board = (Board *)g_ptr_array_index(staged, b);
		for (i = 0; i < board->size; i++)
			if (board->slots[i] != NULL)
				g_signal_connect_object(lf_world_quest_get_objective(board->slots[i]), "progressed",
				                        G_CALLBACK(on_progressed), self, (GConnectFlags)0);
		g_ptr_array_add(self->boards, board);
	}
	g_ptr_array_set_free_func(staged, NULL);
	g_ptr_array_sort(self->boards, compare_boards);
	self->seed = seed;
	self->serial = serial;
	self->day = day;
	self->completed = completed;
	g_array_set_size(self->pending, 0);
	g_array_set_size(self->emissary, 0);
	g_variant_iter_init(&iter, emissary);
	{
		Emissary e;

		while (g_variant_iter_next(&iter, "(iub)", &e.region, &e.count, &e.paid))
			g_array_append_val(self->emissary, e);
	}
	g_ptr_array_set_size(self->mounts, 0);
	g_variant_iter_init(&iter, mounts);
	{
		gchar *mount;

		while (g_variant_iter_next(&iter, "s", &mount))
			g_ptr_array_add(self->mounts, mount);
	}
	g_ptr_array_set_size(self->mounts_pending, 0);
	g_variant_iter_init(&iter, mounts_pending);
	{
		gchar *mount;

		while (g_variant_iter_next(&iter, "s", &mount))
			g_ptr_array_add(self->mounts_pending, mount);
	}
	g_hash_table_remove_all(self->materials);
	g_variant_iter_init(&iter, materials);
	{
		gchar *name;
		gint32 count;

		while (g_variant_iter_next(&iter, "{si}", &name, &count))
			g_hash_table_insert(self->materials, name, GINT_TO_POINTER(count));
	}
	/* slots whose template is gone roll again now */
	for (b = 0; b < self->boards->len; b++) {
		Board *board;
		guint i;

		board = (Board *)g_ptr_array_index(self->boards, b);
		for (i = 0; i < board->size; i++)
			if (board->slots[i] == NULL)
				place_quest(self, board, i, roll_slot(self, board, i, session_now(self)));
	}
	source_changed(self);
	return TRUE;
}

void
lf_world_quests_reset(LfWorldQuests *self)
{
	g_return_if_fail(LF_IS_WORLD_QUESTS(self));

	g_ptr_array_set_size(self->boards, 0);
	g_array_set_size(self->pending, 0);
	g_array_set_size(self->emissary, 0);
	g_ptr_array_set_size(self->mounts, 0);
	g_ptr_array_set_size(self->mounts_pending, 0);
	g_hash_table_remove_all(self->materials);
	self->serial = 0;
	self->day = 0;
	self->completed = 0;
	source_changed(self);
}

/* =========================================================================
 * Attached to a session
 * ========================================================================= */

/* the region the player stands in, -1 at sea or without maps */
static gint
player_region(LfWorldQuests *self)
{
	LfWorld *world;
	gint x;
	gint y;

	world = lf_session_get_world(self->session);
	if (world == NULL || self->maps == NULL || !lf_world_get_map_pixel(world, &x, &y))
		return -1;
	return lf_maps_file_get_region_for_map_pixel(self->maps, x, y);
}

/*
 * tick:
 * Every session update with the boards on: the player's region gets its
 * board, the clocks run, offered quests near the player are taken up
 * (`worldquests.auto-start`), active quests near the player place their
 * objectives, and placed ones update.
 */
static void
tick(
	LfWorldQuests *self,
	gdouble        delta
){
	g_autoptr(GPtrArray) active = NULL;
	LfWorld *world;
	guint64 now;
	gfloat feet[3];
	gint region;
	guint i;

	world = lf_session_get_world(self->session);
	if (world == NULL)
		return;
	now = session_now(self);
	region = player_region(self);
	if (region >= 0 && find_board(self, region) == NULL)
		lf_world_quests_roll_board(self, region, now);
	lf_world_quests_update(self, now);
	/* gaps (G10): inside a dungeon only the captives held there stand */
	if (lf_world_get_space(world) == LF_SPACE_DUNGEON) {
		/* an offered captive held in this very dungeon is taken up on
		 * entering it: every board is searched, as a dungeon's pixel need
		 * not resolve to a region (the player's region is -1 inside) */
		if (config_bool(self, "worldquests-auto-start", TRUE)) {
			g_autoptr(GArray) held = g_array_new(FALSE, FALSE, sizeof(guint64));
			gint mx;
			gint my;
			gint qx;
			gint qy;
			guint b;
			guint k;

			for (b = 0; lf_world_get_map_pixel(world, &mx, &my) && b < self->boards->len; b++) {
				Board *board = (Board *)g_ptr_array_index(self->boards, b);

				for (k = 0; k < board->size; k++) {
					LfWorldQuest *quest = board->slots[k];

					if (quest != NULL && lf_world_quest_get_state(quest) == LF_WORLD_QUEST_STATE_OFFERED &&
					    lf_wqo_get_dungeon(lf_world_quest_get_objective(quest), &qx, &qy) && qx == mx &&
					    qy == my) {
						guint64 uid = lf_world_quest_get_uid(quest);

						g_array_append_val(held, uid);
					}
				}
			}
			/* started after the walk: starting changes the boards */
			for (k = 0; k < held->len; k++)
				lf_world_quests_start(self, g_array_index(held, guint64, k), NULL);
		}
		active = lf_world_quests_get_active(self);
		for (i = 0; i < active->len; i++) {
			LfWorldQuestObjective *objective;
			gfloat anchor[3];

			objective = lf_world_quest_get_objective((LfWorldQuest *)g_ptr_array_index(active, i));
			if (!lf_wqo_get_dungeon(objective, NULL, NULL))
				continue;
			if (!lf_world_quest_objective_is_materialized(objective)) {
				if (lf_world_quest_objective_anchor_point(objective, self->session, 0.0f, 0.0f, anchor))
					lf_world_quest_objective_materialize(objective, self->session);
				continue;
			}
			lf_world_quest_objective_update(objective, self->session, delta);
		}
		run_pending(self);
		return;
	}
	if (lf_world_get_space(world) != LF_SPACE_EXTERIOR)
		return;
	lf_session_get_player_position(self->session, feet);

	/* --- offers within reach are taken up --- */
	if (region >= 0 && config_bool(self, "worldquests-auto-start", TRUE)) {
		g_autoptr(GPtrArray) board = NULL;

		board = lf_world_quests_get_board(self, region);
		for (i = 0; i < board->len; i++) {
			LfWorldQuest *quest;
			gfloat anchor[3];

			quest = (LfWorldQuest *)g_ptr_array_index(board, i);
			if (lf_world_quest_get_state(quest) == LF_WORLD_QUEST_STATE_OFFERED &&
			    lf_world_quest_objective_anchor_point(lf_world_quest_get_objective(quest), self->session, 0.0f,
			                                          0.0f, anchor) &&
			    sqrtf(lf_wqo_distance2(anchor, feet)) < LF_WORLD_QUEST_MATERIALIZE_RANGE * 0.5f)
				lf_world_quests_start(self, lf_world_quest_get_uid(quest), NULL);
		}
	}

	/* --- active quests near the player stand in the world --- */
	active = lf_world_quests_get_active(self);
	for (i = 0; i < active->len; i++) {
		LfWorldQuestObjective *objective;
		gfloat anchor[3];

		objective = lf_world_quest_get_objective((LfWorldQuest *)g_ptr_array_index(active, i));
		if (!lf_world_quest_objective_is_materialized(objective)) {
			if (lf_world_quest_objective_anchor_point(objective, self->session, 0.0f, 0.0f, anchor) &&
			    sqrtf(lf_wqo_distance2(anchor, feet)) < LF_WORLD_QUEST_MATERIALIZE_RANGE)
				lf_world_quest_objective_materialize(objective, self->session);
			continue;
		}
		lf_world_quest_objective_update(objective, self->session, delta);
	}
	run_pending(self);
}

static gboolean
on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	LfWorldQuests *self;

	self = LF_WORLD_QUESTS(user_data);
	if (self->session == NULL || !lf_world_quests_is_enabled(self))
		return FALSE;
	tick(self, lf_hook_event_get_double(event, "delta", 0.0));
	return FALSE;
}

/* deaths, pick-ups, clicks: every active quest's objective sees them */
static gboolean
on_world_event(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autoptr(GPtrArray) active = NULL;
	LfWorldQuests *self;
	gboolean consumed;
	guint i;

	self = LF_WORLD_QUESTS(user_data);
	if (self->session == NULL || !lf_world_quests_is_enabled(self))
		return FALSE;
	active = lf_world_quests_get_active(self);
	consumed = FALSE;
	for (i = 0; i < active->len && !consumed; i++)
		consumed = lf_world_quest_objective_handle_event(
			lf_world_quest_get_objective((LfWorldQuest *)g_ptr_array_index(active, i)), self->session, event);
	return consumed;
}

/* a new space (or a load): what the objectives placed is looked up again */
static gboolean
on_space_changed(
	LfHookEvent *event,
	gpointer     user_data
){
	LfWorldQuests *self;
	guint b;
	guint i;

	(void)event;
	self = LF_WORLD_QUESTS(user_data);
	for (b = 0; b < self->boards->len; b++) {
		Board *board;

		board = (Board *)g_ptr_array_index(self->boards, b);
		for (i = 0; i < board->size; i++)
			if (board->slots[i] != NULL)
				lf_world_quest_objective_forget_world(lf_world_quest_get_objective(board->slots[i]));
	}
	return FALSE;
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_world_quests_reset(LF_WORLD_QUESTS(user_data));
	return FALSE;
}

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_world_quests_save_state(LF_WORLD_QUESTS(user_data));
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GError) local = NULL;

	(void)error;
	/* a broken section costs the boards (they roll again), never the character */
	if (!lf_world_quests_restore_state(LF_WORLD_QUESTS(user_data), state, &local))
		g_message("world quests: save section skipped: %s", local->message);
	return TRUE;
}

LfWorldQuests *
lf_world_quests_attach(LfSession *session)
{
	LfWorldQuests *self;
	LfQuestGuidance *guidance;
	LfSaveGame *save;
	LfWorld *world;
	LfConfig *config;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_world_quests_get_for_session(session);
	if (self != NULL)
		return self;
	world = lf_session_get_world(session);
	config = lf_session_get_config(session);
	self = lf_world_quests_new(config, world != NULL ? lf_world_get_maps(world) : NULL,
	                           (guint64)lf_session_get_seed(session));
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), WORLD_QUESTS_DATA_KEY, self, g_object_unref);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->hook_ids[HOOK_POST_UPDATE] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_POST_UPDATE,
			LF_WORLD_QUESTS_HOOK_OWNER, on_post_update, self, NULL, 0);
		self->hook_ids[HOOK_ENTITY_DIED] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_ENTITY_DIED,
			LF_WORLD_QUESTS_HOOK_OWNER, on_world_event, self, NULL, 0);
		self->hook_ids[HOOK_PICKED_UP] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_ITEM_PICKED_UP,
			LF_WORLD_QUESTS_HOOK_OWNER, on_world_event, self, NULL, 0);
		/* before the quest world and the default services take the click */
		self->hook_ids[HOOK_NPC_CLICKED] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_NPC_CLICKED,
			LF_WORLD_QUESTS_HOOK_OWNER, on_world_event, self, NULL, -200);
		self->hook_ids[HOOK_SPACE_CHANGED] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_SPACE_CHANGED,
			LF_WORLD_QUESTS_HOOK_OWNER, on_space_changed, self, NULL, 0);
		self->hook_ids[HOOK_LOAD] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_LOAD,
			LF_WORLD_QUESTS_HOOK_OWNER, on_space_changed, self, NULL, 0);
		self->hook_ids[HOOK_NEW_GAME] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_NEW_GAME,
			LF_WORLD_QUESTS_HOOK_OWNER, on_new_game, self, NULL, 0);
	}
	save = lf_session_get_save_game(session);
	if (save != NULL)
		lf_save_game_register_section(save, LF_WORLD_QUESTS_SAVE_SECTION, LF_SAVE_VERSION_WORLD_QUESTS,
		                              section_save, section_load, g_object_ref(self), g_object_unref);
	guidance = lf_quest_guidance_get_for_session(session);
	if (guidance != NULL)
		lf_quest_guidance_add_source(guidance, LF_QUEST_OBJECTIVE_SOURCE(self));
	return self;
}

LfWorldQuests *
lf_world_quests_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfWorldQuests *)g_object_get_data(G_OBJECT(session), WORLD_QUESTS_DATA_KEY);
}
