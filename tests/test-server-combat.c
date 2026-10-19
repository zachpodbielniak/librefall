/*
 * test-server-combat.c - the realm's combat depth: room geometry, the
 *                        classic rules for foes, shots and spells (M17,
 *                        U17.5)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: a realm on 127.0.0.1 (plaintext, loopback) in the same
 * process with a temporary store, rooms planned by an LfServerPlanSource
 * with hand-made walls and doors, synthetic item templates (bows and
 * arrows) and SPELLS.STD (the imp's spells), and players that are the
 * realm's own seats (lf_server_add_bot(): no connection, every world
 * event heard through LfServer::bot-message) acting through the world
 * action API on the world's simulated clock:
 *
 *   - paths: a foe that cannot see a player behind a wall does not come;
 *     taunted it walks round the wall's end (never through it), while
 *     the same room without geometry is crossed in a straight line;
 *   - doors: a closed door holds a rat until a player opens it; a foe
 *     that opens doors opens it itself; a locked door holds both;
 *   - shots: a worn bow and arrows, a clear line, one arrow spent per
 *     shot, the flight and its hit; refused through a wall, out of
 *     range, too fast, without a bow, without arrows, at a player
 *     without PvP, on a realm that reads no items;
 *   - foes at range: an archer shoots, an imp casts its spells;
 *   - spells: a bolt's classic cost in spell points and its damage; not
 *     enough spell points, no clear line; silence resisted or landed on
 *     a player (PvP allowed), and a silenced player cannot cast;
 *   - PvP: no harm guard refuses blows, shots and spells at players; a
 *     yield guard never kills (the last point stays), a lethal one does;
 *   - friends (the M17 integration): a heal at a member of the caster's
 *     group heals there (touch and at range), a heal at a stranger and
 *     a bolt at a member are refused without a harm guard;
 *   - memory: a foe that chased is where it stood when the room wakes;
 *   - bots: an archer bot shoots and a healer bot casts at range;
 *   - ladders and water (the gaps unit G2): a foe on a ledge comes down
 *     its ladder to a player below, a bot climbs up it; a foe crosses a
 *     flooded pit swimming (and cannot without the water); malformed
 *     ladders and water are refused by the plan check.
 */

#include <librefall.h>
#include <libregnum.h>

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <glib/gstdio.h>

#include "online/lf-server-world-private.h"
#include "online/lf-server-combat-private.h"
#include "fixtures/lf-test-items.h"
#include "fixtures/lf-test-m5.h"

#define ROOM "dungeon:101,200"
#define FLAT "dungeon:5,5"

/* DFU MobileTypes: Rat, Imp, Archer, Warrior; Weapons.Long_Bow */
#define MOBILE_RAT     (0)
#define MOBILE_IMP     (1)
#define MOBILE_ARCHER  (141)
#define MOBILE_WARRIOR (144)
#define LONG_BOW       (130)

#define BOLT "target-at-range;fire;Damage-Health:1,0,1,0,0,1,10,10,0,0,1"
#define TOUCH "touch;fire;Damage-Health:1,0,1,0,0,1,4,4,0,0,1"
#define SILENCE "target-at-range;magic;Silence:4,0,1,100,0,1,0,0,0,0,1"
#define HEAL_TOUCH "touch;magic;Heal-Health:1,0,1,0,0,1,6,6,0,0,1"
#define HEAL_RANGE "target-at-range;magic;Heal-Health:1,0,1,0,0,1,6,6,0,0,1"

typedef struct {
	gchar               *dir;
	gchar               *store;
	LfServerConfig      *config;
	LfServer            *server;
	LfServerPlanSource  *plans;
	LfItemTemplateTable *templates;
	LfMagic             *magic;
	GHashTable          *heard;     /* account -> GPtrArray of "kind:name:text:number" */
	guint                harmed;
	guint                downs;
	LfServerHarm         harm;
} Realm;

/* ------------------------------------------------------------------ */
/* Geometry                                                           */

static void
quad(
	GArray       *tris,
	const gfloat *a,
	const gfloat *b,
	const gfloat *c,
	const gfloat *d
){
	g_array_append_vals(tris, a, 3);
	g_array_append_vals(tris, b, 3);
	g_array_append_vals(tris, c, 3);
	g_array_append_vals(tris, a, 3);
	g_array_append_vals(tris, c, 3);
	g_array_append_vals(tris, d, 3);
}

static void
floor_rect(
	GArray *tris,
	gfloat  x0,
	gfloat  z0,
	gfloat  x1,
	gfloat  z1
){
	const gfloat a[3] = { x0, 0.0f, z0 };
	const gfloat b[3] = { x1, 0.0f, z0 };
	const gfloat c[3] = { x1, 0.0f, z1 };
	const gfloat d[3] = { x0, 0.0f, z1 };

	quad(tris, a, b, c, d);
}

static void
box(
	GArray *tris,
	gfloat  x0,
	gfloat  y0,
	gfloat  z0,
	gfloat  x1,
	gfloat  y1,
	gfloat  z1
){
	const gfloat p[8][3] = {
		{ x0, y0, z0 }, { x1, y0, z0 }, { x1, y0, z1 }, { x0, y0, z1 },
		{ x0, y1, z0 }, { x1, y1, z0 }, { x1, y1, z1 }, { x0, y1, z1 },
	};

	quad(tris, p[0], p[1], p[2], p[3]);
	quad(tris, p[4], p[5], p[6], p[7]);
	quad(tris, p[0], p[1], p[5], p[4]);
	quad(tris, p[1], p[2], p[6], p[5]);
	quad(tris, p[2], p[3], p[7], p[6]);
	quad(tris, p[3], p[0], p[4], p[7]);
}

/* a plan's "geometry": little-endian float32 */
static GVariant *
geometry_of(GArray *tris)
{
	GByteArray *bytes;
	GVariant *out;
	gpointer copy;
	guint i;

	bytes = g_byte_array_new();
	for (i = 0; i < tris->len; i++) {
		union {
			gfloat  f;
			guint32 u;
		} bits;

		bits.f = g_array_index(tris, gfloat, i);
		bits.u = GUINT32_TO_LE(bits.u);
		g_byte_array_append(bytes, (const guint8 *)&bits.u, 4);
	}
	copy = g_memdup2(bytes->data, bytes->len);
	out = g_variant_new_from_data(G_VARIANT_TYPE_BYTESTRING, copy, bytes->len, TRUE, g_free, copy);
	g_byte_array_unref(bytes);
	return out;
}

/* a 20 x 10 room with a wall at x = 10 from z = -0.5 to 8 (a gap at 8 .. 10) */
static GArray *
wall_room(void)
{
	GArray *tris;

	tris = g_array_new(FALSE, FALSE, sizeof(gfloat));
	floor_rect(tris, 0, 0, 20, 10);
	box(tris, 9.8f, 0.0f, -0.5f, 10.2f, 3.0f, 8.0f);
	return tris;
}

/* two rooms joined by a doorway (z 4 .. 6 in a wall at x = 10) */
static GArray *
door_rooms(void)
{
	GArray *tris;

	tris = g_array_new(FALSE, FALSE, sizeof(gfloat));
	floor_rect(tris, 0, 0, 20, 10);
	box(tris, 9.8f, 0.0f, -0.5f, 10.2f, 3.0f, 4.0f);
	box(tris, 9.8f, 0.0f, 6.0f, 10.2f, 3.0f, 10.5f);
	box(tris, 9.8f, 2.5f, 4.0f, 10.2f, 3.0f, 6.0f);
	return tris;
}

static void
add_foe(
	GVariantBuilder *foes,
	guint            id,
	const gchar     *name,
	gint             mobile,
	gdouble          x,
	gdouble          z,
	guint            health,
	guint            damage
){
	GVariantDict d;

	g_variant_dict_init(&d, NULL);
	g_variant_dict_insert(&d, "id", "u", (guint32)id);
	g_variant_dict_insert(&d, "name", "s", name);
	g_variant_dict_insert(&d, "mobile", "i", (gint32)mobile);
	g_variant_dict_insert(&d, "level", "u", 3u);
	g_variant_dict_insert(&d, "health", "u", (guint32)health);
	g_variant_dict_insert(&d, "damage-min", "u", (guint32)damage);
	g_variant_dict_insert(&d, "damage-max", "u", (guint32)damage);
	g_variant_dict_insert(&d, "speed", "d", 3.0);
	g_variant_dict_insert(&d, "x", "d", x);
	g_variant_dict_insert(&d, "y", "d", 0.0);
	g_variant_dict_insert(&d, "z", "d", z);
	g_variant_builder_add_value(foes, g_variant_dict_end(&d));
}

/* a plan: the foes, the doors (NULL: none), the geometry (NULL: none) */
static GVariant *
plan_of(
	GVariantBuilder *foes,
	GVariant        *doors,
	GArray          *tris
){
	GVariantDict plan;

	g_variant_dict_init(&plan, NULL);
	g_variant_dict_insert_value(&plan, "foes", g_variant_builder_end(foes));
	if (doors != NULL)
		g_variant_dict_insert_value(&plan, "doors", doors);
	if (tris != NULL)
		g_variant_dict_insert_value(&plan, "geometry", geometry_of(tris));
	g_variant_dict_insert_value(&plan, "spawn", g_variant_new("(ddd)", 1.0, 0.0, 1.0));
	return g_variant_dict_end(&plan);
}

/* the door of door_rooms(): closed, its lock level @lock */
static GVariant *
doorway(guint lock)
{
	g_autofree gchar *text = NULL;

	text = g_strdup_printf("[{'id': <uint32 20>, 'x': <10.0>, 'y': <0.0>, 'z': <5.0>, 'open': <false>, "
	                       "'locked': <%s>, 'lock': <uint32 %u>, "
	                       "'box': <(9.95, 0.0, 4.0, 10.05, 2.5, 6.0)>}]",
	                       lock > 0 ? "true" : "false", lock);
	return g_variant_new_parsed(text);
}

/* ------------------------------------------------------------------ */
/* The realm                                                          */

static void
on_bot_message(
	LfServer    *server,
	const gchar *account,
	guint        opcode,
	GVariant    *payload,
	gpointer     user_data
){
	Realm *realm;
	GPtrArray *list;
	guint8 kind;
	guint64 entity;
	const gchar *name;
	const gchar *text;
	gint32 number;

	(void)server;
	realm = (Realm *)user_data;
	if (opcode != LF_ONLINE_OPCODE_WORLD_EVENT)
		return;
	g_variant_get(payload, "(yt&s&si)", &kind, &entity, &name, &text, &number);
	list = (GPtrArray *)g_hash_table_lookup(realm->heard, account);
	if (list == NULL) {
		list = g_ptr_array_new_with_free_func(g_free);
		g_hash_table_replace(realm->heard, g_strdup(account), list);
	}
	g_ptr_array_add(list, g_strdup_printf("%s:%s:%s:%d", lf_enum_to_nick(LF_TYPE_WORLD_EVENT_KIND, kind),
	                                      name, text, number));
}

static void
on_harmed(
	LfServerWorld *world,
	const gchar   *attacker,
	const gchar   *victim,
	gint           action,
	guint          damage,
	gboolean       down,
	gpointer       user_data
){
	Realm *realm;

	(void)world;
	(void)attacker;
	(void)victim;
	(void)action;
	(void)damage;
	realm = (Realm *)user_data;
	realm->harmed++;
	if (down)
		realm->downs++;
}

static LfServerHarm
harm_guard(
	LfServerWorld *world,
	const gchar   *attacker,
	const gchar   *victim,
	LfWorldAction  action,
	gpointer       user_data
){
	(void)world;
	(void)attacker;
	(void)victim;
	(void)action;
	return ((Realm *)user_data)->harm;
}

static LfServerWorld *
world_of(Realm *realm)
{
	return lf_server_get_world(realm->server);
}

