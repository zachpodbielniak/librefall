/*
 * lf-server-content.c - the realm's big content
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.4.  See lf-server-content.h and docs/bigcontent/server.org.
 */

#include "librefall.h"
#include "online/lf-server-world-private.h"
#include "bigcontent/lf-big-content-private.h"

#include <math.h>
#include <string.h>

/* what a run keeps after it ended, in real seconds, so a late message still finds it */
#define RUN_LINGER_SECONDS (30.0)

/* the most shared quests the realm keeps counts for */
#define SHARED_LIMIT (512u)

/* renown a respec costs for each point it gives back */
#define RESPEC_RENOWN_PER_POINT (2)

/* seconds between two harpoons of a player, and a serpent's linger once over */
#define SERPENT_LINGER_SECONDS (20.0)

/* real seconds between two words of the serpent's state to its room (the clients draw it) */
#define SERPENT_STATE_SECONDS (1.0)

/* metres a second the realm's serpent swims after the nearest sailor out of its reach, and the share
 * of its reach it closes to (the offline serpent's, lf-big-content-serpent.c) */
#define SERPENT_SWIM_SPEED (9.0)
#define SERPENT_CLOSE_TO (0.6)

typedef struct {
	gchar        *id;
	gchar        *kind;       /* "super" or "elite" */
	gchar        *def_id;
	gchar        *leader;
	GPtrArray    *members;    /* accounts, humans and bots */
	GHashTable   *locked;     /* accounts that get no reward (a lockout) */
	guint         serial;
	guint         size;
	gint          level;
	guint64       seed;
	guint         wing;
	guint         n_wings;
	guint         cleared;
	gboolean      done;
	gboolean      completed;
	gboolean      registered; /* M19 integration: its wings are the session source's */
	gint64        started_us;
	gdouble       linger;     /* real seconds left once done */
	GPtrArray    *rooms;      /* the room key of each wing */
	GArray       *keepers;    /* the keeper's foe id of each wing, 0 until its plan was made */
	gint          map_x;
	gint          map_y;
	LfGroupScale  scale;
	LfSuperWing  *elite_wing; /* an Elite Gate's synthesized wing */
} Run;

typedef struct {
	gchar    *grade;
	guint64   opened_at;      /* the realm clock second */
	guint64   closes_at;
} EliteGate;

typedef struct {
	gchar       *id;
	gchar       *template_id;
	gchar       *title;
	gint         region;
	guint        goal;
	guint        progress;
	guint64      expires;
	gboolean     completed;
	guint        gold;        /* the template's gold rewards */
	GHashTable  *given;       /* account -> count */
} SharedQuest;

/* the realm's room source while runs exist: run rooms are ours, the others the inner source's */
#define LF_TYPE_SERVER_CONTENT_SOURCE (lf_server_content_source_get_type())
G_DECLARE_FINAL_TYPE(LfServerContentSource, lf_server_content_source, LF, SERVER_CONTENT_SOURCE, GObject)

struct _LfServerContentSource {
	GObject             parent_instance;
	LfServerContent    *content;    /* borrowed */
	LfServerRoomSource *inner;
};

static void lf_server_content_source_iface_init(LfServerRoomSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(LfServerContentSource, lf_server_content_source, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_SERVER_ROOM_SOURCE, lf_server_content_source_iface_init))

struct _LfServerContent {
	GObject              parent_instance;

	LfServer            *server;
	LfServerWorld       *world;
	LfContentCatalogue  *catalogue;
	guint64              realm_seed;

	GPtrArray           *runs;           /* Run */
	guint                next_run;
	LfServerContentSource *source;

	GPtrArray           *elite_gates;    /* EliteGate */
	gboolean             scheduled;

	LfSerpentFight      *serpent;
	gchar               *serpent_room;
	gdouble              serpent_linger;
	gdouble              serpent_state_wait; /* until the next "serpent-state" */
	GHashTable          *harpoon_ready;  /* account -> gint64 (monotonic µs) */

	LfWorldQuests       *quests;
	GHashTable          *shared;         /* id -> SharedQuest */
	GHashTable          *claim_ready;    /* account -> gint64 (monotonic µs) */
	GHashTable          *claim_at;       /* the gaps unit G5: account -> ClaimSpot* (the last accepted claim's place) */
	GVariant            *refused;        /* a stored section it refused: written back as stored */
	gboolean             stopping;       /* the realm stops: players leaving keep their runs */
};

G_DEFINE_FINAL_TYPE(LfServerContent, lf_server_content, G_TYPE_OBJECT)

enum {
	SIGNAL_RUN_ENDED,
	SIGNAL_SERPENT_SLAIN,
	SIGNAL_QUEST_COMPLETED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* ------------------------------------------------------------------ */
/* Small helpers                                                      */

static LfServerConfig *
config_of(LfServerContent *self)
{
	return lf_server_get_config(self->server);
}

static guint64
clock_now(LfServerContent *self)
{
	return lf_server_world_get_world_seconds(self->world);
}

static guint64
mix64(guint64 x)
{
	x += 0x9e3779b97f4a7c15ULL;
	x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
	x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
	return x ^ (x >> 31);
}

static guint64
seed_of(
	LfServerContent *self,
	guint64          a,
	guint64          b
){
	return mix64(mix64(self->realm_seed ^ 0xb16c0ULL) ^ mix64(a + 0x7654321ULL) ^ (mix64(b) << 1));
}

static guint64
hash_string(const gchar *text)
{
	return (guint64)g_str_hash(text) * 2654435761ULL;
}

static void
send_content(
	LfServerContent *self,
	const gchar     *account,
	const gchar     *name,
	const gchar     *text,
	gint             number
){
	lf_server_send_to(self->server, account, LF_ONLINE_OPCODE_WORLD_EVENT,
	               g_variant_new("(ytssi)", (guint8)LF_WORLD_EVENT_CONTENT, (guint64)0, name, text,
	                             (gint32)number));
}

static void send_line(LfServerContent *self, const gchar *account, const gchar *format, ...) G_GNUC_PRINTF(3, 4);

static void
send_line(
	LfServerContent *self,
	const gchar     *account,
	const gchar     *format,
	...
){
	g_autofree gchar *text = NULL;
	va_list args;

	va_start(args, format);
	text = g_strdup_vprintf(format, args);
	va_end(args);
	/* a line is at most the event's text */
	if (strlen(text) > 1000)
		text[1000] = '\0';
	send_content(self, account, "line", text, 0);
}

static gboolean
is_bot(
	LfServerContent *self,
	const gchar     *account
){
	return lf_server_is_player_bot(self->server, account);
}

static gboolean
playing(
	LfServerContent *self,
	const gchar     *account
){
	return lf_server_get_player_room(self->server, account) != NULL;
}

/* the level of a playing realm character, 1 without one */
static gint
level_of(
	LfServerContent *self,
	const gchar     *account
){
	LfServerVitals vitals;

	if (!lf_server_world_get_vitals(self->world, account, &vitals))
		return 1;
	return (gint)MAX(vitals.level, 1u);
}

gboolean
lf_server_content_is_enabled(LfServerContent *self)
{
	g_return_val_if_fail(LF_IS_SERVER_CONTENT(self), FALSE);
	return lf_server_config_get_content_enabled(config_of(self));
}

void
lf_shared_quest_info_free(LfSharedQuestInfo *info)
{
	if (info == NULL)
		return;
	g_free(info->id);
	g_free(info->template_id);
	g_free(info->title);
	g_free(info);
}

/* ------------------------------------------------------------------ */
/* Runs                                                               */

static void
run_free(gpointer data)
{
	Run *run;

	run = (Run *)data;
	g_free(run->id);
	g_free(run->kind);
	g_free(run->def_id);
	g_free(run->leader);
	g_ptr_array_unref(run->members);
	g_hash_table_unref(run->locked);
	g_ptr_array_unref(run->rooms);
	g_array_unref(run->keepers);
	lf_super_wing_free(run->elite_wing);
	g_free(run);
}

static Run *
run_find(
	LfServerContent *self,
	const gchar     *id
){
	guint i;

	if (id == NULL)
		return NULL;
	for (i = 0; i < self->runs->len; i++) {
		Run *run;

		run = (Run *)g_ptr_array_index(self->runs, i);
		if (g_strcmp0(run->id, id) == 0)
			return run;
	}
	return NULL;
}

/* the run an account is a member of (one not done) */
static Run *
run_of_account(
	LfServerContent *self,
	const gchar     *account
){
	guint i;
	guint j;

	for (i = 0; i < self->runs->len; i++) {
		Run *run;

		run = (Run *)g_ptr_array_index(self->runs, i);
		if (run->done)
			continue;
		for (j = 0; j < run->members->len; j++) {
			if (g_strcmp0((const gchar *)g_ptr_array_index(run->members, j), account) == 0)
				return run;
		}
	}
	return NULL;
}

/* the run (not done) whose current wing is the room @key, and that wing */
static Run *
run_of_room(
	LfServerContent *self,
	const gchar     *key,
	guint           *out_wing
){
	guint i;
	guint w;

	if (key == NULL)
		return NULL;
	for (i = 0; i < self->runs->len; i++) {
		Run *run;

		run = (Run *)g_ptr_array_index(self->runs, i);
		for (w = 0; w < run->rooms->len; w++) {
			if (g_strcmp0((const gchar *)g_ptr_array_index(run->rooms, w), key) == 0) {
				if (out_wing != NULL)
					*out_wing = w;
				return run;
			}
		}
	}
	return NULL;
}

static const LfSuperWing *
wing_of(
	LfServerContent *self,
	Run             *run,
	guint            wing
){
	const LfSuperDungeonDef *def;

	if (run->elite_wing != NULL)
		return run->elite_wing;
	def = lf_content_catalogue_find_super_dungeon(self->catalogue, run->def_id);
	return def != NULL && wing < def->wings->len ? (const LfSuperWing *)g_ptr_array_index(def->wings, wing) : NULL;
}

static gchar *
wing_tag(
	const Run *run,
	guint      wing
){
	return g_strdup_printf("%s-%u-%u", g_strcmp0(run->kind, "elite") == 0 ? "eg" : "sd", run->serial, wing + 1);
}

guint32
lf_server_content_wing_seed(
	LfServerContent *self,
	const gchar     *run_id,
	guint            wing
){
	Run *run;

	g_return_val_if_fail(LF_IS_SERVER_CONTENT(self), 0);

	run = run_find(self, run_id);
	if (run == NULL)
		return 0;
	return (guint32)(mix64(run->seed ^ ((guint64)wing + 1) * 0x9e3779b1ULL) & 0xffffffffu);
}

/* the "run-enter" event for a wing */
static void
announce_wing(
	LfServerContent *self,
	Run             *run,
	guint            wing
){
	g_autofree gchar *tag = NULL;
	g_autofree gchar *text = NULL;
	guint i;

	tag = wing_tag(run, wing);
	text = g_strdup_printf("run=%s;kind=%s;def=%s;wing=%u;room=%s;tag=%s;seed=%u;x=%d;y=%d;level=%d;size=%u", run->id,
	                       run->kind, run->def_id, wing, (const gchar *)g_ptr_array_index(run->rooms, wing), tag,
	                       (guint)lf_server_content_wing_seed(self, run->id, wing), run->map_x, run->map_y, run->level,
	                       run->size);
	for (i = 0; i < run->members->len; i++) {
		const gchar *member;

		member = (const gchar *)g_ptr_array_index(run->members, i);
		if (!is_bot(self, member))
			send_content(self, member, "run-enter", text, (gint)wing);
	}
}

static void
end_run(
	LfServerContent *self,
	Run             *run,
	gboolean         completed,
	const gchar     *why
){
	LfServerSessionSource *session_source;
	guint i;

	if (run->done)
		return;
	run->done = TRUE;
	run->completed = completed;
	run->linger = RUN_LINGER_SECONDS;
	for (i = 0; i < run->members->len; i++) {
		const gchar *member;

		member = (const gchar *)g_ptr_array_index(run->members, i);
		if (!is_bot(self, member))
			send_content(self, member, "run-ended", why, completed ? 1 : 0);
	}
	/* the wings' dungeons are the realm's no longer */
	session_source = self->source != NULL && LF_IS_SERVER_SESSION_SOURCE(self->source->inner)
	                 ? LF_SERVER_SESSION_SOURCE(self->source->inner) : NULL;
	for (i = 0; session_source != NULL && i < run->rooms->len; i++)
		lf_server_session_source_remove_custom_dungeon(session_source, (const gchar *)g_ptr_array_index(run->rooms, i));
	g_signal_emit(self, signals[SIGNAL_RUN_ENDED], 0, run->id, completed);
}

/* members of a run that are people */
static guint
count_humans(
	LfServerContent *self,
	Run             *run
){
	guint count;
	guint i;

	count = 0;
	for (i = 0; i < run->members->len; i++)
		if (!is_bot(self, (const gchar *)g_ptr_array_index(run->members, i)))
			count++;
	return count;
}

/* ------------------------------------------------------------------ */
/* The room source and the plans                                      */

static GVariant *
empty_plan(void)
{
	return g_variant_ref_sink(g_variant_new_array(G_VARIANT_TYPE("{sv}"), NULL, 0));
}

/* foes, in rows, for a world that has no geometry to give */
static GVariant *
synthetic_plan(
	Run               *run,
	const LfSuperWing *wing
){
	GVariantBuilder foes;
	GVariantDict plan;
	guint count;
	guint i;

	count = wing->blocks * 3;
	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < count; i++) {
		GVariantDict foe;
		gint mobile;

		mobile = g_array_index(wing->roster, gint, i % wing->roster->len);
		g_variant_dict_init(&foe, NULL);
		g_variant_dict_insert(&foe, "id", "u", (guint32)(i + 1));
		g_variant_dict_insert(&foe, "name", "s", "Dungeon denizen");
		g_variant_dict_insert(&foe, "mobile", "i", (gint32)mobile);
		g_variant_dict_insert(&foe, "level", "u", (guint32)MAX(run->level, 1));
		g_variant_dict_insert(&foe, "health", "u", (guint32)(12 + 6 * MAX(run->level, 1)));
		g_variant_dict_insert(&foe, "damage-min", "u", (guint32)(1 + run->level / 3));
		g_variant_dict_insert(&foe, "damage-max", "u", (guint32)(3 + run->level / 2));
		g_variant_dict_insert(&foe, "armor", "u", (guint32)10);
		g_variant_dict_insert(&foe, "x", "d", (gdouble)(i % 4) * 3.0 - 4.5);
		g_variant_dict_insert(&foe, "y", "d", 0.0);
		g_variant_dict_insert(&foe, "z", "d", 12.0 + (gdouble)(i / 4) * 5.0);
		g_variant_dict_insert(&foe, "gold", "u", (guint32)0);
		g_variant_dict_insert_value(&foe, "items", g_variant_new_array(G_VARIANT_TYPE("(syuay)"), NULL, 0));
		g_variant_builder_add_value(&foes, g_variant_dict_end(&foe));
	}
	g_variant_dict_init(&plan, NULL);
	g_variant_dict_insert_value(&plan, "foes", g_variant_builder_end(&foes));
	g_variant_dict_insert_value(&plan, "doors", g_variant_new_array(G_VARIANT_TYPE("a{sv}"), NULL, 0));
	g_variant_dict_insert_value(&plan, "containers", g_variant_new_array(G_VARIANT_TYPE("a{sv}"), NULL, 0));
	g_variant_dict_insert_value(&plan, "spawn", g_variant_new("(ddd)", 0.0, 0.0, 0.0));
	return g_variant_ref_sink(g_variant_dict_end(&plan));
}

