/*
 * lf-revenants.c - a character's feud ledger: revenants in a session
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M12 unit U12.3.  Daggerfall Online (MIT) keeps a character's
 * revenants per character, in its save and in the browser's storage (a
 * death ends an offline run with nothing saved), returns a due one on an
 * open-world encounter roll, makes a beaten one yield to a kill-or-spare
 * choice, and in its later arc gives it a band and a lair
 * (systems/revenant/, bible/06-Systems/Revenants.md,
 * bible/12-Enhanced-AI/Feud-Arc.md).  The shape is re-derived here (no
 * code copied): the ledger is a save section plus a file of the
 * profile's data directory written at every change and merged on load;
 * the returns are injected into fresh spawns of dungeons and wilderness
 * encounters; flights, taunts and the kneeling run on the post-update
 * tick.  See docs/entity/revenants.org and docs/licenses.org.
 */

#include "librefall.h"
#include "foes/lf-revenant-private.h"
#include "save/lf-save-migrations-private.h"

#include <math.h>
#include <string.h>
#include <yaml-glib.h>

#define REVENANTS_DATA_KEY "lf-revenants"
#define LINK_DATA_KEY      "lf-revenant-link"
#define BAND_DATA_KEY      "lf-revenant-band"
#define FLEE_DATA_KEY      "lf-revenant-flee"
#define CITY_WATCH_ID      (146)
#define FILE_DIRECTORY     "revenants"

/* hook priorities: a return's promotion before LfFoes rolls (-1000); a
 * beaten revenant's last blow after every damage transform */
#define SPAWN_PRIORITY     (-1100)
#define DAMAGE_PRIORITY    (900)

/* a flight's runner looks this far ahead for a wall */
#define FLEE_PROBE         (1.0f)

enum {
	HOOK_SPAWNED,
	HOOK_DAMAGE,
	HOOK_DAMAGE_APPLIED,
	HOOK_DIED,
	HOOK_PLAYER_DIED,
	HOOK_SPACE_CHANGED,
	HOOK_POST_UPDATE,
	HOOK_NEW_GAME,
	HOOK_LOAD,
	N_HOOKS
};

enum {
	SIGNAL_CREATED,
	SIGNAL_RETURNED,
	SIGNAL_TAUNTED,
	SIGNAL_YIELDED,
	SIGNAL_ENDED,
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* what a standing revenant's foe carries (object data LINK_DATA_KEY) */
typedef struct {
	LfRevenant *revenant;     /* owned ref */
	gboolean    taunted;      /* once a return */
	gdouble     yield_clock;  /* seconds kneeling */
	gboolean    asked;        /* the choice is showing or was dismissed near */
	gfloat      kneel[3];     /* where it kneels */
} Link;

/* a foe's flight (object data FLEE_DATA_KEY) */
/* G2: the most points of a flight's path, how often it is planned again,
 * how far ahead of the runner its goal lies */
#define FLIGHT_PATH_POINTS (48u)
#define FLIGHT_REPLAN      (1.0)
#define FLIGHT_GOAL        (12.0f)

typedef struct {
	gboolean rolled;          /* its one roll under the line is spent */
	gboolean running;
	gboolean cornered;        /* caught: it never runs again */
	gdouble  clock;
	/* G2: its way through the space's navigator */
	gfloat   path[FLIGHT_PATH_POINTS * 3];
	guint    path_n;
	guint    path_i;
	gdouble  replan;          /* seconds until the way is planned again */
	gboolean scatter;         /* G9: a band follower whose leader fell: no deed */
} Flight;

/* G2: a spared revenant fighting at the player's side (foes.revenant-companion) */
typedef struct {
	LfBodyActor *actor;
	guint        bot;
	guint        revenant;
} Ally;

static void
ally_free(gpointer data)
{
	Ally *ally;

	ally = (Ally *)data;
	g_clear_object(&ally->actor);
	g_free(ally);
}

struct _LfRevenants {
	GObject      parent_instance;

	LfSession   *session;          /* weak */
	LfHookBus   *hooks;            /* owned, nullable */
	guint        hook_ids[N_HOOKS];

	/* --- the ledger --- */
	gchar       *ledger_id;
	gchar       *character;
	guint        next_id;
	guint        revision;
	GPtrArray   *records;          /* LfRevenant, owned */
	GArray      *forgotten;        /* guint ids */
	gchar       *directory;        /* nullable: no ledger file */

	/* --- transient --- */
	LfRevenant  *standing;         /* the record a stand is spawning, borrowed */
	gboolean     section_loaded;   /* the last load had a section */
	guint        pending_id;       /* a return queued by a spawn, 0 none */
	gfloat       pending_feet[3];
	gboolean     pending_lair;     /* its lair: a spot is looked for */
	gboolean     executing;        /* a kill is running lf_entity_die() */
	GPtrArray   *allies;           /* G2: Ally*, spared ones at the player's side */
};

G_DEFINE_FINAL_TYPE(LfRevenants, lf_revenants, G_TYPE_OBJECT)

static void drop_allies(LfRevenants *self, gboolean all);

static void
link_free(gpointer data)
{
	Link *link;

	link = (Link *)data;
	g_clear_pointer(&link->revenant, lf_revenant_unref);
	g_free(link);
}

static void
lf_revenants_dispose(GObject *object)
{
	LfRevenants *self;
	guint i;

	self = LF_REVENANTS(object);
	if (self->hooks != NULL)
		for (i = 0; i < N_HOOKS; i++)
			if (self->hook_ids[i] != 0)
				lf_hook_bus_disconnect(self->hooks, self->hook_ids[i]);
	memset(self->hook_ids, 0, sizeof(self->hook_ids));
	g_clear_object(&self->hooks);
	if (self->allies != NULL)
		drop_allies(self, TRUE);
	if (self->session != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
	self->session = NULL;
	G_OBJECT_CLASS(lf_revenants_parent_class)->dispose(object);
}

static void
lf_revenants_finalize(GObject *object)
{
	LfRevenants *self;

	self = LF_REVENANTS(object);
	g_free(self->ledger_id);
	g_free(self->character);
	g_free(self->directory);
	g_ptr_array_unref(self->records);
	g_array_unref(self->forgotten);
	g_clear_pointer(&self->allies, g_ptr_array_unref);
	G_OBJECT_CLASS(lf_revenants_parent_class)->finalize(object);
}

static void
lf_revenants_class_init(LfRevenantsClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_revenants_dispose;
	object_class->finalize = lf_revenants_finalize;

	signals[SIGNAL_CREATED] = g_signal_new("created", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL,
	                                       NULL, NULL, G_TYPE_NONE, 2, LF_TYPE_REVENANT, G_TYPE_BOOLEAN);
	signals[SIGNAL_RETURNED] = g_signal_new("returned", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL,
	                                        NULL, NULL, G_TYPE_NONE, 2, LF_TYPE_REVENANT, LF_TYPE_ENEMY);
	signals[SIGNAL_TAUNTED] = g_signal_new("taunted", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL,
	                                       NULL, NULL, G_TYPE_NONE, 3, LF_TYPE_REVENANT, LF_TYPE_ENEMY,
	                                       G_TYPE_STRING);
	signals[SIGNAL_YIELDED] = g_signal_new("yielded", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL,
	                                       NULL, NULL, G_TYPE_NONE, 2, LF_TYPE_REVENANT, LF_TYPE_ENEMY);
	signals[SIGNAL_ENDED] = g_signal_new("ended", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL,
	                                     NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_REVENANT);
	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL,
	                                       NULL, NULL, G_TYPE_NONE, 0);
}

/* a fresh ledger id: 16 hex digits, not from the game's dice */
static gchar *
new_ledger_id(void)
{
	return g_strdup_printf("%08x%08x", g_random_int(), g_random_int());
}

static void
lf_revenants_init(LfRevenants *self)
{
	self->ledger_id = new_ledger_id();
	self->character = g_strdup("");
	self->next_id = 1;
	self->records = g_ptr_array_new_with_free_func((GDestroyNotify)lf_revenant_unref);
	self->allies = g_ptr_array_new_with_free_func(ally_free);
	self->forgotten = g_array_new(FALSE, FALSE, sizeof(guint));
}

/* =========================================================================
 * Options and helpers
 * ========================================================================= */

static LfConfig *
config_of(LfRevenants *self)
{
	return self->session != NULL ? lf_session_get_config(self->session) : NULL;
}

static gboolean
option_bool(
	LfRevenants *self,
	const gchar *key,
	gboolean     fallback
){
	gboolean value;

	value = fallback;
	if (config_of(self) != NULL)
		g_object_get(config_of(self), key, &value, NULL);
	return value;
}

static gint
option_int(
	LfRevenants *self,
	const gchar *key,
	gint         fallback
){
	gint value;

	value = fallback;
	if (config_of(self) != NULL)
		g_object_get(config_of(self), key, &value, NULL);
	return value;
}

static LfEntityManager *
entities_of(LfRevenants *self)
{
	return self->session != NULL ? lf_session_get_entities(self->session) : NULL;
}

static LfEntity *
player_of(LfRevenants *self)
{
	LfPlayer *player;

	player = self->session != NULL ? lf_session_get_player(self->session) : NULL;
	return player != NULL ? LF_ENTITY(player) : NULL;
}

static gboolean
is_loading(LfRevenants *self)
{
	LfSaveGame *save;

	save = self->session != NULL ? lf_session_get_save_game(self->session) : NULL;
	return save != NULL && lf_save_game_is_loading(save);
}

/* the game clock, seconds */
static guint64
now_of(LfRevenants *self)
{
	LfWorldTime *time;

	time = self->session != NULL ? lf_session_get_world_time(self->session) : NULL;
	return time != NULL ? lf_world_time_to_seconds(time) : 0;
}

/* the player's first name, for the lines ("" unknown) */
static gchar *
player_first_name(LfRevenants *self)
{
	LfEntity *player;
	const gchar *name;
	const gchar *space;

	player = player_of(self);
	name = player != NULL ? lf_entity_get_name(player) : NULL;
	if (name == NULL || name[0] == '\0')
		return g_strdup("");
	space = strchr(name, ' ');
	return space != NULL ? g_strndup(name, (gsize)(space - name)) : g_strdup(name);
}

static gfloat
distance_between(
	LfEntity *a,
	LfEntity *b
){
	gfloat pa[3];
	gfloat pb[3];
	gfloat dx;
	gfloat dy;
	gfloat dz;

	lf_entity_get_position(a, pa);
	lf_entity_get_position(b, pb);
	dx = pa[0] - pb[0];
	dy = pa[1] - pb[1];
	dz = pa[2] - pb[2];
	return sqrtf(dx * dx + dy * dy + dz * dz);
}

/* the active space's key, or NULL */
static gchar *
space_key_of(LfRevenants *self)
{
	LfWorld *world;

	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	if (world == NULL || lf_world_get_space(world) == LF_SPACE_NONE)
		return NULL;
	return lf_world_get_space_key(world);
}

/* is the player in @revenant's lair now? */
static gboolean
in_lair(
	LfRevenants *self,
	LfRevenant  *revenant
){
	LfWorld *world;
	gint x;
	gint y;

	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	if (world == NULL || revenant->lair_name == NULL || lf_world_get_space(world) != LF_SPACE_DUNGEON ||
	    !lf_world_get_map_pixel(world, &x, &y))
		return FALSE;
	return x == revenant->lair_x && y == revenant->lair_y;
}

/* =========================================================================
 * Links: the foe a revenant stands as
 * ========================================================================= */

static Link *
link_of(LfEnemy *enemy)
{
	return (Link *)g_object_get_data(G_OBJECT(enemy), LINK_DATA_KEY);
}

static void
link_enemy(
	LfRevenants *self,
	LfRevenant  *revenant,
	LfEnemy     *enemy
){
	g_autofree gchar *key = NULL;
	Link *link;

	link = g_new0(Link, 1);
	link->revenant = lf_revenant_ref(revenant);
	g_object_set_data_full(G_OBJECT(enemy), LINK_DATA_KEY, link, link_free);
	key = space_key_of(self);
	revenant->load_id = lf_entity_get_load_id(LF_ENTITY(enemy));
	g_free(revenant->space_key);
	revenant->space_key = g_steal_pointer(&key);
}

static void
unlink_enemy(
	LfRevenant *revenant,
	LfEnemy    *enemy
){
	if (enemy != NULL)
		g_object_set_data(G_OBJECT(enemy), LINK_DATA_KEY, NULL);
	revenant->load_id = 0;
	g_clear_pointer(&revenant->space_key, g_free);
}

/* the foe @revenant stands as in the active space, or NULL */
static LfEnemy *
standing_enemy(
	LfRevenants *self,
	LfRevenant  *revenant
){
	LfEntityManager *entities;
	LfEntity *entity;

	entities = entities_of(self);
	if (entities == NULL || revenant->load_id == 0)
		return NULL;
	entity = lf_entity_manager_find(entities, revenant->load_id);
	if (entity == NULL || !LF_IS_ENEMY(entity) || lf_entity_is_dead(entity))
		return NULL;
	return link_of(LF_ENEMY(entity)) != NULL && link_of(LF_ENEMY(entity))->revenant == revenant
	       ? LF_ENEMY(entity) : NULL;
}

LfRevenant *
lf_revenants_find_for_enemy(LfEnemy *enemy)
{
	Link *link;

	g_return_val_if_fail(LF_IS_ENEMY(enemy), NULL);

	link = link_of(enemy);
	return link != NULL ? link->revenant : NULL;
}

guint
lf_revenants_get_band_leader(LfEnemy *enemy)
{
	g_return_val_if_fail(LF_IS_ENEMY(enemy), 0);

	return GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(enemy), BAND_DATA_KEY));
}