static void
realm_setup(
	Realm    *realm,
	gboolean  items,
	gboolean  magic
){
	g_autoptr(GError) error = NULL;

	memset(realm, 0, sizeof(*realm));
	realm->dir = g_dir_make_tmp("lf-combat-XXXXXX", &error);
	g_assert_no_error(error);
	realm->store = g_build_filename(realm->dir, "realm.db", NULL);
	realm->heard = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                     (GDestroyNotify)g_ptr_array_unref);
	realm->config = lf_server_config_new();
	g_object_set(realm->config, "bind", "127.0.0.1", "port", 0u, "store", realm->store,
	             "allow-plaintext", TRUE, "max-speed", 1000.0, "attack-interval", 0.05,
	             "foe-attack-interval", 0.5, "foe-aggro-radius", 30.0, "respawn-seconds", 1u,
	             "foe-respawn-seconds", 0u, "mail-delay", 0u, NULL);
	realm->plans = lf_server_plan_source_new();
	if (items)
		realm->templates = lf_ti_template_table();
	if (magic) {
		g_autoptr(LfConfig) config = NULL;
		g_autoptr(GBytes) bytes = NULL;
		g_autoptr(LfSpellsStd) spells = NULL;

		config = lf_config_new();
		realm->magic = lf_magic_new(config, NULL, NULL);
		bytes = lf_tm5_casting_spells_std();
		spells = lf_spells_std_new_from_bytes(bytes, &error);
		g_assert_no_error(error);
		lf_magic_set_spells(realm->magic, spells);
	}
}

static void
realm_start(Realm *realm)
{
	g_autoptr(GError) error = NULL;

	realm->server = lf_server_new(realm->config, &error);
	g_assert_no_error(error);
	lf_server_world_set_room_source(world_of(realm), LF_SERVER_ROOM_SOURCE(realm->plans));
	if (realm->templates != NULL)
		lf_server_world_set_item_templates(world_of(realm), realm->templates);
	if (realm->magic != NULL)
		lf_server_world_set_magic(world_of(realm), realm->magic);
	lf_server_world_set_seed(world_of(realm), 11);
	g_signal_connect(realm->server, "bot-message", G_CALLBACK(on_bot_message), realm);
	g_signal_connect(world_of(realm), "player-harmed", G_CALLBACK(on_harmed), realm);
	g_assert_true(lf_server_start(realm->server, &error));
	g_assert_no_error(error);
}

static void
realm_teardown(Realm *realm)
{
	if (realm->server != NULL) {
		lf_server_stop(realm->server);
		g_clear_object(&realm->server);
	}
	while (g_main_context_pending(NULL))
		g_main_context_iteration(NULL, FALSE);
	g_clear_object(&realm->config);
	g_clear_object(&realm->plans);
	g_clear_object(&realm->templates);
	g_clear_object(&realm->magic);
	g_clear_pointer(&realm->heard, g_hash_table_unref);
	if (realm->dir != NULL) {
		g_autoptr(GDir) dir = NULL;
		const gchar *name;

		dir = g_dir_open(realm->dir, 0, NULL);
		while (dir != NULL && (name = g_dir_read_name(dir)) != NULL) {
			g_autofree gchar *path = g_build_filename(realm->dir, name, NULL);

			g_unlink(path);
		}
		g_rmdir(realm->dir);
	}
	g_free(realm->dir);
	g_free(realm->store);
}

static void
set_plan(
	Realm       *realm,
	const gchar *key,
	GVariant    *plan
){
	g_autoptr(GError) error = NULL;

	g_assert_true(lf_server_plan_source_set_plan(realm->plans, key, plan, &error));
	g_assert_no_error(error);
}

/* a player: a seat of the realm in @key */
static void
join(
	Realm       *realm,
	const gchar *account,
	const gchar *key,
	gdouble      x,
	gdouble      z
){
	g_autoptr(GError) error = NULL;

	g_assert_true(lf_server_add_bot(realm->server, account, account + 4, key, x, 0.0, z, 0.0, &error));
	g_assert_no_error(error);
}

static void
place(
	Realm       *realm,
	const gchar *account,
	gdouble      x,
	gdouble      z
){
	g_assert_true(lf_server_place_bot(realm->server, account, NULL, x, 0.0, z, 0.0, NULL));
}

/* one world action of @account; the world answers before it returns */
static void
act(
	Realm         *realm,
	const gchar   *account,
	LfWorldAction  action,
	guint64        target,
	const gchar   *text
){
	g_autoptr(GVariant) payload = NULL;

	payload = g_variant_ref_sink(g_variant_new("(ytsu)", (guint8)action, target,
	                                           text != NULL ? text : "", 0u));
	g_assert_true(lf_server_world_handle(world_of(realm), account, LF_ONLINE_OPCODE_WORLD_ACTION,
	                                     payload));
}

static void
advance(
	Realm   *realm,
	gdouble  seconds
){
	lf_server_world_advance(world_of(realm), seconds);
}

/* how many events @account heard starting with @prefix */
static guint
heard(
	Realm       *realm,
	const gchar *account,
	const gchar *prefix
){
	GPtrArray *list;
	guint n;
	guint i;

	list = (GPtrArray *)g_hash_table_lookup(realm->heard, account);
	n = 0;
	for (i = 0; list != NULL && i < list->len; i++)
		if (g_str_has_prefix((const gchar *)g_ptr_array_index(list, i), prefix))
			n++;
	return n;
}

/* the last event of @account (or "") */
static const gchar *
last_heard(
	Realm       *realm,
	const gchar *account
){
	GPtrArray *list;

	list = (GPtrArray *)g_hash_table_lookup(realm->heard, account);
	return list != NULL && list->len > 0 ? (const gchar *)g_ptr_array_index(list, list->len - 1) : "";
}

static void
forget(
	Realm       *realm,
	const gchar *account
){
	g_hash_table_remove(realm->heard, account);
}

/* asserts the last event of @account is the refusal @why */
static void
assert_refused(
	Realm       *realm,
	const gchar *account,
	const gchar *why
){
	g_autofree gchar *wanted = NULL;

	wanted = g_strdup_printf("refused::%s:0", why);
	g_assert_cmpstr(last_heard(realm, account), ==, wanted);
}

/* a foe of the running room @key: alive, health and where it stands */
static gboolean
foe_state(
	Realm       *realm,
	const gchar *key,
	guint32      id,
	guint       *out_health,
	gdouble     *out_pos
){
	g_autoptr(GVariant) room = NULL;
	g_autoptr(GVariant) foes = NULL;
	GVariantIter iter;
	const gchar *name;
	gboolean alive;
	guint32 fid;
	guint32 health;
	gdouble x;
	gdouble y;
	gdouble z;

	room = lf_server_world_describe_room(world_of(realm), key);
	g_assert_nonnull(room);
	foes = g_variant_lookup_value(room, "foes", G_VARIANT_TYPE("a(usbuddd)"));
	g_variant_iter_init(&iter, foes);
	while (g_variant_iter_next(&iter, "(u&sbuddd)", &fid, &name, &alive, &health, &x, &y, &z)) {
		if (fid != id)
			continue;
		if (out_health != NULL)
			*out_health = health;
		if (out_pos != NULL) {
			out_pos[0] = x;
			out_pos[1] = y;
			out_pos[2] = z;
		}
		return alive;
	}
	g_assert_not_reached();
	return FALSE;
}

/* the open state of door 20 of @key */
static gboolean
door_open(
	Realm       *realm,
	const gchar *key
){
	g_autoptr(GVariant) room = NULL;
	g_autoptr(GVariant) doors = NULL;
	GVariantIter iter;
	gboolean open;
	gboolean locked;
	guint32 id;

	room = lf_server_world_describe_room(world_of(realm), key);
	doors = g_variant_lookup_value(room, "doors", G_VARIANT_TYPE("a(ubb)"));
	g_variant_iter_init(&iter, doors);
	while (g_variant_iter_next(&iter, "(ubb)", &id, &open, &locked))
		if (id == 20)
			return open;
	g_assert_not_reached();
	return FALSE;
}

static guint64
entity(
	Realm       *realm,
	const gchar *key,
	guint32      id
){
	guint64 e;

	e = lf_server_world_get_entity_id(world_of(realm), key, id);
	g_assert_cmpuint(e, !=, 0);
	return e;
}

static gdouble
flat(
	const gdouble *a,
	gdouble        x,
	gdouble        z
){
	return sqrt((a[0] - x) * (a[0] - x) + (a[2] - z) * (a[2] - z));
}

static LfServerVitals
vitals(
	Realm       *realm,
	const gchar *account
){
	LfServerVitals v;

	g_assert_true(lf_server_world_get_vitals(world_of(realm), account, &v));
	return v;
}

/* ------------------------------------------------------------------ */
/* Paths                                                              */

static void
test_path_round_wall(void)
{
	g_autoptr(GArray) tris = NULL;
	GVariantBuilder foes;
	LfServerCombatStats stats;
	gdouble pos[3];
	gboolean crossed;
	gboolean round;
	gboolean reached;
	Realm realm;
	guint i;

	realm_setup(&realm, FALSE, FALSE);
	tris = wall_room();
	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	add_foe(&foes, 10, "Rat", MOBILE_RAT, 15.0, 2.0, 200, 1);
	set_plan(&realm, ROOM, plan_of(&foes, NULL, tris));
	/* the same room without its walls */
	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	add_foe(&foes, 10, "Rat", MOBILE_RAT, 15.0, 2.0, 200, 1);
	set_plan(&realm, FLAT, plan_of(&foes, NULL, NULL));
	realm_start(&realm);

	/* --- the rat cannot see the player behind the wall: it stays --- */
	join(&realm, "bot-aldo", ROOM, 5.0, 2.0);
	g_assert_nonnull(lf_server_world_get_room_level(world_of(&realm), ROOM));
	g_assert_true(lrg_nav_level_is_baked(lf_server_world_get_room_level(world_of(&realm), ROOM)));
	advance(&realm, 2.0);
	g_assert_true(foe_state(&realm, ROOM, 10, NULL, pos));
	g_assert_cmpfloat(flat(pos, 15.0, 2.0), <, 0.01);

	/* --- taunted it comes round the wall's end, never through it --- */
	act(&realm, "bot-aldo", LF_WORLD_ACTION_TAUNT, entity(&realm, ROOM, 10), NULL);
	crossed = FALSE;
	round = FALSE;
	reached = FALSE;
	for (i = 0; i < 300 && !reached; i++) {
		advance(&realm, 0.05);
		foe_state(&realm, ROOM, 10, NULL, pos);
		if (pos[0] > 9.7 && pos[0] < 10.3 && pos[2] < 8.0)
			crossed = TRUE;
		if (pos[2] > 8.0)
			round = TRUE;
		reached = flat(pos, 5.0, 2.0) <= 2.0;
	}
	g_assert_false(crossed);
	g_assert_true(round);
	g_assert_true(reached);
	lf_server_world_get_combat_stats(world_of(&realm), &stats);
	g_assert_cmpuint(stats.levels, ==, 1);
	g_assert_cmpuint(stats.paths, >, 0);

	/* --- without the walls: straight through where the wall would be --- */
	join(&realm, "bot-brin", FLAT, 5.0, 2.0);
	g_assert_null(lf_server_world_get_room_level(world_of(&realm), FLAT));
	crossed = FALSE;
	reached = FALSE;
	for (i = 0; i < 300 && !reached; i++) {
		advance(&realm, 0.05);
		foe_state(&realm, FLAT, 10, NULL, pos);
		if (pos[0] > 9.7 && pos[0] < 10.3 && pos[2] < 8.0)
			crossed = TRUE;
		reached = flat(pos, 5.0, 2.0) <= 2.0;
	}
	g_assert_true(crossed);
	g_assert_true(reached);
	realm_teardown(&realm);
}