/* the reward's gear on the last keeper's body: from the session source when
 * the realm has one, a piece or two or three for the group's size */
static GVariant *
keeper_items(
	LfServerContent  *self,
	Run              *run,
	const LfContentReward *reward
){
	GVariantBuilder items;
	LfServerSessionSource *session_source;
	gint tier;
	guint pieces;
	guint i;

	g_variant_builder_init(&items, G_VARIANT_TYPE("a(syuay)"));
	session_source = self->source != NULL && LF_IS_SERVER_SESSION_SOURCE(self->source->inner)
	                 ? LF_SERVER_SESSION_SOURCE(self->source->inner) : NULL;
	if (session_source == NULL)
		return g_variant_builder_end(&items);
	tier = MIN(reward->tier + (gint)lf_group_scale_tier_bonus(run->size), (gint)LF_ITEM_TIER_LEGENDARY);
	pieces = 1 + (run->size >= 5 ? 1 : 0) + (run->size >= 10 ? 1 : 0);
	for (i = 0; i < pieces; i++) {
		g_autoptr(GVariant) rolled = NULL;
		GVariantIter iter;
		GVariant *child;

		rolled = g_variant_ref_sink(lf_server_session_source_roll_item(session_source, tier, run->level,
		                                                               mix64(run->seed + i)));
		if (rolled == NULL)
			continue;
		g_variant_iter_init(&iter, rolled);
		while ((child = g_variant_iter_next_value(&iter)) != NULL) {
			g_variant_builder_add_value(&items, child);
			g_variant_unref(child);
		}
	}
	return g_variant_builder_end(&items);
}

/* the plan of a run's wing: the base plan scaled for the group, with its keeper */
static GVariant *
build_wing_plan(
	LfServerContent  *self,
	Run              *run,
	guint             wing,
	const gchar      *key,
	GError          **error
){
	g_autoptr(GVariant) base = NULL;
	g_autoptr(GVariant) foes_value = NULL;
	g_autoptr(GPtrArray) foes = NULL;
	const LfSuperWing *wing_def;
	const LfContentReward *reward;
	const LfSuperDungeonDef *super;
	const LfEliteGateDef *elite;
	GVariantDict plan;
	GVariantBuilder out;
	GVariantIter iter;
	GVariant *child;
	gdouble spawn[3] = { 0.0, 0.0, 0.0 };
	gdouble best;
	guint32 max_id;
	guint keeper;
	guint originals;
	guint target;
	guint i;
	gboolean last;

	wing_def = wing_of(self, run, wing);
	if (wing_def == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "the run %s has no wing %u", run->id, wing);
		return NULL;
	}
	super = run->elite_wing == NULL ? lf_content_catalogue_find_super_dungeon(self->catalogue, run->def_id) : NULL;
	elite = run->elite_wing != NULL ? lf_content_catalogue_find_elite_gate(self->catalogue, run->def_id) : NULL;
	reward = super != NULL ? &super->reward : (elite != NULL ? &elite->reward : NULL);
	last = wing + 1 == run->n_wings;

	/* 1. the base plan: the realm's own source for the wing's dungeon, or rows of foes */
	if (self->source != NULL && self->source->inner != NULL && LF_IS_SERVER_SESSION_SOURCE(self->source->inner))
		base = lf_server_room_source_build_plan(self->source->inner, key, error);
	else
		base = synthetic_plan(run, wing_def);
	if (base == NULL)
		return NULL;
	g_variant_dict_init(&plan, base);
	foes_value = g_variant_dict_lookup_value(&plan, "foes", G_VARIANT_TYPE("aa{sv}"));
	foes = g_ptr_array_new_with_free_func((GDestroyNotify)g_variant_dict_unref);
	max_id = 0;
	if (foes_value != NULL) {
		g_variant_iter_init(&iter, foes_value);
		while ((child = g_variant_iter_next_value(&iter)) != NULL) {
			guint32 id;

			if (g_variant_lookup(child, "id", "u", &id))
				max_id = MAX(max_id, id);
			g_ptr_array_add(foes, g_variant_dict_new(child));
			g_variant_unref(child);
		}
	}
	/* the doors' and containers' ids are taken too */
	{
		static const gchar *lists[] = { "doors", "containers" };
		guint l;

		for (l = 0; l < G_N_ELEMENTS(lists); l++) {
			g_autoptr(GVariant) list = NULL;

			list = g_variant_dict_lookup_value(&plan, lists[l], G_VARIANT_TYPE("aa{sv}"));
			if (list == NULL)
				continue;
			g_variant_iter_init(&iter, list);
			while ((child = g_variant_iter_next_value(&iter)) != NULL) {
				guint32 id;

				if (g_variant_lookup(child, "id", "u", &id))
					max_id = MAX(max_id, id);
				g_variant_unref(child);
			}
		}
	}
	(void)g_variant_dict_lookup(&plan, "spawn", "(ddd)", &spawn[0], &spawn[1], &spawn[2]);

	/* 2. the keeper: the foe farthest from the spawn, or a new one beside it */
	originals = foes->len;
	keeper = G_MAXUINT;
	best = -1.0;
	for (i = 0; i < originals; i++) {
		GVariantDict *foe;
		gdouble x;
		gdouble z;
		gdouble d;

		foe = (GVariantDict *)g_ptr_array_index(foes, i);
		x = 0.0;
		z = 0.0;
		(void)g_variant_dict_lookup(foe, "x", "d", &x);
		(void)g_variant_dict_lookup(foe, "z", "d", &z);
		d = hypot(x - spawn[0], z - spawn[2]);
		if (d > best) {
			best = d;
			keeper = i;
		}
	}
	if (keeper == G_MAXUINT) {
		GVariantDict *foe;

		foe = g_variant_dict_new(NULL);
		g_variant_dict_insert(foe, "id", "u", ++max_id);
		g_variant_dict_insert(foe, "health", "u", (guint32)(12 + 6 * MAX(run->level, 1)));
		g_variant_dict_insert(foe, "damage-min", "u", (guint32)(1 + run->level / 3));
		g_variant_dict_insert(foe, "damage-max", "u", (guint32)(3 + run->level / 2));
		g_variant_dict_insert(foe, "armor", "u", (guint32)10);
		g_variant_dict_insert(foe, "x", "d", spawn[0] + 8.0);
		g_variant_dict_insert(foe, "y", "d", spawn[1]);
		g_variant_dict_insert(foe, "z", "d", spawn[2] + 8.0);
		g_ptr_array_add(foes, foe);
		keeper = foes->len - 1;
		originals = foes->len;
	}

	/* 3. more foes for a bigger group: clones of the others, a ring about each */
	target = lf_group_scale_foe_count(originals - 1, &run->scale) + 1;
	target = MIN(target, 256u);
	for (i = 0; foes->len < target; i++) {
		GVariantDict *source;
		g_autoptr(GVariant) copy = NULL;
		GVariantDict *clone;
		guint pick;
		gdouble x;
		gdouble z;
		gdouble angle;

		if (originals <= 1)
			break;
		pick = i % (originals - 1);
		if (pick >= keeper)
			pick++;
		source = (GVariantDict *)g_ptr_array_index(foes, pick);
		copy = g_variant_ref_sink(g_variant_dict_end(source));
		/* g_variant_dict_end() consumed the dict: a fresh one stands in its place */
		g_ptr_array_index(foes, pick) = g_variant_dict_new(copy);
		g_variant_dict_unref(source);
		clone = g_variant_dict_new(copy);
		x = 0.0;
		z = 0.0;
		(void)g_variant_dict_lookup(clone, "x", "d", &x);
		(void)g_variant_dict_lookup(clone, "z", "d", &z);
		angle = (gdouble)(i + 1) * 2.399963;
		g_variant_dict_insert(clone, "id", "u", ++max_id);
		g_variant_dict_insert(clone, "x", "d", x + cos(angle) * (1.5 + (gdouble)(i % 4)));
		g_variant_dict_insert(clone, "z", "d", z + sin(angle) * (1.5 + (gdouble)(i % 4)));
		g_ptr_array_add(foes, clone);
	}

	/* 4. every foe's numbers for the group; the keeper's own */
	for (i = 0; i < foes->len; i++) {
		GVariantDict *foe;
		guint32 health;
		guint32 dmin;
		guint32 dmax;
		guint32 armor;
		gdouble health_factor;
		gdouble damage_factor;

		foe = (GVariantDict *)g_ptr_array_index(foes, i);
		health = 10;
		dmin = 1;
		dmax = 2;
		armor = 0;
		(void)g_variant_dict_lookup(foe, "health", "u", &health);
		(void)g_variant_dict_lookup(foe, "damage-min", "u", &dmin);
		(void)g_variant_dict_lookup(foe, "damage-max", "u", &dmax);
		(void)g_variant_dict_lookup(foe, "armor", "u", &armor);
		health_factor = run->scale.health;
		damage_factor = run->scale.damage;
		if (i == keeper) {
			health_factor *= wing_def->keeper_health;
			damage_factor *= wing_def->keeper_damage;
			armor = MIN(armor + 10u, 95u);
			g_variant_dict_insert(foe, "name", "s", wing_def->keeper_name);
			g_variant_dict_insert(foe, "mobile", "i", (gint32)wing_def->keeper_mobile);
			g_variant_dict_insert(foe, "armor", "u", armor);
		}
		health = (guint32)CLAMP(round((gdouble)health * health_factor), 1.0, 100000.0);
		dmin = (guint32)CLAMP(round((gdouble)dmin * damage_factor), 1.0, 1000.0);
		dmax = (guint32)CLAMP(round((gdouble)dmax * damage_factor), (gdouble)dmin, 1000.0);
		g_variant_dict_insert(foe, "health", "u", health);
		g_variant_dict_insert(foe, "damage-min", "u", dmin);
		g_variant_dict_insert(foe, "damage-max", "u", dmax);
		g_variant_dict_insert(foe, "level", "u", (guint32)MAX(run->level, 1));
	}

	/* 5. the keeper's body: gold on every wing, the gear on the last */
	{
		GVariantDict *foe;
		guint32 id;
		guint32 gold;

		foe = (GVariantDict *)g_ptr_array_index(foes, keeper);
		id = 0;
		(void)g_variant_dict_lookup(foe, "id", "u", &id);
		gold = reward != NULL ? (guint32)CLAMP(round((gdouble)reward->gold_per_level * (gdouble)run->level *
		                                              run->scale.loot / (last ? 3.0 : 8.0)), 0.0, 1000000.0) : 0;
		g_variant_dict_insert(foe, "gold", "u", gold);
		if (last && reward != NULL)
			g_variant_dict_insert_value(foe, "items", keeper_items(self, run, reward));
		while (run->keepers->len <= wing) {
			guint32 none;

			none = 0;
			g_array_append_val(run->keepers, none);
		}
		g_array_index(run->keepers, guint32, wing) = id;
	}

	/* 6. the plan: the base with the foes replaced */
	g_variant_builder_init(&out, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < foes->len; i++) {
		GVariantDict *foe;

		foe = (GVariantDict *)g_ptr_array_index(foes, i);
		g_variant_builder_add_value(&out, g_variant_dict_end(foe));
		g_ptr_array_index(foes, i) = g_variant_dict_new(NULL);
		g_variant_dict_unref(foe);
	}
	g_variant_dict_insert_value(&plan, "foes", g_variant_builder_end(&out));
	if (!g_variant_dict_contains(&plan, "spawn"))
		g_variant_dict_insert_value(&plan, "spawn", g_variant_new("(ddd)", 0.0, 0.0, 0.0));
	return g_variant_ref_sink(g_variant_dict_end(&plan));
}

static GVariant *
content_source_build_plan(
	LfServerRoomSource  *source,
	const gchar         *key,
	GError             **error
){
	LfServerContentSource *self;
	LfServerContent *content;
	Run *run;
	guint wing;

	self = LF_SERVER_CONTENT_SOURCE(source);
	content = self->content;
	run = content != NULL ? run_of_room(content, key, &wing) : NULL;
	if (run != NULL)
		return build_wing_plan(content, run, wing, key, error);
	if (self->inner == NULL)
		return empty_plan();
	return lf_server_room_source_build_plan(self->inner, key, error);
}

static void
lf_server_content_source_iface_init(LfServerRoomSourceInterface *iface)
{
	iface->build_plan = content_source_build_plan;
}

static void
lf_server_content_source_dispose(GObject *object)
{
	g_clear_object(&LF_SERVER_CONTENT_SOURCE(object)->inner);
	G_OBJECT_CLASS(lf_server_content_source_parent_class)->dispose(object);
}

static void
lf_server_content_source_class_init(LfServerContentSourceClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_server_content_source_dispose;
}

static void
lf_server_content_source_init(LfServerContentSource *self)
{
	(void)self;
}

/* our source stands in front of the realm's, now and whenever it was replaced */
static void
ensure_source(LfServerContent *self)
{
	LfServerRoomSource *current;

	current = lf_server_world_get_room_source(self->world);
	if (self->source != NULL && current == LF_SERVER_ROOM_SOURCE(self->source))
		return;
	g_clear_object(&self->source);
	self->source = (LfServerContentSource *)g_object_new(LF_TYPE_SERVER_CONTENT_SOURCE, NULL);
	self->source->content = self;
	self->source->inner = current != NULL ? (LfServerRoomSource *)g_object_ref(current) : NULL;
	lf_server_world_set_room_source(self->world, LF_SERVER_ROOM_SOURCE(self->source));
}