void
lf_revenants_get_badge_color(gfloat *rgb)
{
	g_return_if_fail(rgb != NULL);

	/* a blood red, apart from the elites' gold and the powers' colours */
	rgb[0] = 0.92f;
	rgb[1] = 0.22f;
	rgb[2] = 0.22f;
}

static const gchar *const grade_numerals[] = { "", "I", "II", "III", "IV", "V" };

gchar *
lf_revenants_describe(LfEnemy *enemy)
{
	g_autofree gchar *foe = NULL;
	LfRevenant *revenant;

	g_return_val_if_fail(LF_IS_ENEMY(enemy), NULL);

	foe = lf_foes_describe(enemy);
	revenant = lf_revenants_find_for_enemy(enemy);
	if (revenant == NULL)
		return g_steal_pointer(&foe);
	if (revenant->state == LF_REVENANT_STATE_YIELDED)
		return g_strdup_printf("Revenant %s: beaten, yielding", grade_numerals[CLAMP(revenant->grade, 1, 5)]);
	return g_strdup_printf("Revenant %s: %s", grade_numerals[CLAMP(revenant->grade, 1, 5)],
	                       foe != NULL ? foe : lf_enemy_get_kind_name(enemy));
}

/* =========================================================================
 * The ledger
 * ========================================================================= */

LfRevenant *
lf_revenants_get(
	LfRevenants *self,
	guint        id
){
	guint i;

	g_return_val_if_fail(LF_IS_REVENANTS(self), NULL);

	for (i = 0; i < self->records->len; i++) {
		LfRevenant *revenant;

		revenant = (LfRevenant *)g_ptr_array_index(self->records, i);
		if (revenant->id == id)
			return revenant;
	}
	return NULL;
}

guint
lf_revenants_get_count(
	LfRevenants *self,
	gboolean     living
){
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_REVENANTS(self), 0);

	if (!living)
		return self->records->len;
	count = 0;
	for (i = 0; i < self->records->len; i++)
		if (lf_revenant_is_living((LfRevenant *)g_ptr_array_index(self->records, i)))
			count++;
	return count;
}

/* the living first, highest grade first, then the oldest; the ended by
 * id, newest first */
static gint
compare_records(
	gconstpointer a,
	gconstpointer b
){
	const LfRevenant *ra;
	const LfRevenant *rb;
	gboolean la;
	gboolean lb;

	ra = *(LfRevenant *const *)a;
	rb = *(LfRevenant *const *)b;
	la = ra->state != LF_REVENANT_STATE_ENDED;
	lb = rb->state != LF_REVENANT_STATE_ENDED;
	if (la != lb)
		return la ? -1 : 1;
	if (la && ra->grade != rb->grade)
		return rb->grade - ra->grade;
	if (la)
		return ra->born < rb->born ? -1 : (ra->born > rb->born ? 1 : (gint)ra->id - (gint)rb->id);
	return (gint)rb->id - (gint)ra->id;
}

GPtrArray *
lf_revenants_list(LfRevenants *self)
{
	GPtrArray *list;
	guint i;

	g_return_val_if_fail(LF_IS_REVENANTS(self), NULL);

	list = g_ptr_array_new_with_free_func((GDestroyNotify)lf_revenant_unref);
	for (i = 0; i < self->records->len; i++)
		g_ptr_array_add(list, lf_revenant_ref((LfRevenant *)g_ptr_array_index(self->records, i)));
	g_ptr_array_sort(list, compare_records);
	return list;
}

const gchar *
lf_revenants_get_ledger_id(LfRevenants *self)
{
	g_return_val_if_fail(LF_IS_REVENANTS(self), NULL);
	return self->ledger_id;
}

const gchar *
lf_revenants_get_character(LfRevenants *self)
{
	g_return_val_if_fail(LF_IS_REVENANTS(self), NULL);
	return self->character;
}

gboolean
lf_revenants_is_enabled(LfRevenants *self)
{
	g_return_val_if_fail(LF_IS_REVENANTS(self), FALSE);
	return option_bool(self, "foes-revenants", FALSE);
}

static gboolean
is_forgotten(
	GArray *forgotten,
	guint   id
){
	guint i;

	for (i = 0; i < forgotten->len; i++)
		if (g_array_index(forgotten, guint, i) == id)
			return TRUE;
	return FALSE;
}

static void
add_forgotten(
	GArray *forgotten,
	guint   id
){
	if (is_forgotten(forgotten, id))
		return;
	g_array_append_val(forgotten, id);
	/* the oldest drop first */
	while (forgotten->len > LF_REVENANTS_FORGOTTEN_MAX)
		g_array_remove_index(forgotten, 0);
}

/* bounds the ended feuds: the newest LF_REVENANTS_ENDED_MAX are kept */
static void
prune_ended(
	GPtrArray *records,
	GArray    *forgotten
){
	guint ended;
	guint i;

	ended = 0;
	for (i = 0; i < records->len; i++)
		if (((LfRevenant *)g_ptr_array_index(records, i))->state == LF_REVENANT_STATE_ENDED)
			ended++;
	while (ended > LF_REVENANTS_ENDED_MAX) {
		guint oldest;
		guint oldest_id;

		oldest = G_MAXUINT;
		oldest_id = G_MAXUINT;
		for (i = 0; i < records->len; i++) {
			LfRevenant *revenant;

			revenant = (LfRevenant *)g_ptr_array_index(records, i);
			if (revenant->state == LF_REVENANT_STATE_ENDED && revenant->id < oldest_id) {
				oldest = i;
				oldest_id = revenant->id;
			}
		}
		add_forgotten(forgotten, oldest_id);
		g_ptr_array_remove_index(records, oldest);
		ended--;
	}
}

/* the map pin of @revenant's lair: pinned while it lives, gone after */
static void
sync_pin(
	LfRevenants *self,
	LfRevenant  *revenant
){
	LfMapPins *pins;
	guint id;

	pins = self->session != NULL ? lf_map_pins_get_for_session(self->session) : NULL;
	if (pins == NULL || revenant->lair_name == NULL)
		return;
	id = lf_map_pins_find_location(pins, revenant->lair_x, revenant->lair_y);
	if (lf_revenant_is_living(revenant) && id == 0) {
		g_autoptr(GError) error = NULL;
		g_autofree gchar *name = NULL;

		name = g_strdup_printf("%s%s", LF_REVENANTS_LAIR_PIN_PREFIX, revenant->lair_name);
		if (g_utf8_strlen(name, -1) > LF_MAP_PIN_NAME_MAX) {
			gchar *cut;

			cut = g_utf8_substring(name, 0, LF_MAP_PIN_NAME_MAX);
			g_free(name);
			name = cut;
		}
		if (lf_map_pins_add(pins, name, revenant->lair_x, revenant->lair_y, NULL, NULL, &error) == 0)
			g_message("revenants: the lair of %s is not pinned: %s", revenant->name, error->message);
	} else if (!lf_revenant_is_living(revenant) && id != 0) {
		g_autoptr(LfMapPin) pin = NULL;

		/* only our own pin: the player's pin on that place stays */
		pin = lf_map_pins_get(pins, id);
		if (pin != NULL && g_str_has_prefix(pin->name, LF_REVENANTS_LAIR_PIN_PREFIX))
			lf_map_pins_remove(pins, id);
	}
}

/* a record changed: its revision, the file, the signal */
static void
touch(
	LfRevenants *self,
	LfRevenant  *revenant
){
	g_autoptr(GError) error = NULL;

	self->revision++;
	if (revenant != NULL)
		revenant->revision = self->revision;
	if (!is_loading(self) && !lf_revenants_write_file(self, &error))
		g_warning("revenants: the ledger file was not written: %s", error->message);
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

void
lf_revenants_touch(
	LfRevenants *self,
	LfRevenant  *revenant
){
	g_return_if_fail(LF_IS_REVENANTS(self));
	touch(self, revenant);
}

static void scatter_band(LfRevenants *self, guint id);

/* emits one of the three feud hooks for @revenant */
static void
emit_hook(
	LfRevenants *self,
	LfHookPoint  point,
	LfRevenant  *revenant,
	LfEnemy     *enemy,
	gboolean     first,
	const gchar *informant
){
	g_autoptr(LfHookEvent) event = NULL;

	if (self->hooks == NULL)
		return;
	event = lf_hook_event_new(point);
	if (enemy != NULL) {
		lf_hook_event_set_subject(event, G_OBJECT(enemy));
		lf_hook_event_set_int(event, "load-id", (gint64)lf_entity_get_load_id(LF_ENTITY(enemy)));
	}
	lf_hook_event_set_int(event, "id", revenant->id);
	lf_hook_event_set_string(event, "name", revenant->name);
	lf_hook_event_set_string(event, "kind-name", revenant->kind_name);
	lf_hook_event_set_int(event, "mobile-id", revenant->mobile_id);
	lf_hook_event_set_int(event, "grade", revenant->grade);
	lf_hook_event_set_string(event, "deed", lf_enum_to_nick(LF_TYPE_REVENANT_DEED, (gint)revenant->deed));
	if (point == LF_HOOK_REVENANT_CREATED) {
		lf_hook_event_set_boolean(event, "first", first);
		lf_hook_event_set_int(event, "due", (gint64)revenant->due);
	} else if (point == LF_HOOK_REVENANT_RETURNED) {
		lf_hook_event_set_boolean(event, "lair", in_lair(self, revenant));
		lf_hook_event_set_int(event, "band", (gint64)lf_revenants_count_band(self, revenant->id));
		lf_hook_event_set_int(event, "level", enemy != NULL ? lf_entity_get_level(LF_ENTITY(enemy)) : 0);
	} else {
		lf_hook_event_set_string(event, "end", lf_enum_to_nick(LF_TYPE_REVENANT_END, (gint)revenant->end));
		if (revenant->trophy != NULL)
			lf_hook_event_set_string(event, "trophy", revenant->trophy);
		if (informant != NULL)
			lf_hook_event_set_string(event, "informant-of", informant);
	}
	if (revenant->lair_name != NULL)
		lf_hook_event_set_string(event, "lair-name", revenant->lair_name);
	lf_hook_bus_emit(self->hooks, event);
}

/* ends @revenant's feud */
static void
end_feud(
	LfRevenants   *self,
	LfRevenant    *revenant,
	LfEnemy       *enemy,
	LfRevenantEnd  end,
	const gchar   *informant
){
	revenant->state = LF_REVENANT_STATE_ENDED;
	revenant->end = end;
	unlink_enemy(revenant, enemy);
	scatter_band(self, revenant->id);
	sync_pin(self, revenant);
	prune_ended(self->records, self->forgotten);
	/* the record may be pruned: keep it alive for the hook and signal */
	lf_revenant_ref(revenant);
	emit_hook(self, LF_HOOK_REVENANT_ENDED, revenant, enemy, FALSE, informant);
	g_signal_emit(self, signals[SIGNAL_ENDED], 0, revenant);
	touch(self, revenant);
	lf_revenant_unref(revenant);
}

/* a sixth living revenant: the weakest, oldest one is forgotten */
static void
make_room(LfRevenants *self)
{
	LfRevenant *weakest;
	guint i;

	if (lf_revenants_get_count(self, TRUE) < LF_REVENANTS_MAX)
		return;
	weakest = NULL;
	for (i = 0; i < self->records->len; i++) {
		LfRevenant *revenant;

		revenant = (LfRevenant *)g_ptr_array_index(self->records, i);
		/* never the one standing */
		if (!lf_revenant_is_living(revenant) || revenant->state != LF_REVENANT_STATE_BIDING)
			continue;
		if (weakest == NULL || revenant->grade < weakest->grade ||
		    (revenant->grade == weakest->grade && revenant->born < weakest->born))
			weakest = revenant;
	}
	if (weakest != NULL)
		end_feud(self, weakest, NULL, LF_REVENANT_END_FORGOTTEN, NULL);
}

/* =========================================================================
 * Lairs
 * ========================================================================= */

gboolean
lf_revenants_claim_lair(
	LfRevenants  *self,
	guint         id,
	gint          map_x,
	gint          map_y,
	const gchar  *name,
	GError      **error
){
	LfRevenant *revenant;

	g_return_val_if_fail(LF_IS_REVENANTS(self), FALSE);
	g_return_val_if_fail(name != NULL, FALSE);

	revenant = lf_revenants_get(self, id);
	if (revenant == NULL || !lf_revenant_is_living(revenant)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no living revenant %u", id);
		return FALSE;
	}
	if (name[0] == '\0' || strlen(name) > 64 || map_x < 0 || map_y < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "a lair needs a name and a map pixel");
		return FALSE;
	}
	g_free(revenant->lair_name);
	revenant->lair_name = g_strdup(name);
	revenant->lair_x = map_x;
	revenant->lair_y = map_y;
	sync_pin(self, revenant);
	touch(self, revenant);
	return TRUE;
}

