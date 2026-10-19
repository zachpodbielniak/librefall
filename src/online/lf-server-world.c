/*
 * lf-server-world.c - the shared world on the server
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M17 unit U17.1.  Everything here runs on the server's thread at the
 * realm's fixed tick (lf_server_world_tick() from LfServer's on_tick):
 *
 *   rooms       a room with players gets a Sim from its plan (or from its
 *               memory when it was here recently); foes pick the nearest
 *               player within foe-aggro-radius, walk to them in a straight
 *               line (the server has no geometry: the clients draw the
 *               foes where the server says) and strike every
 *               foe-attack-interval; players strike with world-action
 *               "attack" (reach, rate and the dice are the server's);
 *               doors and containers answer "use", "open" and "take";
 *               every change is published through the LfServerRoom.  A
 *               room empty for ROOM_SLEEP_US is written to its memory
 *               record and put to sleep.
 *   players     a realm character per playing account (the cloud save):
 *               health, gold, renown, kills, deaths, the items the server
 *               handed out, the worn ones, the last receipts.  Loaded at
 *               join, written at important transactions and at leave.
 *   clock       one LfWorldTime driven by the tick at world-time-scale;
 *               every player gets it at join and every CLOCK_EVERY_US;
 *               scheduled events fire on it.
 *   receipts    HMAC-SHA256 over (kind, serial, time, body) with a
 *               32-byte key from a 0600 file: what the server signed, no
 *               client can make up.
 *   mail        letters wait in the recipient's mailbox record for
 *               mail-delay seconds, their gold and items already taken
 *               from the sender.
 *
 * Nothing a client sends is trusted: every request is checked against
 * the server's own state (the player's authoritative position, the
 * room, the character's inventory and gold) and a refusal changes
 * nothing.
 */

#include "librefall.h"
#include "online/lf-server-world-private.h"
#include "online/lf-server-combat-private.h"
#include "online/lf-server-pvp-private.h"
#include "online/lf-walk-grid-private.h"

#include <errno.h>
#include <math.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <glib/gstdio.h>

/* an empty room sleeps (its memory written) after this */
#define ROOM_SLEEP_US (2 * G_TIME_SPAN_SECOND)

/* every player gets the clock again this often */
#define CLOCK_EVERY_US (30 * G_TIME_SPAN_SECOND)

/* the characters and the counters are written this often */
#define SAVE_EVERY_US (60 * G_TIME_SPAN_SECOND)

/* how near a foe must be to strike, and how fast it walks without a plan's speed */
#define FOE_REACH (2.0)
#define FOE_SPEED (3.0)

/* the gaps unit: the height of a flying foe's middle, the line it flies */
#define FOE_FLY_MIDDLE (1.0)

/* the chance in percent a foe's blow lands (foes of the plan's dice) */
#define FOE_HIT_CHANCE (70)

/* DFU's classic AI rate (EnemyMotor's classic update, 16 per second) */
#define CLASSIC_INTERVAL (0.0625)

/* a player who rests and moves further than this stops resting */
#define REST_MOVE (1.0)

/* plan limits (lf_server_world_check_plan()) */
#define PLAN_MAX_OBJECTS (2048)
#define PLAN_MAX_ITEMS (64)
#define PLAN_MAX_HEALTH (100000)
#define PLAN_MAX_LOCK (255)

/* import bounds */
#define IMPORT_MAX_LEVEL (100)
#define IMPORT_MAX_GOLD (1000000u)
#define IMPORT_MAX_ITEM_VALUE (1000000)

/* a new realm character */
#define NEW_HEALTH (25)

#define KEY_BYTES (32)

/* DFU's transportation group indices (lf-travel.c): the small cart and the horse */
#define TRANSPORT_CART  (0)
#define TRANSPORT_HORSE (1)

/* G1: the ids of an exterior's encounters (above any plan's own) */
#define ENCOUNTER_ID_BASE (0xE0000000u)

/* G1: the most classic minutes one tick rolls encounters for (a jump of the clock) */
#define ENCOUNTER_CATCH_UP (60u)

typedef struct {
	guint64  id;
	gchar   *name;
	guint8   tier;
	guint32  value;
	GBytes  *state;
} Item;

typedef struct {
	guint32    id;
	guint64    entity;
	gchar     *name;
	gint32     mobile;
	guint      level;
	guint      max_health;
	guint      health;
	guint      damage_min;
	guint      damage_max;
	guint      armor;
	gdouble    speed;
	gdouble    home[3];
	gdouble    pos[3];
	gdouble    yaw;
	gboolean   alive;
	gint64     respawn_at;   /* Unix seconds, 0: none */
	gchar     *target;       /* the account it fights */
	gdouble    cooldown;
	guint      gold;         /* its body's gold and items when dead */
	GPtrArray *items;        /* Item* */
	guint      plan_gold;    /* what it carries when it (re)spawns */
	GVariant  *plan_items;   /* a(syuay) */
	GHashTable *damagers;    /* account -> GUINT damage */
	guint32    published;    /* the flags last published */
	/* U17.5: the classic body the formulas take (an LfEnemy of the
	 * catalog; NULL: the plan's own dice), an archer's bow, what the
	 * mobile does, the walk along a path and the classic tick */
	LfEntity  *body;
	LfItem    *bow;
	gboolean   opens_doors;
	gboolean   ranged;
	gboolean   caster;
	gfloat    *path;         /* waypoints, three floats each */
	guint      path_n;
	guint      path_i;
	gdouble    path_goal[3];
	gdouble    path_age;
	gboolean   path_failed;
	gdouble    classic;      /* seconds to its next classic AI tick */
	gboolean   seen;         /* its target was in sight at the last look */
	gboolean   transient;    /* M19: a raid's foe: never remembered, never respawns */
	gboolean   skinned;      /* G1: its body was skinned (once a death) */
	gboolean   ally;         /* M19: a defender of the town (the town watch): fights the
	                          * other foes, is never attacked by players */
	guint32    target_foe;   /* M19: the foe it fights (an ally's quarry, or the ally a
	                          * hostile foe turned on), 0: none */
	/* the gaps unit: DFU's enhanced combat moves (foe-tactics) */
	gboolean   move_in;      /* closes in to strike (else keeps away) */
	gdouble    move_in_timer;/* seconds until it sizes its target up again */
	gdouble    retreat_mult; /* how far it keeps away, in reaches */
	gboolean   do_strafe;
	gboolean   strafe_left;
	gdouble    strafe_timer; /* seconds of this strafe decision left */
	gboolean   retreating;
	/* the gaps unit: a flying (or spectral) mobile flies straight at
	 * what it sees instead of walking the walk mesh */
	gboolean   flies;
	/* the gaps unit (G2): an aquatic mobile never leaves the water */
	gboolean   aquatic;
	/* the gaps unit G5: a guard of the realm's law (or a revenant) fights
	 * only the player it came for (NULL: any player) */
	gchar     *pursues;
	/* the gaps unit G5: a delve's elite or champion (LfFoeRank) and its
	 * powers (LfFoeAffix bits: the fire aura burns), a revenant's ledger
	 * id, the guards of the town watch an ordinary fight called */
	guint      rank;
	guint      affixes;
	gdouble    aura_clock;
	guint      revenant;
} Foe;

typedef struct {
	guint32  id;
	guint64  entity;
	gdouble  pos[3];
	gboolean open;
	gboolean locked;
	guint    lock;         /* the classic lock level, 0 when not locked */
	gchar   *key;          /* the gaps unit G5: the realm item's name that opens it, NULL none */
} Door;

typedef struct {
	guint32    id;
	guint64    entity;
	gchar     *name;
	gdouble    pos[3];
	guint      gold;
	GPtrArray *items;        /* Item* */
} Container;

/* the gaps unit (G2): a non-combatant (a standing person) or a prop
 * (furniture) of a plan: published, never touched */
typedef struct {
	guint32             id;
	LfOnlineEntityKind  kind;     /* NPC or PROP */
	gchar              *name;
	gdouble             pos[3];
	gdouble             yaw;
	guint32             flags;    /* a person's look, a prop's model */
	guint64             entity;
} Figure;

typedef struct {
	gchar      *key;
	GHashTable *figures;     /* GUINT id -> Figure* (G2) */
	GHashTable *foes;        /* GUINT id -> Foe* */
	GHashTable *doors;       /* GUINT id -> Door* */
	GHashTable *containers;  /* GUINT id -> Container* */
	gdouble     spawn[3];
	gboolean    inn;
	gint64      empty_since; /* monotonic µs, 0 while somebody is here */
	LrgNavLevel *level;      /* U17.5: walk and sight (NULL: walk straight, see all) */
	gboolean    allies;      /* M19: a living guard of the town watch stands here (this tick) */
	GArray     *stones;      /* the gaps unit G5: resurrection stones (gdouble x, y, z each;
	                          * the first the entrance's), NULL until a dungeon's are lit */
	gboolean    watch_called; /* the gaps unit G5: town-watch's guards stand for an ordinary fight */
	gdouble     watch_quiet;  /* seconds since a foe last fought a player here */
	gint        town;         /* -1 not known yet, 0 no town, 1 a town's room */
	/* G1: a server-run exterior (the plan's "exterior" and "heights") */
	gboolean    exterior;
	gint        climate;     /* CLIMATE.PAK world climate of the pixel */
	gboolean    has_rect;
	gdouble     rect[4];     /* the location's area: x min, z min, x max, z max */
	gdouble    *heights;     /* n * n ground heights: row j at z = -j * step, column i at x = i * step */
	guint       n_heights;   /* n, 0 without */
	LfWalkGrid *grid;        /* G1: the exterior's walk grid ("walk"), NULL without */
	GArray     *entrances;   /* G1: gdouble x, y, z: where players come in ("entrances"), NULL without */
	guint64     minute;      /* the last classic minute the encounters were rolled for */
	guint32     encounters;  /* encounter foes made (their ids) */
	GHashTable *told;        /* accounts told that the realm runs the room */
} Sim;

typedef struct {
	gchar     *account;
	gboolean   guest;
	gchar     *name;
	gchar     *class_name;
	guint      level;
	guint      health;
	guint      max_health;
	guint      gold;
	guint8     attributes[LF_WORLD_ATTRIBUTES];
	guint8     skills[LF_WORLD_SKILLS];
	/* the gaps unit: the uses tallied towards each skill's next point
	 * (the "progress" section) */
	guint16    skill_uses[LF_WORLD_SKILLS];
	gint       renown;
	guint      kills;
	guint      deaths;
	gboolean   imported;
	gint64     created;
	GPtrArray *items;        /* Item* */
	GArray    *equipped;     /* guint64 */
	GPtrArray *history;      /* GVariant* receipts, newest last */
	/* M18: the realm character's materials (a crafting resource name,
	 * "m-MATERIAL-TIER", -> gint64*) and whether the game's professions
	 * and materials bag were imported once */
	GHashTable *materials;
	gboolean   crafts_imported;
	LfContentLedger *ledger; /* M19 (U19.4): sigils, the Firmament, lockouts */
	/* runtime only */
	gboolean   online;
	gboolean   dead;
	gint64     respawn_at_us;
	gboolean   resting;
	gdouble    rest_at[3];
	gdouble    heal;         /* fraction of a point of health */
	gdouble    heal_report;  /* seconds since the last healed event */
	gint64     last_blow_us;
	GHashTable *failed_picks; /* "room:door" -> GUINT Lockpicking it failed with */
	GByteArray *upload;      /* a cloud save arriving in chunks */
	gchar     *upload_slot;
	guint      upload_next;
	gboolean   travelling;
	gboolean   owns_ship;    /* G1: the "ship" section: the game's ship, brought once */
	gint64     ship_imported; /* G1: when it was brought (Unix seconds), 0: never */
	gint       arrival_x;    /* G1: the pixel the realm's last journey arrived at */
	gint       arrival_y;
	gint64     arrival_until_us; /* G1: until when its arrival may come (0: none) */
	gdouble    travel_left;  /* real seconds still to wait */
	gdouble    travel_at[3];
	guint64    travel_target;
	LfTravelPlan travel_plan; /* the server's plan of the journey */
	gchar     *travel_name;
	gchar     *travel_leader; /* U19.1: on this leader's party journey */
	guint64    open_container;
	gboolean   dirty;
	/* U17.3: runtime spell points (never stored: full at join), the foe
	 * last struck (the party's focus), the heal and taunt cooldowns */
	guint      magicka;
	guint      max_magicka;
	gdouble    magicka_regen;
	guint64    last_target;
	gint64     heal_ready_us;
	gint64     taunt_ready_us;
	/* U17.5: the classic body the formulas and spells take (built from
	 * the character when stale), the bow's and the spells' pace */
	LfEntity  *body;
	gboolean   body_stale;
	gint64     shot_ready_us;
	gint64     cast_ready_us;
	/* U19.2: the PvP tally (character v3) and, at runtime, a death that
	 * PvP stands up again (never by itself: an arena's fallen) */
	LfServerPvpTally pvp;
	GPtrArray *titles;       /* gchar* */
	gboolean   pvp_dead;
	gboolean   respawn_never;
	/* the gaps unit G5: the realm's WoW style death (the "spirit"
	 * section): the state, the death's serial (its deaths count), the
	 * corpse, where the release put the ghost, a standing offer, the
	 * resurrection sickness and the last resurrection's answer (asked
	 * again, it is sent again: exactly once) */
	LfSpiritState spirit;
	guint      spirit_serial;
	gchar     *spirit_killer;
	gchar     *corpse_room;
	gdouble    corpse[3];
	gchar     *home_room;
	gdouble    home[3];
	gint       home_map[2];
	gchar     *home_name;
	gchar     *home_kind;    /* "stone", "healer" or "place" */
	gchar     *offer_from;   /* the account that offers */
	gchar     *offer_name;
	gint64     offer_until;  /* Unix seconds, 0: until declined */
	gint64     sick_until;   /* Unix seconds, 0: not sick */
	guint      sick_attributes;
	guint      risen_serial;
	gchar     *risen;        /* the "risen" text of that resurrection */
	gchar     *spirit_room;  /* runtime: the room whose stones were sent last */
	gchar     *woke_room;    /* runtime (the gaps unit G5): the room last made sure to run */
	/* the gaps unit (G4): Daggerfall's guild memberships brought over
	 * (the "guilds" section): (name, rank, title) per guild, and the
	 * import's layout version (0: never imported) */
	GVariant  *guilds;       /* a(sus) */
	guint      guilds_version;
	/* the gaps unit (G4): the bank vault (the "vault" section): the items
	 * kept, and the intents of the last moves (each carried out once) */
	GPtrArray *vault;        /* Item* */
	GPtrArray *vault_done;   /* gchar*, oldest first */
} Character;

typedef struct {
	gchar    *name;
	guint64   period;
	guint64   offset;
	gboolean  announce;
	gint64    last;          /* the last occurrence fired (-1: none yet) */
} Schedule;

typedef struct {
	gchar                 *name;
	LfServerSectionFunc    func;
	gpointer               data;
	GDestroyNotify         destroy;
} SectionProvider;

typedef struct {
	LfServerFoeProvider  func;
	gpointer             data;
	GDestroyNotify       destroy;
} Provider;

typedef struct {
	gchar   *recipient;
	gint64   deliver;        /* Unix seconds */
	gchar   *from;
	gchar   *subject;
	gboolean wait_online;    /* U19.1: told when the recipient is next online */
} Pending;

/* U17.5: an arrow or a spell in flight */
typedef struct {
	gchar                  *room;
	gboolean                spell;
	gchar                  *account;    /* the shooter or caster, NULL for a foe */
	guint32                 foe;        /* the shooting or casting foe's id, 0 for a player */
	guint64                 target;     /* the entity aimed at, 0 for a point (area at range) */
	gdouble                 from[3];
	gdouble                 aim[3];     /* where it was aimed (the target's chest then) */
	gdouble                 left;       /* seconds until it arrives */
	LfEffectBundleSettings *bundle;     /* a spell's */
	gchar                  *name;       /* the spell's name for events */
} Missile;

struct _LfServerWorld {
	GObject              parent_instance;
	LfServer            *server;      /* borrowed: the server owns its world */
	LfServerRoomSource  *source;
	LfServerRoomSource  *empty;       /* the default: plans without anything */
	LfItemTemplateTable *templates;
	LfWorldTime         *clock;
	gdouble              clock_frac;
	GHashTable          *sims;        /* room key -> Sim* */
	GHashTable          *forgotten;   /* M19 integration: room keys whose memory is never kept (closed instances) */
	GHashTable          *characters;  /* account -> Character* */
	GPtrArray           *schedules;   /* Schedule* */
	GPtrArray           *pending;     /* Pending*: undelivered letters */
	GPtrArray           *providers;   /* M19: Provider*: foes a room opens with */
	GPtrArray           *sections;    /* M19: SectionProvider*: extra sections of the world record */
	GRand               *rand;
	LfRandom            *random;      /* the classic rolls: picks, bashes, ambushes */
	LfMapsFile          *maps;        /* the server's map: journeys */
	LfContentCatalogue  *catalogue;   /* M19 (U19.4): what the characters' ledgers mean */
	LfWeather           *weather;     /* the realm's weather (built-in tables) */
	gint64               weather_day; /* the realm day rolled, -1 none */
	guint8               key[KEY_BYTES];
	guint64              serial;
	guint64              next_item;
	gint64               offset_us;   /* lf_server_world_advance() */
	gint64               last_clock_us;
	gint64               last_save_us;
	/* U17.5: server combat */
	LfEnemyCatalog      *enemies;     /* the foes' classic definitions */
	LfMagic             *magic;       /* standard spells for spellcasting foes, the registry */
	GHashTable          *levels;      /* room key -> LrgNavLevel* (kept across sleeps) */
	GPtrArray           *missiles;    /* Missile* */
	gdouble              magic_round; /* real seconds to the next magic round */
	LfServerHarmFunc     harm_func;
	gpointer             harm_data;
	GDestroyNotify       harm_destroy;
	LfServerCombatStats  stats;
	/* the gaps unit G5: the spirit healers of the server's map (built on
	 * first use), the clock of the stones' checkpoints */
	GPtrArray           *healers;
	gboolean             healers_tried;
	gdouble              spirit_clock;
	/* the gaps unit G5: awards held for guests away (account -> GPtrArray
	 * of GuestAward*), kept while the realm keeps guest tokens */
	GHashTable          *guest_awards;
	/* G1: who makes an exterior encounter's foe (the server's session) */
	LfServerGuildTravelFunc guild_travel;   /* G1: the guilds' travel benefits */
	gpointer             guild_travel_data;
	GDestroyNotify       guild_travel_destroy;
	LfServerFoeMaker     foe_maker;
	gpointer             foe_maker_data;
	GDestroyNotify       foe_maker_destroy;
};

G_DEFINE_FINAL_TYPE(LfServerWorld, lf_server_world, G_TYPE_OBJECT)

G_DEFINE_ENUM_TYPE(LfServerHarm, lf_server_harm,
	G_DEFINE_ENUM_VALUE(LF_SERVER_HARM_REFUSED, "refused"),
	G_DEFINE_ENUM_VALUE(LF_SERVER_HARM_LETHAL, "lethal"),
	G_DEFINE_ENUM_VALUE(LF_SERVER_HARM_YIELD, "yield"))

enum {
	SIGNAL_EVENT_DUE,
	SIGNAL_FOE_DIED,
	SIGNAL_PLAYER_DIED,
	SIGNAL_PLAYER_HARMED,
	SIGNAL_TRAVELLED,
	SIGNAL_FOE_HURT,
	SIGNAL_ENCOUNTER,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* the gaps unit: DFU's TallySkill clamp */
#define CHARACTER_MAX_SKILL_USES (20000)

static void sim_sleep(LfServerWorld *self, Sim *sim);
static void sim_apply_providers(LfServerWorld *self, Sim *sim);
static void character_tally_blow(LfServerWorld *self, Character *c);
static void character_tally(LfServerWorld *self, Character *c, LfSkill skill, gint amount);
static gboolean world_handle(LfServerWorld *self, const gchar *account, guint opcode,
                             GVariant *payload);
static void character_save(LfServerWorld *self, Character *c);
static void travel_stop(LfServerWorld *self, Character *c, const gchar *why);
static gboolean melee_foe_classic(LfServerWorld *self, Sim *sim, Character *c, gpointer foe);
static void melee_player(LfServerWorld *self, Character *c, const gchar *victim, const gdouble *at);
static void foe_make_body(LfServerWorld *self, Foe *foe);
static LrgNavLevel *room_level(LfServerWorld *self, const gchar *key, GVariant *plan);
static void sim_door_changed(Sim *sim, Door *door);
/* the gaps unit G5 */
static gboolean spirit_enabled(LfServerWorld *self);
static void spirit_died(LfServerWorld *self, Character *c, const gchar *room, const gchar *killer);
static guint8 character_attribute(LfServerWorld *self, Character *c, guint i);
static GVariant *character_spirit(Character *c);
static gboolean character_load_spirit(Character *c, GVariant *record, GError **error);
static void spirit_send(LfServerWorld *self, Character *c, const gchar *step, const gchar *name, gint number);
static void act_spirit(LfServerWorld *self, Character *c, guint64 target, const gchar *request, guint serial);
static void spirit_tick(LfServerWorld *self, gdouble step);
static void law_tick(LfServerWorld *self, Sim *sim);
static void room_wake(LfServerWorld *self, Character *c);
static gboolean account_is_guest(const gchar *account);
static gboolean sim_ground(Sim *sim, gdouble x, gdouble z, gdouble *out);

/* ------------------------------------------------------------------ */
/* Small things                                                       */

static gint64
now_us(LfServerWorld *self)
{
	return g_get_monotonic_time() + self->offset_us;
}

static gint64
now_unix(LfServerWorld *self)
{
	return g_get_real_time() / G_USEC_PER_SEC + self->offset_us / G_USEC_PER_SEC;
}

static void
item_free(gpointer data)
{
	Item *item;

	item = (Item *)data;
	g_free(item->name);
	g_clear_pointer(&item->state, g_bytes_unref);
	g_free(item);
}

static Item *
item_new(
	guint64      id,
	const gchar *name,
	guint8       tier,
	guint32      value,
	GBytes      *state
){
	Item *item;

	item = g_new0(Item, 1);
	item->id = id;
	item->name = g_strdup(name);
	item->tier = tier;
	item->value = value;
	item->state = state != NULL ? g_bytes_ref(state) : g_bytes_new(NULL, 0);
	return item;
}

/* "(tsyuay)" of an item */
static GVariant *
item_to_variant(Item *item)
{
	return g_variant_new("(tsyu@ay)", item->id, item->name, item->tier, item->value,
	                     g_variant_new_from_bytes(G_VARIANT_TYPE_BYTESTRING, item->state, TRUE));
}

/* a(tsyuay) -> Item*; @next numbers items without an id */
static GPtrArray *
items_from_variant(
	LfServerWorld *self,
	GVariant      *items
){
	GPtrArray *out;
	GVariantIter iter;
	guint64 id;
	const gchar *name;
	guint8 tier;
	guint32 value;
	GVariant *state;

	out = g_ptr_array_new_with_free_func(item_free);
	if (items == NULL || !g_variant_is_of_type(items, G_VARIANT_TYPE("a(tsyuay)")))
		return out;
	g_variant_iter_init(&iter, items);
	while (g_variant_iter_next(&iter, "(t&syu@ay)", &id, &name, &tier, &value, &state)) {
		g_autoptr(GBytes) bytes = NULL;

		bytes = g_variant_get_data_as_bytes(state);
		g_variant_unref(state);
		if (id == 0)
			id = self->next_item++;
		else if (id >= self->next_item)
			self->next_item = id + 1;
		g_ptr_array_add(out, item_new(id, name, tier, value, bytes));
	}
	return out;
}

static GVariant *
items_to_variant(GPtrArray *items)
{
	GVariantBuilder builder;
	guint i;

	g_variant_builder_init(&builder, G_VARIANT_TYPE("a(tsyuay)"));
	for (i = 0; items != NULL && i < items->len; i++)
		g_variant_builder_add_value(&builder, item_to_variant((Item *)g_ptr_array_index(items, i)));
	return g_variant_builder_end(&builder);
}

/* a plan's a(syuay) -> new Item* with realm-wide ids */
static GPtrArray *
items_from_plan(
	LfServerWorld *self,
	GVariant      *items
){
	GPtrArray *out;
	GVariantIter iter;
	const gchar *name;
	guint8 tier;
	guint32 value;
	GVariant *state;

	out = g_ptr_array_new_with_free_func(item_free);
	if (items == NULL)
		return out;
	g_variant_iter_init(&iter, items);
	while (g_variant_iter_next(&iter, "(&syu@ay)", &name, &tier, &value, &state)) {
		g_autoptr(GBytes) bytes = NULL;

		bytes = g_variant_get_data_as_bytes(state);
		g_variant_unref(state);
		g_ptr_array_add(out, item_new(self->next_item++, name, tier, value, bytes));
	}
	return out;
}

static Item *
items_find(
	GPtrArray *items,
	guint64    id,
	guint     *index
){
	guint i;

	for (i = 0; items != NULL && i < items->len; i++) {
		Item *item;

		item = (Item *)g_ptr_array_index(items, i);
		if (item->id == id) {
			if (index != NULL)
				*index = i;
			return item;
		}
	}
	return NULL;
}

static gdouble
distance(
	const gdouble *a,
	const gdouble *b
){
	return sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) +
	            (a[2] - b[2]) * (a[2] - b[2]));
}

/* a receipt body's value: never ';' or '=' (they separate the pairs) */
static gchar *
clean_value(const gchar *value)
{
	gchar *out;
	gchar *p;

	out = g_strdup(value != NULL ? value : "");
	for (p = out; *p != '\0'; p++)
		if (*p == ';' || *p == '=')
			*p = '_';
	return out;
}

static LfServerConfig *
config(LfServerWorld *self)
{
	return lf_server_get_config(self->server);
}

/* ------------------------------------------------------------------ */
/* Messages to players                                                */

static void
send_event(
	LfServerWorld    *self,
	const gchar      *account,
	LfWorldEventKind  kind,
	guint64           entity,
	const gchar      *name,
	const gchar      *text,
	gint              number
){
	lf_server_send_to(self->server, account, LF_ONLINE_OPCODE_WORLD_EVENT,
	               g_variant_new("(ytssi)", (guint8)kind, entity, name != NULL ? name : "",
	                             text != NULL ? text : "", (gint32)number));
}

static void
refuse(
	LfServerWorld *self,
	const gchar   *account,
	const gchar   *why
){
	self->stats.refusals++;
	send_event(self, account, LF_WORLD_EVENT_REFUSED, 0, NULL, why, 0);
}

/* every player of a room */
static void
broadcast_room(
	LfServerWorld    *self,
	const gchar      *key,
	LfWorldEventKind  kind,
	guint64           entity,
	const gchar      *name,
	const gchar      *text,
	gint              number,
	const gchar      *except
){
	g_autoptr(GPtrArray) players = NULL;
	guint i;

	players = lf_server_list_room_players(self->server, key);
	for (i = 0; i < players->len; i++) {
		const gchar *account;

		account = (const gchar *)g_ptr_array_index(players, i);
		if (g_strcmp0(account, except) != 0)
			send_event(self, account, kind, entity, name, text, number);
	}
}

static void
send_clock(
	LfServerWorld *self,
	const gchar   *account
){
	lf_server_send_to(self->server, account, LF_ONLINE_OPCODE_CLOCK,
	               g_variant_new("(txd)", lf_world_time_to_seconds(self->clock), g_get_real_time(),
	                             lf_world_time_get_time_scale(self->clock)));
}

/* the realm day's climate weathers, once rolled */
static void
send_weather(
	LfServerWorld *self,
	const gchar   *account
){
	guint8 slots[LF_WORLD_WEATHER_SLOTS];

	if (self->weather_day < 0)
		return;
	(void)lf_server_world_get_weather(self, slots);
	lf_server_send_to(self->server, account, LF_ONLINE_OPCODE_WEATHER,
	               g_variant_new("(x@ay)", self->weather_day,
	                             g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, slots,
	                                                       LF_WORLD_WEATHER_SLOTS, 1)));
}

/* ------------------------------------------------------------------ */
/* Receipts                                                           */

static void
compute_mac(
	LfServerWorld *self,
	const gchar   *kind,
	guint64        serial,
	gint64         time,
	const gchar   *body,
	guint8        *out
){
	g_autoptr(GHmac) hmac = NULL;
	g_autoptr(GVariant) signed_part = NULL;
	gsize length;

	/* the signed bytes: the normal form of (kind, serial, time, body) */
	signed_part = g_variant_ref_sink(g_variant_new("(stxs)", kind, serial, time, body));
	hmac = g_hmac_new(G_CHECKSUM_SHA256, self->key, KEY_BYTES);
	g_hmac_update(hmac, (const guchar *)g_variant_get_data(signed_part),
	              (gssize)g_variant_get_size(signed_part));
	length = KEY_BYTES;
	g_hmac_get_digest(hmac, out, &length);
}

GVariant *
lf_server_world_sign(
	LfServerWorld *self,
	const gchar   *kind,
	const gchar   *body
){
	guint8 mac[KEY_BYTES];
	guint64 serial;
	gint64 time;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), NULL);
	g_return_val_if_fail(kind != NULL && body != NULL, NULL);

	serial = ++self->serial;
	time = now_unix(self);
	compute_mac(self, kind, serial, time, body, mac);
	return g_variant_ref_sink(g_variant_new("(stxs@ay)", kind, serial, time, body,
	                                        g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, mac,
	                                                                  KEY_BYTES, 1)));
}

gboolean
lf_server_world_verify(
	LfServerWorld  *self,
	GVariant       *receipt,
	GError        **error
){
	g_autoptr(GVariant) mac_variant = NULL;
	guint8 expected[KEY_BYTES];
	const guint8 *mac;
	const gchar *kind;
	const gchar *body;
	guint64 serial;
	gint64 time;
	gsize length;
	guint8 diff;
	gsize i;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);

	if (receipt == NULL || !g_variant_is_of_type(receipt, G_VARIANT_TYPE(LF_WORLD_RECEIPT_TYPE))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not a receipt");
		return FALSE;
	}
	g_variant_get(receipt, "(&stx&s@ay)", &kind, &serial, &time, &body, &mac_variant);
	mac = (const guint8 *)g_variant_get_fixed_array(mac_variant, &length, 1);
	if (length != KEY_BYTES || serial == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "a damaged receipt");
		return FALSE;
	}
	compute_mac(self, kind, serial, time, body, expected);
	/* constant time: a forger learns nothing from how long it took */
	diff = 0;
	for (i = 0; i < KEY_BYTES; i++)
		diff |= (guint8)(expected[i] ^ mac[i]);
	if (diff != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "the receipt was not signed by this server");
		return FALSE;
	}
	return TRUE;
}

/* signs, keeps it in the character's history and tells the player */
static GVariant *
issue_receipt(
	LfServerWorld *self,
	Character     *c,
	const gchar   *kind,
	const gchar   *body
){
	GVariant *receipt;

	receipt = lf_server_world_sign(self, kind, body);
	g_ptr_array_add(c->history, g_variant_ref(receipt));
	while (c->history->len > LF_SERVER_WORLD_HISTORY)
		g_ptr_array_remove_index(c->history, 0);
	c->dirty = TRUE;
	return receipt;
}

/*
 * load_key:
 * The receipt key: 32 random bytes in a file only the server's user may
 * read.  A missing file is created (mode 0600); a file others may read,
 * or of the wrong size, is refused: a leaked key lets anyone forge.
 */
static gboolean
load_key(
	LfServerWorld  *self,
	GError        **error
){
	g_autofree gchar *path = NULL;
	g_autofree gchar *contents = NULL;
	const gchar *configured;
	const gchar *store;
	GStatBuf st;
	gsize length;

	configured = lf_server_config_get_receipt_key(config(self));
	store = lf_server_store_get_location(lf_server_get_store(self->server));
	if (configured[0] != '\0') {
		path = g_strdup(configured);
	} else if (g_strcmp0(store, ":memory:") == 0) {
		guint i;

		/* a server without a disk has a key for this run only */
		for (i = 0; i < KEY_BYTES; i += 4) {
			guint32 r;

			r = g_random_int();
			memcpy(self->key + i, &r, 4);
		}
		return TRUE;
	} else if (g_str_has_prefix(store, "postgres:")) {
		path = g_build_filename(g_get_user_data_dir(), "librefall-server", "receipt.key", NULL);
	} else {
		g_autofree gchar *dir = NULL;

		dir = g_path_get_dirname(store);
		path = g_build_filename(dir, "receipt.key", NULL);
	}

	if (g_stat(path, &st) == 0) {
		if ((st.st_mode & 077) != 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
			            "the receipt key %s may be read by others: chmod 600 it", path);
			return FALSE;
		}
		if (!g_file_get_contents(path, &contents, &length, error))
			return FALSE;
		if (length != KEY_BYTES) {
			g_set_error(error, LF_ERROR, LF_ERROR_CONFIG, "the receipt key %s is damaged", path);
			return FALSE;
		}
		memcpy(self->key, contents, KEY_BYTES);
		return TRUE;
	}

	/* a new key from the kernel's generator, written 0600 and never overwritten */
	{
		g_autofree gchar *dir = NULL;
		gint random_fd;
		gint fd;
		gssize got;

		dir = g_path_get_dirname(path);
		if (g_mkdir_with_parents(dir, 0700) != 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_IO, "cannot create %s", dir);
			return FALSE;
		}
		random_fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
		got = random_fd >= 0 ? read(random_fd, self->key, KEY_BYTES) : -1;
		if (random_fd >= 0)
			close(random_fd);
		if (got != KEY_BYTES) {
			g_set_error(error, LF_ERROR, LF_ERROR_IO, "no random bytes for the receipt key");
			return FALSE;
		}
		fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
		if (fd < 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_IO, "cannot create the receipt key %s: %s", path,
			            g_strerror(errno));
			return FALSE;
		}
		got = write(fd, self->key, KEY_BYTES);
		close(fd);
		if (got != KEY_BYTES) {
			g_unlink(path);
			g_set_error(error, LF_ERROR, LF_ERROR_IO, "cannot write the receipt key %s", path);
			return FALSE;
		}
		g_message("online server: created the receipt key %s", path);
	}
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* The gaps unit: the server's own formula and damage hooks            */

/* the server's bus: the server mods' (NULL on a realm without mods) */
static LfHookBus *
server_bus(LfServerWorld *self)
{
	LfServerMods *mods;

	mods = self->server != NULL ? lf_server_get_mods(self->server) : NULL;
	return mods != NULL ? lf_server_mods_get_hooks(mods) : NULL;
}

/*
 * server_formulas_begin:
 * M17 left the session's formula hooks not running on the server: the
 * formulas report to one process-wide bus (lf_formula_hooks_install()),
 * which on a realm is the room source's headless session's, or nobody's.
 * While the realm acts (a world action, the tick) the server's bus is
 * installed instead, so a server mod's formula handlers (formula-to-hit,
 * formula-attack-damage, formula-skill-gain, formula-spell-magnitude ...)
 * decide the realm's rolls; server_formulas_end() puts the previous bus
 * back.  Everything runs on the server's main context, as the formulas
 * expect.  Returns the bus to restore.
 */
static LfHookBus *
server_formulas_begin(LfServerWorld *self)
{
	LfHookBus *previous;
	LfHookBus *bus;

	previous = lf_formula_hooks_get_bus();
	bus = server_bus(self);
	if (bus != NULL)
		lf_formula_hooks_push(bus);
	return previous;
}

static void
server_formulas_end(
	LfServerWorld *self,
	LfHookBus     *previous
){
	(void)previous;
	if (server_bus(self) != NULL)
		lf_formula_hooks_pop();
}

/*
 * server_damage_full:
 * M17 left the session's damage hook not running on the server: every
 * amount the realm is about to take from a foe or a player passes the
 * damage hook (transform) on the server's bus first.  The fields are the
 * game's ("amount", "source", "target-load-id" and "attacker-load-id" as
 * the replicated entity ids, "target-kind") and the realm's
 * ("target-account" / "attacker-account" for players, "server" TRUE); a
 * handler may change "amount" (0 cancels the hit).  Returns the amount.
 */
static gint
server_damage_full(
	LfServerWorld  *self,
	gint            amount,
	LfDamageSource  source,
	guint64         target,
	const gchar    *target_kind,
	const gchar    *target_account,
	guint64         attacker,
	const gchar    *attacker_account
){
	g_autoptr(LfHookEvent) event = NULL;
	LfHookBus *bus;
	gint64 hooked;

	bus = server_bus(self);
	if (bus == NULL || amount <= 0 || lf_hook_bus_get_handler_count(bus, LF_HOOK_DAMAGE) == 0)
		return MAX(amount, 0);
	event = lf_hook_event_new(LF_HOOK_DAMAGE);
	lf_hook_event_set_int(event, "amount", (gint64)amount);
	lf_hook_event_set_string(event, "source", lf_enum_to_nick(LF_TYPE_DAMAGE_SOURCE, (gint)source));
	lf_hook_event_set_int(event, "target-load-id", (gint64)target);
	lf_hook_event_set_string(event, "target-kind", target_kind);
	if (target_account != NULL)
		lf_hook_event_set_string(event, "target-account", target_account);
	if (attacker != 0)
		lf_hook_event_set_int(event, "attacker-load-id", (gint64)attacker);
	if (attacker_account != NULL)
		lf_hook_event_set_string(event, "attacker-account", attacker_account);
	lf_hook_event_set_boolean(event, "server", TRUE);
	lf_hook_bus_emit(bus, event);
	hooked = CLAMP(lf_hook_event_get_int(event, "amount", (gint64)amount), 0, (gint64)G_MAXINT);
	if ((gint)hooked != amount)
		self->stats.damage_hooked++;
	return (gint)hooked;
}

/* server_damage_full() for a player's hit (@victim NULL: a foe's body) */
static gint
server_damage(
	LfServerWorld  *self,
	gint            amount,
	LfDamageSource  source,
	guint64         target,
	const gchar    *target_kind,
	Character      *attacker,
	Character      *victim
){
	return server_damage_full(self, amount, source, target, target_kind,
	                          victim != NULL ? victim->account : NULL,
	                          lf_server_get_player_entity_id(self->server, attacker->account),
	                          attacker->account);
}

/* ------------------------------------------------------------------ */
/* Realm characters                                                   */

static void
character_free(gpointer data)
{
	Character *c;

	c = (Character *)data;
	g_free(c->account);
	g_free(c->name);
	g_free(c->class_name);
	g_free(c->travel_name);
	g_free(c->upload_slot);
	g_clear_pointer(&c->upload, g_byte_array_unref);
	g_hash_table_unref(c->failed_picks);
	g_free(c->travel_leader);
	g_ptr_array_unref(c->items);
	g_array_unref(c->equipped);
	g_ptr_array_unref(c->history);
	g_hash_table_unref(c->materials);
	g_clear_object(&c->body);
	g_ptr_array_unref(c->titles);
	g_free(c->spirit_killer);
	g_free(c->corpse_room);
	g_free(c->home_room);
	g_free(c->home_name);
	g_free(c->home_kind);
	g_free(c->offer_from);
	g_free(c->offer_name);
	g_free(c->risen);
	g_free(c->spirit_room);
	g_free(c->woke_room);
	g_clear_pointer(&c->guilds, g_variant_unref);
	g_ptr_array_unref(c->vault);
	g_ptr_array_unref(c->vault_done);
	if (c->ledger != NULL) {
		g_signal_handlers_disconnect_by_data(c->ledger, c);
		g_object_unref(c->ledger);
	}
	g_free(c);
}

/* a change of the ledger is a change of the character */
static void
on_ledger_changed(
	LfContentLedger *ledger,
	gpointer         user_data
){
	(void)ledger;
	((Character *)user_data)->dirty = TRUE;
}

static Character *
character_new(
	const gchar        *account,
	LfContentCatalogue *catalogue
){
	Character *c;
	guint i;

	c = g_new0(Character, 1);
	c->account = g_strdup(account);
	c->items = g_ptr_array_new_with_free_func(item_free);
	c->equipped = g_array_new(FALSE, FALSE, sizeof(guint64));
	c->history = g_ptr_array_new_with_free_func((GDestroyNotify)g_variant_unref);
	c->materials = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	c->titles = g_ptr_array_new_with_free_func(g_free);
	c->vault = g_ptr_array_new_with_free_func(item_free);
	c->vault_done = g_ptr_array_new_with_free_func(g_free);
	c->level = 1;
	c->health = NEW_HEALTH;
	c->max_health = NEW_HEALTH;
	for (i = 0; i < LF_WORLD_ATTRIBUTES; i++)
		c->attributes[i] = 50;
	memset(c->skills, LF_SERVER_CHARACTER_DEFAULT_SKILL, sizeof(c->skills));
	c->failed_picks = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	c->class_name = g_strdup("");
	c->max_magicka = c->attributes[1];
	c->magicka = c->max_magicka;
	c->ledger = lf_content_ledger_new(catalogue);
	g_signal_connect(c->ledger, "changed", G_CALLBACK(on_ledger_changed), c);
	/* the gaps unit G5: alive, no healer chosen */
	c->spirit = LF_SPIRIT_STATE_ALIVE;
	c->home_map[0] = -1;
	c->home_map[1] = -1;
	return c;
}

static gboolean
character_wears(
	Character *c,
	guint64    id
){
	guint i;

	for (i = 0; i < c->equipped->len; i++)
		if (g_array_index(c->equipped, guint64, i) == id)
			return TRUE;
	return FALSE;
}

static void
character_unwear(
	Character *c,
	guint64    id
){
	guint i;

	for (i = 0; i < c->equipped->len; i++) {
		if (g_array_index(c->equipped, guint64, i) == id) {
			g_array_remove_index(c->equipped, i);
			return;
		}
	}
}

/* the "character" section as stored (v4: U19.2 added the PvP tally) */
static GVariant *
character_section(Character *c)
{
	GVariantDict dict;
	GVariantBuilder history;
	guint i;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "name", "s", c->name != NULL ? c->name : "");
	g_variant_dict_insert(&dict, "class", "s", c->class_name);
	g_variant_dict_insert(&dict, "level", "u", (guint32)c->level);
	g_variant_dict_insert(&dict, "health", "u", (guint32)c->health);
	g_variant_dict_insert(&dict, "max-health", "u", (guint32)c->max_health);
	g_variant_dict_insert(&dict, "gold", "u", (guint32)c->gold);
	g_variant_dict_insert_value(&dict, "attributes",
	                            g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, c->attributes,
	                                                      LF_WORLD_ATTRIBUTES, 1));
	g_variant_dict_insert_value(&dict, "skills",
	                            g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, c->skills,
	                                                      LF_WORLD_SKILLS, 1));
	g_variant_dict_insert(&dict, "renown", "i", (gint32)c->renown);
	g_variant_dict_insert(&dict, "kills", "u", (guint32)c->kills);
	g_variant_dict_insert(&dict, "deaths", "u", (guint32)c->deaths);
	g_variant_dict_insert(&dict, "imported", "b", c->imported);
	g_variant_dict_insert(&dict, "created", "x", c->created);
	g_variant_dict_insert_value(&dict, "equipped",
	                            g_variant_new_fixed_array(G_VARIANT_TYPE_UINT64, c->equipped->data,
	                                                      c->equipped->len, sizeof(guint64)));
	g_variant_builder_init(&history, G_VARIANT_TYPE("a" LF_WORLD_RECEIPT_TYPE));
	for (i = 0; i < c->history->len; i++)
		g_variant_builder_add_value(&history, (GVariant *)g_ptr_array_index(c->history, i));
	g_variant_dict_insert_value(&dict, "history", g_variant_builder_end(&history));
	/* M18 (v4): the materials and whether the crafts were imported */
	{
		GVariantBuilder materials;
		GHashTableIter iter;
		gpointer key;
		gpointer value;

		g_variant_builder_init(&materials, G_VARIANT_TYPE("a{sx}"));
		g_hash_table_iter_init(&iter, c->materials);
		while (g_hash_table_iter_next(&iter, &key, &value))
			if (*(gint64 *)value > 0)
				g_variant_builder_add(&materials, "{sx}", (const gchar *)key, *(gint64 *)value);
		g_variant_dict_insert_value(&dict, "materials", g_variant_builder_end(&materials));
	}
	g_variant_dict_insert(&dict, "crafts-imported", "b", c->crafts_imported);
	/* U19.2: v3 */
	g_variant_dict_insert(&dict, "honor", "u", (guint32)c->pvp.honor);
	g_variant_dict_insert(&dict, "pvp-kills", "u", (guint32)c->pvp.kills);
	g_variant_dict_insert(&dict, "pvp-deaths", "u", (guint32)c->pvp.deaths);
	g_variant_dict_insert(&dict, "duels-won", "u", (guint32)c->pvp.duels_won);
	g_variant_dict_insert(&dict, "duels-lost", "u", (guint32)c->pvp.duels_lost);
	g_variant_dict_insert(&dict, "matches-won", "u", (guint32)c->pvp.matches_won);
	g_variant_dict_insert(&dict, "matches-lost", "u", (guint32)c->pvp.matches_lost);
	g_variant_dict_insert(&dict, "matches-drawn", "u", (guint32)c->pvp.matches_drawn);
	g_variant_dict_insert_value(&dict, "titles",
	                            g_variant_new_strv((const gchar * const *)c->titles->pdata,
	                                               (gssize)c->titles->len));
	{
		/* a full reference: the dictionary takes its own */
		g_autoptr(GVariant) ledger = lf_content_ledger_save_state(c->ledger);

		g_variant_dict_insert_value(&dict, "content", ledger);
	}
	return g_variant_dict_end(&dict);
}

/* reads a stored character; a damaged field keeps the default */
static void
character_load_section(
	LfServerWorld *self,
	Character     *c,
	GVariant      *section,
	GVariant      *inventory
){
	g_autoptr(GVariant) attributes = NULL;
	g_autoptr(GVariant) skills = NULL;
	g_autoptr(GVariant) equipped = NULL;
	g_autoptr(GVariant) history = NULL;
	g_autoptr(GVariant) content = NULL;
	g_autoptr(GVariant) items = NULL;
	const gchar *text;
	guint32 u;
	gint32 i32;

	if (g_variant_lookup(section, "name", "&s", &text)) {
		g_free(c->name);
		c->name = g_strdup(text);
	}
	if (g_variant_lookup(section, "class", "&s", &text)) {
		g_free(c->class_name);
		c->class_name = g_strdup(text);
	}
	if (g_variant_lookup(section, "level", "u", &u) && u >= 1)
		c->level = u;
	if (g_variant_lookup(section, "max-health", "u", &u) && u >= 1)
		c->max_health = u;
	if (g_variant_lookup(section, "health", "u", &u))
		c->health = MIN(u, c->max_health);
	if (g_variant_lookup(section, "gold", "u", &u))
		c->gold = MIN(u, LF_WORLD_MAX_GOLD);
	if (g_variant_lookup(section, "renown", "i", &i32))
		c->renown = MAX(i32, 0);
	if (g_variant_lookup(section, "kills", "u", &u))
		c->kills = u;
	if (g_variant_lookup(section, "deaths", "u", &u))
		c->deaths = u;
	(void)g_variant_lookup(section, "imported", "b", &c->imported);
	(void)g_variant_lookup(section, "created", "x", &c->created);
	(void)g_variant_lookup(section, "crafts-imported", "b", &c->crafts_imported);
	{
		g_autoptr(GVariant) materials = NULL;

		/* M18 (v4): counts above zero of well formed resource names */
		materials = g_variant_lookup_value(section, "materials", G_VARIANT_TYPE("a{sx}"));
		if (materials != NULL) {
			GVariantIter iter;
			const gchar *resource;
			gint64 count;

			g_variant_iter_init(&iter, materials);
			while (g_variant_iter_next(&iter, "{&sx}", &resource, &count))
				if (count > 0 && lf_craft_resource_parse(resource, NULL, NULL))
					g_hash_table_replace(c->materials, g_strdup(resource),
					                     g_memdup2(&count, sizeof(count)));
		}
	}
	attributes = g_variant_lookup_value(section, "attributes", G_VARIANT_TYPE_BYTESTRING);
	if (attributes != NULL && g_variant_get_size(attributes) == LF_WORLD_ATTRIBUTES)
		memcpy(c->attributes, g_variant_get_data(attributes), LF_WORLD_ATTRIBUTES);
	skills = g_variant_lookup_value(section, "skills", G_VARIANT_TYPE_BYTESTRING);
	if (skills != NULL && g_variant_get_size(skills) == LF_WORLD_SKILLS)
		memcpy(c->skills, g_variant_get_data(skills), LF_WORLD_SKILLS);
	equipped = g_variant_lookup_value(section, "equipped", G_VARIANT_TYPE("at"));
	if (equipped != NULL) {
		const guint64 *ids;
		gsize n;

		ids = (const guint64 *)g_variant_get_fixed_array(equipped, &n, sizeof(guint64));
		g_array_set_size(c->equipped, 0);
		g_array_append_vals(c->equipped, ids, (guint)n);
	}
	history = g_variant_lookup_value(section, "history", G_VARIANT_TYPE("a" LF_WORLD_RECEIPT_TYPE));
	if (history != NULL) {
		GVariantIter iter;
		GVariant *receipt;

		g_variant_iter_init(&iter, history);
		while ((receipt = g_variant_iter_next_value(&iter)) != NULL)
			g_ptr_array_add(c->history, receipt);
	}
	/* M19: the ledger; one the ledger refuses costs the big content, never the character */
	content = g_variant_lookup_value(section, "content", G_VARIANT_TYPE_VARDICT);
	if (content != NULL) {
		g_autoptr(GError) refused = NULL;

		if (!lf_content_ledger_restore_state(c->ledger, content, &refused))
			g_warning("online server: character %s: the big content's ledger is skipped: %s", c->account,
			          refused->message);
	}
	if (inventory != NULL) {
		items = g_variant_lookup_value(inventory, "items", G_VARIANT_TYPE("a(tsyuay)"));
		if (items != NULL) {
			g_ptr_array_unref(c->items);
			c->items = items_from_variant(self, items);
		}
	}
	/* U19.2: v3's PvP tally and titles */
	(void)g_variant_lookup(section, "honor", "u", &c->pvp.honor);
	(void)g_variant_lookup(section, "pvp-kills", "u", &c->pvp.kills);
	(void)g_variant_lookup(section, "pvp-deaths", "u", &c->pvp.deaths);
	(void)g_variant_lookup(section, "duels-won", "u", &c->pvp.duels_won);
	(void)g_variant_lookup(section, "duels-lost", "u", &c->pvp.duels_lost);
	(void)g_variant_lookup(section, "matches-won", "u", &c->pvp.matches_won);
	(void)g_variant_lookup(section, "matches-lost", "u", &c->pvp.matches_lost);
	(void)g_variant_lookup(section, "matches-drawn", "u", &c->pvp.matches_drawn);
	{
		g_autoptr(GVariant) titles = NULL;
		GVariantIter iter;
		const gchar *title;

		titles = g_variant_lookup_value(section, "titles", G_VARIANT_TYPE_STRING_ARRAY);
		if (titles != NULL) {
			g_ptr_array_set_size(c->titles, 0);
			g_variant_iter_init(&iter, titles);
			while (g_variant_iter_next(&iter, "&s", &title) && c->titles->len < LF_PVP_MAX_TITLES)
				g_ptr_array_add(c->titles, g_strdup(title));
		}
	}
	if (c->health == 0)
		c->health = MAX(c->max_health / 2, 1u);
}

/* the gaps unit: the "progress" section as stored (v1) */
static GVariant *
character_progress(Character *c)
{
	GVariantDict dict;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert_value(&dict, "skill-uses",
	                            g_variant_new_fixed_array(G_VARIANT_TYPE_UINT16, c->skill_uses,
	                                                      LF_WORLD_SKILLS, sizeof(guint16)));
	return g_variant_dict_end(&dict);
}

/* reads the "progress" section of a stored character record; a record
 * without it (written before the gaps unit) has tallied nothing */
static void
character_load_progress(
	Character *c,
	GVariant  *record
){
	g_autoptr(GVariant) progress = NULL;
	g_autoptr(GVariant) uses = NULL;

	progress = g_variant_lookup_value(record, "progress", G_VARIANT_TYPE_VARDICT);
	if (progress == NULL)
		return;
	uses = g_variant_lookup_value(progress, "skill-uses", G_VARIANT_TYPE("aq"));
	if (uses != NULL && g_variant_n_children(uses) == LF_WORLD_SKILLS)
		memcpy(c->skill_uses, g_variant_get_data(uses), sizeof(c->skill_uses));
}

/* the gaps unit (G4): the "guilds" section as stored (v1, floating) */
static GVariant *
character_guilds(Character *c)
{
	GVariantDict dict;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "version", "u", (guint32)c->guilds_version);
	g_variant_dict_insert_value(&dict, "entries", c->guilds != NULL ? c->guilds
	                            : g_variant_new_array(G_VARIANT_TYPE("(sus)"), NULL, 0));
	return g_variant_dict_end(&dict);
}

/* reads the "guilds" section of a stored character record (new in the
 * gaps unit: a record without it never imported its guilds) */
static void
character_load_guilds(
	Character *c,
	GVariant  *record
){
	g_autoptr(GVariant) guilds = NULL;
	g_autoptr(GVariant) entries = NULL;
	guint32 version;

	guilds = g_variant_lookup_value(record, "guilds", G_VARIANT_TYPE_VARDICT);
	if (guilds == NULL || !g_variant_lookup(guilds, "version", "u", &version))
		return;
	entries = g_variant_lookup_value(guilds, "entries", G_VARIANT_TYPE("a(sus)"));
	c->guilds_version = version;
	g_clear_pointer(&c->guilds, g_variant_unref);
	if (entries != NULL && g_variant_n_children(entries) > 0)
		c->guilds = g_variant_ref(entries);
}

/* the gaps unit (G4): the "vault" section as stored (v1, floating) */
static GVariant *
character_vault(Character *c)
{
	GVariantDict dict;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert_value(&dict, "items", items_to_variant(c->vault));
	g_variant_dict_insert_value(&dict, "done",
	                            g_variant_new_strv((const gchar * const *)c->vault_done->pdata,
	                                               (gssize)c->vault_done->len));
	return g_variant_dict_end(&dict);
}

/* reads the "vault" section (new in the gaps unit: none without it) */
static void
character_load_vault(
	LfServerWorld *self,
	Character     *c,
	GVariant      *record
){
	g_autoptr(GVariant) vault = NULL;
	g_autoptr(GVariant) items = NULL;
	g_autoptr(GVariant) done = NULL;
	GVariantIter iter;
	const gchar *intent;

	vault = g_variant_lookup_value(record, "vault", G_VARIANT_TYPE_VARDICT);
	if (vault == NULL)
		return;
	items = g_variant_lookup_value(vault, "items", G_VARIANT_TYPE("a(tsyuay)"));
	g_ptr_array_unref(c->vault);
	c->vault = items_from_variant(self, items);
	done = g_variant_lookup_value(vault, "done", G_VARIANT_TYPE_STRING_ARRAY);
	g_ptr_array_set_size(c->vault_done, 0);
	if (done != NULL) {
		g_variant_iter_init(&iter, done);
		while (g_variant_iter_next(&iter, "&s", &intent))
			g_ptr_array_add(c->vault_done, g_strdup(intent));
	}
}

/* G1: reads the "ship" section (v1: owned b, imported x); a record
 * without it never brought a ship */
static void
character_load_ship(
	Character *c,
	GVariant  *record
){
	g_autoptr(GVariant) ship = NULL;
	gboolean owned;
	gint64 imported;

	ship = g_variant_lookup_value(record, "ship", G_VARIANT_TYPE_VARDICT);
	if (ship == NULL || !g_variant_lookup(ship, "owned", "b", &owned) ||
	    !g_variant_lookup(ship, "imported", "x", &imported) || imported <= 0)
		return;
	c->owns_ship = owned;
	c->ship_imported = imported;
}

/* the character record's sections as stored (floating) */
static GVariant *
character_sections(Character *c)
{
	GVariantDict sections;
	GVariantDict inventory;

	g_variant_dict_init(&inventory, NULL);
	g_variant_dict_insert_value(&inventory, "items", items_to_variant(c->items));
	g_variant_dict_init(&sections, NULL);
	g_variant_dict_insert_value(&sections, "character", character_section(c));
	g_variant_dict_insert_value(&sections, "inventory", g_variant_dict_end(&inventory));
	g_variant_dict_insert_value(&sections, "progress", character_progress(c));
	g_variant_dict_insert_value(&sections, "spirit", character_spirit(c));
	g_variant_dict_insert_value(&sections, "guilds", character_guilds(c));
	g_variant_dict_insert_value(&sections, "vault", character_vault(c));
	/* G1: the ship, once it was brought */
	if (c->ship_imported > 0) {
		GVariantDict ship;

		g_variant_dict_init(&ship, NULL);
		g_variant_dict_insert(&ship, "owned", "b", c->owns_ship);
		g_variant_dict_insert(&ship, "imported", "x", c->ship_imported);
		g_variant_dict_insert_value(&sections, "ship", g_variant_dict_end(&ship));
	}
	return g_variant_dict_end(&sections);
}

static void
character_save(
	LfServerWorld *self,
	Character     *c
){
	g_autoptr(GError) error = NULL;

	/* guests are not kept */
	if (c->guest) {
		c->dirty = FALSE;
		return;
	}
	if (!lf_server_store_save_record(lf_server_get_store(self->server), LF_SERVER_RECORD_CHARACTER,
	                                 c->account, character_sections(c), &error))
		g_warning("online server: character %s: %s", c->account, error->message);
	else
		c->dirty = FALSE;
}

/* the "(ssuuuuiuuba(tsyub))" of the character message */
static void
send_character(
	LfServerWorld *self,
	Character     *c
){
	GVariantBuilder items;
	guint i;

	/* U17.5: whatever changed, the classic body is made again when needed */
	c->body_stale = TRUE;
	g_variant_builder_init(&items, G_VARIANT_TYPE("a(tsyub)"));
	for (i = 0; i < c->items->len && i < 256; i++) {
		Item *item;

		item = (Item *)g_ptr_array_index(c->items, i);
		g_variant_builder_add(&items, "(tsyub)", item->id, item->name, item->tier, item->value,
		                      character_wears(c, item->id));
	}
	lf_server_send_to(self->server, c->account, LF_ONLINE_OPCODE_CHARACTER,
	               g_variant_new("(ssuuuuiuub@a(tsyub))", c->name != NULL ? c->name : "",
	                             c->class_name, (guint32)c->level, (guint32)c->health,
	                             (guint32)c->max_health, (guint32)c->gold, (gint32)c->renown,
	                             (guint32)c->kills, (guint32)c->deaths, c->imported,
	                             g_variant_builder_end(&items)));
}

static void
send_receipt(
	LfServerWorld *self,
	Character     *c,
	GVariant      *receipt
){
	/* a full reference: lf_server_send_to() takes its own */
	lf_server_send_to(self->server, c->account, LF_ONLINE_OPCODE_RECEIPT, receipt);
}

static Character *
character_get(
	LfServerWorld *self,
	const gchar   *account
){
	return account != NULL ? (Character *)g_hash_table_lookup(self->characters, account) : NULL;
}

static void
change_renown(
	LfServerWorld *self,
	Character     *c,
	gint           delta,
	const gchar   *why
){
	gint64 next;

	next = (gint64)c->renown + delta;
	next = CLAMP(next, 0, (gint64)G_MAXINT32);
	if ((gint)next == c->renown)
		return;
	c->renown = (gint)next;
	c->dirty = TRUE;
	if (c->online)
		send_event(self, c->account, LF_WORLD_EVENT_RENOWN, 0, NULL, why, c->renown);
}

/* puts a server-held item into the character and tells the player */
static void
grant_item(
	LfServerWorld *self,
	Character     *c,
	Item          *item,
	const gchar   *kind,
	const gchar   *where
){
	g_autofree gchar *body = NULL;
	g_autofree gchar *name = NULL;
	g_autofree gchar *place = NULL;
	g_autoptr(GVariant) receipt = NULL;

	name = clean_value(item->name);
	place = clean_value(where);
	body = g_strdup_printf("account=%s;item=%" G_GUINT64_FORMAT ";name=%s;value=%u;from=%s",
	                       c->account, item->id, name, item->value, place);
	receipt = issue_receipt(self, c, kind, body);
	g_ptr_array_add(c->items, item);
	c->dirty = TRUE;
	lf_server_send_to(self->server, c->account, LF_ONLINE_OPCODE_GRANT,
	               g_variant_new("(tsyu@ay@" LF_WORLD_RECEIPT_TYPE ")", item->id, item->name,
	                             item->tier, item->value,
	                             g_variant_new_from_bytes(G_VARIANT_TYPE_BYTESTRING, item->state, TRUE),
	                             receipt));
}

static void
grant_gold(
	LfServerWorld *self,
	Character     *c,
	guint          gold,
	const gchar   *kind,
	const gchar   *where
){
	g_autofree gchar *body = NULL;
	g_autofree gchar *place = NULL;
	g_autoptr(GVariant) receipt = NULL;
	guint64 total;

	if (gold == 0)
		return;
	total = MIN((guint64)c->gold + gold, (guint64)LF_WORLD_MAX_GOLD);
	gold = (guint)(total - c->gold);
	c->gold = (guint)total;
	place = clean_value(where);
	body = g_strdup_printf("account=%s;gold=%u;total=%u;from=%s", c->account, gold, c->gold, place);
	receipt = issue_receipt(self, c, kind, body);
	lf_server_send_to(self->server, c->account, LF_ONLINE_OPCODE_GRANT,
	               g_variant_new("(tsyu@ay@" LF_WORLD_RECEIPT_TYPE ")", (guint64)0, "gold",
	                             (guint8)LF_ITEM_TIER_NONE, (guint32)gold,
	                             g_variant_new_from_data(G_VARIANT_TYPE_BYTESTRING, "", 0, TRUE,
	                                                     NULL, NULL),
	                             receipt));
}

/* ------------------------------------------------------------------ */
/* Plans                                                              */

static gboolean
plan_fail(
	GError      **error,
	const gchar  *what
){
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "room plan: %s", what);
	return FALSE;
}

static gboolean
plan_coords(
	GVariant *entry,
	gdouble  *out
){
	if (!g_variant_lookup(entry, "x", "d", &out[0]) || !g_variant_lookup(entry, "y", "d", &out[1]) ||
	    !g_variant_lookup(entry, "z", "d", &out[2]))
		return FALSE;
	return isfinite(out[0]) && isfinite(out[1]) && isfinite(out[2]) && fabs(out[0]) < 1.0e7 &&
	       fabs(out[1]) < 1.0e7 && fabs(out[2]) < 1.0e7;
}

/*
 * plan_exterior_ok:
 * G1: an exterior's "exterior" (a{sv}: "climate" i, "location" (dddd)
 * with its minimum below its maximum) and "heights" (ad: n * n finite
 * heights, 2 <= n <= LF_SERVER_WORLD_MAX_HEIGHTS).
 */
static gboolean
plan_exterior_ok(
	GVariant  *plan,
	GError   **error
){
	g_autoptr(GVariant) exterior = NULL;
	g_autoptr(GVariant) heights = NULL;

	exterior = g_variant_lookup_value(plan, "exterior", NULL);
	if (exterior != NULL) {
		g_autoptr(GVariant) climate = NULL;
		g_autoptr(GVariant) location = NULL;

		if (!g_variant_is_of_type(exterior, G_VARIANT_TYPE_VARDICT))
			return plan_fail(error, "exterior is not an a{sv}");
		climate = g_variant_lookup_value(exterior, "climate", NULL);
		if (climate != NULL && !g_variant_is_of_type(climate, G_VARIANT_TYPE_INT32))
			return plan_fail(error, "the exterior's climate is not i");
		location = g_variant_lookup_value(exterior, "location", NULL);
		if (location != NULL) {
			gdouble r[4];

			if (!g_variant_is_of_type(location, G_VARIANT_TYPE("(dddd)")))
				return plan_fail(error, "the exterior's location is not (dddd)");
			g_variant_get(location, "(dddd)", &r[0], &r[1], &r[2], &r[3]);
			if (!isfinite(r[0]) || !isfinite(r[1]) || !isfinite(r[2]) || !isfinite(r[3]) ||
			    r[0] > r[2] || r[1] > r[3])
				return plan_fail(error, "the exterior's location is no area");
		}
	}
	{
		g_autoptr(GVariant) entrances = NULL;

		entrances = g_variant_lookup_value(plan, "entrances", NULL);
		if (entrances != NULL) {
			GVariantIter iter;
			gdouble at[3];

			if (!g_variant_is_of_type(entrances, G_VARIANT_TYPE("a(ddd)")) ||
			    g_variant_n_children(entrances) > PLAN_MAX_OBJECTS)
				return plan_fail(error, "entrances are not a(ddd) of at most 2048");
			g_variant_iter_init(&iter, entrances);
			while (g_variant_iter_next(&iter, "(ddd)", &at[0], &at[1], &at[2]))
				if (!isfinite(at[0]) || !isfinite(at[1]) || !isfinite(at[2]))
					return plan_fail(error, "an entrance is not finite");
		}
	}
	{
		g_autoptr(GVariant) walk = NULL;

		walk = g_variant_lookup_value(plan, "walk", NULL);
		if (walk != NULL) {
			g_autoptr(GVariant) cells = NULL;
			const guint8 *data;
			gdouble cell;
			guint32 size;
			gsize n;
			gsize i;

			if (!g_variant_is_of_type(walk, G_VARIANT_TYPE_VARDICT))
				return plan_fail(error, "walk is not an a{sv}");
			cells = g_variant_lookup_value(walk, "cells", G_VARIANT_TYPE_BYTESTRING);
			if (cells == NULL || !g_variant_lookup(walk, "cell", "d", &cell) ||
			    !g_variant_lookup(walk, "size", "u", &size))
				return plan_fail(error, "walk needs cell d, size u and cells ay");
			n = g_variant_get_size(cells);
			if (!isfinite(cell) || cell < 0.25 || cell > 64.0 || size < 2 || size > 4096 ||
			    n != (gsize)size * size)
				return plan_fail(error, "walk is not a square grid of cells");
			data = (const guint8 *)g_variant_get_data(cells);
			for (i = 0; i < n; i++)
				if (data[i] > LF_WALK_GRID_WATER)
					return plan_fail(error, "a walk cell is neither open, blocked nor water");
		}
	}
	heights = g_variant_lookup_value(plan, "heights", NULL);
	if (heights != NULL) {
		const gdouble *values;
		gsize n;
		gsize side;
		gsize i;

		if (!g_variant_is_of_type(heights, G_VARIANT_TYPE("ad")))
			return plan_fail(error, "heights is not ad");
		values = (const gdouble *)g_variant_get_fixed_array(heights, &n, sizeof(gdouble));
		for (side = 2; side * side < n; side++)
			;
		if (side * side != n || side > LF_SERVER_WORLD_MAX_HEIGHTS)
			return plan_fail(error, "heights is not a square grid");
		for (i = 0; i < n; i++)
			if (!isfinite(values[i]) || fabs(values[i]) >= 1.0e7)
				return plan_fail(error, "a height is not finite");
	}
	return TRUE;
}

static gboolean
plan_items_ok(GVariant *entry)
{
	g_autoptr(GVariant) items = NULL;
	GVariantIter iter;
	const gchar *name;
	guint8 tier;
	guint32 value;
	GVariant *state;
	gboolean ok;

	items = g_variant_lookup_value(entry, "items", NULL);
	if (items == NULL)
		return TRUE;
	if (!g_variant_is_of_type(items, G_VARIANT_TYPE("a(syuay)")) ||
	    g_variant_n_children(items) > PLAN_MAX_ITEMS)
		return FALSE;
	ok = TRUE;
	g_variant_iter_init(&iter, items);
	while (ok && g_variant_iter_next(&iter, "(&syu@ay)", &name, &tier, &value, &state)) {
		ok = name[0] != '\0' && strlen(name) <= 64 && g_utf8_validate(name, -1, NULL) &&
		     tier <= LF_ITEM_TIER_ARTIFACT && g_variant_get_size(state) <= LF_PARTY_ITEM_STATE_LIMIT;
		g_variant_unref(state);
	}
	return ok;
}

/* checks one list of a plan: unique nonzero ids and per-kind fields */
static gboolean
plan_list_ok(
	GVariant     *plan,
	const gchar  *list,
	gint          kind,
	GHashTable   *ids,
	GError      **error
){
	g_autoptr(GVariant) entries = NULL;
	GVariantIter iter;
	GVariant *entry;

	entries = g_variant_lookup_value(plan, list, NULL);
	if (entries == NULL)
		return TRUE;
	if (!g_variant_is_of_type(entries, G_VARIANT_TYPE("aa{sv}")) ||
	    g_variant_n_children(entries) > PLAN_MAX_OBJECTS)
		return plan_fail(error, "a list is not aa{sv} or too long");
	g_variant_iter_init(&iter, entries);
	while ((entry = g_variant_iter_next_value(&iter)) != NULL) {
		g_autoptr(GVariant) owned = entry;
		guint32 id;
		gdouble at[3];
		const gchar *name;

		if (!g_variant_lookup(owned, "id", "u", &id) || id == 0 ||
		    g_hash_table_contains(ids, GUINT_TO_POINTER(id)))
			return plan_fail(error, "an object without a unique nonzero id");
		g_hash_table_add(ids, GUINT_TO_POINTER(id));
		if (!plan_coords(owned, at))
			return plan_fail(error, "an object without a finite position");
		if (g_variant_lookup(owned, "name", "&s", &name) &&
		    (strlen(name) > 64 || !g_utf8_validate(name, -1, NULL)))
			return plan_fail(error, "a name longer than 64 bytes");
		if (!plan_items_ok(owned))
			return plan_fail(error, "bad items");
		if (kind == 0) {
			guint32 health;
			guint32 dmin;
			guint32 dmax;
			guint32 armor;
			gdouble speed;

			if (!g_variant_lookup(owned, "health", "u", &health) || health == 0 ||
			    health > PLAN_MAX_HEALTH)
				return plan_fail(error, "a foe without health of 1 .. 100000");
			if (!g_variant_lookup(owned, "damage-min", "u", &dmin))
				dmin = 1;
			if (!g_variant_lookup(owned, "damage-max", "u", &dmax))
				dmax = dmin;
			if (dmin > dmax || dmax > PLAN_MAX_HEALTH)
				return plan_fail(error, "a foe's damage minimum is above its maximum");
			if (g_variant_lookup(owned, "armor", "u", &armor) && armor > 95)
				return plan_fail(error, "a foe's armor is above 95");
			if (g_variant_lookup(owned, "speed", "d", &speed) &&
			    (!isfinite(speed) || speed < 0.0 || speed > 100.0))
				return plan_fail(error, "a foe's speed is not 0 .. 100");
			/* the gaps unit G5: a rank and powers of M11's special foes */
			if (g_variant_lookup(owned, "rank", "u", &armor) && armor > (guint32)LF_FOE_RANK_CHAMPION)
				return plan_fail(error, "a foe's rank is not plain, elite or champion");
			if (g_variant_lookup(owned, "affixes", "u", &armor) && (armor & ~LF_FOE_AFFIX_MASK_ALL) != 0)
				return plan_fail(error, "a foe's powers are not M11's");
		}
		if (kind == 3 || kind == 4) {
			gdouble yaw;
			guint32 model;

			/* G2: people and props: a finite heading; a prop names its model */
			if (g_variant_lookup(owned, "yaw", "d", &yaw) && !isfinite(yaw))
				return plan_fail(error, "a figure's yaw is not finite");
			if (kind == 4 && (!g_variant_lookup(owned, "model", "u", &model) || model == 0))
				return plan_fail(error, "a prop without a model");
		}
		if (kind == 1) {
			guint32 lock;

			g_autoptr(GVariant) box = NULL;

			if (g_variant_lookup(owned, "lock", "u", &lock) && lock > PLAN_MAX_LOCK)
				return plan_fail(error, "a door's lock level is above 255");
			/* the gaps unit G5: a key is a realm item's name */
			if (g_variant_lookup(owned, "key", "&s", &name) &&
			    (strlen(name) > 64 || !g_utf8_validate(name, -1, NULL)))
				return plan_fail(error, "a door's key longer than 64 bytes");
			box = g_variant_lookup_value(owned, "box", NULL);
			if (box != NULL) {
				gdouble b[6];

				if (!g_variant_is_of_type(box, G_VARIANT_TYPE("(dddddd)")))
					return plan_fail(error, "a door's box is not (dddddd)");
				g_variant_get(box, "(dddddd)", &b[0], &b[1], &b[2], &b[3], &b[4], &b[5]);
				if (!isfinite(b[0]) || !isfinite(b[1]) || !isfinite(b[2]) || !isfinite(b[3]) ||
				    !isfinite(b[4]) || !isfinite(b[5]) || b[0] > b[3] || b[1] > b[4] || b[2] > b[5])
					return plan_fail(error, "a door's box is not a finite box");
			}
		}
	}
	return TRUE;
}

gboolean
lf_server_world_check_plan(
	GVariant  *plan,
	GError   **error
){
	g_autoptr(GVariant) spawn = NULL;
	g_autoptr(GHashTable) ids = NULL;

	if (plan == NULL || !g_variant_is_of_type(plan, G_VARIANT_TYPE_VARDICT))
		return plan_fail(error, "not an a{sv}");
	/* the room publishes every object under its id: unique across the lists */
	ids = g_hash_table_new(g_direct_hash, g_direct_equal);
	spawn = g_variant_lookup_value(plan, "spawn", NULL);
	if (spawn != NULL) {
		gdouble s[3];

		if (!g_variant_is_of_type(spawn, G_VARIANT_TYPE("(ddd)")))
			return plan_fail(error, "spawn is not (ddd)");
		g_variant_get(spawn, "(ddd)", &s[0], &s[1], &s[2]);
		if (!isfinite(s[0]) || !isfinite(s[1]) || !isfinite(s[2]))
			return plan_fail(error, "spawn is not finite");
	}
	return plan_list_ok(plan, "foes", 0, ids, error) && plan_list_ok(plan, "doors", 1, ids, error) &&
	       plan_list_ok(plan, "containers", 2, ids, error) &&
	       plan_list_ok(plan, "npcs", 3, ids, error) && plan_list_ok(plan, "props", 4, ids, error) &&
	       lf_server_combat_check_geometry(plan, error) &&
	       lf_server_combat_check_terrain(plan, error) && plan_exterior_ok(plan, error);
}

/* ------------------------------------------------------------------ */
/* Sims                                                               */

static void
foe_free(gpointer data)
{
	Foe *foe;

	foe = (Foe *)data;
	g_free(foe->name);
	g_free(foe->target);
	g_free(foe->pursues);
	g_ptr_array_unref(foe->items);
	g_clear_pointer(&foe->plan_items, g_variant_unref);
	g_hash_table_unref(foe->damagers);
	g_clear_object(&foe->body);
	g_clear_object(&foe->bow);
	g_free(foe->path);
	g_free(foe);
}

static void
door_free(gpointer data)
{
	Door *door;

	door = (Door *)data;
	g_free(door->key);
	g_free(door);
}

static void
container_free(gpointer data)
{
	Container *container;

	container = (Container *)data;
	g_free(container->name);
	g_ptr_array_unref(container->items);
	g_free(container);
}

static void
figure_free(gpointer data)
{
	Figure *figure;

	figure = (Figure *)data;
	g_free(figure->name);
	g_free(figure);
}

static void
sim_free(gpointer data)
{
	Sim *sim;

	sim = (Sim *)data;
	g_free(sim->key);
	g_hash_table_unref(sim->figures);
	g_hash_table_unref(sim->foes);
	g_hash_table_unref(sim->doors);
	g_hash_table_unref(sim->containers);
	g_clear_object(&sim->level);
	g_clear_pointer(&sim->stones, g_array_unref);
	g_free(sim->heights);
	g_clear_pointer(&sim->grid, lf_walk_grid_free);
	g_clear_pointer(&sim->entrances, g_array_unref);
	g_clear_pointer(&sim->told, g_hash_table_unref);
	g_free(sim);
}

/* dead bit, emptiness, health percent (bits 8 .. 15), mobile id + 1 (16 .. 31) */
static guint32
foe_flags(Foe *foe)
{
	guint32 mobile;
	guint percent;

	mobile = foe->mobile >= 0 && foe->mobile < 0xffff ? ((guint32)foe->mobile + 1u) << 16 : 0u;
	if (!foe->alive)
		return LF_WORLD_FOE_DEAD | (foe->items->len == 0 && foe->gold == 0 ? 0x2u : 0u) | mobile |
		       (foe->ally ? LF_WORLD_FOE_ALLY : 0u);
	percent = foe->max_health > 0 ? (foe->health * 100 + foe->max_health - 1) / foe->max_health : 0;
	/* the gaps unit G5: the rank and the fire aura the games draw */
	return (MIN(percent, 100u) << 8) | mobile | (foe->ally ? LF_WORLD_FOE_ALLY : 0u) |
	       ((MIN(foe->rank, 3u)) << LF_WORLD_FOE_RANK_SHIFT) |
	       ((foe->affixes & (1u << LF_FOE_AFFIX_FIRE_AURA)) != 0 ? LF_WORLD_FOE_AURA : 0u);
}

static void
publish_foe(
	LfServerWorld *self,
	Sim           *sim,
	Foe           *foe
){
	g_autoptr(GError) error = NULL;
	LfServerRoom *room;
	guint64 entity;

	room = lf_server_get_room(self->server, sim->key);
	if (room == NULL)
		return;
	foe->published = foe_flags(foe);
	entity = lf_server_room_publish(room, foe->id,
	                                foe->alive ? LF_ONLINE_ENTITY_FOE : LF_ONLINE_ENTITY_LOOT,
	                                foe->name, foe->pos[0], foe->pos[1], foe->pos[2], foe->yaw,
	                                foe->published, &error);
	if (entity == 0)
		g_warning("online server: foe %u of %s: %s", foe->id, sim->key, error->message);
	else
		foe->entity = entity;
}

/* G2: a person or a prop of the plan, as it stands */
static void
publish_figure(
	LfServerWorld *self,
	Sim           *sim,
	Figure        *figure
){
	g_autoptr(GError) error = NULL;
	LfServerRoom *room;

	room = lf_server_get_room(self->server, sim->key);
	if (room == NULL)
		return;
	figure->entity = lf_server_room_publish(room, figure->id, figure->kind, figure->name, figure->pos[0],
	                                        figure->pos[1], figure->pos[2], figure->yaw, figure->flags, &error);
	if (figure->entity == 0)
		g_warning("online server: figure %u of %s: %s", figure->id, sim->key, error->message);
}

static void
publish_door(
	LfServerWorld *self,
	Sim           *sim,
	Door          *door
){
	g_autoptr(GError) error = NULL;
	LfServerRoom *room;
	guint64 entity;

	room = lf_server_get_room(self->server, sim->key);
	if (room == NULL)
		return;
	entity = lf_server_room_publish(room, door->id, LF_ONLINE_ENTITY_DOOR, "door",
	                                door->pos[0], door->pos[1], door->pos[2], 0.0,
	                                (door->open ? LF_WORLD_DOOR_OPEN : 0u) |
	                                (door->locked ? LF_WORLD_DOOR_LOCKED : 0u), &error);
	if (entity != 0)
		door->entity = entity;
}

static void
publish_container(
	LfServerWorld *self,
	Sim           *sim,
	Container     *container
){
	g_autoptr(GError) error = NULL;
	LfServerRoom *room;
	guint64 entity;

	room = lf_server_get_room(self->server, sim->key);
	if (room == NULL)
		return;
	entity = lf_server_room_publish(room, container->id, LF_ONLINE_ENTITY_LOOT, container->name,
	                                container->pos[0], container->pos[1], container->pos[2], 0.0,
	                                container->items->len == 0 && container->gold == 0
	                                ? LF_WORLD_LOOT_EMPTY : 0u, &error);
	if (entity != 0)
		container->entity = entity;
}

/* a foe stands again where the plan put it, with its plan's loot */
static void
foe_reset(
	LfServerWorld *self,
	Foe           *foe
){
	foe->alive = TRUE;
	foe->health = foe->max_health;
	memcpy(foe->pos, foe->home, sizeof(foe->pos));
	foe->respawn_at = 0;
	g_clear_pointer(&foe->target, g_free);
	foe->target_foe = 0;
	foe->cooldown = 0.0;
	g_hash_table_remove_all(foe->damagers);
	foe->skinned = FALSE;
	g_ptr_array_unref(foe->items);
	foe->items = items_from_plan(self, foe->plan_items);
	foe->gold = foe->plan_gold;
	/* U17.5: the body stands again whole, without the spells on it */
	g_clear_pointer(&foe->path, g_free);
	foe->path_n = 0;
	foe->path_i = 0;
	foe->seen = FALSE;
	/* the gaps unit: it closes in until it first sizes its target up */
	foe->move_in = TRUE;
	foe->move_in_timer = 0.0;
	foe->retreat_mult = 2.25;
	foe->do_strafe = FALSE;
	foe->strafe_timer = 0.0;
	foe->retreating = FALSE;
	if (foe->body != NULL) {
		lf_effect_manager_clear(lf_entity_get_effects(foe->body));
		lf_entity_revive(foe->body, (gint)foe->max_health);
		lf_entity_set_health(foe->body, (gint)foe->max_health);
		lf_entity_set_magicka(foe->body, lf_entity_get_max_magicka(foe->body));
	}
}

/* a foe from one entry of a plan's "foes" (the plan was checked) */
static Foe *
foe_from_plan(
	LfServerWorld *self,
	GVariant      *owned
){
	const gchar *name;
	Foe *foe;
	guint32 u;

	foe = g_new0(Foe, 1);
	g_variant_lookup(owned, "id", "u", &foe->id);
	foe->name = g_strdup(g_variant_lookup(owned, "name", "&s", &name) ? name : "foe");
	if (!g_variant_lookup(owned, "mobile", "i", &foe->mobile))
		foe->mobile = -1;
	foe->level = g_variant_lookup(owned, "level", "u", &u) && u > 0 ? u : 1;
	g_variant_lookup(owned, "health", "u", &u);
	foe->max_health = u;
	foe->damage_min = g_variant_lookup(owned, "damage-min", "u", &u) ? u : 1;
	foe->damage_max = g_variant_lookup(owned, "damage-max", "u", &u) ? u : foe->damage_min;
	foe->armor = g_variant_lookup(owned, "armor", "u", &u) ? u : 0;
	if (!g_variant_lookup(owned, "speed", "d", &foe->speed))
		foe->speed = FOE_SPEED;
	plan_coords(owned, foe->home);
	foe->plan_gold = g_variant_lookup(owned, "gold", "u", &u) ? u : 0;
	foe->plan_items = g_variant_lookup_value(owned, "items", G_VARIANT_TYPE("a(syuay)"));
	(void)g_variant_lookup(owned, "transient", "b", &foe->transient);
	(void)g_variant_lookup(owned, "ally", "b", &foe->ally);
	/* the gaps unit G5: a delve's rank and powers, a revenant */
	(void)g_variant_lookup(owned, "rank", "u", &foe->rank);
	(void)g_variant_lookup(owned, "affixes", "u", &foe->affixes);
	(void)g_variant_lookup(owned, "revenant", "u", &foe->revenant);
	foe->items = g_ptr_array_new_with_free_func(item_free);
	foe->damagers = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	/* U17.5: the classic body of its mobile (NULL: the plan's dice) */
	foe_make_body(self, foe);
	foe_reset(self, foe);
	return foe;
}

static Sim *
sim_from_plan(
	LfServerWorld *self,
	const gchar   *key,
	GVariant      *plan
){
	g_autoptr(GVariant) foes = NULL;
	g_autoptr(GVariant) doors = NULL;
	g_autoptr(GVariant) containers = NULL;
	g_autoptr(GVariant) spawn = NULL;
	GVariantIter iter;
	GVariant *entry;
	Sim *sim;

	sim = g_new0(Sim, 1);
	sim->key = g_strdup(key);
	sim->town = -1;
	sim->foes = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, foe_free);
	sim->doors = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, door_free);
	sim->containers = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, container_free);
	sim->figures = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, figure_free);
	(void)g_variant_lookup(plan, "inn", "b", &sim->inn);
	/* G2: the standing people and the furniture */
	{
		static const gchar * const lists[2] = { "npcs", "props" };
		guint l;

		for (l = 0; l < 2; l++) {
			g_autoptr(GVariant) figures = NULL;

			figures = g_variant_lookup_value(plan, lists[l], G_VARIANT_TYPE("aa{sv}"));
			if (figures == NULL)
				continue;
			g_variant_iter_init(&iter, figures);
			while ((entry = g_variant_iter_next_value(&iter)) != NULL) {
				g_autoptr(GVariant) owned = entry;
				Figure *figure;
				const gchar *name;

				figure = g_new0(Figure, 1);
				g_variant_lookup(owned, "id", "u", &figure->id);
				figure->kind = l == 0 ? LF_ONLINE_ENTITY_NPC : LF_ONLINE_ENTITY_PROP;
				figure->name = g_strdup(g_variant_lookup(owned, "name", "&s", &name)
				                        ? name : (l == 0 ? "Person" : "Furniture"));
				plan_coords(owned, figure->pos);
				(void)g_variant_lookup(owned, "yaw", "d", &figure->yaw);
				if (!g_variant_lookup(owned, l == 0 ? "look" : "model", "u", &figure->flags))
					figure->flags = 0;
				g_hash_table_replace(sim->figures, GUINT_TO_POINTER(figure->id), figure);
			}
		}
	}
	spawn = g_variant_lookup_value(plan, "spawn", G_VARIANT_TYPE("(ddd)"));
	if (spawn != NULL)
		g_variant_get(spawn, "(ddd)", &sim->spawn[0], &sim->spawn[1], &sim->spawn[2]);

	foes = g_variant_lookup_value(plan, "foes", G_VARIANT_TYPE("aa{sv}"));
	if (foes != NULL) {
		g_variant_iter_init(&iter, foes);
		while ((entry = g_variant_iter_next_value(&iter)) != NULL) {
			g_autoptr(GVariant) owned = entry;
			Foe *foe;

			foe = foe_from_plan(self, owned);
			g_hash_table_replace(sim->foes, GUINT_TO_POINTER(foe->id), foe);
		}
	}
	doors = g_variant_lookup_value(plan, "doors", G_VARIANT_TYPE("aa{sv}"));
	if (doors != NULL) {
		g_variant_iter_init(&iter, doors);
		while ((entry = g_variant_iter_next_value(&iter)) != NULL) {
			g_autoptr(GVariant) owned = entry;
			Door *door;

			door = g_new0(Door, 1);
			g_variant_lookup(owned, "id", "u", &door->id);
			plan_coords(owned, door->pos);
			(void)g_variant_lookup(owned, "open", "b", &door->open);
			(void)g_variant_lookup(owned, "locked", "b", &door->locked);
			/* the lock level (classic: 1 .. 19 picks and bashes, 20 and
			 * up is magically held); a locked door without one is 1 */
			if (!g_variant_lookup(owned, "lock", "u", &door->lock))
				door->lock = door->locked ? 1u : 0u;
			door->locked = door->lock > 0;
			/* the gaps unit G5: the key that opens it */
			{
				const gchar *key;

				if (g_variant_lookup(owned, "key", "&s", &key) && key[0] != '\0')
					door->key = g_strdup(key);
			}
			g_hash_table_replace(sim->doors, GUINT_TO_POINTER(door->id), door);
		}
	}
	containers = g_variant_lookup_value(plan, "containers", G_VARIANT_TYPE("aa{sv}"));
	if (containers != NULL) {
		g_variant_iter_init(&iter, containers);
		while ((entry = g_variant_iter_next_value(&iter)) != NULL) {
			g_autoptr(GVariant) owned = entry;
			g_autoptr(GVariant) items = NULL;
			Container *container;
			const gchar *name;
			guint32 u;

			container = g_new0(Container, 1);
			g_variant_lookup(owned, "id", "u", &container->id);
			container->name = g_strdup(g_variant_lookup(owned, "name", "&s", &name) ? name
			                                                                      : "container");
			plan_coords(owned, container->pos);
			container->gold = g_variant_lookup(owned, "gold", "u", &u) ? u : 0;
			items = g_variant_lookup_value(owned, "items", G_VARIANT_TYPE("a(syuay)"));
			container->items = items_from_plan(self, items);
			g_hash_table_replace(sim->containers, GUINT_TO_POINTER(container->id), container);
		}
	}
	/* U17.5: walls and floors: the walk and sight mesh */
	sim->level = room_level(self, key, plan);
	/* G1: an exterior the realm runs: its encounters and its ground */
	{
		g_autoptr(GVariant) exterior = NULL;
		g_autoptr(GVariant) heights = NULL;

		exterior = g_variant_lookup_value(plan, "exterior", G_VARIANT_TYPE_VARDICT);
		if (exterior != NULL) {
			sim->exterior = TRUE;
			sim->climate = LF_CLIMATE_DEFAULT;
			(void)g_variant_lookup(exterior, "climate", "i", &sim->climate);
			sim->has_rect = g_variant_lookup(exterior, "location", "(dddd)", &sim->rect[0], &sim->rect[1],
			                                 &sim->rect[2], &sim->rect[3]);
			sim->minute = lf_world_time_to_classic(self->clock);
			sim->told = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
		}
		{
			g_autoptr(GVariant) walk = NULL;

			walk = g_variant_lookup_value(plan, "walk", G_VARIANT_TYPE_VARDICT);
			if (walk != NULL) {
				g_autoptr(GVariant) cells = NULL;
				gdouble cell;
				guint32 size;

				cells = g_variant_lookup_value(walk, "cells", G_VARIANT_TYPE_BYTESTRING);
				if (cells != NULL && g_variant_lookup(walk, "cell", "d", &cell) &&
				    g_variant_lookup(walk, "size", "u", &size))
					sim->grid = lf_walk_grid_new(size, cell, (const guint8 *)g_variant_get_data(cells),
					                             g_variant_get_size(cells));
			}
		}
		{
			g_autoptr(GVariant) entrances = NULL;

			entrances = g_variant_lookup_value(plan, "entrances", G_VARIANT_TYPE("a(ddd)"));
			if (entrances != NULL && g_variant_n_children(entrances) > 0) {
				GVariantIter iter;
				gdouble at[3];

				sim->entrances = g_array_new(FALSE, FALSE, sizeof(gdouble));
				g_variant_iter_init(&iter, entrances);
				while (g_variant_iter_next(&iter, "(ddd)", &at[0], &at[1], &at[2]))
					g_array_append_vals(sim->entrances, at, 3);
			}
		}
		heights = g_variant_lookup_value(plan, "heights", G_VARIANT_TYPE("ad"));
		if (heights != NULL) {
			const gdouble *values;
			gsize n;

			values = (const gdouble *)g_variant_get_fixed_array(heights, &n, sizeof(gdouble));
			for (sim->n_heights = 2; (gsize)sim->n_heights * sim->n_heights < n; sim->n_heights++)
				;
			sim->heights = (gdouble *)g_memdup2(values, n * sizeof(gdouble));
		}
	}
	return sim;
}

static gboolean
sim_is_empty(Sim *sim)
{
	/* G1: an exterior the realm runs is kept even while nothing stands there */
	return g_hash_table_size(sim->foes) == 0 && g_hash_table_size(sim->doors) == 0 &&
	       g_hash_table_size(sim->containers) == 0 && g_hash_table_size(sim->figures) == 0 &&
	       !sim->exterior;
}

/* whether @sim holds anything a memory keeps: doors, containers, foes that are no raid's or encounter's */
static gboolean
sim_has_own(Sim *sim)
{
	GHashTableIter iter;
	gpointer value;

	if (g_hash_table_size(sim->doors) > 0 || g_hash_table_size(sim->containers) > 0)
		return TRUE;
	g_hash_table_iter_init(&iter, sim->foes);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		if (!((Foe *)value)->transient)
			return TRUE;
	return FALSE;
}

/* the memory record: what changed since the plan, and when it lapses */
static GVariant *
sim_memory(
	LfServerWorld *self,
	Sim           *sim
){
	GVariantBuilder foes;
	GVariantBuilder places;
	GVariantBuilder doors;
	GVariantBuilder containers;
	GVariantDict memory;
	GHashTableIter iter;
	gpointer value;
	gint64 now;

	now = now_unix(self);
	g_variant_builder_init(&foes, G_VARIANT_TYPE("a(ubuxua(tsyuay))"));
	g_hash_table_iter_init(&iter, sim->foes);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Foe *foe;

		foe = (Foe *)value;
		/* a raid's foe is never remembered: the raid owns it */
		if (foe->transient)
			continue;
		g_variant_builder_add(&foes, "(ubuxu@a(tsyuay))", foe->id, foe->alive,
		                      (guint32)foe->health, foe->respawn_at, (guint32)foe->gold,
		                      items_to_variant(foe->items));
	}
	/* v3 (U17.5): where the living foes stood and their spell points */
	g_variant_builder_init(&places, G_VARIANT_TYPE("a(uddddu)"));
	g_hash_table_iter_init(&iter, sim->foes);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Foe *foe;

		foe = (Foe *)value;
		if (foe->alive)
			g_variant_builder_add(&places, "(uddddu)", foe->id, foe->pos[0], foe->pos[1], foe->pos[2],
			                      foe->yaw, (guint32)(foe->body != NULL
			                                          ? MAX(lf_entity_get_magicka(foe->body), 0) : 0));
	}
	g_variant_builder_init(&doors, G_VARIANT_TYPE("a(ubu)"));
	g_hash_table_iter_init(&iter, sim->doors);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		g_variant_builder_add(&doors, "(ubu)", ((Door *)value)->id, ((Door *)value)->open,
		                      (guint32)((Door *)value)->lock);
	g_variant_builder_init(&containers, G_VARIANT_TYPE("a(uua(tsyuay))"));
	g_hash_table_iter_init(&iter, sim->containers);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Container *container;

		container = (Container *)value;
		g_variant_builder_add(&containers, "(uu@a(tsyuay))", container->id,
		                      (guint32)container->gold, items_to_variant(container->items));
	}
	g_variant_dict_init(&memory, NULL);
	g_variant_dict_insert(&memory, "key", "s", sim->key);
	g_variant_dict_insert(&memory, "saved", "x", now);
	g_variant_dict_insert(&memory, "expires", "x",
	                      now + (gint64)lf_server_config_get_room_memory_seconds(config(self)));
	g_variant_dict_insert_value(&memory, "foes", g_variant_builder_end(&foes));
	g_variant_dict_insert_value(&memory, "places", g_variant_builder_end(&places));
	g_variant_dict_insert_value(&memory, "doors", g_variant_builder_end(&doors));
	g_variant_dict_insert_value(&memory, "containers", g_variant_builder_end(&containers));
	return g_variant_dict_end(&memory);
}

/* applies a memory that has not lapsed; objects it does not name keep the plan */
static void
sim_apply_memory(
	LfServerWorld *self,
	Sim           *sim,
	GVariant      *memory
){
	g_autoptr(GVariant) foes = NULL;
	g_autoptr(GVariant) doors = NULL;
	g_autoptr(GVariant) containers = NULL;
	GVariantIter iter;
	gint64 now;

	now = now_unix(self);
	foes = g_variant_lookup_value(memory, "foes", G_VARIANT_TYPE("a(ubuxua(tsyuay))"));
	if (foes != NULL) {
		guint32 id;
		gboolean alive;
		guint32 health;
		gint64 respawn;
		guint32 gold;
		GVariant *items;

		g_variant_iter_init(&iter, foes);
		while (g_variant_iter_next(&iter, "(ubuxu@a(tsyuay))", &id, &alive, &health, &respawn,
		                           &gold, &items)) {
			Foe *foe;

			foe = (Foe *)g_hash_table_lookup(sim->foes, GUINT_TO_POINTER(id));
			if (foe != NULL && (alive || respawn == 0 || respawn > now)) {
				/* still dead (or wounded): its body keeps what was left */
				foe->alive = alive;
				foe->health = alive ? CLAMP(health, 1u, foe->max_health) : 0;
				foe->respawn_at = alive ? 0 : respawn;
				foe->gold = gold;
				g_ptr_array_unref(foe->items);
				foe->items = items_from_variant(self, items);
			}
			/* a foe whose respawn time passed while nobody was here stands again (the plan) */
			g_variant_unref(items);
		}
	}
	/* v3 (U17.5): the living foes stand where they stood */
	{
		g_autoptr(GVariant) places = NULL;
		guint32 id;
		gdouble at[4];
		guint32 magicka;

		places = g_variant_lookup_value(memory, "places", G_VARIANT_TYPE("a(uddddu)"));
		if (places != NULL) {
			g_variant_iter_init(&iter, places);
			while (g_variant_iter_next(&iter, "(uddddu)", &id, &at[0], &at[1], &at[2], &at[3],
			                           &magicka)) {
				Foe *foe;

				foe = (Foe *)g_hash_table_lookup(sim->foes, GUINT_TO_POINTER(id));
				if (foe == NULL || !foe->alive || !isfinite(at[0]) || !isfinite(at[1]) ||
				    !isfinite(at[2]) || !isfinite(at[3]))
					continue;
				memcpy(foe->pos, at, sizeof(foe->pos));
				foe->yaw = at[3];
				if (foe->body != NULL)
					lf_entity_set_magicka(foe->body, (gint)MIN(magicka, (guint32)G_MAXINT32));
			}
		}
	}
	doors = g_variant_lookup_value(memory, "doors", G_VARIANT_TYPE("a(ubu)"));
	if (doors != NULL) {
		guint32 id;
		guint32 lock;
		gboolean open;

		g_variant_iter_init(&iter, doors);
		while (g_variant_iter_next(&iter, "(ubu)", &id, &open, &lock)) {
			Door *door;

			door = (Door *)g_hash_table_lookup(sim->doors, GUINT_TO_POINTER(id));
			if (door == NULL)
				continue;
			door->open = open;
			/* MEMORY_DOOR_PLAN_LOCK: a memory of v1 knew no locks: the plan's */
			if (lock != LF_SERVER_MEMORY_PLAN_LOCK) {
				door->lock = lock;
				door->locked = lock > 0;
			}
		}
	}
	containers = g_variant_lookup_value(memory, "containers", G_VARIANT_TYPE("a(uua(tsyuay))"));
	if (containers != NULL) {
		guint32 id;
		guint32 gold;
		GVariant *items;

		g_variant_iter_init(&iter, containers);
		while (g_variant_iter_next(&iter, "(uu@a(tsyuay))", &id, &gold, &items)) {
			Container *container;

			container = (Container *)g_hash_table_lookup(sim->containers, GUINT_TO_POINTER(id));
			if (container != NULL) {
				container->gold = gold;
				g_ptr_array_unref(container->items);
				container->items = items_from_variant(self, items);
			}
			g_variant_unref(items);
		}
	}
}

static void
sim_publish_all(
	LfServerWorld *self,
	Sim           *sim
){
	GHashTableIter iter;
	gpointer value;

	g_hash_table_iter_init(&iter, sim->foes);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		publish_foe(self, sim, (Foe *)value);
	g_hash_table_iter_init(&iter, sim->doors);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		publish_door(self, sim, (Door *)value);
	g_hash_table_iter_init(&iter, sim->containers);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		publish_container(self, sim, (Container *)value);
	g_hash_table_iter_init(&iter, sim->figures);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		publish_figure(self, sim, (Figure *)value);
}

/* the gaps unit G5: M11's numbers for the ranks (foes.elite-* and
 * foes.champion-* at their defaults: the realm has no game options) */
#define DELVE_ELITE_HEALTH (3.0)
#define DELVE_ELITE_DAMAGE (1.5)
#define DELVE_CHAMPION_HEALTH (4.0)
#define DELVE_CHAMPION_DAMAGE (1.75)
/* per mille of plain foes the fire aura makes burning champions (LfDelves's) */
#define DELVE_FIRE_AURA_CHANCE (100)

/*
 * delve_rank:
 * The gaps unit G5: a delve foe's rank as LfDelves promotes it offline:
 * the tier's elite and champion odds (champions doubled and elites half
 * again with the champions affix), a champion's powers by its level,
 * with the fire aura one plain foe in ten turns a burning champion and
 * every champion burns.  The rank's health and blows (M11's defaults) and
 * an epithet go into the plan entry, with "rank" and "affixes".
 */
static void
delve_rank(
	GVariantDict *d,
	gint          tier,
	guint         week_affixes,
	LfRandom     *random
){
	g_autofree gchar *name = NULL;
	LfDelveTier row;
	LfFoeRank rank;
	gdouble health_mult;
	gdouble damage_mult;
	guint32 value;
	guint affixes;
	gint elite;
	gint champion;
	gint level;
	gint mobile;

	if (g_variant_dict_lookup(d, "ally", "b", NULL) || g_variant_dict_lookup(d, "rank", "u", &value))
		return;
	level = g_variant_dict_lookup(d, "level", "u", &value) ? (gint)value : 1;
	lf_delve_tier_get(tier, &row);
	elite = row.elite_chance;
	champion = row.champion_chance;
	if ((week_affixes & (1u << LF_DELVE_AFFIX_CHAMPIONS)) != 0) {
		champion *= 2;
		elite += elite / 2;
	}
	rank = lf_foe_roll_rank(level, 1, elite, champion, random, &affixes);
	if ((week_affixes & (1u << LF_DELVE_AFFIX_FIRE_AURA)) != 0) {
		if (rank == LF_FOE_RANK_PLAIN && lf_random_range(random, 0, 1000) < DELVE_FIRE_AURA_CHANCE)
			rank = LF_FOE_RANK_CHAMPION;
		if (rank == LF_FOE_RANK_CHAMPION)
			affixes |= 1u << LF_FOE_AFFIX_FIRE_AURA;
	}
	if (rank == LF_FOE_RANK_PLAIN)
		return;
	if (rank == LF_FOE_RANK_CHAMPION && affixes == 0)
		affixes = lf_foe_roll_affixes(1, random);
	if (rank == LF_FOE_RANK_ELITE)
		affixes = 0;
	health_mult = rank == LF_FOE_RANK_ELITE ? DELVE_ELITE_HEALTH : DELVE_CHAMPION_HEALTH;
	damage_mult = rank == LF_FOE_RANK_ELITE ? DELVE_ELITE_DAMAGE : DELVE_CHAMPION_DAMAGE;
	if (g_variant_dict_lookup(d, "health", "u", &value))
		g_variant_dict_insert(d, "health", "u", (guint32)CLAMP(round((gdouble)value * health_mult), 1.0,
		                                                       (gdouble)PLAN_MAX_HEALTH));
	if (g_variant_dict_lookup(d, "damage-min", "u", &value))
		g_variant_dict_insert(d, "damage-min", "u", (guint32)ceil((gdouble)value * damage_mult));
	if (g_variant_dict_lookup(d, "damage-max", "u", &value))
		g_variant_dict_insert(d, "damage-max", "u", (guint32)ceil((gdouble)value * damage_mult));
	g_variant_dict_insert(d, "rank", "u", (guint32)rank);
	g_variant_dict_insert(d, "affixes", "u", (guint32)affixes);
	/* the name the games show over the puppet: "Given the Epithet", M11's rule */
	if (!g_variant_dict_lookup(d, "mobile", "i", &mobile))
		mobile = -1;
	name = lf_foe_make_name(rank, affixes, mobile >= 128, (guint32)lf_random_range(random, 0, G_MAXINT));
	if (name != NULL && name[0] != '\0' && strlen(name) <= 64)
		g_variant_dict_insert(d, "name", "s", name);
}

/*
 * U19.1: a finder delve's foes as M12 scales them: health by the tier and
 * the group's size (lf_delve_foe_health_scale()), damage by the tier,
 * the level by the tier's offset (lf_delve_tier_foe_level()); the tier
 * and size travel in the room's instance tag.  Other plans pass through.
 * Takes @plan, returns the plan to run.
 */
static GVariant *
delve_scaled_plan(
	LfServerWorld *self,
	const gchar   *key,
	GVariant      *plan
){
	g_autoptr(GVariant) owned = NULL;
	g_autoptr(GVariant) foes = NULL;
	g_autoptr(LfRandom) random = NULL;
	GVariantBuilder scaled;
	GVariantDict out;
	GVariantIter iter;
	GVariant *foe;
	gdouble health_scale;
	gdouble damage_scale;
	gdouble speed_scale;
	guint affixes;
	guint week;
	guint tier;
	guint party;

	owned = plan;
	if (!lf_finder_parse_delve_tag(lf_online_room_key_get_instance(key), &tier, &party, NULL, NULL))
		return g_steal_pointer(&owned);
	foes = g_variant_lookup_value(owned, "foes", G_VARIANT_TYPE("aa{sv}"));
	if (foes == NULL)
		return g_steal_pointer(&owned);
	/* M19 integration: the week's affixes of the tier (the realm clock's
	 * week, the one every member's game draws): fortified and frenzied
	 * through M12's scales, swift as a fifth more speed; the gaps unit
	 * G5: champions and the fire aura as ranks of the room's own foes
	 * (delve_rank()), darkness each game's light */
	week = lf_delve_week_of_seconds(lf_server_world_get_world_seconds(self));
	affixes = lf_delve_affixes_for_tier(lf_delve_week_affixes(week), week, (gint)tier);
	health_scale = lf_delve_foe_health_scale((gint)tier, party, affixes, FALSE);
	damage_scale = lf_delve_foe_damage_scale((gint)tier, affixes);
	/* the same instance rolls the same ranks (the key's own stream) */
	random = lf_random_new((guint64)g_str_hash(key) * 2654435761u + week);
	speed_scale = (affixes & (1u << LF_DELVE_AFFIX_SWIFT)) != 0 ? 1.2 : 1.0;
	g_variant_builder_init(&scaled, G_VARIANT_TYPE("aa{sv}"));
	g_variant_iter_init(&iter, foes);
	while ((foe = g_variant_iter_next_value(&iter)) != NULL) {
		GVariantDict d;
		guint32 value;

		g_variant_dict_init(&d, foe);
		if (g_variant_dict_lookup(&d, "health", "u", &value))
			g_variant_dict_insert(&d, "health", "u",
			                      (guint32)MAX(ceil((gdouble)value * health_scale), 1.0));
		if (g_variant_dict_lookup(&d, "damage-min", "u", &value))
			g_variant_dict_insert(&d, "damage-min", "u", (guint32)ceil((gdouble)value * damage_scale));
		if (g_variant_dict_lookup(&d, "damage-max", "u", &value))
			g_variant_dict_insert(&d, "damage-max", "u", (guint32)ceil((gdouble)value * damage_scale));
		if (g_variant_dict_lookup(&d, "level", "u", &value))
			g_variant_dict_insert(&d, "level", "u",
			                      (guint32)MAX(lf_delve_tier_foe_level((gint)tier, (gint)value, (gint)value), 1));
		if (speed_scale != 1.0) {
			gdouble speed;

			if (!g_variant_dict_lookup(&d, "speed", "d", &speed))
				speed = FOE_SPEED;
			g_variant_dict_insert(&d, "speed", "d", speed * speed_scale);
		}
		delve_rank(&d, (gint)tier, affixes, random);
		g_variant_builder_add_value(&scaled, g_variant_dict_end(&d));
		g_variant_unref(foe);
	}
	g_variant_dict_init(&out, owned);
	g_variant_dict_insert_value(&out, "foes", g_variant_builder_end(&scaled));
	return g_variant_ref_sink(g_variant_dict_end(&out));
}

/*
 * Adds foes (an aa{sv} of plan entries) to @sim: entries that fail the
 * plan checks, or whose id the room already uses, are refused whole.
 */
static gboolean
sim_add_foes(
	LfServerWorld  *self,
	Sim            *sim,
	GVariant       *foes,
	GError        **error
){
	g_autoptr(GVariant) plan = NULL;
	GVariantDict dict;
	GVariantIter iter;
	GVariant *entry;
	GList *added;
	GList *l;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert_value(&dict, "foes", foes);
	plan = g_variant_ref_sink(g_variant_dict_end(&dict));
	if (!lf_server_world_check_plan(plan, error))
		return FALSE;
	/* the ids may clash with the room's own objects */
	g_variant_iter_init(&iter, foes);
	while ((entry = g_variant_iter_next_value(&iter)) != NULL) {
		g_autoptr(GVariant) owned = entry;
		guint32 id;

		g_variant_lookup(owned, "id", "u", &id);
		if (g_hash_table_contains(sim->doors, GUINT_TO_POINTER(id)) ||
		    g_hash_table_contains(sim->containers, GUINT_TO_POINTER(id))) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "the room %s already has an object %u", sim->key, id);
			return FALSE;
		}
	}
	added = NULL;
	g_variant_iter_init(&iter, foes);
	while ((entry = g_variant_iter_next_value(&iter)) != NULL) {
		g_autoptr(GVariant) owned = entry;
		Foe *foe;
		guint32 id;

		/* a foe the room already has is left as it is (adding is idempotent) */
		g_variant_lookup(owned, "id", "u", &id);
		if (g_hash_table_contains(sim->foes, GUINT_TO_POINTER(id)))
			continue;
		foe = foe_from_plan(self, owned);
		g_hash_table_replace(sim->foes, GUINT_TO_POINTER(foe->id), foe);
		added = g_list_prepend(added, foe);
	}
	/* a sim of a room with players publishes what it gained */
	for (l = added; l != NULL; l = l->next)
		publish_foe(self, sim, (Foe *)l->data);
	g_list_free(added);
	return TRUE;
}

/* the raids' foes of a room that opens (providers may add none) */
static void
sim_apply_providers(
	LfServerWorld *self,
	Sim           *sim
){
	guint i;

	for (i = 0; self->providers != NULL && i < self->providers->len; i++) {
		g_autoptr(GVariant) foes = NULL;
		g_autoptr(GError) error = NULL;
		Provider *provider;

		provider = (Provider *)g_ptr_array_index(self->providers, i);
		foes = provider->func(sim->key, provider->data);
		if (foes == NULL)
			continue;
		g_variant_ref_sink(foes);
		if (!sim_add_foes(self, sim, foes, &error))
			g_warning("online server: raid foes of %s refused: %s", sim->key, error->message);
	}
}

/* a room opened: its plan, its memory when it has one, published */
static void
sim_open(
	LfServerWorld *self,
	const gchar   *key
){
	g_autoptr(GVariant) plan = NULL;
	g_autoptr(GVariant) record = NULL;
	g_autoptr(GError) error = NULL;
	Sim *sim;

	if (g_hash_table_contains(self->sims, key))
		return;
	/* U19.1: the source plans an instance (a finder delve's layout) or
	 * the room it copies; its memory is its own */
	plan = lf_server_room_source_build_plan(self->source != NULL ? self->source : self->empty, key,
	                                        &error);
	if (plan != NULL)
		plan = delve_scaled_plan(self, key, plan);
	if (plan == NULL) {
		g_warning("online server: no plan for %s: %s", key, error->message);
		return;
	}
	if (!lf_server_world_check_plan(plan, &error)) {
		g_warning("online server: the plan of %s is refused: %s", key, error->message);
		return;
	}
	sim = sim_from_plan(self, key, plan);
	/* M19: the foes the raids stand in this room */
	sim_apply_providers(self, sim);
	if (sim_is_empty(sim)) {
		/* nothing to run: the room stays an M16 room */
		sim_free(sim);
		return;
	}
	record = lf_server_store_load_record(lf_server_get_store(self->server), LF_SERVER_RECORD_ROOM,
	                                     key, &error);
	if (record != NULL) {
		g_autoptr(GVariant) memory = NULL;
		gint64 expires;

		memory = g_variant_lookup_value(record, "memory", G_VARIANT_TYPE_VARDICT);
		if (memory != NULL && g_variant_lookup(memory, "expires", "x", &expires) &&
		    expires > now_unix(self))
			sim_apply_memory(self, sim, memory);
	} else if (!g_error_matches(error, LF_ERROR, LF_ERROR_NOT_FOUND)) {
		/* a damaged memory is forgotten, never half-applied */
		g_warning("online server: the memory of %s: %s", key, error->message);
	}
	/* U17.5: the doors as the room remembers them */
	if (sim->level != NULL) {
		GHashTableIter iter;
		gpointer value;

		g_hash_table_iter_init(&iter, sim->doors);
		while (g_hash_table_iter_next(&iter, NULL, &value))
			sim_door_changed(sim, (Door *)value);
	}
	g_hash_table_replace(self->sims, g_strdup(key), sim);
	sim_publish_all(self, sim);
}

/* writes the memory of a running room (it keeps running) */
static void
sim_remember(
	LfServerWorld *self,
	Sim           *sim
){
	g_autoptr(GError) error = NULL;
	GVariantDict sections;

	/* a room with nothing of its own (an empty sim that only carried a
	 * fight's missiles or a raid's transient foes) leaves no memory, nor
	 * does a forgotten one (a closed instance) */
	if (!sim_has_own(sim) || g_hash_table_contains(self->forgotten, sim->key))
		return;
	g_variant_dict_init(&sections, NULL);
	g_variant_dict_insert_value(&sections, "memory", sim_memory(self, sim));
	if (!lf_server_store_save_record(lf_server_get_store(self->server), LF_SERVER_RECORD_ROOM,
	                                 sim->key, g_variant_dict_end(&sections), &error))
		g_warning("online server: the memory of %s: %s", sim->key, error->message);
}

/* writes the memory and takes the room's objects away, so it may close */
static void
sim_sleep(
	LfServerWorld *self,
	Sim           *sim
){
	LfServerRoom *room;
	GHashTableIter iter;
	gpointer key;

	sim_remember(self, sim);
	room = lf_server_get_room(self->server, sim->key);
	if (room != NULL) {
		g_hash_table_iter_init(&iter, sim->foes);
		while (g_hash_table_iter_next(&iter, &key, NULL))
			lf_server_room_remove(room, GPOINTER_TO_UINT(key));
		g_hash_table_iter_init(&iter, sim->doors);
		while (g_hash_table_iter_next(&iter, &key, NULL))
			lf_server_room_remove(room, GPOINTER_TO_UINT(key));
		g_hash_table_iter_init(&iter, sim->containers);
		while (g_hash_table_iter_next(&iter, &key, NULL))
			lf_server_room_remove(room, GPOINTER_TO_UINT(key));
		g_hash_table_iter_init(&iter, sim->figures);
		while (g_hash_table_iter_next(&iter, &key, NULL))
			lf_server_room_remove(room, GPOINTER_TO_UINT(key));
	}
}

/* the sim of the room a playing account is in */
static Sim *
player_sim(
	LfServerWorld *self,
	const gchar   *account,
	gdouble       *position
){
	const gchar *room;

	room = lf_server_get_player_room(self->server, account);
	if (room == NULL || !lf_server_get_player_position(self->server, account, position))
		return NULL;
	return (Sim *)g_hash_table_lookup(self->sims, room);
}

/* a foe, door or container of @sim by its replicated entity id */
static gpointer
sim_find_entity(
	Sim      *sim,
	guint64   entity,
	gint     *kind
){
	GHashTableIter iter;
	gpointer value;

	g_hash_table_iter_init(&iter, sim->foes);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		if (((Foe *)value)->entity == entity) {
			*kind = 0;
			return value;
		}
	g_hash_table_iter_init(&iter, sim->doors);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		if (((Door *)value)->entity == entity) {
			*kind = 1;
			return value;
		}
	g_hash_table_iter_init(&iter, sim->containers);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		if (((Container *)value)->entity == entity) {
			*kind = 2;
			return value;
		}
	return NULL;
}

/* ------------------------------------------------------------------ */
/* Combat                                                             */

/* the server's dice for a blow: d(3 + level) plus strength's bonus */
static guint
player_damage(
	LfServerWorld *self,
	Character     *c
){
	gint bonus;
	gint roll;

	bonus = ((gint)character_attribute(self, c, 0) - 50) / 10;
	roll = 1 + g_rand_int_range(self->rand, 0, 3 + (gint)c->level);
	return (guint)MAX(roll + bonus, 1);
}

static void
player_died(
	LfServerWorld *self,
	Sim           *sim,
	Character     *c,
	Foe           *killer
){
	g_autofree gchar *body = NULL;
	g_autofree gchar *foe_name = NULL;
	g_autoptr(GVariant) receipt = NULL;
	guint lost;

	c->dead = TRUE;
	c->resting = FALSE;
	c->health = 0;
	c->deaths++;
	c->respawn_at_us = now_us(self) +
	                   (gint64)lf_server_config_get_respawn_seconds(config(self)) * G_USEC_PER_SEC;
	/* the gold a death costs falls to the foe's body: others may recover it */
	lost = (guint)(((guint64)c->gold * lf_server_config_get_death_gold_percent(config(self))) / 100);
	c->gold -= lost;
	killer->gold += lost;
	foe_name = clean_value(killer->name);
	body = g_strdup_printf("account=%s;room=%s;foe=%s;gold-lost=%u;deaths=%u", c->account,
	                       sim->key, foe_name, lost, c->deaths);
	receipt = issue_receipt(self, c, "death", body);
	send_event(self, c->account, LF_WORLD_EVENT_DIED, killer->entity, killer->name,
	           spirit_enabled(self) ? "spirit" : NULL, (gint)lost);
	send_receipt(self, c, receipt);
	/* the gaps unit G5: the WoW style death the realm runs */
	if (spirit_enabled(self))
		spirit_died(self, c, sim->key, killer->name);
	change_renown(self, c, -5, "you died");
	send_character(self, c);
	character_save(self, c);
	g_signal_emit(self, signals[SIGNAL_PLAYER_DIED], 0, c->account, sim->key);
}

static void
foe_died(
	LfServerWorld *self,
	Sim           *sim,
	Foe           *foe,
	Character     *killer,
	const gchar   *slayer
){
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	guint respawn;

	foe->alive = FALSE;
	foe->health = 0;
	self->stats.foe_kills++;
	/* the gaps unit G5: a revenant's player hears of its fall */
	if (foe->revenant != 0 && foe->pursues != NULL)
		send_event(self, foe->pursues, LF_WORLD_EVENT_REVENANT, foe->entity, foe->name, "slain",
		           (gint)foe->revenant);
	g_clear_pointer(&foe->target, g_free);
	respawn = foe->transient ? 0 : lf_server_config_get_foe_respawn_seconds(config(self));
	foe->respawn_at = respawn > 0 ? now_unix(self) + respawn : 0;

	/* kill credit: the killing blow gets the foe's level of renown,
	 * everybody else who hurt it half */
	g_hash_table_iter_init(&iter, foe->damagers);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		Character *c;
		gint gain;

		c = character_get(self, (const gchar *)key);
		if (c == NULL)
			continue;
		c->kills++;
		gain = c == killer ? (gint)MAX(foe->level, 1u) : (gint)MAX(foe->level / 2, 1u);
		change_renown(self, c, gain, foe->name);
	}
	/* U17.5: a spell still running on it may kill it with nobody's blow */
	/* M19: a foe may fall to another (the town watch, or a raider cutting a guard
	 * down): @slayer names it and nobody's blow was the last */
	broadcast_room(self, sim->key, LF_WORLD_EVENT_KILLED, foe->entity,
	               killer != NULL ? lf_server_get_player_display_name(self->server, killer->account)
	                              : (slayer != NULL ? slayer : "a foe"),
	               foe->name, 0, NULL);
	publish_foe(self, sim, foe);
	g_signal_emit(self, signals[SIGNAL_FOE_DIED], 0, sim->key, foe->id,
	              killer != NULL ? killer->account : "");
}

static Sim *sim_ensure(LfServerWorld *self, const gchar *key);
static Sim *fight_sim(LfServerWorld *self, Character *c, guint64 target, gdouble *at);

static void
act_attack(
	LfServerWorld *self,
	Character     *c,
	guint64        target
){
	gdouble at[3];
	gint64 now;
	gpointer found;
	gint kind;
	Sim *sim;
	Foe *foe;
	guint damage;
	gpointer before;

	/* U19.2: a player's body, or a match's object, is PvP's to judge */
	if (lf_server_pvp_attack(lf_server_get_pvp(self->server), c->account, target))
		return;
	/* U17.5: a player's body (in any room: M19's fights between players):
	 * the harm guard decides */
	if (lf_server_find_player_by_entity(self->server, target) != NULL) {
		if (fight_sim(self, c, target, at) == NULL) {
			refuse(self, c->account, "nothing to fight here");
			return;
		}
		melee_player(self, c, lf_server_find_player_by_entity(self->server, target), at);
		return;
	}
	sim = player_sim(self, c->account, at);
	if (sim == NULL) {
		refuse(self, c->account, "nothing to fight here");
		return;
	}
	found = sim_find_entity(sim, target, &kind);
	/* U17.5: a player's body: the harm guard decides */
	if (found == NULL && lf_server_find_player_by_entity(self->server, target) != NULL) {
		melee_player(self, c, lf_server_find_player_by_entity(self->server, target), at);
		return;
	}
	if (found == NULL || kind != 0 || !((Foe *)found)->alive) {
		refuse(self, c->account, "no foe to hit there");
		return;
	}
	foe = (Foe *)found;
	if (foe->ally) {
		/* M19: the town watch fights beside the players */
		refuse(self, c->account, "that is a guard of the town watch");
		return;
	}
	if (distance(at, foe->pos) > lf_server_config_get_melee_reach(config(self))) {
		refuse(self, c->account, "too far to hit");
		return;
	}
	now = now_us(self);
	if (c->last_blow_us != 0 &&
	    now - c->last_blow_us < (gint64)(lf_server_config_get_attack_interval(config(self)) *
	                                    G_USEC_PER_SEC)) {
		refuse(self, c->account, "too fast");
		return;
	}
	c->last_blow_us = now;
	c->resting = FALSE;
	c->last_target = foe->entity;

	/* the foe turns on whoever hits it when it fights nobody */
	if (foe->target == NULL)
		foe->target = g_strdup(c->account);
	/* U17.5: a foe of the catalog: the session's melee formulas */
	if (melee_foe_classic(self, sim, c, foe))
		return;
	if ((gint)g_rand_int_range(self->rand, 0, 100) < (gint)foe->armor) {
		send_event(self, c->account, LF_WORLD_EVENT_MISSED, foe->entity, foe->name, NULL, 0);
		return;
	}
	/* one roll (MIN() would evaluate its arguments twice) */
	character_tally_blow(self, c);
	damage = (guint)server_damage(self, (gint)player_damage(self, c), LF_DAMAGE_SOURCE_MELEE,
	                              foe->entity, "monster", c, NULL);
	if (damage == 0) {
		send_event(self, c->account, LF_WORLD_EVENT_MISSED, foe->entity, foe->name, NULL, 0);
		return;
	}
	damage = MIN(damage, foe->health);
	foe->health -= damage;
	before = g_hash_table_lookup(foe->damagers, c->account);
	g_hash_table_replace(foe->damagers, g_strdup(c->account),
	                     GUINT_TO_POINTER(GPOINTER_TO_UINT(before) + damage));
	send_event(self, c->account, LF_WORLD_EVENT_DAMAGED, foe->entity, foe->name,
	           foe->health == 0 ? "dead" : NULL, (gint)damage);
	/* M19: the raids tag a foe for everyone who hurt it */
	g_signal_emit(self, signals[SIGNAL_FOE_HURT], 0, sim->key, foe->id, c->account, damage,
	              foe->health);
	if (foe->health == 0)
		foe_died(self, sim, foe, c, NULL);
	else
		publish_foe(self, sim, foe);
}

/* the nearest living foe of the other side (allies against the rest) within @radius */
static Foe *
nearest_opponent(
	Sim     *sim,
	Foe     *foe,
	gdouble  radius
){
	GHashTableIter iter;
	gpointer value;
	Foe *best;
	gdouble best_d;

	best = NULL;
	best_d = radius;
	g_hash_table_iter_init(&iter, sim->foes);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Foe *other;
		gdouble d;

		other = (Foe *)value;
		/* the gaps unit G5: the law's guards and revenants are a player's
		 * business, neither the watch's nor its quarry */
		if (other == foe || !other->alive || other->ally == foe->ally || other->pursues != NULL ||
		    foe->pursues != NULL)
			continue;
		d = distance(foe->pos, other->pos);
		if (d <= best_d) {
			best_d = d;
			best = other;
		}
	}
	return best;
}

/* the foe @foe fights (its target_foe), kept while it lives, stays of the other side and is near */
static Foe *
foe_quarry(
	Sim     *sim,
	Foe     *foe,
	gdouble  radius
){
	Foe *quarry;

	quarry = foe->target_foe != 0 ? (Foe *)g_hash_table_lookup(sim->foes, GUINT_TO_POINTER(foe->target_foe))
	                              : NULL;
	if (quarry != NULL && (!quarry->alive || quarry->ally == foe->ally ||
	                       distance(foe->pos, quarry->pos) > radius * 2.0))
		quarry = NULL;
	if (quarry == NULL)
		quarry = nearest_opponent(sim, foe, radius);
	foe->target_foe = quarry != NULL ? quarry->id : 0;
	return quarry;
}

/*
 * M19: one blow of @foe on another foe (a guard of the town watch on a
 * raider, or a raider on a guard): the same hit chance and damage roll
 * as on a player; the struck foe turns on its attacker when it fights
 * nobody, and a foe brought to nothing falls with @foe named as its
 * slayer (nobody's kill: the renown goes to the players who hurt it).
 */
static void
foe_strike_foe(
	LfServerWorld *self,
	Sim           *sim,
	Foe           *foe,
	Foe           *victim
){
	guint damage;

	foe->cooldown = lf_server_config_get_foe_attack_interval(config(self));
	if ((gint)g_rand_int_range(self->rand, 0, 100) >= FOE_HIT_CHANCE ||
	    (gint)g_rand_int_range(self->rand, 0, 100) < (gint)victim->armor)
		return;
	damage = foe->damage_min +
	         (guint)g_rand_int_range(self->rand, 0, (gint)(foe->damage_max - foe->damage_min) + 1);
	damage = MIN(MAX(damage, 1u), victim->health);
	victim->health -= damage;
	if (victim->target == NULL && victim->target_foe == 0)
		victim->target_foe = foe->id;
	if (victim->health == 0)
		foe_died(self, sim, victim, NULL, foe->name);
	else
		publish_foe(self, sim, victim);
}

/* ------------------------------------------------------------------ */
/* U17.5: room geometry, classic bodies, shots and spells             */

/* the enemy definitions: the set catalog, else the built-in tables */
static LfEnemyCatalog *
enemies(LfServerWorld *self)
{
	if (self->enemies == NULL) {
		g_autoptr(GError) error = NULL;

		self->enemies = lf_enemy_catalog_new(lf_tables_get_default(), NULL, NULL, &error);
		if (self->enemies == NULL)
			g_warning("online server: no enemy definitions: %s", error->message);
	}
	return self->enemies;
}

/* a point @height above the feet @feet as floats */
static void
point_above(
	const gdouble *feet,
	gdouble        height,
	gfloat        *out
){
	out[0] = (gfloat)feet[0];
	out[1] = (gfloat)(feet[1] + height);
	out[2] = (gfloat)feet[2];
}

/* whether the eye at @from sees the chest at @to (no level: always) */
static gboolean
room_sees(
	Sim           *sim,
	const gdouble *from,
	const gdouble *to
){
	gfloat a[3];
	gfloat b[3];

	if (sim->level == NULL || !lrg_nav_level_is_baked(sim->level))
		return TRUE;
	point_above(from, LF_SERVER_COMBAT_EYE, a);
	point_above(to, LF_SERVER_COMBAT_CHEST, b);
	return lrg_nav_level_has_line_of_sight(sim->level, a, b, NULL);
}

/* a door's state changed: the walk and sight mesh follows */
static void
sim_door_changed(
	Sim  *sim,
	Door *door
){
	if (sim->level != NULL)
		lrg_nav_level_set_door_state(sim->level, door->id,
		                             lf_server_combat_door_state(door->open, door->lock));
}

static void
on_level_baked(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *key = (gchar *)user_data;

	if (!lrg_nav_level_bake_finish(LRG_NAV_LEVEL(source), result, &error))
		g_message("online server: the walk mesh of %s: %s (foes walk straight)", key, error->message);
	else
		g_debug("online server: the walk mesh of %s is baked (%.2f s)", key,
		        lrg_nav_poly_mesh_get_bake_seconds(lrg_nav_level_get_nav_mesh(LRG_NAV_LEVEL(source))));
}

/*
 * room_level:
 * The walk and sight mesh of the room @key from its plan: kept across
 * the room's sleeps (the geometry never changes; the doors take the
 * room's states when it wakes).  A small level bakes at once, a large
 * one on a worker while the room runs without it (foes walk straight
 * and see everything until it is ready).
 */
static LrgNavLevel *
room_level(
	LfServerWorld *self,
	const gchar   *key,
	GVariant      *plan
){
	g_autoptr(GError) error = NULL;
	LrgNavLevel *level;

	if (!lf_server_config_get_room_navigation(config(self)))
		return NULL;
	level = (LrgNavLevel *)g_hash_table_lookup(self->levels, key);
	if (level != NULL)
		return (LrgNavLevel *)g_object_ref(level);
	level = lf_server_combat_level_new(plan);
	if (level == NULL)
		return NULL;
	g_hash_table_replace(self->levels, g_strdup(key), g_object_ref(level));
	self->stats.levels++;
	if (lrg_nav_level_get_triangle_count(level) < LF_SERVER_COMBAT_SYNC_BAKE_TRIANGLES) {
		/* a room with nothing walkable (a plane of synthetic blocks) runs
		 * without a mesh, as one that has no geometry: foes walk straight */
		if (!lrg_nav_level_bake(level, &error))
			g_message("online server: the walk mesh of %s: %s (foes walk straight)", key, error->message);
	} else {
		lrg_nav_level_bake_async(level, NULL, on_level_baked, g_strdup(key));
	}
	return level;
}

/* --- the classic bodies --- */

/*
 * character_body:
 * The realm character as the entity the formulas and spells take: its
 * level, attributes, skills, health and spell points, and its worn
 * items equipped (armour values) when the server reads items.  Rebuilt
 * when the character changed (body_stale); health and spell points
 * always follow the character.
 */
static LfEntity *
character_body(
	LfServerWorld *self,
	Character     *c
){
	if (c->body == NULL) {
		c->body = LF_ENTITY(lf_server_body_new(LF_SERVER_BODY_PLAYER,
		                                       lf_server_get_player_entity_id(self->server,
		                                                                      c->account),
		                                       c->name != NULL ? c->name : c->account));
		lf_server_body_set_account(LF_SERVER_BODY(c->body), c->account);
		c->body_stale = TRUE;
	}
	if (c->body_stale) {
		LfItemCollection *items;
		LfEquipTable *equipment;
		gint armor[LF_BODY_PART_COUNT];
		guint i;

		c->body_stale = FALSE;
		lf_entity_set_level(c->body, (gint)c->level);
		for (i = 0; i < LF_WORLD_ATTRIBUTES; i++)
			lf_entity_set_permanent_attribute(c->body, (LfAttribute)i,
			                                  (gint)character_attribute(self, c, i));
		for (i = 0; i < LF_WORLD_SKILLS; i++)
			lf_entity_set_skill(c->body, (LfSkill)i, (gint)c->skills[i]);
		lf_entity_set_max_health(c->body, (gint)MAX(c->max_health, 1u));
		lf_entity_set_max_magicka(c->body, (gint)c->max_magicka);
		/* the worn items, so the armour and the weapon are the real ones */
		items = lf_entity_get_items(c->body);
		equipment = lf_entity_get_equipment(c->body);
		if (equipment != NULL)
			lf_equip_table_clear(equipment);
		if (items != NULL)
			lf_item_collection_clear(items);
		for (i = 0; self->templates != NULL && items != NULL && i < c->items->len; i++) {
			g_autoptr(LfItem) item = NULL;
			Item *stored;

			stored = (Item *)g_ptr_array_index(c->items, i);
			if (!character_wears(c, stored->id))
				continue;
			item = lf_server_combat_item_from_state(self->templates, stored->state);
			if (item == NULL)
				continue;
			lf_item_collection_add(items, item);
			if (equipment != NULL)
				lf_equip_table_equip(equipment, item, NULL);
		}
		for (i = 0; i < LF_BODY_PART_COUNT; i++)
			armor[i] = 100;
		if (equipment != NULL)
			lf_equip_table_get_armor_values(equipment, armor);
		for (i = 0; i < LF_BODY_PART_COUNT; i++)
			lf_entity_set_armor_value(c->body, (LfBodyPart)i, armor[i]);
	}
	if (lf_entity_is_dead(c->body) && !c->dead && c->health > 0)
		lf_entity_revive(c->body, (gint)c->health);
	lf_entity_set_health(c->body, (gint)c->health);
	lf_entity_set_magicka(c->body, (gint)MIN(c->magicka, c->max_magicka));
	return c->body;
}

/* the weapon the character holds (right hand), NULL for fists */
static LfItem *
character_weapon(Character *c)
{
	LfEquipTable *equipment;

	equipment = c->body != NULL ? lf_entity_get_equipment(c->body) : NULL;
	return equipment != NULL ? lf_equip_table_get_item(equipment, LF_EQUIP_SLOT_RIGHT_HAND) : NULL;
}

/* the skill of the weapon the character holds: hand-to-hand bare-handed */
static LfSkill
character_weapon_skill(Character *c)
{
	LfItemTemplateTable *templates;
	LfItem *weapon;

	weapon = character_weapon(c);
	if (weapon == NULL)
		return LF_SKILL_HAND_TO_HAND;
	templates = lf_item_get_templates(weapon);
	if (templates == NULL)
		return LF_SKILL_NONE;
	return lf_item_template_table_get_skill(templates, lf_item_get_template_index(weapon));
}

/*
 * character_tally:
 * The gaps unit (M17 left the server's blows, shots, casts and picks
 * raising no skill): Daggerfall Unity's TallySkill and RaiseSkills for a
 * realm character.  The uses pass the formula-skill-gain hook (the
 * server's bus while the realm acts: server_formulas_begin()), are
 * counted towards the skill's next point (the "progress" section) and,
 * once they reach lf_formulas_skill_uses_for_advancement() at the skill's
 * value and the character's level (average reflexes and a career
 * multiplier of 1: the realm knows the class only by name), the skill
 * gains a point (up to 100), the tally restarts and the player is told
 * ("skill": name the skill's nick, number the new value).  The level is
 * not raised on the server (it still comes from the import).
 */
static void
character_tally(
	LfServerWorld *self,
	Character     *c,
	LfSkill        skill,
	gint           amount
){
	LfHookEvent *event;
	gint uses;
	gint needed;
	gint value;

	if ((gint)skill < 0 || (gint)skill >= LF_WORLD_SKILLS || amount <= 0)
		return;
	event = lf_formula_hooks_begin(LF_HOOK_FORMULA_SKILL_GAIN);
	if (event != NULL) {
		lf_hook_event_set_string(event, "skill", lf_enum_to_nick(LF_TYPE_SKILL, (gint)skill));
		lf_hook_event_set_int(event, "uses", (gint64)c->skill_uses[skill]);
		lf_hook_event_set_string(event, "account", c->account);
		amount = lf_formula_hooks_finish_int(event, amount);
		if (amount <= 0)
			return;
	}
	uses = CLAMP((gint)c->skill_uses[skill] + amount, 0, CHARACTER_MAX_SKILL_USES);
	value = (gint)c->skills[skill];
	needed = lf_formulas_skill_uses_for_advancement(value, lf_formulas_skill_advancement_multiplier(skill),
	                                                1.0, (gint)c->level);
	if (value < 100 && needed > 0 && uses >= needed) {
		c->skills[skill] = (guint8)(value + 1);
		uses = 0;
		c->body_stale = TRUE;
		self->stats.skills_raised++;
		if (c->online)
			send_event(self, c->account, LF_WORLD_EVENT_SKILL, 0,
			           lf_enum_to_nick(LF_TYPE_SKILL, (gint)skill), "raised", value + 1);
	}
	c->skill_uses[skill] = (guint16)uses;
	c->dirty = TRUE;
}

/* the blow's skills: the weapon's (or hand-to-hand) and critical strike */
static void
character_tally_blow(
	LfServerWorld *self,
	Character     *c
){
	LfSkill skill;

	skill = character_weapon_skill(c);
	if (skill != LF_SKILL_NONE)
		character_tally(self, c, skill, 1);
	character_tally(self, c, LF_SKILL_CRITICAL_STRIKE, 1);
}

/* the foe's body for its definition, bow and spells (at sim creation) */
static void
foe_make_body(
	LfServerWorld *self,
	Foe           *foe
){
	const LfMobileEnemy *mobile;
	LfEnemy *enemy;

	enemy = lf_server_combat_new_foe_body(enemies(self), foe->mobile, foe->level, foe->max_health,
	                                      self->random);
	if (enemy == NULL)
		return;
	foe->body = LF_ENTITY(enemy);
	lf_entity_set_name(foe->body, foe->name);
	mobile = lf_enemy_get_definition(enemy);
	foe->opens_doors = mobile->can_open_doors;
	foe->ranged = mobile->has_ranged_combat;
	foe->flies = mobile->behaviour == LF_MOBILE_BEHAVIOUR_FLYING ||
	             mobile->behaviour == LF_MOBILE_BEHAVIOUR_SPECTRAL;
	foe->aquatic = mobile->behaviour == LF_MOBILE_BEHAVIOUR_AQUATIC;
	if (foe->ranged)
		foe->bow = lf_server_combat_new_bow(self->templates, self->random);
	if (self->magic != NULL) {
		g_autoptr(GError) error = NULL;

		if (!lf_enemy_spells_assign(enemy, self->magic, &error))
			g_debug("online server: %s: no spells: %s", foe->name, error->message);
	}
	foe->caster = lf_spellbook_get_count(lf_entity_get_spellbook(foe->body)) > 0;
}

/* the body's health back into the foe, after formulas or spells */
static void
foe_sync_from_body(Foe *foe)
{
	if (foe->body == NULL)
		return;
	foe->health = (guint)CLAMP(lf_entity_get_health(foe->body), 0, (gint)foe->max_health);
}

/* the foe's health into its body, before formulas or spells */
static void
foe_sync_to_body(Foe *foe)
{
	if (foe->body == NULL)
		return;
	if (lf_entity_is_dead(foe->body) && foe->alive && foe->health > 0)
		lf_entity_revive(foe->body, (gint)foe->health);
	lf_entity_set_health(foe->body, (gint)foe->health);
}

/* --- harm between players --- */

static LfServerHarm
harm_allowed(
	LfServerWorld *self,
	Character     *attacker,
	Character     *victim,
	LfWorldAction  action
){
	if (self->harm_func == NULL || attacker == victim)
		return LF_SERVER_HARM_REFUSED;
	return self->harm_func(self, attacker->account, victim->account, action, self->harm_data);
}

/* M17 integration: @a and @b are in the same group (party or raid) */
static gboolean
same_group(
	LfServerWorld *self,
	Character     *a,
	Character     *b
){
	LfServerGroups *groups;
	guint64 id;

	groups = lf_server_get_groups(self->server);
	if (groups == NULL)
		return FALSE;
	id = lf_server_groups_get_group_id(groups, a->account);
	return id != 0 && id == lf_server_groups_get_group_id(groups, b->account);
}

/*
 * spell_is_hostile:
 * Whether a spell of @caster's would hurt or hold a friend: an effect of
 * the Destruction school (damage, drain, transfer, disintegrate,
 * continuous damage), paralysis, silence or a soul trap; an effect the
 * registry does not know counts as hostile.  Heals, cures,
 * fortifications, shields and the like are not.
 */
static gboolean
spell_is_hostile(
	LfServerWorld          *self,
	Character              *caster,
	LfEffectBundleSettings *spell
){
	LfEffectRegistry *registry;
	guint i;

	registry = NULL;
	if (self->magic != NULL)
		registry = lf_magic_get_registry(self->magic);
	else if (caster->body != NULL)
		registry = lf_effect_manager_get_registry(lf_entity_get_effects(caster->body));
	for (i = 0; spell->effects != NULL && i < spell->effects->len; i++) {
		LfEffectEntry *entry;
		LfEffect *effect;

		entry = (LfEffectEntry *)g_ptr_array_index(spell->effects, i);
		effect = registry != NULL ? lf_effect_registry_get_template(registry, entry->key) : NULL;
		if (effect == NULL || lf_effect_get_properties(effect)->magic_skill == LF_SKILL_DESTRUCTION ||
		    g_strcmp0(entry->key, "Paralyze") == 0 || g_strcmp0(entry->key, "Silence") == 0 ||
		    g_strcmp0(entry->key, "SoulTrap") == 0)
			return TRUE;
	}
	return FALSE;
}

/*
 * spell_is_friendly:
 * A spell of @c's that is not hostile (spell_is_hostile()) at a member
 * of @c's group: a friend's spell.  The gaps unit: such a spell lands as
 * a welcome one (deliver_spell() with @friendly: no saving throw,
 * reflection or resistance), and an area spell takes members this way
 * instead of asking the harm guard.
 */
static gboolean
spell_is_friendly(
	LfServerWorld          *self,
	Character              *c,
	Character              *victim,
	LfEffectBundleSettings *spell
){
	return victim != c && same_group(self, c, victim) && !spell_is_hostile(self, c, spell);
}

/*
 * cast_allowed:
 * A single-target spell of @c at another player (M17 integration: the
 * party target is a real body now).  A member of the caster's group
 * takes a spell that is not hostile (spell_is_hostile()) as a friend's:
 * never lethal, and what it heals counts (spell_on_player()); any other
 * spell at a player asks the harm guard, as a blow does.
 */
static LfServerHarm
cast_allowed(
	LfServerWorld          *self,
	Character              *c,
	Character              *victim,
	LfEffectBundleSettings *spell
){
	if (victim == c)
		return LF_SERVER_HARM_REFUSED;
	if (spell_is_friendly(self, c, victim, spell))
		return LF_SERVER_HARM_YIELD;
	return harm_allowed(self, c, victim, LF_WORLD_ACTION_CAST);
}

/*
 * player_fell:
 * A player killed by another player (a lethal PvP harm; @killer) or by a
 * spell still running on them (@killer NULL): death and its receipt as
 * player_died() without the gold a foe takes.
 */
static void
player_fell(
	LfServerWorld *self,
	Sim           *sim,
	Character     *victim,
	Character     *killer,
	const gchar   *cause
){
	g_autofree gchar *body = NULL;
	g_autofree gchar *what = NULL;
	g_autoptr(GVariant) receipt = NULL;
	const gchar *name;

	victim->dead = TRUE;
	victim->resting = FALSE;
	victim->health = 0;
	victim->deaths++;
	victim->respawn_at_us = now_us(self) +
	                        (gint64)lf_server_config_get_respawn_seconds(config(self)) * G_USEC_PER_SEC;
	name = killer != NULL ? lf_server_get_player_display_name(self->server, killer->account) : cause;
	what = clean_value(killer != NULL ? killer->account : cause);
	body = g_strdup_printf("account=%s;room=%s;slayer=%s;gold-lost=0;deaths=%u", victim->account,
	                       sim != NULL ? sim->key : "", what, victim->deaths);
	receipt = issue_receipt(self, victim, "death", body);
	send_event(self, victim->account, LF_WORLD_EVENT_DIED,
	           killer != NULL ? lf_server_get_player_entity_id(self->server, killer->account) : 0,
	           name, spirit_enabled(self) ? "spirit" : NULL, 0);
	send_receipt(self, victim, receipt);
	/* the gaps unit G5: the WoW style death the realm runs */
	if (spirit_enabled(self))
		spirit_died(self, victim, sim != NULL ? sim->key : NULL, name);
	send_character(self, victim);
	character_save(self, victim);
	g_signal_emit(self, signals[SIGNAL_PLAYER_DIED], 0, victim->account,
	              sim != NULL ? sim->key : "");
}

/*
 * harm_player:
 * @damage of a shot or spell on @victim as @harm allows: a yield keeps
 * the last point; a lethal harm may kill.  Tells both and the guard.
 */
static void
harm_player(
	LfServerWorld *self,
	Sim           *sim,
	Character     *attacker,
	Character     *victim,
	LfWorldAction  action,
	LfServerHarm   harm,
	guint          damage
){
	gboolean down;

	down = FALSE;
	if (damage >= victim->health) {
		down = TRUE;
		damage = harm == LF_SERVER_HARM_YIELD ? (victim->health > 0 ? victim->health - 1 : 0)
		                                      : victim->health;
	}
	victim->health -= damage;
	victim->dirty = TRUE;
	victim->resting = FALSE;
	travel_stop(self, victim, "attacked");
	if (damage > 0)
		send_event(self, victim->account, LF_WORLD_EVENT_HIT,
		           lf_server_get_player_entity_id(self->server, attacker->account),
		           lf_server_get_player_display_name(self->server, attacker->account),
		           action == LF_WORLD_ACTION_CAST ? "spell"
		           : (action == LF_WORLD_ACTION_SHOOT ? "arrow" : NULL), (gint)damage);
	/* the guard's owner hears it first and may take a lethal fall itself
	 * (M19 U19.2: lf_server_world_pvp_died(), no loss to another player,
	 * a match's respawn); else it is the world's death */
	g_signal_emit(self, signals[SIGNAL_PLAYER_HARMED], 0, attacker->account, victim->account,
	              (gint)action, damage, down);
	if (down && harm == LF_SERVER_HARM_LETHAL && victim->health == 0 && !victim->dead)
		player_fell(self, sim, victim, attacker, NULL);
}

/* --- missiles --- */

static void
missile_free(gpointer data)
{
	Missile *m;

	m = (Missile *)data;
	g_free(m->room);
	g_free(m->account);
	g_free(m->name);
	g_clear_pointer(&m->bundle, lf_effect_bundle_settings_unref);
	g_free(m);
}

/* a missile from @from to @aim, arriving after the flight at @speed */
static Missile *
missile_launch(
	LfServerWorld *self,
	Sim           *sim,
	const gdouble *from,
	const gdouble *aim,
	gdouble        speed
){
	Missile *m;

	m = g_new0(Missile, 1);
	m->room = g_strdup(sim->key);
	memcpy(m->from, from, sizeof(m->from));
	memcpy(m->aim, aim, sizeof(m->aim));
	m->left = lf_server_combat_distance(from, aim) / speed;
	g_ptr_array_add(self->missiles, m);
	return m;
}

/* where an entity of @sim stands now (a foe or a player of the room) */
static gboolean
target_position(
	LfServerWorld  *self,
	Sim            *sim,
	guint64         entity,
	Foe           **out_foe,
	Character     **out_player,
	gdouble        *out_pos
){
	const gchar *account;
	gpointer found;
	gint kind;

	*out_foe = NULL;
	*out_player = NULL;
	found = sim_find_entity(sim, entity, &kind);
	if (found != NULL && kind == 0) {
		*out_foe = (Foe *)found;
		memcpy(out_pos, (*out_foe)->pos, sizeof(gdouble) * 3);
		return (*out_foe)->alive;
	}
	account = lf_server_find_player_by_entity(self->server, entity);
	if (account == NULL || g_strcmp0(lf_server_get_player_room(self->server, account), sim->key) != 0)
		return FALSE;
	*out_player = character_get(self, account);
	return *out_player != NULL && !(*out_player)->dead &&
	       lf_server_get_player_position(self->server, account, out_pos);
}

/* a foe takes @damage from the character @c (kill credit, death) */
static void
foe_take_damage(
	LfServerWorld *self,
	Sim           *sim,
	Foe           *foe,
	Character     *c,
	guint          damage
){
	gpointer before;

	damage = MIN(damage, foe->health);
	foe->health -= damage;
	foe_sync_to_body(foe);
	if (c != NULL) {
		before = g_hash_table_lookup(foe->damagers, c->account);
		g_hash_table_replace(foe->damagers, g_strdup(c->account),
		                     GUINT_TO_POINTER(GPOINTER_TO_UINT(before) + damage));
		/* the foe turns on whoever hurts it when it fights nobody */
		if (foe->target == NULL)
			foe->target = g_strdup(c->account);
		/* M19 (U19.3): the raids tag a foe for everyone who hurt it, by
		 * blade, bow or spell (a handler may take a raid's foes out) */
		{
			guint32 id;

			id = foe->id;
			g_signal_emit(self, signals[SIGNAL_FOE_HURT], 0, sim->key, foe->id, c->account, damage,
			              foe->health);
			if (g_hash_table_lookup(sim->foes, GUINT_TO_POINTER(id)) != foe)
				return;
		}
	}
	if (foe->health == 0)
		foe_died(self, sim, foe, c, NULL);
	else
		publish_foe(self, sim, foe);
}

/* a player takes @damage from the foe @foe (death) */
static void
player_take_damage(
	LfServerWorld *self,
	Sim           *sim,
	Character     *victim,
	Foe           *foe,
	guint          damage,
	const gchar   *how
){
	/* the gaps unit: the damage hook on the server's bus first */
	damage = (guint)server_damage_full(self, (gint)MIN(damage, (guint)G_MAXINT),
	                                   g_strcmp0(how, "arrow") == 0 ? LF_DAMAGE_SOURCE_RANGED
	                                   : (how != NULL ? LF_DAMAGE_SOURCE_SPELL
	                                                  : LF_DAMAGE_SOURCE_MELEE),
	                                   lf_server_get_player_entity_id(self->server, victim->account),
	                                   "player", victim->account, foe->entity, NULL);
	damage = MIN(damage, victim->health);
	if (damage == 0)
		return;
	victim->health -= damage;
	victim->dirty = TRUE;
	victim->resting = FALSE;
	send_event(self, victim->account, LF_WORLD_EVENT_HIT, foe->entity, foe->name, how, (gint)damage);
	if (victim->health == 0)
		player_died(self, sim, victim, foe);
}

/*
 * deliver_spell:
 * A spell reaches @target's body: DFU's AssignBundle (absorption,
 * reflection, resistance, saving throws, the first magic round) in the
 * body's effect manager.  With @friendly (a friend's spell,
 * spell_is_friendly()) none of the saving throws, reflection or
 * resistance apply.  Returns the health it took; @out_landed tells
 * whether any effect landed.
 */
static gint
deliver_spell(
	LfEntity               *caster,
	LfEffectBundleSettings *spell,
	LfEntity               *target,
	gboolean                friendly,
	gboolean               *out_landed
){
	g_autoptr(LfEffectBundleSettings) welcome = NULL;
	g_autoptr(LfEffectBundle) bundle = NULL;
	LfLiveBundle *live;
	gint before;

	before = lf_entity_get_health(target);
	if (friendly) {
		/* the gaps unit: a friend's spell is welcome.  As the bots' heal
		 * (lf_actor_cast_heal()): delivered as the target's own
		 * caster-only bundle, which keeps the magnitude's saving throw
		 * (lf_effect_get_magnitude() rolls one for every other target)
		 * off it, and assigned without reflection, resistance or the
		 * saving throw against the whole effect; the on-cast chance
		 * stays the spell's */
		welcome = lf_effect_bundle_settings_copy(spell);
		welcome->target = LF_EFFECT_TARGET_CASTER;
		bundle = lf_effect_bundle_new(welcome, caster);
		live = lf_effect_manager_assign_bundle(lf_entity_get_effects(target), bundle,
		                                       LF_ASSIGN_FLAGS_BYPASS_SAVING_THROWS);
		if (out_landed != NULL)
			*out_landed = live != NULL;
		return MAX(before - lf_entity_get_health(target), 0);
	}
	bundle = lf_effect_bundle_new(spell, caster);
	live = lf_effect_manager_receive_spell(lf_entity_get_effects(target), bundle);
	if (out_landed != NULL)
		*out_landed = live != NULL;
	return MAX(before - lf_entity_get_health(target), 0);
}

/* a player's spell lands on a foe */
static void
spell_on_foe(
	LfServerWorld          *self,
	Sim                    *sim,
	Character              *c,
	LfEffectBundleSettings *spell,
	const gchar            *name,
	Foe                    *foe
){
	gboolean landed;
	gint taken;
	gint raw;

	if (!foe->alive)
		return;
	if (foe->body == NULL) {
		/* a foe of the plan's dice has no body to cast at: plain damage from
		 * the first damaging effect is all it knows */
		refuse(self, c->account, "the spell finds no hold on it");
		return;
	}
	foe_sync_to_body(foe);
	character_body(self, c);
	raw = deliver_spell(c->body, spell, foe->body, FALSE, &landed);
	taken = server_damage(self, raw, LF_DAMAGE_SOURCE_SPELL, foe->entity, "monster", c, NULL);
	send_event(self, c->account, LF_WORLD_EVENT_SPELL, foe->entity, name,
	           landed ? "landed" : "resisted", taken);
	/* the caster may have paid for a reflection */
	if (lf_entity_get_health(c->body) < (gint)c->health)
		player_take_damage(self, sim, c, foe, (guint)((gint)c->health - lf_entity_get_health(c->body)),
		                   "reflected");
	if (foe->target == NULL)
		foe->target = g_strdup(c->account);
	/* the body measured the spell; the foe takes it with the kill credit */
	if (taken > 0) {
		foe_take_damage(self, sim, foe, c, (guint)taken);
	} else if (raw > 0) {
		/* a damage handler cancelled the hit: the body's loss is undone */
		foe_sync_to_body(foe);
	} else {
		foe_sync_from_body(foe);
	}
}

/* a player's spell lands on another player (the harm guard allowed it) */
static void
spell_on_player(
	LfServerWorld          *self,
	Sim                    *sim,
	Character              *c,
	LfEffectBundleSettings *spell,
	const gchar            *name,
	Character              *victim,
	LfServerHarm            harm
){
	gboolean landed;
	gint taken;

	character_body(self, c);
	character_body(self, victim);
	taken = deliver_spell(c->body, spell, victim->body,
	                      spell_is_friendly(self, c, victim, spell), &landed);
	taken = server_damage(self, taken, LF_DAMAGE_SOURCE_SPELL,
	                      lf_server_get_player_entity_id(self->server, victim->account), "player", c,
	                      victim);
	send_event(self, c->account, LF_WORLD_EVENT_SPELL,
	           lf_server_get_player_entity_id(self->server, victim->account), name,
	           landed ? "landed" : "resisted", taken);
	/* a friend's heal (M17 integration): what the body gained is the
	 * victim's, up to its maximum */
	if (taken == 0 && lf_entity_get_health(victim->body) > (gint)victim->health) {
		victim->health = MIN((guint)lf_entity_get_health(victim->body), victim->max_health);
		victim->dirty = TRUE;
		send_event(self, victim->account, LF_WORLD_EVENT_HEALED, 0,
		           lf_server_get_player_display_name(self->server, c->account), NULL,
		           (gint)victim->health);
		send_character(self, victim);
	}
	/* the victim's health is the server's: the body only measured it */
	lf_entity_set_health(victim->body, (gint)victim->health);
	if (taken > 0)
		harm_player(self, sim, c, victim, LF_WORLD_ACTION_CAST, harm, (guint)taken);
}

/* an arrow of the character @c reaches its target */
static void
arrow_lands(
	LfServerWorld *self,
	Sim           *sim,
	Character     *c,
	Missile       *m
){
	LfAttackResult result;
	Character *victim;
	Foe *foe;
	gdouble at[3];
	LfItem *bow;

	if (c->dead || !target_position(self, sim, m->target, &foe, &victim, at) ||
	    lf_server_combat_distance(at, m->aim) > LF_SERVER_COMBAT_HIT_RADIUS ||
	    !room_sees(sim, m->from, at)) {
		self->stats.missile_misses++;
		send_event(self, c->account, LF_WORLD_EVENT_MISSED, m->target, NULL, "arrow", 0);
		return;
	}
	self->stats.missile_hits++;
	character_body(self, c);
	bow = character_weapon(c);
	if (foe != NULL) {
		if (foe->body == NULL) {
			/* the plan's dice: its armour is the miss chance */
			if ((gint)g_rand_int_range(self->rand, 0, 100) < (gint)foe->armor) {
				send_event(self, c->account, LF_WORLD_EVENT_MISSED, foe->entity, foe->name, "arrow", 0);
				return;
			}
			result.hit = TRUE;
			result.damage = (gint)player_damage(self, c);
		} else {
			foe_sync_to_body(foe);
			lf_formulas_calculate_attack(c->body, foe->body, lf_server_combat_item_is_bow(bow) ? bow : NULL,
			                             LF_SWING_DIRECTION_NONE, FALSE, 0.0f, self->random, &result);
		}
		if (result.hit && result.damage > 0)
			result.damage = server_damage(self, result.damage, LF_DAMAGE_SOURCE_RANGED, foe->entity,
			                              "monster", c, NULL);
		if (!result.hit || result.damage <= 0) {
			send_event(self, c->account, LF_WORLD_EVENT_MISSED, foe->entity, foe->name, "arrow", 0);
			if (foe->target == NULL)
				foe->target = g_strdup(c->account);
			return;
		}
		send_event(self, c->account, LF_WORLD_EVENT_DAMAGED, foe->entity, foe->name,
		           (guint)result.damage >= foe->health ? "dead" : "arrow", result.damage);
		foe_take_damage(self, sim, foe, c, (guint)result.damage);
		return;
	}
	{
		LfServerHarm harm;

		harm = harm_allowed(self, c, victim, LF_WORLD_ACTION_SHOOT);
		if (harm == LF_SERVER_HARM_REFUSED) {
			send_event(self, c->account, LF_WORLD_EVENT_MISSED, m->target, NULL, "arrow", 0);
			return;
		}
		character_body(self, victim);
		lf_formulas_calculate_attack(c->body, victim->body, lf_server_combat_item_is_bow(bow) ? bow : NULL,
		                             LF_SWING_DIRECTION_NONE, FALSE, 0.0f, self->random, &result);
		if (result.hit && result.damage > 0)
			result.damage = server_damage(self, result.damage, LF_DAMAGE_SOURCE_RANGED, m->target,
			                              "player", c, victim);
		if (!result.hit || result.damage <= 0) {
			send_event(self, c->account, LF_WORLD_EVENT_MISSED, m->target, victim->name, "arrow", 0);
			return;
		}
		send_event(self, c->account, LF_WORLD_EVENT_DAMAGED, m->target,
		           lf_server_get_player_display_name(self->server, victim->account), "arrow",
		           result.damage);
		harm_player(self, sim, c, victim, LF_WORLD_ACTION_SHOOT, harm, (guint)result.damage);
	}
}

/* every target an area spell of the character @c takes at @centre */
static void
spell_area(
	LfServerWorld          *self,
	Sim                    *sim,
	Character              *c,
	LfEffectBundleSettings *spell,
	const gchar            *name,
	const gdouble          *centre
){
	g_autoptr(GPtrArray) foes = NULL;
	g_autoptr(GPtrArray) players = NULL;
	GHashTableIter iter;
	gpointer value;
	guint i;

	/* collected first: a death changes nothing in the tables, but stay safe */
	foes = g_ptr_array_new();
	g_hash_table_iter_init(&iter, sim->foes);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Foe *foe;

		foe = (Foe *)value;
		if (foe->alive && lf_server_combat_distance(foe->pos, centre) <= LF_SERVER_COMBAT_AREA_RADIUS)
			g_ptr_array_add(foes, foe);
	}
	for (i = 0; i < foes->len; i++)
		spell_on_foe(self, sim, c, spell, name, (Foe *)g_ptr_array_index(foes, i));
	players = lf_server_list_room_players(self->server, sim->key);
	for (i = 0; i < players->len; i++) {
		Character *other;
		LfServerHarm harm;
		gdouble at[3];

		other = character_get(self, (const gchar *)g_ptr_array_index(players, i));
		if (other == NULL || other == c || other->dead ||
		    !lf_server_get_player_position(self->server, other->account, at) ||
		    lf_server_combat_distance(at, centre) > LF_SERVER_COMBAT_AREA_RADIUS)
			continue;
		/* the gaps unit: a member of the caster's group takes a spell
		 * that is not hostile as a friend's (cast_allowed()), never
		 * through the harm guard; anything else asks the guard */
		harm = cast_allowed(self, c, other, spell);
		if (harm != LF_SERVER_HARM_REFUSED)
			spell_on_player(self, sim, c, spell, name, other, harm);
	}
}

/* a player's spell missile arrives */
static void
spell_lands(
	LfServerWorld *self,
	Sim           *sim,
	Character     *c,
	Missile       *m
){
	Character *victim;
	Foe *foe;
	gdouble at[3];

	if (m->bundle->target == LF_EFFECT_TARGET_AREA_AT_RANGE) {
		spell_area(self, sim, c, m->bundle, m->name, m->aim);
		return;
	}
	if (!target_position(self, sim, m->target, &foe, &victim, at) ||
	    lf_server_combat_distance(at, m->aim) > LF_SERVER_COMBAT_HIT_RADIUS ||
	    !room_sees(sim, m->from, at)) {
		self->stats.missile_misses++;
		send_event(self, c->account, LF_WORLD_EVENT_SPELL, m->target, m->name, "missed", 0);
		return;
	}
	self->stats.missile_hits++;
	if (foe != NULL) {
		spell_on_foe(self, sim, c, m->bundle, m->name, foe);
		return;
	}
	{
		LfServerHarm harm;

		harm = cast_allowed(self, c, victim, m->bundle);
		if (harm == LF_SERVER_HARM_REFUSED)
			send_event(self, c->account, LF_WORLD_EVENT_SPELL, m->target, m->name, "missed", 0);
		else
			spell_on_player(self, sim, c, m->bundle, m->name, victim, harm);
	}
}

/*
 * foe_spell_area:
 * The gaps unit (U17.5 left a foe's area spell reaching only its
 * target): a foe's area spell takes every living player of the room
 * within LF_SERVER_COMBAT_AREA_RADIUS of @centre whom the centre sees
 * (around the foe itself, or where its missile burst), each through
 * their own saving throws.  Other foes are spared (the realm's foes do
 * not fight each other).
 */
static void
foe_spell_area(
	LfServerWorld          *self,
	Sim                    *sim,
	Foe                    *foe,
	LfEffectBundleSettings *spell,
	const gchar            *name,
	const gdouble          *centre
){
	g_autoptr(GPtrArray) players = NULL;
	gdouble from[3];
	guint i;

	memcpy(from, centre, sizeof(from));
	players = lf_server_list_room_players(self->server, sim->key);
	for (i = 0; i < players->len && foe->alive; i++) {
		Character *victim;
		gboolean landed;
		gdouble at[3];
		gint taken;

		victim = character_get(self, (const gchar *)g_ptr_array_index(players, i));
		if (victim == NULL || victim->dead ||
		    !lf_server_get_player_position(self->server, victim->account, at) ||
		    lf_server_combat_distance(at, from) > LF_SERVER_COMBAT_AREA_RADIUS ||
		    !room_sees(sim, from, at))
			continue;
		character_body(self, victim);
		foe_sync_to_body(foe);
		taken = deliver_spell(foe->body, spell, victim->body, FALSE, &landed);
		send_event(self, victim->account, LF_WORLD_EVENT_SPELL, foe->entity, foe->name, name, taken);
		/* a reflected spell may have hurt the caster */
		foe_sync_from_body(foe);
		if (foe->health == 0 && foe->alive)
			foe_died(self, sim, foe, victim, NULL);
		if (taken > 0)
			player_take_damage(self, sim, victim, foe, (guint)taken, "spell");
	}
}

/* a foe's arrow or spell reaches the player it was aimed at */
static void
foe_missile_lands(
	LfServerWorld *self,
	Sim           *sim,
	Foe           *foe,
	Missile       *m
){
	Character *victim;
	Foe *other;
	gdouble at[3];

	if (!foe->alive)
		return;
	if (m->spell && m->bundle != NULL && m->bundle->target == LF_EFFECT_TARGET_AREA_AT_RANGE) {
		/* the gaps unit: the burst takes everyone around where it landed,
		 * whether or not its target stayed there */
		self->stats.missile_hits++;
		foe_spell_area(self, sim, foe, m->bundle, m->name, m->aim);
		return;
	}
	if (!target_position(self, sim, m->target, &other, &victim, at) || victim == NULL)
		return;
	if (lf_server_combat_distance(at, m->aim) > LF_SERVER_COMBAT_HIT_RADIUS ||
	    !room_sees(sim, m->from, at)) {
		self->stats.missile_misses++;
		send_event(self, victim->account, LF_WORLD_EVENT_MISSED, foe->entity, foe->name,
		           m->spell ? "spell" : "arrow", 0);
		return;
	}
	self->stats.missile_hits++;
	character_body(self, victim);
	foe_sync_to_body(foe);
	if (m->spell) {
		gboolean landed;
		gint taken;

		taken = deliver_spell(foe->body, m->bundle, victim->body, FALSE, &landed);
		send_event(self, victim->account, LF_WORLD_EVENT_SPELL, foe->entity, foe->name, m->name,
		           taken);
		/* a reflected spell may have hurt the caster */
		foe_sync_from_body(foe);
		if (foe->health == 0 && foe->alive)
			foe_died(self, sim, foe, victim, NULL);
		if (taken > 0)
			player_take_damage(self, sim, victim, foe, (guint)taken, "spell");
		return;
	}
	{
		LfAttackResult result;

		lf_formulas_calculate_attack(foe->body, victim->body, foe->bow, LF_SWING_DIRECTION_NONE, FALSE,
		                             0.0f, self->random, &result);
		if (!result.hit || result.damage <= 0) {
			send_event(self, victim->account, LF_WORLD_EVENT_MISSED, foe->entity, foe->name, "arrow", 0);
			return;
		}
		player_take_damage(self, sim, victim, foe, (guint)result.damage, "arrow");
	}
}

/* flies every missile; the ones that arrive land */
static void
missiles_tick(
	LfServerWorld *self,
	gdouble        step
){
	g_autoptr(GPtrArray) arrived = NULL;
	guint i;

	arrived = g_ptr_array_new_with_free_func(missile_free);
	for (i = 0; i < self->missiles->len;) {
		Missile *m;

		m = (Missile *)g_ptr_array_index(self->missiles, i);
		m->left -= step;
		if (m->left <= 0.0) {
			g_ptr_array_add(arrived, g_ptr_array_steal_index(self->missiles, i));
			continue;
		}
		i++;
	}
	for (i = 0; i < arrived->len; i++) {
		Missile *m;
		Sim *sim;

		m = (Missile *)g_ptr_array_index(arrived, i);
		sim = (Sim *)g_hash_table_lookup(self->sims, m->room);
		if (sim == NULL)
			continue;
		if (m->account != NULL) {
			Character *c;

			c = character_get(self, m->account);
			if (c == NULL || !c->online)
				continue;
			if (m->spell)
				spell_lands(self, sim, c, m);
			else
				arrow_lands(self, sim, c, m);
		} else {
			Foe *foe;

			foe = (Foe *)g_hash_table_lookup(sim->foes, GUINT_TO_POINTER(m->foe));
			if (foe != NULL)
				foe_missile_lands(self, sim, foe, m);
		}
	}
}

/* --- the players' world actions --- */

/* the worn bow of @c and the index of an arrow stack it carries */
static gboolean
find_bow_and_arrows(
	LfServerWorld  *self,
	Character      *c,
	LfItem        **out_bow,
	guint          *out_arrows,
	guint          *out_count
){
	LfItem *weapon;
	guint i;

	character_body(self, c);
	weapon = character_weapon(c);
	*out_bow = lf_server_combat_item_is_bow(weapon) ? weapon : NULL;
	*out_count = 0;
	for (i = 0; i < c->items->len; i++) {
		g_autoptr(LfItem) item = NULL;
		Item *stored;

		stored = (Item *)g_ptr_array_index(c->items, i);
		item = lf_server_combat_item_from_state(self->templates, stored->state);
		if (lf_server_combat_item_is_arrow(item) && lf_item_get_stack_count(item) > 0) {
			*out_arrows = i;
			*out_count = (guint)lf_item_get_stack_count(item);
			return *out_bow != NULL;
		}
	}
	return FALSE;
}

/* spends one arrow of the stack @index; returns the arrows left in it */
static guint
spend_arrow(
	LfServerWorld *self,
	Character     *c,
	guint          index
){
	g_autoptr(LfItem) item = NULL;
	Item *stored;
	gint left;

	stored = (Item *)g_ptr_array_index(c->items, index);
	item = lf_server_combat_item_from_state(self->templates, stored->state);
	left = item != NULL ? lf_item_get_stack_count(item) - 1 : 0;
	if (left <= 0) {
		character_unwear(c, stored->id);
		g_ptr_array_remove_index(c->items, index);
	} else {
		lf_item_set_stack_count(item, left);
		g_bytes_unref(stored->state);
		stored->state = lf_server_combat_item_state(item);
	}
	c->dirty = TRUE;
	return (guint)MAX(left, 0);
}

/*
 * act_shoot:
 * DFU's bow on the server: a worn bow and an arrow of the realm
 * character's, a living target of the room (a player only where the harm
 * guard allows), within shoot-range and in sight, at most once per the
 * classic bow cooldown (by Speed).  One arrow is spent, the arrow flies
 * at DFU's speed and lands (arrow_lands()) when the flight is over:
 * whoever moved away from where it was aimed is missed.
 */
/*
 * fight_sim:
 * The sim of @c's room for a shot or spell at @target; a room that runs
 * nothing (an exterior, a match's hall) gets an empty one when @target is
 * another player's body, so the missiles of a fight between players fly
 * anywhere the harm guard allows it (M19 integration: U19.2's PvP).
 */
static Sim *
fight_sim(
	LfServerWorld *self,
	Character     *c,
	guint64        target,
	gdouble       *at
){
	const gchar *room;
	Sim *sim;

	sim = player_sim(self, c->account, at);
	if (sim != NULL || target == 0 || lf_server_find_player_by_entity(self->server, target) == NULL)
		return sim;
	room = lf_server_get_player_room(self->server, c->account);
	if (room == NULL || !lf_server_get_player_position(self->server, c->account, at))
		return NULL;
	return sim_ensure(self, room);
}

static void
act_shoot(
	LfServerWorld *self,
	Character     *c,
	guint64        target,
	gboolean       landed
){
	Character *victim;
	Foe *foe;
	Missile *m;
	LfItem *bow;
	gdouble at[3];
	gdouble there[3];
	gdouble from[3];
	gdouble aim[3];
	gint64 now;
	guint arrows;
	guint count;
	guint left;
	Sim *sim;

	sim = fight_sim(self, c, target, at);
	if (sim == NULL) {
		refuse(self, c->account, "nothing to shoot at here");
		return;
	}
	if (!target_position(self, sim, target, &foe, &victim, there)) {
		refuse(self, c->account, "no target to shoot there");
		return;
	}
	if (victim != NULL && (victim == c || harm_allowed(self, c, victim, LF_WORLD_ACTION_SHOOT) ==
	                                        LF_SERVER_HARM_REFUSED)) {
		refuse(self, c->account, "you cannot shoot at another player here");
		return;
	}
	if (self->templates == NULL) {
		refuse(self, c->account, "the realm cannot read bows");
		return;
	}
	if (!find_bow_and_arrows(self, c, &bow, &arrows, &count)) {
		refuse(self, c->account, bow == NULL ? "you hold no bow" : "you have no arrows");
		return;
	}
	if (lf_server_combat_distance(at, there) > lf_server_config_get_shoot_range(config(self))) {
		refuse(self, c->account, "out of range");
		return;
	}
	if (!room_sees(sim, at, there)) {
		refuse(self, c->account, "no clear shot");
		return;
	}
	now = now_us(self);
	if (now < c->shot_ready_us) {
		refuse(self, c->account, "too fast");
		return;
	}
	c->shot_ready_us = now + (gint64)(lf_formulas_bow_cooldown_time((gint)c->attributes[LF_ATTRIBUTE_SPEED]) *
	                                  G_USEC_PER_SEC);
	c->resting = FALSE;
	c->last_target = target;
	left = spend_arrow(self, c, arrows);
	character_tally(self, c, LF_SKILL_ARCHERY, 1);
	from[0] = at[0];
	from[1] = at[1];
	from[2] = at[2];
	aim[0] = there[0];
	aim[1] = there[1];
	aim[2] = there[2];
	m = missile_launch(self, sim, from, aim, LF_SERVER_COMBAT_ARROW_SPEED);
	m->account = g_strdup(c->account);
	m->target = target;
	/* the gaps unit: the game's own arrow already flew to the target and
	 * struck (LF_WORLD_ACTION_LANDED): the realm does not fly it a second
	 * time, it lands at the next tick (still checked against where the
	 * target stands, the range and the sight) */
	if (landed) {
		m->left = 0.0;
		self->stats.landed_shots++;
	}
	self->stats.player_shots++;
	send_event(self, c->account, LF_WORLD_EVENT_SHOT, target, NULL, "loosed", (gint)(count > 0 ? count - 1 : 0));
	if (victim != NULL)
		send_event(self, victim->account, LF_WORLD_EVENT_SHOT,
		           lf_server_get_player_entity_id(self->server, c->account),
		           lf_server_get_player_display_name(self->server, c->account), "incoming", 0);
	(void)left;
	send_character(self, c);
}

/* the name a spell goes by in events: its first effect's key */
static gchar *
spell_name(LfEffectBundleSettings *spell)
{
	const LfEffectEntry *entry;

	entry = lf_effect_bundle_settings_get_effect_count(spell) > 0
	        ? lf_effect_bundle_settings_get_effect(spell, 0) : NULL;
	return g_strdup(entry != NULL ? entry->key : "spell");
}

/*
 * act_cast:
 * The session's magic on the server: the spell (lf_world_spell_from_text())
 * priced with the classic cost from the realm character's skills
 * (lf_magic_total_costs()), refused while silenced or without the spell
 * points, then by its target: on the caster at once; by touch a living
 * target within melee-reach and in sight; at range a target within
 * spell-range and in sight (a missile at DFU's spell speed); an area
 * around the caster every foe (and every player the harm guard lets it
 * hurt) within 4 m; an area at range the same around where the missile
 * lands.  Each target's effect manager runs DFU's AssignBundle
 * (absorption, reflection, resistance, saving throws).
 */
static void
act_cast(
	LfServerWorld *self,
	Character     *c,
	guint64        target,
	const gchar   *text,
	gboolean       landed
){
	g_autoptr(LfEffectBundleSettings) spell = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *name = NULL;
	LfEffectRegistry *registry;
	LfEffectManager *manager;
	Character *victim;
	Foe *foe;
	gdouble at[3];
	gdouble there[3];
	gint64 now;
	gint cost;
	Sim *sim;

	memset(there, 0, sizeof(there));
	spell = lf_world_spell_from_text(text, &error);
	if (spell == NULL) {
		refuse(self, c->account, "no such spell");
		return;
	}
	sim = fight_sim(self, c, target, at);
	if (sim == NULL) {
		refuse(self, c->account, "nothing to cast at here");
		return;
	}
	character_body(self, c);
	manager = lf_entity_get_effects(c->body);
	if (lf_effect_manager_has_flag(manager, LF_ENTITY_EFFECT_FLAGS_SILENCED)) {
		refuse(self, c->account, "you are silenced");
		return;
	}
	registry = self->magic != NULL ? lf_magic_get_registry(self->magic)
	                               : lf_effect_manager_get_registry(manager);
	lf_magic_total_costs(registry, spell, c->body, NULL, &cost);
	if (cost > (gint)c->magicka) {
		refuse(self, c->account, "not enough spell points");
		return;
	}
	now = now_us(self);
	if (now < c->cast_ready_us) {
		refuse(self, c->account, "too fast");
		return;
	}

	/* --- the target --- */
	foe = NULL;
	victim = NULL;
	if (spell->target == LF_EFFECT_TARGET_TOUCH || spell->target == LF_EFFECT_TARGET_SINGLE_AT_RANGE ||
	    spell->target == LF_EFFECT_TARGET_AREA_AT_RANGE) {
		gdouble reach;

		if (!target_position(self, sim, target, &foe, &victim, there)) {
			refuse(self, c->account, "no target for the spell there");
			return;
		}
		if (victim != NULL && cast_allowed(self, c, victim, spell) == LF_SERVER_HARM_REFUSED) {
			refuse(self, c->account, "you cannot cast at another player here");
			return;
		}
		reach = spell->target == LF_EFFECT_TARGET_TOUCH ? lf_server_config_get_melee_reach(config(self))
		                                                : lf_server_config_get_spell_range(config(self));
		if (lf_server_combat_distance(at, there) > reach) {
			refuse(self, c->account, "out of range");
			return;
		}
		if (!room_sees(sim, at, there)) {
			refuse(self, c->account, "no clear line");
			return;
		}
	}

	/* --- paid: the classic cost in spell points --- */
	self->stats.player_casts++;
	c->magicka -= (guint)cost;
	c->cast_ready_us = now + (gint64)(lf_server_config_get_attack_interval(config(self)) * G_USEC_PER_SEC);
	c->resting = FALSE;
	c->dirty = TRUE;
	name = spell_name(spell);
	lf_entity_set_magicka(c->body, (gint)c->magicka);
	/* the gaps unit: each school the spell's effects belong to, once */
	{
		gboolean tallied[LF_WORLD_SKILLS];
		guint i;

		memset(tallied, 0, sizeof(tallied));
		for (i = 0; spell->effects != NULL && i < spell->effects->len; i++) {
			LfEffectEntry *entry;
			LfEffect *effect;
			gint school;

			entry = (LfEffectEntry *)g_ptr_array_index(spell->effects, i);
			effect = registry != NULL ? lf_effect_registry_get_template(registry, entry->key) : NULL;
			school = effect != NULL ? (gint)lf_effect_get_properties(effect)->magic_skill : -1;
			if (school >= 0 && school < LF_WORLD_SKILLS && !tallied[school]) {
				tallied[school] = TRUE;
				character_tally(self, c, (LfSkill)school, 1);
			}
		}
	}

	switch (spell->target) {
	case LF_EFFECT_TARGET_CASTER: {
		gboolean landed;
		gint taken;

		taken = deliver_spell(c->body, spell, c->body, FALSE, &landed);
		/* a spell on oneself may heal or hurt: the body measured it */
		c->health = (guint)CLAMP(lf_entity_get_health(c->body), 0, (gint)c->max_health);
		send_event(self, c->account, LF_WORLD_EVENT_SPELL, 0, name, landed ? "landed" : "resisted",
		           taken);
		send_character(self, c);
		break;
	}
	case LF_EFFECT_TARGET_TOUCH:
		c->last_target = target;
		if (foe != NULL)
			spell_on_foe(self, sim, c, spell, name, foe);
		else
			spell_on_player(self, sim, c, spell, name, victim, cast_allowed(self, c, victim, spell));
		break;
	case LF_EFFECT_TARGET_AREA_AROUND_CASTER:
		spell_area(self, sim, c, spell, name, at);
		break;
	case LF_EFFECT_TARGET_SINGLE_AT_RANGE:
	case LF_EFFECT_TARGET_AREA_AT_RANGE:
	default: {
		Missile *m;

		c->last_target = target;
		m = missile_launch(self, sim, at, there, LF_SERVER_COMBAT_SPELL_SPEED);
		/* the gaps unit: the game's own missile already reached it */
		if (landed) {
			m->left = 0.0;
			self->stats.landed_shots++;
		}
		m->spell = TRUE;
		m->account = g_strdup(c->account);
		m->target = target;
		m->bundle = lf_effect_bundle_settings_ref(spell);
		m->name = g_strdup(name);
		break;
	}
	}
}

/* --- foes: walking, sight, bows and spells --- */

static void
foe_clear_path(Foe *foe)
{
	g_clear_pointer(&foe->path, g_free);
	foe->path_n = 0;
	foe->path_i = 0;
}

/* opens the closed doors of the room within reach of @foe that its
 * current leg crosses (DFU: enemies that can open doors do on the way) */
static void
foe_open_doors(
	LfServerWorld *self,
	Sim           *sim,
	Foe           *foe
){
	g_autofree guint32 *tags = NULL;
	gfloat leg[6];
	guint n;
	guint i;

	if (!foe->opens_doors || foe->path == NULL || foe->path_i >= foe->path_n)
		return;
	point_above(foe->pos, 0.0, leg);
	memcpy(leg + 3, foe->path + foe->path_i * 3, sizeof(gfloat) * 3);
	tags = lrg_nav_level_find_doors_on_path(sim->level, leg, 6, &n);
	for (i = 0; i < n; i++) {
		Door *door;

		door = (Door *)g_hash_table_lookup(sim->doors, GUINT_TO_POINTER(tags[i]));
		if (door == NULL || door->open || door->locked ||
		    lf_server_combat_distance(foe->pos, door->pos) > LF_ENEMY_AI_OPEN_DOOR_DISTANCE + 1.0)
			continue;
		door->open = TRUE;
		sim_door_changed(sim, door);
		publish_door(self, sim, door);
		self->stats.doors_opened++;
	}
}

/* straight towards @goal by up to @move */
static void
walk_straight(
	Foe           *foe,
	const gdouble *goal,
	gdouble        move
){
	gdouble d;
	guint i;

	d = distance(foe->pos, goal);
	if (d < 1e-6)
		return;
	move = MIN(move, d);
	for (i = 0; i < 3; i++)
		foe->pos[i] += (goal[i] - foe->pos[i]) * move / d;
}

/* G1: an exterior's walker keeps to the ground of its plan */
static void
foe_to_ground(
	Sim *sim,
	Foe *foe
){
	gdouble ground;

	if (!foe->flies && sim_ground(sim, foe->pos[0], foe->pos[2], &ground))
		foe->pos[1] = ground;
}

/*
 * foe_walk_grid:
 * G1: one step of a foe over an exterior's walk grid: straight while the
 * line to the goal crosses only open cells, else along a path of the
 * grid's bounded A* (asked again as foe_walk() asks the mesh), round the
 * buildings and through the gates; on the plan's ground.
 */
static gboolean
foe_walk_grid(
	LfServerWorld *self,
	Sim           *sim,
	Foe           *foe,
	const gdouble *goal,
	gdouble        budget,
	gdouble        step
){
	if (lf_walk_grid_line_clear(sim->grid, foe->pos, goal)) {
		foe_clear_path(foe);
		walk_straight(foe, goal, budget);
		foe_to_ground(sim, foe);
		return TRUE;
	}
	foe->path_age += step;
	if (foe->path_failed && foe->path_age < LF_SERVER_COMBAT_REPATH * 2.0)
		return FALSE;
	if (foe->path == NULL || foe->path_i >= foe->path_n ||
	    (foe->path_age >= LF_SERVER_COMBAT_REPATH && distance(goal, foe->path_goal) > 1.0)) {
		guint n;

		foe_clear_path(foe);
		foe->path_age = 0.0;
		memcpy(foe->path_goal, goal, sizeof(foe->path_goal));
		foe->path = lf_walk_grid_find_path(sim->grid, foe->pos, goal, LF_WALK_GRID_MAX_EXPANDED, &n, NULL);
		self->stats.paths++;
		if (foe->path == NULL) {
			self->stats.paths_failed++;
			foe->path_failed = TRUE;
			return FALSE;
		}
		foe->path_failed = FALSE;
		foe->path_n = n;
		foe->path_i = 1;
	}
	while (budget > 1e-6 && foe->path_i < foe->path_n) {
		gdouble waypoint[3];
		gdouble leg;

		waypoint[0] = foe->path[foe->path_i * 3];
		waypoint[1] = foe->pos[1];
		waypoint[2] = foe->path[foe->path_i * 3 + 2];
		leg = hypot(waypoint[0] - foe->pos[0], waypoint[2] - foe->pos[2]);
		foe->yaw = atan2(waypoint[0] - foe->pos[0], waypoint[2] - foe->pos[2]) * 180.0 / G_PI;
		if (leg <= budget) {
			foe->pos[0] = waypoint[0];
			foe->pos[2] = waypoint[2];
			budget -= leg;
			foe->path_i++;
		} else {
			walk_straight(foe, waypoint, budget);
			budget = 0.0;
		}
		foe_to_ground(sim, foe);
	}
	return TRUE;
}

/*
 * foe_walk:
 * One step of a foe towards @goal, stopping @short_of it: straight when
 * the room has no walk mesh yet or the straight walk stays on it through
 * open doors; else along a path (asked again every
 * LF_SERVER_COMBAT_REPATH seconds when the goal moved), opening the
 * doors on its way when the foe can, round locked ones.  A flying foe
 * (the gaps unit) flies straight, over pits and off ledges, while the
 * line between its middle and the goal's is clear; out of that line it
 * walks the mesh like the others.  Returns whether it moved.
 */
static gboolean
foe_walk(
	LfServerWorld *self,
	Sim           *sim,
	Foe           *foe,
	const gdouble *goal,
	gdouble        short_of,
	gdouble        step
){
	static const gfloat extents[3] = { 1.0f, 1.5f, 1.0f };
	static const gfloat snap[3] = { 1.0f, 2.5f, 1.0f };
	gdouble budget;
	gdouble d;
	gfloat from[3];
	gfloat to[3];

	d = distance(foe->pos, goal);
	if (d <= short_of)
		return FALSE;
	budget = MIN(foe->speed * step, d - short_of);
	foe->yaw = atan2(goal[0] - foe->pos[0], goal[2] - foe->pos[2]) * 180.0 / G_PI;
	if (sim->level == NULL || !lrg_nav_level_is_baked(sim->level)) {
		/* G1: an exterior walks its grid (a flier flies straight over it) */
		if (sim->grid != NULL && !foe->flies)
			return foe_walk_grid(self, sim, foe, goal, budget, step);
		walk_straight(foe, goal, budget);
		foe_to_ground(sim, foe);
		return TRUE;
	}
	point_above(foe->pos, 0.0, from);
	point_above(goal, 0.0, to);
	if (lrg_nav_level_can_walk(sim->level, from, to, extents, NULL) &&
	    (!foe->aquatic || lrg_nav_level_in_water(sim->level, to, NULL))) {
		foe_clear_path(foe);
		/* the gaps unit (G2): water is swum slower */
		if (lrg_nav_level_in_water(sim->level, from, NULL)) {
			budget *= LF_SERVER_COMBAT_SWIM_FACTOR;
			self->stats.swims++;
		}
		walk_straight(foe, goal, budget);
		return TRUE;
	}
	if (foe->flies) {
		gfloat a[3];
		gfloat b[3];

		point_above(foe->pos, FOE_FLY_MIDDLE, a);
		point_above(goal, FOE_FLY_MIDDLE, b);
		if (lrg_nav_level_has_line_of_sight(sim->level, a, b, NULL)) {
			foe_clear_path(foe);
			walk_straight(foe, goal, budget);
			self->stats.flights++;
			return TRUE;
		}
	}

	/* --- a path: asked again when old and the goal moved, or used up;
	 * after a failed ask (no way there) it waits before asking again --- */
	foe->path_age += step;
	if (foe->path_failed && foe->path_age < LF_SERVER_COMBAT_REPATH * 2.0)
		return FALSE;
	if (foe->path == NULL || foe->path_i >= foe->path_n ||
	    (foe->path_age >= LF_SERVER_COMBAT_REPATH && distance(goal, foe->path_goal) > 1.0)) {
		g_autoptr(GError) error = NULL;
		guint n;

		foe_clear_path(foe);
		foe->path_age = 0.0;
		memcpy(foe->path_goal, goal, sizeof(foe->path_goal));
		/* the gaps unit (G2): walkers climb ladders and swim; an aquatic
		 * foe swims and climbs nothing */
		foe->path = lrg_nav_level_find_path_full(sim->level, from, to, snap,
		                                         foe->opens_doors ? LRG_NAV_DOOR_STATE_CLOSED
		                                                          : LRG_NAV_DOOR_STATE_OPEN,
		                                         !foe->aquatic, TRUE, 4096, &n, &error);
		self->stats.paths++;
		if (foe->path == NULL) {
			self->stats.paths_failed++;
			/* no way there (a locked door, another level): it waits */
			foe->path_failed = TRUE;
			return FALSE;
		}
		foe->path_failed = FALSE;
		foe->path_n = n / 3;
		foe->path_i = 1;   /* the first point is where it stands */
	}

	/* --- along the path --- */
	while (budget > 1e-6 && foe->path_i < foe->path_n) {
		gdouble waypoint[3];
		gdouble leg;

		foe_open_doors(self, sim, foe);
		waypoint[0] = foe->path[foe->path_i * 3];
		waypoint[1] = foe->path[foe->path_i * 3 + 1];
		waypoint[2] = foe->path[foe->path_i * 3 + 2];
		/* a closed door it cannot open still bars the way */
		if (foe->opens_doors == FALSE) {
			gfloat w[3];
			gfloat leg_from[3];

			point_above(foe->pos, 0.0, from);
			point_above(waypoint, 0.0, w);
			/* G2: a ladder's leg is climbed, never walked */
			if (foe->path_i > 0)
				memcpy(leg_from, foe->path + (foe->path_i - 1) * 3, sizeof(leg_from));
			else
				memcpy(leg_from, from, sizeof(leg_from));
			if (!lrg_nav_level_is_ladder_leg(sim->level, leg_from, w) &&
			    !lrg_nav_level_can_walk(sim->level, from, w, extents, NULL) &&
			    distance(foe->pos, waypoint) > 0.5) {
				foe_clear_path(foe);
				return FALSE;
			}
		}
		/* the gaps unit (G2): an aquatic foe stops at the water's edge */
		if (foe->aquatic) {
			gfloat w[3];

			point_above(waypoint, 0.0, w);
			if (!lrg_nav_level_in_water(sim->level, w, NULL)) {
				foe_clear_path(foe);
				return FALSE;
			}
		}
		leg = distance(foe->pos, waypoint);
		if (fabs(waypoint[0] - foe->pos[0]) > 1e-6 || fabs(waypoint[2] - foe->pos[2]) > 1e-6)
			foe->yaw = atan2(waypoint[0] - foe->pos[0], waypoint[2] - foe->pos[2]) * 180.0 / G_PI;
		/* the gaps unit (G2): ladders are climbed and water swum slower;
		 * the budget is walking distance, the leg costs more of it */
		{
			gfloat a[3];
			gfloat b[3];
			gdouble factor;

			point_above(foe->pos, 0.0, a);
			point_above(waypoint, 0.0, b);
			if (foe->path_i > 0) {
				/* a ladder leg runs from the previous path point */
				a[0] = foe->path[(foe->path_i - 1) * 3];
				a[1] = foe->path[(foe->path_i - 1) * 3 + 1];
				a[2] = foe->path[(foe->path_i - 1) * 3 + 2];
			}
			factor = lf_server_combat_leg_factor(sim->level, a, b);
			if (factor < 1.0) {
				if (lrg_nav_level_is_ladder_leg(sim->level, a, b))
					self->stats.climbs++;
				else
					self->stats.swims++;
			}
			if (leg <= budget * factor) {
				memcpy(foe->pos, waypoint, sizeof(foe->pos));
				budget -= leg / factor;
				foe->path_i++;
			} else {
				walk_straight(foe, waypoint, budget * factor);
				budget = 0.0;
			}
		}
	}
	return TRUE;
}

/* the foe casts @spell at @victim (classic: no cost check, the magicka spent) */
static void
foe_cast(
	LfServerWorld          *self,
	Sim                    *sim,
	Foe                    *foe,
	Character              *victim,
	LfEffectBundleSettings *spell,
	const gdouble          *there
){
	LfEffectManager *manager;
	g_autofree gchar *name = NULL;
	gint cost;

	manager = lf_entity_get_effects(foe->body);
	if (lf_effect_manager_has_flag(manager, LF_ENTITY_EFFECT_FLAGS_SILENCED))
		return;
	lf_magic_total_costs(lf_effect_manager_get_registry(manager), spell, foe->body, NULL, &cost);
	lf_entity_set_magicka(foe->body, MAX(lf_entity_get_magicka(foe->body) - cost, 0));
	self->stats.foe_casts++;
	name = g_strdup(spell->name != NULL && spell->name[0] != '\0' ? spell->name : "spell");
	switch (spell->target) {
	case LF_EFFECT_TARGET_CASTER:
		(void)deliver_spell(foe->body, spell, foe->body, FALSE, NULL);
		foe_sync_from_body(foe);
		break;
	case LF_EFFECT_TARGET_AREA_AROUND_CASTER:
		/* the gaps unit: every player around the foe, not only its target */
		foe_spell_area(self, sim, foe, spell, name, foe->pos);
		break;
	case LF_EFFECT_TARGET_TOUCH: {
		gboolean landed;
		gint taken;

		character_body(self, victim);
		taken = deliver_spell(foe->body, spell, victim->body, FALSE, &landed);
		send_event(self, victim->account, LF_WORLD_EVENT_SPELL, foe->entity, foe->name, name, taken);
		foe_sync_from_body(foe);
		if (taken > 0)
			player_take_damage(self, sim, victim, foe, (guint)taken, "spell");
		break;
	}
	case LF_EFFECT_TARGET_SINGLE_AT_RANGE:
	case LF_EFFECT_TARGET_AREA_AT_RANGE:
	default: {
		Missile *m;
		gdouble aim[3];

		memcpy(aim, there, sizeof(aim));
		m = missile_launch(self, sim, foe->pos, aim, LF_SERVER_COMBAT_SPELL_SPEED);
		m->spell = TRUE;
		m->foe = foe->id;
		m->target = lf_server_get_player_entity_id(self->server, victim->account);
		m->bundle = lf_effect_bundle_settings_ref(spell);
		m->name = g_strdup(name);
		break;
	}
	}
}

/*
 * foe_ranged:
 * DFU DoRangedAttack on the server's classic tick: between the ranged
 * distances with the target in sight, an archer looses an arrow one time
 * in 32 and a caster casts a ranged spell (lf_enemy_spells_choose()) one
 * time in 40.  Returns TRUE when the foe took its turn at range.
 */
static gboolean
foe_ranged(
	LfServerWorld *self,
	Sim           *sim,
	Foe           *foe,
	Character     *victim,
	const gdouble *there,
	gdouble        d
){
	if (foe->body == NULL || !lf_server_config_get_foe_ranged(config(self)) ||
	    (!foe->ranged && !foe->caster) || d <= LF_ENEMY_AI_MIN_RANGED_DISTANCE ||
	    d >= LF_ENEMY_AI_MAX_RANGED_DISTANCE || !foe->seen)
		return FALSE;
	if (foe->ranged && foe->bow != NULL) {
		if (lf_random_range(self->random, 0, 32) == 0) {
			Missile *m;
			gdouble aim[3];

			memcpy(aim, there, sizeof(aim));
			m = missile_launch(self, sim, foe->pos, aim, LF_SERVER_COMBAT_ARROW_SPEED);
			m->foe = foe->id;
			self->stats.foe_shots++;
			m->target = lf_server_get_player_entity_id(self->server, victim->account);
			send_event(self, victim->account, LF_WORLD_EVENT_SHOT, foe->entity, foe->name, "incoming", 0);
		}
		return TRUE;
	}
	if (foe->caster) {
		LfEffectBundleSettings *spell;

		character_body(self, victim);
		spell = lf_enemy_spells_choose(LF_ENEMY(foe->body), victim->body, (gfloat)d, self->random);
		if (spell == NULL)
			return FALSE;
		if (lf_random_range(self->random, 0, 40) == 0)
			foe_cast(self, sim, foe, victim, spell, there);
		return TRUE;
	}
	return FALSE;
}

/* a foe's blow in reach: a touch spell when it has one, else the classic melee */
static void
foe_melee(
	LfServerWorld *self,
	Sim           *sim,
	Foe           *foe,
	Character     *victim,
	const gdouble *there,
	gdouble        d
){
	LfAttackResult result;

	if (foe->body == NULL) {
		/* the plan's dice: a flat chance and the plan's damage range */
		if ((gint)g_rand_int_range(self->rand, 0, 100) < FOE_HIT_CHANCE) {
			guint damage;

			damage = foe->damage_min +
			         (guint)g_rand_int_range(self->rand, 0, (gint)(foe->damage_max - foe->damage_min) + 1);
			player_take_damage(self, sim, victim, foe, MAX(damage, 1u), NULL);
		}
		return;
	}
	if (foe->caster && lf_server_config_get_foe_ranged(config(self))) {
		LfEffectBundleSettings *spell;

		character_body(self, victim);
		spell = lf_enemy_spells_choose(LF_ENEMY(foe->body), victim->body, (gfloat)d, self->random);
		if (spell != NULL && spell->target != LF_EFFECT_TARGET_SINGLE_AT_RANGE &&
		    spell->target != LF_EFFECT_TARGET_AREA_AT_RANGE) {
			foe_cast(self, sim, foe, victim, spell, there);
			return;
		}
	}
	character_body(self, victim);
	foe_sync_to_body(foe);
	{
		LfMobileEnemy local;

		/* the plan's damage range is the room's (the session source reads
		 * the mobile's first attack into it; a hand-made room may differ):
		 * DFU's rolls with the monster's first attack from the plan */
		local = *lf_enemy_get_definition(LF_ENEMY(foe->body));
		if (lf_entity_get_kind(foe->body) == LF_ENTITY_KIND_MONSTER) {
			local.min_damage = (gint)foe->damage_min;
			local.max_damage = (gint)foe->damage_max;
		}
		lf_formulas_calculate_attack_full(foe->body, &local, victim->body, NULL, -1, -1,
		                                  LF_SWING_DIRECTION_NONE, FALSE, self->random, &result);
	}
	if (result.hit && result.damage > 0)
		player_take_damage(self, sim, victim, foe, (guint)result.damage, NULL);
}

/* the magic round of every body with live bundles (DFU: one per game
 * minute), and the bodies' per-tick update; health follows */
static void
magic_tick(
	LfServerWorld *self,
	gdouble        step
){
	GHashTableIter iter;
	gpointer value;
	gboolean round;
	gdouble scale;

	scale = lf_server_config_get_world_time_scale(config(self));
	self->magic_round -= step;
	round = self->magic_round <= 0.0;
	if (round)
		self->magic_round = scale > 0.0 ? 60.0 / scale : 60.0;

	g_hash_table_iter_init(&iter, self->sims);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Sim *sim;
		GHashTableIter foes;
		gpointer f;

		sim = (Sim *)value;
		g_hash_table_iter_init(&foes, sim->foes);
		while (g_hash_table_iter_next(&foes, NULL, &f)) {
			Foe *foe;
			LfEffectManager *manager;

			foe = (Foe *)f;
			if (foe->body == NULL || !foe->alive)
				continue;
			manager = lf_entity_get_effects(foe->body);
			if (lf_effect_manager_get_bundle_count(manager) == 0)
				continue;
			foe_sync_to_body(foe);
			if (round)
				lf_effect_manager_magic_round(manager);
			lf_effect_manager_update(manager, step);
			foe_sync_from_body(foe);
			if (foe->health == 0) {
				const gchar *last;

				/* the last one who hurt it gets the kill */
				last = foe->target;
				foe_died(self, sim, foe, character_get(self, last), NULL);
			}
		}
	}
	g_hash_table_iter_init(&iter, self->characters);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Character *c;
		LfEffectManager *manager;
		guint before;

		c = (Character *)value;
		if (!c->online || c->dead || c->body == NULL)
			continue;
		manager = lf_entity_get_effects(c->body);
		if (lf_effect_manager_get_bundle_count(manager) == 0)
			continue;
		before = c->health;
		character_body(self, c);
		if (round)
			lf_effect_manager_magic_round(manager);
		lf_effect_manager_update(manager, step);
		c->health = (guint)CLAMP(lf_entity_get_health(c->body), 0, (gint)c->max_health);
		if (c->health != before) {
			c->dirty = TRUE;
			if (c->health == 0) {
				gdouble at[3];

				/* a spell still running on the player killed them */
				player_fell(self, player_sim(self, c->account, at), c, NULL, "a lingering spell");
				continue;
			}
			send_character(self, c);
		}
	}
}

/*
 * melee_foe_classic:
 * A player's blow on a foe with a classic body: FormulaHelper's
 * CalculateAttackDamage with the realm character's held weapon (fists
 * without one), its skills and attributes against the foe's armour.
 * FALSE for a foe of the plan's dice (the caller rolls those).
 */
static gboolean
melee_foe_classic(
	LfServerWorld *self,
	Sim           *sim,
	Character     *c,
	gpointer       data
){
	LfAttackResult result;
	Foe *foe;

	foe = (Foe *)data;
	if (foe->body == NULL)
		return FALSE;
	character_body(self, c);
	foe_sync_to_body(foe);
	lf_formulas_calculate_attack(c->body, foe->body, character_weapon(c), LF_SWING_DIRECTION_NONE,
	                             FALSE, 0.0f, self->random, &result);
	character_tally_blow(self, c);
	if (result.hit && result.damage > 0)
		result.damage = server_damage(self, result.damage, character_weapon(c) != NULL
		                              ? LF_DAMAGE_SOURCE_MELEE : LF_DAMAGE_SOURCE_HAND_TO_HAND,
		                              foe->entity, "monster", c, NULL);
	if (!result.hit || result.damage <= 0) {
		send_event(self, c->account, LF_WORLD_EVENT_MISSED, foe->entity, foe->name,
		           result.ineffective ? "ineffective" : NULL, 0);
		return TRUE;
	}
	send_event(self, c->account, LF_WORLD_EVENT_DAMAGED, foe->entity, foe->name,
	           (guint)result.damage >= foe->health ? "dead" : NULL,
	           (gint)MIN((guint)result.damage, foe->health));
	foe_take_damage(self, sim, foe, c, (guint)result.damage);
	return TRUE;
}

/*
 * melee_player:
 * A blow at another player's body: refused unless the harm guard allows
 * it (the realm has no PvP of its own), else the classic melee within
 * melee-reach and attack-interval.
 */
static void
melee_player(
	LfServerWorld *self,
	Character     *c,
	const gchar   *account,
	const gdouble *at
){
	LfAttackResult result;
	LfServerHarm harm;
	Character *victim;
	gdouble there[3];
	gint64 now;
	Sim *sim;

	victim = character_get(self, account);
	sim = player_sim(self, c->account, there);
	if (victim == NULL || victim == c || victim->dead || sim == NULL ||
	    g_strcmp0(lf_server_get_player_room(self->server, account), sim->key) != 0 ||
	    !lf_server_get_player_position(self->server, account, there)) {
		refuse(self, c->account, "nobody to hit there");
		return;
	}
	harm = harm_allowed(self, c, victim, LF_WORLD_ACTION_ATTACK);
	if (harm == LF_SERVER_HARM_REFUSED) {
		refuse(self, c->account, "you cannot attack another player here");
		return;
	}
	if (distance(at, there) > lf_server_config_get_melee_reach(config(self))) {
		refuse(self, c->account, "too far to hit");
		return;
	}
	now = now_us(self);
	if (c->last_blow_us != 0 &&
	    now - c->last_blow_us < (gint64)(lf_server_config_get_attack_interval(config(self)) *
	                                    G_USEC_PER_SEC)) {
		refuse(self, c->account, "too fast");
		return;
	}
	c->last_blow_us = now;
	character_body(self, c);
	character_body(self, victim);
	lf_formulas_calculate_attack(c->body, victim->body, character_weapon(c), LF_SWING_DIRECTION_NONE,
	                             FALSE, 0.0f, self->random, &result);
	character_tally_blow(self, c);
	if (result.hit && result.damage > 0)
		result.damage = server_damage(self, result.damage, character_weapon(c) != NULL
		                              ? LF_DAMAGE_SOURCE_MELEE : LF_DAMAGE_SOURCE_HAND_TO_HAND,
		                              lf_server_get_player_entity_id(self->server, account), "player",
		                              c, victim);
	if (!result.hit || result.damage <= 0) {
		send_event(self, c->account, LF_WORLD_EVENT_MISSED,
		           lf_server_get_player_entity_id(self->server, account), victim->name, NULL, 0);
		return;
	}
	send_event(self, c->account, LF_WORLD_EVENT_DAMAGED,
	           lf_server_get_player_entity_id(self->server, account),
	           lf_server_get_player_display_name(self->server, account), NULL, result.damage);
	harm_player(self, sim, c, victim, LF_WORLD_ACTION_ATTACK, harm, (guint)result.damage);
}

/*
 * foe_tactics:
 * The gaps unit (U17.5 left the server's foes without M12's enhanced
 * combat AI): with foe-tactics on, Daggerfall Unity's enhanced EnemyMotor
 * moves on the server, as the game's LfEnemyAi makes them offline
 * (enhancements.enhanced-combat-ai).  EvaluateMoveInForAttack: every one
 * to three seconds the foe sizes its target up (a d10 shifted by half
 * the level difference, -4 .. 4); at 4 or less it keeps away for a while
 * at 2.25 reaches and more, walking back from its target.
 * StrafeDecision: every one to two seconds, one time in four, it
 * sidesteps round its target for that long (left or right), keeping its
 * distance; it still strikes when in reach.  Returns TRUE when a move was
 * made (and @out_moved tells whether it walked).
 */
static gboolean
foe_tactics(
	LfServerWorld *self,
	Sim           *sim,
	Foe           *foe,
	Character     *victim,
	const gdouble *target_at,
	gdouble        d,
	gdouble        step,
	gboolean      *out_moved
){
	gdouble away[3];
	gdouble goal[3];
	gdouble flat;

	*out_moved = FALSE;
	if (!lf_server_config_get_foe_tactics(config(self)) || !foe->seen)
		return FALSE;

	/* --- sizing the target up (EvaluateMoveInForAttack) --- */
	foe->move_in_timer -= step;
	if (foe->move_in_timer <= 0.0) {
		gint level_mod;
		gint roll;

		foe->move_in_timer = (gdouble)lf_random_range(self->random, 1, 3);
		level_mod = CLAMP(((gint)foe->level - (gint)victim->level) / 2, -4, 4);
		roll = lf_random_range(self->random, level_mod, 10 + level_mod);
		foe->move_in = roll > 4;
		if (!foe->move_in) {
			foe->retreat_mult = 2.25 + 2.25 * 0.25 * (gdouble)(2 - roll);
			foe->strafe_left = lf_random_range(self->random, 0, 2) == 0;
		}
	}
	/* --- the strafe decision (StrafeDecision) --- */
	foe->strafe_timer -= step;
	if (foe->strafe_timer <= 0.0) {
		foe->do_strafe = lf_random_range(self->random, 0, 4) == 0;
		foe->strafe_timer = 1.0 + lf_random_float_range(self->random, 0.0f, 1.0f);
		if (foe->do_strafe)
			foe->strafe_left = lf_random_range(self->random, 0, 2) == 0;
	}

	away[0] = foe->pos[0] - target_at[0];
	away[1] = 0.0;
	away[2] = foe->pos[2] - target_at[2];
	flat = sqrt(away[0] * away[0] + away[2] * away[2]);
	if (flat < 1e-3) {
		away[0] = sin(foe->yaw * G_PI / 180.0);
		away[2] = cos(foe->yaw * G_PI / 180.0);
		flat = 1.0;
	}
	away[0] /= flat;
	away[2] /= flat;

	/* --- keeping away --- */
	if (!foe->move_in && d < FOE_REACH * foe->retreat_mult) {
		if (!foe->retreating)
			self->stats.retreats++;
		foe->retreating = TRUE;
		goal[0] = target_at[0] + away[0] * FOE_REACH * foe->retreat_mult;
		goal[1] = foe->pos[1];
		goal[2] = target_at[2] + away[2] * FOE_REACH * foe->retreat_mult;
		*out_moved = foe_walk(self, sim, foe, goal, 0.1, step);
		foe->yaw = atan2(target_at[0] - foe->pos[0], target_at[2] - foe->pos[2]) * 180.0 / G_PI;
		return TRUE;
	}
	foe->retreating = FALSE;

	/* --- sidestepping round the target, keeping the distance --- */
	if (foe->do_strafe && d >= FOE_REACH * 0.8) {
		gdouble angle;
		gdouble keep;

		angle = atan2(away[0], away[2]) + (foe->strafe_left ? 0.6 : -0.6);
		keep = MAX(flat, FOE_REACH * 0.9);
		goal[0] = target_at[0] + sin(angle) * keep;
		goal[1] = foe->pos[1];
		goal[2] = target_at[2] + cos(angle) * keep;
		*out_moved = foe_walk(self, sim, foe, goal, 0.05, step);
		if (*out_moved)
			self->stats.strafes++;
		else
			foe->do_strafe = FALSE;  /* a wall: give it up */
		foe->yaw = atan2(target_at[0] - foe->pos[0], target_at[2] - foe->pos[2]) * 180.0 / G_PI;
		return *out_moved;
	}
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* The gaps unit G5: revenants on the realm                           */

/*
 * M12's revenants online: the game's feud ledger asks the realm to stand
 * its due revenant in the realm-run room the player is in (world-action
 * revenant, "ID|NAME|MOBILE|LEVEL|RANK|AFFIXES|GRADE").  The realm checks
 * and bounds the record (a known mobile, a level no higher than the
 * character's plus twice its grade, a rank and powers of M11, a grade of
 * 1 .. 5), stands it at the room's start as a foe of that player's alone
 * (it fights nobody else, the town watch leaves it be), every player of
 * the room seeing it with its name and rank, and tells its game: "stands"
 * (the foe's entity), "slain" when it falls (whoever's blow), "gone" when
 * its player left the room, died or logged out (it leaves the world and
 * bides again).
 */

#define REVENANT_ID_BASE (0x7fd00000u)
#define REVENANT_MAX_GRADE (5)

static void
act_revenant(
	LfServerWorld *self,
	Character     *c,
	const gchar   *text
){
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) f = NULL;
	GVariantBuilder foes;
	GVariantDict d;
	GHashTableIter iter;
	gpointer value;
	gdouble at[3];
	gdouble health_mult;
	gdouble damage_mult;
	guint64 id;
	guint64 mobile;
	guint64 level;
	guint64 rank;
	guint64 affixes;
	guint64 grade;
	guint32 foe_id;
	Foe *foe;
	Sim *sim;

	sim = player_sim(self, c->account, at);
	if (sim == NULL || c->dead) {
		refuse(self, c->account, "no revenant can stand here");
		return;
	}
	f = g_strsplit(text != NULL ? text : "", "|", -1);
	if (g_strv_length(f) != 7 || !g_ascii_string_to_unsigned(f[0], 10, 1, G_MAXUINT32, &id, NULL) ||
	    f[1][0] == '\0' || strlen(f[1]) > 64 || !g_utf8_validate(f[1], -1, NULL) ||
	    !g_ascii_string_to_unsigned(f[2], 10, 0, 0xfffe, &mobile, NULL) ||
	    !g_ascii_string_to_unsigned(f[3], 10, 1, 100, &level, NULL) ||
	    !g_ascii_string_to_unsigned(f[4], 10, 0, LF_FOE_RANK_CHAMPION, &rank, NULL) ||
	    !g_ascii_string_to_unsigned(f[5], 10, 0, LF_FOE_AFFIX_MASK_ALL, &affixes, NULL) ||
	    !g_ascii_string_to_unsigned(f[6], 10, 1, REVENANT_MAX_GRADE, &grade, NULL) ||
	    enemies(self) == NULL || lf_enemy_catalog_lookup(enemies(self), (gint)mobile) == NULL ||
	    (gint)mobile == LF_CRIME_CITY_WATCH_MOBILE) {
		refuse(self, c->account, "that is no revenant");
		return;
	}
	g_hash_table_iter_init(&iter, sim->foes);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		if (((Foe *)value)->alive && ((Foe *)value)->revenant != 0 &&
		    g_strcmp0(((Foe *)value)->pursues, c->account) == 0) {
			refuse(self, c->account, "your revenant stands already");
			return;
		}
	/* no stronger than the character can have met */
	level = MIN(level, (guint64)c->level + 2u * grade);
	health_mult = (rank == LF_FOE_RANK_ELITE ? DELVE_ELITE_HEALTH
	               : (rank == LF_FOE_RANK_CHAMPION ? DELVE_CHAMPION_HEALTH : 1.0)) * (1.0 + 0.15 * (gdouble)grade);
	damage_mult = rank == LF_FOE_RANK_ELITE ? DELVE_ELITE_DAMAGE
	              : (rank == LF_FOE_RANK_CHAMPION ? DELVE_CHAMPION_DAMAGE : 1.0);
	for (foe_id = REVENANT_ID_BASE; foe_id < REVENANT_ID_BASE + 4096u; foe_id++)
		if (!g_hash_table_contains(sim->foes, GUINT_TO_POINTER(foe_id)) &&
		    !g_hash_table_contains(sim->doors, GUINT_TO_POINTER(foe_id)) &&
		    !g_hash_table_contains(sim->containers, GUINT_TO_POINTER(foe_id)))
			break;
	g_variant_dict_init(&d, NULL);
	g_variant_dict_insert(&d, "id", "u", foe_id);
	g_variant_dict_insert(&d, "name", "s", f[1]);
	g_variant_dict_insert(&d, "mobile", "i", (gint32)mobile);
	g_variant_dict_insert(&d, "level", "u", (guint32)level);
	g_variant_dict_insert(&d, "health", "u", (guint32)CLAMP(round((20.0 + 10.0 * (gdouble)level) * health_mult), 1.0,
	                                                     (gdouble)PLAN_MAX_HEALTH));
	g_variant_dict_insert(&d, "damage-min", "u", (guint32)ceil((1.0 + (gdouble)level / 2.0) * damage_mult));
	g_variant_dict_insert(&d, "damage-max", "u", (guint32)ceil((3.0 + (gdouble)level) * damage_mult));
	g_variant_dict_insert(&d, "x", "d", sim->spawn[0]);
	g_variant_dict_insert(&d, "y", "d", sim->spawn[1]);
	g_variant_dict_insert(&d, "z", "d", sim->spawn[2]);
	g_variant_dict_insert(&d, "transient", "b", TRUE);
	g_variant_dict_insert(&d, "rank", "u", (guint32)rank);
	g_variant_dict_insert(&d, "affixes", "u", (guint32)(rank == LF_FOE_RANK_CHAMPION ? affixes : 0u));
	g_variant_dict_insert(&d, "revenant", "u", (guint32)id);
	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	g_variant_builder_add_value(&foes, g_variant_dict_end(&d));
	if (!sim_add_foes(self, sim, g_variant_builder_end(&foes), &error)) {
		refuse(self, c->account, "no revenant can stand here");
		return;
	}
	foe = (Foe *)g_hash_table_lookup(sim->foes, GUINT_TO_POINTER(foe_id));
	if (foe == NULL)
		return;
	g_free(foe->pursues);
	foe->pursues = g_strdup(c->account);
	g_free(foe->target);
	foe->target = g_strdup(c->account);
	send_event(self, c->account, LF_WORLD_EVENT_REVENANT, foe->entity, foe->name, "stands", (gint)id);
}

/* ------------------------------------------------------------------ */
/* The gaps unit G5: the town watch of ordinary fights                */

/*
 * M12's town watch online (server key town-watch, 0 by default: none):
 * when a foe of a realm-run room of a town (a city, hamlet or village on
 * the server's map; an exterior pixel or a building of it) takes a
 * player for its target, town-watch guards of the watch (Daggerfall's
 * city watch mobile) come in at the room's start as allies, the raids'
 * town watch (M19): they fight the room's foes, never the players, and
 * leave when no foe has fought a player there for WATCH_QUIET seconds.
 * A room with a raid's watch already standing calls none.
 */

#define WATCH_ID_BASE (0x7fe00000u)
#define WATCH_QUIET (30.0)
#define WATCH_HEALTH (80)

static gboolean
room_is_town(
	LfServerWorld *self,
	Sim           *sim
){
	g_autoptr(LfLocation) location = NULL;
	LfOnlineSpaceKind kind;
	guint region;
	guint index;
	gint x;
	gint y;

	if (sim->town >= 0)
		return sim->town == 1;
	sim->town = 0;
	if (self->maps == NULL || !lf_online_room_key_parse(sim->key, &kind, &x, &y) ||
	    kind == LF_ONLINE_SPACE_DUNGEON || g_str_has_prefix(sim->key, "interior:custom:") ||
	    !lf_maps_file_find_location_at_map_pixel(self->maps, x, y, &region, &index, NULL))
		return FALSE;
	location = lf_maps_file_get_location(self->maps, region, index, NULL);
	if (location != NULL) {
		LfLocationType type;

		type = lf_location_get_summary(location)->location_type;
		if (type == LF_LOCATION_TYPE_TOWN_CITY || type == LF_LOCATION_TYPE_TOWN_HAMLET ||
		    type == LF_LOCATION_TYPE_TOWN_VILLAGE)
			sim->town = 1;
	}
	return sim->town == 1;
}

static void
town_watch_call(
	LfServerWorld *self,
	Sim           *sim
){
	g_autoptr(GError) error = NULL;
	GVariantBuilder foes;
	guint wanted;
	guint id;
	guint i;

	wanted = lf_server_config_get_town_watch(config(self));
	if (wanted == 0 || sim->watch_called || sim->allies || !room_is_town(self, sim))
		return;
	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	for (id = WATCH_ID_BASE, i = 0; i < wanted && id < WATCH_ID_BASE + 4096u; id++) {
		GVariantDict d;

		if (g_hash_table_contains(sim->foes, GUINT_TO_POINTER(id)) ||
		    g_hash_table_contains(sim->doors, GUINT_TO_POINTER(id)) ||
		    g_hash_table_contains(sim->containers, GUINT_TO_POINTER(id)))
			continue;
		g_variant_dict_init(&d, NULL);
		g_variant_dict_insert(&d, "id", "u", (guint32)id);
		g_variant_dict_insert(&d, "name", "s", "Town Watch");
		g_variant_dict_insert(&d, "mobile", "i", (gint32)LF_CRIME_CITY_WATCH_MOBILE);
		g_variant_dict_insert(&d, "level", "u", 8u);
		g_variant_dict_insert(&d, "health", "u", (guint32)WATCH_HEALTH);
		g_variant_dict_insert(&d, "damage-min", "u", 3u);
		g_variant_dict_insert(&d, "damage-max", "u", 10u);
		g_variant_dict_insert(&d, "speed", "d", FOE_SPEED);
		g_variant_dict_insert(&d, "x", "d", sim->spawn[0] + 0.5 * (gdouble)i);
		g_variant_dict_insert(&d, "y", "d", sim->spawn[1]);
		g_variant_dict_insert(&d, "z", "d", sim->spawn[2]);
		g_variant_dict_insert(&d, "transient", "b", TRUE);
		g_variant_dict_insert(&d, "ally", "b", TRUE);
		g_variant_builder_add_value(&foes, g_variant_dict_end(&d));
		i++;
	}
	if (!sim_add_foes(self, sim, g_variant_builder_end(&foes), &error)) {
		g_warning("online server: the town watch of %s: %s", sim->key, error->message);
		return;
	}
	sim->watch_called = TRUE;
	sim->watch_quiet = 0.0;
	broadcast_room(self, sim->key, LF_WORLD_EVENT_SCHEDULED, 0, "the town watch comes", NULL, 0, NULL);
}

/* the watch leaves a room quiet for WATCH_QUIET seconds */
static void
town_watch_tick(
	LfServerWorld *self,
	Sim           *sim,
	gdouble        step
){
	g_autoptr(GArray) gone = NULL;
	GHashTableIter iter;
	gpointer value;
	guint i;

	if (!sim->watch_called)
		return;
	sim->watch_quiet += step;
	if (sim->watch_quiet < WATCH_QUIET)
		return;
	gone = g_array_new(FALSE, FALSE, sizeof(guint32));
	g_hash_table_iter_init(&iter, sim->foes);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		if (((Foe *)value)->ally && ((Foe *)value)->id >= WATCH_ID_BASE &&
		    ((Foe *)value)->id < WATCH_ID_BASE + 4096u)
			g_array_append_val(gone, ((Foe *)value)->id);
	for (i = 0; i < gone->len; i++)
		lf_server_world_remove_foe(self, sim->key, g_array_index(gone, guint32, i));
	sim->watch_called = FALSE;
}

/*
 * foe_tick:
 * One tick of a foe: keep its target while it is here, alive and not too
 * far, else take the nearest player within foe-aggro-radius that it sees
 * (U17.5: through the room's sight mesh); walk to it (round walls and
 * through doors on the room's walk mesh); on the classic tick try its
 * bow or a ranged spell between the ranged distances; in reach strike
 * every foe-attack-interval (a touch spell when it has one, else the
 * classic melee); with nobody, walk home.
 */
static void
foe_tick(
	LfServerWorld *self,
	Sim           *sim,
	Foe           *foe,
	GPtrArray     *players,
	gdouble        step
){
	gdouble aggro;
	gdouble target_at[3];
	gdouble d;
	Character *victim;
	Foe *quarry;
	gboolean moved;
	gboolean walked;
	gboolean classic;
	guint i;

	if (!foe->alive)
		return;
	aggro = lf_server_config_get_foe_aggro_radius(config(self));
	victim = NULL;
	quarry = NULL;
	if (foe->cooldown > 0.0)
		foe->cooldown -= step;

	/* --- M19: a guard of the town watch: the nearest raider, else home --- */
	if (foe->ally) {
		g_clear_pointer(&foe->target, g_free);
		quarry = foe_quarry(sim, foe, aggro * 2.0);
		if (quarry != NULL) {
			moved = foe_walk(self, sim, foe, quarry->pos, FOE_REACH * 0.9, step);
			if (distance(foe->pos, quarry->pos) <= FOE_REACH && foe->cooldown <= 0.0) {
				guint32 id;

				/* a fall may end a raid, which takes its foes (this one too) out */
				id = foe->id;
				foe_strike_foe(self, sim, foe, quarry);
				if (g_hash_table_lookup(sim->foes, GUINT_TO_POINTER(id)) != foe)
					return;
				moved = TRUE;
			}
		} else {
			moved = foe_walk(self, sim, foe, foe->home, 0.05, step);
		}
		if (moved || foe->published != foe_flags(foe))
			publish_foe(self, sim, foe);
		return;
	}

	/* the gaps unit G5: the fire aura burns every living player near it once a second */
	if ((foe->affixes & (1u << LF_FOE_AFFIX_FIRE_AURA)) != 0) {
		foe->aura_clock += step;
		if (foe->aura_clock >= LF_FOES_AURA_SECONDS) {
			foe->aura_clock = fmod(foe->aura_clock, LF_FOES_AURA_SECONDS);
			for (i = 0; i < players->len; i++) {
				Character *c;
				gdouble pos[3];
				guint32 id;

				c = character_get(self, (const gchar *)g_ptr_array_index(players, i));
				if (c == NULL || c->dead || !lf_server_get_player_position(self->server, c->account, pos) ||
				    distance(foe->pos, pos) > LF_FOES_AURA_RANGE)
					continue;
				id = foe->id;
				player_take_damage(self, sim, c, foe, 1 + foe->level / 3, "aura");
				if (g_hash_table_lookup(sim->foes, GUINT_TO_POINTER(id)) != foe)
					return;
			}
		}
	}

	/* keep the current target while it is here, alive and not too far */
	if (foe->target != NULL) {
		Character *c;

		c = character_get(self, foe->target);
		if (c != NULL && !c->dead && g_strcmp0(lf_server_get_player_room(self->server, c->account),
		                                       sim->key) == 0 &&
		    lf_server_get_player_position(self->server, c->account, target_at) &&
		    distance(foe->pos, target_at) <= aggro * 2.0)
			victim = c;
		else
			g_clear_pointer(&foe->target, g_free);
	}
	/* else the nearest player in reach of its senses it can see */
	if (victim == NULL) {
		gdouble best;

		best = aggro;
		for (i = 0; i < players->len; i++) {
			Character *c;
			gdouble pos[3];

			c = character_get(self, (const gchar *)g_ptr_array_index(players, i));
			if (c == NULL || c->dead || !lf_server_get_player_position(self->server, c->account, pos))
				continue;
			/* the gaps unit G5: the law's guard fights its criminal only */
			if (foe->pursues != NULL && g_strcmp0(foe->pursues, c->account) != 0)
				continue;
			d = distance(foe->pos, pos);
			if (d <= best && room_sees(sim, foe->pos, pos)) {
				best = d;
				victim = c;
				memcpy(target_at, pos, sizeof(target_at));
			}
		}
		if (victim != NULL) {
			foe->target = g_strdup(victim->account);
			/* the gaps unit G5: a fight in a town calls its watch */
			town_watch_call(self, sim);
		}
	}
	if (victim != NULL)
		sim->watch_quiet = 0.0;
	/* M19: no player to fight: a guard of the town watch near it */
	if (victim == NULL && sim->allies)
		quarry = foe_quarry(sim, foe, aggro);
	else
		foe->target_foe = 0;

	moved = FALSE;
	foe->classic -= step;
	classic = foe->classic <= 0.0;
	if (classic)
		foe->classic = CLASSIC_INTERVAL;
	if (quarry != NULL) {
		/* M19: a guard of the town watch, or a raider a guard turned on */
		moved = foe_walk(self, sim, foe, quarry->pos, FOE_REACH * 0.9, step);
		if (distance(foe->pos, quarry->pos) <= FOE_REACH && foe->cooldown <= 0.0) {
			guint32 id;

			id = foe->id;
			foe_strike_foe(self, sim, foe, quarry);
			if (g_hash_table_lookup(sim->foes, GUINT_TO_POINTER(id)) != foe)
				return;
			moved = TRUE;
		}
	} else if (victim == NULL) {
		/* nobody: back home */
		foe->seen = FALSE;
		moved = foe_walk(self, sim, foe, foe->home, 0.05, step);
	} else {
		d = distance(foe->pos, target_at);
		if (classic)
			foe->seen = room_sees(sim, foe->pos, target_at);
		/* at range an archer or a caster may take its turn instead of closing in */
		if (classic && d > FOE_REACH && foe_ranged(self, sim, foe, victim, target_at, d)) {
			foe->yaw = atan2(target_at[0] - foe->pos[0], target_at[2] - foe->pos[2]) * 180.0 / G_PI;
			moved = TRUE;
		} else if (foe_tactics(self, sim, foe, victim, target_at, d, step, &walked)) {
			/* the gaps unit: kept away or sidestepped (foe-tactics) */
			moved = TRUE;
			(void)walked;
		} else if (d > FOE_REACH * 0.9) {
			moved = foe_walk(self, sim, foe, target_at, FOE_REACH * 0.9, step);
		}
		d = distance(foe->pos, target_at);
		if (d <= FOE_REACH && foe->cooldown <= 0.0 && room_sees(sim, foe->pos, target_at)) {
			foe->cooldown = lf_server_config_get_foe_attack_interval(config(self));
			victim->resting = FALSE;
			foe_melee(self, sim, foe, victim, target_at, d);
		}
	}
	if (moved || foe->published != foe_flags(foe))
		publish_foe(self, sim, foe);
}

/* ------------------------------------------------------------------ */
/* G1: server-run exteriors                                           */

/* the ground height at (@x, @z) of @sim's frame from the plan's grid (bilinear) */
static gboolean
sim_ground(
	Sim     *sim,
	gdouble  x,
	gdouble  z,
	gdouble *out
){
	gdouble step;
	gdouble fi;
	gdouble fj;
	gdouble tx;
	gdouble tz;
	const gdouble *h;
	guint n;
	guint i;
	guint j;

	if (sim->heights == NULL || sim->n_heights < 2)
		return FALSE;
	n = sim->n_heights;
	step = (gdouble)LF_TERRAIN_SIZE / (gdouble)(n - 1);
	/* the pixel runs east (+X) and north (-Z) from its frame */
	fi = CLAMP(x / step, 0.0, (gdouble)(n - 1));
	fj = CLAMP(-z / step, 0.0, (gdouble)(n - 1));
	i = MIN((guint)fi, n - 2);
	j = MIN((guint)fj, n - 2);
	tx = fi - (gdouble)i;
	tz = fj - (gdouble)j;
	h = sim->heights;
	*out = (h[j * n + i] * (1.0 - tx) + h[j * n + i + 1] * tx) * (1.0 - tz) +
	       (h[(j + 1) * n + i] * (1.0 - tx) + h[(j + 1) * n + i + 1] * tx) * tz;
	return TRUE;
}

/* how many of @sim's encounters stand alive */
static guint
encounters_alive(Sim *sim)
{
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	guint alive;

	alive = 0;
	g_hash_table_iter_init(&iter, sim->foes);
	while (g_hash_table_iter_next(&iter, &key, &value))
		if (GPOINTER_TO_UINT(key) >= ENCOUNTER_ID_BASE && ((Foe *)value)->alive)
			alive++;
	return alive;
}

/*
 * default_encounter:
 * An encounter's foe from the enemy catalog alone (a server without its
 * own session): the classic level and health of the mobile for the
 * player's level, its first attack's damage, its armour as a miss
 * chance, nothing carried.  A floating a{sv} plan entry, NULL for an
 * unknown mobile.
 */
static GVariant *
default_encounter(
	LfServerWorld *self,
	gint           mobile,
	guint          level,
	guint32        id,
	const gdouble *at
){
	g_autoptr(LfEnemy) enemy = NULL;
	g_autoptr(GError) error = NULL;
	const LfMobileEnemy *definition;
	GVariantDict dict;

	enemy = lf_enemy_new(enemies(self), mobile, LF_MOBILE_GENDER_UNSPECIFIED, (gint)MAX(level, 1u), self->random,
	                     &error);
	if (enemy == NULL)
		return NULL;
	definition = lf_enemy_get_definition(enemy);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "id", "u", id);
	g_variant_dict_insert(&dict, "name", "s", lf_entity_get_name(LF_ENTITY(enemy)));
	g_variant_dict_insert(&dict, "mobile", "i", (gint32)mobile);
	g_variant_dict_insert(&dict, "level", "u", (guint32)MAX(lf_entity_get_level(LF_ENTITY(enemy)), 1));
	g_variant_dict_insert(&dict, "health", "u",
	                      (guint32)CLAMP(lf_entity_get_max_health(LF_ENTITY(enemy)), 1, 100000));
	g_variant_dict_insert(&dict, "damage-min", "u", (guint32)CLAMP(definition->min_damage, 1, 1000));
	g_variant_dict_insert(&dict, "damage-max", "u",
	                      (guint32)CLAMP(MAX(definition->max_damage, definition->min_damage), 1, 1000));
	g_variant_dict_insert(&dict, "armor", "u", (guint32)CLAMP((10 - definition->armor_value) * 5, 0, 60));
	g_variant_dict_insert(&dict, "x", "d", at[0]);
	g_variant_dict_insert(&dict, "y", "d", at[1]);
	g_variant_dict_insert(&dict, "z", "d", at[2]);
	g_variant_dict_insert(&dict, "gold", "u", 0u);
	g_variant_dict_insert(&dict, "transient", "b", TRUE);
	return g_variant_dict_end(&dict);
}

/*
 * exterior_spawn:
 * IntermittentEnemySpawn's placement on the realm: the foe stands
 * between %LF_ENCOUNTERS_MIN_DISTANCE_OUTSIDE and twice that from the
 * player, in a random direction, inside the pixel, on the plan's ground;
 * it is transient (never remembered, never respawning) and comes for
 * the player it appeared for.
 */
static void
exterior_spawn(
	LfServerWorld *self,
	Sim           *sim,
	const gchar   *account,
	gint           mobile,
	guint          level,
	const gdouble *feet
){
	g_autoptr(GError) error = NULL;
	GVariantBuilder foes;
	GVariant *entry;
	gdouble angle;
	gdouble distance;
	gdouble at[3];
	guint32 id;
	Foe *foe;

	angle = (gdouble)lf_random_float_range(self->random, 0.0f, (gfloat)(2.0 * G_PI));
	distance = (gdouble)lf_random_float_range(self->random, LF_ENCOUNTERS_MIN_DISTANCE_OUTSIDE,
	                                          2.0f * LF_ENCOUNTERS_MIN_DISTANCE_OUTSIDE);
	at[0] = CLAMP(feet[0] + cos(angle) * distance, 1.0, (gdouble)LF_TERRAIN_SIZE - 1.0);
	at[2] = CLAMP(feet[2] + sin(angle) * distance, -(gdouble)LF_TERRAIN_SIZE + 1.0, -1.0);
	if (!sim_ground(sim, at[0], at[2], &at[1]))
		at[1] = feet[1];
	do {
		sim->encounters = (sim->encounters + 1u) & 0x0FFFFFFFu;
		id = ENCOUNTER_ID_BASE + sim->encounters;
	} while (g_hash_table_contains(sim->foes, GUINT_TO_POINTER(id)));
	entry = self->foe_maker != NULL ? self->foe_maker(mobile, level, id, at, self->foe_maker_data)
	                                : default_encounter(self, mobile, level, id, at);
	if (entry == NULL)
		return;
	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	g_variant_builder_add_value(&foes, entry);
	if (!sim_add_foes(self, sim, g_variant_builder_end(&foes), &error)) {
		g_message("online server: an encounter in %s: %s", sim->key, error->message);
		return;
	}
	foe = (Foe *)g_hash_table_lookup(sim->foes, GUINT_TO_POINTER(id));
	if (foe == NULL)
		return;
	/* never remembered whatever the maker said; it comes for its player */
	foe->transient = TRUE;
	g_free(foe->target);
	foe->target = g_strdup(account);
	g_signal_emit(self, signals[SIGNAL_ENCOUNTER], 0, sim->key, id, mobile, account);
}

/* one spawn minute of IntermittentEnemySpawn for @account outside */
static void
exterior_roll(
	LfServerWorld *self,
	Sim           *sim,
	const gchar   *account,
	guint32        minute
){
	LfEncounterContext context;
	Character *c;
	gdouble feet[3];
	guint32 time_of_day;
	gint table;
	gint mobile;

	c = (Character *)g_hash_table_lookup(self->characters, account);
	if (c == NULL || c->dead || !lf_server_get_player_position(self->server, account, feet) ||
	    encounters_alive(sim) >= LF_SERVER_WORLD_MAX_ENCOUNTERS)
		return;
	memset(&context, 0, sizeof(context));
	context.space = LF_SPACE_EXTERIOR;
	context.dungeon_type = -1;
	context.building_type = -1;
	context.world_climate = sim->climate;
	context.in_location_rect = sim->has_rect && feet[0] >= sim->rect[0] && feet[0] <= sim->rect[2] &&
	                           feet[2] >= sim->rect[1] && feet[2] <= sim->rect[3];
	time_of_day = minute % 1440u;
	context.is_day = time_of_day >= 360u && time_of_day <= 1080u;
	if (!lf_encounters_roll_spawn(&context, minute, c->resting, FALSE, self->random))
		return;
	table = lf_encounters_choose_table(&context);
	mobile = lf_encounters_choose_enemy(enemies(self), table, (gint)MAX(c->level, 1u), self->random);
	if (mobile < 0)
		return;
	exterior_spawn(self, sim, account, mobile, c->level, feet);
}

/*
 * exterior_tick:
 * A realm-run exterior: every player in it is told so once (the game
 * then rolls no encounters of its own), and every classic spawn minute
 * the realm clock passed (at most ENCOUNTER_CATCH_UP of them) rolls
 * IntermittentEnemySpawn for every person there (bots draw no foes).
 */
static void
exterior_tick(
	LfServerWorld *self,
	Sim           *sim,
	GPtrArray     *players
){
	g_autoptr(GHashTable) here = NULL;
	GHashTableIter iter;
	gpointer key;
	guint64 now;
	guint64 minute;
	guint i;

	here = g_hash_table_new(g_str_hash, g_str_equal);
	for (i = 0; i < players->len; i++) {
		const gchar *account;

		account = (const gchar *)g_ptr_array_index(players, i);
		g_hash_table_add(here, (gpointer)account);
		if (!g_hash_table_contains(sim->told, account)) {
			g_hash_table_add(sim->told, g_strdup(account));
			send_event(self, account, LF_WORLD_EVENT_ROOM, 0, sim->key, NULL, 1);
		}
	}
	g_hash_table_iter_init(&iter, sim->told);
	while (g_hash_table_iter_next(&iter, &key, NULL))
		if (!g_hash_table_contains(here, key))
			g_hash_table_iter_remove(&iter);

	now = (guint64)lf_world_time_to_classic(self->clock);
	if (now <= sim->minute) {
		/* the clock went back (an administrator): start again from here */
		sim->minute = now;
		return;
	}
	minute = MAX(sim->minute + 1, now >= ENCOUNTER_CATCH_UP ? now - ENCOUNTER_CATCH_UP + 1 : 0);
	sim->minute = now;
	for (; minute <= now; minute++) {
		if (!lf_encounters_is_spawn_minute((guint32)minute))
			continue;
		for (i = 0; i < players->len; i++) {
			const gchar *account;

			account = (const gchar *)g_ptr_array_index(players, i);
			if (!g_str_has_prefix(account, LF_SERVER_BOT_PREFIX))
				exterior_roll(self, sim, account, (guint32)minute);
		}
	}
}

static void
sim_tick(
	LfServerWorld *self,
	Sim           *sim,
	gdouble        step
){
	g_autoptr(GPtrArray) players = NULL;
	g_autoptr(GArray) ids = NULL;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	gint64 now;
	guint i;

	/* the gaps unit G5: the law's guards whose criminal is gone stand down,
	 * a quiet town's watch leaves */
	law_tick(self, sim);
	town_watch_tick(self, sim, step);
	players = lf_server_list_room_players(self->server, sim->key);
	if (players->len == 0) {
		if (sim->empty_since == 0)
			sim->empty_since = now_us(self);
		return;
	}
	sim->empty_since = 0;
	now = now_unix(self);
	/* G1: an exterior's encounters and its players told */
	if (sim->exterior)
		exterior_tick(self, sim, players);
	/*
	 * The foes by id, looked up again one by one: a foe may fall to
	 * another (M19's town watch) and a raid may take foes out of the
	 * room while the tick runs (LfServerWorld::foe-died), which a hash
	 * iterator would not survive.
	 */
	ids = g_array_sized_new(FALSE, FALSE, sizeof(guint32), g_hash_table_size(sim->foes));
	sim->allies = FALSE;
	g_hash_table_iter_init(&iter, sim->foes);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		guint32 id;

		id = GPOINTER_TO_UINT(key);
		g_array_append_val(ids, id);
		if (((Foe *)value)->ally && ((Foe *)value)->alive)
			sim->allies = TRUE;
	}
	for (i = 0; i < ids->len; i++) {
		Foe *foe;

		foe = (Foe *)g_hash_table_lookup(sim->foes, GUINT_TO_POINTER(g_array_index(ids, guint32, i)));
		if (foe == NULL)
			continue;
		/* respawn timers run while the room is awake (and are kept in its memory) */
		if (!foe->alive && foe->respawn_at != 0 && now >= foe->respawn_at) {
			foe_reset(self, foe);
			publish_foe(self, sim, foe);
			continue;
		}
		foe_tick(self, sim, foe, players, step);
	}
}

/* ------------------------------------------------------------------ */
/* Doors and containers                                               */

/* ------------------------------------------------------------------ */
/* The gaps unit G5: the realm's law and keys                         */

/*
 * With realm-law on, picking or bashing a locked door of a realm-run
 * building (an "interior:X,Y:..." room, never a custom one or a dungeon:
 * Daggerfall's dungeons have no law) is a crime when somebody sees it: a
 * failure is attempted breaking and entering, a success breaking and
 * entering.  Witnesses are the other living players of the room and the
 * living guards of the town watch (M19's allies) that see the criminal
 * (the room's sight mesh).  The criminal is told (crime, with the
 * crime's nick: the game commits it in its own crime system, the
 * classic legal reputation and court) with a signed "crime" receipt,
 * the witnesses hear who it was, and realm-law-guards guards of the city
 * watch (DFU's Knight_CityWatch) come in at the room's start for the
 * criminal alone; they stand down when it leaves the room, dies or logs
 * out.
 */

#define LAW_GUARD_ID_BASE (0x7ff00000u)
#define LAW_GUARD_HEALTH (60)
#define LAW_GUARD_DAMAGE_MIN (3)
#define LAW_GUARD_DAMAGE_MAX (12)

/* whether the realm character carries an item named @name (a key) */
static gboolean
character_holds_named(
	Character   *c,
	const gchar *name
){
	guint i;

	for (i = 0; i < c->items->len; i++)
		if (g_strcmp0(((Item *)g_ptr_array_index(c->items, i))->name, name) == 0)
			return TRUE;
	return FALSE;
}

/* the guards of the law for @account in @sim */
static guint
law_guards_of(
	Sim         *sim,
	const gchar *account
){
	GHashTableIter iter;
	gpointer value;
	guint n;

	n = 0;
	g_hash_table_iter_init(&iter, sim->foes);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		if (((Foe *)value)->alive && g_strcmp0(((Foe *)value)->pursues, account) == 0)
			n++;
	return n;
}

/* the city watch comes for @c */
static void
law_send_guards(
	LfServerWorld *self,
	Character     *c,
	Sim           *sim
){
	g_autoptr(GError) error = NULL;
	GVariantBuilder foes;
	GArray *ids;
	guint wanted;
	guint id;
	guint i;

	wanted = lf_server_config_get_realm_law_guards(config(self));
	if (wanted == 0 || law_guards_of(sim, c->account) > 0)
		return;
	ids = g_array_new(FALSE, FALSE, sizeof(guint32));
	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	for (id = LAW_GUARD_ID_BASE, i = 0; i < wanted && id < LAW_GUARD_ID_BASE + 4096u; id++) {
		GVariantDict d;

		if (g_hash_table_contains(sim->foes, GUINT_TO_POINTER(id)) ||
		    g_hash_table_contains(sim->doors, GUINT_TO_POINTER(id)) ||
		    g_hash_table_contains(sim->containers, GUINT_TO_POINTER(id)))
			continue;
		g_variant_dict_init(&d, NULL);
		g_variant_dict_insert(&d, "id", "u", (guint32)id);
		g_variant_dict_insert(&d, "name", "s", "City Watch");
		g_variant_dict_insert(&d, "mobile", "i", (gint32)LF_CRIME_CITY_WATCH_MOBILE);
		g_variant_dict_insert(&d, "level", "u", (guint32)MAX(c->level, 1u));
		g_variant_dict_insert(&d, "health", "u", (guint32)(LAW_GUARD_HEALTH + 5 * c->level));
		g_variant_dict_insert(&d, "damage-min", "u", (guint32)LAW_GUARD_DAMAGE_MIN);
		g_variant_dict_insert(&d, "damage-max", "u", (guint32)LAW_GUARD_DAMAGE_MAX);
		g_variant_dict_insert(&d, "speed", "d", FOE_SPEED);
		g_variant_dict_insert(&d, "x", "d", sim->spawn[0] + 0.5 * (gdouble)i);
		g_variant_dict_insert(&d, "y", "d", sim->spawn[1]);
		g_variant_dict_insert(&d, "z", "d", sim->spawn[2]);
		g_variant_dict_insert(&d, "transient", "b", TRUE);
		g_variant_builder_add_value(&foes, g_variant_dict_end(&d));
		g_array_append_val(ids, id);
		i++;
	}
	if (!sim_add_foes(self, sim, g_variant_builder_end(&foes), &error)) {
		g_warning("online server: the city watch: %s", error->message);
		g_array_unref(ids);
		return;
	}
	for (i = 0; i < ids->len; i++) {
		Foe *guard;

		guard = (Foe *)g_hash_table_lookup(sim->foes, GUINT_TO_POINTER(g_array_index(ids, guint32, i)));
		if (guard == NULL)
			continue;
		g_free(guard->pursues);
		guard->pursues = g_strdup(c->account);
		g_free(guard->target);
		guard->target = g_strdup(c->account);
	}
	g_array_unref(ids);
}

static void
law_door_crime(
	LfServerWorld *self,
	Character     *c,
	Sim           *sim,
	gboolean       success
){
	g_autofree gchar *body = NULL;
	g_autoptr(GVariant) receipt = NULL;
	g_autoptr(GPtrArray) players = NULL;
	GPtrArray *witnesses;
	GHashTableIter iter;
	gpointer value;
	LfOnlineSpaceKind kind;
	const gchar *nick;
	gdouble at[3];
	gdouble eye[3];
	LfCrime crime;
	guint i;

	if (!lf_server_config_get_realm_law(config(self)) || sim == NULL ||
	    !lf_online_room_key_parse(sim->key, &kind, NULL, NULL) || kind != LF_ONLINE_SPACE_INTERIOR ||
	    g_str_has_prefix(sim->key, "interior:custom:") ||
	    !lf_server_get_player_position(self->server, c->account, at))
		return;
	at[1] += 1.0;

	/* --- who saw it: the other living players, the town watch --- */
	witnesses = g_ptr_array_new();
	players = lf_server_list_room_players(self->server, sim->key);
	for (i = 0; i < players->len; i++) {
		Character *other;

		other = character_get(self, (const gchar *)g_ptr_array_index(players, i));
		if (other == NULL || other == c || other->dead ||
		    !lf_server_get_player_position(self->server, other->account, eye))
			continue;
		eye[1] += 1.6;
		if (room_sees(sim, eye, at))
			g_ptr_array_add(witnesses, other);
	}
	g_hash_table_iter_init(&iter, sim->foes);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Foe *guard;

		guard = (Foe *)value;
		if (!guard->alive || !guard->ally)
			continue;
		eye[0] = guard->pos[0];
		eye[1] = guard->pos[1] + 1.6;
		eye[2] = guard->pos[2];
		if (room_sees(sim, eye, at)) {
			g_ptr_array_add(witnesses, NULL);
			break;
		}
	}
	if (witnesses->len == 0) {
		g_ptr_array_unref(witnesses);
		return;
	}

	/* --- the crime: told, signed, the witnesses told, the watch called --- */
	crime = success ? LF_CRIME_BREAKING_AND_ENTERING : LF_CRIME_ATTEMPTED_BREAKING_AND_ENTERING;
	nick = lf_enum_to_nick(LF_TYPE_CRIME, (gint)crime);
	body = g_strdup_printf("account=%s;room=%s;crime=%s;witnesses=%u", c->account, sim->key, nick,
	                       witnesses->len);
	receipt = issue_receipt(self, c, "crime", body);
	send_receipt(self, c, receipt);
	send_event(self, c->account, LF_WORLD_EVENT_CRIME, 0, nick, sim->key, 1);
	for (i = 0; i < witnesses->len; i++) {
		Character *other;

		other = (Character *)g_ptr_array_index(witnesses, i);
		if (other != NULL)
			send_event(self, other->account, LF_WORLD_EVENT_CRIME,
			           lf_server_get_player_entity_id(self->server, c->account), nick,
			           lf_server_get_player_display_name(self->server, c->account), 0);
	}
	g_ptr_array_unref(witnesses);
	self->stats.crimes++;
	law_send_guards(self, c, sim);
}

/* the guards whose criminal left the room, died or logged out stand down */
static void
law_tick(
	LfServerWorld *self,
	Sim           *sim
){
	g_autoptr(GArray) gone = NULL;
	GHashTableIter iter;
	gpointer value;
	guint i;

	g_hash_table_iter_init(&iter, sim->foes);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Foe *guard;
		Character *c;

		guard = (Foe *)value;
		if (guard->pursues == NULL)
			continue;
		c = character_get(self, guard->pursues);
		if (guard->alive && c != NULL && c->online && !c->dead &&
		    g_strcmp0(lf_server_get_player_room(self->server, c->account), sim->key) == 0)
			continue;
		/* the gaps unit G5: a revenant left behind bides again */
		if (guard->alive && guard->revenant != 0 && c != NULL && c->online)
			send_event(self, c->account, LF_WORLD_EVENT_REVENANT, guard->entity, guard->name, "gone",
			           (gint)guard->revenant);
		if (gone == NULL)
			gone = g_array_new(FALSE, FALSE, sizeof(guint32));
		g_array_append_val(gone, guard->id);
	}
	for (i = 0; gone != NULL && i < gone->len; i++)
		lf_server_world_remove_foe(self, sim->key, g_array_index(gone, guint32, i));
}

static void
act_use(
	LfServerWorld *self,
	Character     *c,
	guint64        target
){
	gdouble at[3];
	gpointer found;
	gint kind;
	Sim *sim;
	Door *door;

	sim = player_sim(self, c->account, at);
	found = sim != NULL ? sim_find_entity(sim, target, &kind) : NULL;
	if (found == NULL || kind != 1) {
		refuse(self, c->account, "no door there");
		return;
	}
	door = (Door *)found;
	if (distance(at, door->pos) > lf_server_config_get_melee_reach(config(self))) {
		refuse(self, c->account, "too far away");
		return;
	}
	/* the gaps unit G5: the realm item that is its key opens it (and the
	 * lock stays open); a ghost carries nothing */
	if (door->locked && door->key != NULL && !c->dead && character_holds_named(c, door->key)) {
		door->lock = 0;
		door->locked = FALSE;
		door->open = TRUE;
		sim_door_changed(sim, door);
		publish_door(self, sim, door);
		send_event(self, c->account, LF_WORLD_EVENT_DOOR, door->entity, door->key, "unlocked", 1);
		return;
	}
	if (door->locked) {
		refuse(self, c->account, "the door is locked");
		return;
	}
	door->open = !door->open;
	sim_door_changed(sim, door);
	publish_door(self, sim, door);
	send_event(self, c->account, LF_WORLD_EVENT_DOOR, door->entity, NULL, NULL, door->open ? 1 : 0);
}

/* the door @target of the player's room within reach, or NULL (refused) */
static Door *
door_in_reach(
	LfServerWorld  *self,
	Character      *c,
	guint64         target,
	Sim           **out_sim
){
	gdouble at[3];
	gpointer found;
	gint kind;
	Sim *sim;
	Door *door;

	sim = player_sim(self, c->account, at);
	found = sim != NULL ? sim_find_entity(sim, target, &kind) : NULL;
	if (found == NULL || kind != 1) {
		refuse(self, c->account, "no door there");
		return NULL;
	}
	door = (Door *)found;
	if (distance(at, door->pos) > lf_server_config_get_melee_reach(config(self))) {
		refuse(self, c->account, "too far away");
		return NULL;
	}
	*out_sim = sim;
	return door;
}

/*
 * act_pick:
 * The classic interior lock pick (DaggerfallActionDoor via
 * lf_crime_interior_lockpick_chance(): 5 x (level - lock) + Lockpicking,
 * 5 .. 95 percent) with the realm character's level and Lockpicking and
 * the server's dice.  A magically held lock (LF_ACTION_DOOR_MAGIC_LOCK
 * and up) never opens; a failed lock is not tried again until the skill
 * changed (as the game's own picking).
 */
static void
act_pick(
	LfServerWorld *self,
	Character     *c,
	guint64        target
){
	g_autofree gchar *key = NULL;
	gpointer stored;
	guint skill;
	gint chance;
	Sim *sim;
	Door *door;

	door = door_in_reach(self, c, target, &sim);
	if (door == NULL)
		return;
	if (door->open || door->lock == 0) {
		refuse(self, c->account, "the door is not locked");
		return;
	}
	if (door->lock >= LF_ACTION_DOOR_MAGIC_LOCK) {
		refuse(self, c->account, "the lock is magically held");
		return;
	}
	skill = c->skills[LF_SKILL_LOCKPICKING];
	key = g_strdup_printf("%s:%" G_GUINT64_FORMAT, sim->key, door->entity);
	if (g_hash_table_lookup_extended(c->failed_picks, key, NULL, &stored) &&
	    GPOINTER_TO_UINT(stored) == skill) {
		refuse(self, c->account, "you cannot pick this lock");
		return;
	}
	chance = lf_crime_interior_lockpick_chance((gint)c->level, (gint)door->lock, (gint)skill);
	/* the gaps unit: every attempt counts towards Lockpicking */
	character_tally(self, c, LF_SKILL_LOCKPICKING, 1);
	if (!lf_random_success_roll(self->random, chance)) {
		g_hash_table_replace(c->failed_picks, g_steal_pointer(&key), GUINT_TO_POINTER(skill));
		refuse(self, c->account, "you fail to pick the lock");
		law_door_crime(self, c, sim, FALSE);
		return;
	}
	door->lock = 0;
	door->locked = FALSE;
	door->open = TRUE;
	sim_door_changed(sim, door);
	publish_door(self, sim, door);
	send_event(self, c->account, LF_WORLD_EVENT_DOOR, door->entity, NULL, "picked", 1);
	law_door_crime(self, c, sim, TRUE);
}

/*
 * act_bash:
 * DaggerfallActionDoor.AttemptBash (lf_action_system_bash_door()): an
 * open door slams shut; a closed one not magically held bursts open and
 * unlocked when a d100 is at most 20 minus its lock level.
 */
static void
act_bash(
	LfServerWorld *self,
	Character     *c,
	guint64        target
){
	Sim *sim;
	Door *door;
	gboolean was_locked;

	door = door_in_reach(self, c, target, &sim);
	if (door == NULL)
		return;
	if (door->open) {
		door->open = FALSE;
		sim_door_changed(sim, door);
		publish_door(self, sim, door);
		send_event(self, c->account, LF_WORLD_EVENT_DOOR, door->entity, NULL, "bashed", 0);
		return;
	}
	if (door->lock >= LF_ACTION_DOOR_MAGIC_LOCK ||
	    lf_random_dice100(self->random) > 20 - (gint)door->lock) {
		refuse(self, c->account, "the door holds");
		/* the gaps unit G5: bashing a locked door is the attempt */
		if (door->locked)
			law_door_crime(self, c, sim, FALSE);
		return;
	}
	was_locked = door->locked;
	door->lock = 0;
	door->locked = FALSE;
	door->open = TRUE;
	sim_door_changed(sim, door);
	publish_door(self, sim, door);
	send_event(self, c->account, LF_WORLD_EVENT_DOOR, door->entity, NULL, "bashed", 1);
	if (was_locked)
		law_door_crime(self, c, sim, TRUE);
}

/* a container, or a slain foe's body: its gold and items */
static gboolean
find_loot(
	Sim         *sim,
	guint64      target,
	GPtrArray ***items,
	guint      **gold,
	gdouble    **pos,
	const gchar **name,
	Foe        **body
){
	gpointer found;
	gint kind;

	*body = NULL;
	found = sim_find_entity(sim, target, &kind);
	if (found == NULL || kind == 1)
		return FALSE;
	if (kind == 0) {
		Foe *foe;

		foe = (Foe *)found;
		if (foe->alive)
			return FALSE;
		*items = &foe->items;
		*gold = &foe->gold;
		*pos = foe->pos;
		*name = foe->name;
		*body = foe;
		return TRUE;
	}
	*items = &((Container *)found)->items;
	*gold = &((Container *)found)->gold;
	*pos = ((Container *)found)->pos;
	*name = ((Container *)found)->name;
	return TRUE;
}

static void
send_contents(
	LfServerWorld *self,
	const gchar   *account,
	guint64        target,
	guint          gold,
	GPtrArray     *items
){
	GVariantBuilder builder;
	guint i;

	/* with the items' states: the game shows them in its loot window */
	g_variant_builder_init(&builder, G_VARIANT_TYPE("a(tsyuay)"));
	for (i = 0; i < items->len && i < 64; i++) {
		Item *item;

		item = (Item *)g_ptr_array_index(items, i);
		g_variant_builder_add(&builder, "(tsyu@ay)", item->id, item->name, item->tier, item->value,
		                      g_variant_new_from_bytes(G_VARIANT_TYPE_BYTESTRING, item->state, TRUE));
	}
	lf_server_send_to(self->server, account, LF_ONLINE_OPCODE_CONTENTS,
	               g_variant_new("(tu@a(tsyuay))", target, (guint32)gold,
	                             g_variant_builder_end(&builder)));
}


/*
 * loot_reach:
 * G1 (U17.1): how near a container or body is opened and taken from: the
 * game's activation reach (LF_ACTIVATION_DEFAULT_DISTANCE, 3.2) when it
 * is longer than melee-reach, plus a little for the authoritative
 * position's lag, so a pile the game lets the player open is served.
 */
static gdouble
loot_reach(LfServerWorld *self)
{
	return MAX(lf_server_config_get_melee_reach(config(self)), (gdouble)LF_ACTIVATION_DEFAULT_DISTANCE) + 0.5;
}

static void
act_open(
	LfServerWorld *self,
	Character     *c,
	guint64        target
){
	GPtrArray **items;
	guint *gold;
	gdouble *pos;
	const gchar *name;
	gdouble at[3];
	Foe *body;
	Sim *sim;

	sim = player_sim(self, c->account, at);
	if (sim == NULL || !find_loot(sim, target, &items, &gold, &pos, &name, &body)) {
		refuse(self, c->account, "nothing to open there");
		return;
	}
	if (distance(at, pos) > loot_reach(self)) {
		refuse(self, c->account, "too far away");
		return;
	}
	c->open_container = target;
	send_contents(self, c->account, target, *gold, *items);
}

/* the others looking into the same container see what is left */
static void
tell_lookers(
	LfServerWorld *self,
	Character     *taker,
	guint64        target,
	const gchar   *what,
	guint          gold,
	GPtrArray     *items
){
	GHashTableIter iter;
	gpointer value;

	g_hash_table_iter_init(&iter, self->characters);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Character *c;

		c = (Character *)value;
		if (c == taker || !c->online || c->open_container != target)
			continue;
		send_event(self, c->account, LF_WORLD_EVENT_TAKEN, target,
		           lf_server_get_player_display_name(self->server, taker->account), what, 0);
		send_contents(self, c->account, target, gold, items);
	}
}

/* a slain foe's item under the taker's group rule (U16.3) */
static gboolean
share_body_item(
	LfServerWorld *self,
	Character     *c,
	const gchar   *source,
	Item          *item
){
	GVariantBuilder items;

	g_variant_builder_init(&items, G_VARIANT_TYPE("a(syuay)"));
	g_variant_builder_add(&items, "(syu@ay)", item->name, item->tier, item->value,
	                      g_variant_new_from_bytes(G_VARIANT_TYPE_BYTESTRING, item->state, TRUE));
	return lf_server_groups_share_loot(lf_server_get_groups(self->server), c->account, source,
	                                   g_variant_builder_end(&items));
}

static void
act_take(
	LfServerWorld *self,
	Character     *c,
	guint64        target,
	guint64        item_id
){
	GPtrArray **items;
	guint *gold;
	gdouble *pos;
	const gchar *name;
	gdouble at[3];
	Foe *body;
	Sim *sim;
	guint index;
	Item *item;

	sim = player_sim(self, c->account, at);
	if (sim == NULL || !find_loot(sim, target, &items, &gold, &pos, &name, &body)) {
		refuse(self, c->account, "nothing to take there");
		return;
	}
	if (distance(at, pos) > loot_reach(self)) {
		refuse(self, c->account, "too far away");
		return;
	}
	if (item_id == 0) {
		guint amount;

		/* the gold: whoever asks first gets it, the second finds none */
		amount = *gold;
		if (amount == 0) {
			refuse(self, c->account, "the gold is gone");
			return;
		}
		*gold = 0;
		grant_gold(self, c, amount, "take", name);
		tell_lookers(self, c, target, "gold", *gold, *items);
	} else {
		item = items_find(*items, item_id, &index);
		if (item == NULL) {
			refuse(self, c->account, "that item is gone");
			return;
		}
		/* out of the container first: nobody else can take it now */
		item = (Item *)g_ptr_array_steal_index(*items, index);
		tell_lookers(self, c, target, item->name, *gold, *items);
		if (body != NULL && share_body_item(self, c, name, item)) {
			/* the group's rule hands it out (item-awarded gives it) */
			item_free(item);
		} else {
			grant_item(self, c, item, "take", name);
		}
	}
	if (body != NULL) {
		publish_foe(self, sim, body);
	} else {
		GHashTableIter iter;
		gpointer value;

		g_hash_table_iter_init(&iter, sim->containers);
		while (g_hash_table_iter_next(&iter, NULL, &value))
			if (((Container *)value)->entity == target)
				publish_container(self, sim, (Container *)value);
	}
	send_character(self, c);
	character_save(self, c);
}

/* U16.3: the group gave an item of a server-run room's body */
static void
on_item_awarded(
	LfServerGroups *groups,
	const gchar    *account,
	const gchar    *name,
	GBytes         *state,
	gpointer        user_data
){
	LfServerWorld *self;
	Character *c;
	g_autoptr(GVariant) variant = NULL;
	guint8 tier;
	guint32 value;
	gint32 parsed;

	(void)groups;
	self = LF_SERVER_WORLD(user_data);
	c = character_get(self, account);
	if (c == NULL)
		return;
	/* the server's own bytes: the tier and value as the room held them */
	tier = LF_ITEM_TIER_NONE;
	value = 0;
	variant = g_variant_ref_sink(g_variant_new_from_bytes(G_VARIANT_TYPE_VARDICT, state, FALSE));
	if (g_variant_is_normal_form(variant) && g_variant_lookup(variant, "value", "i", &parsed) &&
	    parsed > 0)
		value = (guint32)parsed;
	grant_item(self, c, item_new(self->next_item++, name, tier, value, state), "award", "group");
	send_character(self, c);
	character_save(self, c);
}

/* ------------------------------------------------------------------ */
/* U17.3: the heal spell and the taunt                                */

/*
 * act_heal:
 * The realm's heal spell (what a healer bot casts; any player may):
 * LF_SERVER_WORLD_HEAL_COST spell points, the target alive in the same
 * room within LF_SERVER_WORLD_HEAL_RANGE, at most once per
 * LF_SERVER_WORLD_HEAL_SECONDS; it restores 5 .. 10 plus 1 .. 3 per
 * caster level (the offline heal's magnitude).
 */
static void
act_heal(
	LfServerWorld *self,
	Character     *c,
	const gchar   *target
){
	Character *patient;
	gdouble at[3];
	gdouble there[3];
	gint64 now;
	guint amount;
	guint i;

	patient = (target == NULL || target[0] == '\0') ? c : character_get(self, target);
	if (patient == NULL || !patient->online || patient->dead) {
		refuse(self, c->account, "nobody to heal");
		return;
	}
	/* U19.2: never an enemy of a duel or a match */
	if (!lf_server_pvp_may_help(lf_server_get_pvp(self->server), c->account, patient->account)) {
		refuse(self, c->account, "you cannot help an enemy");
		return;
	}
	if (g_strcmp0(lf_server_get_player_room(self->server, c->account),
	              lf_server_get_player_room(self->server, patient->account)) != 0 ||
	    !lf_server_get_player_position(self->server, c->account, at) ||
	    !lf_server_get_player_position(self->server, patient->account, there) ||
	    distance(at, there) > LF_SERVER_WORLD_HEAL_RANGE) {
		refuse(self, c->account, "out of reach");
		return;
	}
	now = now_us(self);
	if (now < c->heal_ready_us) {
		refuse(self, c->account, "too fast");
		return;
	}
	if (c->magicka < LF_SERVER_WORLD_HEAL_COST) {
		refuse(self, c->account, "not enough spell points");
		return;
	}
	c->magicka -= LF_SERVER_WORLD_HEAL_COST;
	c->heal_ready_us = now + (gint64)(LF_SERVER_WORLD_HEAL_SECONDS * G_USEC_PER_SEC);
	amount = 5 + (guint)g_rand_int_range(self->rand, 0, 6);
	for (i = 0; i < c->level; i++)
		amount += 1 + (guint)g_rand_int_range(self->rand, 0, 3);
	amount = MIN(amount, patient->max_health - MIN(patient->health, patient->max_health));
	patient->health += amount;
	patient->dirty = TRUE;
	lf_server_pvp_note_heal(lf_server_get_pvp(self->server), c->account, amount);
	send_event(self, patient->account, LF_WORLD_EVENT_HEALED, 0,
	           lf_server_get_player_display_name(self->server, c->account), NULL,
	           (gint)patient->health);
}

/*
 * act_taunt:
 * The tank's taunt: a living foe of the room within foe-aggro-radius
 * turns on the player, once per LF_SERVER_WORLD_TAUNT_SECONDS.
 */
static void
act_taunt(
	LfServerWorld *self,
	Character     *c,
	guint64        target
){
	gdouble at[3];
	gpointer found;
	gint kind;
	gint64 now;
	Sim *sim;
	Foe *foe;

	sim = player_sim(self, c->account, at);
	found = sim != NULL ? sim_find_entity(sim, target, &kind) : NULL;
	if (found == NULL || kind != 0 || !((Foe *)found)->alive || ((Foe *)found)->ally) {
		refuse(self, c->account, "no foe to taunt there");
		return;
	}
	foe = (Foe *)found;
	if (distance(at, foe->pos) > lf_server_config_get_foe_aggro_radius(config(self))) {
		refuse(self, c->account, "too far to taunt");
		return;
	}
	now = now_us(self);
	if (now < c->taunt_ready_us) {
		refuse(self, c->account, "too fast");
		return;
	}
	c->taunt_ready_us = now + (gint64)(LF_SERVER_WORLD_TAUNT_SECONDS * G_USEC_PER_SEC);
	g_free(foe->target);
	foe->target = g_strdup(c->account);
	foe->target_foe = 0;
}

/* ------------------------------------------------------------------ */
/* Rest                                                               */

static gboolean
in_combat(
	LfServerWorld *self,
	Character     *c
){
	GHashTableIter iter;
	gpointer value;

	/* U19.2: a duel or a match is a fight too */
	if (lf_server_pvp_in_fight(lf_server_get_pvp(self->server), c->account))
		return TRUE;

	g_hash_table_iter_init(&iter, self->sims);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		GHashTableIter foes;
		gpointer foe;

		g_hash_table_iter_init(&foes, ((Sim *)value)->foes);
		while (g_hash_table_iter_next(&foes, NULL, &foe))
			if (((Foe *)foe)->alive && g_strcmp0(((Foe *)foe)->target, c->account) == 0)
				return TRUE;
	}
	return FALSE;
}

static void
act_rest(
	LfServerWorld *self,
	Character     *c,
	gboolean       start
){
	gdouble at[3];

	if (!start) {
		if (c->resting) {
			c->resting = FALSE;
			send_event(self, c->account, LF_WORLD_EVENT_RESTING, 0, NULL, NULL, 0);
		}
		return;
	}
	if (in_combat(self, c)) {
		refuse(self, c->account, "you cannot rest with enemies near");
		return;
	}
	if (!lf_server_get_player_position(self->server, c->account, at)) {
		refuse(self, c->account, "enter a place first");
		return;
	}
	/* the realm's time never skips: rest heals over real time instead */
	c->resting = TRUE;
	c->heal = 0.0;
	c->heal_report = 0.0;
	memcpy(c->rest_at, at, sizeof(at));
	send_event(self, c->account, LF_WORLD_EVENT_RESTING, 0, NULL, NULL, 1);
}

static void
rest_tick(
	LfServerWorld *self,
	Character     *c,
	gdouble        step
){
	gdouble at[3];
	gdouble rate;
	const gchar *room;
	Sim *sim;

	if (!c->resting)
		return;
	if (!lf_server_get_player_position(self->server, c->account, at) ||
	    distance(at, c->rest_at) > REST_MOVE) {
		c->resting = FALSE;
		send_event(self, c->account, LF_WORLD_EVENT_RESTING, 0, NULL, "moved", 0);
		return;
	}
	room = lf_server_get_player_room(self->server, c->account);
	sim = room != NULL ? (Sim *)g_hash_table_lookup(self->sims, room) : NULL;
	rate = lf_server_config_get_rest_heal_rate(config(self));
	/* an inn (a plan's flag, or any interior the plan marks) heals faster */
	if (sim != NULL && sim->inn)
		rate *= lf_server_config_get_inn_heal_factor(config(self));
	c->heal += rate * step;
	c->heal_report += step;
	while (c->heal >= 1.0 && c->health < c->max_health) {
		c->health++;
		c->heal -= 1.0;
		c->dirty = TRUE;
	}
	if (c->health >= c->max_health)
		c->heal = 0.0;
	/* U17.3: spell points come back at the same rate */
	c->magicka_regen += rate * step;
	while (c->magicka_regen >= 1.0 && c->magicka < c->max_magicka) {
		c->magicka++;
		c->magicka_regen -= 1.0;
	}
	if (c->magicka >= c->max_magicka)
		c->magicka_regen = 0.0;
	if (c->health >= c->max_health && c->magicka >= c->max_magicka) {
		c->resting = FALSE;
		send_event(self, c->account, LF_WORLD_EVENT_HEALED, 0, NULL, NULL, (gint)c->health);
		send_event(self, c->account, LF_WORLD_EVENT_RESTING, 0, NULL, "rested", 0);
		send_character(self, c);
	} else if (c->heal_report >= 1.0) {
		c->heal_report = 0.0;
		send_event(self, c->account, LF_WORLD_EVENT_HEALED, 0, NULL, NULL, (gint)c->health);
	}
}

static void
respawn_tick(
	LfServerWorld *self,
	Character     *c
){
	const gchar *room;
	Sim *sim;
	gdouble there[3];
	gboolean full;

	/* the gaps unit G5: a spirit death waits for its release and rising */
	if (c->spirit != LF_SPIRIT_STATE_ALIVE)
		return;
	if (!c->dead || c->respawn_never || now_us(self) < c->respawn_at_us)
		return;
	c->dead = FALSE;
	c->pvp_dead = FALSE;
	c->health = MAX(c->max_health / 2, 1u);
	c->magicka = c->max_magicka / 2;
	c->dirty = TRUE;
	/* U17.5: the spells that ran on the dead end with death */
	if (c->body != NULL)
		lf_effect_manager_clear(lf_entity_get_effects(c->body));
	/* U19.2: a match's fallen stand at their base, whole */
	if (lf_server_pvp_get_respawn(lf_server_get_pvp(self->server), c->account, there, &full)) {
		if (full) {
			c->health = c->max_health;
			c->magicka = c->max_magicka;
		}
		lf_server_teleport_player(self->server, c->account, there[0], there[1], there[2]);
		send_event(self, c->account, LF_WORLD_EVENT_RESPAWNED, 0, NULL, NULL, (gint)c->health);
		send_character(self, c);
		return;
	}
	room = lf_server_get_player_room(self->server, c->account);
	sim = room != NULL ? (Sim *)g_hash_table_lookup(self->sims, room) : NULL;
	if (sim != NULL)
		lf_server_teleport_player(self->server, c->account, sim->spawn[0], sim->spawn[1],
		                          sim->spawn[2]);
	send_event(self, c->account, LF_WORLD_EVENT_RESPAWNED, 0, NULL, NULL, (gint)c->health);
	send_character(self, c);
}

/* ------------------------------------------------------------------ */
/* The gaps unit G5: the realm's WoW style death                      */

/*
 * With death-spirit on, a world death (a foe's blow, another player's
 * lethal harm, a spell still running) does not stand the player up after
 * respawn-seconds: the realm runs the WoW style death of
 * docs/combat/death.org ("Online seam") itself.
 *
 *   died       the corpse is the player's authoritative place in its
 *              room; the state is "dead" (the release prompt), the
 *              death's serial its deaths count;
 *   release    a dungeon (or an instance of one) puts the ghost at the
 *              resurrection stone with the shortest walk over the room's
 *              walk mesh (lf_spirit_stone_choose(), the straight line
 *              without a mesh); elsewhere the spirit healer of the
 *              server's map nearest the corpse's map pixel
 *              (lf_spirit_healers_collect(), straight-line map pixels:
 *              the server has no road network); without a map the
 *              room's start; a signed "spirit-release" receipt names the
 *              place;
 *   ghost      still dead to the realm (foes ignore it, nothing is
 *              accepted but doors, looking and the spirit's steps);
 *   rise       at the corpse (the ghost in the corpse's room within
 *              death-spirit-corpse-radius of it), at a stone or the
 *              healer (a stone of the ghost's room within
 *              death-spirit-healer-reach, or the healer's map pixel; the
 *              sickness and the wear), or by another player's offer; a
 *              signed "spirit-resurrect" receipt carries the health and
 *              the penalties the realm applied;
 *   once       every step names the death's serial: a step of an older
 *              death is refused, a step done already is answered with
 *              the same answer again (no second receipt, no second
 *              choice);
 *   stones     every dungeon room has its entrance stone (the room's
 *              start) and checkpoint stones lit where a living player
 *              walks 60 m from every stone (at most 48); the players of
 *              a dungeon room are told its stones.
 *
 * The state is the character record's "spirit" section (v1).
 */

#define SPIRIT_CHECKPOINT_SPACING (60.0)
#define SPIRIT_MAX_STONES (48)
#define SPIRIT_TICK (1.0)
/* the most stones one "stones" text lists (the event's text is 1024 bytes) */
#define SPIRIT_STONES_TEXT (900)

static gboolean
spirit_enabled(LfServerWorld *self)
{
	return lf_server_config_get_death_spirit(config(self));
}

static gboolean
spirit_room_is_dungeon(const gchar *key)
{
	LfOnlineSpaceKind kind;

	return key != NULL && lf_online_room_key_parse(key, &kind, NULL, NULL) &&
	       kind == LF_ONLINE_SPACE_DUNGEON;
}

static gdouble
spirit_distance(
	const gdouble *a,
	const gdouble *b
){
	return sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) +
	            (a[2] - b[2]) * (a[2] - b[2]));
}

/* the stones of a running dungeon room, its entrance stone lit first */
static GArray *
spirit_stones(Sim *sim)
{
	if (sim == NULL || !spirit_room_is_dungeon(sim->key))
		return NULL;
	if (sim->stones == NULL) {
		sim->stones = g_array_new(FALSE, FALSE, sizeof(gdouble));
		g_array_append_vals(sim->stones, sim->spawn, 3);
	}
	return sim->stones;
}

/* "stones;room=KEY;at=x,y,z|x,y,z|..." for the players of the room */
static gchar *
spirit_stones_text(Sim *sim)
{
	GString *text;
	GArray *stones;
	guint i;

	stones = spirit_stones(sim);
	text = g_string_new("stones;room=");
	g_string_append(text, sim->key);
	g_string_append(text, ";at=");
	for (i = 0; stones != NULL && i * 3 + 2 < stones->len; i++) {
		if (text->len > SPIRIT_STONES_TEXT)
			break;
		g_string_append_printf(text, "%s%.2f,%.2f,%.2f", i > 0 ? "|" : "",
		                       g_array_index(stones, gdouble, i * 3),
		                       g_array_index(stones, gdouble, i * 3 + 1),
		                       g_array_index(stones, gdouble, i * 3 + 2));
	}
	return g_string_free(text, FALSE);
}

static void
spirit_send_stones(
	LfServerWorld *self,
	Sim           *sim,
	const gchar   *account
){
	g_autofree gchar *text = NULL;
	GArray *stones;

	stones = spirit_stones(sim);
	if (stones == NULL)
		return;
	text = spirit_stones_text(sim);
	if (account != NULL)
		send_event(self, account, LF_WORLD_EVENT_SPIRIT, 0, NULL, text, (gint)(stones->len / 3));
	else
		broadcast_room(self, sim->key, LF_WORLD_EVENT_SPIRIT, 0, NULL, text,
		               (gint)(stones->len / 3), NULL);
}

/* the healers of the server's map (NULL without one) */
static GPtrArray *
spirit_healers(LfServerWorld *self)
{
	g_autoptr(GError) error = NULL;

	if (self->healers == NULL && !self->healers_tried && self->maps != NULL) {
		self->healers_tried = TRUE;
		self->healers = lf_spirit_healers_collect(self->maps, &error);
		if (self->healers == NULL)
			g_warning("online server: no spirit healers: %s", error->message);
	}
	return self->healers;
}

/* the state as "STEP;serial=N;state=S;..." (the fields of docs/online/world.org) */
static gchar *
spirit_text(
	Character   *c,
	const gchar *step
){
	g_autofree gchar *killer = NULL;
	g_autofree gchar *home_name = NULL;
	GString *text;

	killer = clean_value(c->spirit_killer);
	text = g_string_new(step);
	g_string_append_printf(text, ";serial=%u;state=%s;killer=%s", c->spirit_serial,
	                       lf_enum_to_nick(LF_TYPE_SPIRIT_STATE, (gint)c->spirit), killer);
	if (c->corpse_room != NULL)
		g_string_append_printf(text, ";corpse-room=%s;corpse=%.3f,%.3f,%.3f", c->corpse_room,
		                       c->corpse[0], c->corpse[1], c->corpse[2]);
	if (c->home_room != NULL) {
		home_name = clean_value(c->home_name);
		g_string_append_printf(text, ";home-room=%s;home=%.3f,%.3f,%.3f;home-kind=%s;home-name=%s;"
		                       "map-x=%d;map-y=%d", c->home_room, c->home[0], c->home[1], c->home[2],
		                       c->home_kind != NULL ? c->home_kind : "place", home_name,
		                       c->home_map[0], c->home_map[1]);
	}
	return g_string_free(text, FALSE);
}

static void
spirit_send(
	LfServerWorld *self,
	Character     *c,
	const gchar   *step,
	const gchar   *name,
	gint           number
){
	g_autofree gchar *text = NULL;

	text = spirit_text(c, step);
	send_event(self, c->account, LF_WORLD_EVENT_SPIRIT, (guint64)c->spirit_serial, name, text, number);
}

static void
spirit_clear_offer(Character *c)
{
	g_clear_pointer(&c->offer_from, g_free);
	g_clear_pointer(&c->offer_name, g_free);
	c->offer_until = 0;
}

static void
spirit_clear_home(Character *c)
{
	g_clear_pointer(&c->home_room, g_free);
	g_clear_pointer(&c->home_name, g_free);
	g_clear_pointer(&c->home_kind, g_free);
	memset(c->home, 0, sizeof(c->home));
	c->home_map[0] = -1;
	c->home_map[1] = -1;
}

/*
 * spirit_died:
 * The world's death of @c in @room becomes the WoW style death: the
 * corpse where the realm last had the player, the release prompt.
 */
static void
spirit_died(
	LfServerWorld *self,
	Character     *c,
	const gchar   *room,
	const gchar   *killer
){
	c->spirit = LF_SPIRIT_STATE_DEAD;
	c->spirit_serial = c->deaths;
	g_free(c->spirit_killer);
	c->spirit_killer = g_strdup(killer != NULL ? killer : "");
	g_free(c->corpse_room);
	c->corpse_room = g_strdup(room != NULL ? room : lf_server_get_player_room(self->server, c->account));
	if (!lf_server_get_player_position(self->server, c->account, c->corpse))
		memset(c->corpse, 0, sizeof(c->corpse));
	spirit_clear_home(c);
	spirit_clear_offer(c);
	c->travelling = FALSE;
	c->dirty = TRUE;
	spirit_send(self, c, "died", c->spirit_killer, 0);
}

/* the release in a dungeon: the stone with the shortest walk from the corpse */
typedef struct {
	LfServerWorld *world;
	const gchar   *key;
} SpiritPath;

static gdouble
spirit_path_length(
	const gfloat *from,
	const gfloat *to,
	gpointer      user_data
){
	SpiritPath *data;
	g_autofree gfloat *points = NULL;
	gdouble a[3];
	gdouble b[3];
	gdouble first;
	guint n;
	gboolean has_level;

	data = (SpiritPath *)user_data;
	a[0] = from[0];
	a[1] = from[1];
	a[2] = from[2];
	b[0] = to[0];
	b[1] = to[1];
	b[2] = to[2];
	points = lf_server_world_find_path(data->world, data->key, a, b, &n, &has_level);
	if (points == NULL || n == 0)
		return -1.0;
	first = sqrt(((gdouble)points[0] - a[0]) * ((gdouble)points[0] - a[0]) +
	             ((gdouble)points[2] - a[2]) * ((gdouble)points[2] - a[2]));
	return first + lf_spirit_path_points_length(points, n * 3);
}

static gboolean
spirit_release_to_stone(
	LfServerWorld *self,
	Character     *c,
	Sim           *sim
){
	g_autofree gfloat *positions = NULL;
	GArray *stones;
	SpiritPath data;
	gfloat from[3];
	gdouble length;
	gboolean has_level;
	guint n;
	guint i;
	gint index;

	stones = spirit_stones(sim);
	if (stones == NULL || stones->len < 3)
		return FALSE;
	n = stones->len / 3;
	positions = g_new(gfloat, stones->len);
	for (i = 0; i < stones->len; i++)
		positions[i] = (gfloat)g_array_index(stones, gdouble, i);
	from[0] = (gfloat)c->corpse[0];
	from[1] = (gfloat)c->corpse[1];
	from[2] = (gfloat)c->corpse[2];
	data.world = self;
	data.key = sim->key;
	has_level = sim->level != NULL && lrg_nav_level_is_baked(sim->level);
	index = lf_spirit_stone_choose(has_level ? spirit_path_length : NULL, &data, from, positions, n,
	                               &length);
	if (index < 0)
		return FALSE;
	g_free(c->home_room);
	c->home_room = g_strdup(sim->key);
	for (i = 0; i < 3; i++)
		c->home[i] = g_array_index(stones, gdouble, (guint)index * 3 + i);
	g_free(c->home_name);
	c->home_name = g_strdup(index == 0 ? "the entrance stone" : "a resurrection stone");
	g_free(c->home_kind);
	c->home_kind = g_strdup("stone");
	return TRUE;
}

/* elsewhere: the healer nearest the corpse's map pixel */
static gboolean
spirit_release_to_healer(
	LfServerWorld *self,
	Character     *c
){
	const LfSpiritHealer *healer;
	GPtrArray *healers;
	gint map_x;
	gint map_y;

	healers = spirit_healers(self);
	if (healers == NULL || healers->len == 0 || c->corpse_room == NULL ||
	    !lf_online_room_key_parse(c->corpse_room, NULL, &map_x, &map_y) ||
	    g_str_has_prefix(c->corpse_room, "interior:custom:"))
		return FALSE;
	healer = lf_spirit_healer_choose(healers, NULL, map_x, map_y, NULL, NULL);
	if (healer == NULL)
		return FALSE;
	g_free(c->home_room);
	c->home_room = g_strdup_printf("exterior:%d,%d", healer->map_x, healer->map_y);
	memset(c->home, 0, sizeof(c->home));
	c->home_map[0] = healer->map_x;
	c->home_map[1] = healer->map_y;
	g_free(c->home_name);
	c->home_name = g_strdup(healer->name);
	g_free(c->home_kind);
	c->home_kind = g_strdup("healer");
	return TRUE;
}

static void
spirit_release(
	LfServerWorld *self,
	Character     *c
){
	g_autofree gchar *body = NULL;
	g_autofree gchar *name = NULL;
	g_autoptr(GVariant) receipt = NULL;
	Sim *sim;

	sim = c->corpse_room != NULL ? (Sim *)g_hash_table_lookup(self->sims, c->corpse_room) : NULL;
	spirit_clear_home(c);
	if (!(spirit_room_is_dungeon(c->corpse_room) && spirit_release_to_stone(self, c, sim)) &&
	    !spirit_release_to_healer(self, c)) {
		/* a map without healers, or none at all: the room's start */
		g_free(c->home_room);
		c->home_room = g_strdup(c->corpse_room);
		if (sim != NULL)
			memcpy(c->home, sim->spawn, sizeof(c->home));
		else
			memcpy(c->home, c->corpse, sizeof(c->home));
		g_free(c->home_name);
		c->home_name = g_strdup("the place of the dead");
		g_free(c->home_kind);
		c->home_kind = g_strdup("place");
	}
	c->spirit = LF_SPIRIT_STATE_GHOST;
	c->dirty = TRUE;
	/* the ghost stands at a stone or the room's start at once; a healer
	 * is reached by the client's own journey to its map pixel */
	if (g_strcmp0(c->home_kind, "healer") != 0 &&
	    g_strcmp0(lf_server_get_player_room(self->server, c->account), c->home_room) == 0)
		lf_server_teleport_player(self->server, c->account, c->home[0], c->home[1], c->home[2]);
	name = clean_value(c->home_name);
	body = g_strdup_printf("account=%s;serial=%u;room=%s;kind=%s;name=%s;x=%.3f;y=%.3f;z=%.3f;"
	                       "map-x=%d;map-y=%d", c->account, c->spirit_serial, c->home_room, c->home_kind,
	                       name, c->home[0], c->home[1], c->home[2], c->home_map[0], c->home_map[1]);
	receipt = issue_receipt(self, c, "spirit-release", body);
	send_receipt(self, c, receipt);
	spirit_send(self, c, "released", c->home_name, 0);
	character_save(self, c);
}

/* every attribute the sickness lowers, at least 1 */
static guint8
character_attribute(
	LfServerWorld *self,
	Character     *c,
	guint          i
){
	gint value;

	value = (gint)c->attributes[i];
	if (c->sick_until != 0 && now_unix(self) < c->sick_until)
		value -= (gint)c->sick_attributes;
	return (guint8)CLAMP(value, 1, 100);
}

/* the healer's wear on every worn realm item the realm can read */
static guint
spirit_wear(
	LfServerWorld *self,
	Character     *c,
	guint          percent
){
	guint worn;
	guint i;

	worn = 0;
	for (i = 0; self->templates != NULL && percent > 0 && i < c->items->len; i++) {
		g_autoptr(LfItem) item = NULL;
		Item *stored;
		gint loss;
		gint condition;

		stored = (Item *)g_ptr_array_index(c->items, i);
		if (!character_wears(c, stored->id))
			continue;
		item = lf_server_combat_item_from_state(self->templates, stored->state);
		if (item == NULL || lf_item_get_max_condition(item) <= 0)
			continue;
		loss = MAX(lf_item_get_max_condition(item) * (gint)percent / 100, 1);
		condition = lf_item_get_condition(item);
		/* worn down, never broken by the resurrection itself */
		lf_item_set_condition(item, MAX(condition - loss, MIN(condition, 1)));
		g_bytes_unref(stored->state);
		stored->state = lf_server_combat_item_state(item);
		worn++;
	}
	return worn;
}

/*
 * spirit_rise:
 * @c rises (@how "corpse", "healer" or "offer") at @at (NULL: where it
 * stands) in its room: the health, the penalties of a healer, the
 * signed receipt, the answer kept for a repeated request.
 */
static void
spirit_rise(
	LfServerWorld *self,
	Character     *c,
	const gchar   *how,
	const gdouble *at
){
	g_autofree gchar *body = NULL;
	g_autoptr(GVariant) receipt = NULL;
	guint percent;
	guint durability;
	guint sickness;
	guint attributes;
	guint worn;

	percent = lf_server_config_get_death_spirit_health(config(self));
	durability = 0;
	sickness = 0;
	attributes = 0;
	if (g_strcmp0(how, "healer") == 0) {
		durability = lf_server_config_get_death_spirit_durability_loss(config(self));
		sickness = lf_server_config_get_death_spirit_sickness_seconds(config(self));
		attributes = lf_server_config_get_death_spirit_sickness_attributes(config(self));
	}

	/* --- alive: the realm's own vitals --- */
	c->dead = FALSE;
	c->pvp_dead = FALSE;
	c->spirit = LF_SPIRIT_STATE_ALIVE;
	c->health = MAX(c->max_health * percent / 100, 1u);
	c->magicka = c->max_magicka * percent / 100;
	if (c->body != NULL)
		lf_effect_manager_clear(lf_entity_get_effects(c->body));
	worn = spirit_wear(self, c, durability);
	if (sickness > 0 && attributes > 0) {
		c->sick_until = now_unix(self) + (gint64)sickness;
		c->sick_attributes = attributes;
	}
	c->body_stale = TRUE;
	if (at != NULL)
		lf_server_teleport_player(self->server, c->account, at[0], at[1], at[2]);

	/* --- signed, and kept for a repeated request --- */
	body = g_strdup_printf("account=%s;serial=%u;how=%s;health=%u;durability=%u;worn=%u;sickness=%u;"
	                       "attributes=%u", c->account, c->spirit_serial, how, percent, durability, worn,
	                       sickness, attributes);
	receipt = issue_receipt(self, c, "spirit-resurrect", body);
	g_free(c->risen);
	c->risen = g_strdup_printf("risen;serial=%u;state=alive;how=%s;health=%u;durability=%u;sickness=%u;"
	                           "attributes=%u", c->spirit_serial, how, percent, durability, sickness,
	                           attributes);
	c->risen_serial = c->spirit_serial;
	g_clear_pointer(&c->corpse_room, g_free);
	spirit_clear_home(c);
	spirit_clear_offer(c);
	c->dirty = TRUE;
	send_receipt(self, c, receipt);
	send_event(self, c->account, LF_WORLD_EVENT_SPIRIT, (guint64)c->spirit_serial, how, c->risen,
	           (gint)c->health);
	send_character(self, c);
	character_save(self, c);
}

/* whether @c's step names the death that runs (or the one just risen from) */
static gboolean
spirit_serial_ok(
	LfServerWorld *self,
	Character     *c,
	guint          serial
){
	if (serial == c->spirit_serial)
		return TRUE;
	refuse(self, c->account, "that death is over");
	return FALSE;
}

/* a request done already is answered with the same answer (exactly once) */
static gboolean
spirit_repeated(
	LfServerWorld *self,
	Character     *c,
	const gchar   *request,
	guint          serial
){
	if (c->spirit == LF_SPIRIT_STATE_ALIVE && c->risen != NULL && serial == c->risen_serial &&
	    g_strcmp0(request, "release") != 0 && g_strcmp0(request, "decline") != 0) {
		send_event(self, c->account, LF_WORLD_EVENT_SPIRIT, (guint64)serial, "", c->risen,
		           (gint)c->health);
		return TRUE;
	}
	if (g_strcmp0(request, "release") == 0 && serial == c->spirit_serial &&
	    (c->spirit == LF_SPIRIT_STATE_GHOST ||
	     (c->spirit == LF_SPIRIT_STATE_ALIVE && serial == c->risen_serial && c->risen != NULL))) {
		if (c->spirit == LF_SPIRIT_STATE_GHOST)
			spirit_send(self, c, "released", c->home_name, 0);
		else
			send_event(self, c->account, LF_WORLD_EVENT_SPIRIT, (guint64)serial, "", c->risen,
			           (gint)c->health);
		return TRUE;
	}
	return FALSE;
}

/* the offer of @c to resurrect the dead player @target */
static void
spirit_offer(
	LfServerWorld *self,
	Character     *c,
	guint64        target
){
	const gchar *account;
	const gchar *room;
	Character *dead;
	gdouble here[3];
	guint seconds;

	if (c->dead) {
		refuse(self, c->account, "the dead cannot raise the dead");
		return;
	}
	account = target != 0 ? lf_server_find_player_by_entity(self->server, target) : NULL;
	dead = account != NULL ? character_get(self, account) : NULL;
	/* no target: the nearest body of the room within reach */
	if (target == 0 && lf_server_get_player_position(self->server, c->account, here)) {
		GHashTableIter iter;
		gpointer value;
		gdouble best;

		best = lf_server_config_get_death_spirit_corpse_radius(config(self));
		room = lf_server_get_player_room(self->server, c->account);
		g_hash_table_iter_init(&iter, self->characters);
		while (g_hash_table_iter_next(&iter, NULL, &value)) {
			Character *other;

			other = (Character *)value;
			if (other == c || !other->online || other->spirit == LF_SPIRIT_STATE_ALIVE ||
			    g_strcmp0(other->corpse_room, room) != 0 || spirit_distance(here, other->corpse) > best)
				continue;
			best = spirit_distance(here, other->corpse);
			dead = other;
		}
	}
	if (dead == NULL || dead == c || dead->spirit == LF_SPIRIT_STATE_ALIVE) {
		refuse(self, c->account, "nobody dead to raise there");
		return;
	}
	room = lf_server_get_player_room(self->server, c->account);
	if (g_strcmp0(room, dead->corpse_room) != 0 ||
	    !lf_server_get_player_position(self->server, c->account, here) ||
	    spirit_distance(here, dead->corpse) > lf_server_config_get_death_spirit_corpse_radius(config(self))) {
		refuse(self, c->account, "stand by the body to raise it");
		return;
	}
	seconds = lf_server_config_get_death_spirit_offer_seconds(config(self));
	g_free(dead->offer_from);
	dead->offer_from = g_strdup(c->account);
	g_free(dead->offer_name);
	dead->offer_name = g_strdup(lf_server_get_player_display_name(self->server, c->account));
	dead->offer_until = seconds > 0 ? now_unix(self) + (gint64)seconds : 0;
	dead->dirty = TRUE;
	spirit_send(self, dead, "offer", dead->offer_name, (gint)seconds);
	send_event(self, c->account, LF_WORLD_EVENT_SPIRIT, (guint64)dead->spirit_serial, dead->name,
	           "offered", (gint)seconds);
}

/* M19 instances: a ghost goes back into the instance its corpse lies in */
static void
spirit_rejoin(
	LfServerWorld *self,
	Character     *c
){
	g_autofree gchar *text = NULL;
	const gchar *instance;

	if (c->spirit != LF_SPIRIT_STATE_GHOST || c->corpse_room == NULL ||
	    lf_online_room_key_get_instance(c->corpse_room) == NULL) {
		refuse(self, c->account, "your corpse lies in no instance");
		return;
	}
	instance = lf_server_get_finder(self->server) != NULL
	           ? lf_server_finder_get_instance_room(lf_server_get_finder(self->server), c->account) : NULL;
	if (g_strcmp0(instance, c->corpse_room) != 0) {
		refuse(self, c->account, "That place is gone");
		return;
	}
	text = g_strdup_printf("rejoin;serial=%u;room=%s", c->spirit_serial, c->corpse_room);
	send_event(self, c->account, LF_WORLD_EVENT_SPIRIT, (guint64)c->spirit_serial, NULL, text, 0);
}

/* the "spirit" world action */
static void
act_spirit(
	LfServerWorld *self,
	Character     *c,
	guint64        target,
	const gchar   *request,
	guint          serial
){
	const gchar *room;
	gdouble here[3];
	gboolean placed;

	if (!spirit_enabled(self) && c->spirit == LF_SPIRIT_STATE_ALIVE) {
		refuse(self, c->account, "death on this realm is not a ghost's");
		return;
	}
	if (g_strcmp0(request, "offer") == 0) {
		spirit_offer(self, c, target);
		return;
	}
	if (g_strcmp0(request, "state") == 0) {
		if (c->spirit != LF_SPIRIT_STATE_ALIVE)
			spirit_send(self, c, "state", c->spirit_killer, 0);
		return;
	}
	if (g_strcmp0(request, "rejoin") == 0) {
		spirit_rejoin(self, c);
		return;
	}
	if (spirit_repeated(self, c, request, serial))
		return;
	if (c->spirit == LF_SPIRIT_STATE_ALIVE) {
		refuse(self, c->account, "you are not dead");
		return;
	}
	if (!spirit_serial_ok(self, c, serial))
		return;
	room = lf_server_get_player_room(self->server, c->account);
	placed = lf_server_get_player_position(self->server, c->account, here);

	if (g_strcmp0(request, "release") == 0) {
		if (c->spirit != LF_SPIRIT_STATE_DEAD) {
			refuse(self, c->account, "there is no spirit to release");
			return;
		}
		spirit_release(self, c);
		return;
	}
	if (g_strcmp0(request, "decline") == 0) {
		if (c->offer_from != NULL)
			send_event(self, c->offer_from, LF_WORLD_EVENT_SPIRIT, (guint64)c->spirit_serial, c->name,
			           "declined", 0);
		spirit_clear_offer(c);
		c->dirty = TRUE;
		spirit_send(self, c, "declined", NULL, 0);
		return;
	}
	if (g_strcmp0(request, "accept") == 0) {
		if (c->offer_from == NULL || (c->offer_until != 0 && now_unix(self) >= c->offer_until)) {
			spirit_clear_offer(c);
			refuse(self, c->account, "nobody offers to resurrect you");
			return;
		}
		/* the dead rise at their corpse, a ghost where it stands */
		spirit_rise(self, c, "offer", c->spirit == LF_SPIRIT_STATE_DEAD &&
		            g_strcmp0(room, c->corpse_room) == 0 ? c->corpse : NULL);
		return;
	}
	if (c->spirit != LF_SPIRIT_STATE_GHOST) {
		refuse(self, c->account, "release your spirit first");
		return;
	}
	if (g_strcmp0(request, "corpse") == 0) {
		if (!placed || g_strcmp0(room, c->corpse_room) != 0 ||
		    spirit_distance(here, c->corpse) > lf_server_config_get_death_spirit_corpse_radius(config(self))) {
			refuse(self, c->account, "your corpse is too far away");
			return;
		}
		spirit_rise(self, c, "corpse", c->corpse);
		return;
	}
	if (g_strcmp0(request, "healer") == 0) {
		gdouble reach;
		gboolean ok;

		reach = lf_server_config_get_death_spirit_healer_reach(config(self));
		ok = FALSE;
		if (g_strcmp0(c->home_kind, "healer") == 0)
			/* the healer stands at the arrival of its map pixel (the client's frame) */
			ok = g_strcmp0(room, c->home_room) == 0;
		else if (placed && g_strcmp0(room, c->home_room) == 0 && spirit_distance(here, c->home) <= reach)
			ok = TRUE;
		if (!ok && placed && room != NULL) {
			GArray *stones;
			guint i;

			/* any stone of the room the ghost stands at */
			stones = spirit_stones((Sim *)g_hash_table_lookup(self->sims, room));
			for (i = 0; stones != NULL && i * 3 + 2 < stones->len && !ok; i++)
				ok = spirit_distance(here, &g_array_index(stones, gdouble, i * 3)) <= reach;
		}
		if (!ok) {
			refuse(self, c->account, "you are not at a spirit healer");
			return;
		}
		spirit_rise(self, c, "healer", NULL);
		return;
	}
	refuse(self, c->account, "no such step");
}

/*
 * spirit_tick:
 * Once a second: offers run out, the sickness ends, the players of a
 * dungeon room hear its stones when they come in, and the living light
 * checkpoint stones as they walk.
 */
static void
spirit_tick(
	LfServerWorld *self,
	gdouble        step
){
	GHashTableIter iter;
	gpointer value;
	gint64 now;

	self->spirit_clock += step;
	if (self->spirit_clock < SPIRIT_TICK)
		return;
	self->spirit_clock = 0.0;
	now = now_unix(self);
	g_hash_table_iter_init(&iter, self->characters);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Character *c;
		const gchar *room;
		Sim *sim;
		GArray *stones;
		gdouble here[3];
		gdouble nearest;
		guint i;

		c = (Character *)value;
		if (!c->online)
			continue;
		if (c->offer_from != NULL && c->offer_until != 0 && now >= c->offer_until) {
			spirit_clear_offer(c);
			c->dirty = TRUE;
			spirit_send(self, c, "declined", NULL, 0);
		}
		if (c->sick_until != 0 && now >= c->sick_until) {
			c->sick_until = 0;
			c->sick_attributes = 0;
			c->body_stale = TRUE;
			c->dirty = TRUE;
			send_event(self, c->account, LF_WORLD_EVENT_SPIRIT, (guint64)c->spirit_serial, NULL,
			           "well;state=alive", 0);
		}
		if (!spirit_enabled(self))
			continue;
		room = lf_server_get_player_room(self->server, c->account);
		sim = room != NULL ? (Sim *)g_hash_table_lookup(self->sims, room) : NULL;
		stones = spirit_stones(sim);
		if (stones == NULL)
			continue;
		if (g_strcmp0(c->spirit_room, room) != 0) {
			g_free(c->spirit_room);
			c->spirit_room = g_strdup(room);
			spirit_send_stones(self, sim, c->account);
		}
		if (c->dead || stones->len / 3 >= SPIRIT_MAX_STONES ||
		    !lf_server_get_player_position(self->server, c->account, here))
			continue;
		nearest = G_MAXDOUBLE;
		for (i = 0; i * 3 + 2 < stones->len; i++)
			nearest = MIN(nearest, spirit_distance(here, &g_array_index(stones, gdouble, i * 3)));
		if (nearest > SPIRIT_CHECKPOINT_SPACING) {
			g_array_append_vals(stones, here, 3);
			spirit_send_stones(self, sim, NULL);
		}
	}
}

/* the "spirit" section of the character record (v1) */
static GVariant *
character_spirit(Character *c)
{
	GVariantDict dict;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "state", "s", lf_enum_to_nick(LF_TYPE_SPIRIT_STATE, (gint)c->spirit));
	g_variant_dict_insert(&dict, "serial", "u", (guint32)c->spirit_serial);
	g_variant_dict_insert(&dict, "killer", "s", c->spirit_killer != NULL ? c->spirit_killer : "");
	g_variant_dict_insert(&dict, "corpse", "(sddd)", c->corpse_room != NULL ? c->corpse_room : "",
	                      c->corpse[0], c->corpse[1], c->corpse[2]);
	g_variant_dict_insert(&dict, "home", "(sddd)", c->home_room != NULL ? c->home_room : "",
	                      c->home[0], c->home[1], c->home[2]);
	g_variant_dict_insert(&dict, "home-map", "(ii)", (gint32)c->home_map[0], (gint32)c->home_map[1]);
	g_variant_dict_insert(&dict, "home-name", "s", c->home_name != NULL ? c->home_name : "");
	g_variant_dict_insert(&dict, "home-kind", "s", c->home_kind != NULL ? c->home_kind : "");
	g_variant_dict_insert(&dict, "offer-from", "s", c->offer_from != NULL ? c->offer_from : "");
	g_variant_dict_insert(&dict, "offer-name", "s", c->offer_name != NULL ? c->offer_name : "");
	g_variant_dict_insert(&dict, "offer-until", "x", (gint64)c->offer_until);
	g_variant_dict_insert(&dict, "sick-until", "x", (gint64)c->sick_until);
	g_variant_dict_insert(&dict, "sick-attributes", "u", (guint32)c->sick_attributes);
	g_variant_dict_insert(&dict, "risen-serial", "u", (guint32)c->risen_serial);
	g_variant_dict_insert(&dict, "risen", "s", c->risen != NULL ? c->risen : "");
	return g_variant_dict_end(&dict);
}

static gboolean
spirit_room_ok(const gchar *room)
{
	return room[0] == '\0' || lf_online_room_key_parse(room, NULL, NULL, NULL);
}

/*
 * character_load_spirit:
 * Reads the "spirit" section of a stored character record.  A record
 * without it (written before the gaps unit G5) holds a living
 * character; a broken one is skipped whole (the character lives, a
 * warning is logged): it costs the death, never the character.
 */
static gboolean
character_load_spirit(
	Character  *c,
	GVariant   *record,
	GError    **error
){
	g_autoptr(GVariant) spirit = NULL;
	const gchar *state;
	const gchar *killer;
	const gchar *corpse_room;
	const gchar *home_room;
	const gchar *home_name;
	const gchar *home_kind;
	const gchar *offer_from;
	const gchar *offer_name;
	const gchar *risen;
	gdouble corpse[3];
	gdouble home[3];
	gint32 map[2];
	gint64 offer_until;
	gint64 sick_until;
	guint32 sick_attributes;
	guint32 serial;
	guint32 risen_serial;
	gint value;

	spirit = g_variant_lookup_value(record, "spirit", G_VARIANT_TYPE_VARDICT);
	if (spirit == NULL)
		return TRUE;
	if (!g_variant_lookup(spirit, "state", "&s", &state) ||
	    !g_variant_lookup(spirit, "serial", "u", &serial) ||
	    !g_variant_lookup(spirit, "killer", "&s", &killer) ||
	    !g_variant_lookup(spirit, "corpse", "(&sddd)", &corpse_room, &corpse[0], &corpse[1], &corpse[2]) ||
	    !g_variant_lookup(spirit, "home", "(&sddd)", &home_room, &home[0], &home[1], &home[2]) ||
	    !g_variant_lookup(spirit, "home-map", "(ii)", &map[0], &map[1]) ||
	    !g_variant_lookup(spirit, "home-name", "&s", &home_name) ||
	    !g_variant_lookup(spirit, "home-kind", "&s", &home_kind) ||
	    !g_variant_lookup(spirit, "offer-from", "&s", &offer_from) ||
	    !g_variant_lookup(spirit, "offer-name", "&s", &offer_name) ||
	    !g_variant_lookup(spirit, "offer-until", "x", &offer_until) ||
	    !g_variant_lookup(spirit, "sick-until", "x", &sick_until) ||
	    !g_variant_lookup(spirit, "sick-attributes", "u", &sick_attributes) ||
	    !g_variant_lookup(spirit, "risen-serial", "u", &risen_serial) ||
	    !g_variant_lookup(spirit, "risen", "&s", &risen)) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, "spirit section: a field is missing");
		return FALSE;
	}
	if (!lf_enum_from_nick(LF_TYPE_SPIRIT_STATE, state, &value) || !spirit_room_ok(corpse_room) ||
	    !spirit_room_ok(home_room) || !isfinite(corpse[0]) || !isfinite(corpse[1]) || !isfinite(corpse[2]) ||
	    !isfinite(home[0]) || !isfinite(home[1]) || !isfinite(home[2]) || sick_attributes > 50 ||
	    (value != (gint)LF_SPIRIT_STATE_ALIVE && corpse_room[0] == '\0') ||
	    (value == (gint)LF_SPIRIT_STATE_GHOST && home_room[0] == '\0') ||
	    (home_kind[0] != '\0' && g_strcmp0(home_kind, "stone") != 0 && g_strcmp0(home_kind, "healer") != 0 &&
	     g_strcmp0(home_kind, "place") != 0)) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, "spirit section: a field is out of range");
		return FALSE;
	}
	c->spirit = (LfSpiritState)value;
	c->spirit_serial = serial;
	c->spirit_killer = g_strdup(killer);
	c->corpse_room = corpse_room[0] != '\0' ? g_strdup(corpse_room) : NULL;
	memcpy(c->corpse, corpse, sizeof(corpse));
	c->home_room = home_room[0] != '\0' ? g_strdup(home_room) : NULL;
	memcpy(c->home, home, sizeof(home));
	c->home_map[0] = map[0];
	c->home_map[1] = map[1];
	c->home_name = home_name[0] != '\0' ? g_strdup(home_name) : NULL;
	c->home_kind = home_kind[0] != '\0' ? g_strdup(home_kind) : NULL;
	c->offer_from = offer_from[0] != '\0' ? g_strdup(offer_from) : NULL;
	c->offer_name = offer_name[0] != '\0' ? g_strdup(offer_name) : NULL;
	c->offer_until = offer_until;
	c->sick_until = sick_until;
	c->sick_attributes = sick_attributes;
	c->risen_serial = risen_serial;
	c->risen = risen[0] != '\0' ? g_strdup(risen) : NULL;
	/* the dead stay dead across a log-out and a restart */
	if (c->spirit != LF_SPIRIT_STATE_ALIVE) {
		c->dead = TRUE;
		c->health = 0;
	}
	return TRUE;
}

GVariant *
lf_server_world_get_spirit(
	LfServerWorld *self,
	const gchar   *account
){
	Character *c;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), NULL);

	c = account != NULL ? character_get(self, account) : NULL;
	return c != NULL ? g_variant_ref_sink(character_spirit(c)) : NULL;
}

gboolean
lf_server_world_holds_corpse(
	LfServerWorld  *self,
	const gchar    *key,
	const gchar   **out_account
){
	GHashTableIter iter;
	gpointer value;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);

	if (out_account != NULL)
		*out_account = NULL;
	if (key == NULL)
		return FALSE;
	g_hash_table_iter_init(&iter, self->characters);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Character *c;

		c = (Character *)value;
		if (c->spirit != LF_SPIRIT_STATE_ALIVE && g_strcmp0(c->corpse_room, key) == 0) {
			if (out_account != NULL)
				*out_account = c->account;
			return TRUE;
		}
	}
	return FALSE;
}

gboolean
lf_server_world_add_stone(
	LfServerWorld *self,
	const gchar   *key,
	const gdouble *position
){
	GArray *stones;
	Sim *sim;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);
	g_return_val_if_fail(position != NULL, FALSE);

	sim = key != NULL ? (Sim *)g_hash_table_lookup(self->sims, key) : NULL;
	stones = spirit_stones(sim);
	if (stones == NULL || stones->len / 3 >= SPIRIT_MAX_STONES || !isfinite(position[0]) ||
	    !isfinite(position[1]) || !isfinite(position[2]))
		return FALSE;
	g_array_append_vals(stones, position, 3);
	spirit_send_stones(self, sim, NULL);
	return TRUE;
}

guint64
lf_server_world_get_door_entity(
	LfServerWorld *self,
	const gchar   *key,
	guint32        id
){
	Door *door;
	Sim *sim;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), 0);

	sim = key != NULL ? (Sim *)g_hash_table_lookup(self->sims, key) : NULL;
	door = sim != NULL ? (Door *)g_hash_table_lookup(sim->doors, GUINT_TO_POINTER(id)) : NULL;
	return door != NULL ? door->entity : 0;
}

GArray *
lf_server_world_get_stones(
	LfServerWorld *self,
	const gchar   *key
){
	GArray *stones;
	GArray *out;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), NULL);

	stones = spirit_stones(key != NULL ? (Sim *)g_hash_table_lookup(self->sims, key) : NULL);
	if (stones == NULL)
		return NULL;
	out = g_array_sized_new(FALSE, FALSE, sizeof(gdouble), stones->len);
	g_array_append_vals(out, stones->data, stones->len);
	return out;
}

/* ------------------------------------------------------------------ */
/* Online journeys                                                    */

/*
 * The realm's time never skips, so a fast journey online is a wait in
 * real time (travel-wait-per-hour for every game hour of the trip, at
 * most travel-wait-max) where the player stands; moving, a foe that
 * fights the player or death end it.  When the wait is over the player
 * is told "arrived" and the game makes the journey itself without
 * moving the realm clock.  Everybody else in the room hears that the
 * player set out.
 */
static void
travel_stop(
	LfServerWorld *self,
	Character     *c,
	const gchar   *why
){
	GHashTableIter iter;
	gpointer value;

	if (!c->travelling)
		return;
	c->travelling = FALSE;
	g_clear_pointer(&c->travel_name, g_free);
	g_clear_pointer(&c->travel_leader, g_free);
	send_event(self, c->account, LF_WORLD_EVENT_TRAVELLING, 0, NULL, why, 0);

	/* U19.1: a leader's journey that ends early ends the party's */
	g_hash_table_iter_init(&iter, self->characters);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Character *other;

		other = (Character *)value;
		if (other->travelling && g_strcmp0(other->travel_leader, c->account) == 0)
			travel_stop(self, other, "leader");
	}
}

/*
 * U19.1 party travel: a group's leader who sets out takes the members
 * who stand near (the same room, within group-range), are not on a
 * journey, alive and out of combat.  They wait with the leader (their
 * own moves, a foe or death end only their part), and arrive when the
 * leader arrives; the leader giving up ends the party's journey.  A
 * member is told "travelling" with the leader's name as its text, so
 * its game knows the journey is the party's.  Bots are not characters
 * here: LfServerBots follows the "travelled" signal.
 */
static void
party_travel(
	LfServerWorld *self,
	Character     *leader,
	gdouble        wait
){
	g_auto(GStrv) members = NULL;
	const gchar *room;
	const gchar *display;
	LfTravelPlan plan;
	gdouble range;
	guint i;

	if (g_strcmp0(lf_server_groups_get_leader(lf_server_get_groups(self->server), leader->account),
	              leader->account) != 0)
		return;
	members = lf_server_groups_list_members(lf_server_get_groups(self->server), leader->account);
	room = lf_server_get_player_room(self->server, leader->account);
	display = lf_server_get_player_display_name(self->server, leader->account);
	range = lf_server_config_get_group_range(config(self));
	for (i = 0; members != NULL && members[i] != NULL; i++) {
		Character *c;
		gdouble at[3];

		if (g_strcmp0(members[i], leader->account) == 0 || lf_server_account_is_bot(members[i]))
			continue;
		c = character_get(self, members[i]);
		if (c == NULL || !c->online || c->dead || c->travelling ||
		    g_strcmp0(lf_server_get_player_room(self->server, c->account), room) != 0 ||
		    !lf_server_get_player_position(self->server, c->account, at) ||
		    distance(at, leader->travel_at) > range || in_combat(self, c))
			continue;
		/* the member pays its own way: the same journey, its own price */
		plan = leader->travel_plan;
		if ((guint)MAX(plan.total_cost, 0) > c->gold) {
			refuse(self, c->account, "you do not have enough gold to travel with your party");
			continue;
		}
		if (c->resting) {
			c->resting = FALSE;
			send_event(self, c->account, LF_WORLD_EVENT_RESTING, 0, NULL, "travel", 0);
		}
		c->travelling = TRUE;
		/* the member's own count never ends it: the leader's arrival does */
		c->travel_left = G_MAXDOUBLE;
		c->travel_target = leader->travel_target;
		c->travel_plan = plan;
		g_free(c->travel_name);
		c->travel_name = g_strdup(leader->travel_name);
		g_free(c->travel_leader);
		c->travel_leader = g_strdup(leader->account);
		memcpy(c->travel_at, at, sizeof(at));
		send_event(self, c->account, LF_WORLD_EVENT_TRAVELLING, c->travel_target, c->travel_name,
		           display != NULL ? display : leader->account, (gint)MAX(ceil(wait), 1.0));
	}
}

/*
 * plan_journey:
 * The journey from @from to @to as the server sees it.  With the map
 * (lf_server_world_set_maps()): the classic plan (lf_travel_plan_compute()
 * with the request's speed, inn and ship choices; the realm knows no
 * horse, cart, owned ship or guild benefit of the player, so none
 * apply), its minutes and price.  Without it the client's minutes must
 * be at least what the distance allows at the quickest pace (25 minutes
 * a pixel: a reckless crossing by ship) and nothing is charged.
 */
/*
 * act_ship:
 * G1 (U17.1): the game's owned ship comes to the realm character once
 * (like the import: the realm takes the game's word within its bounds,
 * the receipt "ship" signs it); a guest keeps nothing, a second time is
 * refused.
 */
static void
act_ship(
	LfServerWorld *self,
	Character     *c,
	guint          owned
){
	g_autoptr(GVariant) receipt = NULL;
	g_autofree gchar *body = NULL;

	if (c->guest) {
		refuse(self, c->account, "guests have no realm character: log in with an account");
		return;
	}
	if (c->ship_imported > 0) {
		refuse(self, c->account, "your ship was brought over already");
		return;
	}
	c->owns_ship = owned != 0;
	c->ship_imported = now_unix(self);
	body = g_strdup_printf("account=%s;ship=%u", c->account, owned != 0 ? 1u : 0u);
	receipt = issue_receipt(self, c, "ship", body);
	character_save(self, c);
	send_receipt(self, c, receipt);
	send_event(self, c->account, LF_WORLD_EVENT_IMPORTED, 0, "ship", NULL, owned != 0 ? 1 : 0);
}

/*
 * character_transport:
 * G1 (U17.1): the horse and the small cart the realm character holds
 * (its realm items, an import brings the game's; read with the server's
 * own templates, so a client cannot claim one it does not hold): the
 * classic plan then rides or drives, as the game's own does.
 */
static void
character_transport(
	LfServerWorld   *self,
	Character       *c,
	LfTravelOptions *options
){
	guint i;

	if (c == NULL || self->templates == NULL)
		return;
	for (i = 0; i < c->items->len; i++) {
		g_autoptr(GVariant) state = NULL;
		g_autoptr(LfItem) parsed = NULL;
		Item *item;

		item = (Item *)g_ptr_array_index(c->items, i);
		if (item->state == NULL || g_bytes_get_size(item->state) == 0)
			continue;
		state = g_variant_ref_sink(g_variant_new_from_bytes(G_VARIANT_TYPE_VARDICT, item->state, FALSE));
		if (!g_variant_is_normal_form(state))
			continue;
		parsed = lf_item_new_from_state(self->templates, state, NULL);
		if (parsed == NULL || lf_item_get_group(parsed) != LF_ITEM_GROUP_TRANSPORTATION)
			continue;
		if (lf_item_get_group_index(parsed) == TRANSPORT_HORSE)
			options->has_horse = TRUE;
		else if (lf_item_get_group_index(parsed) == TRANSPORT_CART)
			options->has_cart = TRUE;
	}
}

/*
 * guilds_of:
 * G1 (U17.1): the thin adapter to the realm character's guilds, a(sus)
 * (guild, rank, title): G4's lf_server_world_get_guilds() (the "guilds"
 * section, the gaps pass G4), whose stand-in on this branch has none.
 */
static GVariant *
guilds_of(
	LfServerWorld *self,
	Character     *c
){
	return lf_server_world_get_guilds(self, c->account);
}

void
lf_server_world_journey_options(
	LfServerWorld   *self,
	const gchar     *account,
	gint             from_x,
	gint             from_y,
	LfTravelOptions *options
){
	g_autoptr(GVariant) guilds = NULL;
	Character *c;

	g_return_if_fail(LF_IS_SERVER_WORLD(self));
	g_return_if_fail(options != NULL);

	c = account != NULL ? (Character *)g_hash_table_lookup(self->characters, account) : NULL;
	if (c == NULL)
		return;
	character_transport(self, c, options);
	/* G1 (U17.1): the ship the character brought */
	if (c->owns_ship)
		options->has_ship = TRUE;
	/* G1 (U17.1): the guilds' benefits: free passage, free rooms */
	guilds = guilds_of(self, c);
	if (guilds != NULL && self->guild_travel != NULL)
		(void)self->guild_travel(guilds, self->maps != NULL ? lf_maps_file_get_region_for_map_pixel(self->maps,
		                                                                                         from_x, from_y)
		                                                     : -1,
		                         options, -1, self->guild_travel_data);
}

void
lf_server_world_set_guild_travel_func(
	LfServerWorld           *self,
	LfServerGuildTravelFunc  func,
	gpointer                 user_data,
	GDestroyNotify           destroy
){
	g_return_if_fail(LF_IS_SERVER_WORLD(self));

	if (self->guild_travel_destroy != NULL)
		self->guild_travel_destroy(self->guild_travel_data);
	self->guild_travel = func;
	self->guild_travel_data = user_data;
	self->guild_travel_destroy = destroy;
}

static gboolean
plan_journey(
	LfServerWorld *self,
	Character     *c,
	gint           from_x,
	gint           from_y,
	gint           to_x,
	gint           to_y,
	guint          claimed,
	guint          flags,
	LfTravelPlan  *plan
){
	LfTravelOptions options;

	lf_travel_options_init(&options);
	options.speed_cautious = (flags & LF_WORLD_TRAVEL_CAUTIOUS) != 0;
	options.sleep_inn = (flags & LF_WORLD_TRAVEL_INN) != 0;
	options.travel_ship = (flags & LF_WORLD_TRAVEL_SHIP) != 0;
	lf_server_world_journey_options(self, c->account, from_x, from_y, &options);
	if (self->maps != NULL) {
		g_autoptr(GVariant) guilds = NULL;

		lf_travel_plan_compute(self->maps, from_x, from_y, to_x, to_y, &options, plan);
		/* G1 (U17.1): a temple's members travel faster (Akatosh's), then repriced */
		guilds = guilds_of(self, c);
		if (plan->minutes > 0 && guilds != NULL && self->guild_travel != NULL) {
			gint minutes;

			minutes = self->guild_travel(guilds, lf_maps_file_get_region_for_map_pixel(self->maps, from_x, from_y),
			                             NULL, plan->minutes, self->guild_travel_data);
			if (minutes > 0 && minutes != plan->minutes) {
				plan->minutes = minutes;
				plan->days = lf_travel_time_days(minutes);
				lf_travel_time_calculate_cost(minutes, plan->ocean_pixels, &options, &plan->pieces_cost,
				                              &plan->total_cost);
			}
		}
		return plan->minutes > 0;
	}
	memset(plan, 0, sizeof(*plan));
	plan->from_x = from_x;
	plan->from_y = from_y;
	plan->to_x = to_x;
	plan->to_y = to_y;
	plan->options = options;
	plan->minutes = (gint)claimed;
	plan->days = lf_travel_time_days(plan->minutes);
	return claimed >= 25u * (guint)MAX(ABS(to_x - from_x), ABS(to_y - from_y)) && claimed > 0;
}

static void
act_travel(
	LfServerWorld *self,
	Character     *c,
	guint64        target,
	const gchar   *destination,
	guint          number
){
	LfOnlineSpaceKind kind;
	LfTravelPlan plan;
	gdouble at[3];
	gdouble wait;
	const gchar *room;
	gint from_x;
	gint from_y;
	gint to_x;
	gint to_y;

	if (c->travelling) {
		refuse(self, c->account, "you are already on your way");
		return;
	}
	if ((number >> 8) == 0 || (number >> 8) > LF_WORLD_TRAVEL_MAX_MINUTES ||
	    (target >> 32) >= (guint64)LF_WORLD_MAP_WIDTH ||
	    (target & 0xffffffffu) >= (guint64)LF_WORLD_MAP_HEIGHT) {
		refuse(self, c->account, "no such journey");
		return;
	}
	/* the travel map's rules: outside, no foe at the player's throat */
	room = lf_server_get_player_room(self->server, c->account);
	if (room == NULL || !lf_server_get_player_position(self->server, c->account, at)) {
		refuse(self, c->account, "enter a place first");
		return;
	}
	if (!lf_online_room_key_parse(room, &kind, &from_x, &from_y) || kind != LF_ONLINE_SPACE_EXTERIOR) {
		refuse(self, c->account, "you can only set out from outside");
		return;
	}
	if (in_combat(self, c)) {
		refuse(self, c->account, "you cannot travel with enemies near");
		return;
	}
	to_x = lf_world_travel_target_get_x(target);
	to_y = lf_world_travel_target_get_y(target);
	if (!plan_journey(self, c, from_x, from_y, to_x, to_y, number >> 8, number & 0xffu, &plan)) {
		refuse(self, c->account, "no such journey");
		return;
	}
	/* the price is the realm's, charged on arrival: refused when short now */
	if ((guint)MAX(plan.total_cost, 0) > c->gold) {
		refuse(self, c->account, "you do not have enough gold for the journey");
		return;
	}
	if (c->resting) {
		c->resting = FALSE;
		send_event(self, c->account, LF_WORLD_EVENT_RESTING, 0, NULL, "travel", 0);
	}
	wait = (gdouble)plan.minutes / 60.0 * lf_server_config_get_travel_wait_per_hour(config(self));
	wait = MIN(wait, lf_server_config_get_travel_wait_max(config(self)));
	c->travelling = TRUE;
	c->travel_left = wait;
	c->travel_target = target;
	c->travel_plan = plan;
	g_free(c->travel_name);
	c->travel_name = g_strdup(destination != NULL && destination[0] != '\0' ? destination : "?");
	memcpy(c->travel_at, at, sizeof(at));
	/* the number is whole seconds, at least 1 while there is a wait */
	send_event(self, c->account, LF_WORLD_EVENT_TRAVELLING, target, c->travel_name, NULL,
	           (gint)MAX(ceil(wait), 1.0));
	broadcast_room(self, room, LF_WORLD_EVENT_DEPARTED, 0,
	               lf_server_get_player_display_name(self->server, c->account),
	               c->travel_name, 0, c->account);
	/* U19.1: the party near the leader comes along */
	party_travel(self, c, wait);
}

/*
 * arrive:
 * The wait is over: the server decides the journey (the ambush roll of
 * lf_encounters_roll_travel_interruption() with the server's dice when
 * travel-encounters is on and the map is known), charges the price to
 * the realm character with a "travel" receipt, and tells the player
 * (journey, then arrived) so the game makes exactly this journey.
 * U19.1: @forced is the ambush point of the party's leader for a member
 * on its journey (-1: none), ARRIVE_ROLL to roll; the point used is
 * returned (-1: none), so the party is cut short where its leader is.
 */
#define ARRIVE_ROLL (-2)

static gint
arrive_at(
	LfServerWorld *self,
	Character     *c,
	gint           forced
){
	g_autoptr(GVariant) receipt = NULL;
	g_autofree gchar *body = NULL;
	g_autofree gchar *name = NULL;
	g_autofree gchar *clean = NULL;
	LfTravelPlan *plan;
	gboolean interrupted;
	gint point;
	guint64 arrival;
	guint cost;
	gint minutes;
	gint x;
	gint y;

	plan = &c->travel_plan;
	c->travelling = FALSE;
	name = g_steal_pointer(&c->travel_name);
	cost = (guint)MAX(plan->total_cost, 0);
	if (cost > c->gold) {
		/* the gold went elsewhere while waiting: nothing happens */
		send_event(self, c->account, LF_WORLD_EVENT_TRAVELLING, 0, NULL, "gold", 0);
		return forced >= 0 ? forced : -1;
	}
	interrupted = FALSE;
	minutes = plan->minutes;
	x = plan->to_x;
	y = plan->to_y;
	point = -1;
	if (self->maps != NULL && forced >= 0) {
		/* the party's leader was ambushed there: the party with it */
		point = forced;
		interrupted = TRUE;
		minutes = lf_travel_plan_get_point(plan, self->maps, point, &x, &y);
	} else if (self->maps != NULL && forced == ARRIVE_ROLL &&
	           lf_server_config_get_travel_encounters(config(self))) {
		gint at;

		if (lf_encounters_roll_travel_interruption(plan, self->maps, self->random, &at)) {
			interrupted = TRUE;
			point = at;
			minutes = lf_travel_plan_get_point(plan, self->maps, at, &x, &y);
		}
	}
	arrival = lf_world_travel_target(x, y);
	/* G1 (U16.1): the game arrives there in a moment, wherever the pixel puts it */
	c->arrival_x = x;
	c->arrival_y = y;
	c->arrival_until_us = now_us(self) + 60 * G_USEC_PER_SEC;
	c->gold -= cost;
	c->dirty = TRUE;
	clean = clean_value(name);
	body = g_strdup_printf("account=%s;from=%d,%d;to=%d,%d;arrival=%d,%d;minutes=%d;gold=%u;"
	                       "interrupted=%d;destination=%s", c->account, plan->from_x, plan->from_y,
	                       plan->to_x, plan->to_y, x, y, minutes, cost, interrupted ? 1 : 0, clean);
	receipt = issue_receipt(self, c, "travel", body);
	character_save(self, c);
	lf_server_send_to(self->server, c->account, LF_ONLINE_OPCODE_JOURNEY,
	               g_variant_new("(ttsuub)", c->travel_target, arrival, name, (guint32)minutes,
	                             (guint32)cost, interrupted));
	send_receipt(self, c, receipt);
	send_event(self, c->account, LF_WORLD_EVENT_ARRIVED, arrival, name,
	           interrupted ? "interrupted" : NULL, minutes);
	send_character(self, c);
	return point;
}

static void
arrive(
	LfServerWorld *self,
	Character     *c
){
	GHashTableIter iter;
	gpointer value;
	guint64 target;
	gint point;

	target = c->travel_target;
	point = arrive_at(self, c, ARRIVE_ROLL);

	/* U19.1: the members on the leader's journey arrive with the leader */
	g_hash_table_iter_init(&iter, self->characters);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Character *other;

		other = (Character *)value;
		if (!other->travelling || g_strcmp0(other->travel_leader, c->account) != 0)
			continue;
		g_clear_pointer(&other->travel_leader, g_free);
		arrive_at(self, other, point);
	}
	g_signal_emit(self, signals[SIGNAL_TRAVELLED], 0, c->account, target);
}

static void
travel_tick(
	LfServerWorld *self,
	Character     *c,
	gdouble        step
){
	gdouble at[3];

	if (!c->travelling)
		return;
	if (c->dead) {
		travel_stop(self, c, "died");
		return;
	}
	if (!lf_server_get_player_position(self->server, c->account, at) ||
	    distance(at, c->travel_at) > REST_MOVE) {
		travel_stop(self, c, "moved");
		return;
	}
	if (in_combat(self, c)) {
		travel_stop(self, c, "attacked");
		return;
	}
	if (c->travel_leader != NULL)
		return;
	c->travel_left -= step;
	if (c->travel_left > 1.0e-9)
		return;
	arrive(self, c);
}

/* ------------------------------------------------------------------ */
/* Cloud saves                                                        */

/*
 * A cloud save is a whole save file of the game, kept compressed: the
 * account's cloud record ("cloud" v2: slots aa{sv} of slot s, saved x,
 * character s, format u, size u, parts u, generation t) names it, its
 * bytes are in "cloud-part" records (at most LF_SERVER_CLOUD_PART each,
 * written in one transaction with the cloud record; a v1 slot converted
 * keeps its bytes inline until it is written again).  It is checked and converted with the
 * game's own save steps (lf_save_upgrade_directory() on a private copy)
 * when it is stored and again whenever it is fetched, so a save stored
 * by an older server reaches the player in this server's format; a save
 * that cannot be converted is refused and the stored one is never
 * dropped.
 */

/* removes every file of @dir, then @dir */
static void
remove_dir(const gchar *dir)
{
	g_autoptr(GDir) handle = NULL;
	const gchar *name;

	handle = g_dir_open(dir, 0, NULL);
	while (handle != NULL && (name = g_dir_read_name(handle)) != NULL) {
		g_autofree gchar *path = g_build_filename(dir, name, NULL);

		g_unlink(path);
	}
	g_rmdir(dir);
}

/*
 * cloud_convert:
 * @file: a save file's bytes
 * The file converted to this build's save format (unchanged when it is
 * current), with its slot information and the steps applied.
 */
static GBytes *
cloud_convert(
	GBytes          *file,
	const gchar     *slot,
	gchar          **character,
	guint           *format,
	guint           *steps,
	GError         **error
){
	g_autoptr(GPtrArray) results = NULL;
	g_autoptr(GPtrArray) infos = NULL;
	g_autoptr(GError) local = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *name = NULL;
	gchar *contents;
	gsize length;
	LfSaveUpgradeResult *result;
	GBytes *out;
	guint i;

	dir = g_dir_make_tmp("lf-cloud-XXXXXX", error);
	if (dir == NULL)
		return NULL;
	name = g_strconcat(slot, ".yaml", NULL);
	path = g_build_filename(dir, name, NULL);
	if (!g_file_set_contents(path, (const gchar *)g_bytes_get_data(file, NULL),
	                         (gssize)g_bytes_get_size(file), error)) {
		remove_dir(dir);
		return NULL;
	}
	if (!lf_save_upgrade_directory(dir, &results, &local) || results == NULL ||
	    results->len != 1) {
		result = results != NULL && results->len == 1
		         ? (LfSaveUpgradeResult *)g_ptr_array_index(results, 0) : NULL;
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not a save the realm can read: %s",
		            result != NULL && result->message != NULL ? result->message
		            : local != NULL ? local->message : "no save");
		remove_dir(dir);
		return NULL;
	}
	result = (LfSaveUpgradeResult *)g_ptr_array_index(results, 0);
	if (steps != NULL)
		*steps = result->steps;
	infos = lf_save_game_list_directory(dir, error);
	if (infos == NULL || infos->len == 0) {
		if (infos != NULL)
			g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not a save");
		remove_dir(dir);
		return NULL;
	}
	for (i = 0; i < infos->len; i++) {
		LfSaveSlotInfo *info;

		info = (LfSaveSlotInfo *)g_ptr_array_index(infos, i);
		if (g_strcmp0(info->slot, slot) != 0)
			continue;
		if (character != NULL)
			*character = g_strdup(info->character_name != NULL ? info->character_name : "");
		if (format != NULL)
			*format = info->format_version;
	}
	if (!g_file_get_contents(path, &contents, &length, error)) {
		remove_dir(dir);
		return NULL;
	}
	remove_dir(dir);
	out = g_bytes_new_take(contents, length);
	return out;
}

/* the account's cloud slots (aa{sv}), an empty list without a record */
static GVariant *
load_cloud(
	LfServerWorld  *self,
	const gchar    *account,
	GError        **error
){
	g_autoptr(GVariant) record = NULL;
	g_autoptr(GVariant) cloud = NULL;
	g_autoptr(GError) local = NULL;
	GVariant *slots;

	record = lf_server_store_load_record(lf_server_get_store(self->server), LF_SERVER_RECORD_CLOUD,
	                                     account, &local);
	if (record == NULL) {
		if (!g_error_matches(local, LF_ERROR, LF_ERROR_NOT_FOUND)) {
			g_propagate_error(error, g_steal_pointer(&local));
			return NULL;
		}
		return g_variant_ref_sink(g_variant_new_array(G_VARIANT_TYPE_VARDICT, NULL, 0));
	}
	cloud = g_variant_lookup_value(record, "cloud", G_VARIANT_TYPE_VARDICT);
	slots = cloud != NULL ? g_variant_lookup_value(cloud, "slots", G_VARIANT_TYPE("aa{sv}")) : NULL;
	if (slots == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "a cloud record without its slots");
		return NULL;
	}
	return slots;
}

/* the name of part @n of a slot's save */
static gchar *
part_name(
	const gchar *account,
	const gchar *slot,
	guint64      generation,
	guint        n
){
	return g_strdup_printf("%s/%s/%" G_GUINT64_FORMAT "/%u", account, slot, generation, n);
}

/* the "part" section of @data (taken; the result is floating) */
static GVariant *
part_sections(GBytes *data)
{
	g_autoptr(GBytes) owned = data;
	GVariantDict part;
	GVariantDict sections;

	g_variant_dict_init(&part, NULL);
	g_variant_dict_insert_value(&part, "data", g_variant_new_from_bytes(G_VARIANT_TYPE_BYTESTRING,
	                                                                    owned, TRUE));
	g_variant_dict_init(&sections, NULL);
	g_variant_dict_insert_value(&sections, "part", g_variant_dict_end(&part));
	return g_variant_dict_end(&sections);
}

/* a slot's stored save (compressed): inline (a converted v1 slot) or its parts */
static GBytes *
read_slot(
	LfServerWorld  *self,
	const gchar    *account,
	GVariant       *entry,
	GError        **error
){
	g_autoptr(GByteArray) gathered = NULL;
	g_autoptr(GVariant) inline_data = NULL;
	const gchar *slot;
	guint64 generation;
	guint32 parts;
	guint32 size;
	guint i;

	if (!g_variant_lookup(entry, "slot", "&s", &slot) ||
	    !g_variant_lookup(entry, "parts", "u", &parts) ||
	    !g_variant_lookup(entry, "generation", "t", &generation) ||
	    !g_variant_lookup(entry, "size", "u", &size)) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, "a damaged cloud slot");
		return NULL;
	}
	if (parts == 0) {
		inline_data = g_variant_lookup_value(entry, "data", G_VARIANT_TYPE_BYTESTRING);
		if (inline_data == NULL || g_variant_get_size(inline_data) == 0) {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, "a cloud slot without data");
			return NULL;
		}
		return g_variant_get_data_as_bytes(inline_data);
	}
	gathered = g_byte_array_new();
	for (i = 0; i < parts; i++) {
		g_autoptr(GVariant) record = NULL;
		g_autoptr(GVariant) part = NULL;
		g_autoptr(GVariant) data = NULL;
		g_autofree gchar *name = NULL;

		name = part_name(account, slot, generation, i);
		record = lf_server_store_load_record(lf_server_get_store(self->server),
		                                     LF_SERVER_RECORD_CLOUD_PART, name, error);
		if (record == NULL)
			return NULL;
		part = g_variant_lookup_value(record, "part", G_VARIANT_TYPE_VARDICT);
		data = part != NULL ? g_variant_lookup_value(part, "data", G_VARIANT_TYPE_BYTESTRING) : NULL;
		if (data == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "cloud part %s is damaged", name);
			return NULL;
		}
		g_byte_array_append(gathered, (const guint8 *)g_variant_get_data(data),
		                    (guint)g_variant_get_size(data));
	}
	if (gathered->len != size) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, "a cloud save lost a part");
		return NULL;
	}
	return g_byte_array_free_to_bytes(g_steal_pointer(&gathered));
}

/*
 * write_slots:
 * One transaction: the cloud record with @slots (@entry, when given, is
 * the slot of @packed and goes in last), the parts of @packed under a new
 * generation, and empty parts over the old ones of @old (a replaced or
 * deleted slot).  All or nothing: a failure leaves the stored saves as
 * they were.
 */
static gboolean
write_slots(
	LfServerWorld  *self,
	const gchar    *account,
	GVariant       *slots,
	const gchar    *slot,
	gint64          saved,
	const gchar    *character,
	guint           format,
	GBytes         *packed,
	GVariant       *old,
	GError        **error
){
	g_autoptr(GPtrArray) names = NULL;
	g_autoptr(GArray) kinds = NULL;
	g_autoptr(GPtrArray) sections = NULL;
	g_autoptr(GBytes) empty = NULL;
	GVariantBuilder next;
	GVariantDict cloud;
	GVariantDict outer;
	GVariantIter iter;
	GVariant *entry;
	LfServerRecordKind kind;
	guint64 generation;
	guint32 parts;
	guint i;

	names = g_ptr_array_new_with_free_func(g_free);
	kinds = g_array_new(FALSE, FALSE, sizeof(LfServerRecordKind));
	sections = g_ptr_array_new();
	empty = g_bytes_new_static("", 0);

	g_variant_builder_init(&next, G_VARIANT_TYPE("aa{sv}"));
	g_variant_iter_init(&iter, slots);
	while ((entry = g_variant_iter_next_value(&iter)) != NULL) {
		g_variant_builder_add_value(&next, entry);
		g_variant_unref(entry);
	}
	if (packed != NULL) {
		GVariantDict d;
		gsize size;

		/* a new generation: the parts never overwrite the old ones in use */
		generation = (guint64)g_get_real_time();
		size = g_bytes_get_size(packed);
		parts = (guint32)((size + LF_SERVER_CLOUD_PART - 1) / LF_SERVER_CLOUD_PART);
		for (i = 0; i < parts; i++) {
			gsize offset;

			offset = (gsize)i * LF_SERVER_CLOUD_PART;
			kind = LF_SERVER_RECORD_CLOUD_PART;
			g_array_append_val(kinds, kind);
			g_ptr_array_add(names, part_name(account, slot, generation, i));
			g_ptr_array_add(sections, part_sections(g_bytes_new_from_bytes(
				packed, offset, MIN(size - offset, LF_SERVER_CLOUD_PART))));
		}
		g_variant_dict_init(&d, NULL);
		g_variant_dict_insert(&d, "slot", "s", slot);
		g_variant_dict_insert(&d, "saved", "x", saved);
		g_variant_dict_insert(&d, "character", "s", character != NULL ? character : "");
		g_variant_dict_insert(&d, "format", "u", (guint32)format);
		g_variant_dict_insert(&d, "parts", "u", parts);
		g_variant_dict_insert(&d, "generation", "t", generation);
		g_variant_dict_insert(&d, "size", "u", (guint32)size);
		g_variant_builder_add_value(&next, g_variant_dict_end(&d));
	}
	/* the old parts are emptied (the store keeps no deletions) */
	if (old != NULL && g_variant_lookup(old, "parts", "u", &parts) && parts > 0 &&
	    g_variant_lookup(old, "generation", "t", &generation)) {
		const gchar *old_slot;

		(void)g_variant_lookup(old, "slot", "&s", &old_slot);
		for (i = 0; i < parts; i++) {
			kind = LF_SERVER_RECORD_CLOUD_PART;
			g_array_append_val(kinds, kind);
			g_ptr_array_add(names, part_name(account, old_slot, generation, i));
			g_ptr_array_add(sections, part_sections(g_bytes_ref(empty)));
		}
	}
	g_variant_dict_init(&cloud, NULL);
	g_variant_dict_insert_value(&cloud, "slots", g_variant_builder_end(&next));
	g_variant_dict_init(&outer, NULL);
	g_variant_dict_insert_value(&outer, "cloud", g_variant_dict_end(&cloud));
	kind = LF_SERVER_RECORD_CLOUD;
	g_array_append_val(kinds, kind);
	g_ptr_array_add(names, g_strdup(account));
	g_ptr_array_add(sections, g_variant_dict_end(&outer));
	return lf_server_store_save_records(lf_server_get_store(self->server), names->len,
	                                    (const LfServerRecordKind *)(gpointer)kinds->data,
	                                    (const gchar * const *)names->pdata,
	                                    (GVariant * const *)sections->pdata, error);
}

static void
send_cloud_list(
	LfServerWorld *self,
	Character     *c,
	GVariant      *slots
){
	GVariantBuilder list;
	GVariantIter iter;
	GVariant *entry;

	g_variant_builder_init(&list, G_VARIANT_TYPE("a(sxsuu)"));
	g_variant_iter_init(&iter, slots);
	while ((entry = g_variant_iter_next_value(&iter)) != NULL) {
		g_autoptr(GVariant) owned = entry;
		const gchar *slot;
		const gchar *character;
		gint64 saved;
		guint32 format;
		guint32 size;

		if (!g_variant_lookup(owned, "slot", "&s", &slot) ||
		    !g_variant_lookup(owned, "saved", "x", &saved) ||
		    !g_variant_lookup(owned, "character", "&s", &character) ||
		    !g_variant_lookup(owned, "format", "u", &format) ||
		    !g_variant_lookup(owned, "size", "u", &size))
			continue;
		g_variant_builder_add(&list, "(sxsuu)", slot, saved, character, format, size);
	}
	lf_server_send_to(self->server, c->account, LF_ONLINE_OPCODE_CLOUD_LIST,
	               g_variant_new("(@a(sxsuu))", g_variant_builder_end(&list)));
}

/* the slots without @slot (floating), and (optional) the entry of @slot */
static GVariant *
cloud_without(
	GVariant     *slots,
	const gchar  *slot,
	GVariant    **found
){
	GVariantBuilder kept;
	GVariantIter iter;
	GVariant *entry;

	g_variant_builder_init(&kept, G_VARIANT_TYPE("aa{sv}"));
	g_variant_iter_init(&iter, slots);
	while ((entry = g_variant_iter_next_value(&iter)) != NULL) {
		const gchar *name;

		if (g_variant_lookup(entry, "slot", "&s", &name) && g_strcmp0(name, slot) == 0) {
			if (found != NULL && *found == NULL)
				*found = g_variant_ref(entry);
		} else {
			g_variant_builder_add_value(&kept, entry);
		}
		g_variant_unref(entry);
	}
	return g_variant_builder_end(&kept);
}

/* sends @packed as cloud-save chunks, in order on the player's one stream */
static void
send_cloud_save(
	LfServerWorld *self,
	Character     *c,
	const gchar   *slot,
	gint64         saved,
	GBytes        *packed
){
	gsize size;
	guint32 chunks;
	guint32 i;

	size = g_bytes_get_size(packed);
	chunks = (guint32)((size + LF_WORLD_CLOUD_CHUNK - 1) / LF_WORLD_CLOUD_CHUNK);
	for (i = 0; i < chunks; i++) {
		g_autoptr(GBytes) chunk = NULL;
		gsize offset;

		offset = (gsize)i * LF_WORLD_CLOUD_CHUNK;
		chunk = g_bytes_new_from_bytes(packed, offset, MIN(size - offset, LF_WORLD_CLOUD_CHUNK));
		lf_server_send_to(self->server, c->account, LF_ONLINE_OPCODE_CLOUD_SAVE,
		               g_variant_new("(sxuu@ay)", slot, saved, i, chunks,
		                             g_variant_new_from_bytes(G_VARIANT_TYPE_BYTESTRING, chunk,
		                                                      TRUE)));
	}
}

static void
cloud_put(
	LfServerWorld *self,
	Character     *c,
	GVariant      *slots,
	const gchar   *slot,
	GBytes        *packed
){
	g_autoptr(GBytes) file = NULL;
	g_autoptr(GBytes) converted = NULL;
	g_autoptr(GBytes) repacked = NULL;
	g_autoptr(GVariant) old = NULL;
	g_autoptr(GVariant) kept = NULL;
	g_autoptr(GVariant) receipt = NULL;
	g_autoptr(GVariant) after = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *character = NULL;
	g_autofree gchar *body = NULL;
	g_autofree gchar *digest = NULL;
	guint format;

	file = lf_world_cloud_decompress(packed, LF_WORLD_CLOUD_RAW_LIMIT, &error);
	if (file == NULL) {
		refuse(self, c->account, error->message);
		return;
	}
	format = 0;
	converted = cloud_convert(file, slot, &character, &format, NULL, &error);
	if (converted == NULL) {
		refuse(self, c->account, error->message);
		return;
	}
	repacked = lf_world_cloud_compress(converted, &error);
	if (repacked == NULL || g_bytes_get_size(repacked) > LF_WORLD_CLOUD_LIMIT) {
		refuse(self, c->account, "the save is too large for the realm");
		return;
	}
	kept = g_variant_ref_sink(cloud_without(slots, slot, &old));
	if (old == NULL && g_variant_n_children(kept) >= lf_server_config_get_cloud_slots(config(self))) {
		refuse(self, c->account, "your cloud slots are full: delete one first");
		return;
	}
	if (!write_slots(self, c->account, kept, slot, now_unix(self),
	                 character != NULL ? character : "", format, repacked, old, &error)) {
		g_warning("online server: cloud save of %s: %s", c->account, error->message);
		refuse(self, c->account, "the realm could not store the save");
		return;
	}
	digest = g_compute_checksum_for_bytes(G_CHECKSUM_SHA256, converted);
	body = g_strdup_printf("account=%s;slot=%s;bytes=%" G_GSIZE_FORMAT ";sha256=%s",
	                       c->account, slot, g_bytes_get_size(converted), digest);
	receipt = issue_receipt(self, c, "cloud-save", body);
	character_save(self, c);
	send_receipt(self, c, receipt);
	send_event(self, c->account, LF_WORLD_EVENT_CLOUD, 0, slot, "saved",
	           (gint)g_bytes_get_size(repacked));
	after = load_cloud(self, c->account, NULL);
	if (after != NULL)
		send_cloud_list(self, c, after);
}

static void
cloud_get(
	LfServerWorld *self,
	Character     *c,
	GVariant      *slots,
	const gchar   *slot
){
	g_autoptr(GVariant) found = NULL;
	g_autoptr(GVariant) kept = NULL;
	g_autoptr(GBytes) packed = NULL;
	g_autoptr(GBytes) file = NULL;
	g_autoptr(GBytes) converted = NULL;
	g_autoptr(GBytes) repacked = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *character = NULL;
	gint64 saved;
	guint32 parts;
	guint format;
	guint steps;

	kept = g_variant_ref_sink(cloud_without(slots, slot, &found));
	if (found == NULL) {
		refuse(self, c->account, "no such cloud save");
		return;
	}
	packed = g_variant_lookup(found, "saved", "x", &saved) ? read_slot(self, c->account, found, &error)
	                                                      : NULL;
	file = packed != NULL ? lf_world_cloud_decompress(packed, LF_WORLD_CLOUD_RAW_LIMIT, &error)
	                      : NULL;
	/* converted on read: a save an older server stored reaches the player
	 * in this server's format; one that cannot be converted is kept */
	steps = 0;
	format = 0;
	converted = file != NULL ? cloud_convert(file, slot, &character, &format, &steps, &error) : NULL;
	if (converted == NULL) {
		g_warning("online server: cloud save %s of %s: %s", slot, c->account, error->message);
		refuse(self, c->account, "that cloud save cannot be read or converted by this realm");
		return;
	}
	if (!g_variant_lookup(found, "parts", "u", &parts))
		parts = 0;
	repacked = steps > 0 ? lf_world_cloud_compress(converted, &error) : g_bytes_ref(packed);
	if (repacked == NULL || g_bytes_get_size(repacked) > LF_WORLD_CLOUD_LIMIT) {
		refuse(self, c->account, "that cloud save is too large to send");
		return;
	}
	/* a converted save (or a v1 inline one) is written back as parts */
	if ((steps > 0 || parts == 0) &&
	    !write_slots(self, c->account, kept, slot, saved, character != NULL ? character : "", format,
	                 repacked, found, &error))
		g_warning("online server: cloud save %s of %s: %s", slot, c->account, error->message);
	send_cloud_save(self, c, slot, saved, repacked);
}

static void
handle_cloud(
	LfServerWorld *self,
	Character     *c,
	GVariant      *payload
){
	g_autoptr(GVariant) slots = NULL;
	g_autoptr(GVariant) data = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GBytes) whole = NULL;
	const gchar *slot;
	guint32 index;
	guint32 count;
	guint8 op;

	g_variant_get(payload, "(y&suu@ay)", &op, &slot, &index, &count, &data);
	if (c->guest) {
		refuse(self, c->account, "guests have no cloud saves");
		return;
	}
	if (lf_server_config_get_cloud_slots(config(self)) == 0) {
		refuse(self, c->account, "this realm keeps no cloud saves");
		return;
	}
	/* a put arrives in chunks, in order: gather them, act on the last */
	if (op == LF_WORLD_CLOUD_PUT) {
		if (index == 0) {
			g_clear_pointer(&c->upload, g_byte_array_unref);
			c->upload = g_byte_array_new();
			g_free(c->upload_slot);
			c->upload_slot = g_strdup(slot);
			c->upload_next = 0;
		}
		if (c->upload == NULL || index != c->upload_next || g_strcmp0(slot, c->upload_slot) != 0 ||
		    c->upload->len + g_variant_get_size(data) > LF_WORLD_CLOUD_LIMIT) {
			g_clear_pointer(&c->upload, g_byte_array_unref);
			refuse(self, c->account, "the save arrived out of order: send it again");
			return;
		}
		g_byte_array_append(c->upload, (const guint8 *)g_variant_get_data(data),
		                    (guint)g_variant_get_size(data));
		c->upload_next++;
		if (c->upload_next < count)
			return;
		whole = g_byte_array_free_to_bytes(g_steal_pointer(&c->upload));
	}
	slots = load_cloud(self, c->account, &error);
	if (slots == NULL) {
		/* a record the server cannot read is never replaced */
		g_warning("online server: cloud saves of %s: %s", c->account, error->message);
		refuse(self, c->account, "your cloud saves cannot be read now");
		return;
	}
	switch ((LfWorldCloudOp)op) {
	case LF_WORLD_CLOUD_PUT:
		cloud_put(self, c, slots, slot, whole);
		break;
	case LF_WORLD_CLOUD_GET:
		cloud_get(self, c, slots, slot);
		break;
	case LF_WORLD_CLOUD_DELETE: {
		g_autoptr(GVariant) found = NULL;
		g_autoptr(GVariant) kept = NULL;

		kept = g_variant_ref_sink(cloud_without(slots, slot, &found));
		if (found == NULL) {
			refuse(self, c->account, "no such cloud save");
			return;
		}
		if (!write_slots(self, c->account, kept, NULL, 0, NULL, 0, NULL, found, &error)) {
			g_warning("online server: cloud save of %s: %s", c->account, error->message);
			refuse(self, c->account, "the realm could not delete the save");
			return;
		}
		send_event(self, c->account, LF_WORLD_EVENT_CLOUD, 0, slot, "deleted", 0);
		send_cloud_list(self, c, kept);
		break;
	}
	case LF_WORLD_CLOUD_LIST:
	default:
		send_cloud_list(self, c, slots);
		break;
	}
}

/* ------------------------------------------------------------------ */
/* Import                                                             */

/*
 * The offline character a client brings is checked in full: once per
 * account, never for guests, every number within bounds a real
 * character can reach, every item a well formed state whose value is
 * what the item says (with the server's own data: an item that parses,
 * its name and value taken from the parsed item).  Anything wrong
 * refuses the whole import; nothing changes.
 */
static void
handle_import(
	LfServerWorld *self,
	Character     *c,
	GVariant      *payload
){
	g_autoptr(GVariant) attributes = NULL;
	g_autoptr(GVariant) skills = NULL;
	g_autoptr(GVariant) items = NULL;
	g_autoptr(GPtrArray) imported = NULL;
	g_autofree gchar *body = NULL;
	g_autofree gchar *clean = NULL;
	g_autoptr(GVariant) receipt = NULL;
	const gchar *name;
	const gchar *class_name;
	guint32 level;
	guint32 health;
	guint32 max_health;
	guint32 gold;
	const guint8 *attrs;
	const guint8 *skill_values;
	gsize n_attrs;
	gsize n_skills;
	GVariantIter iter;
	const gchar *item_name;
	guint8 tier;
	guint32 value;
	GVariant *state;
	guint i;

	if (c->guest) {
		refuse(self, c->account, "guests have no realm character: log in with an account");
		return;
	}
	if (c->imported) {
		refuse(self, c->account, "a character was imported into this account already");
		return;
	}
	g_variant_get(payload, "(&s&suuuu@ay@ay@a(syuay))", &name, &class_name, &level, &health,
	              &max_health, &gold, &attributes, &skills, &items);
	attrs = (const guint8 *)g_variant_get_fixed_array(attributes, &n_attrs, 1);
	skill_values = (const guint8 *)g_variant_get_fixed_array(skills, &n_skills, 1);
	if (n_skills != LF_WORLD_SKILLS) {
		refuse(self, c->account, "the character is not one the game can make");
		return;
	}
	for (i = 0; i < LF_WORLD_SKILLS; i++) {
		if (skill_values[i] < 1 || skill_values[i] > 100) {
			refuse(self, c->account, "a skill is out of range");
			return;
		}
	}
	if (name[0] == '\0' || level < 1 || level > IMPORT_MAX_LEVEL || max_health < 1 ||
	    max_health > 50 + level * 30 || health > max_health || gold > IMPORT_MAX_GOLD ||
	    n_attrs != LF_WORLD_ATTRIBUTES) {
		refuse(self, c->account, "the character is not one the game can make");
		return;
	}
	for (i = 0; i < LF_WORLD_ATTRIBUTES; i++) {
		if (attrs[i] < 1 || attrs[i] > 100) {
			refuse(self, c->account, "an attribute is out of range");
			return;
		}
	}

	imported = g_ptr_array_new_with_free_func(item_free);
	g_variant_iter_init(&iter, items);
	while (g_variant_iter_next(&iter, "(&syu@ay)", &item_name, &tier, &value, &state)) {
		g_autoptr(GVariant) owned = state;
		g_autoptr(GVariant) dict = NULL;
		g_autoptr(GBytes) bytes = NULL;
		gint32 stated;

		bytes = g_variant_get_data_as_bytes(owned);
		dict = g_variant_ref_sink(g_variant_new_from_bytes(G_VARIANT_TYPE_VARDICT, bytes, FALSE));
		if (!g_variant_is_normal_form(dict) || !g_variant_lookup(dict, "value", "i", &stated) ||
		    stated < 0 || stated > IMPORT_MAX_ITEM_VALUE || (guint32)stated != value) {
			refuse(self, c->account, "an item is damaged or not what it claims");
			return;
		}
		if (self->templates != NULL) {
			g_autoptr(LfItem) parsed = NULL;
			g_autoptr(GError) error = NULL;
			g_autofree gchar *parsed_name = NULL;

			/* with the server's data the item must be one the game makes */
			parsed = lf_item_new_from_state(self->templates, dict, &error);
			if (parsed == NULL) {
				refuse(self, c->account, "an item is not one the game can make");
				return;
			}
			parsed_name = lf_item_get_name(parsed);
			g_ptr_array_add(imported, item_new(0, parsed_name,
			                                   (guint8)lf_item_get_tier(parsed),
			                                   (guint32)MAX(lf_item_get_value(parsed), 0), bytes));
		} else {
			g_ptr_array_add(imported, item_new(0, item_name, tier, value, bytes));
		}
	}

	/* everything checked: the character becomes the realm character */
	g_free(c->name);
	c->name = g_strdup(name);
	g_free(c->class_name);
	c->class_name = g_strdup(class_name);
	c->level = level;
	c->max_health = max_health;
	c->health = MAX(health, 1u);
	c->gold = MIN((guint)c->gold + gold, LF_WORLD_MAX_GOLD);
	memcpy(c->attributes, attrs, LF_WORLD_ATTRIBUTES);
	memcpy(c->skills, skill_values, LF_WORLD_SKILLS);
	c->imported = TRUE;
	for (i = 0; i < imported->len; i++) {
		Item *item;

		item = (Item *)g_ptr_array_index(imported, i);
		item->id = self->next_item++;
		g_ptr_array_add(c->items, item_new(item->id, item->name, item->tier, item->value,
		                                   item->state));
	}
	clean = clean_value(name);
	body = g_strdup_printf("account=%s;name=%s;level=%u;gold=%u;items=%u", c->account, clean,
	                       level, gold, imported->len);
	receipt = issue_receipt(self, c, "import", body);
	character_save(self, c);
	send_receipt(self, c, receipt);
	send_event(self, c->account, LF_WORLD_EVENT_IMPORTED, 0, c->name, NULL, (gint)imported->len);
	send_character(self, c);
}

/*
 * handle_guilds:
 * The gaps unit (G4): the offline character's guild memberships and
 * ranks, imported into the realm character once per layout version
 * (LF_WORLD_GUILDS_VERSION): a guest has none to keep, a layout no newer
 * than the one stored is refused, every field is bounded and clean.  The
 * realm only shows them (plates, inspect cards); it never derives a
 * guild's privileges from them.
 */
static void
handle_guilds(
	LfServerWorld *self,
	Character     *c,
	GVariant      *payload
){
	g_autoptr(GVariant) entries = NULL;
	g_autofree gchar *body = NULL;
	g_autoptr(GVariant) receipt = NULL;
	GVariantIter iter;
	const gchar *name;
	const gchar *title;
	guint32 version;
	guint32 rank;

	if (c->guest) {
		refuse(self, c->account, "guests have no realm character: log in with an account");
		return;
	}
	g_variant_get(payload, "(u@a(sus))", &version, &entries);
	if (version == 0 || version > LF_WORLD_GUILDS_VERSION) {
		refuse(self, c->account, "the realm does not read guilds of that layout");
		return;
	}
	if (version <= c->guilds_version) {
		refuse(self, c->account, "your guilds were brought over already");
		return;
	}
	if (g_variant_n_children(entries) > LF_WORLD_MAX_GUILDS) {
		refuse(self, c->account, "too many guilds");
		return;
	}
	g_variant_iter_init(&iter, entries);
	while (g_variant_iter_next(&iter, "(&su&s)", &name, &rank, &title)) {
		if (name[0] == '\0' || !lf_online_text_is_clean(name, LF_WORLD_MAX_GUILD_TEXT) ||
		    !lf_online_text_is_clean(title, LF_WORLD_MAX_GUILD_TEXT) || rank > LF_WORLD_MAX_GUILD_RANK) {
			refuse(self, c->account, "a guild is not one the game can make");
			return;
		}
	}
	g_clear_pointer(&c->guilds, g_variant_unref);
	if (g_variant_n_children(entries) > 0)
		c->guilds = g_variant_ref(entries);
	c->guilds_version = version;
	body = g_strdup_printf("account=%s;guilds=%u;version=%u", c->account,
	                       (guint)g_variant_n_children(entries), version);
	receipt = issue_receipt(self, c, "guilds", body);
	character_save(self, c);
	send_receipt(self, c, receipt);
	send_event(self, c->account, LF_WORLD_EVENT_IMPORTED, 0, "guilds", NULL,
	           (gint)g_variant_n_children(entries));
	/* the plates show the new title: the roster entry again, to everyone */
	if (lf_server_get_social(self->server) != NULL)
		lf_server_social_refresh_player(lf_server_get_social(self->server), c->account);
}

gchar *
lf_server_world_get_guild_title(
	LfServerWorld *self,
	const gchar   *account
){
	Character *c;
	GVariantIter iter;
	const gchar *name;
	const gchar *title;
	const gchar *best_name;
	const gchar *best_title;
	guint32 rank;
	gint best;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), NULL);

	c = account != NULL ? character_get(self, account) : NULL;
	if (c == NULL || c->guilds == NULL)
		return NULL;
	/* the highest rank shows; the first of equals */
	best = -1;
	best_name = NULL;
	best_title = NULL;
	g_variant_iter_init(&iter, c->guilds);
	while (g_variant_iter_next(&iter, "(&su&s)", &name, &rank, &title)) {
		if ((gint)rank > best) {
			best = (gint)rank;
			best_name = name;
			best_title = title;
		}
	}
	if (best_name == NULL)
		return NULL;
	return best_title[0] != '\0' ? g_strdup_printf("%s, %s", best_title, best_name) : g_strdup(best_name);
}

GVariant *
lf_server_world_get_guilds(
	LfServerWorld *self,
	const gchar   *account
){
	Character *c;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), NULL);
	c = account != NULL ? character_get(self, account) : NULL;
	return c != NULL && c->guilds != NULL ? g_variant_ref(c->guilds) : NULL;
}

/* ------------------------------------------------------------------ */
/* The bank vault (the gaps unit, G4)                                 */

/* the vault's contents to its owner: "(a(tsyuay))" */
static void
send_vault(
	LfServerWorld *self,
	Character     *c
){
	lf_server_send_to(self->server, c->account, LF_ONLINE_OPCODE_VAULT,
	                  g_variant_new("(@a(tsyuay))", items_to_variant(c->vault)));
}

/* the item's saved state as a dictionary (borrowed bytes, a full reference) */
static GVariant *
item_state(Item *item)
{
	return g_variant_ref_sink(g_variant_new_from_bytes(G_VARIANT_TYPE_VARDICT, item->state, FALSE));
}

/* remembers an intent carried out (the last LF_WORLD_VAULT_DONE) */
static void
vault_done(
	Character   *c,
	const gchar *intent
){
	g_ptr_array_add(c->vault_done, g_strdup(intent));
	if (c->vault_done->len > LF_WORLD_VAULT_DONE)
		g_ptr_array_remove_range(c->vault_done, 0, c->vault_done->len - LF_WORLD_VAULT_DONE);
}

/*
 * act_vault:
 * Puts the realm item @id into the bank vault, or takes the vault's item
 * @id out, through the market's item authority (M18): a put is the
 * authority's claim (the rules check the item, the realm character gives
 * it up), a take its release (the item back into the realm character).
 * The move and its intent are written in the one save the claim or the
 * release makes, so a request is carried out once: an intent seen
 * before is answered with the vault as it is.  Only an imported realm
 * character has a vault, and only while the realm keeps vaults.
 */
static void
act_vault(
	LfServerWorld *self,
	Character     *c,
	gboolean       put,
	guint64        id,
	const gchar   *intent
){
	g_autoptr(GError) error = NULL;
	LfServerItemAuthority *authority;
	LfServerMarket *market;
	Item *item;
	guint i;
	guint index;

	market = lf_server_get_market(self->server);
	authority = market != NULL ? lf_server_market_get_authority(market) : NULL;
	if (!lf_server_config_get_bank_vault(config(self)) || authority == NULL) {
		refuse(self, c->account, "this realm keeps no bank vaults");
		return;
	}
	if (c->guest || !c->imported) {
		refuse(self, c->account, "only an imported realm character has a vault");
		return;
	}
	if (intent == NULL || !lf_online_account_is_valid(intent)) {
		refuse(self, c->account, "a vault move needs its intent");
		return;
	}
	for (i = 0; i < c->vault_done->len; i++) {
		if (g_strcmp0((const gchar *)g_ptr_array_index(c->vault_done, i), intent) == 0) {
			send_vault(self, c);
			return;
		}
	}
	if (put) {
		g_autoptr(LfMarketItem) claimed = NULL;
		g_autoptr(GVariant) state = NULL;
		Item *kept;

		item = items_find(c->items, id, &index);
		if (item == NULL) {
			refuse(self, c->account, "you have no such item");
			return;
		}
		if (character_wears(c, id)) {
			refuse(self, c->account, "take it off first");
			return;
		}
		if (c->vault->len >= LF_WORLD_VAULT_SLOTS) {
			refuse(self, c->account, "your vault is full");
			return;
		}
		/* the vault entry and the intent first: the claim's save writes them
		 * together with the item leaving the inventory */
		kept = item_new(self->next_item++, item->name, item->tier, item->value, item->state);
		g_ptr_array_add(c->vault, kept);
		vault_done(c, intent);
		state = item_state(item);
		claimed = lf_server_item_authority_claim_item(authority, c->account, state, item->name, "none", &error);
		if (claimed == NULL || items_find(c->items, id, NULL) != NULL) {
			/* refused (or the authority did not take it from the realm
			 * character): nothing moves */
			g_ptr_array_remove(c->vault, kept);
			g_ptr_array_remove_index(c->vault_done, c->vault_done->len - 1);
			if (claimed != NULL)
				lf_server_item_authority_release_item(authority, c->account, claimed);
			character_save(self, c);
			refuse(self, c->account, error != NULL ? error->message : "the vault could not take it");
			return;
		}
	} else {
		g_autoptr(GVariant) state = NULL;
		g_autoptr(LfMarketItem) back = NULL;
		Item *taken;

		item = items_find(c->vault, id, &index);
		if (item == NULL) {
			refuse(self, c->account, "your vault holds no such item");
			return;
		}
		if (c->items->len >= 256) {
			refuse(self, c->account, "you carry too much");
			return;
		}
		state = item_state(item);
		back = lf_market_item_new(state, item->name, 0, 0, (LfItemTier)item->tier, "none", (gint64)item->value);
		/* out of the vault with its intent, then the release's save writes
		 * them with the item back in the inventory */
		taken = (Item *)g_ptr_array_steal_index(c->vault, index);
		vault_done(c, intent);
		lf_server_item_authority_release_item(authority, c->account, back);
		item_free(taken);
		character_save(self, c);
		send_character(self, c);
	}
	send_vault(self, c);
}

/* ------------------------------------------------------------------ */
/* Inspect cards                                                      */

static void
act_inspect(
	LfServerWorld *self,
	Character     *c,
	const gchar   *name
){
	GVariantBuilder gear;
	const gchar *account;
	Character *other;
	guint i;

	account = lf_server_find_player(self->server, name);
	other = character_get(self, account);
	if (other == NULL) {
		refuse(self, c->account, "nobody of that name plays now");
		return;
	}
	g_variant_builder_init(&gear, G_VARIANT_TYPE("a(syu)"));
	for (i = 0; i < other->equipped->len && i < 16; i++) {
		Item *item;

		item = items_find(other->items, g_array_index(other->equipped, guint64, i), NULL);
		if (item != NULL)
			g_variant_builder_add(&gear, "(syu)", item->name, item->tier, item->value);
	}
	lf_server_send_to(self->server, c->account, LF_ONLINE_OPCODE_CARD,
	               g_variant_new("(sssuiuu@a(syu))",
	                             lf_server_get_player_display_name(self->server, other->account),
	                             other->name != NULL ? other->name : "", other->class_name,
	                             (guint32)other->level, (gint32)other->renown,
	                             (guint32)other->kills, (guint32)other->deaths,
	                             g_variant_builder_end(&gear)));
	/* the gaps unit (G4): the card's guilds follow it */
	lf_server_send_to(self->server, c->account, LF_ONLINE_OPCODE_CARD_GUILDS,
	               g_variant_new("(s@a(sus))", lf_server_get_player_display_name(self->server, other->account),
	                             other->guilds != NULL ? other->guilds
	                                                   : g_variant_new_array(G_VARIANT_TYPE("(sus)"), NULL, 0)));
}

static void
act_equip(
	LfServerWorld *self,
	Character     *c,
	guint64        id,
	gboolean       on
){
	if (items_find(c->items, id, NULL) == NULL) {
		refuse(self, c->account, "you have no such item");
		return;
	}
	if (on && !character_wears(c, id)) {
		if (c->equipped->len >= 16) {
			refuse(self, c->account, "you wear too much already");
			return;
		}
		g_array_append_val(c->equipped, id);
	} else if (!on) {
		character_unwear(c, id);
	}
	c->dirty = TRUE;
	send_character(self, c);
}

/* ------------------------------------------------------------------ */
/* Mail                                                               */

static GVariant *
load_mailbox(
	LfServerWorld  *self,
	const gchar    *account,
	GError        **error
){
	g_autoptr(GVariant) record = NULL;
	g_autoptr(GError) local = NULL;
	GVariant *mailbox;

	record = lf_server_store_load_record(lf_server_get_store(self->server),
	                                     LF_SERVER_RECORD_MAILBOX, account, &local);
	if (record == NULL) {
		GVariantDict dict;

		if (!g_error_matches(local, LF_ERROR, LF_ERROR_NOT_FOUND)) {
			g_propagate_error(error, g_steal_pointer(&local));
			return NULL;
		}
		g_variant_dict_init(&dict, NULL);
		g_variant_dict_insert(&dict, "next-id", "t", (guint64)1);
		g_variant_dict_insert_value(&dict, "mails", g_variant_new_array(G_VARIANT_TYPE_VARDICT,
		                                                                NULL, 0));
		return g_variant_ref_sink(g_variant_dict_end(&dict));
	}
	mailbox = g_variant_lookup_value(record, "mailbox", G_VARIANT_TYPE_VARDICT);
	if (mailbox == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "a mailbox record without its mailbox");
		return NULL;
	}
	return mailbox;
}

static gboolean
save_mailbox(
	LfServerWorld  *self,
	const gchar    *account,
	GVariant       *mailbox,
	GError        **error
){
	GVariantDict sections;

	g_variant_dict_init(&sections, NULL);
	g_variant_dict_insert_value(&sections, "mailbox", mailbox);
	return lf_server_store_save_record(lf_server_get_store(self->server), LF_SERVER_RECORD_MAILBOX,
	                                   account, g_variant_dict_end(&sections), error);
}

/* the account a letter goes to: a playing player, or a stored character */
static gchar *
mail_recipient(
	LfServerWorld *self,
	const gchar   *name
){
	g_autoptr(GVariant) record = NULL;
	const gchar *playing;

	playing = lf_server_find_player(self->server, name);
	if (playing != NULL)
		return lf_server_is_player_guest(self->server, playing) ? NULL : g_strdup(playing);
	if (!lf_online_account_is_valid(name))
		return NULL;
	record = lf_server_store_load_record(lf_server_get_store(self->server),
	                                     LF_SERVER_RECORD_CHARACTER, name, NULL);
	return record != NULL ? g_strdup(name) : NULL;
}

static void
handle_mail(
	LfServerWorld *self,
	Character     *c,
	GVariant      *payload
){
	g_autoptr(GVariant) ids = NULL;
	g_autoptr(GVariant) mailbox = NULL;
	g_autoptr(GVariant) mails = NULL;
	g_autoptr(GPtrArray) attached = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *to = NULL;
	g_autofree gchar *body = NULL;
	g_autofree gchar *clean = NULL;
	g_autoptr(GVariant) receipt = NULL;
	const gchar *recipient;
	const gchar *subject;
	const gchar *text;
	const guint64 *wanted;
	GVariantBuilder letters;
	GVariantDict letter;
	GVariantDict box;
	GVariantIter iter;
	GVariant *existing;
	guint32 gold;
	guint64 next;
	gsize n;
	gint64 now;
	guint delay;
	guint i;
	Pending *pending;

	if (c->guest) {
		refuse(self, c->account, "guests cannot send mail");
		return;
	}
	g_variant_get(payload, "(&s&s&su@at)", &recipient, &subject, &text, &gold, &ids);
	to = mail_recipient(self, recipient);
	if (to == NULL) {
		refuse(self, c->account, "no realm character of that name");
		return;
	}
	if (g_strcmp0(to, c->account) == 0) {
		refuse(self, c->account, "you cannot write to yourself");
		return;
	}
	if (gold > c->gold) {
		refuse(self, c->account, "you do not have that much gold");
		return;
	}
	wanted = (const guint64 *)g_variant_get_fixed_array(ids, &n, sizeof(guint64));
	for (i = 0; i < n; i++) {
		guint j;

		if (items_find(c->items, wanted[i], NULL) == NULL || character_wears(c, wanted[i])) {
			refuse(self, c->account, "you cannot send an item you do not carry (or wear)");
			return;
		}
		for (j = 0; j < i; j++) {
			if (wanted[j] == wanted[i]) {
				refuse(self, c->account, "an item is attached twice");
				return;
			}
		}
	}
	mailbox = load_mailbox(self, to, &error);
	if (mailbox == NULL) {
		g_warning("online server: mailbox of %s: %s", to, error->message);
		refuse(self, c->account, "the recipient's mailbox cannot be read");
		return;
	}
	mails = g_variant_lookup_value(mailbox, "mails", G_VARIANT_TYPE("aa{sv}"));
	if (mails == NULL || g_variant_n_children(mails) >= LF_SERVER_WORLD_MAILBOX) {
		refuse(self, c->account, "the recipient's mailbox is full");
		return;
	}
	if (!g_variant_lookup(mailbox, "next-id", "t", &next) || next == 0)
		next = 1;

	/* the attachments leave the sender now: the letter carries them */
	attached = g_ptr_array_new_with_free_func(item_free);
	for (i = 0; i < n; i++) {
		guint index;

		if (items_find(c->items, wanted[i], &index) != NULL)
			g_ptr_array_add(attached, g_ptr_array_steal_index(c->items, index));
	}
	c->gold -= gold;
	now = now_unix(self);
	delay = lf_server_config_get_mail_delay(config(self));

	g_variant_dict_init(&letter, NULL);
	g_variant_dict_insert(&letter, "id", "t", next);
	g_variant_dict_insert(&letter, "from", "s", c->account);
	g_variant_dict_insert(&letter, "from-name", "s",
	                      lf_server_get_player_display_name(self->server, c->account));
	g_variant_dict_insert(&letter, "subject", "s", subject);
	g_variant_dict_insert(&letter, "text", "s", text);
	g_variant_dict_insert(&letter, "gold", "u", gold);
	g_variant_dict_insert(&letter, "sent", "x", now);
	g_variant_dict_insert(&letter, "deliver", "x", now + (gint64)delay);
	g_variant_dict_insert_value(&letter, "items", items_to_variant(attached));
	g_variant_builder_init(&letters, G_VARIANT_TYPE("aa{sv}"));
	g_variant_iter_init(&iter, mails);
	while ((existing = g_variant_iter_next_value(&iter)) != NULL) {
		g_variant_builder_add_value(&letters, existing);
		g_variant_unref(existing);
	}
	g_variant_builder_add_value(&letters, g_variant_dict_end(&letter));
	g_variant_dict_init(&box, NULL);
	g_variant_dict_insert(&box, "next-id", "t", next + 1);
	g_variant_dict_insert_value(&box, "mails", g_variant_builder_end(&letters));
	if (!save_mailbox(self, to, g_variant_dict_end(&box), &error)) {
		/* the letter could not be kept: the sender keeps everything */
		while (attached->len > 0)
			g_ptr_array_add(c->items, g_ptr_array_steal_index(attached, 0));
		c->gold += gold;
		g_warning("online server: mail to %s: %s", to, error->message);
		refuse(self, c->account, "the letter could not be sent");
		return;
	}

	clean = clean_value(subject);
	body = g_strdup_printf("account=%s;to=%s;mail=%" G_GUINT64_FORMAT ";gold=%u;items=%u;subject=%s",
	                       c->account, to, next, gold, attached->len, clean);
	receipt = issue_receipt(self, c, "mail-send", body);
	character_save(self, c);
	send_receipt(self, c, receipt);
	send_event(self, c->account, LF_WORLD_EVENT_SENT, 0, recipient, subject, (gint)delay);
	send_character(self, c);

	pending = g_new0(Pending, 1);
	pending->recipient = g_strdup(to);
	pending->deliver = now + (gint64)delay;
	pending->from = g_strdup(lf_server_get_player_display_name(self->server, c->account));
	pending->subject = g_strdup(subject);
	g_ptr_array_add(self->pending, pending);
}

gboolean
lf_server_world_send_realm_mail(
	LfServerWorld  *self,
	const gchar    *account,
	const gchar    *subject,
	const gchar    *text,
	guint           gold,
	GError        **error
){
	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);
	return lf_server_world_send_letter(self, account, "", lf_server_get_realm_name(self->server), subject,
	                                   text, gold, error);
}

gboolean
lf_server_world_send_letter(
	LfServerWorld  *self,
	const gchar    *account,
	const gchar    *from,
	const gchar    *from_name,
	const gchar    *subject,
	const gchar    *text,
	guint           gold,
	GError        **error
){
	g_autoptr(GVariant) mailbox = NULL;
	g_autoptr(GVariant) mails = NULL;
	g_autoptr(GVariant) record = NULL;
	GVariantBuilder letters;
	GVariantDict letter;
	GVariantDict box;
	GVariantIter iter;
	GVariant *existing;
	guint64 next;
	gint64 now;
	Pending *pending;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);

	/* U19.1: a letter of the realm (a reward of a player who was away);
	 * only a stored character has a mailbox */
	if (account == NULL || !lf_online_account_is_valid(account) || lf_server_account_is_bot(account)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "no realm character %s", account);
		return FALSE;
	}
	record = lf_server_store_load_record(lf_server_get_store(self->server), LF_SERVER_RECORD_CHARACTER,
	                                     account, NULL);
	/* the gaps unit G5: a guest's letter is held for its next log-in */
	if (record == NULL && account_is_guest(account))
		return lf_server_world_hold_guest_award(self, account, gold, NULL, subject);
	if (record == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s has no stored realm character (a guest)",
		            account);
		return FALSE;
	}
	mailbox = load_mailbox(self, account, error);
	if (mailbox == NULL)
		return FALSE;
	mails = g_variant_lookup_value(mailbox, "mails", G_VARIANT_TYPE("aa{sv}"));
	if (mails == NULL || g_variant_n_children(mails) >= LF_SERVER_WORLD_MAILBOX) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the mailbox of %s is full", account);
		return FALSE;
	}
	if (!g_variant_lookup(mailbox, "next-id", "t", &next) || next == 0)
		next = 1;
	now = now_unix(self);
	g_variant_dict_init(&letter, NULL);
	g_variant_dict_insert(&letter, "id", "t", next);
	g_variant_dict_insert(&letter, "from", "s", from != NULL ? from : "");
	g_variant_dict_insert(&letter, "from-name", "s", from_name != NULL ? from_name : "");
	g_variant_dict_insert(&letter, "subject", "s", subject != NULL ? subject : "");
	g_variant_dict_insert(&letter, "text", "s", text != NULL ? text : "");
	g_variant_dict_insert(&letter, "gold", "u", (guint32)gold);
	g_variant_dict_insert(&letter, "sent", "x", now);
	g_variant_dict_insert(&letter, "deliver", "x", now);
	g_variant_dict_insert_value(&letter, "items", g_variant_new_array(G_VARIANT_TYPE("(tsyuay)"), NULL, 0));
	g_variant_builder_init(&letters, G_VARIANT_TYPE("aa{sv}"));
	g_variant_iter_init(&iter, mails);
	while ((existing = g_variant_iter_next_value(&iter)) != NULL) {
		g_variant_builder_add_value(&letters, existing);
		g_variant_unref(existing);
	}
	g_variant_builder_add_value(&letters, g_variant_dict_end(&letter));
	g_variant_dict_init(&box, NULL);
	g_variant_dict_insert(&box, "next-id", "t", next + 1);
	g_variant_dict_insert_value(&box, "mails", g_variant_builder_end(&letters));
	if (!save_mailbox(self, account, g_variant_dict_end(&box), error))
		return FALSE;
	/* the player hears of it when it is delivered (at once, or at the next log-in) */
	pending = g_new0(Pending, 1);
	pending->recipient = g_strdup(account);
	pending->deliver = now;
	pending->from = g_strdup(from_name != NULL ? from_name : "");
	pending->subject = g_strdup(subject != NULL ? subject : "");
	pending->wait_online = TRUE;
	g_ptr_array_add(self->pending, pending);
	return TRUE;
}

static void
pending_free(gpointer data)
{
	Pending *pending;

	pending = (Pending *)data;
	g_free(pending->recipient);
	g_free(pending->from);
	g_free(pending->subject);
	g_free(pending);
}

static void
act_mail_list(
	LfServerWorld *self,
	Character     *c
){
	g_autoptr(GVariant) mailbox = NULL;
	g_autoptr(GVariant) mails = NULL;
	g_autoptr(GError) error = NULL;
	GVariantBuilder out;
	GVariantIter iter;
	GVariant *letter;
	gint64 now;
	guint count;

	if (c->guest) {
		refuse(self, c->account, "guests have no mailbox");
		return;
	}
	mailbox = load_mailbox(self, c->account, &error);
	if (mailbox == NULL) {
		refuse(self, c->account, "your mailbox cannot be read");
		return;
	}
	mails = g_variant_lookup_value(mailbox, "mails", G_VARIANT_TYPE("aa{sv}"));
	now = now_unix(self);
	count = 0;
	g_variant_builder_init(&out, G_VARIANT_TYPE("a(tsssuxa(tsyu))"));
	if (mails != NULL) {
		g_variant_iter_init(&iter, mails);
		while ((letter = g_variant_iter_next_value(&iter)) != NULL) {
			g_autoptr(GVariant) owned = letter;
			g_autoptr(GVariant) items = NULL;
			GVariantBuilder attached;
			GVariantIter item_iter;
			guint64 id;
			const gchar *from;
			const gchar *subject;
			const gchar *text;
			guint32 gold;
			gint64 sent;
			gint64 deliver;
			guint64 item_id;
			const gchar *item_name;
			guint8 tier;
			guint32 value;
			GVariant *state;

			if (!g_variant_lookup(owned, "deliver", "x", &deliver) || deliver > now ||
			    count >= LF_SERVER_WORLD_MAILBOX)
				continue;
			g_variant_lookup(owned, "id", "t", &id);
			if (!g_variant_lookup(owned, "from-name", "&s", &from))
				from = "";
			if (!g_variant_lookup(owned, "subject", "&s", &subject))
				subject = "";
			if (!g_variant_lookup(owned, "text", "&s", &text))
				text = "";
			if (!g_variant_lookup(owned, "gold", "u", &gold))
				gold = 0;
			if (!g_variant_lookup(owned, "sent", "x", &sent))
				sent = 0;
			g_variant_builder_init(&attached, G_VARIANT_TYPE("a(tsyu)"));
			items = g_variant_lookup_value(owned, "items", G_VARIANT_TYPE("a(tsyuay)"));
			if (items != NULL) {
				g_variant_iter_init(&item_iter, items);
				while (g_variant_iter_next(&item_iter, "(t&syu@ay)", &item_id, &item_name, &tier,
				                           &value, &state)) {
					g_variant_builder_add(&attached, "(tsyu)", item_id, item_name, tier, value);
					g_variant_unref(state);
				}
			}
			g_variant_builder_add(&out, "(tsssux@a(tsyu))", id, from, subject, text, gold, sent,
			                      g_variant_builder_end(&attached));
			count++;
		}
	}
	lf_server_send_to(self->server, c->account, LF_ONLINE_OPCODE_MAILBOX,
	               g_variant_new("(@a(tsssuxa(tsyu)))", g_variant_builder_end(&out)));
}

static void
act_mail_take(
	LfServerWorld *self,
	Character     *c,
	guint64        mail_id
){
	g_autoptr(GVariant) mailbox = NULL;
	g_autoptr(GVariant) mails = NULL;
	g_autoptr(GVariant) taken = NULL;
	g_autoptr(GError) error = NULL;
	GVariantBuilder keep;
	GVariantDict box;
	GVariantIter iter;
	GVariant *letter;
	guint64 next;
	gint64 now;

	if (c->guest) {
		refuse(self, c->account, "guests have no mailbox");
		return;
	}
	mailbox = load_mailbox(self, c->account, &error);
	if (mailbox == NULL) {
		refuse(self, c->account, "your mailbox cannot be read");
		return;
	}
	mails = g_variant_lookup_value(mailbox, "mails", G_VARIANT_TYPE("aa{sv}"));
	if (!g_variant_lookup(mailbox, "next-id", "t", &next))
		next = 1;
	now = now_unix(self);
	g_variant_builder_init(&keep, G_VARIANT_TYPE("aa{sv}"));
	if (mails != NULL) {
		g_variant_iter_init(&iter, mails);
		while ((letter = g_variant_iter_next_value(&iter)) != NULL) {
			guint64 id;
			gint64 deliver;

			if (taken == NULL && g_variant_lookup(letter, "id", "t", &id) && id == mail_id &&
			    g_variant_lookup(letter, "deliver", "x", &deliver) && deliver <= now) {
				taken = letter;
				continue;
			}
			g_variant_builder_add_value(&keep, letter);
			g_variant_unref(letter);
		}
	}
	if (taken == NULL) {
		g_variant_builder_clear(&keep);
		refuse(self, c->account, "no such letter");
		return;
	}
	/* the letter goes first: a second take finds nothing */
	g_variant_dict_init(&box, NULL);
	g_variant_dict_insert(&box, "next-id", "t", next);
	g_variant_dict_insert_value(&box, "mails", g_variant_builder_end(&keep));
	if (!save_mailbox(self, c->account, g_variant_dict_end(&box), &error)) {
		refuse(self, c->account, "your mailbox cannot be written");
		return;
	}
	{
		g_autoptr(GVariant) items = NULL;
		g_autoptr(GPtrArray) list = NULL;
		const gchar *from;
		guint32 gold;

		if (!g_variant_lookup(taken, "from-name", "&s", &from))
			from = "mail";
		if (g_variant_lookup(taken, "gold", "u", &gold) && gold > 0)
			grant_gold(self, c, gold, "mail-take", from);
		items = g_variant_lookup_value(taken, "items", G_VARIANT_TYPE("a(tsyuay)"));
		list = items_from_variant(self, items);
		while (list->len > 0)
			grant_item(self, c, (Item *)g_ptr_array_steal_index(list, 0), "mail-take", from);
	}
	character_save(self, c);
	send_character(self, c);
}

/* letters that came due while their recipient plays */
static void
mail_tick(LfServerWorld *self)
{
	gint64 now;
	guint i;

	now = now_unix(self);
	for (i = 0; i < self->pending->len; i++) {
		Pending *pending;
		Character *c;

		pending = (Pending *)g_ptr_array_index(self->pending, i);
		if (pending->deliver > now)
			continue;
		c = character_get(self, pending->recipient);
		/* a realm letter waits to be announced until its player is back */
		if (pending->wait_online && (c == NULL || !c->online))
			continue;
		if (c != NULL && c->online)
			send_event(self, c->account, LF_WORLD_EVENT_MAIL, 0, pending->from, pending->subject, 0);
		g_ptr_array_remove_index(self->pending, i);
		i--;
	}
}

/* ------------------------------------------------------------------ */
/* Requests                                                           */

gboolean
lf_server_world_handle(
	LfServerWorld *self,
	const gchar   *account,
	guint          opcode,
	GVariant      *payload
){
	LfHookBus *previous;
	gboolean handled;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);
	g_return_val_if_fail(account != NULL && payload != NULL, FALSE);

	/* the gaps unit: the realm's rolls report to the server's bus */
	previous = server_formulas_begin(self);
	handled = world_handle(self, account, opcode, payload);
	server_formulas_end(self, previous);
	return handled;
}

/* lf_server_world_handle() under the server's formula bus */
static gboolean
world_handle(
	LfServerWorld *self,
	const gchar   *account,
	guint          opcode,
	GVariant      *payload
){
	Character *c;

	/* U16.3's loot names items the client holds: in a server-run room the
	 * bodies are the server's, so there is nothing of the client's to share */
	if (opcode == LF_ONLINE_OPCODE_LOOT) {
		if (!lf_server_world_is_room_run(self, lf_server_get_player_room(self->server, account)))
			return FALSE;
		refuse(self, account, "the bodies here are the realm's: open them to loot");
		return TRUE;
	}
	if (opcode != LF_ONLINE_OPCODE_WORLD_ACTION && opcode != LF_ONLINE_OPCODE_IMPORT &&
	    opcode != LF_ONLINE_OPCODE_MAIL && opcode != LF_ONLINE_OPCODE_CLOUD &&
	    opcode != LF_ONLINE_OPCODE_GUILDS)
		return FALSE;
	c = character_get(self, account);
	if (c == NULL)
		return TRUE;
	/* the gaps unit (G4): Daggerfall's guilds brought over */
	if (opcode == LF_ONLINE_OPCODE_GUILDS) {
		handle_guilds(self, c, payload);
		return TRUE;
	}

	if (opcode == LF_ONLINE_OPCODE_IMPORT) {
		handle_import(self, c, payload);
		return TRUE;
	}
	if (opcode == LF_ONLINE_OPCODE_MAIL) {
		handle_mail(self, c, payload);
		return TRUE;
	}
	if (opcode == LF_ONLINE_OPCODE_CLOUD) {
		handle_cloud(self, c, payload);
		return TRUE;
	}

	{
		guint8 action;
		guint64 target;
		const gchar *text;
		guint32 number;

		g_variant_get(payload, "(yt&su)", &action, &target, &text, &number);
		/* the dead act no more until they stand again; the gaps unit G5:
		 * the spirit's steps are theirs, and a ghost passes doors */
		if (c->dead && action != LF_WORLD_ACTION_CHARACTER && action != LF_WORLD_ACTION_INSPECT &&
		    action != LF_WORLD_ACTION_MAIL_LIST && action != LF_WORLD_ACTION_SPIRIT &&
		    !(action == LF_WORLD_ACTION_USE && c->spirit == LF_SPIRIT_STATE_GHOST)) {
			refuse(self, account, c->spirit == LF_SPIRIT_STATE_GHOST ? "a ghost touches nothing"
			                                                          : "you are dead");
			return TRUE;
		}
		switch ((LfWorldAction)action) {
		case LF_WORLD_ACTION_ATTACK:
			act_attack(self, c, target);
			break;
		case LF_WORLD_ACTION_USE:
			act_use(self, c, target);
			break;
		case LF_WORLD_ACTION_OPEN:
			act_open(self, c, target);
			break;
		case LF_WORLD_ACTION_TAKE:
			act_take(self, c, target, (guint64)number);
			break;
		case LF_WORLD_ACTION_REST:
			act_rest(self, c, TRUE);
			break;
		case LF_WORLD_ACTION_STOP_REST:
			act_rest(self, c, FALSE);
			break;
		case LF_WORLD_ACTION_INSPECT:
			act_inspect(self, c, text);
			break;
		case LF_WORLD_ACTION_EQUIP:
		case LF_WORLD_ACTION_UNEQUIP:
			act_equip(self, c, (guint64)number, action == LF_WORLD_ACTION_EQUIP);
			break;
		case LF_WORLD_ACTION_MAIL_LIST:
			act_mail_list(self, c);
			break;
		case LF_WORLD_ACTION_MAIL_TAKE:
			act_mail_take(self, c, target);
			break;
		case LF_WORLD_ACTION_TRAVEL:
			act_travel(self, c, target, text, (guint)number);
			break;
		case LF_WORLD_ACTION_STOP_TRAVEL:
			travel_stop(self, c, "cancelled");
			break;
		case LF_WORLD_ACTION_PICK:
			act_pick(self, c, target);
			break;
		case LF_WORLD_ACTION_BASH:
			act_bash(self, c, target);
			break;
		case LF_WORLD_ACTION_HEAL:
			act_heal(self, c, text);
			break;
		case LF_WORLD_ACTION_TAUNT:
			act_taunt(self, c, target);
			break;
		case LF_WORLD_ACTION_BOTS:
			/* LfServerBots answers it first when the realm has bots */
			refuse(self, account, "this realm has no bots");
			break;
		case LF_WORLD_ACTION_SHOOT:
			act_shoot(self, c, target, (number & LF_WORLD_ACTION_LANDED) != 0);
			break;
		case LF_WORLD_ACTION_CAST:
			act_cast(self, c, target, text, (number & LF_WORLD_ACTION_LANDED) != 0);
			break;
		case LF_WORLD_ACTION_RAID:
			/* LfServerRaids answers it first when the realm runs raids */
			refuse(self, account, "this realm has no raids");
			break;
		case LF_WORLD_ACTION_CONTENT:
			/* LfServerContent answers it first when the realm runs the big content */
			refuse(self, account, "this realm has no big content");
			break;
		case LF_WORLD_ACTION_SPIRIT:
			/* the gaps unit G5: a step of the realm's WoW style death */
			act_spirit(self, c, target, text, (guint)number);
			break;
		case LF_WORLD_ACTION_REVENANT:
			/* the gaps unit G5: the player's revenant stands in the room */
			act_revenant(self, c, text);
			break;
		/* the gaps unit (G4): the bank vault */
		case LF_WORLD_ACTION_VAULT_LIST:
			send_vault(self, c);
			break;
		case LF_WORLD_ACTION_VAULT_PUT:
		case LF_WORLD_ACTION_VAULT_TAKE:
			act_vault(self, c, action == LF_WORLD_ACTION_VAULT_PUT, target, text);
			break;
		case LF_WORLD_ACTION_SHIP:
			act_ship(self, c, number);
			break;
		case LF_WORLD_ACTION_CHARACTER:
		default:
			send_character(self, c);
			break;
		}
	}
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* The tick                                                           */

static void
clock_tick(
	LfServerWorld *self,
	gdouble        step
){
	gdouble advance;
	guint64 seconds;
	guint i;

	advance = step * lf_world_time_get_time_scale(self->clock) + self->clock_frac;
	if (advance >= 1.0) {
		guint64 whole;

		whole = (guint64)advance;
		self->clock_frac = advance - (gdouble)whole;
		lf_world_time_from_seconds(self->clock, lf_world_time_to_seconds(self->clock) + whole);
	} else {
		self->clock_frac = advance;
	}
	seconds = lf_world_time_to_seconds(self->clock);

	/*
	 * the realm's weather: a new classic day rolls the six climate
	 * weathers once, on the server (built-in tables, its dice), and
	 * every player is told; the clients never roll a realm day
	 */
	{
		gint64 day;

		day = (gint64)(lf_world_time_to_classic(self->clock) / (24 * 60));
		if (day != self->weather_day) {
			GHashTableIter iter;
			gpointer value;

			lf_weather_roll_climate_weathers(self->weather, lf_world_time_get_season(self->clock),
			                                 self->random);
			self->weather_day = day;
			g_hash_table_iter_init(&iter, self->characters);
			while (g_hash_table_iter_next(&iter, NULL, &value))
				if (((Character *)value)->online)
					send_weather(self, ((Character *)value)->account);
		}
	}

	/* scheduled events: each occurrence once, in order */
	for (i = 0; i < self->schedules->len; i++) {
		Schedule *schedule;
		gint64 occurrence;

		schedule = (Schedule *)g_ptr_array_index(self->schedules, i);
		if (seconds < schedule->offset)
			continue;
		occurrence = (gint64)((seconds - schedule->offset) / schedule->period);
		if (schedule->last < 0) {
			/* the first sight of the clock sets the baseline */
			schedule->last = occurrence;
			continue;
		}
		while (schedule->last < occurrence) {
			schedule->last++;
			g_signal_emit(self, signals[SIGNAL_EVENT_DUE], 0, schedule->name,
			              (guint64)schedule->last);
			if (schedule->announce) {
				GHashTableIter iter;
				gpointer value;

				g_hash_table_iter_init(&iter, self->characters);
				while (g_hash_table_iter_next(&iter, NULL, &value))
					if (((Character *)value)->online)
						send_event(self, ((Character *)value)->account, LF_WORLD_EVENT_SCHEDULED,
						           0, schedule->name, NULL, (gint)MIN(schedule->last, G_MAXINT32));
			}
		}
	}
}

static gboolean
save_counters(
	LfServerWorld  *self,
	GError        **error
){
	GVariantDict clock;
	GVariantDict receipts;
	GVariantDict sections;
	guint i;

	g_variant_dict_init(&clock, NULL);
	g_variant_dict_insert(&clock, "seconds", "t", lf_world_time_to_seconds(self->clock));
	g_variant_dict_insert(&clock, "scale", "d", lf_world_time_get_time_scale(self->clock));
	{
		guint8 slots[LF_WORLD_WEATHER_SLOTS];

		(void)lf_server_world_get_weather(self, slots);
		g_variant_dict_insert(&clock, "weather-day", "x", self->weather_day);
		g_variant_dict_insert_value(&clock, "weather",
		                            g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, slots,
		                                                      self->weather_day >= 0
		                                                      ? LF_WORLD_WEATHER_SLOTS : 0, 1));
	}
	g_variant_dict_init(&receipts, NULL);
	g_variant_dict_insert(&receipts, "serial", "t", self->serial);
	g_variant_dict_insert(&receipts, "next-item", "t", self->next_item);
	g_variant_dict_init(&sections, NULL);
	g_variant_dict_insert_value(&sections, "clock", g_variant_dict_end(&clock));
	g_variant_dict_insert_value(&sections, "receipts", g_variant_dict_end(&receipts));
	/* M19: the sections others keep in the world record (the raids) */
	for (i = 0; self->sections != NULL && i < self->sections->len; i++) {
		SectionProvider *provider;

		provider = (SectionProvider *)g_ptr_array_index(self->sections, i);
		g_variant_dict_insert_value(&sections, provider->name, provider->func(provider->data));
	}
	return lf_server_store_save_record(lf_server_get_store(self->server), LF_SERVER_RECORD_WORLD,
	                                   NULL, g_variant_dict_end(&sections), error);
}

void
lf_server_world_tick(
	LfServerWorld *self,
	gdouble        step
){
	GHashTableIter iter;
	gpointer value;
	g_autoptr(GPtrArray) sleeping = NULL;
	LfHookBus *previous;
	gint64 now;
	guint i;

	g_return_if_fail(LF_IS_SERVER_WORLD(self));

	/* the gaps unit: the realm's rolls report to the server's bus */
	previous = server_formulas_begin(self);
	now = now_us(self);
	clock_tick(self, step);
	/* U17.5: arrows and spells in flight, the magic rounds */
	missiles_tick(self, step);
	magic_tick(self, step);

	/* rooms: run the busy ones, put the long empty ones to sleep */
	sleeping = g_ptr_array_new_with_free_func(g_free);
	g_hash_table_iter_init(&iter, self->sims);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Sim *sim;

		sim = (Sim *)value;
		sim_tick(self, sim, step);
		if (sim->empty_since != 0 && now - sim->empty_since >= ROOM_SLEEP_US)
			g_ptr_array_add(sleeping, g_strdup(sim->key));
	}
	for (i = 0; i < sleeping->len; i++) {
		const gchar *key;

		key = (const gchar *)g_ptr_array_index(sleeping, i);
		sim_sleep(self, (Sim *)g_hash_table_lookup(self->sims, key));
		g_hash_table_remove(self->sims, key);
	}

	/* players: rest, respawn */
	g_hash_table_iter_init(&iter, self->characters);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Character *c;

		c = (Character *)value;
		if (!c->online)
			continue;
		rest_tick(self, c, step);
		travel_tick(self, c, step);
		respawn_tick(self, c);
		room_wake(self, c);
	}
	spirit_tick(self, step);
	mail_tick(self);

	if (now - self->last_clock_us >= CLOCK_EVERY_US) {
		self->last_clock_us = now;
		g_hash_table_iter_init(&iter, self->characters);
		while (g_hash_table_iter_next(&iter, NULL, &value))
			if (((Character *)value)->online)
				send_clock(self, ((Character *)value)->account);
	}
	if (now - self->last_save_us >= SAVE_EVERY_US) {
		g_autoptr(GError) error = NULL;

		self->last_save_us = now;
		if (!lf_server_world_save(self, &error))
			g_warning("online server: %s", error->message);
	}
	server_formulas_end(self, previous);
}

gboolean
lf_server_world_save(
	LfServerWorld  *self,
	GError        **error
){
	GHashTableIter iter;
	gpointer value;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);

	g_hash_table_iter_init(&iter, self->characters);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		if (((Character *)value)->dirty)
			character_save(self, (Character *)value);
	return save_counters(self, error);
}

void
lf_server_world_forget_room(
	LfServerWorld *self,
	const gchar   *key
){
	g_autoptr(GError) error = NULL;

	g_return_if_fail(LF_IS_SERVER_WORLD(self));
	g_return_if_fail(key != NULL);

	g_hash_table_add(self->forgotten, g_strdup(key));
	if (!lf_server_store_remove_record(lf_server_get_store(self->server), LF_SERVER_RECORD_ROOM, key, &error))
		g_warning("online server: the memory of %s stays: %s", key, error->message);
}

void
lf_server_world_save_rooms(LfServerWorld *self)
{
	GHashTableIter iter;
	gpointer value;

	g_return_if_fail(LF_IS_SERVER_WORLD(self));

	/* U19.1: a restart keeps what happened in the running rooms (an
	 * instance's slain foes) as their sleep would */
	g_hash_table_iter_init(&iter, self->sims);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		sim_remember(self, (Sim *)value);
}

void
lf_server_world_advance(
	LfServerWorld *self,
	gdouble        seconds
){
	gint64 left;

	g_return_if_fail(LF_IS_SERVER_WORLD(self));

	/* the tests' clock: real time moves on by @seconds in fixed ticks */
	left = (gint64)(seconds * G_USEC_PER_SEC);
	while (left > 0) {
		gint64 tick;

		tick = MIN(left, (gint64)(G_USEC_PER_SEC / 20));
		self->offset_us += tick;
		lf_server_world_tick(self, (gdouble)tick / (gdouble)G_USEC_PER_SEC);
		left -= tick;
	}
}

/* ------------------------------------------------------------------ */
/* The gaps unit G5: awards held for guests away                      */

/*
 * A guest has no stored realm character and so no mailbox: a reward it
 * earned while away (a raid it fought in, a finder run it left before
 * the end) would be lost.  The realm holds it instead, in memory, under
 * the guest's account, for guest-token-seconds from when it was earned
 * (as long as the guest's token can bring the same account back); the
 * guest's next log-in with that token is paid with a signed reward
 * receipt, and told.  A guest that never comes back in that time, or a
 * restart of the server (guest tokens do not outlive it either), loses
 * it.  lf_server_world_send_realm_mail() and lf_server_world_mail_reward()
 * hold a guest's letter this way.
 */

typedef struct {
	guint     gold;
	GVariant *items;     /* a(syuay), nullable */
	gchar    *reason;
	gint64    expires;   /* Unix seconds */
} GuestAward;

static void
guest_award_free(gpointer data)
{
	GuestAward *award;

	award = (GuestAward *)data;
	g_clear_pointer(&award->items, g_variant_unref);
	g_free(award->reason);
	g_free(award);
}

static gboolean
account_is_guest(const gchar *account)
{
	return account != NULL && g_str_has_prefix(account, "guest-") && lf_online_account_is_valid(account);
}

gboolean
lf_server_world_hold_guest_award(
	LfServerWorld *self,
	const gchar   *account,
	guint          gold,
	GVariant      *items,
	const gchar   *reason
){
	g_autoptr(GVariant) owned = NULL;
	GuestAward *award;
	GPtrArray *list;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);

	if (items != NULL)
		owned = g_variant_ref_sink(items);
	if (!account_is_guest(account) || gold > LF_WORLD_MAX_GOLD ||
	    (owned != NULL && !g_variant_is_of_type(owned, G_VARIANT_TYPE("a(syuay)"))))
		return FALSE;
	if (gold == 0 && (owned == NULL || g_variant_n_children(owned) == 0))
		return TRUE;
	if (self->guest_awards == NULL)
		self->guest_awards = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
		                                           (GDestroyNotify)g_ptr_array_unref);
	list = (GPtrArray *)g_hash_table_lookup(self->guest_awards, account);
	if (list == NULL) {
		list = g_ptr_array_new_with_free_func(guest_award_free);
		g_hash_table_replace(self->guest_awards, g_strdup(account), list);
	}
	award = g_new0(GuestAward, 1);
	award->gold = gold;
	award->items = owned != NULL ? g_variant_ref(owned) : NULL;
	award->reason = g_strdup(reason != NULL ? reason : "the realm");
	award->expires = now_unix(self) + (gint64)lf_server_config_get_guest_token_seconds(config(self));
	g_ptr_array_add(list, award);
	return TRUE;
}

guint
lf_server_world_count_guest_awards(
	LfServerWorld *self,
	const gchar   *account
){
	GPtrArray *list;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), 0);

	list = self->guest_awards != NULL && account != NULL
	       ? (GPtrArray *)g_hash_table_lookup(self->guest_awards, account) : NULL;
	return list != NULL ? list->len : 0;
}

/* a guest back with its token: what it is owed, paid (the expired dropped) */
static void
guest_awards_deliver(
	LfServerWorld *self,
	const gchar   *account
){
	g_autoptr(GPtrArray) list = NULL;
	gpointer stolen;
	gint64 now;
	guint i;

	if (self->guest_awards == NULL ||
	    !g_hash_table_steal_extended(self->guest_awards, account, &stolen, (gpointer *)&list))
		return;
	g_free(stolen);
	now = now_unix(self);
	for (i = 0; i < list->len; i++) {
		g_autofree gchar *text = NULL;
		GuestAward *award;

		award = (GuestAward *)g_ptr_array_index(list, i);
		if (now >= award->expires)
			continue;
		if (!lf_server_world_grant_reward(self, account, award->gold,
		                                  award->items /* borrowed: not floating */,
		                                  award->reason))
			continue;
		text = g_strdup_printf("While you were away %s paid you %u gold%s.", award->reason, award->gold,
		                       award->items != NULL && g_variant_n_children(award->items) > 0
		                       ? " and the spoils" : "");
		send_event(self, account, LF_WORLD_EVENT_MAIL, 0, "The realm", text, 0);
	}
}

/* ------------------------------------------------------------------ */
/* Players come and go                                                */

static void
on_player_joined(
	LfServer    *server,
	const gchar *account,
	const gchar *display,
	gpointer     user_data
){
	LfServerWorld *self;
	g_autoptr(GVariant) record = NULL;
	g_autoptr(GError) error = NULL;
	Character *c;

	self = LF_SERVER_WORLD(user_data);
	c = character_new(account, self->catalogue);
	c->guest = lf_server_is_player_guest(server, account);
	c->name = g_strdup(display);
	c->created = now_unix(self);
	if (!c->guest) {
		record = lf_server_store_load_record(lf_server_get_store(server),
		                                     LF_SERVER_RECORD_CHARACTER, account, &error);
		if (record != NULL) {
			g_autoptr(GVariant) section = NULL;
			g_autoptr(GVariant) inventory = NULL;

			section = g_variant_lookup_value(record, "character", G_VARIANT_TYPE_VARDICT);
			inventory = g_variant_lookup_value(record, "inventory", G_VARIANT_TYPE_VARDICT);
			if (section != NULL)
				character_load_section(self, c, section, inventory);
			character_load_progress(c, record);
			/* the gaps unit G5: a broken death is skipped, never the character */
			if (!character_load_spirit(c, record, &error)) {
				g_warning("online server: character %s: %s", account, error->message);
				g_clear_error(&error);
			}
			character_load_guilds(c, record);
			character_load_vault(self, c, record);
			character_load_ship(c, record);
		} else if (!g_error_matches(error, LF_ERROR, LF_ERROR_NOT_FOUND)) {
			/* never replace a character the server cannot read */
			g_warning("online server: character %s: %s", account, error->message);
			c->guest = TRUE;
		} else {
			c->dirty = TRUE;
		}
	}
	c->online = TRUE;
	/* spell points are not stored: intelligence's worth, full at join */
	c->max_magicka = c->attributes[1];
	c->magicka = c->max_magicka;
	g_hash_table_replace(self->characters, g_strdup(account), c);
	send_clock(self, account);
	send_weather(self, account);
	send_character(self, c);
	/* the gaps unit G5: a death that was running runs on */
	if (c->spirit != LF_SPIRIT_STATE_ALIVE)
		spirit_send(self, c, "state", c->spirit_killer, 0);
	/* the gaps unit (G4): the plates show the imported guild title (the
	 * roster entry went out before the character was read) */
	if (c->guilds != NULL && lf_server_get_social(self->server) != NULL)
		lf_server_social_refresh_player(lf_server_get_social(self->server), account);
	/* the gaps unit G5: a guest back with its token is paid what it earned
	 * away (the one guest mailbox: G4's callers hold awards there too) */
	if (c->guest)
		guest_awards_deliver(self, account);
}

static void
on_player_left(
	LfServer    *server,
	const gchar *account,
	gpointer     user_data
){
	LfServerWorld *self;
	Character *c;

	(void)server;
	self = LF_SERVER_WORLD(user_data);
	c = character_get(self, account);
	if (c == NULL)
		return;
	c->online = FALSE;
	character_save(self, c);
	g_hash_table_remove(self->characters, account);
}

/*
 * room_wake:
 * The gaps unit G5: a player (or a bot placed by the server) who comes
 * into a room whose simulation went to sleep while the server's room
 * stayed open (it closes only at the next sweep) wakes it: room-opened
 * is not emitted again for a room that never closed.  Asked once per
 * room change, so a room that plans nothing is not planned every tick.
 */
static void
room_wake(
	LfServerWorld *self,
	Character     *c
){
	const gchar *room;

	room = lf_server_get_player_room(self->server, c->account);
	if (room == NULL || g_strcmp0(room, c->woke_room) == 0)
		return;
	g_free(c->woke_room);
	c->woke_room = g_strdup(room);
	if (!g_hash_table_contains(self->sims, room) && lf_server_get_room(self->server, room) != NULL &&
	    !g_hash_table_contains(self->forgotten, room))
		sim_open(self, room);
}

static void
on_room_opened(
	LfServer     *server,
	LfServerRoom *room,
	gpointer      user_data
){
	(void)server;
	sim_open(LF_SERVER_WORLD(user_data), lf_server_room_get_key(room));
}

/* ------------------------------------------------------------------ */
/* Life cycle                                                         */

static void
lf_server_world_finalize(GObject *object)
{
	LfServerWorld *self;

	self = LF_SERVER_WORLD(object);
	g_clear_pointer(&self->guest_awards, g_hash_table_unref);
	g_clear_object(&self->source);
	g_clear_object(&self->empty);
	g_clear_object(&self->templates);
	g_clear_object(&self->clock);
	g_clear_pointer(&self->sims, g_hash_table_unref);
	g_clear_pointer(&self->forgotten, g_hash_table_unref);
	g_clear_pointer(&self->characters, g_hash_table_unref);
	g_clear_pointer(&self->schedules, g_ptr_array_unref);
	g_clear_pointer(&self->pending, g_ptr_array_unref);
	g_clear_pointer(&self->providers, g_ptr_array_unref);
	g_clear_pointer(&self->sections, g_ptr_array_unref);
	g_clear_pointer(&self->rand, g_rand_free);
	g_clear_object(&self->random);
	g_clear_object(&self->maps);
	g_clear_pointer(&self->healers, g_ptr_array_unref);
	g_clear_pointer(&self->guest_awards, g_hash_table_unref);
	g_clear_pointer(&self->catalogue, lf_content_catalogue_unref);
	g_clear_object(&self->weather);
	g_clear_pointer(&self->missiles, g_ptr_array_unref);
	g_clear_pointer(&self->levels, g_hash_table_unref);
	g_clear_object(&self->enemies);
	g_clear_object(&self->magic);
	if (self->harm_destroy != NULL)
		self->harm_destroy(self->harm_data);
	if (self->foe_maker_destroy != NULL)
		self->foe_maker_destroy(self->foe_maker_data);
	if (self->guild_travel_destroy != NULL)
		self->guild_travel_destroy(self->guild_travel_data);
	memset(self->key, 0, sizeof(self->key));
	G_OBJECT_CLASS(lf_server_world_parent_class)->finalize(object);
}

static void
lf_server_world_class_init(LfServerWorldClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_server_world_finalize;

	/* LfServerWorld::event-due (name, occurrence) */
	signals[SIGNAL_EVENT_DUE] = g_signal_new("event-due", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_STRING, G_TYPE_UINT64);
	/* LfServerWorld::foe-died (room, object id, killer) */
	signals[SIGNAL_FOE_DIED] = g_signal_new("foe-died", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 3, G_TYPE_STRING, G_TYPE_UINT,
		G_TYPE_STRING);
	/* LfServerWorld::travelled (account, target): U19.1, a journey's wait
	 * ended and the player may arrive at the map pixel of the target */
	signals[SIGNAL_TRAVELLED] = g_signal_new("travelled", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_STRING, G_TYPE_UINT64);
	/* LfServerWorld::foe-hurt (room, object id, account, damage, health left) */
	signals[SIGNAL_FOE_HURT] = g_signal_new("foe-hurt", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 5, G_TYPE_STRING, G_TYPE_UINT,
		G_TYPE_STRING, G_TYPE_UINT, G_TYPE_UINT);
	/* LfServerWorld::encounter (room, foe id, mobile, account) (G1) */
	signals[SIGNAL_ENCOUNTER] = g_signal_new("encounter", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 4, G_TYPE_STRING, G_TYPE_UINT,
		G_TYPE_INT, G_TYPE_STRING);
	/* LfServerWorld::player-died (account, room) */
	signals[SIGNAL_PLAYER_DIED] = g_signal_new("player-died", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_STRING, G_TYPE_STRING);
	/* LfServerWorld::player-harmed (attacker, victim, action, damage, down) (U17.5) */
	signals[SIGNAL_PLAYER_HARMED] = g_signal_new("player-harmed", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 5, G_TYPE_STRING, G_TYPE_STRING,
		G_TYPE_INT, G_TYPE_UINT, G_TYPE_BOOLEAN);
}

static void
schedule_free(gpointer data)
{
	g_free(((Schedule *)data)->name);
	g_free(data);
}

static void
lf_server_world_init(LfServerWorld *self)
{
	self->sims = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, sim_free);
	self->forgotten = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->characters = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, character_free);
	self->schedules = g_ptr_array_new_with_free_func(schedule_free);
	self->pending = g_ptr_array_new_with_free_func(pending_free);
	self->rand = g_rand_new();
	self->random = lf_random_new((guint64)g_random_int() << 32 | g_random_int());
	self->weather = lf_weather_new(NULL, NULL);
	self->weather_day = -1;
	self->clock = lf_world_time_new();
	self->empty = LF_SERVER_ROOM_SOURCE(lf_server_plan_source_new());
	self->next_item = 1;
	self->levels = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_object_unref);
	self->missiles = g_ptr_array_new_with_free_func(missile_free);
	self->catalogue = lf_content_catalogue_ref(lf_content_catalogue_get_builtin());
}

LfServerWorld *
lf_server_world_new(
	LfServer  *server,
	GError   **error
){
	g_autoptr(LfServerWorld) self = NULL;
	g_autoptr(GVariant) record = NULL;
	g_autoptr(GError) local = NULL;

	g_return_val_if_fail(LF_IS_SERVER(server), NULL);

	self = (LfServerWorld *)g_object_new(LF_TYPE_SERVER_WORLD, NULL);
	self->server = server;
	if (!load_key(self, error))
		return NULL;
	lf_world_time_set_time_scale(self->clock, lf_server_config_get_world_time_scale(config(self)));
	lf_world_time_set_classic_start(self->clock);

	record = lf_server_store_load_record(lf_server_get_store(server), LF_SERVER_RECORD_WORLD, NULL,
	                                     &local);
	if (record != NULL) {
		g_autoptr(GVariant) clock = NULL;
		g_autoptr(GVariant) receipts = NULL;
		guint64 seconds;

		clock = g_variant_lookup_value(record, "clock", G_VARIANT_TYPE_VARDICT);
		receipts = g_variant_lookup_value(record, "receipts", G_VARIANT_TYPE_VARDICT);
		if (clock != NULL && g_variant_lookup(clock, "seconds", "t", &seconds))
			lf_world_time_from_seconds(self->clock, seconds);
		/* clock v2: the day's weather survives a restart */
		if (clock != NULL) {
			g_autoptr(GVariant) weather = NULL;
			gint64 day;

			weather = g_variant_lookup_value(clock, "weather", G_VARIANT_TYPE_BYTESTRING);
			if (g_variant_lookup(clock, "weather-day", "x", &day) && day >= 0 && weather != NULL &&
			    g_variant_get_size(weather) == LF_WORLD_WEATHER_SLOTS) {
				const guint8 *values;
				guint i;

				values = (const guint8 *)g_variant_get_data(weather);
				for (i = 0; i < LF_WORLD_WEATHER_SLOTS; i++)
					if (values[i] < LF_WEATHER_TYPE_COUNT)
						lf_weather_set_climate_weather(self->weather, (LfWeatherClimate)i,
						                               (LfWeatherType)values[i]);
				self->weather_day = day;
			}
		}
		if (receipts != NULL) {
			(void)g_variant_lookup(receipts, "serial", "t", &self->serial);
			if (!g_variant_lookup(receipts, "next-item", "t", &self->next_item) ||
			    self->next_item == 0)
				self->next_item = 1;
		}
	} else if (!g_error_matches(local, LF_ERROR, LF_ERROR_NOT_FOUND)) {
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}

	g_signal_connect_object(server, "player-joined", G_CALLBACK(on_player_joined), self,
	                        (GConnectFlags)0);
	g_signal_connect_object(server, "player-left", G_CALLBACK(on_player_left), self,
	                        (GConnectFlags)0);
	g_signal_connect_object(server, "room-opened", G_CALLBACK(on_room_opened), self,
	                        (GConnectFlags)0);
	g_signal_connect_object(lf_server_get_groups(server), "item-awarded",
	                        G_CALLBACK(on_item_awarded), self, (GConnectFlags)0);
	self->last_clock_us = now_us(self);
	self->last_save_us = self->last_clock_us;
	return g_steal_pointer(&self);
}

/* ------------------------------------------------------------------ */
/* Public API                                                         */

void
lf_server_world_set_room_source(
	LfServerWorld      *self,
	LfServerRoomSource *source
){
	g_return_if_fail(LF_IS_SERVER_WORLD(self));
	g_return_if_fail(source == NULL || LF_IS_SERVER_ROOM_SOURCE(source));
	g_set_object(&self->source, source);
}

LfServerRoomSource *
lf_server_world_get_room_source(LfServerWorld *self)
{
	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), NULL);
	return self->source;
}

void
lf_server_world_set_item_templates(
	LfServerWorld       *self,
	LfItemTemplateTable *templates
){
	g_return_if_fail(LF_IS_SERVER_WORLD(self));
	g_set_object(&self->templates, templates);
}

void
lf_server_world_set_seed(
	LfServerWorld *self,
	guint32        seed
){
	g_return_if_fail(LF_IS_SERVER_WORLD(self));
	g_rand_set_seed(self->rand, seed);
	g_clear_object(&self->random);
	self->random = lf_random_new((guint64)seed);
}

gboolean
lf_server_world_is_room_run(
	LfServerWorld *self,
	const gchar   *key
){
	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);
	return key != NULL && g_hash_table_contains(self->sims, key);
}

GVariant *
lf_server_world_describe_room(
	LfServerWorld *self,
	const gchar   *key
){
	g_autoptr(GPtrArray) players = NULL;
	GVariantBuilder foes;
	GVariantBuilder doors;
	GVariantBuilder containers;
	GVariantBuilder npcs;
	GVariantBuilder props;
	GVariantDict dict;
	GHashTableIter iter;
	gpointer value;
	Sim *sim;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), NULL);

	sim = key != NULL ? (Sim *)g_hash_table_lookup(self->sims, key) : NULL;
	if (sim == NULL)
		return NULL;
	g_variant_builder_init(&foes, G_VARIANT_TYPE("a(usbuddd)"));
	g_variant_builder_init(&containers, G_VARIANT_TYPE("a(usuu)"));
	g_hash_table_iter_init(&iter, sim->foes);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Foe *foe;

		foe = (Foe *)value;
		g_variant_builder_add(&foes, "(usbuddd)", foe->id, foe->name, foe->alive,
		                      (guint32)foe->health, foe->pos[0], foe->pos[1], foe->pos[2]);
		if (!foe->alive)
			g_variant_builder_add(&containers, "(usuu)", foe->id, foe->name, (guint32)foe->gold,
			                      (guint32)foe->items->len);
	}
	g_variant_builder_init(&doors, G_VARIANT_TYPE("a(ubb)"));
	g_hash_table_iter_init(&iter, sim->doors);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		g_variant_builder_add(&doors, "(ubb)", ((Door *)value)->id, ((Door *)value)->open,
		                      ((Door *)value)->locked);
	g_hash_table_iter_init(&iter, sim->containers);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Container *container;

		container = (Container *)value;
		g_variant_builder_add(&containers, "(usuu)", container->id, container->name,
		                      (guint32)container->gold, (guint32)container->items->len);
	}
	/* G2: the people and the props */
	g_variant_builder_init(&npcs, G_VARIANT_TYPE("a(usuddd)"));
	g_variant_builder_init(&props, G_VARIANT_TYPE("a(usuddd)"));
	g_hash_table_iter_init(&iter, sim->figures);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Figure *figure;

		figure = (Figure *)value;
		g_variant_builder_add(figure->kind == LF_ONLINE_ENTITY_NPC ? &npcs : &props, "(usuddd)", figure->id,
		                      figure->name, figure->flags, figure->pos[0], figure->pos[1], figure->pos[2]);
	}
	players = lf_server_list_room_players(self->server, key);
	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert_value(&dict, "npcs", g_variant_builder_end(&npcs));
	g_variant_dict_insert_value(&dict, "props", g_variant_builder_end(&props));
	g_variant_dict_insert_value(&dict, "foes", g_variant_builder_end(&foes));
	g_variant_dict_insert_value(&dict, "doors", g_variant_builder_end(&doors));
	g_variant_dict_insert_value(&dict, "containers", g_variant_builder_end(&containers));
	g_variant_dict_insert(&dict, "players", "u", (guint32)players->len);
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

guint64
lf_server_world_get_entity_id(
	LfServerWorld *self,
	const gchar   *key,
	guint32        object_id
){
	Sim *sim;
	gpointer found;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), 0);

	sim = key != NULL ? (Sim *)g_hash_table_lookup(self->sims, key) : NULL;
	if (sim == NULL)
		return 0;
	found = g_hash_table_lookup(sim->foes, GUINT_TO_POINTER(object_id));
	if (found != NULL)
		return ((Foe *)found)->entity;
	found = g_hash_table_lookup(sim->doors, GUINT_TO_POINTER(object_id));
	if (found != NULL)
		return ((Door *)found)->entity;
	found = g_hash_table_lookup(sim->containers, GUINT_TO_POINTER(object_id));
	if (found != NULL)
		return ((Container *)found)->entity;
	found = g_hash_table_lookup(sim->figures, GUINT_TO_POINTER(object_id));
	return found != NULL ? ((Figure *)found)->entity : 0;
}

guint64
lf_server_world_get_world_seconds(LfServerWorld *self)
{
	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), 0);
	return lf_world_time_to_seconds(self->clock);
}

void
lf_server_world_set_world_seconds(
	LfServerWorld *self,
	guint64        seconds
){
	GHashTableIter iter;
	gpointer value;

	g_return_if_fail(LF_IS_SERVER_WORLD(self));

	lf_world_time_from_seconds(self->clock, seconds);
	self->clock_frac = 0.0;
	g_hash_table_iter_init(&iter, self->characters);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		if (((Character *)value)->online)
			send_clock(self, ((Character *)value)->account);
}

gboolean
lf_server_world_schedule(
	LfServerWorld *self,
	const gchar   *name,
	guint64        period,
	guint64        offset,
	gboolean       announce
){
	Schedule *schedule;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);

	if (name == NULL || name[0] == '\0' || strlen(name) > 64 || !g_utf8_validate(name, -1, NULL) ||
	    period < 60)
		return FALSE;
	lf_server_world_unschedule(self, name);
	schedule = g_new0(Schedule, 1);
	schedule->name = g_strdup(name);
	schedule->period = period;
	schedule->offset = offset % period;
	schedule->announce = announce;
	schedule->last = -1;
	g_ptr_array_add(self->schedules, schedule);
	return TRUE;
}

gboolean
lf_server_world_unschedule(
	LfServerWorld *self,
	const gchar   *name
){
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);

	for (i = 0; i < self->schedules->len; i++) {
		if (g_strcmp0(((Schedule *)g_ptr_array_index(self->schedules, i))->name, name) == 0) {
			g_ptr_array_remove_index(self->schedules, i);
			return TRUE;
		}
	}
	return FALSE;
}

GVariant *
lf_server_world_get_character(
	LfServerWorld *self,
	const gchar   *account
){
	g_autoptr(GVariant) record = NULL;
	GVariantDict dict;
	Character *c;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), NULL);

	c = character_get(self, account);
	if (c != NULL) {
		g_autoptr(GVariant) section = g_variant_ref_sink(character_section(c));

		g_variant_dict_init(&dict, section);
		g_variant_dict_insert_value(&dict, "items", items_to_variant(c->items));
		return g_variant_ref_sink(g_variant_dict_end(&dict));
	}
	if (account == NULL || !lf_online_account_is_valid(account))
		return NULL;
	record = lf_server_store_load_record(lf_server_get_store(self->server),
	                                     LF_SERVER_RECORD_CHARACTER, account, NULL);
	if (record == NULL)
		return NULL;
	{
		g_autoptr(GVariant) section = NULL;
		g_autoptr(GVariant) inventory = NULL;
		g_autoptr(GVariant) items = NULL;

		section = g_variant_lookup_value(record, "character", G_VARIANT_TYPE_VARDICT);
		if (section == NULL)
			return NULL;
		inventory = g_variant_lookup_value(record, "inventory", G_VARIANT_TYPE_VARDICT);
		items = inventory != NULL ? g_variant_lookup_value(inventory, "items",
		                                                   G_VARIANT_TYPE("a(tsyuay)")) : NULL;
		g_variant_dict_init(&dict, section);
		g_variant_dict_insert_value(&dict, "items", items != NULL ? g_variant_ref(items)
		                            : g_variant_new_array(G_VARIANT_TYPE("(tsyuay)"), NULL, 0));
		return g_variant_ref_sink(g_variant_dict_end(&dict));
	}
}

void
lf_server_world_set_content_catalogue(
	LfServerWorld      *self,
	LfContentCatalogue *catalogue
){
	GHashTableIter iter;
	gpointer value;

	g_return_if_fail(LF_IS_SERVER_WORLD(self));
	g_return_if_fail(catalogue != NULL);

	lf_content_catalogue_ref(catalogue);
	g_clear_pointer(&self->catalogue, lf_content_catalogue_unref);
	self->catalogue = catalogue;
	/* the playing characters' ledgers keep their ids, which now mean the new entries */
	g_hash_table_iter_init(&iter, self->characters);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		if (((Character *)value)->ledger != NULL)
			lf_content_ledger_set_catalogue(((Character *)value)->ledger, catalogue);
}

LfMapsFile *
lf_server_world_get_maps(LfServerWorld *self)
{
	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), NULL);
	return self->maps;
}

gboolean
lf_server_world_room_runs_foes(
	LfServerWorld *self,
	const gchar   *key
){
	Sim *sim;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);

	sim = key != NULL ? (Sim *)g_hash_table_lookup(self->sims, key) : NULL;
	return sim != NULL && g_hash_table_size(sim->foes) > 0;
}

gint
lf_server_world_get_foe_mobile(
	LfServerWorld *self,
	const gchar   *key,
	guint32        id
){
	Sim *sim;
	Foe *foe;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), -1);

	sim = key != NULL ? (Sim *)g_hash_table_lookup(self->sims, key) : NULL;
	foe = sim != NULL ? (Foe *)g_hash_table_lookup(sim->foes, GUINT_TO_POINTER(id)) : NULL;
	return foe != NULL ? (gint)foe->mobile : -1;
}

LfContentLedger *
lf_server_world_get_ledger(
	LfServerWorld *self,
	const gchar   *account
){
	Character *c;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), NULL);

	c = character_get(self, account);
	return c != NULL ? c->ledger : NULL;
}

gint
lf_server_world_get_renown(
	LfServerWorld *self,
	const gchar   *account
){
	g_autoptr(GVariant) character = NULL;
	gint32 renown;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), 0);

	character = lf_server_world_get_character(self, account);
	if (character == NULL || !g_variant_lookup(character, "renown", "i", &renown))
		return 0;
	return renown;
}

gboolean
lf_server_world_add_renown(
	LfServerWorld *self,
	const gchar   *account,
	gint           delta,
	const gchar   *reason
){
	Character *c;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);

	c = character_get(self, account);
	if (c == NULL || !c->online)
		return FALSE;
	change_renown(self, c, delta, reason);
	return TRUE;
}

gboolean
lf_server_world_give_gold(
	LfServerWorld *self,
	const gchar   *account,
	guint          gold,
	const gchar   *reason
){
	Character *c;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);

	c = character_get(self, account);
	if (c == NULL || !c->online)
		return FALSE;
	grant_gold(self, c, gold, "reward", reason != NULL ? reason : "the realm");
	send_character(self, c);
	character_save(self, c);
	return TRUE;
}

void
lf_server_world_set_maps(
	LfServerWorld *self,
	LfMapsFile    *maps
){
	g_return_if_fail(LF_IS_SERVER_WORLD(self));
	g_set_object(&self->maps, maps);
	/* the gaps unit G5: the healers stand on the new map */
	g_clear_pointer(&self->healers, g_ptr_array_unref);
	self->healers_tried = FALSE;
}

gint
lf_server_world_get_room_region(
	LfServerWorld *self,
	const gchar   *room
){
	LfOnlineSpaceKind kind;
	gint x;
	gint y;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), -1);

	if (self->maps == NULL || !lf_online_room_key_parse(room, &kind, &x, &y) ||
	    g_str_has_prefix(room, "interior:custom:"))
		return -1;
	return lf_maps_file_get_region_for_map_pixel(self->maps, x, y);
}

gint64
lf_server_world_get_weather(
	LfServerWorld *self,
	guint8        *slots
){
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), -1);
	g_return_val_if_fail(slots != NULL, -1);

	for (i = 0; i < LF_WORLD_WEATHER_SLOTS; i++)
		slots[i] = (guint8)lf_weather_get_climate_weather(self->weather, (LfWeatherClimate)i);
	return self->weather_day;
}

/* ------------------------------------------------------------------ */
/* U17.3: what the server's bots read                                 */

gboolean
lf_server_world_foreach_foe(
	LfServerWorld   *self,
	const gchar     *key,
	LfServerFoeFunc  func,
	gpointer         user_data
){
	GHashTableIter iter;
	gpointer value;
	Sim *sim;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);
	g_return_val_if_fail(func != NULL, FALSE);

	sim = key != NULL ? (Sim *)g_hash_table_lookup(self->sims, key) : NULL;
	if (sim == NULL)
		return FALSE;
	g_hash_table_iter_init(&iter, sim->foes);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		LfServerFoeView view;
		Foe *foe;

		foe = (Foe *)value;
		/* M19: the town watch is no foe of the players (nor of their bots) */
		if (foe->ally)
			continue;
		view.id = foe->id;
		view.entity = foe->entity;
		view.name = foe->name;
		view.alive = foe->alive;
		view.health = foe->health;
		view.max_health = foe->max_health;
		view.damage_min = foe->damage_min;
		view.damage_max = foe->damage_max;
		view.rank = foe->rank;
		view.affixes = foe->affixes;
		view.level = foe->level;
		memcpy(view.pos, foe->pos, sizeof(view.pos));
		view.yaw = foe->yaw;
		view.target = foe->target;
		func(&view, user_data);
	}
	return TRUE;
}

/* one pile's view: its items for the time of the call */
static void
pile_view_emit(
	guint64           entity,
	guint32           body,
	const gchar      *name,
	const gdouble    *pos,
	guint             gold,
	GPtrArray        *items,
	LfServerPileFunc  func,
	gpointer          user_data
){
	g_autoptr(GArray) views = NULL;
	LfServerPileView view;
	guint i;

	views = g_array_sized_new(FALSE, FALSE, sizeof(LfServerItemView), items->len);
	for (i = 0; i < items->len; i++) {
		LfServerItemView item;

		item.id = ((Item *)g_ptr_array_index(items, i))->id;
		item.name = ((Item *)g_ptr_array_index(items, i))->name;
		item.value = ((Item *)g_ptr_array_index(items, i))->value;
		g_array_append_val(views, item);
	}
	view.entity = entity;
	view.body = body;
	view.name = name;
	memcpy(view.pos, pos, sizeof(view.pos));
	view.gold = gold;
	view.n_items = views->len;
	view.items = (const LfServerItemView *)(gpointer)views->data;
	func(&view, user_data);
}

gboolean
lf_server_world_foreach_pile(
	LfServerWorld    *self,
	const gchar      *key,
	LfServerPileFunc  func,
	gpointer          user_data
){
	GHashTableIter iter;
	gpointer value;
	Sim *sim;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);
	g_return_val_if_fail(func != NULL, FALSE);

	sim = key != NULL ? (Sim *)g_hash_table_lookup(self->sims, key) : NULL;
	if (sim == NULL)
		return FALSE;
	/* the bodies of slain foes are piles too (with the foe's entity) */
	g_hash_table_iter_init(&iter, sim->foes);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Foe *foe;

		foe = (Foe *)value;
		if (!foe->alive && (foe->gold > 0 || foe->items->len > 0))
			pile_view_emit(foe->entity, foe->id, foe->name, foe->pos, foe->gold, foe->items, func,
			               user_data);
	}
	g_hash_table_iter_init(&iter, sim->containers);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Container *container;

		container = (Container *)value;
		if (container->gold > 0 || container->items->len > 0)
			pile_view_emit(container->entity, 0, container->name, container->pos, container->gold,
			               container->items, func, user_data);
	}
	return TRUE;
}

gboolean
lf_server_world_get_vitals(
	LfServerWorld  *self,
	const gchar    *account,
	LfServerVitals *out
){
	Character *c;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);
	g_return_val_if_fail(out != NULL, FALSE);

	c = account != NULL ? character_get(self, account) : NULL;
	if (c == NULL || !c->online) {
		memset(out, 0, sizeof(*out));
		return FALSE;
	}
	out->level = c->level;
	out->health = c->health;
	out->max_health = c->max_health;
	out->magicka = c->magicka;
	out->max_magicka = c->max_magicka;
	out->dead = c->dead;
	out->resting = c->resting;
	out->last_target = c->last_target;
	out->gold = c->gold;
	out->kills = c->kills;
	out->deaths = c->deaths;
	out->items = c->items->len;
	return TRUE;
}

gboolean
lf_server_world_shape_guest(
	LfServerWorld *self,
	const gchar   *account,
	const gchar   *class_name,
	guint          level,
	guint          max_health,
	guint          max_magicka,
	const guint8  *attributes
){
	Character *c;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);

	c = account != NULL ? character_get(self, account) : NULL;
	/* only a guest's character: a stored one is the player's own */
	if (c == NULL || !c->guest || level == 0 || max_health == 0)
		return FALSE;
	g_free(c->class_name);
	c->class_name = g_strdup(class_name != NULL ? class_name : "");
	c->level = MIN(level, (guint)IMPORT_MAX_LEVEL);
	c->max_health = max_health;
	c->health = max_health;
	c->max_magicka = max_magicka;
	c->magicka = max_magicka;
	if (attributes != NULL)
		for (i = 0; i < LF_WORLD_ATTRIBUTES; i++)
			c->attributes[i] = CLAMP(attributes[i], 1, 100);
	c->dirty = FALSE;
	return TRUE;
}

gint64
lf_server_world_now_us(LfServerWorld *self)
{
	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), 0);
	return now_us(self);
}

const gchar *
lf_server_world_get_foe_target(
	LfServerWorld *self,
	const gchar   *key,
	guint64        entity
){
	gpointer found;
	gint kind;
	Sim *sim;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), NULL);

	sim = key != NULL ? (Sim *)g_hash_table_lookup(self->sims, key) : NULL;
	found = sim != NULL ? sim_find_entity(sim, entity, &kind) : NULL;
	if (found == NULL || kind != 0 || !((Foe *)found)->alive)
		return NULL;
	return ((Foe *)found)->target;
}

gboolean
lf_server_world_get_spawn(
	LfServerWorld *self,
	const gchar   *key,
	gdouble       *out_position
){
	Sim *sim;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);
	g_return_val_if_fail(out_position != NULL, FALSE);

	sim = key != NULL ? (Sim *)g_hash_table_lookup(self->sims, key) : NULL;
	if (sim == NULL)
		return FALSE;
	memcpy(out_position, sim->spawn, sizeof(sim->spawn));
	return TRUE;
}

gboolean
lf_server_world_get_foe(
	LfServerWorld   *self,
	const gchar     *key,
	guint64          entity,
	LfServerFoeView *out
){
	gpointer found;
	gint kind;
	Sim *sim;
	Foe *foe;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);
	g_return_val_if_fail(out != NULL, FALSE);

	sim = key != NULL ? (Sim *)g_hash_table_lookup(self->sims, key) : NULL;
	found = sim != NULL ? sim_find_entity(sim, entity, &kind) : NULL;
	if (found == NULL || kind != 0)
		return FALSE;
	foe = (Foe *)found;
	out->id = foe->id;
	out->entity = foe->entity;
	out->name = foe->name;
	out->alive = foe->alive;
	out->health = foe->health;
	out->max_health = foe->max_health;
	out->damage_min = foe->damage_min;
	out->damage_max = foe->damage_max;
	out->rank = foe->rank;
	out->affixes = foe->affixes;
	out->level = foe->level;
	memcpy(out->pos, foe->pos, sizeof(out->pos));
	out->yaw = foe->yaw;
	out->target = foe->target;
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* U17.5: combat setup                                                */

void
lf_server_world_set_harm_func(
	LfServerWorld    *self,
	LfServerHarmFunc  func,
	gpointer          user_data,
	GDestroyNotify    destroy
){
	g_return_if_fail(LF_IS_SERVER_WORLD(self));

	if (self->harm_destroy != NULL)
		self->harm_destroy(self->harm_data);
	self->harm_func = func;
	self->harm_data = user_data;
	self->harm_destroy = destroy;
}

void
lf_server_world_set_enemies(
	LfServerWorld  *self,
	LfEnemyCatalog *catalog
){
	g_return_if_fail(LF_IS_SERVER_WORLD(self));
	g_return_if_fail(catalog == NULL || LF_IS_ENEMY_CATALOG(catalog));

	g_set_object(&self->enemies, catalog);
}

LfEnemyCatalog *
lf_server_world_get_enemies(LfServerWorld *self)
{
	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), NULL);
	return enemies(self);
}

void
lf_server_world_set_magic(
	LfServerWorld *self,
	LfMagic       *magic
){
	g_return_if_fail(LF_IS_SERVER_WORLD(self));
	g_return_if_fail(magic == NULL || LF_IS_MAGIC(magic));

	g_set_object(&self->magic, magic);
}

/* ------------------------------------------------------------------ */
/* U17.5: what bots need                                              */

gfloat *
lf_server_world_find_path(
	LfServerWorld *self,
	const gchar   *key,
	const gdouble *from,
	const gdouble *to,
	guint         *n_points,
	gboolean      *out_has_level
){
	/* flying foes hang up to two metres over the floor: a path's ends
	 * snap down that far */
	static const gfloat extents[3] = { 1.0f, 2.5f, 1.0f };
	g_autoptr(GError) error = NULL;
	gfloat a[3];
	gfloat b[3];
	gfloat *path;
	guint n;
	Sim *sim;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), NULL);
	g_return_val_if_fail(from != NULL && to != NULL && n_points != NULL, NULL);

	*n_points = 0;
	sim = key != NULL ? (Sim *)g_hash_table_lookup(self->sims, key) : NULL;
	/* G1: an exterior's walk grid (its ground for the heights) */
	if (sim != NULL && (sim->level == NULL || !lrg_nav_level_is_baked(sim->level)) && sim->grid != NULL) {
		guint i;

		if (out_has_level != NULL)
			*out_has_level = TRUE;
		path = lf_walk_grid_find_path(sim->grid, from, to, LF_WALK_GRID_MAX_EXPANDED, &n, NULL);
		self->stats.paths++;
		if (path == NULL)
			return NULL;
		for (i = 0; i < n; i++) {
			gdouble ground;

			path[i * 3 + 1] = sim_ground(sim, path[i * 3], path[i * 3 + 2], &ground) ? (gfloat)ground
			                                                                        : (gfloat)from[1];
		}
		*n_points = n;
		return path;
	}
	if (out_has_level != NULL)
		*out_has_level = sim != NULL && sim->level != NULL && lrg_nav_level_is_baked(sim->level);
	if (sim == NULL || sim->level == NULL || !lrg_nav_level_is_baked(sim->level))
		return NULL;
	point_above(from, 0.0, a);
	point_above(to, 0.0, b);
	/* a bot opens closed doors and picks or bashes locked ones */
	path = lrg_nav_level_find_path(sim->level, a, b, extents, LRG_NAV_DOOR_STATE_LOCKED, 4096, &n,
	                               &error);
	if (path != NULL)
		*n_points = n / 3;
	return path;
}

gdouble
lf_server_world_leg_factor(
	LfServerWorld *self,
	const gchar   *key,
	const gdouble *from,
	const gdouble *to
){
	gfloat a[3];
	gfloat b[3];
	Sim *sim;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), 1.0);
	g_return_val_if_fail(from != NULL && to != NULL, 1.0);

	sim = key != NULL ? (Sim *)g_hash_table_lookup(self->sims, key) : NULL;
	if (sim == NULL || sim->level == NULL)
		return 1.0;
	point_above(from, 0.0, a);
	point_above(to, 0.0, b);
	return lf_server_combat_leg_factor(sim->level, a, b);
}

gboolean
lf_server_world_can_walk(
	LfServerWorld *self,
	const gchar   *key,
	const gdouble *from,
	const gdouble *to
){
	static const gfloat extents[3] = { 1.0f, 1.5f, 1.0f };
	gfloat a[3];
	gfloat b[3];
	Sim *sim;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), TRUE);

	sim = key != NULL ? (Sim *)g_hash_table_lookup(self->sims, key) : NULL;
	/* G1: an exterior's walk grid */
	if (sim != NULL && (sim->level == NULL || !lrg_nav_level_is_baked(sim->level)) && sim->grid != NULL)
		return lf_walk_grid_line_clear(sim->grid, from, to);
	if (sim == NULL || sim->level == NULL || !lrg_nav_level_is_baked(sim->level))
		return TRUE;
	point_above(from, 0.0, a);
	point_above(to, 0.0, b);
	return lrg_nav_level_can_walk(sim->level, a, b, extents, NULL);
}

gboolean
lf_server_world_sees(
	LfServerWorld *self,
	const gchar   *key,
	const gdouble *from,
	const gdouble *to
){
	Sim *sim;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), TRUE);

	sim = key != NULL ? (Sim *)g_hash_table_lookup(self->sims, key) : NULL;
	return sim == NULL || room_sees(sim, from, to);
}

guint64
lf_server_world_door_on_way(
	LfServerWorld *self,
	const gchar   *key,
	const gdouble *from,
	const gdouble *to,
	gboolean      *out_locked
){
	g_autofree guint32 *tags = NULL;
	gfloat leg[6];
	guint n;
	guint i;
	Sim *sim;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), 0);

	sim = key != NULL ? (Sim *)g_hash_table_lookup(self->sims, key) : NULL;
	if (sim == NULL || sim->level == NULL)
		return 0;
	point_above(from, 0.0, leg);
	point_above(to, 0.0, leg + 3);
	tags = lrg_nav_level_find_doors_on_path(sim->level, leg, 6, &n);
	for (i = 0; i < n; i++) {
		Door *door;

		door = (Door *)g_hash_table_lookup(sim->doors, GUINT_TO_POINTER(tags[i]));
		/* the first closed door on the way; reported once within reach */
		if (door != NULL && !door->open) {
			if (distance(from, door->pos) > lf_server_config_get_melee_reach(config(self)) * 0.9)
				return 0;
			if (out_locked != NULL)
				*out_locked = door->locked;
			return door->entity;
		}
	}
	return 0;
}

/* puts @item into @c's items (worn when @wear) */
static void
give_item(
	LfServerWorld *self,
	Character     *c,
	LfItem        *item,
	gboolean       wear
){
	g_autoptr(GBytes) state = NULL;
	g_autofree gchar *name = NULL;
	Item *stored;

	state = lf_server_combat_item_state(item);
	name = lf_item_get_name(item);
	stored = item_new(self->next_item++, name, (guint8)lf_item_get_tier(item),
	                  (guint32)MAX(lf_item_get_value(item), 0), state);
	g_ptr_array_add(c->items, stored);
	if (wear)
		g_array_append_val(c->equipped, stored->id);
}

gboolean
lf_server_world_equip_guest(
	LfServerWorld *self,
	const gchar   *account,
	gint           weapon_template,
	guint          arrows,
	const guint8  *skills
){
	g_autoptr(LfItem) weapon = NULL;
	Character *c;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);

	c = account != NULL ? character_get(self, account) : NULL;
	if (c == NULL || !c->guest)
		return FALSE;
	if (skills != NULL)
		for (i = 0; i < LF_WORLD_SKILLS; i++)
			c->skills[i] = MIN(skills[i], 100);
	c->body_stale = TRUE;
	if (weapon_template < 0)
		return TRUE;
	if (self->templates == NULL)
		return FALSE;
	/* DFU WeaponMaterialTypes.Iron (0) */
	weapon = lf_item_builder_create_weapon(self->templates, weapon_template, 0, LF_MOBILE_GENDER_MALE,
	                                       self->random, NULL);
	if (weapon == NULL)
		return FALSE;
	give_item(self, c, weapon, TRUE);
	if (lf_server_combat_item_is_bow(weapon)) {
		g_autoptr(LfItem) quiver = NULL;

		quiver = lf_server_combat_new_arrows(self->templates, MAX(arrows, 1u), self->random);
		if (quiver != NULL)
			give_item(self, c, quiver, FALSE);
	}
	return TRUE;
}

gboolean
lf_server_world_set_skills(
	LfServerWorld *self,
	const gchar   *account,
	const guint8  *skills
){
	Character *c;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);
	g_return_val_if_fail(skills != NULL, FALSE);

	c = account != NULL ? character_get(self, account) : NULL;
	if (c == NULL || !c->online)
		return FALSE;
	for (i = 0; i < LF_WORLD_SKILLS; i++)
		c->skills[i] = MIN(skills[i], 100);
	c->body_stale = TRUE;
	c->dirty = TRUE;
	return TRUE;
}

gint
lf_server_world_spell_cost(
	LfServerWorld *self,
	const gchar   *account,
	const gchar   *spell
){
	g_autoptr(LfEffectBundleSettings) settings = NULL;
	LfEffectRegistry *registry;
	Character *c;
	gint cost;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), -1);

	c = character_get(self, account);
	settings = spell != NULL ? lf_world_spell_from_text(spell, NULL) : NULL;
	if (c == NULL || settings == NULL)
		return -1;
	character_body(self, c);
	registry = self->magic != NULL ? lf_magic_get_registry(self->magic)
	                               : lf_effect_manager_get_registry(lf_entity_get_effects(c->body));
	lf_magic_total_costs(registry, settings, c->body, NULL, &cost);
	return cost;
}

guint
lf_server_world_count_arrows(
	LfServerWorld *self,
	const gchar   *account
){
	LfItem *bow;
	Character *c;
	guint index;
	guint count;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), 0);

	c = character_get(self, account);
	if (c == NULL || self->templates == NULL ||
	    !find_bow_and_arrows(self, c, &bow, &index, &count))
		return 0;
	return count;
}

void
lf_server_world_get_combat_stats(
	LfServerWorld       *self,
	LfServerCombatStats *out
){
	g_return_if_fail(LF_IS_SERVER_WORLD(self));
	g_return_if_fail(out != NULL);

	*out = self->stats;
}

LrgNavLevel *
lf_server_world_get_room_level(
	LfServerWorld *self,
	const gchar   *key
){
	Sim *sim;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), NULL);

	sim = key != NULL ? (Sim *)g_hash_table_lookup(self->sims, key) : NULL;
	return sim != NULL ? sim->level : NULL;
}

gboolean
lf_server_world_reachable(
	LfServerWorld *self,
	const gchar   *key,
	const gdouble *from,
	const gdouble *to
){
	static const gfloat extents[3] = { 1.0f, 1.5f, 1.0f };
	LrgNavPolyMesh *mesh;
	guint a;
	guint b;
	gfloat p[3];
	gfloat q[3];
	Sim *sim;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), TRUE);

	sim = key != NULL ? (Sim *)g_hash_table_lookup(self->sims, key) : NULL;
	if (sim == NULL || sim->level == NULL || !lrg_nav_level_is_baked(sim->level))
		return TRUE;
	mesh = lrg_nav_level_get_nav_mesh(sim->level);
	point_above(from, 0.0, p);
	point_above(to, 0.0, q);
	if (!lrg_nav_poly_mesh_find_nearest(mesh, p, extents, NULL, &a) ||
	    !lrg_nav_poly_mesh_find_nearest(mesh, q, extents, NULL, &b))
		return FALSE;
	return lrg_nav_poly_mesh_get_polygon_region(mesh, a) == lrg_nav_poly_mesh_get_polygon_region(mesh, b);
}

gint
lf_server_world_check_points(
	LfServerWorld *self,
	const gchar   *key,
	const gdouble *anchor,
	gdouble       *points,
	guint          n
){
	static const gfloat near_box[3] = { 1.0f, 1.5f, 1.0f };
	static const gfloat search_box[3] = { 2.0f, 2.0f, 2.0f };
	g_autoptr(GVariant) plan = NULL;
	g_autoptr(GVariant) geometry = NULL;   /* only asked whether it is there */
	g_autoptr(LrgNavLevel) level = NULL;
	g_autoptr(GError) error = NULL;
	LrgNavPolyMesh *mesh;
	gfloat a[3];
	guint home;
	guint poly;
	guint i;
	gint changed;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), -1);
	g_return_val_if_fail(key != NULL && anchor != NULL && (points != NULL || n == 0), -1);

	plan = lf_server_room_source_build_plan(self->source != NULL ? self->source : self->empty, key, &error);
	if (plan == NULL)
		return -1;
	geometry = g_variant_lookup_value(plan, "geometry", NULL);
	if (geometry == NULL)
		return -1;
	level = room_level(self, key, plan);
	if (level == NULL || !lrg_nav_level_is_baked(level))
		return -1;
	mesh = lrg_nav_level_get_nav_mesh(level);
	point_above(anchor, 0.0, a);
	if (!lrg_nav_poly_mesh_find_nearest(mesh, a, near_box, NULL, &poly))
		return -1;
	home = lrg_nav_poly_mesh_get_polygon_region(mesh, poly);
	changed = 0;
	for (i = 0; i < n; i++) {
		gdouble *point;
		gfloat p[3];
		gfloat on[3];

		point = &points[i * 3];
		point_above(point, 0.0, p);
		if (lrg_nav_poly_mesh_find_nearest(mesh, p, search_box, on, &poly) &&
		    lrg_nav_poly_mesh_get_polygon_region(mesh, poly) == home) {
			if (hypot((gdouble)on[0] - point[0], (gdouble)on[2] - point[2]) <= 0.3)
				continue;
			/* beside a wall or a table: onto the floor next to it */
			point[0] = on[0];
			point[1] = on[1];
			point[2] = on[2];
		} else {
			/* in a wall, or a part of the hall the arrival cannot reach: refused */
			memcpy(point, anchor, 3 * sizeof(gdouble));
		}
		changed++;
	}
	return changed;
}

/* ------------------------------------------------------------------ */
/* M18: the realm character as the market's authority                 */

/* the playing, non-guest realm character of @account, NULL otherwise */
static Character *
realm_character(
	LfServerWorld *self,
	const gchar   *account
){
	Character *c;

	c = character_get(self, account);
	return c != NULL && c->online && !c->guest ? c : NULL;
}

gboolean
lf_server_world_holds_goods(
	LfServerWorld *self,
	const gchar   *account
){
	Character *c;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);
	c = realm_character(self, account);
	return c != NULL && c->imported;
}

gboolean
lf_server_world_holds_materials(
	LfServerWorld *self,
	const gchar   *account
){
	Character *c;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);
	c = realm_character(self, account);
	return c != NULL && c->crafts_imported;
}

/* the uid and template of an item state; FALSE without them */
static gboolean
state_identity(
	GVariant *state,
	guint64  *uid,
	gint32   *template_index
){
	return state != NULL && g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT) &&
	       g_variant_lookup(state, "uid", "t", uid) &&
	       g_variant_lookup(state, "template", "i", template_index);
}

GVariant *
lf_server_world_find_item(
	LfServerWorld  *self,
	const gchar    *account,
	GVariant       *state,
	guint64        *out_id,
	GError        **error
){
	Character *c;
	guint64 uid;
	gint32 template_index;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), NULL);

	c = realm_character(self, account);
	if (c == NULL || !c->imported) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no imported realm character");
		return NULL;
	}
	if (!state_identity(state, &uid, &template_index)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "item: no uid or template");
		return NULL;
	}
	for (i = 0; i < c->items->len; i++) {
		Item *item;
		g_autoptr(GVariant) held = NULL;
		guint64 held_uid;
		gint32 held_template;

		item = (Item *)g_ptr_array_index(c->items, i);
		held = g_variant_ref_sink(g_variant_new_from_bytes(G_VARIANT_TYPE_VARDICT, item->state, FALSE));
		if (!g_variant_is_normal_form(held) || !state_identity(held, &held_uid, &held_template) ||
		    held_uid != uid || held_template != template_index)
			continue;
		/* a worn item stays on the character */
		if (character_wears(c, item->id)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "item: the realm character wears it");
			return NULL;
		}
		if (out_id != NULL)
			*out_id = item->id;
		return g_steal_pointer(&held);
	}
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "item: your realm character does not hold it");
	return NULL;
}

gboolean
lf_server_world_remove_item(
	LfServerWorld *self,
	const gchar   *account,
	guint64        id
){
	Character *c;
	guint index;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);

	c = realm_character(self, account);
	if (c == NULL || items_find(c->items, id, &index) == NULL)
		return FALSE;
	g_ptr_array_remove_index(c->items, index);
	character_save(self, c);
	send_character(self, c);
	return TRUE;
}

gboolean
lf_server_world_add_item(
	LfServerWorld *self,
	const gchar   *account,
	GVariant      *state,
	const gchar   *name,
	guint8         tier,
	guint32        value
){
	g_autoptr(GVariant) normal = NULL;
	g_autoptr(GBytes) bytes = NULL;
	Character *c;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	c = realm_character(self, account);
	if (c == NULL || !c->imported)
		return FALSE;
	normal = g_variant_get_normal_form(state);
	bytes = g_variant_get_data_as_bytes(normal);
	g_ptr_array_add(c->items, item_new(self->next_item++, name != NULL ? name : "item", tier, value, bytes));
	character_save(self, c);
	send_character(self, c);
	return TRUE;
}

gboolean
lf_server_world_take_gold(
	LfServerWorld  *self,
	const gchar    *account,
	gint64          gold,
	GError        **error
){
	Character *c;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);

	c = realm_character(self, account);
	if (c == NULL || !c->imported) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no imported realm character");
		return FALSE;
	}
	if (gold <= 0 || gold > (gint64)c->gold) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "gold: your realm character does not have %"
		            G_GINT64_FORMAT " pieces", gold);
		return FALSE;
	}
	c->gold -= (guint)gold;
	character_save(self, c);
	send_character(self, c);
	return TRUE;
}

gboolean
lf_server_world_add_gold(
	LfServerWorld *self,
	const gchar   *account,
	gint64         gold
){
	Character *c;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);

	c = realm_character(self, account);
	if (c == NULL || !c->imported || gold <= 0)
		return FALSE;
	c->gold = (guint)MIN((guint64)c->gold + (guint64)gold, (guint64)LF_WORLD_MAX_GOLD);
	character_save(self, c);
	send_character(self, c);
	return TRUE;
}

gint64
lf_server_world_get_materials(
	LfServerWorld *self,
	const gchar   *account,
	const gchar   *resource
){
	Character *c;
	gint64 *count;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), -1);

	c = realm_character(self, account);
	if (c == NULL)
		return -1;
	count = (gint64 *)g_hash_table_lookup(c->materials, resource);
	return count != NULL ? *count : 0;
}

gboolean
lf_server_world_take_materials(
	LfServerWorld  *self,
	const gchar    *account,
	const gchar    *resource,
	gint64          count,
	GError        **error
){
	Character *c;
	gint64 *held;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);

	c = realm_character(self, account);
	if (c == NULL || !c->crafts_imported) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no realm character with imported crafts");
		return FALSE;
	}
	held = (gint64 *)g_hash_table_lookup(c->materials, resource);
	if (count <= 0 || held == NULL || *held < count) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "materials: your realm character does not hold that many");
		return FALSE;
	}
	*held -= count;
	if (*held == 0)
		g_hash_table_remove(c->materials, resource);
	character_save(self, c);
	return TRUE;
}

gboolean
lf_server_world_add_materials(
	LfServerWorld *self,
	const gchar   *account,
	const gchar   *resource,
	gint64         count
){
	Character *c;
	gint64 *held;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);

	c = realm_character(self, account);
	if (c == NULL || !c->crafts_imported || count <= 0 ||
	    !lf_craft_resource_parse(resource, NULL, NULL))
		return FALSE;
	held = (gint64 *)g_hash_table_lookup(c->materials, resource);
	if (held == NULL) {
		held = g_new0(gint64, 1);
		g_hash_table_replace(c->materials, g_strdup(resource), held);
	}
	*held = MIN(*held + count, LF_SERVER_WORLD_MAX_MATERIALS);
	character_save(self, c);
	return TRUE;
}

gboolean
lf_server_world_import_crafts(
	LfServerWorld  *self,
	const gchar    *account,
	GVariant       *materials,
	GError        **error
){
	return lf_server_world_import_crafts_with(self, account, materials, LF_SERVER_RECORD_CHARACTER, NULL, NULL,
	                                          error);
}

/*
 * lf_server_world_import_crafts_with:
 * The gaps unit (M18 left a crash between the crafter record's write and
 * the character's leaving the materials out): the realm character's new
 * state (the materials, the mark) and @with_sections of the record
 * @with_kind / @with_name (the crafter's professions) are written in one
 * store transaction (lf_server_store_save_records(): all or none), and
 * only then take effect in memory, so an import happens exactly once:
 * a crash before the commit leaves neither, after it both.  The
 * character's state is built on a copy of its materials, given back when
 * the transaction fails.
 */
gboolean
lf_server_world_import_crafts_with(
	LfServerWorld       *self,
	const gchar         *account,
	GVariant            *materials,
	LfServerRecordKind   with_kind,
	const gchar         *with_name,
	GVariant            *with_sections,
	GError             **error
){
	g_autoptr(GVariant) owned_with = NULL;
	g_autoptr(GHashTable) before = NULL;
	g_autofree gchar *body = NULL;
	g_autoptr(GVariant) receipt = NULL;
	GVariantIter iter;
	const gchar *resource;
	gint64 count;
	gint64 total;
	Character *c;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);

	g_return_val_if_fail(with_sections == NULL || with_name != NULL, FALSE);

	owned_with = with_sections != NULL ? g_variant_ref_sink(with_sections) : NULL;
	c = character_get(self, account);
	if (c == NULL || !c->online || c->guest) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "guests have no realm character");
		return FALSE;
	}
	if (c->crafts_imported) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the crafts were imported into this account already");
		return FALSE;
	}
	if (materials != NULL && !g_variant_is_of_type(materials, G_VARIANT_TYPE("a{sx}"))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "materials: not a{sx}");
		return FALSE;
	}
	total = 0;
	if (materials != NULL) {
		g_variant_iter_init(&iter, materials);
		while (g_variant_iter_next(&iter, "{&sx}", &resource, &count)) {
			if (count <= 0 || count > LF_SERVER_WORLD_MAX_MATERIALS ||
			    !lf_craft_resource_parse(resource, NULL, NULL)) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "materials: a bad stack");
				return FALSE;
			}
			total += count;
		}
	}
	/* --- the new state, on a copy kept to give back --- */
	{
		GHashTableIter it;
		gpointer key;
		gpointer value;

		before = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
		g_hash_table_iter_init(&it, c->materials);
		while (g_hash_table_iter_next(&it, &key, &value))
			g_hash_table_replace(before, g_strdup((const gchar *)key), g_memdup2(value, sizeof(gint64)));
	}
	if (materials != NULL) {
		g_variant_iter_init(&iter, materials);
		while (g_variant_iter_next(&iter, "{&sx}", &resource, &count))
			g_hash_table_replace(c->materials, g_strdup(resource), g_memdup2(&count, sizeof(count)));
	}
	c->crafts_imported = TRUE;
	/* --- one transaction: the character and the companion record --- */
	{
		LfServerRecordKind kinds[2];
		const gchar *names[2];
		GVariant *sections[2];
		guint n;

		kinds[0] = LF_SERVER_RECORD_CHARACTER;
		names[0] = c->account;
		sections[0] = character_sections(c);
		n = 1;
		if (owned_with != NULL) {
			kinds[1] = with_kind;
			names[1] = with_name;
			/* the store sinks and drops each (a full reference: ours stays) */
			sections[1] = owned_with;
			n = 2;
		}
		if (!lf_server_store_save_records(lf_server_get_store(self->server), n, kinds, names, sections,
		                                  error)) {
			/* nothing was written: the character as it was */
			g_hash_table_unref(c->materials);
			c->materials = g_steal_pointer(&before);
			c->crafts_imported = FALSE;
			return FALSE;
		}
	}
	c->dirty = FALSE;
	body = g_strdup_printf("account=%s;materials=%" G_GINT64_FORMAT, c->account, total);
	receipt = issue_receipt(self, c, "crafts-import", body);
	send_receipt(self, c, receipt);
	return TRUE;
}

gboolean
lf_server_world_crafts_imported(
	LfServerWorld *self,
	const gchar   *account
){
	Character *c;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);
	c = character_get(self, account);
	return c != NULL && c->crafts_imported;
}

/* ------------------------------------------------------------------ */
/* U19.2: what PvP needs of the world                                 */

gint64
lf_server_world_now_unix(LfServerWorld *self)
{
	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), 0);
	return now_unix(self);
}

void
lf_server_world_refuse(
	LfServerWorld *self,
	const gchar   *account,
	const gchar   *why
){
	g_return_if_fail(LF_IS_SERVER_WORLD(self));
	refuse(self, account, why);
}

gboolean
lf_server_world_get_pvp_tally(
	LfServerWorld     *self,
	const gchar       *account,
	LfServerPvpTally  *out,
	gchar           ***out_titles
){
	Character *c;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);
	g_return_val_if_fail(out != NULL, FALSE);

	if (out_titles != NULL)
		*out_titles = NULL;
	c = character_get(self, account);
	if (c == NULL || !c->online)
		return FALSE;
	*out = c->pvp;
	if (out_titles != NULL) {
		gchar **titles;

		titles = g_new0(gchar *, c->titles->len + 1);
		for (i = 0; i < c->titles->len; i++)
			titles[i] = g_strdup((const gchar *)g_ptr_array_index(c->titles, i));
		*out_titles = titles;
	}
	return TRUE;
}

/* adds without wrapping around */
static guint
add_saturated(
	guint a,
	guint b
){
	return a > G_MAXUINT32 - b ? G_MAXUINT32 : a + b;
}

static void
tally_add(
	Character              *c,
	const LfServerPvpTally *delta,
	const gchar            *title
){
	guint i;

	c->pvp.honor = add_saturated(c->pvp.honor, delta->honor);
	c->pvp.kills = add_saturated(c->pvp.kills, delta->kills);
	c->pvp.deaths = add_saturated(c->pvp.deaths, delta->deaths);
	c->pvp.duels_won = add_saturated(c->pvp.duels_won, delta->duels_won);
	c->pvp.duels_lost = add_saturated(c->pvp.duels_lost, delta->duels_lost);
	c->pvp.matches_won = add_saturated(c->pvp.matches_won, delta->matches_won);
	c->pvp.matches_lost = add_saturated(c->pvp.matches_lost, delta->matches_lost);
	c->pvp.matches_drawn = add_saturated(c->pvp.matches_drawn, delta->matches_drawn);
	if (title == NULL || title[0] == '\0' || c->titles->len >= LF_PVP_MAX_TITLES)
		return;
	for (i = 0; i < c->titles->len; i++)
		if (g_strcmp0((const gchar *)g_ptr_array_index(c->titles, i), title) == 0)
			return;
	g_ptr_array_add(c->titles, g_strdup(title));
}

gboolean
lf_server_world_add_pvp_tally(
	LfServerWorld           *self,
	const gchar             *account,
	const LfServerPvpTally  *delta,
	const gchar             *title,
	GError                 **error
){
	g_autoptr(GVariant) record = NULL;
	g_autoptr(GVariant) section = NULL;
	g_autoptr(GVariant) inventory = NULL;
	g_autoptr(GError) local = NULL;
	Character *c;
	gboolean ok;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);
	g_return_val_if_fail(account != NULL && delta != NULL, FALSE);

	if (lf_server_account_is_bot(account))
		return TRUE;
	c = character_get(self, account);
	if (c != NULL) {
		if (c->guest)
			return TRUE;
		tally_add(c, delta, title);
		c->dirty = TRUE;
		character_save(self, c);
		return TRUE;
	}

	/* away: the stored character, converted when old, written back */
	if (!lf_online_account_is_valid(account) || g_str_has_prefix(account, "guest-"))
		return TRUE;
	record = lf_server_store_load_record(lf_server_get_store(self->server), LF_SERVER_RECORD_CHARACTER,
	                                     account, &local);
	if (record == NULL) {
		if (g_error_matches(local, LF_ERROR, LF_ERROR_NOT_FOUND))
			return TRUE;
		g_propagate_error(error, g_steal_pointer(&local));
		return FALSE;
	}
	section = g_variant_lookup_value(record, "character", G_VARIANT_TYPE_VARDICT);
	inventory = g_variant_lookup_value(record, "inventory", G_VARIANT_TYPE_VARDICT);
	if (section == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "character %s has no character section",
		            account);
		return FALSE;
	}
	c = character_new(account, self->catalogue);
	character_load_section(self, c, section, inventory);
	/* the gaps unit G5: the other sections are written back as they were
	 * (the skill tally, a running death), never dropped */
	character_load_progress(c, record);
	if (!character_load_spirit(c, record, &local))
		g_clear_error(&local);
	tally_add(c, delta, title);
	ok = lf_server_store_save_record(lf_server_get_store(self->server), LF_SERVER_RECORD_CHARACTER,
	                                 account, character_sections(c), error);
	character_free(c);
	return ok;
}

/* the attacker's reach, interval and the dice; FALSE (refused) or TRUE */
static gboolean
strike_check(
	LfServerWorld *self,
	Character     *c,
	const gdouble *there
){
	gdouble at[3];
	gint64 now;

	if (c->dead) {
		refuse(self, c->account, "you are dead");
		return FALSE;
	}
	if (!lf_server_get_player_position(self->server, c->account, at) ||
	    distance(at, there) > lf_server_config_get_melee_reach(config(self))) {
		refuse(self, c->account, "too far to hit");
		return FALSE;
	}
	now = now_us(self);
	if (c->last_blow_us != 0 &&
	    now - c->last_blow_us < (gint64)(lf_server_config_get_attack_interval(config(self)) *
	                                    G_USEC_PER_SEC)) {
		refuse(self, c->account, "too fast");
		return FALSE;
	}
	c->last_blow_us = now;
	c->resting = FALSE;
	return TRUE;
}

LfServerStrike
lf_server_world_strike_player(
	LfServerWorld *self,
	const gchar   *account,
	const gchar   *victim,
	gboolean       lethal,
	guint         *out_damage
){
	Character *c;
	Character *v;
	gdouble there[3];
	guint64 attacker_entity;
	guint64 victim_entity;
	guint damage;
	gboolean down;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), LF_SERVER_STRIKE_REFUSED);

	if (out_damage != NULL)
		*out_damage = 0;
	c = character_get(self, account);
	v = character_get(self, victim);
	if (c == NULL)
		return LF_SERVER_STRIKE_REFUSED;
	if (v == NULL || !v->online || v->dead ||
	    g_strcmp0(lf_server_get_player_room(self->server, account),
	              lf_server_get_player_room(self->server, victim)) != 0 ||
	    !lf_server_get_player_position(self->server, victim, there)) {
		refuse(self, account, "nobody to hit there");
		return LF_SERVER_STRIKE_REFUSED;
	}
	if (!strike_check(self, c, there))
		return LF_SERVER_STRIKE_REFUSED;
	attacker_entity = lf_server_get_player_entity_id(self->server, account);
	victim_entity = lf_server_get_player_entity_id(self->server, victim);
	c->last_target = victim_entity;

	/* the struck stop resting and journeying */
	if (v->resting) {
		v->resting = FALSE;
		send_event(self, v->account, LF_WORLD_EVENT_RESTING, 0, NULL, "attacked", 0);
	}
	travel_stop(self, v, "attacked");

	/* a tenth of the blows between players miss */
	if (g_rand_int_range(self->rand, 0, 10) == 0) {
		send_event(self, account, LF_WORLD_EVENT_MISSED, victim_entity, v->name, NULL, 0);
		return LF_SERVER_STRIKE_MISSED;
	}
	damage = player_damage(self, c);
	down = FALSE;
	if (damage >= v->health) {
		down = TRUE;
		/* a duel's blow leaves one point: the loser yields */
		damage = lethal ? v->health : (v->health > 0 ? v->health - 1 : 0);
	}
	v->health -= damage;
	v->dirty = TRUE;
	if (out_damage != NULL)
		*out_damage = damage;
	send_event(self, v->account, LF_WORLD_EVENT_HIT, attacker_entity,
	           lf_server_get_player_display_name(self->server, account), NULL, (gint)damage);
	send_event(self, account, LF_WORLD_EVENT_DAMAGED, victim_entity,
	           lf_server_get_player_display_name(self->server, victim),
	           down ? (lethal ? "dead" : "yielded") : NULL, (gint)damage);
	return down ? LF_SERVER_STRIKE_DOWN : LF_SERVER_STRIKE_HIT;
}

LfServerStrike
lf_server_world_strike_object(
	LfServerWorld *self,
	const gchar   *account,
	const gdouble *position,
	const gchar   *name,
	guint64        entity,
	guint         *out_damage
){
	Character *c;
	guint damage;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), LF_SERVER_STRIKE_REFUSED);
	g_return_val_if_fail(position != NULL, LF_SERVER_STRIKE_REFUSED);

	if (out_damage != NULL)
		*out_damage = 0;
	c = character_get(self, account);
	if (c == NULL || !strike_check(self, c, position))
		return LF_SERVER_STRIKE_REFUSED;
	damage = player_damage(self, c);
	if (out_damage != NULL)
		*out_damage = damage;
	send_event(self, account, LF_WORLD_EVENT_DAMAGED, entity, name, NULL, (gint)damage);
	return LF_SERVER_STRIKE_HIT;
}

void
lf_server_world_pvp_died(
	LfServerWorld *self,
	const gchar   *victim,
	const gchar   *killer,
	gdouble        respawn_seconds
){
	Character *c;

	g_return_if_fail(LF_IS_SERVER_WORLD(self));

	c = character_get(self, victim);
	if (c == NULL || c->dead)
		return;
	c->dead = TRUE;
	c->pvp_dead = TRUE;
	c->resting = FALSE;
	c->health = 0;
	c->dirty = TRUE;
	travel_stop(self, c, "died");
	/* no gold and no renown is lost to another player */
	c->respawn_never = respawn_seconds < 0.0;
	c->respawn_at_us = now_us(self) + (gint64)(MAX(respawn_seconds, 0.0) * G_USEC_PER_SEC);
	send_event(self, c->account, LF_WORLD_EVENT_DIED, lf_server_get_player_entity_id(self->server, killer),
	           lf_server_get_player_display_name(self->server, killer), NULL, 0);
	send_character(self, c);
	g_signal_emit(self, signals[SIGNAL_PLAYER_DIED], 0, c->account,
	              lf_server_get_player_room(self->server, c->account));
}

gboolean
lf_server_world_revive(
	LfServerWorld *self,
	const gchar   *account,
	gboolean       full
){
	Character *c;
	gboolean was_dead;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);

	c = character_get(self, account);
	if (c == NULL || !c->online)
		return FALSE;
	was_dead = c->dead;
	c->dead = FALSE;
	c->pvp_dead = FALSE;
	c->respawn_never = FALSE;
	c->health = full ? c->max_health : MAX(c->health, MAX(c->max_health / 2, 1u));
	if (full)
		c->magicka = c->max_magicka;
	c->dirty = TRUE;
	send_event(self, c->account, was_dead ? LF_WORLD_EVENT_RESPAWNED : LF_WORLD_EVENT_HEALED, 0, NULL, NULL,
	           (gint)c->health);
	send_character(self, c);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* M19: what the raids read and set                                   */

static void
provider_free(gpointer data)
{
	Provider *provider;

	provider = (Provider *)data;
	if (provider->destroy != NULL)
		provider->destroy(provider->data);
	g_free(provider);
}

void
lf_server_world_add_foe_provider(
	LfServerWorld       *self,
	LfServerFoeProvider  func,
	gpointer             user_data,
	GDestroyNotify       destroy
){
	Provider *provider;

	g_return_if_fail(LF_IS_SERVER_WORLD(self));
	g_return_if_fail(func != NULL);

	if (self->providers == NULL)
		self->providers = g_ptr_array_new_with_free_func(provider_free);
	provider = g_new0(Provider, 1);
	provider->func = func;
	provider->data = user_data;
	provider->destroy = destroy;
	g_ptr_array_add(self->providers, provider);
}

/*
 * The running sim of an open room; a room that is open but plans
 * nothing (an M16 room) gets an empty sim to hold the raid's foes.  NULL
 * when nobody has the room open: the providers fill it when it opens.
 */
static Sim *
sim_ensure(
	LfServerWorld *self,
	const gchar   *key
){
	g_autoptr(GVariant) empty = NULL;
	GVariantDict dict;
	Sim *sim;

	sim = (Sim *)g_hash_table_lookup(self->sims, key);
	if (sim != NULL)
		return sim;
	if (lf_server_get_room(self->server, key) == NULL)
		return NULL;
	sim_open(self, key);
	sim = (Sim *)g_hash_table_lookup(self->sims, key);
	if (sim != NULL)
		return sim;
	g_variant_dict_init(&dict, NULL);
	empty = g_variant_ref_sink(g_variant_dict_end(&dict));
	sim = sim_from_plan(self, key, empty);
	g_hash_table_replace(self->sims, g_strdup(key), sim);
	return sim;
}

gboolean
lf_server_world_add_foes(
	LfServerWorld  *self,
	const gchar    *key,
	GVariant       *foes,
	GError        **error
){
	g_autoptr(GVariant) owned = NULL;
	Sim *sim;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);
	g_return_val_if_fail(key != NULL && foes != NULL, FALSE);

	owned = g_variant_ref_sink(foes);
	if (!g_variant_is_of_type(owned, G_VARIANT_TYPE("aa{sv}"))) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, "foes are not aa{sv}");
		return FALSE;
	}
	sim = sim_ensure(self, key);
	if (sim == NULL) {
		/* a room nobody has open: the providers stand the foes when it opens, but
		 * a plan that could never be accepted is still refused now */
		g_autoptr(GVariant) plan = NULL;
		GVariantDict dict;

		g_variant_dict_init(&dict, NULL);
		g_variant_dict_insert_value(&dict, "foes", owned);
		plan = g_variant_ref_sink(g_variant_dict_end(&dict));
		return lf_server_world_check_plan(plan, error);
	}
	return sim_add_foes(self, sim, owned, error);
}

gboolean
lf_server_world_remove_foe(
	LfServerWorld *self,
	const gchar   *key,
	guint32        id
){
	LfServerRoom *room;
	Sim *sim;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);

	sim = key != NULL ? (Sim *)g_hash_table_lookup(self->sims, key) : NULL;
	if (sim == NULL || !g_hash_table_contains(sim->foes, GUINT_TO_POINTER(id)))
		return FALSE;
	room = lf_server_get_room(self->server, key);
	if (room != NULL)
		lf_server_room_remove(room, id);
	g_hash_table_remove(sim->foes, GUINT_TO_POINTER(id));
	return TRUE;
}

gboolean
lf_server_world_rescale_foe(
	LfServerWorld *self,
	const gchar   *key,
	guint32        id,
	guint          max_health,
	guint          damage_min,
	guint          damage_max
){
	Foe *foe;
	Sim *sim;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);

	sim = key != NULL ? (Sim *)g_hash_table_lookup(self->sims, key) : NULL;
	foe = sim != NULL ? (Foe *)g_hash_table_lookup(sim->foes, GUINT_TO_POINTER(id)) : NULL;
	if (foe == NULL || !foe->alive || max_health == 0 || max_health > PLAN_MAX_HEALTH ||
	    damage_min > damage_max || damage_max > PLAN_MAX_HEALTH)
		return FALSE;
	/* the wounds keep their share: a boss at half health stays at half */
	foe->health = MAX((guint)(((guint64)foe->health * max_health + foe->max_health / 2) /
	                         MAX(foe->max_health, 1u)), 1u);
	foe->health = MIN(foe->health, max_health);
	foe->max_health = max_health;
	foe->damage_min = damage_min;
	foe->damage_max = damage_max;
	publish_foe(self, sim, foe);
	return TRUE;
}

gboolean
lf_server_world_heal_foe(
	LfServerWorld *self,
	const gchar   *key,
	guint32        id
){
	Foe *foe;
	Sim *sim;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);

	sim = key != NULL ? (Sim *)g_hash_table_lookup(self->sims, key) : NULL;
	foe = sim != NULL ? (Foe *)g_hash_table_lookup(sim->foes, GUINT_TO_POINTER(id)) : NULL;
	if (foe == NULL || !foe->alive)
		return FALSE;
	foe->health = foe->max_health;
	g_clear_pointer(&foe->target, g_free);
	g_hash_table_remove_all(foe->damagers);
	publish_foe(self, sim, foe);
	return TRUE;
}

gboolean
lf_server_world_find_foe(
	LfServerWorld   *self,
	const gchar     *key,
	guint32          id,
	LfServerFoeView *out
){
	Foe *foe;
	Sim *sim;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);
	g_return_val_if_fail(out != NULL, FALSE);

	sim = key != NULL ? (Sim *)g_hash_table_lookup(self->sims, key) : NULL;
	foe = sim != NULL ? (Foe *)g_hash_table_lookup(sim->foes, GUINT_TO_POINTER(id)) : NULL;
	if (foe == NULL)
		return FALSE;
	out->id = foe->id;
	out->entity = foe->entity;
	out->name = foe->name;
	out->alive = foe->alive;
	out->health = foe->health;
	out->max_health = foe->max_health;
	out->damage_min = foe->damage_min;
	out->damage_max = foe->damage_max;
	out->rank = foe->rank;
	out->affixes = foe->affixes;
	out->level = foe->level;
	memcpy(out->pos, foe->pos, sizeof(out->pos));
	out->yaw = foe->yaw;
	out->target = foe->alive ? foe->target : NULL;
	return TRUE;
}

void
lf_server_world_notify(
	LfServerWorld    *self,
	const gchar      *account,
	LfWorldEventKind  kind,
	guint64           entity,
	const gchar      *name,
	const gchar      *text,
	gint              number
){
	g_return_if_fail(LF_IS_SERVER_WORLD(self));
	g_return_if_fail(account != NULL);

	send_event(self, account, kind, entity, name, text, number);
}

void
lf_server_world_broadcast(
	LfServerWorld    *self,
	LfWorldEventKind  kind,
	guint64           entity,
	const gchar      *name,
	const gchar      *text,
	gint              number
){
	GHashTableIter iter;
	gpointer value;

	g_return_if_fail(LF_IS_SERVER_WORLD(self));

	g_hash_table_iter_init(&iter, self->characters);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		if (((Character *)value)->online && !lf_server_account_is_bot(((Character *)value)->account))
			send_event(self, ((Character *)value)->account, kind, entity, name, text, number);
}

gboolean
lf_server_world_grant_reward(
	LfServerWorld *self,
	const gchar   *account,
	guint          gold,
	GVariant      *items,
	const gchar   *reason
){
	g_autoptr(GVariant) owned = NULL;
	g_autoptr(GPtrArray) made = NULL;
	Character *c;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);
	g_return_val_if_fail(account != NULL && reason != NULL, FALSE);

	if (items != NULL)
		owned = g_variant_ref_sink(items);
	/* the dead are paid too (M19: a raider slain before the kill earned it) */
	c = character_get(self, account);
	if (c == NULL || !c->online)
		return FALSE;
	if (owned != NULL && !g_variant_is_of_type(owned, G_VARIANT_TYPE("a(syuay)")))
		return FALSE;
	grant_gold(self, c, gold, "reward", reason);
	made = items_from_plan(self, owned);
	/* the items leave the array one by one: the character owns them now */
	while (made->len > 0)
		grant_item(self, c, (Item *)g_ptr_array_steal_index(made, 0), "reward", reason);
	c->dirty = TRUE;
	return TRUE;
}

static void
section_provider_free(gpointer data)
{
	SectionProvider *provider;

	provider = (SectionProvider *)data;
	if (provider->destroy != NULL)
		provider->destroy(provider->data);
	g_free(provider->name);
	g_free(provider);
}

void
lf_server_world_add_section_provider(
	LfServerWorld        *self,
	const gchar          *name,
	LfServerSectionFunc   func,
	gpointer              user_data,
	GDestroyNotify        destroy
){
	SectionProvider *provider;

	g_return_if_fail(LF_IS_SERVER_WORLD(self));
	g_return_if_fail(name != NULL && func != NULL);

	if (self->sections == NULL)
		self->sections = g_ptr_array_new_with_free_func(section_provider_free);
	provider = g_new0(SectionProvider, 1);
	provider->name = g_strdup(name);
	provider->func = func;
	provider->data = user_data;
	provider->destroy = destroy;
	g_ptr_array_add(self->sections, provider);
}

gint64
lf_server_world_unix_now(LfServerWorld *self)
{
	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), 0);
	return now_unix(self);
}

void
lf_server_world_remove_foe_provider(
	LfServerWorld       *self,
	LfServerFoeProvider  func,
	gpointer             user_data
){
	guint i;

	g_return_if_fail(LF_IS_SERVER_WORLD(self));

	for (i = 0; self->providers != NULL && i < self->providers->len; i++) {
		Provider *provider;

		provider = (Provider *)g_ptr_array_index(self->providers, i);
		if (provider->func == func && provider->data == user_data) {
			/* the owner is going away: its destroy notify is not called */
			provider->destroy = NULL;
			g_ptr_array_remove_index(self->providers, i);
			return;
		}
	}
}

void
lf_server_world_remove_section_provider(
	LfServerWorld *self,
	const gchar   *name
){
	guint i;

	g_return_if_fail(LF_IS_SERVER_WORLD(self));

	for (i = 0; self->sections != NULL && i < self->sections->len; i++) {
		SectionProvider *provider;

		provider = (SectionProvider *)g_ptr_array_index(self->sections, i);
		if (g_strcmp0(provider->name, name) == 0) {
			provider->destroy = NULL;
			g_ptr_array_remove_index(self->sections, i);
			return;
		}
	}
}

void
lf_server_world_skip_wall_clock(
	LfServerWorld *self,
	guint64        seconds
){
	g_return_if_fail(LF_IS_SERVER_WORLD(self));

	self->offset_us += (gint64)MIN(seconds, (guint64)G_MAXINT32 * 4u) * G_USEC_PER_SEC;
}

gboolean
lf_server_world_mail_reward(
	LfServerWorld  *self,
	const gchar    *account,
	const gchar    *from_name,
	const gchar    *subject,
	const gchar    *text,
	guint           gold,
	GVariant       *items,
	GError        **error
){
	g_autoptr(GVariant) owned = NULL;
	g_autoptr(GVariant) mailbox = NULL;
	g_autoptr(GVariant) mails = NULL;
	g_autoptr(GPtrArray) made = NULL;
	g_autoptr(GVariant) record = NULL;
	g_autoptr(GError) missing = NULL;
	GVariantBuilder letters;
	GVariantDict letter;
	GVariantDict box;
	GVariantIter iter;
	GVariant *existing;
	Pending *pending;
	guint64 next;
	gint64 now;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);
	g_return_val_if_fail(account != NULL && from_name != NULL && subject != NULL && text != NULL, FALSE);

	if (items != NULL)
		owned = g_variant_ref_sink(items);
	if (owned != NULL && !g_variant_is_of_type(owned, G_VARIANT_TYPE("a(syuay)"))) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, "reward items are not a(syuay)");
		return FALSE;
	}
	if (gold > LF_WORLD_MAX_GOLD) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "a reward of %u gold is too much", gold);
		return FALSE;
	}
	/* only a stored realm character has a mailbox (a guest's character leaves with it) */
	if (!lf_online_account_is_valid(account) || lf_server_account_is_bot(account)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s has no mailbox", account);
		return FALSE;
	}
	record = lf_server_store_load_record(lf_server_get_store(self->server), LF_SERVER_RECORD_CHARACTER,
	                                     account, &missing);
	/* the gaps unit G5: a guest's reward is held for its next log-in */
	if (record == NULL && account_is_guest(account) && g_error_matches(missing, LF_ERROR, LF_ERROR_NOT_FOUND))
		return lf_server_world_hold_guest_award(self, account, gold,
		                                        owned != NULL ? g_variant_ref(owned) : NULL, subject);
	if (record == NULL) {
		g_propagate_error(error, g_steal_pointer(&missing));
		return FALSE;
	}
	mailbox = load_mailbox(self, account, error);
	if (mailbox == NULL)
		return FALSE;
	mails = g_variant_lookup_value(mailbox, "mails", G_VARIANT_TYPE("aa{sv}"));
	if (!g_variant_lookup(mailbox, "next-id", "t", &next) || next == 0)
		next = 1;
	now = now_unix(self);

	/*
	 * The realm's letter: delivered at once and never refused for a full
	 * mailbox (a reward earned is never lost; a player's own letters
	 * still wait for room).  Its items get the realm's uids now; the
	 * receipts are signed when the player takes them (mail-take).
	 */
	made = items_from_plan(self, owned);
	g_variant_dict_init(&letter, NULL);
	g_variant_dict_insert(&letter, "id", "t", next);
	g_variant_dict_insert(&letter, "from", "s", "");
	g_variant_dict_insert(&letter, "from-name", "s", from_name);
	g_variant_dict_insert(&letter, "subject", "s", subject);
	g_variant_dict_insert(&letter, "text", "s", text);
	g_variant_dict_insert(&letter, "gold", "u", gold);
	g_variant_dict_insert(&letter, "sent", "x", now);
	g_variant_dict_insert(&letter, "deliver", "x", now);
	g_variant_dict_insert_value(&letter, "items", items_to_variant(made));
	g_variant_builder_init(&letters, G_VARIANT_TYPE("aa{sv}"));
	if (mails != NULL) {
		g_variant_iter_init(&iter, mails);
		while ((existing = g_variant_iter_next_value(&iter)) != NULL) {
			g_variant_builder_add_value(&letters, existing);
			g_variant_unref(existing);
		}
	}
	g_variant_builder_add_value(&letters, g_variant_dict_end(&letter));
	g_variant_dict_init(&box, NULL);
	g_variant_dict_insert(&box, "next-id", "t", next + 1);
	g_variant_dict_insert_value(&box, "mails", g_variant_builder_end(&letters));
	if (!save_mailbox(self, account, g_variant_dict_end(&box), error))
		return FALSE;

	/* told when it is delivered (now) if the player happens to be playing */
	pending = g_new0(Pending, 1);
	pending->recipient = g_strdup(account);
	pending->deliver = now;
	pending->from = g_strdup(from_name);
	pending->subject = g_strdup(subject);
	g_ptr_array_add(self->pending, pending);
	return TRUE;
}

gint
lf_server_world_get_skill(
	LfServerWorld *self,
	const gchar   *account,
	LfSkill        skill,
	guint         *out_uses
){
	Character *c;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), -1);

	c = character_get(self, account);
	if (c == NULL || (gint)skill < 0 || (gint)skill >= LF_WORLD_SKILLS)
		return -1;
	if (out_uses != NULL)
		*out_uses = c->skill_uses[skill];
	return (gint)c->skills[skill];
}

gboolean
lf_server_world_foe_cast(
	LfServerWorld *self,
	const gchar   *key,
	guint32        foe_id,
	const gchar   *account,
	const gchar   *spell
){
	g_autoptr(LfEffectBundleSettings) settings = NULL;
	Character *victim;
	LfHookBus *previous;
	gdouble at[3];
	Sim *sim;
	Foe *foe;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);

	sim = key != NULL ? (Sim *)g_hash_table_lookup(self->sims, key) : NULL;
	foe = sim != NULL ? (Foe *)g_hash_table_lookup(sim->foes, GUINT_TO_POINTER(foe_id)) : NULL;
	victim = character_get(self, account);
	settings = spell != NULL ? lf_world_spell_from_text(spell, NULL) : NULL;
	if (foe == NULL || foe->body == NULL || !foe->alive || victim == NULL || settings == NULL ||
	    !lf_server_get_player_position(self->server, account, at))
		return FALSE;
	previous = server_formulas_begin(self);
	foe_cast(self, sim, foe, victim, settings, at);
	server_formulas_end(self, previous);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* G1: exteriors, steps and bodies                                    */

void
lf_server_world_set_foe_maker(
	LfServerWorld    *self,
	LfServerFoeMaker  maker,
	gpointer          user_data,
	GDestroyNotify    destroy
){
	g_return_if_fail(LF_IS_SERVER_WORLD(self));

	if (self->foe_maker_destroy != NULL)
		self->foe_maker_destroy(self->foe_maker_data);
	self->foe_maker = maker;
	self->foe_maker_data = user_data;
	self->foe_maker_destroy = destroy;
}

gboolean
lf_server_world_get_ground(
	LfServerWorld *self,
	const gchar   *key,
	gdouble        x,
	gdouble        z,
	gdouble       *out_height
){
	Sim *sim;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);
	g_return_val_if_fail(out_height != NULL, FALSE);

	sim = key != NULL ? (Sim *)g_hash_table_lookup(self->sims, key) : NULL;
	return sim != NULL && sim_ground(sim, x, z, out_height);
}

gboolean
lf_server_world_spawn_encounter(
	LfServerWorld  *self,
	const gchar    *account,
	gint            mobile,
	GError        **error
){
	gdouble feet[3];
	Character *c;
	Sim *sim;
	guint before;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);
	g_return_val_if_fail(account != NULL, FALSE);

	sim = player_sim(self, account, feet);
	if (sim == NULL || !sim->exterior) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s is in no exterior the realm runs", account);
		return FALSE;
	}
	c = (Character *)g_hash_table_lookup(self->characters, account);
	before = g_hash_table_size(sim->foes);
	exterior_spawn(self, sim, account, mobile, c != NULL ? c->level : 1u, feet);
	if (g_hash_table_size(sim->foes) == before) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no foe of mobile %d could be made", mobile);
		return FALSE;
	}
	return TRUE;
}

gboolean
lf_server_world_check_step(
	LfServerWorld *self,
	const gchar   *key,
	const gdouble *from,
	const gdouble *to
){
	Sim *sim;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), TRUE);
	g_return_val_if_fail(from != NULL && to != NULL, TRUE);

	sim = key != NULL ? (Sim *)g_hash_table_lookup(self->sims, key) : NULL;
	if (sim == NULL)
		return TRUE;
	/* inside: the step at knee height must not pass through a wall or a shut door */
	if (sim->level != NULL && lrg_nav_level_is_baked(sim->level)) {
		gfloat a[3];
		gfloat b[3];

		point_above(from, LF_SERVER_WORLD_STEP_HEIGHT, a);
		point_above(to, LF_SERVER_WORLD_STEP_HEIGHT, b);
		if (!lrg_nav_level_has_line_of_sight(sim->level, a, b, NULL))
			return FALSE;
	}
	/* outside: nobody sinks below the ground of the pixel (falling further is refused) */
	if (sim->heights != NULL && to[0] >= 0.0 && to[0] <= (gdouble)LF_TERRAIN_SIZE && to[2] <= 0.0 &&
	    to[2] >= -(gdouble)LF_TERRAIN_SIZE) {
		gdouble ground;

		if (sim_ground(sim, to[0], to[2], &ground) && to[1] < ground - LF_SERVER_WORLD_UNDERGROUND &&
		    to[1] < from[1])
			return FALSE;
	}
	return TRUE;
}

gboolean
lf_server_world_claim_body(
	LfServerWorld  *self,
	const gchar    *account,
	guint64         body,
	GArray         *mobiles,
	gdouble         reach,
	const gchar   **message
){
	GHashTableIter iter;
	gpointer value;
	gdouble feet[3];
	Foe *found;
	Sim *sim;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);
	g_return_val_if_fail(account != NULL && message != NULL, FALSE);

	sim = player_sim(self, account, feet);
	/* a room the realm does not run: the beasts there are the game's own */
	if (sim == NULL)
		return TRUE;
	if (body == 0) {
		*message = "Which body? (the bodies here are the realm's)";
		return FALSE;
	}
	found = NULL;
	g_hash_table_iter_init(&iter, sim->foes);
	while (found == NULL && g_hash_table_iter_next(&iter, NULL, &value))
		if (((Foe *)value)->entity == body)
			found = (Foe *)value;
	if (found == NULL || found->alive) {
		*message = "There is no body like that here";
		return FALSE;
	}
	if (lf_server_combat_distance(feet, found->pos) > reach) {
		*message = "That body is out of your reach";
		return FALSE;
	}
	for (i = 0; mobiles != NULL && i < mobiles->len; i++)
		if (g_array_index(mobiles, gint, i) == found->mobile)
			break;
	if (mobiles == NULL || i == mobiles->len) {
		*message = "There is nothing to skin on that body";
		return FALSE;
	}
	if (found->skinned) {
		*message = "That body was skinned already";
		return FALSE;
	}
	found->skinned = TRUE;
	return TRUE;
}

gboolean
lf_server_world_take_arrival(
	LfServerWorld *self,
	const gchar   *account,
	const gchar   *key
){
	LfOnlineSpaceKind kind;
	Character *c;
	gint x;
	gint y;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);

	c = account != NULL ? (Character *)g_hash_table_lookup(self->characters, account) : NULL;
	if (c == NULL || c->arrival_until_us == 0 || now_us(self) > c->arrival_until_us ||
	    !lf_online_room_key_parse(key, &kind, &x, &y) || kind != LF_ONLINE_SPACE_EXTERIOR ||
	    x != c->arrival_x || y != c->arrival_y)
		return FALSE;
	c->arrival_until_us = 0;
	return TRUE;
}

/*
 * lf_server_world_settle_arrival:
 * G1 (U16.1).  See lf-server-world-private.h.
 */
gboolean
lf_server_world_settle_arrival(
	LfServerWorld *self,
	const gchar   *previous,
	const gchar   *key,
	gboolean       journey,
	gdouble       *position
){
	LfOnlineSpaceKind kind;
	LfOnlineSpaceKind before;
	Sim *sim;
	gint x;
	gint y;
	gint px;
	gint py;

	g_return_val_if_fail(LF_IS_SERVER_WORLD(self), FALSE);
	g_return_val_if_fail(position != NULL, FALSE);

	sim = key != NULL ? (Sim *)g_hash_table_lookup(self->sims, key) : NULL;
	if (sim == NULL || !lf_online_room_key_parse(key, &kind, &x, &y))
		return FALSE;
	/* the way in from outside: a dungeon's or a building's own door */
	if (kind != LF_ONLINE_SPACE_EXTERIOR) {
		gdouble best;
		guint found;
		guint i;

		if (sim->entrances == NULL || previous == NULL || !lf_online_room_key_parse(previous, &before, &px, &py) ||
		    before != LF_ONLINE_SPACE_EXTERIOR || px != x || py != y)
			return FALSE;
		best = G_MAXDOUBLE;
		found = 0;
		for (i = 0; i + 3 <= sim->entrances->len; i += 3) {
			const gdouble *at = &g_array_index(sim->entrances, gdouble, i);
			gdouble flat;

			flat = hypot(at[0] - position[0], at[2] - position[2]);
			if (flat <= LF_SERVER_WORLD_ENTRANCE_REACH && fabs(at[1] - position[1]) <= 3.5)
				return FALSE;
			if (flat < best) {
				best = flat;
				found = i;
			}
		}
		/* nowhere a door lets in: the nearest entrance of the plan */
		memcpy(position, &g_array_index(sim->entrances, gdouble, found), 3 * sizeof(gdouble));
		return TRUE;
	}
	/* outside: a journey the realm decided, or out of a building or dungeon of the pixel */
	if (!journey) {
		if (previous == NULL || !lf_online_room_key_parse(previous, &before, &px, &py) ||
		    before == LF_ONLINE_SPACE_EXTERIOR || px != x || py != y ||
		    g_str_has_prefix(previous, "interior:custom:"))
			return FALSE;
	}
	/* in the pixel, and by its town (its doors, the fast travel's arrival at its side) */
	if (position[0] >= 0.0 && position[0] <= (gdouble)LF_TERRAIN_SIZE && position[2] <= 0.0 &&
	    position[2] >= -(gdouble)LF_TERRAIN_SIZE &&
	    (!sim->has_rect || (position[0] >= sim->rect[0] - LF_SERVER_WORLD_TOWN_MARGIN &&
	                        position[0] <= sim->rect[2] + LF_SERVER_WORLD_TOWN_MARGIN &&
	                        position[2] >= sim->rect[1] - LF_SERVER_WORLD_TOWN_MARGIN &&
	                        position[2] <= sim->rect[3] + LF_SERVER_WORLD_TOWN_MARGIN))) {
		gdouble ground;

		/* on the ground, not over or under it */
		if (!sim_ground(sim, position[0], position[2], &ground) || fabs(position[1] - ground) <= 6.0)
			return FALSE;
		position[1] = ground;
		return TRUE;
	}
	memcpy(position, sim->spawn, sizeof(sim->spawn));
	return TRUE;
}