/* ------------------------------------------------------------------ */
/* Starting a run                                                     */

static const gchar *
lockout_key(
	const Run *run,
	GString   *scratch
){
	g_string_printf(scratch, "%s:%s", run->kind, run->def_id);
	return scratch->str;
}

/*
 * register_wings:
 * A realm with its own session (librefall-server with arena2) reads each
 * wing's dungeon from it: grown from Daggerfall's blocks by the run's
 * seed, registered as the wing room's custom dungeon.  Used when a run
 * starts and when a restarted realm resumes it (the same seed, the same
 * wings).
 */
static gboolean
register_wings(
	LfServerContent  *self,
	Run              *run,
	GError          **error
){
	LfServerSessionSource *session_source;
	guint i;

	ensure_source(self);
	session_source = self->source->inner != NULL && LF_IS_SERVER_SESSION_SOURCE(self->source->inner)
	                 ? LF_SERVER_SESSION_SOURCE(self->source->inner) : NULL;
	for (i = 0; session_source != NULL && i < run->n_wings; i++) {
		g_autoptr(LfCustomDungeon) dungeon = NULL;
		g_autofree gchar *tag = NULL;
		LfWorld *world;
		gint keep_x;
		gint keep_z;

		world = lf_session_get_world(lf_server_session_source_get_session(session_source));
		tag = wing_tag(run, i);
		dungeon = lf_super_wing_make(world, wing_of(self, run, i), tag, lf_server_content_wing_seed(self, run->id, i),
		                             &keep_x, &keep_z, error);
		if (dungeon == NULL ||
		    !lf_server_session_source_add_custom_dungeon(session_source,
		                                                 (const gchar *)g_ptr_array_index(run->rooms, i),
		                                                 dungeon, error))
			return FALSE;
	}
	return TRUE;
}


gchar *
lf_server_content_start_run(
	LfServerContent  *self,
	const gchar      *account,
	const gchar      *kind,
	const gchar      *id,
	GError          **error
){
	g_autoptr(GPtrArray) members = NULL;
	g_autoptr(GString) scratch = NULL;
	g_auto(GStrv) listed = NULL;
	const LfSuperDungeonDef *super;
	const LfEliteGateDef *grade;
	Run *run;
	gboolean elite;
	gint64 level_sum;
	guint humans;
	guint min_group;
	guint max_group;
	gint min_level;
	guint wings;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_CONTENT(self), NULL);
	g_return_val_if_fail(account != NULL && kind != NULL && id != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (!lf_server_content_is_enabled(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "this realm has no big content (content-enabled)");
		return NULL;
	}
	elite = g_strcmp0(kind, "elite") == 0;
	if (!elite && g_strcmp0(kind, "super") != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no kind of run \"%s\" (super or elite)", kind);
		return NULL;
	}
	if ((elite && !lf_server_config_get_content_elite_gates(config_of(self))) ||
	    (!elite && !lf_server_config_get_content_super_dungeons(config_of(self)))) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s runs are off on this realm",
		            elite ? "Elite Gate" : "super dungeon");
		return NULL;
	}
	super = elite ? NULL : lf_content_catalogue_find_super_dungeon(self->catalogue, id);
	grade = elite ? lf_content_catalogue_find_elite_gate(self->catalogue, id) : NULL;
	if (super == NULL && grade == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no %s \"%s\"", elite ? "Elite Gate grade" : "super dungeon",
		            id);
		return NULL;
	}
	if (!playing(self, account)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "you are not playing on the realm");
		return NULL;
	}
	if (elite && !lf_server_content_is_elite_gate_open(self, id)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "no %s is open", grade->name);
		return NULL;
	}

	/* the group: the leader's, or the player alone */
	listed = lf_server_groups_list_members(lf_server_get_groups(self->server), account);
	members = g_ptr_array_new_with_free_func(g_free);
	if (listed == NULL) {
		g_ptr_array_add(members, g_strdup(account));
	} else {
		if (g_strcmp0(lf_server_groups_get_leader(lf_server_get_groups(self->server), account), account) != 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "only the leader of the group starts a run");
			return NULL;
		}
		for (i = 0; listed[i] != NULL; i++)
			g_ptr_array_add(members, g_strdup(listed[i]));
	}
	min_group = super != NULL ? super->min_group : grade->min_group;
	max_group = super != NULL ? super->max_group : grade->max_group;
	min_level = super != NULL ? super->min_level : grade->min_level;
	if (members->len < min_group || members->len > max_group) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s takes groups of %u to %u (yours has %u)",
		            super != NULL ? super->name : grade->name, min_group, max_group, members->len);
		return NULL;
	}
	humans = 0;
	level_sum = 0;
	for (i = 0; i < members->len; i++) {
		const gchar *member;

		member = (const gchar *)g_ptr_array_index(members, i);
		if (!playing(self, member)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s is not playing on the realm", member);
			return NULL;
		}
		if (run_of_account(self, member) != NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s is in a run already", member);
			return NULL;
		}
		if (is_bot(self, member))
			continue;
		if (level_of(self, member) < min_level) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s is below level %d", member, min_level);
			return NULL;
		}
		level_sum += level_of(self, member);
		humans++;
	}
	if (humans == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "a run needs a person in it");
		return NULL;
	}
	if (self->runs->len >= LF_SERVER_CONTENT_MAX_RUNS) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the realm runs as many runs as it can");
		return NULL;
	}

	/* the run */
	run = g_new0(Run, 1);
	run->serial = ++self->next_run;
	run->id = g_strdup_printf("run-%u", run->serial);
	run->kind = g_strdup(kind);
	run->def_id = g_strdup(id);
	run->leader = g_strdup(account);
	run->members = g_steal_pointer(&members);
	run->locked = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	run->size = run->members->len;
	run->level = (gint)MAX(level_sum / (gint64)humans, 1);
	run->seed = seed_of(self, run->serial, hash_string(id));
	run->started_us = g_get_monotonic_time();
	run->rooms = g_ptr_array_new_with_free_func(g_free);
	run->keepers = g_array_new(FALSE, TRUE, sizeof(guint32));
	run->map_x = super != NULL ? super->map_x : grade->map_x;
	run->map_y = super != NULL ? super->map_y : grade->map_y;
	lf_group_scale_compute(run->size, run->level, &run->scale);
	if (elite)
		run->elite_wing = lf_elite_gate_make_wing(grade, run->level);
	wings = super != NULL ? super->wings->len : 1;
	run->n_wings = wings;
	for (i = 0; i < wings; i++) {
		g_autofree gchar *tag = NULL;

		tag = wing_tag(run, i);
		g_ptr_array_add(run->rooms, lf_super_wing_room_key(run->map_x, run->map_y, tag));
	}
	g_ptr_array_add(self->runs, run);
	if (!register_wings(self, run, error)) {
		g_ptr_array_remove(self->runs, run);
		return NULL;
	}
	run->registered = TRUE;

	/* who is under a lockout: they may run it, for nothing */
	scratch = g_string_new(NULL);
	for (i = 0; i < run->members->len; i++) {
		const gchar *member;
		LfContentLedger *ledger;

		member = (const gchar *)g_ptr_array_index(run->members, i);
		ledger = is_bot(self, member) ? NULL : lf_server_world_get_ledger(self->world, member);
		if (ledger != NULL && lf_content_ledger_is_locked(ledger, lockout_key(run, scratch), clock_now(self))) {
			g_hash_table_add(run->locked, g_strdup(member));
			send_line(self, member, "You have run %s this week: it will give you no reward.",
			          super != NULL ? super->name : grade->name);
		}
	}
	announce_wing(self, run, 0);
	return g_strdup(run->id);
}

/* ------------------------------------------------------------------ */
/* A keeper falls                                                     */

static void
ledger_award_points(
	LfServerContent *self,
	const gchar     *account,
	guint            points
){
	LfContentLedger *ledger;

	ledger = lf_server_world_get_ledger(self->world, account);
	if (ledger != NULL && points > 0)
		lf_content_ledger_add_points(ledger, points);
}

/* a sigil of @set_id for @account by chance */
static const gchar *
ledger_award_sigil(
	LfServerContent *self,
	const gchar     *account,
	const gchar     *set_id,
	gint             chance,
	guint64          seed
){
	LfContentLedger *ledger;
	const gchar *piece;

	ledger = lf_server_world_get_ledger(self->world, account);
	if (ledger == NULL || set_id == NULL || (gint)(mix64(seed) % 1000u) >= chance)
		return NULL;
	piece = lf_content_ledger_roll_sigil(ledger, set_id, mix64(seed ^ 0x51611ULL));
	if (piece == NULL || !lf_content_ledger_add_sigil(ledger, piece, 1, NULL))
		return NULL;
	return piece;
}

static void
complete_run(
	LfServerContent *self,
	Run             *run
){
	g_autoptr(GString) scratch = NULL;
	const LfSuperDungeonDef *super;
	const LfEliteGateDef *grade;
	const LfContentReward *reward;
	const gchar *name;
	guint lockout_hours;
	guint i;

	super = run->elite_wing == NULL ? lf_content_catalogue_find_super_dungeon(self->catalogue, run->def_id) : NULL;
	grade = run->elite_wing != NULL ? lf_content_catalogue_find_elite_gate(self->catalogue, run->def_id) : NULL;
	reward = super != NULL ? &super->reward : &grade->reward;
	name = super != NULL ? super->name : grade->name;
	lockout_hours = super != NULL ? super->lockout_hours : 0;
	scratch = g_string_new(NULL);
	for (i = 0; i < run->members->len; i++) {
		g_autofree gchar *text = NULL;
		const gchar *member;
		const gchar *sigil;
		LfContentLedger *ledger;
		guint gold;

		member = (const gchar *)g_ptr_array_index(run->members, i);
		if (is_bot(self, member))
			continue;
		ledger = lf_server_world_get_ledger(self->world, member);
		if (ledger == NULL)
			continue;
		if (g_hash_table_contains(run->locked, member)) {
			send_line(self, member, "%s is cleared; as you have run it this week, it gives no reward.", name);
			send_content(self, member, "run-complete", "reward=0", 0);
			continue;
		}
		/* gold with the group's loot scale, renown, a sigil by chance, Firmament points */
		gold = (guint)CLAMP(round((gdouble)reward->gold_per_level * (gdouble)run->level * run->scale.loot), 0.0,
		                    1000000.0);
		if (gold > 0)
			lf_server_world_give_gold(self->world, member, gold, lockout_key(run, scratch));
		if (reward->renown > 0)
			lf_server_world_add_renown(self->world, member, reward->renown, name);
		sigil = ledger_award_sigil(self, member, reward->sigil_set, reward->sigil_chance,
		                           run->seed ^ hash_string(member));
		ledger_award_points(self, member, reward->points);
		lf_content_ledger_add_clear(ledger, lockout_key(run, scratch));
		if (lockout_hours > 0)
			lf_content_ledger_set_lockout(ledger, lockout_key(run, scratch),
			                              clock_now(self) + (guint64)lockout_hours * 3600);
		text = g_strdup_printf("reward=1;gold=%u;sigil=%s;points=%u;renown=%d", gold, sigil != NULL ? sigil : "",
		                       reward->points, reward->renown);
		send_content(self, member, "run-complete", text, (gint)gold);
		send_line(self, member, "%s is cleared! %u gold%s%s.", name, gold, sigil != NULL ? ", the sigil " : "",
		          sigil != NULL ? sigil : "");
	}
	end_run(self, run, TRUE, "completed");
}

static void
wing_cleared(
	LfServerContent *self,
	Run             *run
){
	const LfSuperDungeonDef *super;
	const LfSuperWing *wing;
	guint cleared_wing;
	guint i;

	cleared_wing = run->wing;
	wing = wing_of(self, run, cleared_wing);
	super = run->elite_wing == NULL ? lf_content_catalogue_find_super_dungeon(self->catalogue, run->def_id) : NULL;
	run->cleared |= 1u << cleared_wing;
	for (i = 0; i < run->members->len; i++) {
		g_autofree gchar *text = NULL;
		const gchar *member;

		member = (const gchar *)g_ptr_array_index(run->members, i);
		if (is_bot(self, member))
			continue;
		if (super != NULL && !g_hash_table_contains(run->locked, member))
			ledger_award_points(self, member, super->wing_points);
		text = g_strdup_printf("run=%s;wing=%u;keeper=%s", run->id, cleared_wing, wing != NULL ? wing->keeper_name : "");
		send_content(self, member, "run-wing-cleared", text, (gint)cleared_wing);
		send_line(self, member, "%s falls: %s is cleared.", wing != NULL ? wing->keeper_name : "The keeper",
		          wing != NULL ? wing->name : "wing");
	}
	if (cleared_wing + 1 >= run->n_wings) {
		complete_run(self, run);
		return;
	}
	run->wing = cleared_wing + 1;
	announce_wing(self, run, run->wing);
}

static void credit_observed_kill(LfServerContent *self, const gchar *room, guint32 object_id,
                                 const gchar *killer);

static void
on_foe_died(
	LfServerWorld *world,
	const gchar   *room,
	guint          object_id,
	const gchar   *killer,
	gpointer       user_data
){
	LfServerContent *self;
	Run *run;
	guint wing;

	(void)world;
	self = LF_SERVER_CONTENT(user_data);
	/* the realm saw this kill: it counts for the shared quests of the room's region by itself */
	credit_observed_kill(self, room, object_id, killer);
	run = run_of_room(self, room, &wing);
	if (run == NULL || run->done || wing != run->wing || wing >= run->keepers->len ||
	    g_array_index(run->keepers, guint32, wing) != object_id || object_id == 0)
		return;
	wing_cleared(self, run);
}

gboolean
lf_server_content_abandon_run(
	LfServerContent *self,
	const gchar     *run_id
){
	Run *run;

	g_return_val_if_fail(LF_IS_SERVER_CONTENT(self), FALSE);

	run = run_find(self, run_id);
	if (run == NULL || run->done)
		return FALSE;
	end_run(self, run, FALSE, "abandoned");
	return TRUE;
}

guint
lf_server_content_get_run_count(LfServerContent *self)
{
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_CONTENT(self), 0);

	count = 0;
	for (i = 0; i < self->runs->len; i++)
		if (!((const Run *)g_ptr_array_index(self->runs, i))->done)
			count++;
	return count;
}