gboolean
lf_revenants_pick_lair(
	LfRevenants *self,
	guint        id
){
	g_autoptr(LfRegion) region = NULL;
	g_autoptr(GError) error = NULL;
	const LfLocationSummary *locations;
	LfRevenant *revenant;
	LfMapsFile *maps;
	LfWorld *world;
	guint count;
	gint index;
	gint pick;

	g_return_val_if_fail(LF_IS_REVENANTS(self), FALSE);

	revenant = lf_revenants_get(self, id);
	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	maps = world != NULL ? lf_world_get_maps(world) : NULL;
	if (revenant == NULL || !lf_revenant_is_living(revenant) || !revenant->has_origin || maps == NULL)
		return FALSE;
	index = lf_maps_file_get_region_for_map_pixel(maps, revenant->origin_x, revenant->origin_y);
	if (index < 0)
		return FALSE;
	region = lf_maps_file_get_region(maps, (guint)index, &error);
	if (region == NULL) {
		g_debug("revenants: no lair for %s: %s", revenant->name, error->message);
		return FALSE;
	}
	locations = lf_region_get_locations(region, &count);
	pick = lf_revenant_pick_lair(locations, count, revenant->origin_x, revenant->origin_y, revenant->seed);
	if (pick < 0)
		return FALSE;
	return lf_revenants_claim_lair(self, id, locations[pick].map_pixel_x, locations[pick].map_pixel_y,
	                               locations[pick].name, NULL);
}

/* =========================================================================
 * Making and raising
 * ========================================================================= */

/* may @enemy become a revenant? */
static gboolean
eligible_foe(
	LfRevenants *self,
	LfEnemy     *enemy
){
	if (lf_enemy_get_mobile_id(enemy) == CITY_WATCH_ID || lf_enemy_get_summoner(enemy) != 0)
		return FALSE;
	return lf_entity_get_level(LF_ENTITY(enemy)) >= option_int(self, "foes-min-level", 3);
}

/* a deed again: a grade up, a new epithet, a new due time */
static void
raise_grade(
	LfRevenants    *self,
	LfRevenant     *revenant,
	LfRevenantDeed  deed
){
	g_autofree gchar *player = NULL;

	player = player_first_name(self);
	revenant->deed = deed;
	if (deed == LF_REVENANT_DEED_SLEW)
		revenant->kills++;
	else
		revenant->escapes++;
	revenant->grade = MIN(revenant->grade + 1, LF_REVENANT_MAX_GRADE);
	lf_revenant_rename(revenant, player);
	revenant->due = now_of(self) + lf_revenant_return_delay(revenant->seed, revenant->grade);
}

/* a lair from its grade on (foes.revenant-lairs) */
static void
maybe_claim(
	LfRevenants *self,
	LfRevenant  *revenant
){
	if (revenant->lair_name == NULL && revenant->grade >= LF_REVENANT_LAIR_GRADE &&
	    option_bool(self, "foes-revenant-lairs", TRUE))
		lf_revenants_pick_lair(self, revenant->id);
}

LfRevenant *
lf_revenants_record(
	LfRevenants     *self,
	LfEnemy         *enemy,
	LfRevenantDeed   deed,
	GError         **error
){
	g_autofree gchar *player = NULL;
	LfRevenant *revenant;
	LfEntity *entity;
	LfWorld *world;
	guint leader;

	g_return_val_if_fail(LF_IS_REVENANTS(self), NULL);
	g_return_val_if_fail(LF_IS_ENEMY(enemy), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	entity = LF_ENTITY(enemy);

	/* --- a revenant again, or its band's deed --- */
	revenant = lf_revenants_find_for_enemy(enemy);
	leader = lf_revenants_get_band_leader(enemy);
	if (revenant == NULL && leader != 0) {
		revenant = lf_revenants_get(self, leader);
		if (revenant != NULL && !lf_revenant_is_living(revenant))
			revenant = NULL;
	}
	if (revenant != NULL && lf_revenant_is_living(revenant)) {
		raise_grade(self, revenant, deed);
		lf_revenants_arc_learn(revenant, enemy);
		if (lf_revenants_find_for_enemy(enemy) == revenant)
			lf_entity_set_name(entity, revenant->name);
		maybe_claim(self, revenant);
		emit_hook(self, LF_HOOK_REVENANT_CREATED, revenant, enemy, FALSE, NULL);
		g_signal_emit(self, signals[SIGNAL_CREATED], 0, revenant, FALSE);
		touch(self, revenant);
		return revenant;
	}
	if (!eligible_foe(self, enemy)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "%s cannot become a revenant (the watch, a summoned minion or below foes.min-level)",
		            lf_entity_get_name(entity));
		return NULL;
	}

	/* --- a new one --- */
	make_room(self);
	player = player_first_name(self);
	revenant = lf_revenant_new_blank();
	revenant->id = self->next_id++;
	revenant->seed = lf_revenant_seed(lf_entity_get_load_id(entity), lf_enemy_get_mobile_id(enemy),
	                                  now_of(self));
	g_free(revenant->kind_name);
	revenant->kind_name = g_strdup(lf_enemy_get_kind_name(enemy) != NULL ? lf_enemy_get_kind_name(enemy) : "Foe");
	revenant->mobile_id = lf_enemy_get_mobile_id(enemy);
	revenant->humanoid = lf_entity_get_kind(entity) == LF_ENTITY_KIND_CLASS;
	revenant->level = CLAMP(lf_entity_get_level(entity), 1, 100);
	revenant->rank = lf_enemy_get_rank(enemy);
	revenant->affixes = lf_enemy_get_affixes(enemy);
	revenant->deed = deed;
	if (deed == LF_REVENANT_DEED_SLEW)
		revenant->kills = 1;
	else
		revenant->escapes = 1;
	/* a special foe keeps the given name it wore */
	if (revenant->rank != LF_FOE_RANK_PLAIN && strstr(lf_entity_get_name(entity), " the ") != NULL) {
		g_free(revenant->given);
		revenant->given = g_strndup(lf_entity_get_name(entity),
		                            (gsize)(strstr(lf_entity_get_name(entity), " the ") - lf_entity_get_name(entity)));
	}
	lf_revenant_rename(revenant, player);
	lf_revenants_arc_learn(revenant, enemy);
	revenant->born = now_of(self);
	revenant->due = revenant->born + lf_revenant_return_delay(revenant->seed, revenant->grade);
	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	if (world != NULL && lf_world_get_map_pixel(world, &revenant->origin_x, &revenant->origin_y))
		revenant->has_origin = TRUE;
	g_ptr_array_add(self->records, revenant);

	/* --- named at once: it stands as the foe that did it --- */
	if (!lf_entity_is_dead(entity) && deed == LF_REVENANT_DEED_SLEW) {
		revenant->state = LF_REVENANT_STATE_OUT;
		link_enemy(self, revenant, enemy);
		link_of(enemy)->taunted = TRUE;
		lf_entity_set_name(entity, revenant->name);
	}
	maybe_claim(self, revenant);
	emit_hook(self, LF_HOOK_REVENANT_CREATED, revenant, enemy, TRUE, NULL);
	g_signal_emit(self, signals[SIGNAL_CREATED], 0, revenant, TRUE);
	touch(self, revenant);
	return revenant;
}

/* =========================================================================
 * Returns
 * ========================================================================= */

/* a revenant's strength on its fresh foe (inside its entity-spawned, before
 * LfFoes would roll it) */
static void
apply_return(
	LfRevenants *self,
	LfRevenant  *revenant,
	LfEnemy     *enemy
){
	LfEntity *entity;
	LfFoes *foes;
	LfFoeRank rank;
	gdouble damage;
	gint level;
	gint health;

	entity = LF_ENTITY(enemy);
	level = lf_revenant_level_for_grade(revenant->level, revenant->grade);
	lf_entity_set_level(entity, level);
	rank = lf_revenant_rank_for_grade(revenant->rank, revenant->grade);
	if (rank == LF_FOE_RANK_CHAMPION && (revenant->affixes & LF_FOE_AFFIX_MASK_ALL) == 0) {
		g_autoptr(LfRandom) random = NULL;

		/* its powers are its own: drawn once from its seed, then kept */
		random = lf_random_new(revenant->seed);
		revenant->affixes = lf_foe_roll_affixes(lf_foe_affixes_for_level(level), random);
	}

	/* --- promoted through the foes system (its health, blows and glow) --- */
	foes = self->session != NULL ? lf_foes_get_for_session(self->session) : NULL;
	if (foes == NULL || !lf_foes_promote(foes, enemy, rank, revenant->affixes))
		lf_enemy_set_rank(enemy, rank, revenant->affixes, 1.0);

	/* --- then its grade --- */
	health = (gint)CLAMP(round((gdouble)lf_entity_get_max_health(entity) * lf_revenant_health_scale(revenant->grade)),
	                     1.0, 1000000.0);
	lf_entity_set_max_health(entity, health);
	lf_entity_set_health(entity, health);
	damage = lf_enemy_get_damage_scale(enemy) * lf_revenant_damage_scale(revenant->grade);
	lf_enemy_set_rank(enemy, lf_enemy_get_rank(enemy), lf_enemy_get_affixes(enemy), damage);
	lf_entity_set_name(entity, revenant->name);
	lf_enemy_set_hostile(enemy, TRUE);
	if (foes != NULL)
		lf_foes_apply_look(foes, enemy);
}

guint
lf_revenants_count_band(
	LfRevenants *self,
	guint        id
){
	LfEntityManager *entities;
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_REVENANTS(self), 0);

	entities = entities_of(self);
	if (entities == NULL || id == 0)
		return 0;
	count = 0;
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity;

		entity = lf_entity_manager_get_entity(entities, i);
		if (LF_IS_ENEMY(entity) && !lf_entity_is_dead(entity) &&
		    lf_revenants_get_band_leader(LF_ENEMY(entity)) == id)
			count++;
	}
	return count;
}

/* its followers round @feet, a quarter turn apart */
static void
gather_band(
	LfRevenants  *self,
	LfRevenant   *revenant,
	const gfloat *feet
){
	LfEntityManager *entities;
	LfEntity *player;
	guint size;
	guint i;

	entities = entities_of(self);
	if (entities == NULL || !option_bool(self, "foes-revenant-bands", TRUE))
		return;
	size = lf_revenant_band_size(revenant->grade);
	player = player_of(self);
	for (i = 0; i < size; i++) {
		LfEnemy *follower;
		gfloat spot[3];
		gfloat angle;

		angle = (gfloat)i * (gfloat)G_PI * 0.5f + (gfloat)G_PI * 0.25f;
		spot[0] = feet[0] + cosf(angle) * 2.0f;
		spot[1] = feet[1];
		spot[2] = feet[2] + sinf(angle) * 2.0f;
		follower = lf_entity_manager_spawn_enemy(entities, revenant->mobile_id, spot, NULL);
		if (follower == NULL)
			break;
		g_object_set_data(G_OBJECT(follower), BAND_DATA_KEY, GUINT_TO_POINTER(revenant->id));
		lf_enemy_set_hostile(follower, TRUE);
		if (lf_enemy_get_ai(follower) != NULL && player != NULL)
			lf_enemy_ai_set_target(lf_enemy_get_ai(follower), player);
	}
}