/* the gaps unit: a 20 x 10 room cut by a pit from x = 8 to 12 (no floor) */
static GArray *
pit_room(void)
{
	GArray *tris;

	tris = g_array_new(FALSE, FALSE, sizeof(gfloat));
	floor_rect(tris, 0, 0, 8, 10);
	floor_rect(tris, 12, 0, 20, 10);
	return tris;
}

/* the gaps unit: an imp flies over the pit at the player it sees; a rat
 * finds no way and stays on its side */
static void
test_flying(void)
{
	g_autoptr(GArray) tris = NULL;
	GVariantBuilder foes;
	LfServerCombatStats stats;
	gdouble pos[3];
	gboolean over;
	gboolean reached;
	Realm realm;
	guint i;

	realm_setup(&realm, FALSE, FALSE);
	tris = pit_room();
	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	add_foe(&foes, 10, "Imp", MOBILE_IMP, 15.0, 2.0, 200, 1);
	add_foe(&foes, 11, "Rat", MOBILE_RAT, 15.0, 8.0, 200, 1);
	set_plan(&realm, ROOM, plan_of(&foes, NULL, tris));
	realm_start(&realm);

	join(&realm, "bot-aldo", ROOM, 5.0, 2.0);
	g_assert_true(lrg_nav_level_is_baked(lf_server_world_get_room_level(world_of(&realm), ROOM)));
	act(&realm, "bot-aldo", LF_WORLD_ACTION_TAUNT, entity(&realm, ROOM, 10), NULL);
	act(&realm, "bot-aldo", LF_WORLD_ACTION_TAUNT, entity(&realm, ROOM, 11), NULL);
	over = FALSE;
	reached = FALSE;
	for (i = 0; i < 300 && !reached; i++) {
		advance(&realm, 0.05);
		foe_state(&realm, ROOM, 10, NULL, pos);
		if (pos[0] > 8.5 && pos[0] < 11.5)
			over = TRUE;
		reached = flat(pos, 5.0, 2.0) <= 2.0;
	}
	g_assert_true(over);
	g_assert_true(reached);
	/* the rat never left its floor */
	g_assert_true(foe_state(&realm, ROOM, 11, NULL, pos));
	g_assert_cmpfloat(pos[0], >=, 11.5);
	lf_server_world_get_combat_stats(world_of(&realm), &stats);
	g_assert_cmpuint(stats.flights, >, 0);
	realm_teardown(&realm);
}