const gchar *
lf_server_content_find_run(
	LfServerContent *self,
	const gchar     *account
){
	Run *run;

	g_return_val_if_fail(LF_IS_SERVER_CONTENT(self), NULL);

	run = run_of_account(self, account);
	return run != NULL ? run->id : NULL;
}

gboolean
lf_server_content_get_run_info(
	LfServerContent *self,
	const gchar     *run_id,
	LfServerRunInfo *out_info
){
	Run *run;

	g_return_val_if_fail(LF_IS_SERVER_CONTENT(self), FALSE);
	g_return_val_if_fail(out_info != NULL, FALSE);

	run = run_find(self, run_id);
	if (run == NULL)
		return FALSE;
	out_info->id = run->id;
	out_info->kind = run->kind;
	out_info->def_id = run->def_id;
	out_info->leader = run->leader;
	out_info->size = run->size;
	out_info->level = run->level;
	out_info->wing = run->wing;
	out_info->n_wings = run->n_wings;
	out_info->cleared = run->cleared;
	out_info->done = run->done;
	out_info->completed = run->completed;
	out_info->keeper = run->wing < run->keepers->len ? g_array_index(run->keepers, guint32, run->wing) : 0;
	out_info->room = (const gchar *)g_ptr_array_index(run->rooms, MIN(run->wing, run->rooms->len - 1));
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Elite Gates                                                        */

static void
elite_gate_free(gpointer data)
{
	g_free(((EliteGate *)data)->grade);
	g_free(data);
}

static guint32
grade_seed(
	LfServerContent      *self,
	const LfEliteGateDef *grade
){
	return (guint32)(seed_of(self, hash_string(grade->id), 0xe11e7ULL) & 0xffffffffu);
}

gboolean
lf_server_content_is_elite_gate_open(
	LfServerContent *self,
	const gchar     *grade_id
){
	guint64 now;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_CONTENT(self), FALSE);

	now = clock_now(self);
	for (i = 0; i < self->elite_gates->len; i++) {
		const EliteGate *gate;

		gate = (const EliteGate *)g_ptr_array_index(self->elite_gates, i);
		if (g_strcmp0(gate->grade, grade_id) == 0 && now < gate->closes_at)
			return TRUE;
	}
	return FALSE;
}

/* the everyone-hears of the realm */
static void
broadcast_content(
	LfServerContent *self,
	const gchar     *name,
	const gchar     *text,
	gint             number
){
	g_auto(GStrv) players = NULL;
	guint i;

	players = lf_server_list_players(self->server);
	for (i = 0; players[i] != NULL; i++) {
		const gchar *player;

		player = players[i];
		if (!is_bot(self, player))
			send_content(self, player, name, text, number);
	}
}

gboolean
lf_server_content_open_elite_gate(
	LfServerContent  *self,
	const gchar      *grade_id,
	GError          **error
){
	g_autofree gchar *text = NULL;
	const LfEliteGateDef *grade;
	EliteGate *gate;

	g_return_val_if_fail(LF_IS_SERVER_CONTENT(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!lf_server_content_is_enabled(self) || !lf_server_config_get_content_elite_gates(config_of(self))) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Elite Gates are off on this realm");
		return FALSE;
	}
	grade = lf_content_catalogue_find_elite_gate(self->catalogue, grade_id);
	if (grade == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no Elite Gate grade \"%s\"", grade_id != NULL ? grade_id : "");
		return FALSE;
	}
	/* one gate of a grade at a time: reopening renews it */
	if (lf_server_content_is_elite_gate_open(self, grade_id)) {
		guint i;

		for (i = 0; i < self->elite_gates->len; i++) {
			EliteGate *open;

			open = (EliteGate *)g_ptr_array_index(self->elite_gates, i);
			if (g_strcmp0(open->grade, grade_id) == 0)
				open->closes_at = clock_now(self) + (guint64)grade->lifetime_hours * 3600;
		}
		return TRUE;
	}
	gate = g_new0(EliteGate, 1);
	gate->grade = g_strdup(grade_id);
	gate->opened_at = clock_now(self);
	gate->closes_at = gate->opened_at + (guint64)grade->lifetime_hours * 3600;
	g_ptr_array_add(self->elite_gates, gate);
	text = g_strdup_printf("grade=%s;name=%s;min-level=%d;until=%" G_GUINT64_FORMAT, grade->id, grade->name,
	                       grade->min_level, gate->closes_at);
	broadcast_content(self, "elite-open", text, (gint)grade->min_level);
	return TRUE;
}

/* the gates that ran out */
static void
expire_elite_gates(LfServerContent *self)
{
	guint64 now;
	guint i;

	now = clock_now(self);
	for (i = self->elite_gates->len; i > 0; i--) {
		const EliteGate *gate;

		gate = (const EliteGate *)g_ptr_array_index(self->elite_gates, i - 1);
		if (now >= gate->closes_at) {
			broadcast_content(self, "elite-closed", gate->grade, 0);
			g_ptr_array_remove_index(self->elite_gates, i - 1);
		}
	}
}

/* ------------------------------------------------------------------ */
/* The sea serpent                                                    */

LfSerpentFight *
lf_server_content_get_serpent(LfServerContent *self)
{
	g_return_val_if_fail(LF_IS_SERVER_CONTENT(self), NULL);
	return self->serpent;
}

const gchar *
lf_server_content_get_serpent_room(LfServerContent *self)
{
	g_return_val_if_fail(LF_IS_SERVER_CONTENT(self), NULL);
	return self->serpent_room;
}

/* the players of the serpent's room: accounts, positions in the room's frame */
static GPtrArray *
serpent_sailors(LfServerContent *self)
{
	g_autoptr(GPtrArray) players = NULL;
	GPtrArray *sailors;
	guint i;

	sailors = g_ptr_array_new_with_free_func(g_free);
	if (self->serpent_room == NULL)
		return sailors;
	players = lf_server_list_room_players(self->server, self->serpent_room);
	for (i = 0; i < players->len; i++)
		if (!is_bot(self, (const gchar *)g_ptr_array_index(players, i)))
			g_ptr_array_add(sailors, g_strdup((const gchar *)g_ptr_array_index(players, i)));
	return sailors;
}

/*
 * serpent_watchers:
 * M19 integration: who sees the realm's serpent: the players (not bots)
 * of its room and of the eight exterior rooms round its pixel, the sea
 * it reaches into (each game draws it in the serpent's own room frame
 * from that pixel's scene origin).  The fight stays its own room's
 * (serpent_sailors()).
 */
static GPtrArray *
serpent_watchers(LfServerContent *self)
{
	GPtrArray *watchers;
	LfOnlineSpaceKind kind;
	gint x;
	gint y;
	gint dx;
	gint dy;

	watchers = serpent_sailors(self);
	if (self->serpent_room == NULL || !lf_online_room_key_parse(self->serpent_room, &kind, &x, &y) ||
	    kind != LF_ONLINE_SPACE_EXTERIOR)
		return watchers;
	for (dx = -1; dx <= 1; dx++) {
		for (dy = -1; dy <= 1; dy++) {
			g_autoptr(GPtrArray) players = NULL;
			g_autofree gchar *key = NULL;
			guint i;

			if (dx == 0 && dy == 0)
				continue;
			key = g_strdup_printf("exterior:%d,%d", x + dx, y + dy);
			if (!lf_online_room_key_parse(key, NULL, NULL, NULL))
				continue;
			players = lf_server_list_room_players(self->server, key);
			for (i = 0; i < players->len; i++)
				if (!is_bot(self, (const gchar *)g_ptr_array_index(players, i)))
					g_ptr_array_add(watchers, g_strdup((const gchar *)g_ptr_array_index(players, i)));
		}
	}
	return watchers;
}

static void
serpent_say_room(
	LfServerContent *self,
	const gchar     *name,
	const gchar     *text,
	gint             number
){
	g_autoptr(GPtrArray) sailors = NULL;
	guint i;

	sailors = serpent_watchers(self);
	for (i = 0; i < sailors->len; i++)
		send_content(self, (const gchar *)g_ptr_array_index(sailors, i), name, text, number);
}

gboolean
lf_server_content_raise_serpent(
	LfServerContent  *self,
	const gchar      *serpent_id,
	const gchar      *room,
	GError          **error
){
	g_autoptr(GPtrArray) players = NULL;
	g_autofree gchar *text = NULL;
	const LfSerpentDef *def;
	LfGroupScale scale;
	LfOnlineSpaceKind kind;
	gdouble sum_x;
	gdouble sum_z;
	guint humans;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_CONTENT(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!lf_server_content_is_enabled(self) || !lf_server_config_get_content_serpents(config_of(self))) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "sea serpents are off on this realm");
		return FALSE;
	}
	def = lf_content_catalogue_find_serpent(self->catalogue, serpent_id);
	if (def == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no sea serpent \"%s\"", serpent_id != NULL ? serpent_id : "");
		return FALSE;
	}
	if (room == NULL || !lf_online_room_key_parse(room, &kind, NULL, NULL) || kind != LF_ONLINE_SPACE_EXTERIOR) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "a serpent rises in an exterior room, not \"%s\"",
		            room != NULL ? room : "");
		return FALSE;
	}
	if (self->serpent != NULL && !lf_serpent_fight_is_over(self->serpent)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "a sea serpent is up already");
		return FALSE;
	}
	players = lf_server_list_room_players(self->server, room);
	humans = 0;
	sum_x = 0.0;
	sum_z = 0.0;
	for (i = 0; i < players->len; i++) {
		gdouble position[3];
		const gchar *player;

		player = (const gchar *)g_ptr_array_index(players, i);
		if (is_bot(self, player) || !lf_server_get_player_position(self->server, player, position))
			continue;
		sum_x += position[0];
		sum_z += position[2];
		humans++;
	}
	if (humans < MAX(def->min_group, 1u)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s rises where at least %u ship(s) sail (%u here)",
		            def->name, MAX(def->min_group, 1u), humans);
		return FALSE;
	}

	/* it rises ahead of the sailors and beside them, scaled for their number */
	lf_group_scale_compute(humans, 1, &scale);
	g_clear_object(&self->serpent);
	self->serpent = lf_serpent_fight_new(def, &scale, clock_now(self) + (guint64)def->lifetime_minutes * 60);
	lf_serpent_fight_set_position(self->serpent, sum_x / (gdouble)humans + 35.0, sum_z / (gdouble)humans + 25.0);
	g_free(self->serpent_room);
	self->serpent_room = g_strdup(room);
	self->serpent_linger = 0.0;
	self->serpent_state_wait = SERPENT_STATE_SECONDS;
	g_hash_table_remove_all(self->harpoon_ready);
	text = g_strdup_printf("serpent=%s;name=%s;room=%s;x=%.1f;z=%.1f;health=%u;max=%u;phase=rising;"
	                       "expires=%" G_GUINT64_FORMAT,
	                       def->id, def->name, room, sum_x / (gdouble)humans + 35.0, sum_z / (gdouble)humans + 25.0,
	                       lf_serpent_fight_get_health(self->serpent), lf_serpent_fight_get_max_health(self->serpent),
	                       lf_serpent_fight_get_expires_at(self->serpent));
	serpent_say_room(self, "serpent-risen", text, (gint)lf_serpent_fight_get_max_health(self->serpent));
	return TRUE;
}

/* the sailors of the serpent's room as targets, nearest to the fight's reach first by the fight itself */
static void
pay_serpent(LfServerContent *self)
{
	g_autoptr(GPtrArray) contributions = NULL;
	const LfSerpentDef *def;
	guint paid;
	guint i;

	def = lf_content_catalogue_find_serpent(self->catalogue, lf_serpent_fight_get_id(self->serpent));
	if (def == NULL)
		return;
	contributions = lf_serpent_fight_get_contributions(self->serpent);
	paid = 0;
	for (i = 0; i < contributions->len; i++)
		if (((const LfSerpentContribution *)g_ptr_array_index(contributions, i))->paid)
			paid++;
	for (i = 0; i < contributions->len; i++) {
		g_autofree gchar *text = NULL;
		const LfSerpentContribution *tag;
		LfContentLedger *ledger;
		LfGroupScale scale;
		const gchar *sigil;
		guint gold;
		gint level;

		tag = (const LfSerpentContribution *)g_ptr_array_index(contributions, i);
		if (!tag->paid || !playing(self, tag->who))
			continue;
		ledger = lf_server_world_get_ledger(self->world, tag->who);
		if (ledger == NULL)
			continue;
		level = level_of(self, tag->who);
		lf_group_scale_compute(MAX(paid, 1u), level, &scale);
		gold = (guint)CLAMP(round((gdouble)def->reward.gold_per_level * (gdouble)level * scale.loot), 0.0, 1000000.0);
		if (gold > 0)
			lf_server_world_give_gold(self->world, tag->who, gold, "serpent");
		if (def->reward.renown > 0)
			lf_server_world_add_renown(self->world, tag->who, def->reward.renown, def->name);
		sigil = ledger_award_sigil(self, tag->who, def->reward.sigil_set, def->reward.sigil_chance,
		                           clock_now(self) ^ hash_string(tag->who) ^ hash_string(def->id));
		ledger_award_points(self, tag->who, def->reward.points);
		{
			g_autofree gchar *key = g_strdup_printf("serpent:%s", def->id);

			lf_content_ledger_add_clear(ledger, key);
		}
		text = g_strdup_printf("gold=%u;sigil=%s;points=%u;damage=%u;share=%.2f", gold, sigil != NULL ? sigil : "",
		                       def->reward.points, tag->damage, tag->share);
		send_content(self, tag->who, "serpent-slain", text, (gint)gold);
		send_line(self, tag->who, "%s is slain! %u gold%s%s.", def->name, gold, sigil != NULL ? ", the sigil " : "",
		          sigil != NULL ? sigil : "");
	}
	g_signal_emit(self, signals[SIGNAL_SERPENT_SLAIN], 0, def->id);
}

/*
 * harpoon_frame:
 * The gaps unit G5: where a harpoon may be thrown from: the serpent's own
 * room, or one of the eight exterior rooms round its pixel (the sea it
 * reaches into, where its watchers see it).  @offset turns a position of
 * that room into the serpent's room frame: an exterior room's frame is
 * its pixel's scene origin, the pixel's place (LF_TERRAIN_SIZE a pixel)
 * plus the anchor of the location standing in it; open sea has no
 * location and no anchor, so the neighbour's offset is whole pixels.  A
 * neighbour whose pixel holds a location (on the server's map) has an
 * anchor the realm cannot see: refused, as before.
 */