LfEnemy *
lf_revenants_stand(
	LfRevenants   *self,
	guint          id,
	const gfloat  *feet,
	GError       **error
){
	LfEntityManager *entities;
	LfRevenant *revenant;
	LfEntity *player;
	LfEnemy *enemy;

	g_return_val_if_fail(LF_IS_REVENANTS(self), NULL);
	g_return_val_if_fail(feet != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	revenant = lf_revenants_get(self, id);
	if (revenant == NULL || !lf_revenant_is_living(revenant)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no living revenant %u", id);
		return NULL;
	}
	if (standing_enemy(self, revenant) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s stands already", revenant->name);
		return NULL;
	}
	entities = entities_of(self);
	if (entities == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "the session has no entities");
		return NULL;
	}

	/* --- spawned with its strength (apply_return() runs in its spawn) --- */
	self->standing = revenant;
	enemy = lf_entity_manager_spawn_enemy(entities, revenant->mobile_id, feet, error);
	self->standing = NULL;
	if (enemy == NULL)
		return NULL;
	if (link_of(enemy) == NULL) {
		/* a spawn hook that never reached us (no hook bus) */
		apply_return(self, revenant, enemy);
		link_enemy(self, revenant, enemy);
	}
	revenant->state = LF_REVENANT_STATE_OUT;
	revenant->returns++;
	player = player_of(self);
	if (lf_enemy_get_ai(enemy) != NULL && player != NULL)
		lf_enemy_ai_set_target(lf_enemy_get_ai(enemy), player);
	gather_band(self, revenant, feet);
	emit_hook(self, LF_HOOK_REVENANT_RETURNED, revenant, enemy, FALSE, NULL);
	g_signal_emit(self, signals[SIGNAL_RETURNED], 0, revenant, enemy);
	touch(self, revenant);
	return enemy;
}

gboolean
lf_revenants_release(
	LfRevenants  *self,
	guint         id,
	GError      **error
){
	g_autoptr(LfEnemy) keep = NULL;
	LfRevenant *revenant;
	LfEnemy *enemy;

	g_return_val_if_fail(LF_IS_REVENANTS(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	revenant = lf_revenants_get(self, id);
	enemy = revenant != NULL ? standing_enemy(self, revenant) : NULL;
	if (enemy == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "revenant %u does not stand here", id);
		return FALSE;
	}
	keep = (LfEnemy *)g_object_ref(enemy);
	revenant->state = LF_REVENANT_STATE_BIDING;
	unlink_enemy(revenant, enemy);
	if (entities_of(self) != NULL)
		lf_entity_manager_remove(entities_of(self), LF_ENTITY(enemy));
	touch(self, revenant);
	return TRUE;
}

/* the due revenant a spawn may bring: the highest grade, then the
 * longest due; none while one stands */
static LfRevenant *
due_revenant(LfRevenants *self)
{
	LfRevenant *best;
	guint64 now;
	guint i;

	now = now_of(self);
	best = NULL;
	for (i = 0; i < self->records->len; i++) {
		LfRevenant *revenant;

		revenant = (LfRevenant *)g_ptr_array_index(self->records, i);
		if (revenant->state == LF_REVENANT_STATE_OUT || revenant->state == LF_REVENANT_STATE_YIELDED)
			return NULL;
		if (revenant->state != LF_REVENANT_STATE_BIDING || revenant->due > now)
			continue;
		if (best == NULL || revenant->grade > best->grade ||
		    (revenant->grade == best->grade && revenant->due < best->due))
			best = revenant;
	}
	return best;
}

/* the living revenant whose lair the player stands in, none standing */
static LfRevenant *
lair_revenant(LfRevenants *self)
{
	guint i;

	for (i = 0; i < self->records->len; i++) {
		LfRevenant *revenant;

		revenant = (LfRevenant *)g_ptr_array_index(self->records, i);
		if (revenant->state == LF_REVENANT_STATE_OUT || revenant->state == LF_REVENANT_STATE_YIELDED)
			return NULL;
	}
	for (i = 0; i < self->records->len; i++) {
		LfRevenant *revenant;

		revenant = (LfRevenant *)g_ptr_array_index(self->records, i);
		if (revenant->state == LF_REVENANT_STATE_BIDING && in_lair(self, revenant))
			return revenant;
	}
	return NULL;
}

/* may a fresh spawn bring a revenant? */
static gboolean
injection_trigger(
	LfRevenants *self,
	LfEnemy     *enemy
){
	return lf_enemy_is_hostile(enemy) && !lf_entity_is_dead(LF_ENTITY(enemy)) &&
	       lf_enemy_get_mobile_id(enemy) != CITY_WATCH_ID && lf_enemy_get_summoner(enemy) == 0 &&
	       lf_revenants_get_band_leader(enemy) == 0 && self->standing == NULL;
}

static gboolean
on_spawned(
	LfHookEvent *event,
	gpointer     user_data
){
	LfRevenants *self;
	LfRevenant *revenant;
	LfEnemy *enemy;
	LfRandom *random;
	gint chance;

	self = LF_REVENANTS(user_data);
	if (!LF_IS_ENEMY(lf_hook_event_get_subject(event)))
		return FALSE;
	enemy = LF_ENEMY(lf_hook_event_get_subject(event));

	/* --- a return being stood: its strength before LfFoes looks --- */
	if (self->standing != NULL && link_of(enemy) == NULL &&
	    lf_enemy_get_mobile_id(enemy) == self->standing->mobile_id &&
	    lf_revenants_get_band_leader(enemy) == 0) {
		apply_return(self, self->standing, enemy);
		link_enemy(self, self->standing, enemy);
		return FALSE;
	}

	/* --- the spawn injection rule --- */
	if (lf_hook_event_get_boolean(event, "restored", FALSE) || is_loading(self) || self->pending_id != 0 ||
	    !lf_revenants_is_enabled(self) || !injection_trigger(self, enemy))
		return FALSE;
	revenant = lair_revenant(self);
	if (revenant == NULL) {
		revenant = due_revenant(self);
		random = self->session != NULL ? lf_session_get_random(self->session) : NULL;
		chance = option_int(self, "foes-revenant-return-chance", 250);
		if (revenant == NULL || random == NULL || lf_random_range(random, 0, 1000) >= chance)
			return FALSE;
	}
	self->pending_id = revenant->id;
	self->pending_lair = FALSE;
	lf_entity_get_position(LF_ENTITY(enemy), self->pending_feet);
	/* beside the foe it joins, not inside it */
	self->pending_feet[0] += 1.5f;
	return FALSE;
}

/* a queued return stands */
static void
run_pending(LfRevenants *self)
{
	g_autoptr(GError) error = NULL;
	LfRevenant *revenant;
	guint id;

	id = self->pending_id;
	self->pending_id = 0;
	revenant = lf_revenants_get(self, id);
	if (revenant == NULL || revenant->state != LF_REVENANT_STATE_BIDING || !lf_revenants_is_enabled(self))
		return;
	if (self->pending_lair) {
		LfEntityManager *entities;
		LfEntity *player;
		gboolean found;
		guint i;

		/* in its lair: beside the first foe of the place, else ahead */
		found = FALSE;
		entities = entities_of(self);
		for (i = 0; entities != NULL && i < lf_entity_manager_get_count(entities) && !found; i++) {
			LfEntity *entity;

			entity = lf_entity_manager_get_entity(entities, i);
			if (LF_IS_ENEMY(entity) && !lf_entity_is_dead(entity) && lf_enemy_is_hostile(LF_ENEMY(entity))) {
				lf_entity_get_position(entity, self->pending_feet);
				self->pending_feet[0] += 1.5f;
				found = TRUE;
			}
		}
		player = player_of(self);
		if (!found && player != NULL) {
			gfloat yaw;

			lf_entity_get_position(player, self->pending_feet);
			yaw = lf_entity_get_yaw(player);
			self->pending_feet[0] += sinf(yaw) * 6.0f;
			self->pending_feet[2] += cosf(yaw) * 6.0f;
		}
	}
	if (lf_revenants_stand(self, id, self->pending_feet, &error) == NULL)
		g_message("revenants: %s did not return: %s", revenant->name, error->message);
}

/* =========================================================================
 * Deeds: the player's death, a flight
 * ========================================================================= */

static gboolean
on_player_died(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autoptr(GError) error = NULL;
	LfRevenants *self;
	LfEntityManager *entities;
	LfEntity *killer;

	self = LF_REVENANTS(user_data);
	entities = entities_of(self);
	if (!lf_revenants_is_enabled(self) || entities == NULL || !lf_hook_event_has_field(event, "killer-load-id"))
		return FALSE;
	killer = lf_entity_manager_find(entities, (guint64)lf_hook_event_get_int(event, "killer-load-id", 0));
	if (killer == NULL || !LF_IS_ENEMY(killer))
		return FALSE;
	if (lf_revenants_record(self, LF_ENEMY(killer), LF_REVENANT_DEED_SLEW, &error) == NULL)
		g_debug("revenants: %s", error->message);
	return FALSE;
}

static Flight *
flight_of(LfEnemy *enemy)
{
	Flight *flight;

	flight = (Flight *)g_object_get_data(G_OBJECT(enemy), FLEE_DATA_KEY);
	if (flight == NULL) {
		flight = g_new0(Flight, 1);
		g_object_set_data_full(G_OBJECT(enemy), FLEE_DATA_KEY, flight, g_free);
	}
	return flight;
}

gboolean
lf_revenants_is_fleeing(LfEnemy *enemy)
{
	Flight *flight;

	g_return_val_if_fail(LF_IS_ENEMY(enemy), FALSE);

	flight = (Flight *)g_object_get_data(G_OBJECT(enemy), FLEE_DATA_KEY);
	return flight != NULL && flight->running;
}

gboolean
lf_revenants_flee(
	LfRevenants *self,
	LfEnemy     *enemy
){
	Flight *flight;
	Link *link;

	g_return_val_if_fail(LF_IS_REVENANTS(self), FALSE);
	g_return_val_if_fail(LF_IS_ENEMY(enemy), FALSE);

	link = link_of(enemy);
	if (lf_entity_is_dead(LF_ENTITY(enemy)) ||
	    (link != NULL && link->revenant->state == LF_REVENANT_STATE_YIELDED))
		return FALSE;
	flight = flight_of(enemy);
	if (flight->running || flight->cornered)
		return FALSE;
	flight->rolled = TRUE;
	flight->running = TRUE;
	flight->clock = 0.0;
	lf_enemy_set_hostile(enemy, FALSE);
	if (lf_enemy_get_ai(enemy) != NULL)
		lf_enemy_ai_set_target(lf_enemy_get_ai(enemy), NULL);
	return TRUE;
}

/* G9: the leader fell (beaten, killed, fled): its band breaks and runs;
 * a follower that gets away just leaves, one caught fights on */
static void
scatter_band(
	LfRevenants *self,
	guint        id
){
	g_autoptr(GPtrArray) band = NULL;
	LfEntityManager *entities;
	guint i;

	entities = entities_of(self);
	if (entities == NULL || id == 0)
		return;
	band = g_ptr_array_new_with_free_func(g_object_unref);
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity;

		entity = lf_entity_manager_get_entity(entities, i);
		if (LF_IS_ENEMY(entity) && !lf_entity_is_dead(entity) &&
		    lf_revenants_get_band_leader(LF_ENEMY(entity)) == id)
			g_ptr_array_add(band, g_object_ref(entity));
	}
	for (i = 0; i < band->len; i++) {
		LfEnemy *follower;
		Flight *flight;

		follower = LF_ENEMY(g_ptr_array_index(band, i));
		flight = flight_of(follower);
		if (flight->running || flight->cornered)
			continue;
		flight->scatter = TRUE;
		lf_revenants_flee(self, follower);
	}
}