static void
test_doors(void)
{
	g_autoptr(GArray) tris = NULL;
	GVariantBuilder foes;
	LfServerCombatStats stats;
	gdouble pos[3];
	Realm realm;
	guint i;

	realm_setup(&realm, FALSE, FALSE);
	tris = door_rooms();
	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	add_foe(&foes, 10, "Rat", MOBILE_RAT, 15.0, 5.0, 200, 1);
	set_plan(&realm, ROOM, plan_of(&foes, doorway(0), tris));
	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	add_foe(&foes, 10, "Warrior", MOBILE_WARRIOR, 15.0, 5.0, 200, 1);
	set_plan(&realm, FLAT, plan_of(&foes, doorway(0), tris));
	realm_start(&realm);

	/* --- a closed door holds a rat (it cannot open doors) --- */
	join(&realm, "bot-aldo", ROOM, 8.0, 5.0);
	act(&realm, "bot-aldo", LF_WORLD_ACTION_TAUNT, entity(&realm, ROOM, 10), NULL);
	advance(&realm, 4.0);
	g_assert_true(foe_state(&realm, ROOM, 10, NULL, pos));
	g_assert_cmpfloat(pos[0], >, 10.2);
	g_assert_false(door_open(&realm, ROOM));
	/* the player opens it: the rat comes through */
	act(&realm, "bot-aldo", LF_WORLD_ACTION_USE, entity(&realm, ROOM, 20), NULL);
	g_assert_true(door_open(&realm, ROOM));
	for (i = 0; i < 100; i++) {
		advance(&realm, 0.1);
		foe_state(&realm, ROOM, 10, NULL, pos);
		if (flat(pos, 8.0, 5.0) <= 2.0)
			break;
	}
	g_assert_cmpfloat(pos[0], <, 10.0);
	g_assert_cmpfloat(flat(pos, 8.0, 5.0), <=, 2.0);

	/* --- a warrior opens the door itself --- */
	join(&realm, "bot-brin", FLAT, 8.0, 5.0);
	act(&realm, "bot-brin", LF_WORLD_ACTION_TAUNT, entity(&realm, FLAT, 10), NULL);
	for (i = 0; i < 100; i++) {
		advance(&realm, 0.1);
		foe_state(&realm, FLAT, 10, NULL, pos);
		if (flat(pos, 8.0, 5.0) <= 2.0)
			break;
	}
	g_assert_true(door_open(&realm, FLAT));
	g_assert_cmpfloat(flat(pos, 8.0, 5.0), <=, 2.0);
	lf_server_world_get_combat_stats(world_of(&realm), &stats);
	g_assert_cmpuint(stats.doors_opened, ==, 1);
	realm_teardown(&realm);

	/* --- a locked door holds even a warrior --- */
	realm_setup(&realm, FALSE, FALSE);
	g_array_unref(tris);
	tris = door_rooms();
	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	add_foe(&foes, 10, "Warrior", MOBILE_WARRIOR, 15.0, 5.0, 200, 1);
	set_plan(&realm, ROOM, plan_of(&foes, doorway(3), tris));
	realm_start(&realm);
	join(&realm, "bot-aldo", ROOM, 8.0, 5.0);
	act(&realm, "bot-aldo", LF_WORLD_ACTION_TAUNT, entity(&realm, ROOM, 10), NULL);
	advance(&realm, 5.0);
	g_assert_true(foe_state(&realm, ROOM, 10, NULL, pos));
	g_assert_cmpfloat(pos[0], >, 10.2);
	g_assert_false(door_open(&realm, ROOM));
	lf_server_world_get_combat_stats(world_of(&realm), &stats);
	g_assert_cmpuint(stats.doors_opened, ==, 0);
	g_assert_cmpuint(stats.paths_failed, >, 0);
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Shots                                                              */

static void
test_shots(void)
{
	g_autoptr(GArray) tris = NULL;
	GVariantBuilder foes;
	LfServerCombatStats stats;
	guint health;
	guint before;
	guint64 seen;
	Realm realm;
	guint i;

	realm_setup(&realm, TRUE, FALSE);
	tris = wall_room();
	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	/* behind the wall, and one seen through the gap; neither notices the
	 * players (foe-aggro-radius 0): they stand still */
	add_foe(&foes, 10, "Rat", MOBILE_RAT, 15.0, 2.0, 400, 1);
	add_foe(&foes, 11, "Rat", MOBILE_RAT, 12.0, 9.0, 400, 1);
	set_plan(&realm, ROOM, plan_of(&foes, NULL, tris));
	g_object_set(realm.config, "foe-aggro-radius", 0.0, NULL);
	realm_start(&realm);
	join(&realm, "bot-aldo", ROOM, 5.0, 9.0);
	join(&realm, "bot-brin", ROOM, 5.0, 8.5);
	seen = entity(&realm, ROOM, 11);

	/* --- no bow --- */
	act(&realm, "bot-aldo", LF_WORLD_ACTION_SHOOT, seen, NULL);
	assert_refused(&realm, "bot-aldo", "you hold no bow");
	/* --- a bow and three arrows --- */
	g_assert_true(lf_server_world_equip_guest(world_of(&realm), "bot-aldo", LONG_BOW, 3, NULL));
	g_assert_cmpuint(lf_server_world_count_arrows(world_of(&realm), "bot-aldo"), ==, 3);
	/* through the wall: refused, nothing spent */
	act(&realm, "bot-aldo", LF_WORLD_ACTION_SHOOT, entity(&realm, ROOM, 10), NULL);
	assert_refused(&realm, "bot-aldo", "no clear shot");
	g_assert_cmpuint(lf_server_world_count_arrows(world_of(&realm), "bot-aldo"), ==, 3);
	/* out of range */
	g_object_set(realm.config, "shoot-range", 5.0, NULL);
	act(&realm, "bot-aldo", LF_WORLD_ACTION_SHOOT, seen, NULL);
	assert_refused(&realm, "bot-aldo", "out of range");
	g_object_set(realm.config, "shoot-range", 51.2, NULL);
	/* at a player without PvP */
	act(&realm, "bot-aldo", LF_WORLD_ACTION_SHOOT,
	    lf_server_get_player_entity_id(realm.server, "bot-brin"), NULL);
	assert_refused(&realm, "bot-aldo", "you cannot shoot at another player here");

	/* --- a shot: one arrow spent, the flight, then the hit or the miss --- */
	foe_state(&realm, ROOM, 11, &before, NULL);
	act(&realm, "bot-aldo", LF_WORLD_ACTION_SHOOT, seen, NULL);
	g_assert_cmpstr(last_heard(&realm, "bot-aldo"), ==, "shot::loosed:2");
	g_assert_cmpuint(lf_server_world_count_arrows(world_of(&realm), "bot-aldo"), ==, 2);
	/* the bow's cooldown (Speed 50: 1.33 s) */
	act(&realm, "bot-aldo", LF_WORLD_ACTION_SHOOT, seen, NULL);
	assert_refused(&realm, "bot-aldo", "too fast");
	g_assert_cmpuint(lf_server_world_count_arrows(world_of(&realm), "bot-aldo"), ==, 2);
	/* the arrow flies 7 m at 35 m/s: on its way after 0.1 s, landed at 0.3 */
	advance(&realm, 0.1);
	g_assert_cmpuint(heard(&realm, "bot-aldo", "damaged:Rat:arrow:") +
	                 heard(&realm, "bot-aldo", "missed:Rat:arrow:"), ==, 0);
	advance(&realm, 0.2);
	g_assert_cmpuint(heard(&realm, "bot-aldo", "damaged:Rat:arrow:") +
	                 heard(&realm, "bot-aldo", "missed:Rat:arrow:"), ==, 1);
	foe_state(&realm, ROOM, 11, &health, NULL);
	g_assert_cmpuint(before - health, ==,
	                 heard(&realm, "bot-aldo", "damaged:Rat:arrow:") > 0
	                 ? (guint)atoi(strrchr(last_heard(&realm, "bot-aldo"), ':') + 1) : 0u);
	/* the other two, then none left */
	for (i = 0; i < 2; i++) {
		advance(&realm, 1.5);
		act(&realm, "bot-aldo", LF_WORLD_ACTION_SHOOT, seen, NULL);
	}
	g_assert_cmpstr(last_heard(&realm, "bot-aldo"), ==, "shot::loosed:0");
	g_assert_cmpuint(lf_server_world_count_arrows(world_of(&realm), "bot-aldo"), ==, 0);
	advance(&realm, 1.5);
	act(&realm, "bot-aldo", LF_WORLD_ACTION_SHOOT, seen, NULL);
	assert_refused(&realm, "bot-aldo", "you have no arrows");
	lf_server_world_get_combat_stats(world_of(&realm), &stats);
	g_assert_cmpuint(stats.player_shots, ==, 3);
	g_assert_cmpuint(stats.missile_hits + stats.missile_misses, ==, 3);
	realm_teardown(&realm);

	/* --- a realm that reads no items shoots nothing --- */
	realm_setup(&realm, FALSE, FALSE);
	g_array_unref(tris);
	tris = wall_room();
	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	add_foe(&foes, 11, "Rat", MOBILE_RAT, 12.0, 9.0, 400, 1);
	set_plan(&realm, ROOM, plan_of(&foes, NULL, tris));
	realm_start(&realm);
	join(&realm, "bot-aldo", ROOM, 5.0, 9.0);
	act(&realm, "bot-aldo", LF_WORLD_ACTION_SHOOT, entity(&realm, ROOM, 11), NULL);
	assert_refused(&realm, "bot-aldo", "the realm cannot read bows");
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Foes at range                                                      */

static void
test_ranged_foes(void)
{
	g_autoptr(GArray) tris = NULL;
	GVariantBuilder foes;
	LfServerCombatStats stats;
	LfServerVitals v;
	gdouble pos[3];
	Realm realm;
	guint i;

	realm_setup(&realm, TRUE, TRUE);
	tris = g_array_new(FALSE, FALSE, sizeof(gfloat));
	floor_rect(tris, 0, 0, 60, 10);
	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	add_foe(&foes, 10, "Archer", MOBILE_ARCHER, 30.0, 3.0, 500, 1);
	add_foe(&foes, 11, "Imp", MOBILE_IMP, 30.0, 7.0, 500, 1);
	set_plan(&realm, ROOM, plan_of(&foes, NULL, tris));
	realm_start(&realm);
	/* the player is far from both, and stays (the shape: a lot of health) */
	join(&realm, "bot-aldo", ROOM, 5.0, 5.0);
	g_assert_true(lf_server_world_shape_guest(world_of(&realm), "bot-aldo", "Knight", 10, 5000, 50,
	                                          NULL));
	for (i = 0; i < 1200 && (heard(&realm, "bot-aldo", "shot:Archer:incoming") == 0 ||
	                         heard(&realm, "bot-aldo", "spell:Imp:") == 0); i++) {
		advance(&realm, 0.05);
		place(&realm, "bot-aldo", 5.0, 5.0);
	}
	/* the archer loosed arrows from afar; the imp cast its spells */
	g_assert_cmpuint(heard(&realm, "bot-aldo", "shot:Archer:incoming"), >, 0);
	g_assert_cmpuint(heard(&realm, "bot-aldo", "spell:Imp:"), >, 0);
	lf_server_world_get_combat_stats(world_of(&realm), &stats);
	g_assert_cmpuint(stats.foe_shots, >, 0);
	g_assert_cmpuint(stats.foe_casts, >, 0);
	/* they shot and cast from beyond melee reach */
	foe_state(&realm, ROOM, 10, NULL, pos);
	g_test_message("archer at %.1f %.1f; %" G_GUINT64_FORMAT " arrows, %" G_GUINT64_FORMAT " spells",
	               pos[0], pos[2], stats.foe_shots, stats.foe_casts);
	/* some of it hurt */
	advance(&realm, 5.0);
	v = vitals(&realm, "bot-aldo");
	g_assert_cmpuint(v.health, <, 5000);
	g_assert_cmpuint(heard(&realm, "bot-aldo", "hit:Archer:arrow:") +
	                 heard(&realm, "bot-aldo", "spell:Imp:"), >, 0);
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Spells                                                             */

static void
test_spells(void)
{
	g_autoptr(GArray) tris = NULL;
	GVariantBuilder foes;
	LfServerVitals v;
	guint before;
	guint health;
	guint64 seen;
	gint cost;
	Realm realm;

	realm_setup(&realm, FALSE, FALSE);
	tris = wall_room();
	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	add_foe(&foes, 10, "Rat", MOBILE_RAT, 15.0, 2.0, 400, 1);
	add_foe(&foes, 11, "Rat", MOBILE_RAT, 12.0, 9.0, 400, 1);
	set_plan(&realm, ROOM, plan_of(&foes, NULL, tris));
	g_object_set(realm.config, "foe-aggro-radius", 0.0, NULL);
	realm_start(&realm);
	join(&realm, "bot-aldo", ROOM, 5.0, 9.0);
	g_assert_true(lf_server_world_shape_guest(world_of(&realm), "bot-aldo", "Mage", 10, 100, 500, NULL));
	seen = entity(&realm, ROOM, 11);

	/* --- junk is no spell --- */
	act(&realm, "bot-aldo", LF_WORLD_ACTION_CAST, seen, "target-at-range;fire;Damage-Health:1,2");
	assert_refused(&realm, "bot-aldo", "no such spell");
	/* --- the classic cost from the skills, paid in spell points --- */
	cost = lf_server_world_spell_cost(world_of(&realm), "bot-aldo", BOLT);
	g_assert_cmpint(cost, >=, LF_EFFECT_MANAGER_MIN_CAST_COST);
	v = vitals(&realm, "bot-aldo");
	g_assert_cmpint((gint)v.magicka, >=, cost);
	foe_state(&realm, ROOM, 11, &before, NULL);
	act(&realm, "bot-aldo", LF_WORLD_ACTION_CAST, seen, BOLT);
	g_assert_cmpuint(vitals(&realm, "bot-aldo").magicka, ==, v.magicka - (guint)cost);
	/* the bolt flies 7 m at 25 m/s, then Damage-Health runs on the rat */
	advance(&realm, 0.4);
	g_assert_cmpuint(heard(&realm, "bot-aldo", "spell:Damage-Health:landed:") +
	                 heard(&realm, "bot-aldo", "spell:Damage-Health:resisted:"), ==, 1);
	foe_state(&realm, ROOM, 11, &health, NULL);
	g_assert_cmpuint(before - health, ==, (guint)atoi(strrchr(last_heard(&realm, "bot-aldo"), ':') + 1));
	g_assert_cmpuint(before - health, <=, 10);
	g_test_message("the bolt cost %d and took %u", cost, before - health);

	/* --- no clear line through the wall; too far for a touch --- */
	act(&realm, "bot-aldo", LF_WORLD_ACTION_CAST, entity(&realm, ROOM, 10), BOLT);
	assert_refused(&realm, "bot-aldo", "no clear line");
	act(&realm, "bot-aldo", LF_WORLD_ACTION_CAST, seen, TOUCH);
	assert_refused(&realm, "bot-aldo", "out of range");
	/* --- not enough spell points --- */
	g_assert_true(lf_server_world_shape_guest(world_of(&realm), "bot-aldo", "Mage", 1, 30, 3, NULL));
	act(&realm, "bot-aldo", LF_WORLD_ACTION_CAST, seen, BOLT);
	assert_refused(&realm, "bot-aldo", "not enough spell points");
	realm_teardown(&realm);
}

/* silence between players: resisted or landed, and a silenced player cannot cast */
static void
test_silence(void)
{
	GVariantBuilder foes;
	g_autoptr(GArray) tris = NULL;
	guint8 attributes[LF_WORLD_ATTRIBUTES];
	guint landed;
	guint resisted;
	Realm realm;
	guint i;

	realm_setup(&realm, FALSE, FALSE);
	tris = g_array_new(FALSE, FALSE, sizeof(gfloat));
	floor_rect(tris, 0, 0, 20, 10);
	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	add_foe(&foes, 11, "Rat", MOBILE_RAT, 18.0, 9.0, 400, 1);
	set_plan(&realm, ROOM, plan_of(&foes, NULL, tris));
	g_object_set(realm.config, "foe-aggro-radius", 0.0, NULL);
	realm_start(&realm);
	realm.harm = LF_SERVER_HARM_LETHAL;
	lf_server_world_set_harm_func(world_of(&realm), harm_guard, &realm, NULL);
	join(&realm, "bot-aldo", ROOM, 5.0, 5.0);
	join(&realm, "bot-brin", ROOM, 10.0, 5.0);
	memset(attributes, 50, sizeof(attributes));
	attributes[LF_ATTRIBUTE_WILLPOWER] = 100;
	g_assert_true(lf_server_world_shape_guest(world_of(&realm), "bot-aldo", "Mage", 20, 100, 60000,
	                                          NULL));
	g_assert_true(lf_server_world_shape_guest(world_of(&realm), "bot-brin", "Mage", 20, 100, 500,
	                                          attributes));

	/* --- the save against an effect without magnitude: resisted (and
	 * nothing lands) until a cast gets through --- */
	landed = 0;
	resisted = 0;
	for (i = 0; i < 60 && landed == 0; i++) {
		forget(&realm, "bot-aldo");
		act(&realm, "bot-aldo", LF_WORLD_ACTION_CAST,
		    lf_server_get_player_entity_id(realm.server, "bot-brin"), SILENCE);
		advance(&realm, 0.3);
		landed += heard(&realm, "bot-aldo", "spell:Silence:landed:");
		resisted += heard(&realm, "bot-aldo", "spell:Silence:resisted:");
	}
	g_test_message("silence: landed after %u resisted casts", resisted);
	g_assert_cmpuint(landed, ==, 1);
	g_assert_cmpuint(resisted, >, 0);
	g_assert_cmpuint(realm.harmed, ==, 0);   /* silence takes no health */

	/* --- the silenced cannot cast; the caster still can --- */
	act(&realm, "bot-brin", LF_WORLD_ACTION_CAST, lf_server_world_get_entity_id(world_of(&realm), ROOM, 11),
	    BOLT);
	assert_refused(&realm, "bot-brin", "you are silenced");
	forget(&realm, "bot-aldo");
	act(&realm, "bot-aldo", LF_WORLD_ACTION_CAST, lf_server_world_get_entity_id(world_of(&realm), ROOM, 11),
	    BOLT);
	g_assert_cmpuint(heard(&realm, "bot-aldo", "refused:"), ==, 0);
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* PvP                                                                */

static void
test_pvp(void)
{
	GVariantBuilder foes;
	g_autoptr(GArray) tris = NULL;
	guint64 brin;
	Realm realm;
	guint i;

	realm_setup(&realm, TRUE, FALSE);
	tris = g_array_new(FALSE, FALSE, sizeof(gfloat));
	floor_rect(tris, 0, 0, 20, 10);
	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	add_foe(&foes, 11, "Rat", MOBILE_RAT, 18.0, 9.0, 400, 1);
	set_plan(&realm, ROOM, plan_of(&foes, NULL, tris));
	g_object_set(realm.config, "foe-aggro-radius", 0.0, NULL);
	realm_start(&realm);
	join(&realm, "bot-aldo", ROOM, 5.0, 5.0);
	join(&realm, "bot-brin", ROOM, 6.5, 5.0);
	brin = lf_server_get_player_entity_id(realm.server, "bot-brin");
	g_assert_cmpuint(brin, !=, 0);
	g_assert_cmpstr(lf_server_find_player_by_entity(realm.server, brin), ==, "bot-brin");
	g_assert_true(lf_server_world_equip_guest(world_of(&realm), "bot-aldo", LONG_BOW, 99, NULL));
	g_assert_true(lf_server_world_shape_guest(world_of(&realm), "bot-aldo", "Spellsword", 20, 100,
	                                          60000, NULL));
	g_assert_true(lf_server_world_shape_guest(world_of(&realm), "bot-brin", "Knight", 5, 40, 20, NULL));

	/* --- no harm guard: the realm has no PvP --- */
	act(&realm, "bot-aldo", LF_WORLD_ACTION_ATTACK, brin, NULL);
	assert_refused(&realm, "bot-aldo", "you cannot attack another player here");
	act(&realm, "bot-aldo", LF_WORLD_ACTION_SHOOT, brin, NULL);
	assert_refused(&realm, "bot-aldo", "you cannot shoot at another player here");
	act(&realm, "bot-aldo", LF_WORLD_ACTION_CAST, brin, BOLT);
	assert_refused(&realm, "bot-aldo", "you cannot cast at another player here");
	g_assert_cmpuint(vitals(&realm, "bot-brin").health, ==, 40);

	/* --- a duel: hurt, but the last point stays --- */
	realm.harm = LF_SERVER_HARM_YIELD;
	lf_server_world_set_harm_func(world_of(&realm), harm_guard, &realm, NULL);
	for (i = 0; i < 400 && vitals(&realm, "bot-brin").health > 1; i++) {
		if (i % 3 == 0)
			act(&realm, "bot-aldo", LF_WORLD_ACTION_ATTACK, brin, NULL);
		else if (i % 3 == 1)
			act(&realm, "bot-aldo", LF_WORLD_ACTION_SHOOT, brin, NULL);
		else
			act(&realm, "bot-aldo", LF_WORLD_ACTION_CAST, brin, BOLT);
		advance(&realm, 0.5);
	}
	g_assert_cmpuint(vitals(&realm, "bot-brin").health, ==, 1);
	g_assert_false(vitals(&realm, "bot-brin").dead);
	g_assert_cmpuint(realm.harmed, >, 0);
	g_assert_cmpuint(realm.downs, >=, 1);
	g_assert_cmpuint(heard(&realm, "bot-brin", "died:"), ==, 0);

	/* --- the wild: a lethal harm kills --- */
	realm.harm = LF_SERVER_HARM_LETHAL;
	for (i = 0; i < 100 && !vitals(&realm, "bot-brin").dead; i++) {
		act(&realm, "bot-aldo", LF_WORLD_ACTION_CAST, brin, BOLT);
		advance(&realm, 0.5);
	}
	g_assert_true(vitals(&realm, "bot-brin").dead);
	g_assert_cmpuint(heard(&realm, "bot-brin", "died:aldo:"), ==, 1);
	/* the dead are no target */
	act(&realm, "bot-aldo", LF_WORLD_ACTION_SHOOT, brin, NULL);
	assert_refused(&realm, "bot-aldo", "no target to shoot there");
	realm_teardown(&realm);
}

/* a group command of @account (the groups answer before it returns) */
static void
party_command(
	Realm          *realm,
	const gchar    *account,
	LfPartyCommand  command,
	const gchar    *target
){
	g_autoptr(GVariant) payload = NULL;

	payload = g_variant_ref_sink(g_variant_new("(yssu)", (guint8)command, target, "", 0u));
	g_assert_true(lf_server_groups_handle(lf_server_get_groups(realm->server), account,
	                                      LF_ONLINE_OPCODE_PARTY, payload));
}

/*
 * M17 integration: the party target is a real body now, so a spell at a
 * member of the caster's group that neither hurts nor holds lands as a
 * friend's (the heal counts); a stranger and a hostile spell still need
 * the harm guard.
 */
static void
test_party_spells(void)
{
	g_autoptr(GArray) tris = NULL;
	GVariantBuilder foes;
	LfServerGroups *groups;
	static const guint8 weak[8] = { 50, 40, 5, 50, 50, 40, 50, 5 };
	guint64 brin;
	guint wounded;
	guint healed;
	Realm realm;
	guint i;

	realm_setup(&realm, TRUE, FALSE);
	tris = g_array_new(FALSE, FALSE, sizeof(gfloat));
	floor_rect(tris, 0, 0, 20, 10);
	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	add_foe(&foes, 11, "Rat", MOBILE_RAT, 18.0, 9.0, 400, 1);
	set_plan(&realm, ROOM, plan_of(&foes, NULL, tris));
	g_object_set(realm.config, "foe-aggro-radius", 0.0, NULL);
	realm_start(&realm);
	join(&realm, "bot-aldo", ROOM, 5.0, 5.0);
	join(&realm, "bot-brin", ROOM, 6.5, 5.0);
	brin = lf_server_get_player_entity_id(realm.server, "bot-brin");
	g_assert_true(lf_server_world_shape_guest(world_of(&realm), "bot-aldo", "Spellsword", 20, 100,
	                                          60000, NULL));
	/* a weak will and no luck: brin seldom saves against a spell (the
	 * classic saving throw cuts a heal's magnitude too) */
	g_assert_true(lf_server_world_shape_guest(world_of(&realm), "bot-brin", "Knight", 5, 60, 20,
	                                          weak));

	/* --- wounded in a duel, then the realm has no PvP again --- */
	realm.harm = LF_SERVER_HARM_YIELD;
	lf_server_world_set_harm_func(world_of(&realm), harm_guard, &realm, NULL);
	for (i = 0; i < 100 && vitals(&realm, "bot-brin").health > 30; i++) {
		act(&realm, "bot-aldo", LF_WORLD_ACTION_CAST, brin, BOLT);
		advance(&realm, 0.5);
	}
	lf_server_world_set_harm_func(world_of(&realm), NULL, NULL, NULL);
	wounded = vitals(&realm, "bot-brin").health;
	g_assert_cmpuint(wounded, <=, 30);
	g_assert_cmpuint(wounded, >, 0);

	/* --- a stranger's heal is a spell at another player: refused --- */
	act(&realm, "bot-aldo", LF_WORLD_ACTION_CAST, brin, HEAL_TOUCH);
	assert_refused(&realm, "bot-aldo", "you cannot cast at another player here");
	g_assert_cmpuint(vitals(&realm, "bot-brin").health, ==, wounded);

	/* --- one party --- */
	party_command(&realm, "bot-aldo", LF_PARTY_COMMAND_INVITE, "bot-brin");
	party_command(&realm, "bot-brin", LF_PARTY_COMMAND_ACCEPT, "bot-aldo");
	groups = lf_server_get_groups(realm.server);
	g_assert_cmpuint(lf_server_groups_get_group_id(groups, "bot-aldo"), !=, 0);
	g_assert_cmpuint(lf_server_groups_get_group_id(groups, "bot-aldo"), ==,
	                 lf_server_groups_get_group_id(groups, "bot-brin"));
	advance(&realm, 0.5);

	/* --- a friend's heal by touch lands and heals there at once (its
	 * first magic round; a made saving throw may still cut it) --- */
	forget(&realm, "bot-aldo");
	forget(&realm, "bot-brin");
	for (i = 0; i < 20 && vitals(&realm, "bot-brin").health == wounded; i++) {
		act(&realm, "bot-aldo", LF_WORLD_ACTION_CAST, brin, HEAL_TOUCH);
		advance(&realm, 0.5);
	}
	g_assert_cmpuint(heard(&realm, "bot-aldo", "refused:"), ==, 0);
	g_assert_cmpuint(heard(&realm, "bot-aldo", "spell:Heal-Health:landed:"), >=, 1);
	g_assert_cmpuint(heard(&realm, "bot-brin", "healed:aldo:"), >=, 1);
	healed = vitals(&realm, "bot-brin").health;
	g_assert_cmpuint(healed, >, wounded);
	g_assert_cmpuint(realm.harmed, >, 0);   /* the duel's */

	/* --- a bolt at a friend still needs the guard --- */
	advance(&realm, 0.5);
	act(&realm, "bot-aldo", LF_WORLD_ACTION_CAST, brin, BOLT);
	assert_refused(&realm, "bot-aldo", "you cannot cast at another player here");
	g_assert_cmpuint(vitals(&realm, "bot-brin").health, ==, healed);

	/* --- at range: the missile heals on arrival --- */
	place(&realm, "bot-brin", 15.0, 5.0);
	advance(&realm, 0.5);
	forget(&realm, "bot-aldo");
	for (i = 0; i < 20 && vitals(&realm, "bot-brin").health == healed; i++) {
		act(&realm, "bot-aldo", LF_WORLD_ACTION_CAST, brin, HEAL_RANGE);
		advance(&realm, 1.0);
	}
	g_assert_cmpuint(heard(&realm, "bot-aldo", "refused:"), ==, 0);
	g_assert_cmpuint(heard(&realm, "bot-aldo", "spell:Heal-Health:landed:"), >=, 1);
	g_assert_cmpuint(vitals(&realm, "bot-brin").health, >, healed);
	g_assert_cmpuint(vitals(&realm, "bot-brin").health, <=, 60);
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Memory                                                             */

static void
test_memory(void)
{
	g_autoptr(GArray) tris = NULL;
	GVariantBuilder foes;
	gdouble before[3];
	gdouble after[3];
	Realm realm;

	realm_setup(&realm, FALSE, FALSE);
	tris = wall_room();
	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	add_foe(&foes, 10, "Rat", MOBILE_RAT, 15.0, 2.0, 400, 1);
	set_plan(&realm, ROOM, plan_of(&foes, NULL, tris));
	realm_start(&realm);
	join(&realm, "bot-aldo", ROOM, 5.0, 2.0);
	act(&realm, "bot-aldo", LF_WORLD_ACTION_TAUNT, entity(&realm, ROOM, 10), NULL);
	advance(&realm, 2.0);
	foe_state(&realm, ROOM, 10, NULL, before);
	g_assert_cmpfloat(flat(before, 15.0, 2.0), >, 2.0);
	/* everybody leaves: the room sleeps (its memory written) */
	g_assert_true(lf_server_remove_bot(realm.server, "bot-aldo"));
	advance(&realm, 3.0);
	g_assert_false(lf_server_world_is_room_run(world_of(&realm), ROOM));
	/* the server closes the empty room (its sweep) */
	lf_server_iterate(realm.server);
	/* and wakes with the rat where it stood */
	join(&realm, "bot-brin", ROOM, 1.0, 1.0);
	g_assert_true(lf_server_world_is_room_run(world_of(&realm), ROOM));
	foe_state(&realm, ROOM, 10, NULL, after);
	g_assert_cmpfloat(flat(after, before[0], before[2]), <, 0.5);
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Bots                                                               */

static void
test_bots_at_range(void)
{
	g_autoptr(GArray) tris = NULL;
	g_autoptr(GPtrArray) accounts = NULL;
	GVariantBuilder foes;
	guint shots;
	guint casts;
	Realm realm;
	guint i;

	realm_setup(&realm, TRUE, FALSE);
	tris = g_array_new(FALSE, FALSE, sizeof(gfloat));
	floor_rect(tris, -10, -10, 60, 20);
	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	add_foe(&foes, 10, "Rat", MOBILE_RAT, 20.0, 5.0, 3000, 1);
	set_plan(&realm, ROOM, plan_of(&foes, NULL, tris));
	g_object_set(realm.config, "bots-enabled", TRUE, "bots-rooms", ROOM, "bots-per-room", 3u,
	             "bots-level", 6u, "bots-difficulty", "expert", NULL);
	realm_start(&realm);
	lf_server_bots_fill_rooms(lf_server_get_bots(realm.server));
	accounts = lf_server_bots_list(lf_server_get_bots(realm.server));
	g_assert_cmpuint(accounts->len, ==, 3);
	for (i = 0; i < 60; i++)
		lf_server_bots_advance(lf_server_get_bots(realm.server), 0.5);
	shots = 0;
	casts = 0;
	for (i = 0; i < accounts->len; i++) {
		LfServerActor *actor;
		LfBot *bot;

		actor = lf_server_bots_get_actor(lf_server_get_bots(realm.server),
		                                 (const gchar *)g_ptr_array_index(accounts, i));
		bot = lf_server_bots_get_bot(lf_server_get_bots(realm.server),
		                             (const gchar *)g_ptr_array_index(accounts, i));
		g_test_message("%s (%s): %u swings, %u arrows, %u spells, %u paths",
		               (const gchar *)g_ptr_array_index(accounts, i),
		               lf_enum_to_nick(LF_TYPE_BOT_ROLE, (gint)lf_bot_get_role(bot)),
		               lf_server_actor_get_swings(actor), lf_server_actor_get_shots(actor),
		               lf_server_actor_get_casts(actor), lf_server_actor_get_path_count(actor));
		if (lf_bot_get_role(bot) == LF_BOT_ROLE_DAMAGE)
			shots += lf_server_actor_get_shots(actor);
		if (lf_bot_get_role(bot) == LF_BOT_ROLE_HEALER)
			casts += lf_server_actor_get_casts(actor);
	}
	g_assert_cmpuint(shots, >, 0);
	g_assert_cmpuint(casts, >, 0);
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* The gaps unit (M15 .. M17)                                         */

#define HEAL_AREA "area-around-caster;magic;Heal-Health:1,0,1,0,0,1,6,6,0,0,1"
#define FIRE_AREA "area-around-caster;fire;Damage-Health:1,0,1,0,0,1,6,6,0,0,1"
#define FIRE_BURST "area-at-range;fire;Damage-Health:1,0,1,0,0,1,6,6,0,0,1"

/* a friend's heal is welcome: no saving throw on its magnitude, and an
 * area heal reaches the group's members without the harm guard */
static void
test_friendly_spells(void)
{
	g_autoptr(GArray) tris = NULL;
	GVariantBuilder foes;
	static const guint8 strong[8] = { 50, 40, 100, 50, 50, 40, 50, 100 };
	guint64 brin;
	guint first;
	guint before;
	guint gained;
	Realm realm;
	guint i;

	realm_setup(&realm, TRUE, FALSE);
	tris = g_array_new(FALSE, FALSE, sizeof(gfloat));
	floor_rect(tris, 0, 0, 20, 10);
	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	add_foe(&foes, 11, "Rat", MOBILE_RAT, 18.0, 9.0, 400, 1);
	set_plan(&realm, ROOM, plan_of(&foes, NULL, tris));
	g_object_set(realm.config, "foe-aggro-radius", 0.0, NULL);
	realm_start(&realm);
	join(&realm, "bot-aldo", ROOM, 5.0, 5.0);
	join(&realm, "bot-brin", ROOM, 6.5, 5.0);
	join(&realm, "bot-cara", ROOM, 5.0, 6.5);
	brin = lf_server_get_player_entity_id(realm.server, "bot-brin");
	g_assert_true(lf_server_world_shape_guest(world_of(&realm), "bot-aldo", "Spellsword", 20, 100,
	                                          60000, NULL));
	/* a strong will and all the luck: the classic saving throw would cut
	 * almost every heal's magnitude */
	g_assert_true(lf_server_world_shape_guest(world_of(&realm), "bot-brin", "Knight", 5, 200, 20,
	                                          strong));
	g_assert_true(lf_server_world_shape_guest(world_of(&realm), "bot-cara", "Knight", 5, 200, 20,
	                                          strong));
	/* wounded in a duel (blows: a strong will shrugs off the bolts) */
	realm.harm = LF_SERVER_HARM_YIELD;
	lf_server_world_set_harm_func(world_of(&realm), harm_guard, &realm, NULL);
	for (i = 0; i < 2000 && (vitals(&realm, "bot-brin").health > 60 ||
	                         vitals(&realm, "bot-cara").health > 60); i++) {
		if (vitals(&realm, "bot-brin").health > 60)
			act(&realm, "bot-aldo", LF_WORLD_ACTION_ATTACK, brin, NULL);
		advance(&realm, 0.06);
		if (vitals(&realm, "bot-cara").health > 60)
			act(&realm, "bot-aldo", LF_WORLD_ACTION_ATTACK,
			    lf_server_get_player_entity_id(realm.server, "bot-cara"), NULL);
		advance(&realm, 0.06);
	}
	lf_server_world_set_harm_func(world_of(&realm), NULL, NULL, NULL);
	g_assert_cmpuint(vitals(&realm, "bot-brin").health, <=, 60);
	g_assert_cmpuint(vitals(&realm, "bot-cara").health, <=, 60);
	party_command(&realm, "bot-aldo", LF_PARTY_COMMAND_INVITE, "bot-brin");
	party_command(&realm, "bot-brin", LF_PARTY_COMMAND_ACCEPT, "bot-aldo");
	advance(&realm, 0.5);

	/* --- every touch heal at the friend lands whole: the same gain each
	 * time, never cut by a made saving throw --- */
	first = 0;
	for (i = 0; i < 6; i++) {
		before = vitals(&realm, "bot-brin").health;
		forget(&realm, "bot-aldo");
		act(&realm, "bot-aldo", LF_WORLD_ACTION_CAST, brin, HEAL_TOUCH);
		g_assert_cmpuint(heard(&realm, "bot-aldo", "refused:"), ==, 0);
		g_assert_cmpuint(heard(&realm, "bot-aldo", "spell:Heal-Health:landed:"), ==, 1);
		gained = vitals(&realm, "bot-brin").health - before;
		g_assert_cmpuint(gained, >, 0);
		if (first == 0)
			first = gained;
		g_assert_cmpuint(gained, ==, first);
		advance(&realm, 0.5);
	}

	/* --- an area heal around the caster: the member within 4 m heals,
	 * the stranger beside her is left alone (no harm guard asked, none
	 * set: nothing refused, nothing harmed) --- */
	before = vitals(&realm, "bot-brin").health;
	gained = vitals(&realm, "bot-cara").health;
	realm.harmed = 0;
	forget(&realm, "bot-aldo");
	act(&realm, "bot-aldo", LF_WORLD_ACTION_CAST, 0, HEAL_AREA);
	g_assert_cmpuint(heard(&realm, "bot-aldo", "refused:"), ==, 0);
	g_assert_cmpuint(vitals(&realm, "bot-brin").health, ==, before + first);
	g_assert_cmpuint(vitals(&realm, "bot-cara").health, ==, gained);
	g_assert_cmpuint(realm.harmed, ==, 0);

	/* --- a fire area around the caster still spares the friend without
	 * a guard (hostile spells ask it) --- */
	before = vitals(&realm, "bot-brin").health;
	advance(&realm, 0.5);
	act(&realm, "bot-aldo", LF_WORLD_ACTION_CAST, 0, FIRE_AREA);
	g_assert_cmpuint(vitals(&realm, "bot-brin").health, ==, before);
	realm_teardown(&realm);
}

/* a foe's area spell reaches every player round it (and round where its
 * burst lands), not only its target */
static void
test_foe_area(void)
{
	g_autoptr(GArray) tris = NULL;
	GVariantBuilder foes;
	static const guint8 weak[8] = { 50, 40, 5, 50, 50, 40, 50, 5 };
	Realm realm;
	guint i;

	realm_setup(&realm, TRUE, TRUE);
	tris = g_array_new(FALSE, FALSE, sizeof(gfloat));
	floor_rect(tris, -10, -10, 40, 20);
	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	add_foe(&foes, 12, "Imp", MOBILE_IMP, 5.0, 5.0, 400, 1);
	set_plan(&realm, ROOM, plan_of(&foes, NULL, tris));
	g_object_set(realm.config, "foe-aggro-radius", 0.0, NULL);
	realm_start(&realm);
	join(&realm, "bot-aldo", ROOM, 6.0, 5.0);
	join(&realm, "bot-brin", ROOM, 5.0, 7.0);
	join(&realm, "bot-cara", ROOM, 20.0, 5.0);
	for (i = 0; i < 3; i++)
		g_assert_true(lf_server_world_shape_guest(world_of(&realm),
		                                          i == 0 ? "bot-aldo" : (i == 1 ? "bot-brin" : "bot-cara"),
		                                          "Knight", 5, 100, 20, weak));
	if (!lf_server_world_foe_cast(world_of(&realm), ROOM, 12, "bot-aldo", FIRE_AREA)) {
		g_test_skip("the imp has no classic body in this build's catalog");
		realm_teardown(&realm);
		return;
	}
	/* around the imp: its target and the one beside it, not the far one */
	g_assert_cmpuint(heard(&realm, "bot-aldo", "spell:Imp:"), ==, 1);
	g_assert_cmpuint(heard(&realm, "bot-brin", "spell:Imp:"), ==, 1);
	g_assert_cmpuint(heard(&realm, "bot-cara", "spell:Imp:"), ==, 0);

	/* --- a burst at range: lands where it was aimed (by the far one) and
	 * takes whoever stands round there --- */
	place(&realm, "bot-brin", 21.0, 6.0);
	forget(&realm, "bot-brin");
	forget(&realm, "bot-cara");
	forget(&realm, "bot-aldo");
	g_assert_true(lf_server_world_foe_cast(world_of(&realm), ROOM, 12, "bot-cara", FIRE_BURST));
	advance(&realm, 1.5);
	g_assert_cmpuint(heard(&realm, "bot-cara", "spell:Imp:"), ==, 1);
	g_assert_cmpuint(heard(&realm, "bot-brin", "spell:Imp:"), ==, 1);
	g_assert_cmpuint(heard(&realm, "bot-aldo", "spell:Imp:"), ==, 0);
	realm_teardown(&realm);
}

/* the realm's blows, casts and picks raise the realm character's skills */
static void
test_skills(void)
{
	g_autoptr(GArray) tris = NULL;
	GVariantBuilder foes;
	LfServerCombatStats stats;
	guint64 rat;
	guint uses;
	gint hand;
	gint destruction;
	Realm realm;
	guint i;

	realm_setup(&realm, TRUE, FALSE);
	tris = g_array_new(FALSE, FALSE, sizeof(gfloat));
	floor_rect(tris, 0, 0, 20, 10);
	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	add_foe(&foes, 10, "Rat", MOBILE_RAT, 6.0, 5.0, 60000, 1);
	set_plan(&realm, ROOM, plan_of(&foes, NULL, tris));
	g_object_set(realm.config, "foe-aggro-radius", 0.0, NULL);
	realm_start(&realm);
	join(&realm, "bot-aldo", ROOM, 5.0, 5.0);
	g_assert_true(lf_server_world_shape_guest(world_of(&realm), "bot-aldo", "Spellsword", 1, 100,
	                                          60000, NULL));
	rat = entity(&realm, ROOM, 10);
	g_assert_cmpint(lf_server_world_get_skill(world_of(&realm), "bot-aldo", LF_SKILL_HAND_TO_HAND, &uses),
	                ==, LF_SERVER_CHARACTER_DEFAULT_SKILL);
	g_assert_cmpuint(uses, ==, 0);

	/* --- bare-handed blows: hand-to-hand and critical strike --- */
	for (i = 0; i < 40; i++) {
		act(&realm, "bot-aldo", LF_WORLD_ACTION_ATTACK, rat, NULL);
		advance(&realm, 0.06);
	}
	hand = lf_server_world_get_skill(world_of(&realm), "bot-aldo", LF_SKILL_HAND_TO_HAND, NULL);
	g_assert_cmpint(hand, >, LF_SERVER_CHARACTER_DEFAULT_SKILL);
	g_assert_cmpint(lf_server_world_get_skill(world_of(&realm), "bot-aldo", LF_SKILL_CRITICAL_STRIKE,
	                                          NULL), >, LF_SERVER_CHARACTER_DEFAULT_SKILL);
	g_assert_cmpuint(heard(&realm, "bot-aldo", "skill:hand-to-hand:"), >=, 1);
	g_assert_cmpuint(heard(&realm, "bot-aldo", "skill:hand-to-hand:raised:11"), ==, 1);

	/* --- casts: the school of the spell's effect --- */
	destruction = lf_server_world_get_skill(world_of(&realm), "bot-aldo", LF_SKILL_DESTRUCTION, NULL);
	for (i = 0; i < 30; i++) {
		act(&realm, "bot-aldo", LF_WORLD_ACTION_CAST, rat, TOUCH);
		advance(&realm, 0.1);
	}
	g_assert_cmpint(lf_server_world_get_skill(world_of(&realm), "bot-aldo", LF_SKILL_DESTRUCTION, NULL),
	                >, destruction);
	/* a school it never used stays where it was */
	g_assert_cmpint(lf_server_world_get_skill(world_of(&realm), "bot-aldo", LF_SKILL_ALTERATION, &uses),
	                ==, LF_SERVER_CHARACTER_DEFAULT_SKILL);
	g_assert_cmpuint(uses, ==, 0);
	lf_server_world_get_combat_stats(world_of(&realm), &stats);
	g_assert_cmpuint(stats.skills_raised, >=, 3);
	realm_teardown(&realm);
}

static gboolean
on_damage_cancel(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)user_data;
	if (g_strcmp0(lf_hook_event_get_string(event, "target-kind"), "monster") == 0 &&
	    lf_hook_event_get_boolean(event, "server", FALSE))
		lf_hook_event_set_int(event, "amount", 0);
	return FALSE;
}

static gboolean
on_skill_gain(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)user_data;
	lf_hook_event_set_int(event, "value", lf_hook_event_get_int(event, "value", 0) * 1000);
	return FALSE;
}

/* the damage hook and the formula hooks run on the server's bus */
static void
test_server_hooks(void)
{
	g_autoptr(GArray) tris = NULL;
	GVariantBuilder foes;
	LfServerCombatStats stats;
	LfHookBus *bus;
	guint health;
	guint64 rat;
	guint id;
	Realm realm;
	guint i;

	realm_setup(&realm, TRUE, FALSE);
	tris = g_array_new(FALSE, FALSE, sizeof(gfloat));
	floor_rect(tris, 0, 0, 20, 10);
	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	add_foe(&foes, 10, "Rat", MOBILE_RAT, 6.0, 5.0, 400, 1);
	set_plan(&realm, ROOM, plan_of(&foes, NULL, tris));
	g_object_set(realm.config, "foe-aggro-radius", 0.0, NULL);
	realm_start(&realm);
	join(&realm, "bot-aldo", ROOM, 5.0, 5.0);
	g_assert_true(lf_server_world_shape_guest(world_of(&realm), "bot-aldo", "Spellsword", 20, 100,
	                                          60000, NULL));
	rat = entity(&realm, ROOM, 10);
	bus = lf_server_mods_get_hooks(lf_server_get_mods(realm.server));
	g_assert_nonnull(bus);

	/* --- a damage handler on the server's bus cancels every hit on a foe:
	 * blows and spells alike take nothing --- */
	id = lf_hook_bus_connect(bus, LF_HOOK_DAMAGE, on_damage_cancel, NULL, NULL,
	                         LF_HOOK_PRIORITY_DEFAULT);
	for (i = 0; i < 20; i++) {
		act(&realm, "bot-aldo", LF_WORLD_ACTION_ATTACK, rat, NULL);
		act(&realm, "bot-aldo", LF_WORLD_ACTION_CAST, rat, TOUCH);
		advance(&realm, 0.1);
	}
	foe_state(&realm, ROOM, 10, &health, NULL);
	g_assert_cmpuint(health, ==, 400);
	g_assert_cmpuint(heard(&realm, "bot-aldo", "damaged:Rat:"), ==, 0);
	lf_server_world_get_combat_stats(world_of(&realm), &stats);
	g_assert_cmpuint(stats.damage_hooked, >, 0);
	lf_hook_bus_disconnect(bus, id);
	/* the client session's own bus (none here) is back once the realm acted */
	g_assert_true(lf_formula_hooks_get_bus() != bus);

	/* --- the skill-gain formula on the server's bus: a thousand uses a
	 * blow, a point at once --- */
	id = lf_hook_bus_connect(bus, LF_HOOK_FORMULA_SKILL_GAIN, on_skill_gain, NULL, NULL,
	                         LF_HOOK_PRIORITY_DEFAULT);
	i = (guint)lf_server_world_get_skill(world_of(&realm), "bot-aldo", LF_SKILL_HAND_TO_HAND, NULL);
	act(&realm, "bot-aldo", LF_WORLD_ACTION_ATTACK, rat, NULL);
	g_assert_cmpint(lf_server_world_get_skill(world_of(&realm), "bot-aldo", LF_SKILL_HAND_TO_HAND, NULL),
	                ==, (gint)i + 1);
	lf_hook_bus_disconnect(bus, id);
	/* and without the handler the blows hurt again */
	for (i = 0; i < 40 && health == 400; i++) {
		advance(&realm, 0.1);
		act(&realm, "bot-aldo", LF_WORLD_ACTION_ATTACK, rat, NULL);
		foe_state(&realm, ROOM, 10, &health, NULL);
	}
	g_assert_cmpuint(health, <, 400);
	realm_teardown(&realm);
}

/* the enhanced combat moves on the server (foe-tactics) */
static void
run_tactics(
	gboolean             tactics,
	guint                level,
	LfServerCombatStats *out
){
	g_autoptr(GArray) tris = NULL;
	GVariantBuilder foes;
	Realm realm;
	guint i;

	realm_setup(&realm, FALSE, FALSE);
	tris = g_array_new(FALSE, FALSE, sizeof(gfloat));
	floor_rect(tris, -30, -30, 30, 30);
	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	add_foe(&foes, 10, "Rat", MOBILE_RAT, 10.0, 0.0, 60000, 1);
	set_plan(&realm, ROOM, plan_of(&foes, NULL, tris));
	g_object_set(realm.config, "foe-tactics", tactics, NULL);
	realm_start(&realm);
	join(&realm, "bot-aldo", ROOM, 0.0, 0.0);
	g_assert_true(lf_server_world_shape_guest(world_of(&realm), "bot-aldo", "Knight", level, 60000,
	                                          20, NULL));
	for (i = 0; i < 300; i++)
		advance(&realm, 0.1);
	lf_server_world_get_combat_stats(world_of(&realm), out);
	realm_teardown(&realm);
}

static void
test_tactics(void)
{
	LfServerCombatStats stats;

	/* --- off: the classic chase --- */
	run_tactics(FALSE, 20, &stats);
	g_assert_cmpuint(stats.retreats, ==, 0);
	g_assert_cmpuint(stats.strafes, ==, 0);
	/* --- a rat facing a far stronger player mostly keeps away --- */
	run_tactics(TRUE, 20, &stats);
	g_assert_cmpuint(stats.retreats, >, 0);
	/* --- facing a weaker one it closes in, sidestepping now and then --- */
	run_tactics(TRUE, 1, &stats);
	g_assert_cmpuint(stats.strafes, >, 0);
}

/* the game's arrow already landed: the realm lands it at once */
static void
test_landed_shot(void)
{
	g_autoptr(GArray) tris = NULL;
	g_autoptr(GVariant) payload = NULL;
	GVariantBuilder foes;
	LfServerCombatStats stats;
	guint64 rat;
	Realm realm;

	realm_setup(&realm, TRUE, FALSE);
	tris = g_array_new(FALSE, FALSE, sizeof(gfloat));
	floor_rect(tris, 0, 0, 60, 10);
	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	add_foe(&foes, 10, "Rat", MOBILE_RAT, 40.0, 5.0, 400, 1);
	set_plan(&realm, ROOM, plan_of(&foes, NULL, tris));
	g_object_set(realm.config, "foe-aggro-radius", 0.0, NULL);
	realm_start(&realm);
	join(&realm, "bot-aldo", ROOM, 5.0, 5.0);
	g_assert_true(lf_server_world_equip_guest(world_of(&realm), "bot-aldo", LONG_BOW, 3, NULL));
	rat = entity(&realm, ROOM, 10);
	/* 35 m at 35 m/s is a second's flight; landed, it strikes at the next tick */
	payload = g_variant_ref_sink(g_variant_new("(ytsu)", (guint8)LF_WORLD_ACTION_SHOOT, rat, "",
	                                           LF_WORLD_ACTION_LANDED));
	g_assert_true(lf_server_world_handle(world_of(&realm), "bot-aldo", LF_ONLINE_OPCODE_WORLD_ACTION,
	                                     payload));
	advance(&realm, 0.05);
	g_assert_cmpuint(heard(&realm, "bot-aldo", "damaged:Rat:arrow:") +
	                 heard(&realm, "bot-aldo", "missed:Rat:arrow:"), ==, 1);
	g_assert_cmpint(lf_server_world_get_skill(world_of(&realm), "bot-aldo", LF_SKILL_ARCHERY, NULL),
	                >=, 1);
	lf_server_world_get_combat_stats(world_of(&realm), &stats);
	g_assert_cmpuint(stats.landed_shots, ==, 1);
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* The gaps unit (G2): ladders and water                              */

/* a lower floor (x 0 .. 10, y 0) under a ledge (a block x 10 .. 20, top y 4) */
static GArray *
ledge_room(void)
{
	GArray *tris;

	tris = g_array_new(FALSE, FALSE, sizeof(gfloat));
	floor_rect(tris, 0, 0, 10, 10);
	box(tris, 10.0f, 0.0f, 0.0f, 20.0f, 4.0f, 10.0f);
	return tris;
}

/* banks (blocks x 0 .. 10 and 14 .. 24, top y 0) round a pit (floor y -3) */
static GArray *
pool_room(void)
{
	const gfloat a[3] = { 10.0f, -3.0f, 0.0f };
	const gfloat b[3] = { 14.0f, -3.0f, 0.0f };
	const gfloat c[3] = { 14.0f, -3.0f, 10.0f };
	const gfloat d[3] = { 10.0f, -3.0f, 10.0f };
	GArray *tris;

	tris = g_array_new(FALSE, FALSE, sizeof(gfloat));
	box(tris, 0.0f, -3.0f, 0.0f, 10.0f, 0.0f, 10.0f);
	box(tris, 14.0f, -3.0f, 0.0f, 24.0f, 0.0f, 10.0f);
	quad(tris, a, b, c, d);
	return tris;
}

/* @plan with "ladders" and "water" (each nullable) added */
static GVariant *
with_terrain(
	GVariant    *plan,
	const gchar *ladders,
	const gchar *water
){
	g_autoptr(GVariant) owned = g_variant_ref_sink(plan);
	GVariantDict dict;

	g_variant_dict_init(&dict, owned);
	if (ladders != NULL)
		g_variant_dict_insert_value(&dict, "ladders", g_variant_new_parsed(ladders));
	if (water != NULL)
		g_variant_dict_insert_value(&dict, "water", g_variant_new_parsed(water));
	return g_variant_dict_end(&dict);
}

#define LEDGE_LADDER "[{'foot': <(9.6, 0.0, 5.0)>, 'top': <(10.4, 4.0, 5.0)>}]"
#define POOL_WATER "[{'box': <(10.0, -4.0, 0.0, 14.0, -0.2, 10.0)>}]"

static void
test_ladders(void)
{
	g_autoptr(GArray) tris = NULL;
	GVariantBuilder foes;
	LfServerCombatStats stats;
	gdouble pos[3];
	gboolean reached;
	gboolean between;
	Realm realm;
	guint i;

	realm_setup(&realm, FALSE, FALSE);
	tris = ledge_room();
	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	add_foe(&foes, 10, "Rat", MOBILE_RAT, 15.0, 5.0, 200, 1);
	/* the rat stands on the ledge */
	{
		g_autoptr(GVariant) plan = NULL;
		g_autoptr(GVariant) moved = NULL;
		GVariantBuilder up;
		GVariantIter iter;
		GVariant *entry;

		plan = g_variant_ref_sink(with_terrain(plan_of(&foes, NULL, tris), LEDGE_LADDER, NULL));
		moved = g_variant_lookup_value(plan, "foes", G_VARIANT_TYPE("aa{sv}"));
		g_variant_builder_init(&up, G_VARIANT_TYPE("aa{sv}"));
		g_variant_iter_init(&iter, moved);
		while ((entry = g_variant_iter_next_value(&iter)) != NULL) {
			GVariantDict d;

			g_variant_dict_init(&d, entry);
			g_variant_dict_insert(&d, "y", "d", 4.0);
			g_variant_builder_add_value(&up, g_variant_dict_end(&d));
			g_variant_unref(entry);
		}
		{
			GVariantDict whole;

			g_variant_dict_init(&whole, plan);
			g_variant_dict_insert_value(&whole, "foes", g_variant_builder_end(&up));
			set_plan(&realm, ROOM, g_variant_dict_end(&whole));
		}
	}
	realm_start(&realm);

	/* --- the rat comes down the ladder to the player below --- */
	join(&realm, "bot-aldo", ROOM, 3.0, 5.0);
	g_assert_true(lrg_nav_level_is_baked(lf_server_world_get_room_level(world_of(&realm), ROOM)));
	g_assert_cmpuint(lrg_nav_level_get_ladder_count(lf_server_world_get_room_level(world_of(&realm), ROOM)),
	                 ==, 1);
	g_assert_true(lrg_nav_level_get_ladder_connected(lf_server_world_get_room_level(world_of(&realm), ROOM), 0));
	act(&realm, "bot-aldo", LF_WORLD_ACTION_TAUNT, entity(&realm, ROOM, 10), NULL);
	reached = FALSE;
	between = FALSE;
	for (i = 0; i < 400 && !reached; i++) {
		advance(&realm, 0.05);
		foe_state(&realm, ROOM, 10, NULL, pos);
		/* on the ladder: half way up, at its wall */
		if (pos[1] > 1.0 && pos[1] < 3.0 && pos[0] > 9.0 && pos[0] < 11.0)
			between = TRUE;
		reached = flat(pos, 3.0, 5.0) <= 2.0 && pos[1] < 0.5;
	}
	g_assert_true(between);
	g_assert_true(reached);
	lf_server_world_get_combat_stats(world_of(&realm), &stats);
	g_assert_cmpuint(stats.climbs, >, 0);

	/* --- a bot finds its way up: a path over the ladder --- */
	{
		g_autofree gfloat *path = NULL;
		const gdouble from[3] = { 3.0, 0.0, 5.0 };
		const gdouble to[3] = { 15.0, 4.0, 5.0 };
		gboolean has_level;
		guint n;

		path = lf_server_world_find_path(world_of(&realm), ROOM, from, to, &n, &has_level);
		g_assert_true(has_level);
		g_assert_nonnull(path);
		g_assert_cmpfloat(fabsf(path[(n - 1) * 3 + 1] - 4.0f), <, 0.3f);
		g_assert_cmpfloat(lf_server_world_leg_factor(world_of(&realm), ROOM, from, to), ==, 1.0);
	}
	realm_teardown(&realm);
}

static void
test_water(void)
{
	g_autoptr(GArray) tris = NULL;
	GVariantBuilder foes;
	LfServerCombatStats stats;
	gdouble pos[3];
	gboolean reached;
	gboolean swam;
	Realm realm;
	guint i;

	realm_setup(&realm, FALSE, FALSE);
	tris = pool_room();
	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	add_foe(&foes, 10, "Rat", MOBILE_RAT, 19.0, 5.0, 200, 1);
	set_plan(&realm, ROOM, with_terrain(plan_of(&foes, NULL, tris), NULL, POOL_WATER));
	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	add_foe(&foes, 10, "Rat", MOBILE_RAT, 19.0, 5.0, 200, 1);
	set_plan(&realm, FLAT, plan_of(&foes, NULL, tris));
	realm_start(&realm);

	/* --- the rat swims the flooded pit to the player --- */
	join(&realm, "bot-aldo", ROOM, 5.0, 5.0);
	act(&realm, "bot-aldo", LF_WORLD_ACTION_TAUNT, entity(&realm, ROOM, 10), NULL);
	reached = FALSE;
	swam = FALSE;
	for (i = 0; i < 400 && !reached; i++) {
		advance(&realm, 0.05);
		foe_state(&realm, ROOM, 10, NULL, pos);
		if (pos[0] > 10.5 && pos[0] < 13.5)
			swam = TRUE;
		reached = flat(pos, 5.0, 5.0) <= 2.0;
	}
	g_assert_true(swam);
	g_assert_true(reached);
	lf_server_world_get_combat_stats(world_of(&realm), &stats);
	g_assert_cmpuint(stats.swims, >, 0);

	/* --- the dry pit: the rat stays on its bank --- */
	join(&realm, "bot-brin", FLAT, 5.0, 5.0);
	act(&realm, "bot-brin", LF_WORLD_ACTION_TAUNT, entity(&realm, FLAT, 10), NULL);
	for (i = 0; i < 200; i++)
		advance(&realm, 0.05);
	foe_state(&realm, FLAT, 10, NULL, pos);
	g_assert_cmpfloat(pos[0], >=, 13.5);
	realm_teardown(&realm);
}

static void
test_terrain_check(void)
{
	static const gchar * const bad_ladders[] = {
		"[{'foot': <(1.0, 4.0, 1.0)>, 'top': <(1.0, 0.0, 1.0)>}]",       /* top below the foot */
		"[{'foot': <(1.0, 0.0, 1.0)>}]",                                  /* no top */
		"[{'foot': <(1.0, 0.0, 1.0)>, 'top': <(1.0, 'x', 1.0)>}]",
		"[{'foot': <(1e9, 0.0, 1.0)>, 'top': <(1.0, 4.0, 1.0)>}]",       /* far out */
		"<'ladder'>",
	};
	static const gchar * const bad_water[] = {
		"[{'box': <(1.0, 0.0, 1.0, 0.0, 2.0, 2.0)>}]",                    /* empty */
		"[{'box': <(1.0, 0.0, 1.0)>}]",
		"[{'surface': <2.0>}]",
	};
	g_autoptr(GArray) tris = NULL;
	GVariantBuilder foes;
	guint i;

	tris = ledge_room();
	for (i = 0; i < G_N_ELEMENTS(bad_ladders); i++) {
		g_autoptr(GVariant) plan = NULL;
		g_autoptr(GError) error = NULL;
		GVariantDict dict;

		g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
		g_variant_dict_init(&dict, NULL);
		g_variant_dict_insert_value(&dict, "foes", g_variant_builder_end(&foes));
		g_variant_dict_insert_value(&dict, "ladders", g_variant_new_parsed(bad_ladders[i]));
		plan = g_variant_ref_sink(g_variant_dict_end(&dict));
		g_assert_false(lf_server_world_check_plan(plan, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
	for (i = 0; i < G_N_ELEMENTS(bad_water); i++) {
		g_autoptr(GVariant) plan = NULL;
		g_autoptr(GError) error = NULL;
		GVariantDict dict;

		g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
		g_variant_dict_init(&dict, NULL);
		g_variant_dict_insert_value(&dict, "foes", g_variant_builder_end(&foes));
		g_variant_dict_insert_value(&dict, "water", g_variant_new_parsed(bad_water[i]));
		plan = g_variant_ref_sink(g_variant_dict_end(&dict));
		g_assert_false(lf_server_world_check_plan(plan, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	}
	/* the good ones pass */
	{
		g_autoptr(GVariant) plan = NULL;
		g_autoptr(GError) error = NULL;

		g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
		plan = g_variant_ref_sink(with_terrain(plan_of(&foes, NULL, tris), LEDGE_LADDER, POOL_WATER));
		g_assert_true(lf_server_world_check_plan(plan, &error));
		g_assert_no_error(error);
	}
}

/* G2: a plan's standing people and furniture are published and described */
static void
test_figures(void)
{
	g_autoptr(GVariant) room = NULL;
	g_autoptr(GVariant) npcs = NULL;
	g_autoptr(GVariant) props = NULL;
	g_autoptr(GVariant) plan = NULL;
	g_autoptr(GVariant) base = NULL;
	g_autoptr(GError) error = NULL;
	GVariantBuilder foes;
	GVariantDict dict;
	const gchar *name;
	guint32 id;
	guint32 flags;
	gdouble x;
	gdouble y;
	gdouble z;
	Realm realm;

	realm_setup(&realm, FALSE, FALSE);
	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	base = g_variant_ref_sink(plan_of(&foes, NULL, NULL));
	g_variant_dict_init(&dict, base);
	g_variant_dict_insert_value(&dict, "npcs", g_variant_new_parsed(
		"[{'id': <uint32 50>, 'name': <'Gerda'>, 'x': <3.0>, 'y': <0.0>, 'z': <4.0>, 'yaw': <90.0>, "
		"'look': <uint32 2>}]"));
	g_variant_dict_insert_value(&dict, "props", g_variant_new_parsed(
		"[{'id': <uint32 51>, 'name': <'Bed'>, 'model': <uint32 41000>, 'x': <5.0>, 'y': <0.0>, 'z': <1.0>}]"));
	plan = g_variant_ref_sink(g_variant_dict_end(&dict));
	g_assert_true(lf_server_world_check_plan(plan, &error));
	g_assert_no_error(error);
	set_plan(&realm, ROOM, plan);
	realm_start(&realm);
	join(&realm, "bot-aldo", ROOM, 1.0, 1.0);

	room = lf_server_world_describe_room(world_of(&realm), ROOM);
	npcs = g_variant_lookup_value(room, "npcs", G_VARIANT_TYPE("a(usuddd)"));
	props = g_variant_lookup_value(room, "props", G_VARIANT_TYPE("a(usuddd)"));
	g_assert_cmpuint(g_variant_n_children(npcs), ==, 1);
	g_assert_cmpuint(g_variant_n_children(props), ==, 1);
	g_variant_get_child(npcs, 0, "(u&suddd)", &id, &name, &flags, &x, &y, &z);
	g_assert_cmpuint(id, ==, 50);
	g_assert_cmpstr(name, ==, "Gerda");
	g_assert_cmpuint(flags, ==, 2);
	g_assert_cmpfloat(x, ==, 3.0);
	g_variant_get_child(props, 0, "(u&suddd)", &id, &name, &flags, &x, &y, &z);
	g_assert_cmpuint(id, ==, 51);
	g_assert_cmpuint(flags, ==, 41000);
	/* both are room objects with entities */
	g_assert_cmpuint(entity(&realm, ROOM, 50), !=, entity(&realm, ROOM, 51));
	realm_teardown(&realm);

	/* malformed: a prop without a model, a person's yaw not finite, an id taken */
	{
		static const gchar * const bad[] = {
			"{'props': <[{'id': <uint32 5>, 'x': <1.0>, 'y': <0.0>, 'z': <1.0>}]>}",
			"{'npcs': <[{'id': <uint32 5>, 'x': <1.0>, 'y': <0.0>, 'z': <1.0>, 'yaw': <inf>}]>}",
			"{'npcs': <[{'id': <uint32 5>, 'x': <1.0>, 'y': <0.0>, 'z': <1.0>}]>, "
			"'props': <[{'id': <uint32 5>, 'model': <uint32 1>, 'x': <1.0>, 'y': <0.0>, 'z': <1.0>}]>}",
		};
		guint i;

		for (i = 0; i < G_N_ELEMENTS(bad); i++) {
			g_autoptr(GVariant) p = NULL;
			g_autoptr(GError) e = NULL;

			p = g_variant_ref_sink(g_variant_new_parsed(bad[i]));
			g_assert_false(lf_server_world_check_plan(p, &e));
			g_assert_error(e, LF_ERROR, LF_ERROR_INVALID_DATA);
		}
	}
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
	g_test_add_func("/server-combat/path-round-wall", test_path_round_wall);
	g_test_add_func("/server-combat/doors", test_doors);
	g_test_add_func("/server-combat/flying", test_flying);
	g_test_add_func("/server-combat/shots", test_shots);
	g_test_add_func("/server-combat/ranged-foes", test_ranged_foes);
	g_test_add_func("/server-combat/spells", test_spells);
	g_test_add_func("/server-combat/silence", test_silence);
	g_test_add_func("/server-combat/pvp", test_pvp);
	g_test_add_func("/server-combat/party-spells", test_party_spells);
	g_test_add_func("/server-combat/memory", test_memory);
	g_test_add_func("/server-combat/bots-at-range", test_bots_at_range);
	g_test_add_func("/server-combat/friendly-spells", test_friendly_spells);
	g_test_add_func("/server-combat/foe-area", test_foe_area);
	g_test_add_func("/server-combat/skills", test_skills);
	g_test_add_func("/server-combat/server-hooks", test_server_hooks);
	g_test_add_func("/server-combat/tactics", test_tactics);
	g_test_add_func("/server-combat/landed-shot", test_landed_shot);
	g_test_add_func("/server-combat/ladders", test_ladders);
	g_test_add_func("/server-combat/water", test_water);
	g_test_add_func("/server-combat/terrain-check", test_terrain_check);
	g_test_add_func("/server-combat/figures", test_figures);
	return g_test_run();
}