static gboolean
harpoon_frame(
	LfServerContent *self,
	const gchar     *room,
	gdouble         *offset
){
	LfOnlineSpaceKind kind;
	LfMapsFile *maps;
	gint px;
	gint py;
	gint sx;
	gint sy;

	offset[0] = 0.0;
	offset[1] = 0.0;
	offset[2] = 0.0;
	if (room == NULL || self->serpent_room == NULL)
		return FALSE;
	if (g_strcmp0(room, self->serpent_room) == 0)
		return TRUE;
	if (!lf_online_room_key_parse(room, &kind, &px, &py) || kind != LF_ONLINE_SPACE_EXTERIOR ||
	    !lf_online_room_key_parse(self->serpent_room, &kind, &sx, &sy) || kind != LF_ONLINE_SPACE_EXTERIOR ||
	    ABS(px - sx) > 1 || ABS(py - sy) > 1)
		return FALSE;
	maps = lf_server_world_get_maps(self->world);
	if (maps != NULL && lf_maps_file_find_location_at_map_pixel(maps, px, py, NULL, NULL, NULL))
		return FALSE;
	offset[0] = (gdouble)(px - sx) * (gdouble)LF_TERRAIN_SIZE;
	offset[2] = (gdouble)(py - sy) * (gdouble)LF_TERRAIN_SIZE;
	return TRUE;
}

static gboolean
act_harpoon(
	LfServerContent *self,
	const gchar     *account
){
	LfContentLedger *ledger;
	gdouble position[3];
	gdouble offset[3];
	gdouble sx;
	gdouble sz;
	gdouble damage;
	gint64 now;
	gint64 ready;
	guint dealt;

	if (self->serpent == NULL || lf_serpent_fight_is_over(self->serpent) ||
	    !harpoon_frame(self, lf_server_get_player_room(self->server, account), offset)) {
		send_line(self, account, "There is no serpent here to harpoon.");
		return TRUE;
	}
	now = g_get_monotonic_time();
	ready = GPOINTER_TO_SIZE(g_hash_table_lookup(self->harpoon_ready, account));
	if (ready > now) {
		send_line(self, account, "The harpoon is not ready.");
		return TRUE;
	}
	if (!lf_server_get_player_position(self->server, account, position)) {
		send_line(self, account, "You are nowhere.");
		return TRUE;
	}
	/* a deck in a neighbouring pixel: into the serpent's frame */
	position[0] += offset[0];
	position[2] += offset[2];
	lf_serpent_fight_get_position(self->serpent, &sx, &sz);
	ledger = lf_server_world_get_ledger(self->world, account);
	damage = 30.0 + 3.0 * (gdouble)level_of(self, account);
	if (ledger != NULL)
		damage *= 1.0 + (gdouble)lf_content_ledger_get_effect(ledger, LF_CONTENT_EFFECT_ATTACK_DAMAGE) / 100.0;
	dealt = lf_serpent_fight_damage(self->serpent, account, (guint)MAX(round(damage), 1.0),
	                                hypot(position[0] - sx, position[2] - sz));
	if (dealt == 0) {
		send_line(self, account, "The serpent is out of reach.");
		return TRUE;
	}
	g_hash_table_insert(self->harpoon_ready, g_strdup(account),
	                    GSIZE_TO_POINTER((gsize)(now + (gint64)(LF_BIG_CONTENT_HARPOON_SECONDS * G_USEC_PER_SEC))));
	{
		g_autofree gchar *text = NULL;

		text = g_strdup_printf("health=%u;max=%u", lf_serpent_fight_get_health(self->serpent),
		                       lf_serpent_fight_get_max_health(self->serpent));
		send_content(self, account, "serpent-hit", text, (gint)dealt);
	}
	if (lf_serpent_fight_get_phase(self->serpent) == LF_SERPENT_PHASE_SLAIN) {
		serpent_say_room(self, "serpent-over", lf_serpent_fight_get_name(self->serpent), 1);
		pay_serpent(self);
		self->serpent_linger = SERPENT_LINGER_SECONDS;
	}
	return TRUE;
}

/* the serpent's strikes and its time */
static void
tick_serpent(
	LfServerContent *self,
	gdouble          step
){
	g_autoptr(GPtrArray) sailors = NULL;
	g_autoptr(GPtrArray) strikes = NULL;
	g_autofree LfSerpentTarget *targets = NULL;
	gdouble sx;
	gdouble sz;
	guint i;

	if (self->serpent == NULL)
		return;
	if (lf_serpent_fight_is_over(self->serpent)) {
		self->serpent_linger -= step;
		if (self->serpent_linger <= 0.0) {
			g_clear_object(&self->serpent);
			g_clear_pointer(&self->serpent_room, g_free);
		}
		return;
	}
	if (lf_serpent_fight_expire(self->serpent, clock_now(self))) {
		serpent_say_room(self, "serpent-gone", lf_serpent_fight_get_name(self->serpent), 0);
		self->serpent_linger = SERPENT_LINGER_SECONDS;
		return;
	}
	sailors = serpent_sailors(self);
	if (sailors->len == 0)
		return;
	lf_serpent_fight_get_position(self->serpent, &sx, &sz);
	/* it hunts: when nobody is in its reach it swims after the nearest sailor */
	if (lf_serpent_fight_get_phase(self->serpent) != LF_SERPENT_PHASE_RISING && step > 0.0) {
		gdouble nearest;
		gdouble nx;
		gdouble nz;

		nearest = G_MAXDOUBLE;
		nx = sx;
		nz = sz;
		for (i = 0; i < sailors->len; i++) {
			gdouble position[3];
			gdouble d;

			if (!lf_server_get_player_position(self->server, (const gchar *)g_ptr_array_index(sailors, i), position))
				continue;
			d = hypot(position[0] - sx, position[2] - sz);
			if (d < nearest) {
				nearest = d;
				nx = position[0];
				nz = position[2];
			}
		}
		if (nearest < G_MAXDOUBLE && nearest > SERPENT_CLOSE_TO * lf_serpent_fight_get_reach(self->serpent)) {
			gdouble share;

			share = MIN(SERPENT_SWIM_SPEED * step,
			            nearest - SERPENT_CLOSE_TO * lf_serpent_fight_get_reach(self->serpent)) / nearest;
			sx += (nx - sx) * share;
			sz += (nz - sz) * share;
			lf_serpent_fight_set_position(self->serpent, sx, sz);
		}
	}
	/* every second its room hears where it is, how hurt and how angry: the
	 * clients draw it from this (a sailor who came late too) */
	self->serpent_state_wait -= step;
	if (self->serpent_state_wait <= 0.0) {
		g_autofree gchar *state = NULL;

		self->serpent_state_wait = SERPENT_STATE_SECONDS;
		state = g_strdup_printf("serpent=%s;name=%s;room=%s;x=%.1f;z=%.1f;health=%u;max=%u;phase=%s",
		                        lf_serpent_fight_get_id(self->serpent), lf_serpent_fight_get_name(self->serpent),
		                        self->serpent_room, sx, sz, lf_serpent_fight_get_health(self->serpent),
		                        lf_serpent_fight_get_max_health(self->serpent),
		                        lf_enum_to_nick(LF_TYPE_SERPENT_PHASE,
		                                        (gint)lf_serpent_fight_get_phase(self->serpent)));
		{
			g_autoptr(GPtrArray) watchers = NULL;

			/* M19 integration: the rooms round its pixel see it too */
			watchers = serpent_watchers(self);
			for (i = 0; i < watchers->len; i++)
				send_content(self, (const gchar *)g_ptr_array_index(watchers, i), "serpent-state", state,
				             (gint)lf_serpent_fight_get_health(self->serpent));
		}
	}
	targets = g_new0(LfSerpentTarget, sailors->len);
	for (i = 0; i < sailors->len; i++) {
		gdouble position[3];

		targets[i].who = (const gchar *)g_ptr_array_index(sailors, i);
		targets[i].distance = lf_server_get_player_position(self->server, targets[i].who, position)
		                      ? hypot(position[0] - sx, position[2] - sz) : G_MAXDOUBLE;
	}
	strikes = lf_serpent_fight_update(self->serpent, step, targets, sailors->len);
	for (i = 0; i < strikes->len; i++) {
		const LfSerpentStrike *strike;

		strike = (const LfSerpentStrike *)g_ptr_array_index(strikes, i);
		send_content(self, strike->who, "serpent-strike", lf_serpent_fight_get_name(self->serpent), (gint)strike->hull);
	}
}

/* the realm clock's serpent windows */
static void
serpent_due(
	LfServerContent    *self,
	const LfSerpentDef *def,
	guint64             occurrence
){
	g_auto(GStrv) pixels = NULL;
	const gchar *best_room;
	guint best_count;
	guint64 period;
	guint32 seed;
	guint i;

	if (self->serpent != NULL && !lf_serpent_fight_is_over(self->serpent))
		return;
	period = (guint64)def->interval_hours * 3600;
	seed = (guint32)(seed_of(self, hash_string(def->id), 0x5e7beULL) & 0xffffffffu);
	if (!lf_gates_schedule_window(seed, occurrence, (guint)def->chance, period, NULL))
		return;
	/* the room of open sea with the most ships, at least the serpent's minimum */
	pixels = lf_server_config_list_content_sea_pixels(config_of(self));
	best_room = NULL;
	best_count = 0;
	for (i = 0; pixels[i] != NULL; i++) {
		g_autofree gchar *key = NULL;
		g_autoptr(GPtrArray) players = NULL;
		guint humans;
		guint j;

		key = g_strconcat("exterior:", pixels[i], NULL);
		players = lf_server_list_room_players(self->server, key);
		humans = 0;
		for (j = 0; j < players->len; j++)
			if (!is_bot(self, (const gchar *)g_ptr_array_index(players, j)))
				humans++;
		if (humans >= MAX(def->min_group, 1u) && humans > best_count) {
			best_count = humans;
			best_room = pixels[i];
		}
	}
	if (best_room != NULL) {
		g_autofree gchar *key = NULL;
		g_autoptr(GError) error = NULL;

		key = g_strconcat("exterior:", best_room, NULL);
		if (!lf_server_content_raise_serpent(self, def->id, key, &error))
			g_message("content: no serpent: %s", error->message);
	}
}

/* ------------------------------------------------------------------ */
/* Shared world quests                                                */

static void
shared_free(gpointer data)
{
	SharedQuest *quest;

	quest = (SharedQuest *)data;
	g_free(quest->id);
	g_free(quest->template_id);
	g_free(quest->title);
	g_hash_table_unref(quest->given);
	g_free(quest);
}

static LfWorldQuests *
quests_of(LfServerContent *self)
{
	if (self->quests == NULL) {
		LfMapsFile *maps;

		maps = self->source != NULL && self->source->inner != NULL && LF_IS_SERVER_SESSION_SOURCE(self->source->inner)
		       ? lf_server_session_source_get_maps(LF_SERVER_SESSION_SOURCE(self->source->inner)) : NULL;
		self->quests = lf_world_quests_new(NULL, maps, self->realm_seed);
	}
	return self->quests;
}

/* the board of a region at the realm clock, with a shared record for each of its quests */
static GPtrArray *
refresh_region(
	LfServerContent *self,
	gint             region
){
	g_autoptr(GPtrArray) board = NULL;
	g_autoptr(GHashTable) live = NULL;
	GHashTableIter iter;
	gpointer key;
	GPtrArray *out;
	const LfSharedQuestRules *rules;
	guint i;

	out = g_ptr_array_new();
	if (region < 0 || region >= LF_REGION_COUNT)
		return out;
	rules = lf_content_catalogue_get_shared_rules(self->catalogue);
	if (!lf_world_quests_roll_board(quests_of(self), region, clock_now(self)))
		return out;
	board = lf_world_quests_get_board(quests_of(self), region);
	live = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	for (i = 0; i < board->len; i++) {
		LfWorldQuest *quest;
		const LfWorldQuestSpot *spot;
		LfWorldQuestTemplate *template;
		SharedQuest *shared;
		g_autofree gchar *id = NULL;
		guint j;

		quest = (LfWorldQuest *)g_ptr_array_index(board, i);
		spot = lf_world_quest_get_spot(quest);
		id = g_strdup_printf("%d:%d:%u", spot->region, spot->slot, spot->generation);
		g_hash_table_add(live, g_strdup(id));
		shared = (SharedQuest *)g_hash_table_lookup(self->shared, id);
		if (shared == NULL && g_hash_table_size(self->shared) < SHARED_LIMIT) {
			template = lf_world_quest_get_template(quest);
			shared = g_new0(SharedQuest, 1);
			shared->id = g_strdup(id);
			shared->template_id = g_strdup(template->id);
			shared->title = g_strdup(lf_world_quest_get_title(quest));
			shared->region = region;
			shared->goal = (guint)MAX(template->count, 1) * rules->goal_factor;
			shared->expires = lf_world_quest_get_expires(quest);
			shared->given = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
			for (j = 0; j < template->rewards->len; j++) {
				const LfWorldQuestReward *reward;

				reward = (const LfWorldQuestReward *)g_ptr_array_index(template->rewards, j);
				if (reward->kind == LF_WORLD_QUEST_REWARD_GOLD)
					shared->gold += (guint)MAX(reward->amount, 0);
			}
			g_hash_table_insert(self->shared, g_strdup(id), shared);
		}
		if (shared != NULL)
			g_ptr_array_add(out, shared);
	}
	/* quests that left the board take their counts with them */
	g_hash_table_iter_init(&iter, self->shared);
	while (g_hash_table_iter_next(&iter, &key, NULL)) {
		const SharedQuest *shared;

		shared = (const SharedQuest *)g_hash_table_lookup(self->shared, key);
		if (shared->region == region && !g_hash_table_contains(live, key))
			g_hash_table_iter_remove(&iter);
	}
	return out;
}

GPtrArray *
lf_server_content_list_shared_quests(
	LfServerContent *self,
	gint             region
){
	g_autoptr(GPtrArray) board = NULL;
	GPtrArray *out;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_CONTENT(self), NULL);

	out = g_ptr_array_new_with_free_func((GDestroyNotify)lf_shared_quest_info_free);
	if (!lf_server_content_is_enabled(self) || !lf_server_config_get_content_quests(config_of(self)))
		return out;
	board = refresh_region(self, region);
	for (i = 0; i < board->len; i++) {
		const SharedQuest *shared;
		LfSharedQuestInfo *info;

		shared = (const SharedQuest *)g_ptr_array_index(board, i);
		info = g_new0(LfSharedQuestInfo, 1);
		info->id = g_strdup(shared->id);
		info->template_id = g_strdup(shared->template_id);
		info->title = g_strdup(shared->title);
		info->region = shared->region;
		info->goal = shared->goal;
		info->progress = shared->progress;
		info->expires = shared->expires;
		info->completed = shared->completed;
		info->contributors = g_hash_table_size(shared->given);
		g_ptr_array_add(out, info);
	}
	return out;
}