/* damage-applied: a foe the player brought under the line may run */
static gboolean
on_damage_applied(
	LfHookEvent *event,
	gpointer     user_data
){
	LfRevenants *self;
	LfRandom *random;
	LfEnemy *enemy;
	Flight *flight;
	GObject *subject;
	gint64 health;
	gint64 max_health;
	gint chance;

	self = LF_REVENANTS(user_data);
	subject = lf_hook_event_get_subject(event);
	/* a kneeling revenant stays out of the fight the hit woke it to */
	if (subject != NULL && LF_IS_ENEMY(subject) && lf_revenants_find_for_enemy(LF_ENEMY(subject)) != NULL &&
	    lf_revenants_find_for_enemy(LF_ENEMY(subject))->state == LF_REVENANT_STATE_YIELDED) {
		lf_enemy_set_hostile(LF_ENEMY(subject), FALSE);
		if (lf_enemy_get_ai(LF_ENEMY(subject)) != NULL)
			lf_enemy_ai_set_target(lf_enemy_get_ai(LF_ENEMY(subject)), NULL);
		return FALSE;
	}
	if (subject == NULL || !LF_IS_ENEMY(subject) || !lf_revenants_is_enabled(self) ||
	    (guint64)lf_hook_event_get_int(event, "attacker-load-id", 0) != LF_ENTITY_PLAYER_LOAD_ID ||
	    lf_hook_event_get_boolean(event, "fatal", FALSE))
		return FALSE;
	enemy = LF_ENEMY(subject);
	health = lf_hook_event_get_int(event, "health", 0);
	max_health = lf_hook_event_get_int(event, "max-health", 1);
	if (health <= 0 || max_health <= 0 || (gdouble)health >= LF_REVENANT_FLEE_HEALTH * (gdouble)max_health)
		return FALSE;
	flight = flight_of(enemy);
	if (flight->rolled || flight->cornered || !lf_enemy_is_hostile(enemy))
		return FALSE;
	/* --- one roll per foe, under the line --- */
	flight->rolled = TRUE;
	if (lf_revenants_find_for_enemy(enemy) == NULL &&
	    (!eligible_foe(self, enemy) || lf_revenants_get_band_leader(enemy) != 0))
		return FALSE;
	random = self->session != NULL ? lf_session_get_random(self->session) : NULL;
	chance = option_int(self, "foes-revenant-flee-chance", 50);
	if (lf_revenants_find_for_enemy(enemy) != NULL)
		chance = MIN(1000, chance * 3);
	if (random == NULL || lf_random_range(random, 0, 1000) >= chance)
		return FALSE;
	lf_revenants_flee(self, enemy);
	return FALSE;
}

/*
 * flee_by_navigator:
 * G2: a flight through the space's navigator (dungeons and interiors):
 * every FLIGHT_REPLAN seconds (or when its way is walked) the runner
 * takes the floor nearest a point FLIGHT_GOAL metres straight away from
 * the player that it can reach (lf_navigator_project_near(), its own
 * region) and a path there (no doors opened), and runs along it.  FALSE
 * when there is no navigator or no way: the straight run decides.
 */
static gboolean
flee_by_navigator(
	LfRevenants  *self,
	LfEnemy      *enemy,
	Flight       *flight,
	const gfloat *away,
	gfloat        step
){
	g_autoptr(GError) error = NULL;
	LfEntityManager *entities;
	LfNavigator *navigator;
	LfWorld *world;
	gfloat from[3];
	guint k;

	entities = entities_of(self);
	world = entities != NULL ? lf_entity_manager_get_world(entities) : NULL;
	if (world == NULL || (lf_world_get_space(world) != LF_SPACE_DUNGEON &&
	                      lf_world_get_space(world) != LF_SPACE_INTERIOR))
		return FALSE;
	navigator = lf_navigator_ensure_for_world(world, &error);
	if (navigator == NULL)
		return FALSE;
	lf_entity_get_position(LF_ENTITY(enemy), from);

	/* --- the way: planned anew when old or walked --- */
	flight->replan -= (gdouble)step / MAX(LF_REVENANT_FLEE_SPEED, 0.01f);
	if (flight->path_i >= flight->path_n || flight->replan <= 0.0) {
		g_autofree gfloat *points = NULL;
		gfloat goal[3];
		gfloat floor[3];
		guint n;

		flight->replan = FLIGHT_REPLAN;
		flight->path_n = 0;
		flight->path_i = 0;
		goal[0] = from[0] + away[0] * FLIGHT_GOAL;
		goal[1] = from[1];
		goal[2] = from[2] + away[2] * FLIGHT_GOAL;
		if (!lf_navigator_project_near(navigator, goal, from, FLIGHT_GOAL * 0.75f, floor))
			return FALSE;
		points = lf_navigator_find_path(navigator, from, floor, 0, NULL, NULL, NULL, &n, NULL);
		if (points == NULL || n < 3)
			return FALSE;
		n = MIN(n / 3, FLIGHT_PATH_POINTS);
		memcpy(flight->path, points, sizeof(gfloat) * 3 * n);
		flight->path_n = n;
	}

	/* --- along it --- */
	while (step > 1e-4f && flight->path_i < flight->path_n) {
		const gfloat *point;
		gfloat dx;
		gfloat dz;
		gfloat d;

		point = flight->path + flight->path_i * 3;
		dx = point[0] - from[0];
		dz = point[2] - from[2];
		d = sqrtf(dx * dx + dz * dz);
		if (d <= step) {
			for (k = 0; k < 3; k++)
				from[k] = point[k];
			step -= d;
			flight->path_i++;
			continue;
		}
		from[0] += dx / d * step;
		from[2] += dz / d * step;
		from[1] += (point[1] - from[1]) * MIN(step / d, 1.0f);
		lf_entity_set_yaw(LF_ENTITY(enemy), atan2f(dx, dz) * (gfloat)(180.0 / G_PI));
		step = 0.0f;
	}
	lf_entity_set_position(LF_ENTITY(enemy), from);
	return TRUE;
}

/* one step of a run away from the player: through the navigator (G2), or
 * straight, round a wall in its way */
static void
run_from(
	LfRevenants *self,
	LfEnemy     *enemy,
	LfEntity    *player,
	gdouble      delta
){
	LfEntityManager *entities;
	LfCollisionWorld *collision;
	gfloat from[3];
	gfloat away[3];
	gfloat step;
	gfloat length;
	gint attempt;
	static const gfloat turns[] = { 0.0f, 0.785f, -0.785f, 1.571f, -1.571f };

	lf_entity_get_position(LF_ENTITY(enemy), from);
	lf_entity_get_position(player, away);
	away[0] = from[0] - away[0];
	away[2] = from[2] - away[2];
	away[1] = 0.0f;
	length = sqrtf(away[0] * away[0] + away[2] * away[2]);
	if (length < 1e-3f) {
		away[0] = 1.0f;
		away[2] = 0.0f;
	} else {
		away[0] /= length;
		away[2] /= length;
	}
	step = LF_REVENANT_FLEE_SPEED * (gfloat)delta;
	if (flee_by_navigator(self, enemy, flight_of(enemy), away, step))
		return;
	entities = entities_of(self);
	collision = entities != NULL ? lf_entity_manager_get_collision_world(entities) : NULL;
	for (attempt = 0; attempt < (gint)G_N_ELEMENTS(turns); attempt++) {
		LfCollisionHit hit;
		gfloat dir[3];
		gfloat chest[3];

		dir[0] = away[0] * cosf(turns[attempt]) - away[2] * sinf(turns[attempt]);
		dir[1] = 0.0f;
		dir[2] = away[0] * sinf(turns[attempt]) + away[2] * cosf(turns[attempt]);
		chest[0] = from[0];
		chest[1] = from[1] + 0.9f;
		chest[2] = from[2];
		if (collision != NULL && lf_collision_world_raycast(collision, chest, dir, step + FLEE_PROBE, &hit))
			continue;
		from[0] += dir[0] * step;
		from[2] += dir[2] * step;
		lf_entity_set_position(LF_ENTITY(enemy), from);
		lf_entity_set_yaw(LF_ENTITY(enemy), atan2f(dir[0], dir[2]));
		return;
	}
}

/* it got away: recorded (or raised), gone from the world */
static void
escape(
	LfRevenants *self,
	LfEnemy     *enemy
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfEnemy) keep = NULL;
	LfRevenant *revenant;

	keep = (LfEnemy *)g_object_ref(enemy);
	/* G9: a scattered follower just leaves: its leader's fall is no deed */
	{
		Flight *flight;

		flight = (Flight *)g_object_get_data(G_OBJECT(enemy), FLEE_DATA_KEY);
		if (flight != NULL && flight->scatter) {
			if (entities_of(self) != NULL)
				lf_entity_manager_remove(entities_of(self), LF_ENTITY(enemy));
			return;
		}
	}
	revenant = lf_revenants_record(self, enemy, LF_REVENANT_DEED_FLED, &error);
	if (revenant == NULL) {
		g_debug("revenants: %s", error->message);
		return;
	}
	revenant->state = LF_REVENANT_STATE_BIDING;
	unlink_enemy(revenant, enemy);
	if (entities_of(self) != NULL)
		lf_entity_manager_remove(entities_of(self), LF_ENTITY(enemy));
	/* the leader got away: its band breaks too */
	if (lf_revenants_get_band_leader(enemy) == 0)
		scatter_band(self, revenant->id);
	touch(self, revenant);
}

static void
run_flights(
	LfRevenants *self,
	LfEntity    *player,
	gdouble      delta
){
	g_autoptr(GPtrArray) runners = NULL;
	LfEntityManager *entities;
	guint i;

	entities = entities_of(self);
	if (entities == NULL || player == NULL)
		return;
	runners = g_ptr_array_new_with_free_func(g_object_unref);
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity;

		entity = lf_entity_manager_get_entity(entities, i);
		if (LF_IS_ENEMY(entity) && !lf_entity_is_dead(entity) && lf_revenants_is_fleeing(LF_ENEMY(entity)))
			g_ptr_array_add(runners, g_object_ref(entity));
	}
	for (i = 0; i < runners->len; i++) {
		LfEnemy *enemy;
		Flight *flight;
		gfloat distance;

		enemy = LF_ENEMY(g_ptr_array_index(runners, i));
		flight = flight_of(enemy);
		flight->clock += delta;
		lf_enemy_set_hostile(enemy, FALSE);
		run_from(self, enemy, player, delta);
		distance = distance_between(LF_ENTITY(enemy), player);
		if (distance >= LF_REVENANT_ESCAPE_DISTANCE ||
		    (flight->clock >= LF_REVENANT_FLEE_SECONDS && distance > LF_REVENANT_ESCAPE_NEAR)) {
			flight->running = FALSE;
			escape(self, enemy);
		} else if (flight->clock >= LF_REVENANT_FLEE_SECONDS) {
			/* caught: it turns and fights to the end */
			flight->running = FALSE;
			flight->cornered = TRUE;
			lf_enemy_set_hostile(enemy, TRUE);
			if (lf_enemy_get_ai(enemy) != NULL)
				lf_enemy_ai_set_target(lf_enemy_get_ai(enemy), player);
		}
	}
}

/* =========================================================================
 * Beaten: the yield and the choice
 * ========================================================================= */

static void
yield(
	LfRevenants *self,
	LfRevenant  *revenant,
	LfEnemy     *enemy
){
	Link *link;
	Flight *flight;

	link = link_of(enemy);
	revenant->state = LF_REVENANT_STATE_YIELDED;
	link->yield_clock = 0.0;
	link->asked = TRUE;
	lf_entity_get_position(LF_ENTITY(enemy), link->kneel);
	flight = (Flight *)g_object_get_data(G_OBJECT(enemy), FLEE_DATA_KEY);
	if (flight != NULL)
		flight->running = FALSE;
	lf_enemy_set_hostile(enemy, FALSE);
	if (lf_enemy_get_ai(enemy) != NULL)
		lf_enemy_ai_set_target(lf_enemy_get_ai(enemy), NULL);
	scatter_band(self, revenant->id);
	touch(self, revenant);
	g_signal_emit(self, signals[SIGNAL_YIELDED], 0, revenant, enemy);
}

/* damage, late: the player's last blow leaves a revenant kneeling; none
 * reaches it while it kneels */
static gboolean
on_damage(
	LfHookEvent *event,
	gpointer     user_data
){
	LfRevenants *self;
	LfRevenant *revenant;
	LfEnemy *enemy;
	GObject *subject;
	gint64 amount;
	gint health;

	self = LF_REVENANTS(user_data);
	subject = lf_hook_event_get_subject(event);
	if (subject == NULL || !LF_IS_ENEMY(subject) || self->executing)
		return FALSE;
	enemy = LF_ENEMY(subject);
	revenant = lf_revenants_find_for_enemy(enemy);
	if (revenant == NULL)
		return FALSE;
	if (revenant->state == LF_REVENANT_STATE_YIELDED) {
		lf_hook_event_set_int(event, "amount", 0);
		return FALSE;
	}
	amount = lf_hook_event_get_int(event, "amount", 0);
	health = lf_entity_get_health(LF_ENTITY(enemy));
	if (revenant->state != LF_REVENANT_STATE_OUT || amount < health ||
	    (guint64)lf_hook_event_get_int(event, "attacker-load-id", 0) != LF_ENTITY_PLAYER_LOAD_ID)
		return FALSE;
	lf_hook_event_set_int(event, "amount", MAX(health - 1, 0));
	yield(self, revenant, enemy);
	return FALSE;
}

/* the trophy: a weapon of its grade's tier, named for it */
static LfItem *
make_trophy(
	LfRevenants *self,
	LfRevenant  *revenant
){
	g_autoptr(LfRandom) random = NULL;
	g_autofree gchar *name = NULL;
	LfItemTemplateTable *templates;
	LfEntity *player;
	LfItem *item;
	LfGear *gear;
	LfItemTier tier;
	gint level;

	templates = self->session != NULL ? lf_session_get_item_templates(self->session) : NULL;
	if (templates == NULL)
		return NULL;
	player = player_of(self);
	level = player != NULL ? MAX(lf_entity_get_level(player), 1) : 1;
	random = lf_random_new((guint64)revenant->seed ^ 0x7409000000ull);
	item = lf_item_builder_create_random_weapon(templates, level,
	                                            player != NULL ? lf_entity_get_gender(player) : LF_MOBILE_GENDER_MALE,
	                                            random);
	if (item == NULL)
		return NULL;
	tier = lf_revenant_trophy_tier(revenant->grade);
	gear = self->session != NULL ? lf_gear_get_for_session(self->session) : NULL;
	if (gear == NULL || !lf_gear_apply_tier(gear, item, tier, CLAMP(level, 1, 100), random))
		lf_item_set_tier(item, tier);
	name = lf_revenant_make_trophy_name(revenant->given, revenant->seed);
	lf_item_set_custom_name(item, name);
	lf_item_set_identified(item, TRUE);
	g_free(revenant->trophy);
	revenant->trophy = g_steal_pointer(&name);
	return item;
}

/* the kneeling revenant and its foe, or an error */
static LfRevenant *
require_kneeling(
	LfRevenants  *self,
	guint         id,
	LfEnemy     **out_enemy,
	GError      **error
){
	LfRevenant *revenant;
	LfEnemy *enemy;

	revenant = lf_revenants_get(self, id);
	enemy = revenant != NULL ? standing_enemy(self, revenant) : NULL;
	if (revenant == NULL || revenant->state != LF_REVENANT_STATE_YIELDED || enemy == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "revenant %u does not kneel here", id);
		return NULL;
	}
	*out_enemy = enemy;
	return revenant;
}

/* the gaps unit G5: the revenant the realm stands */
static LfRevenant *
find_id(
	LfRevenants *self,
	guint        id
){
	guint i;

	for (i = 0; i < self->records->len; i++)
		if (((LfRevenant *)g_ptr_array_index(self->records, i))->id == id)
			return (LfRevenant *)g_ptr_array_index(self->records, i);
	return NULL;
}

gboolean
lf_revenants_realm_stood(
	LfRevenants *self,
	guint        id
){
	LfRevenant *revenant;

	g_return_val_if_fail(LF_IS_REVENANTS(self), FALSE);

	revenant = find_id(self, id);
	if (revenant == NULL || revenant->state != LF_REVENANT_STATE_BIDING)
		return FALSE;
	revenant->state = LF_REVENANT_STATE_OUT;
	revenant->returns++;
	touch(self, revenant);
	return TRUE;
}

gboolean
lf_revenants_realm_ended(
	LfRevenants *self,
	guint        id,
	gboolean     slain
){
	LfRevenant *revenant;

	g_return_val_if_fail(LF_IS_REVENANTS(self), FALSE);

	revenant = find_id(self, id);
	if (revenant == NULL || revenant->state != LF_REVENANT_STATE_OUT)
		return FALSE;
	if (slain) {
		end_feud(self, revenant, NULL, LF_REVENANT_END_SLAIN, NULL);
		return TRUE;
	}
	revenant->state = LF_REVENANT_STATE_BIDING;
	revenant->due = MAX(revenant->due, now_of(self) + LF_REVENANT_LOST_SECONDS);
	touch(self, revenant);
	return TRUE;
}