static void
complete_shared(
	LfServerContent *self,
	SharedQuest     *quest
){
	const LfSharedQuestRules *rules;
	GHashTableIter iter;
	gpointer key;
	gpointer value;

	rules = lf_content_catalogue_get_shared_rules(self->catalogue);
	quest->completed = TRUE;
	g_hash_table_iter_init(&iter, quest->given);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		g_autofree gchar *text = NULL;
		const gchar *account;
		LfContentLedger *ledger;
		guint gold;
		guint points;

		account = (const gchar *)key;
		if (GPOINTER_TO_UINT(value) < rules->min_share || !playing(self, account))
			continue;
		ledger = lf_server_world_get_ledger(self->world, account);
		if (ledger == NULL)
			continue;
		gold = quest->gold * (guint)MAX(rules->gold_factor, 0) / 100;
		if (gold > 0)
			lf_server_world_give_gold(self->world, account, gold, "shared-quest");
		if (rules->renown > 0)
			lf_server_world_add_renown(self->world, account, rules->renown, quest->title);
		lf_content_ledger_add_clear(ledger, "shared");
		points = rules->points_every > 0 && lf_content_ledger_get_clears(ledger, "shared") % rules->points_every == 0
		         ? 1 : 0;
		if (points > 0)
			lf_content_ledger_add_points(ledger, points);
		text = g_strdup_printf("id=%s;gold=%u;points=%u;given=%u", quest->id, gold, points, GPOINTER_TO_UINT(value));
		send_content(self, account, "quest-completed", text, (gint)gold);
		send_line(self, account, "The region's work is done: %s. %u gold.", quest->title, gold);
	}
	g_signal_emit(self, signals[SIGNAL_QUEST_COMPLETED], 0, quest->id);
}

/* the map's region of a room's pixel, -1 when the realm has no map or the room no pixel */
static gint
room_region(
	LfServerContent *self,
	const gchar     *room
){
	LfOnlineSpaceKind kind;
	LfMapsFile *maps;
	gint x;
	gint y;

	maps = lf_server_world_get_maps(self->world);
	if (maps == NULL && self->source != NULL && self->source->inner != NULL &&
	    LF_IS_SERVER_SESSION_SOURCE(self->source->inner))
		maps = lf_server_session_source_get_maps(LF_SERVER_SESSION_SOURCE(self->source->inner));
	if (maps == NULL || room == NULL || !lf_online_room_key_parse(room, &kind, &x, &y) ||
	    g_str_has_prefix(room, "interior:custom:"))
		return -1;
	return lf_maps_file_get_region_for_map_pixel(maps, x, y);
}

/* @count more of @quest from @account, cut to what the quest and the
 * player's own share can still take; the answer and the completion */
static guint
give_to_quest(
	LfServerContent *self,
	const gchar     *account,
	SharedQuest     *quest,
	guint            count,
	gboolean         observed
){
	guint have;

	have = GPOINTER_TO_UINT(g_hash_table_lookup(quest->given, account));
	if (quest->completed || have >= quest->goal || quest->progress >= quest->goal)
		return 0;
	count = MIN(count, MIN(quest->goal - have, quest->goal - quest->progress));
	g_hash_table_insert(quest->given, g_strdup(account), GUINT_TO_POINTER(have + count));
	quest->progress += count;
	{
		g_autofree gchar *text = NULL;

		text = g_strdup_printf("id=%s;progress=%u;goal=%u;given=%u;observed=%d", quest->id, quest->progress,
		                       quest->goal, have + count, observed ? 1 : 0);
		send_content(self, account, "claim", text, (gint)quest->progress);
	}
	if (quest->progress >= quest->goal)
		complete_shared(self, quest);
	return count;
}

/*
 * A foe of a room the realm runs fell to @killer: every kill quest of the
 * board of the room's region the foe fits counts one for the killer,
 * with no claim from the game (the realm saw it).  Bots, guests of no
 * playing character and rooms of no known region count nothing.
 */
static void
credit_observed_kill(
	LfServerContent *self,
	const gchar     *room,
	guint32          object_id,
	const gchar     *killer
){
	g_autoptr(GPtrArray) board = NULL;
	gint region;
	gint mobile;
	guint i;

	if (killer == NULL || !lf_server_content_is_enabled(self) ||
	    !lf_server_config_get_content_quests(config_of(self)) || is_bot(self, killer) || !playing(self, killer))
		return;
	region = room_region(self, room);
	if (region < 0)
		return;
	mobile = lf_server_world_get_foe_mobile(self->world, room, object_id);
	board = refresh_region(self, region);
	for (i = 0; i < board->len; i++) {
		SharedQuest *quest;

		quest = (SharedQuest *)g_ptr_array_index(board, i);
		if (clock_now(self) < quest->expires &&
		    bc_world_quest_template_fits(bc_world_quest_template_find(quest->template_id), TRUE, mobile, -1, -1))
			(void)give_to_quest(self, killer, quest, 1, TRUE);
	}
}

/* the gaps unit G5: how far a player moves between two trusted claims */
#define CLAIM_MOVE (2.0)

typedef struct {
	gchar   *room;
	gdouble  pos[3];
} ClaimSpot;

static void
claim_spot_free(gpointer data)
{
	ClaimSpot *spot;

	spot = (ClaimSpot *)data;
	g_free(spot->room);
	g_free(spot);
}

/* FALSE with @error when the realm sees the claim cannot be (dead, resting, not moved) */
static gboolean
claim_seen(
	LfServerContent  *self,
	const gchar      *account,
	const gchar      *room,
	GError          **error
){
	LfServerVitals vitals;
	ClaimSpot *last;
	gdouble at[3];

	if (lf_server_world_get_vitals(self->world, account, &vitals)) {
		if (vitals.dead) {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the dead claim nothing");
			return FALSE;
		}
		if (vitals.resting) {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "nothing is slain or found while resting");
			return FALSE;
		}
	}
	last = (ClaimSpot *)g_hash_table_lookup(self->claim_at, account);
	if (last != NULL && g_strcmp0(last->room, room) == 0 &&
	    lf_server_get_player_position(self->server, account, at) &&
	    sqrt((at[0] - last->pos[0]) * (at[0] - last->pos[0]) + (at[2] - last->pos[2]) * (at[2] - last->pos[2])) <
	    CLAIM_MOVE) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "you have not moved since your last claim");
		return FALSE;
	}
	return TRUE;
}

static void
claim_remember(
	LfServerContent *self,
	const gchar     *account,
	const gchar     *room
){
	ClaimSpot *spot;

	spot = g_new0(ClaimSpot, 1);
	spot->room = g_strdup(room != NULL ? room : "");
	if (!lf_server_get_player_position(self->server, account, spot->pos))
		memset(spot->pos, 0, sizeof(spot->pos));
	g_hash_table_replace(self->claim_at, g_strdup(account), spot);
}

gboolean
lf_server_content_claim(
	LfServerContent  *self,
	const gchar      *account,
	gint              region,
	const gchar      *quest_id,
	guint             count,
	GError          **error
){
	g_autoptr(GPtrArray) board = NULL;
	const LfSharedQuestRules *rules;
	const LfWorldQuestTemplate *template;
	SharedQuest *quest;
	const gchar *room;
	gint64 now_us;
	gint64 ready;
	gint here;
	guint have;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_CONTENT(self), FALSE);
	g_return_val_if_fail(account != NULL && quest_id != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!lf_server_content_is_enabled(self) || !lf_server_config_get_content_quests(config_of(self))) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "this realm has no shared world quests");
		return FALSE;
	}
	rules = lf_content_catalogue_get_shared_rules(self->catalogue);
	if (!playing(self, account) || is_bot(self, account)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "only players on the realm contribute");
		return FALSE;
	}
	if (count == 0 || count > rules->claim_cap) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "a claim counts 1 to %u", rules->claim_cap);
		return FALSE;
	}
	now_us = g_get_monotonic_time();
	ready = GPOINTER_TO_SIZE(g_hash_table_lookup(self->claim_ready, account));
	if (ready > now_us) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "you claim too fast");
		return FALSE;
	}
	board = refresh_region(self, region);
	quest = NULL;
	for (i = 0; i < board->len; i++) {
		SharedQuest *candidate;

		candidate = (SharedQuest *)g_ptr_array_index(board, i);
		if (g_strcmp0(candidate->id, quest_id) == 0)
			quest = candidate;
	}
	if (quest == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no shared quest \"%s\" on the board of region %d", quest_id,
		            region);
		return FALSE;
	}
	if (quest->completed || clock_now(self) >= quest->expires) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the quest \"%s\" is done or over", quest->title);
		return FALSE;
	}
	have = GPOINTER_TO_UINT(g_hash_table_lookup(quest->given, account));
	if (have >= quest->goal) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "you gave the whole goal of \"%s\" already", quest->title);
		return FALSE;
	}
	/* what the realm can check, it checks: the player is in the region
	 * claimed (when the realm has a map), and kills in a room whose foes
	 * the realm runs were counted when they fell, never claimed */
	room = lf_server_get_player_room(self->server, account);
	here = room_region(self, room);
	if (here >= 0 && here != region) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "you are not in region %d", region);
		return FALSE;
	}
	template = bc_world_quest_template_find(quest->template_id);
	if (template != NULL && template->kind != LF_WORLD_QUEST_KIND_GATHER &&
	    lf_server_world_room_runs_foes(self->world, room)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "the realm counts the kills of this place itself; nothing to claim");
		return FALSE;
	}
	/*
	 * The gaps unit G5: what else the realm sees of a claim it trusts (a
	 * kill of the game's own encounters, a pick-up outside the rooms it
	 * runs): the dead (and ghosts) slay and find nothing, nor does a
	 * player resting, and a claim needs the player to have moved since
	 * its last accepted one (another room, or CLAIM_MOVE units away):
	 * standing still is no hunt.
	 */
	if (!claim_seen(self, account, room, error))
		return FALSE;
	/* a claim that would pass the goal is cut to what the quest and the player's own share can still take */
	g_hash_table_insert(self->claim_ready, g_strdup(account),
	                    GSIZE_TO_POINTER((gsize)(now_us + (gint64)(rules->claim_seconds * G_USEC_PER_SEC))));
	claim_remember(self, account, room);
	(void)give_to_quest(self, account, quest, count, FALSE);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* The ledger's commands                                              */

static void
ledger_say_sigils(
	LfServerContent *self,
	const gchar     *account,
	LfContentLedger *ledger
){
	guint i;
	guint j;

	for (i = 0; i < lf_content_catalogue_get_sigil_set_count(self->catalogue); i++) {
		const LfSigilSet *set;

		set = lf_content_catalogue_get_sigil_set(self->catalogue, i);
		send_line(self, account, "%s: %u of %u attuned", set->name, lf_content_ledger_get_set_pieces(ledger, set->id),
		          set->pieces->len);
		for (j = 0; j < set->pieces->len; j++) {
			const LfSigilPiece *piece;
			guint count;

			piece = (const LfSigilPiece *)g_ptr_array_index(set->pieces, j);
			count = lf_content_ledger_get_sigil_count(ledger, piece->id);
			if (count > 0)
				send_line(self, account, "  %s [%s] x%u%s", piece->id, piece->name, count,
				          lf_content_ledger_is_attuned(ledger, piece->id) ? " (attuned)" : "");
		}
	}
}

static void
ledger_say_firmament(
	LfServerContent *self,
	const gchar     *account,
	LfContentLedger *ledger
){
	guint i;

	send_line(self, account, "The Firmament: %u free point(s) of %u", lf_content_ledger_get_points_free(ledger),
	          lf_content_ledger_get_points_earned(ledger));
	for (i = 0; i < lf_content_catalogue_get_node_count(self->catalogue); i++) {
		g_autofree gchar *effects = NULL;
		const LfFirmamentNode *node;
		GString *text;
		guint j;

		node = lf_content_catalogue_get_node(self->catalogue, i);
		text = g_string_new(NULL);
		for (j = 0; j < node->effects->len; j++) {
			g_autofree gchar *one = NULL;

			one = lf_content_effect_describe(&g_array_index(node->effects, LfContentEffect, j));
			g_string_append_printf(text, "%s%s", j > 0 ? ", " : "", one);
		}
		effects = g_string_free(text, FALSE);
		send_line(self, account, "  %s [%s] %u: %s%s", node->id, node->name, node->cost, effects,
		          lf_content_ledger_is_node_unlocked(ledger, node->id) ? " (lit)" : "");
	}
}

/* what the client needs to apply its character's effects locally: the ledger's totals */
static void
send_ledger(
	LfServerContent *self,
	const gchar     *account,
	LfContentLedger *ledger
){
	GString *text;
	guint i;

	text = g_string_new(NULL);
	for (i = 0; i < (guint)LF_CONTENT_EFFECT_COUNT; i++)
		g_string_append_printf(text, "%s%s=%d", i > 0 ? ";" : "",
		                       lf_enum_to_nick(LF_TYPE_CONTENT_EFFECT_KIND, (gint)i),
		                       lf_content_ledger_get_effect(ledger, (LfContentEffectKind)i));
	g_string_append_printf(text, ";points=%u;earned=%u", lf_content_ledger_get_points_free(ledger),
	                       lf_content_ledger_get_points_earned(ledger));
	send_content(self, account, "ledger", text->str, (gint)lf_content_ledger_get_points_free(ledger));
	g_string_free(text, TRUE);
}

static void
act_respec(
	LfServerContent *self,
	const gchar     *account,
	LfContentLedger *ledger
){
	guint spent;
	gint price;

	spent = lf_content_ledger_get_points_spent(ledger);
	price = (gint)spent * RESPEC_RENOWN_PER_POINT;
	if (spent == 0) {
		send_line(self, account, "No star of yours is lit.");
		return;
	}
	if (lf_server_world_get_renown(self->world, account) < price) {
		send_line(self, account, "Taking the stars back costs %d renown.", price);
		return;
	}
	lf_server_world_add_renown(self->world, account, -price, "the Firmament");
	lf_content_ledger_respec(ledger);
	send_line(self, account, "The stars go dark: %u point(s) are yours to spend again (%d renown).", spent, price);
	send_ledger(self, account, ledger);
}

/* ------------------------------------------------------------------ */
/* The world action                                                   */

static void
act_list(
	LfServerContent *self,
	const gchar     *account
){
	guint i;

	for (i = 0; i < lf_content_catalogue_get_super_dungeon_count(self->catalogue); i++) {
		g_autofree gchar *key = NULL;
		LfContentLedger *ledger;
		const LfSuperDungeonDef *def;

		def = lf_content_catalogue_get_super_dungeon(self->catalogue, i);
		key = g_strdup_printf("super:%s", def->id);
		ledger = lf_server_world_get_ledger(self->world, account);
		send_line(self, account, "super %s [%s]: level %d, groups of %u to %u, %u wing(s)%s", def->name, def->id,
		          def->min_level, def->min_group, def->max_group, def->wings->len,
		          ledger != NULL && lf_content_ledger_is_locked(ledger, key, clock_now(self)) ? ", locked out" : "");
	}
	for (i = 0; i < lf_content_catalogue_get_elite_gate_count(self->catalogue); i++) {
		const LfEliteGateDef *def;

		def = lf_content_catalogue_get_elite_gate(self->catalogue, i);
		send_line(self, account, "elite %s [%s]: level %d, groups of %u to %u, %s", def->name, def->id, def->min_level,
		          def->min_group, def->max_group,
		          lf_server_content_is_elite_gate_open(self, def->id) ? "open now" : "closed");
	}
	if (self->serpent != NULL && !lf_serpent_fight_is_over(self->serpent))
		send_line(self, account, "%s is up in %s: %u of %u health", lf_serpent_fight_get_name(self->serpent),
		          self->serpent_room, lf_serpent_fight_get_health(self->serpent),
		          lf_serpent_fight_get_max_health(self->serpent));
}

static void
act_status(
	LfServerContent *self,
	const gchar     *account
){
	LfContentLedger *ledger;
	Run *run;

	ledger = lf_server_world_get_ledger(self->world, account);
	run = run_of_account(self, account);
	if (run != NULL)
		send_line(self, account, "Run %s (%s %s): wing %u of %u, %u cleared.", run->id, run->kind, run->def_id,
		          run->wing + 1, run->n_wings, __builtin_popcount(run->cleared));
	else
		send_line(self, account, "You are in no run.");
	if (ledger != NULL) {
		send_line(self, account, "Sigils attuned: %u. The Firmament: %u free point(s) of %u.",
		          lf_content_ledger_get_set_pieces(ledger, "wardens-vigil") +
		          lf_content_ledger_get_set_pieces(ledger, "ember-oath") +
		          lf_content_ledger_get_set_pieces(ledger, "tidecallers-sign") +
		          lf_content_ledger_get_set_pieces(ledger, "wayfarers-lot"),
		          lf_content_ledger_get_points_free(ledger), lf_content_ledger_get_points_earned(ledger));
		send_ledger(self, account, ledger);
	}
}

static void
act_quests(
	LfServerContent *self,
	const gchar     *account,
	gint             region
){
	g_autoptr(GPtrArray) board = NULL;
	guint64 now;
	guint i;

	board = lf_server_content_list_shared_quests(self, region);
	now = clock_now(self);
	if (board->len == 0)
		send_line(self, account, "Region %d has no board.", region);
	for (i = 0; i < board->len; i++) {
		g_autofree gchar *text = NULL;
		const LfSharedQuestInfo *info;

		info = (const LfSharedQuestInfo *)g_ptr_array_index(board, i);
		text = g_strdup_printf("id=%s;template=%s;title=%s;progress=%u;goal=%u;left=%" G_GUINT64_FORMAT
		                       ";done=%d;contributors=%u", info->id, info->template_id, info->title, info->progress,
		                       info->goal, info->expires > now ? info->expires - now : 0, info->completed ? 1 : 0,
		                       info->contributors);
		send_content(self, account, "quests", text, region);
		send_line(self, account, "%s: %u of %u%s", info->title, info->progress, info->goal,
		          info->completed ? " (done)" : "");
	}
}

gboolean
lf_server_content_handle(
	LfServerContent *self,
	const gchar     *account,
	guint            opcode,
	GVariant        *payload
){
	g_auto(GStrv) words = NULL;
	g_autoptr(GError) error = NULL;
	LfContentLedger *ledger;
	const gchar *text;
	const gchar *verb;
	guint8 action;
	guint64 target;
	guint32 number;
	guint n;

	g_return_val_if_fail(LF_IS_SERVER_CONTENT(self), FALSE);
	g_return_val_if_fail(account != NULL && payload != NULL, FALSE);

	if (opcode != LF_ONLINE_OPCODE_WORLD_ACTION)
		return FALSE;
	g_variant_get(payload, "(yt&su)", &action, &target, &text, &number);
	if (action != LF_WORLD_ACTION_CONTENT || !lf_server_content_is_enabled(self))
		return FALSE;
	(void)target;

	words = g_strsplit_set(text, " \t", -1);
	n = g_strv_length(words);
	verb = n > 0 ? words[0] : "";
	ledger = lf_server_world_get_ledger(self->world, account);
	if (ledger == NULL) {
		send_line(self, account, "You are not playing on the realm.");
		return TRUE;
	}

	if (g_strcmp0(verb, "list") == 0) {
		act_list(self, account);
	} else if (g_strcmp0(verb, "status") == 0) {
		act_status(self, account);
	} else if (g_strcmp0(verb, "start") == 0 && n == 3) {
		g_autofree gchar *run_id = NULL;

		run_id = lf_server_content_start_run(self, account, words[1], words[2], &error);
		if (run_id == NULL)
			send_line(self, account, "%s", error->message);
	} else if (g_strcmp0(verb, "leave") == 0 || g_strcmp0(verb, "abandon") == 0) {
		Run *run;

		run = run_of_account(self, account);
		if (run == NULL)
			send_line(self, account, "You are in no run.");
		else if (g_strcmp0(run->leader, account) != 0)
			send_line(self, account, "Only the leader ends the run.");
		else
			lf_server_content_abandon_run(self, run->id);
	} else if (g_strcmp0(verb, "harpoon") == 0) {
		act_harpoon(self, account);
	} else if (g_strcmp0(verb, "quests") == 0 && n == 2) {
		act_quests(self, account, (gint)g_ascii_strtoll(words[1], NULL, 10));
	} else if (g_strcmp0(verb, "claim") == 0 && n == 4) {
		if (!lf_server_content_claim(self, account, (gint)g_ascii_strtoll(words[3], NULL, 10), words[1],
		                             (guint)g_ascii_strtoull(words[2], NULL, 10), &error))
			send_line(self, account, "%s", error->message);
	} else if (g_strcmp0(verb, "ledger") == 0) {
		send_ledger(self, account, ledger);
	} else if (g_strcmp0(verb, "sigils") == 0) {
		ledger_say_sigils(self, account, ledger);
	} else if (g_strcmp0(verb, "firmament") == 0) {
		ledger_say_firmament(self, account, ledger);
	} else if (g_strcmp0(verb, "attune") == 0 && n == 2) {
		if (lf_content_ledger_attune(ledger, words[1], &error)) {
			send_line(self, account, "Attuned %s.", words[1]);
			send_ledger(self, account, ledger);
		} else {
			send_line(self, account, "%s", error->message);
		}
	} else if (g_strcmp0(verb, "unattune") == 0 && n == 2) {
		if (lf_content_ledger_unattune(ledger, words[1])) {
			send_line(self, account, "%s is no longer attuned.", words[1]);
			send_ledger(self, account, ledger);
		} else {
			send_line(self, account, "%s is not attuned.", words[1]);
		}
	} else if (g_strcmp0(verb, "unlock") == 0 && n == 2) {
		if (lf_content_ledger_unlock_node(ledger, words[1], &error)) {
			send_line(self, account, "A star of the Firmament lights: %s.", words[1]);
			send_ledger(self, account, ledger);
		} else {
			send_line(self, account, "%s", error->message);
		}
	} else if (g_strcmp0(verb, "refund") == 0 && n == 2) {
		if (lf_content_ledger_refund_node(ledger, words[1], &error)) {
			send_line(self, account, "The star %s goes dark and its points are yours again.", words[1]);
			send_ledger(self, account, ledger);
		} else {
			send_line(self, account, "%s", error->message);
		}
	} else if (g_strcmp0(verb, "respec") == 0) {
		act_respec(self, account, ledger);
	} else {
		send_line(self, account, "/content [list|status|start super ID|start elite GRADE|leave|harpoon|quests REGION|"
		          "ledger|sigils|attune ID|unattune ID|firmament|unlock ID|refund ID|respec]");
	}
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* The tick, the schedules, the signals                               */

static void
on_event_due(
	LfServerWorld *world,
	const gchar   *name,
	guint64        occurrence,
	gpointer       user_data
){
	LfServerContent *self;

	(void)world;
	self = LF_SERVER_CONTENT(user_data);
	if (!lf_server_content_is_enabled(self))
		return;
	if (g_str_has_prefix(name, "content-elite:")) {
		const LfEliteGateDef *grade;

		grade = lf_content_catalogue_find_elite_gate(self->catalogue, name + strlen("content-elite:"));
		if (grade != NULL && lf_server_config_get_content_elite_gates(config_of(self)) &&
		    lf_gates_schedule_window(grade_seed(self, grade), occurrence, (guint)grade->chance,
		                             (guint64)grade->interval_hours * 3600, NULL))
			lf_server_content_open_elite_gate(self, grade->id, NULL);
	} else if (g_str_has_prefix(name, "content-serpent:")) {
		const LfSerpentDef *def;

		def = lf_content_catalogue_find_serpent(self->catalogue, name + strlen("content-serpent:"));
		if (def != NULL && lf_server_config_get_content_serpents(config_of(self)))
			serpent_due(self, def, occurrence);
	}
}

static void
on_player_left(
	LfServer    *server,
	const gchar *account,
	gpointer     user_data
){
	LfServerContent *self;
	guint i;

	(void)server;
	self = LF_SERVER_CONTENT(user_data);
	g_hash_table_remove(self->harpoon_ready, account);
	g_hash_table_remove(self->claim_ready, account);
	g_hash_table_remove(self->claim_at, account);
	/* the realm stops: the runs are kept as they are for its restart */
	if (self->stopping)
		return;
	/* a run with nobody left ends; the others go on without the one who left */
	for (i = 0; i < self->runs->len; i++) {
		Run *run;
		guint j;

		run = (Run *)g_ptr_array_index(self->runs, i);
		if (run->done)
			continue;
		for (j = 0; j < run->members->len; j++) {
			if (g_strcmp0((const gchar *)g_ptr_array_index(run->members, j), account) == 0) {
				g_ptr_array_remove_index(run->members, j);
				break;
			}
		}
		if (count_humans(self, run) == 0)
			end_run(self, run, FALSE, "everyone left");
	}
}

/* the windows of the Elite Gates and the serpents, made once */
static void
schedule_events(LfServerContent *self)
{
	guint i;

	self->scheduled = TRUE;
	for (i = 0; i < lf_content_catalogue_get_elite_gate_count(self->catalogue); i++) {
		g_autofree gchar *name = NULL;
		const LfEliteGateDef *grade;

		grade = lf_content_catalogue_get_elite_gate(self->catalogue, i);
		name = g_strconcat("content-elite:", grade->id, NULL);
		lf_server_world_schedule(self->world, name, (guint64)grade->interval_hours * 3600, 0, FALSE);
	}
	for (i = 0; i < lf_content_catalogue_get_serpent_count(self->catalogue); i++) {
		g_autofree gchar *name = NULL;
		const LfSerpentDef *def;

		def = lf_content_catalogue_get_serpent(self->catalogue, i);
		name = g_strconcat("content-serpent:", def->id, NULL);
		lf_server_world_schedule(self->world, name, (guint64)def->interval_hours * 3600, 0, FALSE);
	}
}

void
lf_server_content_tick(
	LfServerContent *self,
	gdouble          step
){
	gint64 now_us;
	guint i;

	g_return_if_fail(LF_IS_SERVER_CONTENT(self));

	if (!lf_server_content_is_enabled(self))
		return;
	if (!self->scheduled)
		schedule_events(self);
	now_us = g_get_monotonic_time();

	/* the runs: the time they may last, the lingering of the ended */
	for (i = self->runs->len; i > 0; i--) {
		Run *run;

		run = (Run *)g_ptr_array_index(self->runs, i - 1);
		/* a run resumed after a restart: its wings once the realm's
		 * session reads them (librefall-server sets it after the content) */
		if (!run->registered && self->source != NULL) {
			g_autoptr(GError) error = NULL;

			if (!register_wings(self, run, &error))
				g_message("online server: the resumed %s: %s", run->id, error->message);
			run->registered = TRUE;
		}
		if (!run->done) {
			if ((now_us - run->started_us) / G_USEC_PER_SEC >= (gint64)lf_server_config_get_content_run_seconds(config_of(self)))
				end_run(self, run, FALSE, "timed out");
		} else {
			run->linger -= step;
			if (run->linger <= 0.0)
				g_ptr_array_remove_index(self->runs, i - 1);
		}
	}
	expire_elite_gates(self);
	tick_serpent(self, step);
}

void
lf_server_content_clear(LfServerContent *self)
{
	guint i;

	g_return_if_fail(LF_IS_SERVER_CONTENT(self));

	/* M19 integration: the runs are not ended: the world record keeps
	 * them (the "bigcontent" section) and a restarted realm resumes
	 * them; the serpent goes with the realm */
	(void)i;
	self->stopping = TRUE;
	g_clear_object(&self->serpent);
	g_clear_pointer(&self->serpent_room, g_free);
}

/* ------------------------------------------------------------------ */
/* The object                                                         */

static void
lf_server_content_dispose(GObject *object)
{
	LfServerContent *self;

	self = LF_SERVER_CONTENT(object);
	if (self->world != NULL) {
		lf_server_world_remove_section_provider(self->world, LF_SERVER_CONTENT_SECTION);
		self->world = NULL;
	}
	g_clear_object(&self->serpent);
	g_clear_object(&self->quests);
	g_clear_object(&self->source);
	G_OBJECT_CLASS(lf_server_content_parent_class)->dispose(object);
}

static void
lf_server_content_finalize(GObject *object)
{
	LfServerContent *self;

	self = LF_SERVER_CONTENT(object);
	g_clear_pointer(&self->runs, g_ptr_array_unref);
	g_clear_pointer(&self->elite_gates, g_ptr_array_unref);
	g_clear_pointer(&self->shared, g_hash_table_unref);
	g_clear_pointer(&self->harpoon_ready, g_hash_table_unref);
	g_clear_pointer(&self->claim_ready, g_hash_table_unref);
	g_clear_pointer(&self->claim_at, g_hash_table_unref);
	g_clear_pointer(&self->serpent_room, g_free);
	g_clear_pointer(&self->catalogue, lf_content_catalogue_unref);
	g_clear_pointer(&self->refused, g_variant_unref);
	G_OBJECT_CLASS(lf_server_content_parent_class)->finalize(object);
}

static void
lf_server_content_class_init(LfServerContentClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_server_content_dispose;
	object_class->finalize = lf_server_content_finalize;
	signals[SIGNAL_RUN_ENDED] = g_signal_new("run-ended", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL,
	                                         NULL, G_TYPE_NONE, 2, G_TYPE_STRING, G_TYPE_BOOLEAN);
	signals[SIGNAL_SERPENT_SLAIN] = g_signal_new("serpent-slain", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL,
	                                             NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRING);
	signals[SIGNAL_QUEST_COMPLETED] = g_signal_new("quest-completed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
	                                               NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRING);
}

static void
lf_server_content_init(LfServerContent *self)
{
	self->runs = g_ptr_array_new_with_free_func(run_free);
	self->elite_gates = g_ptr_array_new_with_free_func(elite_gate_free);
	self->shared = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, shared_free);
	self->harpoon_ready = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->claim_ready = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->claim_at = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, claim_spot_free);
}