gboolean
lf_revenants_kill(
	LfRevenants  *self,
	guint         id,
	LfItem      **out_trophy,
	GError      **error
){
	g_autoptr(LfItem) trophy = NULL;
	g_autoptr(LfEnemy) keep = NULL;
	LfRevenant *revenant;
	LfContainer *corpse;
	LfEnemy *enemy;
	LfRevenantEnd end;

	g_return_val_if_fail(LF_IS_REVENANTS(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (out_trophy != NULL)
		*out_trophy = NULL;
	revenant = require_kneeling(self, id, &enemy, error);
	if (revenant == NULL)
		return FALSE;
	keep = (LfEnemy *)g_object_ref(enemy);
	lf_revenant_ref(revenant);
	end = in_lair(self, revenant) ? LF_REVENANT_END_LAIR_CLEARED : LF_REVENANT_END_SLAIN;
	trophy = make_trophy(self, revenant);

	/* --- the blow --- */
	revenant->state = LF_REVENANT_STATE_ENDED;
	revenant->end = end;
	self->executing = TRUE;
	lf_entity_set_health(LF_ENTITY(enemy), 0);
	lf_entity_die(LF_ENTITY(enemy), player_of(self));
	self->executing = FALSE;

	/* --- its body holds the trophy (the pack when there is no body) --- */
	if (trophy != NULL) {
		corpse = lf_enemy_get_corpse(enemy);
		if (corpse != NULL)
			lf_item_collection_add(lf_container_get_items(corpse), trophy);
		else if (player_of(self) != NULL)
			lf_item_collection_add(lf_entity_get_items(player_of(self)), trophy);
	}
	end_feud(self, revenant, enemy, end, NULL);
	lf_revenant_unref(revenant);
	if (out_trophy != NULL && trophy != NULL)
		*out_trophy = (LfItem *)g_object_ref(trophy);
	return TRUE;
}

/* an ally's word: another living revenant's lair */
static LfRevenant *
inform(
	LfRevenants *self,
	LfRevenant  *spared
){
	guint i;

	for (i = 0; i < self->records->len; i++) {
		LfRevenant *other;

		other = (LfRevenant *)g_ptr_array_index(self->records, i);
		if (other == spared || !lf_revenant_is_living(other))
			continue;
		if (other->lair_name == NULL && option_bool(self, "foes-revenant-lairs", TRUE))
			lf_revenants_pick_lair(self, other->id);
		if (other->lair_name != NULL)
			return other;
	}
	return NULL;
}

gboolean
lf_revenants_spare(
	LfRevenants      *self,
	guint             id,
	LfRevenantMercy  *out_mercy,
	GError          **error
){
	g_autoptr(LfEnemy) keep = NULL;
	LfRevenant *revenant;
	LfRandom *random;
	LfEnemy *enemy;
	LfRevenantMercy mercy;

	g_return_val_if_fail(LF_IS_REVENANTS(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	revenant = require_kneeling(self, id, &enemy, error);
	if (revenant == NULL)
		return FALSE;
	keep = (LfEnemy *)g_object_ref(enemy);
	random = self->session != NULL ? lf_session_get_random(self->session) : NULL;
	if (in_lair(self, revenant) || random == NULL ||
	    lf_random_range(random, 0, 1000) < LF_REVENANT_ALLY_PER_MILLE)
		mercy = LF_REVENANT_MERCY_ALLY;
	else
		mercy = LF_REVENANT_MERCY_NEMESIS;
	if (out_mercy != NULL)
		*out_mercy = mercy;

	/* --- G2: with foes.revenant-companion an ally joins the player's
	 * side for this space (an LfBodyActor driven by a guest bot of the
	 * session's LfBots) instead of leaving --- */
	if (mercy == LF_REVENANT_MERCY_ALLY && option_bool(self, "foes-revenant-companion", FALSE) &&
	    self->session != NULL && lf_bots_get_for_session(self->session) != NULL) {
		LfRevenant *told;
		LfBot *bot;
		Ally *ally;

		unlink_enemy(revenant, enemy);
		told = inform(self, revenant);
		revenant->told = told != NULL ? told->id : 0;
		end_feud(self, revenant, NULL, LF_REVENANT_END_SPARED, told != NULL ? told->name : NULL);
		lf_entity_set_health(LF_ENTITY(enemy), MAX(1, lf_entity_get_max_health(LF_ENTITY(enemy)) / 2));
		ally = g_new0(Ally, 1);
		ally->actor = lf_body_actor_new(self->session, enemy, NULL);
		bot = lf_bots_add_guest(lf_bots_get_for_session(self->session), LF_ACTOR(ally->actor),
		                        LF_BOT_ROLE_DAMAGE);
		ally->bot = lf_bot_get_id(bot);
		ally->revenant = revenant->id;
		g_ptr_array_add(self->allies, ally);
		return TRUE;
	}

	/* --- it leaves the world either way --- */
	unlink_enemy(revenant, enemy);
	if (entities_of(self) != NULL)
		lf_entity_manager_remove(entities_of(self), LF_ENTITY(enemy));
	if (mercy == LF_REVENANT_MERCY_ALLY) {
		LfRevenant *told;

		told = inform(self, revenant);
		revenant->told = told != NULL ? told->id : 0;
		end_feud(self, revenant, NULL, LF_REVENANT_END_SPARED, told != NULL ? told->name : NULL);
		return TRUE;
	}
	/* a nemesis: it bides, a grade stronger */
	revenant->state = LF_REVENANT_STATE_BIDING;
	raise_grade(self, revenant, LF_REVENANT_DEED_FLED);
	maybe_claim(self, revenant);
	emit_hook(self, LF_HOOK_REVENANT_CREATED, revenant, NULL, FALSE, NULL);
	g_signal_emit(self, signals[SIGNAL_CREATED], 0, revenant, FALSE);
	touch(self, revenant);
	return TRUE;
}

/* a kneeling revenant: held where it fell; it asks again when the player
 * comes back; left too long or too far, it slips away */
static void
run_kneeling(
	LfRevenants *self,
	LfRevenant  *revenant,
	LfEnemy     *enemy,
	LfEntity    *player,
	gdouble      delta
){
	Link *link;
	gfloat distance;

	link = link_of(enemy);
	link->yield_clock += delta;
	lf_entity_set_position(LF_ENTITY(enemy), link->kneel);
	lf_enemy_set_hostile(enemy, FALSE);
	distance = player != NULL ? distance_between(LF_ENTITY(enemy), player) : 0.0f;
	if (link->yield_clock >= LF_REVENANT_YIELD_SECONDS || distance >= LF_REVENANT_YIELD_ESCAPE_DISTANCE) {
		g_autoptr(LfEnemy) keep = NULL;

		keep = (LfEnemy *)g_object_ref(enemy);
		revenant->state = LF_REVENANT_STATE_BIDING;
		unlink_enemy(revenant, enemy);
		if (entities_of(self) != NULL)
			lf_entity_manager_remove(entities_of(self), LF_ENTITY(enemy));
		raise_grade(self, revenant, LF_REVENANT_DEED_FLED);
		maybe_claim(self, revenant);
		emit_hook(self, LF_HOOK_REVENANT_CREATED, revenant, NULL, FALSE, NULL);
		g_signal_emit(self, signals[SIGNAL_CREATED], 0, revenant, FALSE);
		touch(self, revenant);
		return;
	}
	if (distance > LF_REVENANT_YIELD_LEAVE_REACH)
		link->asked = FALSE;
	else if (!link->asked && distance <= LF_REVENANT_YIELD_ASK_REACH) {
		link->asked = TRUE;
		g_signal_emit(self, signals[SIGNAL_YIELDED], 0, revenant, enemy);
	}
}

/* entity-died: a standing revenant killed by someone else ends its feud */
static gboolean
on_died(
	LfHookEvent *event,
	gpointer     user_data
){
	LfRevenants *self;
	LfRevenant *revenant;
	GObject *subject;

	self = LF_REVENANTS(user_data);
	subject = lf_hook_event_get_subject(event);
	if (self->executing || subject == NULL || !LF_IS_ENEMY(subject))
		return FALSE;
	revenant = lf_revenants_find_for_enemy(LF_ENEMY(subject));
	if (revenant == NULL || !lf_revenant_is_living(revenant))
		return FALSE;
	end_feud(self, revenant, LF_ENEMY(subject), LF_REVENANT_END_DIED, NULL);
	return FALSE;
}

/* =========================================================================
 * G2: spared allies at the player's side
 * ========================================================================= */

/* allies that fell or were left in another space go (all of them with @all) */
static void
drop_allies(
	LfRevenants *self,
	gboolean     all
){
	LfEntityManager *entities;
	LfBots *bots;
	guint i;

	entities = entities_of(self);
	bots = self->session != NULL ? lf_bots_get_for_session(self->session) : NULL;
	i = 0;
	while (i < self->allies->len) {
		Ally *ally;
		LfEnemy *body;
		gboolean here;
		guint k;

		ally = (Ally *)g_ptr_array_index(self->allies, i);
		body = lf_body_actor_get_body(ally->actor);
		here = FALSE;
		for (k = 0; entities != NULL && body != NULL && k < lf_entity_manager_get_count(entities); k++)
			if (lf_entity_manager_get_entity(entities, k) == LF_ENTITY(body))
				here = TRUE;
		if (!all && here && !lf_entity_is_dead(LF_ENTITY(body))) {
			i++;
			continue;
		}
		if (bots != NULL)
			(void)lf_bots_remove(bots, ally->bot);
		lf_body_actor_release(ally->actor);
		g_ptr_array_remove_index(self->allies, i);
	}
}

guint
lf_revenants_get_ally_count(LfRevenants *self)
{
	g_return_val_if_fail(LF_IS_REVENANTS(self), 0);

	return self->allies->len;
}

/* =========================================================================
 * The tick
 * ========================================================================= */

void
lf_revenants_update(
	LfRevenants *self,
	gdouble      delta
){
	g_autoptr(GPtrArray) standing = NULL;
	LfEntity *player;
	guint i;

	g_return_if_fail(LF_IS_REVENANTS(self));

	if (!isfinite(delta) || delta <= 0.0 || is_loading(self))
		return;
	player = player_of(self);
	lf_revenants_arc_tick(self, delta);
	if (self->pending_id != 0)
		run_pending(self);
	if (self->allies->len > 0)
		drop_allies(self, FALSE);
	run_flights(self, player, delta);

	/* --- the standing and kneeling: taunts, the choice --- */
	standing = g_ptr_array_new_with_free_func((GDestroyNotify)lf_revenant_unref);
	for (i = 0; i < self->records->len; i++) {
		LfRevenant *revenant;

		revenant = (LfRevenant *)g_ptr_array_index(self->records, i);
		if (revenant->state == LF_REVENANT_STATE_OUT || revenant->state == LF_REVENANT_STATE_YIELDED)
			g_ptr_array_add(standing, lf_revenant_ref(revenant));
	}
	for (i = 0; i < standing->len; i++) {
		LfRevenant *revenant;
		LfEnemy *enemy;
		Link *link;

		revenant = (LfRevenant *)g_ptr_array_index(standing, i);
		enemy = standing_enemy(self, revenant);
		if (enemy == NULL)
			continue;
		if (revenant->state == LF_REVENANT_STATE_YIELDED) {
			run_kneeling(self, revenant, enemy, player, delta);
			continue;
		}
		link = link_of(enemy);
		if (!link->taunted && player != NULL && !lf_entity_is_dead(player) &&
		    !lf_revenants_is_fleeing(enemy)) {
			gfloat distance;
			gboolean seen;

			distance = distance_between(LF_ENTITY(enemy), player);
			seen = distance <= 10.0f ||
			       (lf_enemy_get_ai(enemy) != NULL && lf_enemy_ai_is_target_in_sight(lf_enemy_get_ai(enemy)));
			if (distance <= LF_REVENANT_TAUNT_DISTANCE && seen) {
				g_autofree gchar *name = NULL;
				g_autofree gchar *line = NULL;

				link->taunted = TRUE;
				name = player_first_name(self);
				line = lf_revenant_make_taunt(revenant, name);
				g_signal_emit(self, signals[SIGNAL_TAUNTED], 0, revenant, enemy, line);
			}
		}
	}
}

static gboolean
on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	lf_revenants_update(LF_REVENANTS(user_data), lf_hook_event_get_double(event, "delta", 0.0));
	return FALSE;
}

/* the standing ones not found where they stood are lost: due again later */
static void
release_lost(LfRevenants *self)
{
	guint64 now;
	guint i;

	now = now_of(self);
	for (i = 0; i < self->records->len; i++) {
		LfRevenant *revenant;

		revenant = (LfRevenant *)g_ptr_array_index(self->records, i);
		if (revenant->state != LF_REVENANT_STATE_OUT && revenant->state != LF_REVENANT_STATE_YIELDED)
			continue;
		if (standing_enemy(self, revenant) != NULL)
			continue;
		revenant->state = LF_REVENANT_STATE_BIDING;
		revenant->due = MAX(revenant->due, now + LF_REVENANT_LOST_SECONDS);
		unlink_enemy(revenant, NULL);
		touch(self, revenant);
	}
}

static gboolean
on_space_changed(
	LfHookEvent *event,
	gpointer     user_data
){
	LfRevenants *self;
	LfRevenant *revenant;

	(void)event;
	self = LF_REVENANTS(user_data);
	self->pending_id = 0;
	if (is_loading(self))
		return FALSE;
	release_lost(self);
	/* --- its lair: it always stands there --- */
	if (!lf_revenants_is_enabled(self))
		return FALSE;
	revenant = lair_revenant(self);
	if (revenant != NULL) {
		self->pending_id = revenant->id;
		self->pending_lair = TRUE;
	}
	return FALSE;
}

/* =========================================================================
 * Saved state
 * ========================================================================= */

/* the ledger's state; @for_file writes standing ones as biding */
static GVariant *
build_state(
	LfRevenants *self,
	gboolean     for_file
){
	GVariantBuilder records;
	GVariantBuilder forgotten;
	GVariantBuilder builder;
	guint64 now;
	guint i;

	now = now_of(self);
	g_variant_builder_init(&records, G_VARIANT_TYPE("av"));
	for (i = 0; i < self->records->len; i++) {
		/* lf_revenant_save_state() is transfer full (sunk): the builder
		 * takes a reference of its own, this one is dropped */
		g_autoptr(GVariant) record = NULL;
		LfRevenant *revenant;

		revenant = (LfRevenant *)g_ptr_array_index(self->records, i);
		if (for_file && (revenant->state == LF_REVENANT_STATE_OUT ||
		                 revenant->state == LF_REVENANT_STATE_YIELDED)) {
			g_autoptr(LfRevenant) copy = NULL;

			copy = lf_revenant_copy(revenant);
			copy->state = LF_REVENANT_STATE_BIDING;
			copy->due = MAX(copy->due, now + LF_REVENANT_LOST_SECONDS);
			copy->load_id = 0;
			g_clear_pointer(&copy->space_key, g_free);
			record = lf_revenant_save_state(copy);
		} else {
			record = lf_revenant_save_state(revenant);
		}
		g_variant_builder_add(&records, "v", record);
	}
	g_variant_builder_init(&forgotten, G_VARIANT_TYPE("au"));
	for (i = 0; i < self->forgotten->len; i++)
		g_variant_builder_add(&forgotten, "u", g_array_index(self->forgotten, guint, i));
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "ledger-id", g_variant_new_string(self->ledger_id));
	g_variant_builder_add(&builder, "{sv}", "character", g_variant_new_string(self->character));
	g_variant_builder_add(&builder, "{sv}", "next-id", g_variant_new_uint32(self->next_id));
	g_variant_builder_add(&builder, "{sv}", "revision", g_variant_new_uint32(self->revision));
	g_variant_builder_add(&builder, "{sv}", "forgotten", g_variant_builder_end(&forgotten));
	g_variant_builder_add(&builder, "{sv}", "records", g_variant_builder_end(&records));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

GVariant *
lf_revenants_save_state(LfRevenants *self)
{
	g_return_val_if_fail(LF_IS_REVENANTS(self), NULL);
	return build_state(self, FALSE);
}

/* a parsed ledger, before it is applied */
typedef struct {
	gchar     *ledger_id;
	gchar     *character;
	guint      next_id;
	guint      revision;
	GPtrArray *records;
	GArray    *forgotten;
} Parsed;

static void
parsed_clear(Parsed *parsed)
{
	g_clear_pointer(&parsed->ledger_id, g_free);
	g_clear_pointer(&parsed->character, g_free);
	g_clear_pointer(&parsed->records, g_ptr_array_unref);
	g_clear_pointer(&parsed->forgotten, g_array_unref);
}

static gboolean
is_ledger_id(const gchar *id)
{
	gsize i;

	if (id == NULL || id[0] == '\0' || strlen(id) > 32)
		return FALSE;
	for (i = 0; id[i] != '\0'; i++)
		if (!g_ascii_isxdigit(id[i]))
			return FALSE;
	return TRUE;
}

static gboolean
parse_state(
	GVariant  *state,
	Parsed    *out,
	GError   **error
){
	g_autoptr(GVariant) records = NULL;
	g_autoptr(GVariant) forgotten = NULL;
	const gchar *text;
	GVariantIter iter;
	GVariant *child;
	guint id;

	memset(out, 0, sizeof(*out));
	if (state == NULL || !g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "revenants: the ledger is not a dictionary");
		return FALSE;
	}
	if (!g_variant_lookup(state, "ledger-id", "&s", &text) || !is_ledger_id(text)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "revenants: \"ledger-id\" is missing or not hex");
		return FALSE;
	}
	out->ledger_id = g_strdup(text);
	out->character = g_strdup(g_variant_lookup(state, "character", "&s", &text) ? text : "");
	if (!g_variant_lookup(state, "next-id", "u", &out->next_id) || out->next_id == 0 ||
	    !g_variant_lookup(state, "revision", "u", &out->revision)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "revenants: \"next-id\" or \"revision\" is missing");
		parsed_clear(out);
		return FALSE;
	}
	out->records = g_ptr_array_new_with_free_func((GDestroyNotify)lf_revenant_unref);
	out->forgotten = g_array_new(FALSE, FALSE, sizeof(guint));
	forgotten = g_variant_lookup_value(state, "forgotten", G_VARIANT_TYPE("au"));
	if (forgotten != NULL) {
		g_variant_iter_init(&iter, forgotten);
		while (g_variant_iter_next(&iter, "u", &id))
			add_forgotten(out->forgotten, id);
	}
	records = g_variant_lookup_value(state, "records", G_VARIANT_TYPE("av"));
	if (records == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "revenants: \"records\" is missing");
		parsed_clear(out);
		return FALSE;
	}
	g_variant_iter_init(&iter, records);
	while (g_variant_iter_next(&iter, "v", &child)) {
		g_autoptr(GVariant) value = child;
		LfRevenant *revenant;
		guint k;

		revenant = lf_revenant_new_from_state(value, error);
		if (revenant == NULL) {
			parsed_clear(out);
			return FALSE;
		}
		for (k = 0; k < out->records->len; k++) {
			if (((LfRevenant *)g_ptr_array_index(out->records, k))->id == revenant->id) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "revenants: record %u twice",
				            revenant->id);
				lf_revenant_unref(revenant);
				parsed_clear(out);
				return FALSE;
			}
		}
		if (revenant->id >= out->next_id) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "revenants: record %u past next-id %u",
			            revenant->id, out->next_id);
			lf_revenant_unref(revenant);
			parsed_clear(out);
			return FALSE;
		}
		g_ptr_array_add(out->records, revenant);
	}
	return TRUE;
}

/* folds @other into @base: per id the higher revision (the tie keeps
 * @base), forgotten ids dropped from both */
static void
merge_parsed(
	Parsed    *base,
	GPtrArray *other_records,
	GArray    *other_forgotten,
	guint      other_next_id,
	guint      other_revision
){
	guint i;

	for (i = 0; i < other_forgotten->len; i++)
		add_forgotten(base->forgotten, g_array_index(other_forgotten, guint, i));
	for (i = 0; i < other_records->len; i++) {
		LfRevenant *theirs;
		gboolean found;
		guint k;

		theirs = (LfRevenant *)g_ptr_array_index(other_records, i);
		found = FALSE;
		for (k = 0; k < base->records->len; k++) {
			LfRevenant *ours;

			ours = (LfRevenant *)g_ptr_array_index(base->records, k);
			if (ours->id != theirs->id)
				continue;
			found = TRUE;
			if (theirs->revision > ours->revision) {
				g_ptr_array_index(base->records, k) = lf_revenant_copy(theirs);
				lf_revenant_unref(ours);
			}
			break;
		}
		if (!found)
			g_ptr_array_add(base->records, lf_revenant_copy(theirs));
	}
	i = base->records->len;
	while (i-- > 0)
		if (is_forgotten(base->forgotten, ((LfRevenant *)g_ptr_array_index(base->records, i))->id))
			g_ptr_array_remove_index(base->records, i);
	base->next_id = MAX(base->next_id, other_next_id);
	base->revision = MAX(base->revision, other_revision);
	prune_ended(base->records, base->forgotten);
}