LfContentCatalogue *
lf_server_content_get_catalogue(LfServerContent *self)
{
	g_return_val_if_fail(LF_IS_SERVER_CONTENT(self), NULL);
	return self->catalogue;
}

void
lf_server_content_set_catalogue(
	LfServerContent    *self,
	LfContentCatalogue *catalogue
){
	g_return_if_fail(LF_IS_SERVER_CONTENT(self));
	g_return_if_fail(catalogue != NULL);

	lf_content_catalogue_ref(catalogue);
	g_clear_pointer(&self->catalogue, lf_content_catalogue_unref);
	self->catalogue = catalogue;
	lf_server_world_set_content_catalogue(self->world, catalogue);
	/* the clock's windows are made per entry: make them again */
	if (self->scheduled) {
		self->scheduled = FALSE;
		schedule_events(self);
	}
}

gboolean
lf_server_content_load_catalogue(
	LfServerContent  *self,
	GError          **error
){
	g_auto(GStrv) paths = NULL;
	LfContentCatalogue *catalogue;

	g_return_val_if_fail(LF_IS_SERVER_CONTENT(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	paths = lf_server_config_list_content_catalogue(config_of(self));
	if (paths[0] == NULL)
		return TRUE;
	catalogue = lf_content_catalogue_parse_overlay_files(lf_content_catalogue_get_builtin(),
	                                                     (const gchar * const *)paths, error);
	if (catalogue == NULL)
		return FALSE;
	lf_server_content_set_catalogue(self, catalogue);
	g_message("online server: the big content runs %u overlay(s) of content-catalogue", g_strv_length(paths));
	lf_content_catalogue_unref(catalogue);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* M19 integration: runs and open Elite Gates kept across a restart    */

/* the world record's "bigcontent" section v1: the runs and the gates */
static GVariant *
save_state(gpointer user_data)
{
	LfServerContent *self;
	GVariantBuilder runs;
	GVariantBuilder gates;
	GVariantDict dict;
	gint64 now_us;
	guint i;

	self = LF_SERVER_CONTENT(user_data);
	/* never lost: a section this realm could not read stays as stored */
	if (self->refused != NULL)
		return g_variant_ref(self->refused);
	now_us = g_get_monotonic_time();
	g_variant_builder_init(&runs, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < self->runs->len; i++) {
		GVariantBuilder members;
		GVariantBuilder locked;
		GHashTableIter iter;
		gpointer key;
		GVariantDict r;
		Run *run;
		guint j;

		run = (Run *)g_ptr_array_index(self->runs, i);
		if (run->done)
			continue;
		g_variant_builder_init(&members, G_VARIANT_TYPE("as"));
		for (j = 0; j < run->members->len; j++)
			g_variant_builder_add(&members, "s", (const gchar *)g_ptr_array_index(run->members, j));
		g_variant_builder_init(&locked, G_VARIANT_TYPE("as"));
		g_hash_table_iter_init(&iter, run->locked);
		while (g_hash_table_iter_next(&iter, &key, NULL))
			g_variant_builder_add(&locked, "s", (const gchar *)key);
		g_variant_dict_init(&r, NULL);
		g_variant_dict_insert(&r, "serial", "u", run->serial);
		g_variant_dict_insert(&r, "kind", "s", run->kind);
		g_variant_dict_insert(&r, "def", "s", run->def_id);
		g_variant_dict_insert(&r, "leader", "s", run->leader);
		g_variant_dict_insert_value(&r, "members", g_variant_builder_end(&members));
		g_variant_dict_insert_value(&r, "locked", g_variant_builder_end(&locked));
		g_variant_dict_insert(&r, "size", "u", run->size);
		g_variant_dict_insert(&r, "level", "i", run->level);
		g_variant_dict_insert(&r, "seed", "t", run->seed);
		g_variant_dict_insert(&r, "wing", "u", run->wing);
		g_variant_dict_insert(&r, "cleared", "u", run->cleared);
		g_variant_dict_insert(&r, "age", "x", MAX(now_us - run->started_us, (gint64)0));
		g_variant_dict_insert_value(&r, "keepers",
		                            g_variant_new_fixed_array(G_VARIANT_TYPE_UINT32, run->keepers->data,
		                                                      run->keepers->len, sizeof(guint32)));
		g_variant_builder_add_value(&runs, g_variant_dict_end(&r));
	}
	g_variant_builder_init(&gates, G_VARIANT_TYPE("a(stt)"));
	for (i = 0; i < self->elite_gates->len; i++) {
		EliteGate *gate;

		gate = (EliteGate *)g_ptr_array_index(self->elite_gates, i);
		g_variant_builder_add(&gates, "(stt)", gate->grade, gate->opened_at, gate->closes_at);
	}
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "next-run", "u", self->next_run);
	g_variant_dict_insert_value(&dict, "runs", g_variant_builder_end(&runs));
	g_variant_dict_insert_value(&dict, "gates", g_variant_builder_end(&gates));
	return g_variant_dict_end(&dict);
}

/*
 * restore_state:
 * The stored runs come back as they were (their seed grows the same
 * wings; the rooms' memories keep what was slain), with their time
 * counted from where it stopped; a run of an entry the catalogue no
 * longer has is dropped.  The open Elite Gates come back.  A malformed
 * section changes nothing and is refused.
 */
static gboolean
restore_state(
	LfServerContent  *self,
	GVariant         *state,
	GError          **error
){
	g_autoptr(GVariant) runs = NULL;
	g_autoptr(GVariant) gates = NULL;
	g_autoptr(GPtrArray) staged = NULL;
	GVariantIter iter;
	GVariant *entry;
	guint32 next_run;
	gint64 now_us;

	if (!g_variant_lookup(state, "next-run", "u", &next_run) ||
	    (runs = g_variant_lookup_value(state, "runs", G_VARIANT_TYPE("aa{sv}"))) == NULL ||
	    (gates = g_variant_lookup_value(state, "gates", G_VARIANT_TYPE("a(stt)"))) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "the big content section is malformed");
		return FALSE;
	}
	now_us = g_get_monotonic_time();
	staged = g_ptr_array_new_with_free_func(run_free);
	g_variant_iter_init(&iter, runs);
	while ((entry = g_variant_iter_next_value(&iter)) != NULL) {
		g_autoptr(GVariant) owned = entry;
		g_autoptr(GVariant) members = NULL;
		g_autoptr(GVariant) locked = NULL;
		g_autoptr(GVariant) keepers = NULL;
		const LfSuperDungeonDef *super;
		const LfEliteGateDef *grade;
		const gchar *kind;
		const gchar *def;
		const gchar *leader;
		const guint32 *list;
		GVariantIter it;
		const gchar *account;
		gint64 age;
		gsize n;
		Run *run;
		guint i;

		run = g_new0(Run, 1);
		run->members = g_ptr_array_new_with_free_func(g_free);
		run->locked = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
		run->rooms = g_ptr_array_new_with_free_func(g_free);
		run->keepers = g_array_new(FALSE, TRUE, sizeof(guint32));
		g_ptr_array_add(staged, run);
		if (!g_variant_lookup(owned, "serial", "u", &run->serial) ||
		    !g_variant_lookup(owned, "kind", "&s", &kind) || !g_variant_lookup(owned, "def", "&s", &def) ||
		    !g_variant_lookup(owned, "leader", "&s", &leader) ||
		    !g_variant_lookup(owned, "size", "u", &run->size) || !g_variant_lookup(owned, "level", "i", &run->level) ||
		    !g_variant_lookup(owned, "seed", "t", &run->seed) || !g_variant_lookup(owned, "wing", "u", &run->wing) ||
		    !g_variant_lookup(owned, "cleared", "u", &run->cleared) || !g_variant_lookup(owned, "age", "x", &age) ||
		    (members = g_variant_lookup_value(owned, "members", G_VARIANT_TYPE_STRING_ARRAY)) == NULL ||
		    (locked = g_variant_lookup_value(owned, "locked", G_VARIANT_TYPE_STRING_ARRAY)) == NULL ||
		    (keepers = g_variant_lookup_value(owned, "keepers", G_VARIANT_TYPE("au"))) == NULL ||
		    (g_strcmp0(kind, "super") != 0 && g_strcmp0(kind, "elite") != 0) || run->serial == 0 || age < 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "a stored run is malformed");
			return FALSE;
		}
		run->kind = g_strdup(kind);
		run->def_id = g_strdup(def);
		run->leader = g_strdup(leader);
		run->id = g_strdup_printf("run-%u", run->serial);
		g_variant_iter_init(&it, members);
		while (g_variant_iter_next(&it, "&s", &account))
			g_ptr_array_add(run->members, g_strdup(account));
		g_variant_iter_init(&it, locked);
		while (g_variant_iter_next(&it, "&s", &account))
			g_hash_table_add(run->locked, g_strdup(account));
		list = (const guint32 *)g_variant_get_fixed_array(keepers, &n, sizeof(guint32));
		if (n > 0)
			g_array_append_vals(run->keepers, list, (guint)n);
		run->started_us = now_us - age;
		super = g_strcmp0(kind, "super") == 0 ? lf_content_catalogue_find_super_dungeon(self->catalogue, def)
		                                     : NULL;
		grade = g_strcmp0(kind, "elite") == 0 ? lf_content_catalogue_find_elite_gate(self->catalogue, def)
		                                     : NULL;
		if (super == NULL && grade == NULL) {
			/* the catalogue no longer has it: the run is gone */
			g_ptr_array_remove(staged, run);
			continue;
		}
		run->map_x = super != NULL ? super->map_x : grade->map_x;
		run->map_y = super != NULL ? super->map_y : grade->map_y;
		lf_group_scale_compute(run->size, run->level, &run->scale);
		if (grade != NULL)
			run->elite_wing = lf_elite_gate_make_wing(grade, run->level);
		run->n_wings = super != NULL ? super->wings->len : 1;
		if (run->wing >= run->n_wings)
			run->wing = run->n_wings - 1;
		for (i = 0; i < run->n_wings; i++) {
			g_autofree gchar *tag = NULL;

			tag = wing_tag(run, i);
			g_ptr_array_add(run->rooms, lf_super_wing_room_key(run->map_x, run->map_y, tag));
		}
		if (run->keepers->len < run->n_wings)
			g_array_set_size(run->keepers, run->n_wings);
	}
	/* --- apply --- */
	self->next_run = MAX(self->next_run, next_run);
	while (staged->len > 0)
		g_ptr_array_add(self->runs, g_ptr_array_steal_index(staged, 0));
	{
		const gchar *grade;
		guint64 opened;
		guint64 closes;

		g_variant_iter_init(&iter, gates);
		while (g_variant_iter_next(&iter, "(&stt)", &grade, &opened, &closes)) {
			EliteGate *gate;

			gate = g_new0(EliteGate, 1);
			gate->grade = g_strdup(grade);
			gate->opened_at = opened;
			gate->closes_at = closes;
			g_ptr_array_add(self->elite_gates, gate);
		}
	}
	return TRUE;
}

LfServerContent *
lf_server_content_new(LfServer *server)
{
	LfServerContent *self;
	g_autofree gchar *realm = NULL;

	g_return_val_if_fail(LF_IS_SERVER(server), NULL);

	self = (LfServerContent *)g_object_new(LF_TYPE_SERVER_CONTENT, NULL);
	self->server = server;
	self->world = lf_server_get_world(server);
	self->catalogue = lf_content_catalogue_ref(lf_content_catalogue_get_builtin());
	/* the realm's own seed: the same on every start, another for another realm */
	realm = g_strdup(lf_server_get_realm_name(server));
	self->realm_seed = mix64(hash_string(realm != NULL ? realm : "realm"));
	g_signal_connect_object(self->world, "event-due", G_CALLBACK(on_event_due), self, (GConnectFlags)0);
	g_signal_connect_object(self->world, "foe-died", G_CALLBACK(on_foe_died), self, (GConnectFlags)0);
	g_signal_connect_object(server, "player-left", G_CALLBACK(on_player_left), self, (GConnectFlags)0);
	/* M19 integration: the runs and open gates a stopped realm kept */
	lf_server_world_add_section_provider(self->world, LF_SERVER_CONTENT_SECTION, save_state, self, NULL);
	{
		g_autoptr(GVariant) record = NULL;
		g_autoptr(GVariant) section = NULL;
		g_autoptr(GError) error = NULL;

		record = lf_server_store_load_record(lf_server_get_store(server), LF_SERVER_RECORD_WORLD, NULL, &error);
		section = record != NULL ? g_variant_lookup_value(record, LF_SERVER_CONTENT_SECTION, G_VARIANT_TYPE_VARDICT)
		                         : NULL;
		if (section != NULL && !restore_state(self, section, &error)) {
			g_warning("online server: the stored big content is refused (kept as stored): %s", error->message);
			self->refused = g_variant_ref(section);
		}
	}
	return self;
}