/* the parsed ledger replaces the held one */
static void
apply_parsed(
	LfRevenants *self,
	Parsed      *parsed
){
	g_free(self->ledger_id);
	self->ledger_id = g_steal_pointer(&parsed->ledger_id);
	g_free(self->character);
	self->character = g_steal_pointer(&parsed->character);
	self->next_id = parsed->next_id;
	self->revision = parsed->revision;
	g_ptr_array_unref(self->records);
	self->records = g_steal_pointer(&parsed->records);
	g_array_unref(self->forgotten);
	self->forgotten = g_steal_pointer(&parsed->forgotten);
	self->pending_id = 0;
	parsed_clear(parsed);
}

gboolean
lf_revenants_restore_state(
	LfRevenants  *self,
	GVariant     *state,
	GError      **error
){
	Parsed parsed;

	g_return_val_if_fail(LF_IS_REVENANTS(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!parse_state(state, &parsed, error))
		return FALSE;
	/* the same ledger held now (a death since that save): nothing newer is lost */
	if (g_strcmp0(parsed.ledger_id, self->ledger_id) == 0)
		merge_parsed(&parsed, self->records, self->forgotten, self->next_id, self->revision);
	apply_parsed(self, &parsed);
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
	return TRUE;
}

void
lf_revenants_clear(
	LfRevenants *self,
	const gchar *character
){
	g_return_if_fail(LF_IS_REVENANTS(self));

	g_free(self->ledger_id);
	self->ledger_id = new_ledger_id();
	g_free(self->character);
	self->character = g_strdup(character != NULL ? character : "");
	self->next_id = 1;
	self->revision = 0;
	g_ptr_array_set_size(self->records, 0);
	g_array_set_size(self->forgotten, 0);
	self->pending_id = 0;
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

/* =========================================================================
 * The ledger file
 * ========================================================================= */

void
lf_revenants_set_directory(
	LfRevenants *self,
	const gchar *directory
){
	g_return_if_fail(LF_IS_REVENANTS(self));

	g_free(self->directory);
	self->directory = g_strdup(directory);
}

gchar *
lf_revenants_get_file(LfRevenants *self)
{
	g_autofree gchar *name = NULL;

	g_return_val_if_fail(LF_IS_REVENANTS(self), NULL);

	if (self->directory == NULL)
		return NULL;
	name = g_strdup_printf("%s.yaml", self->ledger_id);
	return g_build_filename(self->directory, name, NULL);
}

gboolean
lf_revenants_write_file(
	LfRevenants  *self,
	GError      **error
){
	g_autoptr(GVariant) state = NULL;
	g_autoptr(YamlMapping) root = NULL;
	g_autoptr(YamlNode) node = NULL;
	g_autoptr(YamlGenerator) generator = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *printed = NULL;
	g_autofree gchar *data = NULL;
	gsize length;

	g_return_val_if_fail(LF_IS_REVENANTS(self), FALSE);

	path = lf_revenants_get_file(self);
	if (path == NULL)
		return TRUE;
	state = build_state(self, TRUE);
	printed = g_variant_print(state, TRUE);
	root = yaml_mapping_new();
	yaml_mapping_set_int_member(root, "version", LF_REVENANTS_FILE_VERSION);
	yaml_mapping_set_string_member(root, "ledger-id", self->ledger_id);
	yaml_mapping_set_string_member(root, "character", self->character);
	yaml_mapping_set_string_member(root, "type", "a{sv}");
	yaml_mapping_set_string_member(root, "state", printed);
	node = yaml_node_new_mapping(root);
	generator = yaml_generator_new();
	yaml_generator_set_root(generator, node);
	data = yaml_generator_to_data(generator, &length, error);
	if (data == NULL)
		return FALSE;
	if (g_mkdir_with_parents(self->directory, 0700) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "cannot create %s", self->directory);
		return FALSE;
	}
	return g_file_set_contents(path, data, (gssize)length, error);
}

gboolean
lf_revenants_merge_file(
	LfRevenants  *self,
	GError      **error
){
	g_autoptr(YamlParser) parser = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GError) local = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	Parsed held;
	Parsed file;
	YamlMapping *root;
	YamlNode *node;
	gsize length;

	g_return_val_if_fail(LF_IS_REVENANTS(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	path = lf_revenants_get_file(self);
	if (path == NULL)
		return TRUE;
	if (!g_file_get_contents(path, &text, &length, &local)) {
		if (g_error_matches(local, G_FILE_ERROR, G_FILE_ERROR_NOENT))
			return TRUE;
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", path, local->message);
		return FALSE;
	}

	/* --- the whole file is read and checked before anything changes --- */
	parser = yaml_parser_new();
	if (!yaml_parser_load_from_data(parser, text, (gssize)length, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: %s", path, local->message);
		return FALSE;
	}
	node = yaml_parser_get_root(parser);
	if (node == NULL || yaml_node_get_node_type(node) != YAML_NODE_MAPPING) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: expected a mapping", path);
		return FALSE;
	}
	root = yaml_node_get_mapping(node);
	if (!yaml_mapping_has_member(root, "version") ||
	    yaml_mapping_get_int_member(root, "version") != LF_REVENANTS_FILE_VERSION) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNKNOWN_VERSION, "%s: not a version %d ledger", path,
		            LF_REVENANTS_FILE_VERSION);
		return FALSE;
	}
	if (!yaml_mapping_has_member(root, "state") || yaml_mapping_get_string_member(root, "state") == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: no \"state\"", path);
		return FALSE;
	}
	state = g_variant_parse(G_VARIANT_TYPE_VARDICT, yaml_mapping_get_string_member(root, "state"), NULL, NULL,
	                        &local);
	if (state == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: %s", path, local->message);
		return FALSE;
	}
	if (!parse_state(state, &file, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: %s", path, local->message);
		return FALSE;
	}
	if (g_strcmp0(file.ledger_id, self->ledger_id) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: the file holds ledger %s", path,
		            file.ledger_id);
		parsed_clear(&file);
		return FALSE;
	}

	/* --- the held ledger, with the file folded in --- */
	memset(&held, 0, sizeof(held));
	held.ledger_id = g_strdup(self->ledger_id);
	held.character = g_strdup(self->character);
	held.next_id = self->next_id;
	held.revision = self->revision;
	held.records = g_ptr_array_new_with_free_func((GDestroyNotify)lf_revenant_unref);
	{
		guint i;

		for (i = 0; i < self->records->len; i++)
			g_ptr_array_add(held.records, lf_revenant_ref((LfRevenant *)g_ptr_array_index(self->records, i)));
	}
	held.forgotten = g_array_copy(self->forgotten);
	merge_parsed(&held, file.records, file.forgotten, file.next_id, file.revision);
	parsed_clear(&file);
	apply_parsed(self, &held);
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
	return TRUE;
}

/* =========================================================================
 * Session hooks: a new game, the save section, a load
 * ========================================================================= */

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	lf_revenants_clear(LF_REVENANTS(user_data), lf_hook_event_get_string(event, "character-name"));
	return FALSE;
}

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	LfRevenants *self;

	(void)error;
	self = LF_REVENANTS(user_data);
	/* a ledger of an unnamed character takes the player's name now */
	if (self->character[0] == '\0' && player_of(self) != NULL && lf_entity_get_name(player_of(self)) != NULL) {
		g_free(self->character);
		self->character = g_strdup(lf_entity_get_name(player_of(self)));
	}
	return lf_revenants_save_state(self);
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GError) local = NULL;
	LfRevenants *self;

	(void)error;
	self = LF_REVENANTS(user_data);
	/* a broken ledger costs the feuds, never the character */
	if (!lf_revenants_restore_state(self, state, &local)) {
		g_message("revenants: save section skipped: %s", local->message);
		return TRUE;
	}
	self->section_loaded = TRUE;
	return TRUE;
}

/* after a load: the ledger of a save without one, the file, the links */
static gboolean
on_load(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autoptr(GError) error = NULL;
	LfRevenants *self;
	LfEntityManager *entities;
	const gchar *name;
	guint i;

	(void)event;
	self = LF_REVENANTS(user_data);
	name = player_of(self) != NULL ? lf_entity_get_name(player_of(self)) : NULL;
	if (!self->section_loaded) {
		/* an older save: the same character keeps the ledger it has */
		if (self->character[0] == '\0' && self->records->len == 0) {
			g_free(self->character);
			self->character = g_strdup(name != NULL ? name : "");
		} else if (g_strcmp0(self->character, name != NULL ? name : "") != 0) {
			lf_revenants_clear(self, name);
		}
	}
	self->section_loaded = FALSE;
	if (!lf_revenants_merge_file(self, &error))
		g_message("revenants: the ledger file was not merged: %s", error->message);

	/* --- the standing ones relinked to their foes, the rest lost --- */
	entities = entities_of(self);
	for (i = 0; entities != NULL && i < self->records->len; i++) {
		g_autofree gchar *key = NULL;
		LfRevenant *revenant;
		LfEntity *entity;

		revenant = (LfRevenant *)g_ptr_array_index(self->records, i);
		if ((revenant->state != LF_REVENANT_STATE_OUT && revenant->state != LF_REVENANT_STATE_YIELDED) ||
		    revenant->load_id == 0)
			continue;
		key = space_key_of(self);
		entity = lf_entity_manager_find(entities, revenant->load_id);
		if (entity == NULL || !LF_IS_ENEMY(entity) || lf_entity_is_dead(entity) ||
		    g_strcmp0(key, revenant->space_key) != 0)
			continue;
		link_enemy(self, revenant, LF_ENEMY(entity));
		link_of(LF_ENEMY(entity))->taunted = TRUE;
		revenant->state = LF_REVENANT_STATE_OUT;
		lf_enemy_set_hostile(LF_ENEMY(entity), TRUE);
	}
	release_lost(self);
	for (i = 0; i < self->records->len; i++)
		sync_pin(self, (LfRevenant *)g_ptr_array_index(self->records, i));
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
	return FALSE;
}

/* =========================================================================
 * Attach
 * ========================================================================= */

static guint
connect_hook(
	LfRevenants *self,
	LfHookPoint  point,
	LfHookFunc   func,
	gint         priority
){
	return lf_hook_bus_connect_full(self->hooks, point, LF_REVENANTS_HOOK_OWNER, func, self, NULL, priority);
}

LfRevenants *
lf_revenants_attach(LfSession *session)
{
	g_autofree gchar *directory = NULL;
	LfRevenants *self;
	LfSaveGame *save;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_revenants_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfRevenants *)g_object_new(LF_TYPE_REVENANTS, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), REVENANTS_DATA_KEY, self, g_object_unref);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->hook_ids[HOOK_SPAWNED] = connect_hook(self, LF_HOOK_ENTITY_SPAWNED, on_spawned, SPAWN_PRIORITY);
		self->hook_ids[HOOK_DAMAGE] = connect_hook(self, LF_HOOK_DAMAGE, on_damage, DAMAGE_PRIORITY);
		self->hook_ids[HOOK_DAMAGE_APPLIED] = connect_hook(self, LF_HOOK_DAMAGE_APPLIED, on_damage_applied, 0);
		self->hook_ids[HOOK_DIED] = connect_hook(self, LF_HOOK_ENTITY_DIED, on_died, 0);
		self->hook_ids[HOOK_PLAYER_DIED] = connect_hook(self, LF_HOOK_PLAYER_DIED, on_player_died,
		                                                LF_HOOK_PRIORITY_EARLY);
		self->hook_ids[HOOK_SPACE_CHANGED] = connect_hook(self, LF_HOOK_SPACE_CHANGED, on_space_changed, 0);
		self->hook_ids[HOOK_POST_UPDATE] = connect_hook(self, LF_HOOK_POST_UPDATE, on_post_update, 0);
		self->hook_ids[HOOK_NEW_GAME] = connect_hook(self, LF_HOOK_NEW_GAME, on_new_game, -90);
		self->hook_ids[HOOK_LOAD] = connect_hook(self, LF_HOOK_LOAD, on_load, -90);
		/* G9: the later arc (lf-revenant-arc.c) */
		lf_revenants_arc_attach(self, self->hooks);
	}
	save = lf_session_get_save_game(session);
	if (save != NULL)
		lf_save_game_register_section(save, LF_REVENANTS_SAVE_SECTION, LF_SAVE_VERSION_REVENANTS,
		                              section_save, section_load, g_object_ref(self), g_object_unref);
	/* the ledger file: the active profile's data directory */
	directory = lf_profile_build_data_path(lf_profile_get_active(), FILE_DIRECTORY);
	lf_revenants_set_directory(self, directory);
	return self;
}

LfRevenants *
lf_revenants_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	return (LfRevenants *)g_object_get_data(G_OBJECT(session), REVENANTS_DATA_KEY);
}

LfSession *
lf_revenants_get_session(LfRevenants *self)
{
	g_return_val_if_fail(LF_IS_REVENANTS(self), NULL);

	return self->session;
}
