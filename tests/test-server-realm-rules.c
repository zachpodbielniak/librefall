/*
 * test-server-realm-rules.c - the realm's WoW style death, law, keys,
 *                             foe ranks, town watch and revenants (the
 *                             gaps unit G5)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: a realm on 127.0.0.1 (plaintext, loopback) in the same
 * process with a temporary store, rooms planned by an LfServerPlanSource
 * with hand-made walls, and players that are the realm's own seats
 * (lf_server_add_bot(): every world event and receipt heard through
 * LfServer::bot-message) acting through the world action API on the
 * world's simulated clock:
 *
 *   - classic: with death-spirit off a death stands up after
 *     respawn-seconds and the spirit's steps are refused;
 *   - stones by path: a rat kills a player beside a wall; the release
 *     puts the ghost at the entrance stone 8 m away by the walk mesh,
 *     not at the stone 2 m away straight through the wall; without the
 *     walk mesh the straight line wins;
 *   - exactly once: a step of an older death is refused; a repeated
 *     release or resurrection is answered again with the same answer and
 *     signs no second receipt; every receipt verifies;
 *   - the ghost: no respawn by the clock, foes ignore it, attacks and
 *     looting refused ("a ghost touches nothing"), doors allowed;
 *   - resurrection: far from every stone refused; at a stone with the
 *     sickness (the realm character's attributes lowered while it lasts,
 *     then well again) and the wear of a worn realm item; at the corpse
 *     (too far refused, near it risen there); by another player's offer
 *     (refused away from the body, accepted at the corpse, declined, and
 *     an offer that lapses);
 *   - healers: outside, with the server's (synthetic) map, the release
 *     chooses the healer nearest the corpse's map pixel; without a map
 *     the room's start;
 *   - the room's stones are told to its players, a checkpoint is lit by
 *     a living player 60 m from every stone, and a boss's stone added;
 *   - the corpse holds the room for the finder (lf_server_world_holds_corpse());
 *   - the realm's law (realm-law): a key opens its door; a pick seen by
 *     another player is (attempted) breaking and entering: the criminal
 *     told with a receipt, the witness told, the city watch sent for the
 *     criminal alone and standing down when it leaves; unseen or in a
 *     dungeon no crime;
 *   - foes: a finder delve's foes ranked (stronger, named), none outside a
 *     delve; a burning champion's aura; the town watch of an ordinary
 *     fight in a town's building (not in the wild), leaving when quiet; a
 *     revenant stood by the realm (bad records refused, its level bounded,
 *     its player's alone), gone when its player leaves, slain.
 */

#include <librefall.h>
#include <libregnum.h>

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>

#include "online/lf-server-world-private.h"
#include "fixtures/lf-test-maps.h"
#include "fixtures/lf-test-items.h"

#define ROOM "dungeon:101,200"
#define FLAT "dungeon:5,5"
#define BIG "dungeon:7,7"
#define OUTSIDE "exterior:7,7"

/* DFU MobileTypes: Rat */
#define MOBILE_RAT (0)

typedef struct {
	gchar              *dir;
	gchar              *store;
	LfServerConfig     *config;
	LfServer           *server;
	LfServerPlanSource *plans;
	LfItemTemplateTable *templates;
	GHashTable         *heard;     /* account -> GPtrArray of "kind:name:text:number" */
	GHashTable         *receipts;  /* account -> GPtrArray of GVariant receipts */
} Realm;

/* ------------------------------------------------------------------ */
/* Geometry (as tests/test-server-combat.c)                           */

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

/* a plan: a rat at (x, z) (damage 0: none), the geometry (NULL: none;
 * taken: the plan frees it), the start at (1, 0, 1) */
static GVariant *
plan_of(
	gdouble  rat_x,
	gdouble  rat_z,
	guint    damage,
	GArray  *tris
){
	GVariantBuilder foes;
	GVariantDict d;
	GVariantDict plan;

	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	if (damage > 0) {
		g_variant_dict_init(&d, NULL);
		g_variant_dict_insert(&d, "id", "u", 10u);
		g_variant_dict_insert(&d, "name", "s", "Rat");
		g_variant_dict_insert(&d, "mobile", "i", (gint32)MOBILE_RAT);
		g_variant_dict_insert(&d, "level", "u", 1u);
		g_variant_dict_insert(&d, "health", "u", 1u);
		g_variant_dict_insert(&d, "damage-min", "u", damage);
		g_variant_dict_insert(&d, "damage-max", "u", damage);
		g_variant_dict_insert(&d, "speed", "d", 3.0);
		g_variant_dict_insert(&d, "x", "d", rat_x);
		g_variant_dict_insert(&d, "y", "d", 0.0);
		g_variant_dict_insert(&d, "z", "d", rat_z);
		g_variant_builder_add_value(&foes, g_variant_dict_end(&d));
	}
	g_variant_dict_init(&plan, NULL);
	g_variant_dict_insert_value(&plan, "foes", g_variant_builder_end(&foes));
	if (tris != NULL) {
		g_variant_dict_insert_value(&plan, "geometry", geometry_of(tris));
		g_array_unref(tris);
	}
	g_variant_dict_insert_value(&plan, "spawn", g_variant_new("(ddd)", 1.0, 0.0, 1.0));
	return g_variant_dict_end(&plan);
}

/* ------------------------------------------------------------------ */
/* The realm                                                          */

static LfServerWorld *
world_of(Realm *realm)
{
	return lf_server_get_world(realm->server);
}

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
	if (opcode == LF_ONLINE_OPCODE_RECEIPT) {
		list = (GPtrArray *)g_hash_table_lookup(realm->receipts, account);
		if (list == NULL) {
			list = g_ptr_array_new_with_free_func((GDestroyNotify)g_variant_unref);
			g_hash_table_replace(realm->receipts, g_strdup(account), list);
		}
		g_ptr_array_add(list, g_variant_ref(payload));
		return;
	}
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
realm_setup(
	Realm    *realm,
	gboolean  spirit
){
	g_autoptr(GError) error = NULL;

	memset(realm, 0, sizeof(*realm));
	realm->dir = g_dir_make_tmp("lf-spirit-XXXXXX", &error);
	g_assert_no_error(error);
	realm->store = g_build_filename(realm->dir, "realm.db", NULL);
	realm->heard = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                     (GDestroyNotify)g_ptr_array_unref);
	realm->receipts = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                        (GDestroyNotify)g_ptr_array_unref);
	realm->config = lf_server_config_new();
	g_object_set(realm->config, "bind", "127.0.0.1", "port", 0u, "store", realm->store,
	             "allow-plaintext", TRUE, "max-speed", 1000.0, "attack-interval", 0.05,
	             "foe-attack-interval", 0.3, "foe-aggro-radius", 30.0, "respawn-seconds", 1u,
	             "foe-respawn-seconds", 0u, "mail-delay", 0u, "death-spirit", spirit,
	             "death-spirit-offer-seconds", 30u, NULL);
	realm->plans = lf_server_plan_source_new();
	realm->templates = lf_ti_template_table();
}

static void
realm_start(Realm *realm)
{
	g_autoptr(GError) error = NULL;

	realm->server = lf_server_new(realm->config, &error);
	g_assert_no_error(error);
	lf_server_world_set_room_source(world_of(realm), LF_SERVER_ROOM_SOURCE(realm->plans));
	lf_server_world_set_item_templates(world_of(realm), realm->templates);
	lf_server_world_set_seed(world_of(realm), 7);
	g_signal_connect(realm->server, "bot-message", G_CALLBACK(on_bot_message), realm);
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
	g_clear_pointer(&realm->heard, g_hash_table_unref);
	g_clear_pointer(&realm->receipts, g_hash_table_unref);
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
	const gchar *key,
	gdouble      x,
	gdouble      z
){
	g_assert_true(lf_server_place_bot(realm->server, account, key, x, 0.0, z, 0.0, NULL));
}

/* one world action of @account with @number */
static void
act(
	Realm         *realm,
	const gchar   *account,
	LfWorldAction  action,
	guint64        target,
	const gchar   *text,
	guint          number
){
	g_autoptr(GVariant) payload = NULL;

	payload = g_variant_ref_sink(g_variant_new("(ytsu)", (guint8)action, target,
	                                           text != NULL ? text : "", (guint32)number));
	g_assert_true(lf_server_world_handle(world_of(realm), account, LF_ONLINE_OPCODE_WORLD_ACTION,
	                                     payload));
}

static void
spirit(
	Realm       *realm,
	const gchar *account,
	const gchar *request,
	guint        serial
){
	act(realm, account, LF_WORLD_ACTION_SPIRIT, 0, request, serial);
}

static void
advance(
	Realm   *realm,
	gdouble  seconds
){
	lf_server_world_advance(world_of(realm), seconds);
}

static void
on_foe(
	const LfServerFoeView *foe,
	gpointer               user_data
){
	if (foe->alive)
		*(guint64 *)user_data = foe->entity;
}

/* the entity of the first living foe of the room, 0 for none */
static guint64
living_foe(
	Realm       *realm,
	const gchar *key
){
	guint64 entity;

	entity = 0;
	lf_server_world_foreach_foe(world_of(realm), key, on_foe, &entity);
	return entity;
}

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

/* the last event of @account starting with @prefix (or NULL) */
static const gchar *
last_with(
	Realm       *realm,
	const gchar *account,
	const gchar *prefix
){
	GPtrArray *list;
	guint i;

	list = (GPtrArray *)g_hash_table_lookup(realm->heard, account);
	for (i = list != NULL ? list->len : 0; i > 0; i--)
		if (g_str_has_prefix((const gchar *)g_ptr_array_index(list, i - 1), prefix))
			return (const gchar *)g_ptr_array_index(list, i - 1);
	return NULL;
}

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
assert_refused(
	Realm       *realm,
	const gchar *account,
	const gchar *why
){
	g_autofree gchar *expected = g_strdup_printf("refused::%s:0", why);

	g_assert_cmpstr(last_heard(realm, account), ==, expected);
}

/* the receipts of @account of @kind, each verified */
static guint
receipts_of(
	Realm       *realm,
	const gchar *account,
	const gchar *kind
){
	GPtrArray *list;
	guint n;
	guint i;

	list = (GPtrArray *)g_hash_table_lookup(realm->receipts, account);
	n = 0;
	for (i = 0; list != NULL && i < list->len; i++) {
		g_autoptr(GError) error = NULL;
		GVariant *receipt;
		const gchar *k;

		receipt = (GVariant *)g_ptr_array_index(list, i);
		g_variant_get_child(receipt, 0, "&s", &k);
		if (g_strcmp0(k, kind) != 0)
			continue;
		g_assert_true(lf_server_world_verify(world_of(realm), receipt, &error));
		g_assert_no_error(error);
		n++;
	}
	return n;
}

static gchar *
spirit_state(
	Realm       *realm,
	const gchar *account
){
	g_autoptr(GVariant) section = NULL;
	const gchar *state;

	section = lf_server_world_get_spirit(world_of(realm), account);
	g_assert_nonnull(section);
	g_assert_true(g_variant_lookup(section, "state", "&s", &state));
	return g_strdup(state);
}

static void
assert_state(
	Realm       *realm,
	const gchar *account,
	const gchar *state
){
	g_autofree gchar *now = spirit_state(realm, account);

	g_assert_cmpstr(now, ==, state);
}

static gboolean
is_dead(
	Realm       *realm,
	const gchar *account
){
	LfServerVitals vitals;

	g_assert_true(lf_server_world_get_vitals(world_of(realm), account, &vitals));
	return vitals.dead;
}

/* the rat of the room kills @account (standing at x, z); its death's serial */
static guint
die_to_rat(
	Realm       *realm,
	const gchar *account,
	gdouble      seconds
){
	gdouble waited;

	for (waited = 0.0; waited < seconds && !is_dead(realm, account); waited += 0.1)
		advance(realm, 0.1);
	g_assert_true(is_dead(realm, account));
	{
		g_autoptr(GVariant) section = NULL;
		guint32 serial;

		section = lf_server_world_get_spirit(world_of(realm), account);
		g_assert_true(g_variant_lookup(section, "serial", "u", &serial));
		return serial;
	}
}

static void
assert_at(
	Realm       *realm,
	const gchar *account,
	gdouble      x,
	gdouble      z
){
	gdouble at[3];

	g_assert_true(lf_server_get_player_position(realm->server, account, at));
	g_assert_cmpfloat_with_epsilon(at[0], x, 0.01);
	g_assert_cmpfloat_with_epsilon(at[2], z, 0.01);
}

/* ------------------------------------------------------------------ */
/* Tests                                                              */

/* death-spirit off: M17's timed respawn, the spirit refused */
static void
test_classic(void)
{
	Realm realm;

	realm_setup(&realm, FALSE);
	set_plan(&realm, ROOM, plan_of(2.0, 1.0, 500, NULL));
	realm_start(&realm);
	join(&realm, "bot-ana", ROOM, 1.5, 1.0);
	(void)die_to_rat(&realm, "bot-ana", 5.0);
	g_assert_cmpuint(heard(&realm, "bot-ana", "died:Rat::"), ==, 1);
	g_assert_cmpuint(heard(&realm, "bot-ana", "spirit:"), ==, 0);
	spirit(&realm, "bot-ana", "release", 1);
	assert_refused(&realm, "bot-ana", "death on this realm is not a ghost's");
	place(&realm, "bot-ana", OUTSIDE, 0.0, 0.0);
	advance(&realm, 1.5);
	g_assert_cmpuint(heard(&realm, "bot-ana", "respawned:"), ==, 1);
	g_assert_false(is_dead(&realm, "bot-ana"));
	realm_teardown(&realm);
}

/*
 * The whole death in a walled dungeon: stones by path, exactly once,
 * the ghost's rules, the healer's price at a stone, the corpse, offers.
 */
static void
test_dungeon(void)
{
	g_autoptr(GArray) stones = NULL;
	g_autoptr(GVariant) section = NULL;
	Realm realm;
	const gchar *text;
	gdouble boss[3] = { 11.0, 0.0, 1.0 };
	gint64 sick_until;
	guint serial;
	guint hits;
	guint i;

	realm_setup(&realm, TRUE);
	/* the rat waits by the wall, left of it; the start is the entrance stone at (1, 1) */
	set_plan(&realm, ROOM, plan_of(9.0, 1.5, 500, wall_room()));
	/* the room is small: a stone's reach of 3 m */
	g_object_set(realm.config, "death-spirit-healer-reach", 3.0, NULL);
	realm_start(&realm);
	join(&realm, "bot-ana", ROOM, 9.0, 1.0);
	join(&realm, "bot-bors", OUTSIDE, 0.0, 0.0);

	/* --- the room's stones: the entrance, and a boss's behind the wall --- */
	advance(&realm, 1.2);
	g_assert_true(lf_server_world_add_stone(world_of(&realm), ROOM, boss));
	stones = lf_server_world_get_stones(world_of(&realm), ROOM);
	g_assert_nonnull(stones);
	g_assert_cmpuint(stones->len, ==, 6);
	g_assert_cmpfloat(g_array_index(stones, gdouble, 0), ==, 1.0);
	g_assert_cmpuint(heard(&realm, "bot-ana", "spirit::stones;room=" ROOM ";at=1.00,0.00,1.00|11.00,"), >=, 1);
	g_assert_null(lf_server_world_get_stones(world_of(&realm), OUTSIDE));

	/* --- the rat kills: the corpse, the prompt, no respawn by the clock --- */
	serial = die_to_rat(&realm, "bot-ana", 10.0);
	g_assert_cmpuint(serial, ==, 1);
	g_assert_cmpuint(heard(&realm, "bot-ana", "died:Rat:spirit:"), ==, 1);
	g_assert_cmpuint(heard(&realm, "bot-ana", "spirit:Rat:died;serial=1;state=dead;killer=Rat;corpse-room="
	                                          ROOM ";corpse=9.000,0.000,1.000"), ==, 1);
	assert_state(&realm, "bot-ana", "dead");
	g_assert_true(lf_server_world_holds_corpse(world_of(&realm), ROOM, &text));
	g_assert_cmpstr(text, ==, "bot-ana");
	g_assert_false(lf_server_world_holds_corpse(world_of(&realm), FLAT, NULL));
	advance(&realm, 2.0);
	g_assert_cmpuint(heard(&realm, "bot-ana", "respawned:"), ==, 0);
	g_assert_true(is_dead(&realm, "bot-ana"));

	/* --- the dead: only the spirit's steps --- */
	act(&realm, "bot-ana", LF_WORLD_ACTION_REST, 0, NULL, 0);
	assert_refused(&realm, "bot-ana", "you are dead");
	spirit(&realm, "bot-ana", "corpse", serial);
	assert_refused(&realm, "bot-ana", "release your spirit first");
	spirit(&realm, "bot-ana", "release", serial + 1);
	assert_refused(&realm, "bot-ana", "that death is over");

	/* --- the release: the stone nearest by the walk mesh (8 m), not the
	 * boss's stone 2 m away through the wall (18 m round it) --- */
	spirit(&realm, "bot-ana", "release", serial);
	g_assert_cmpuint(heard(&realm, "bot-ana", "spirit:the entrance stone:released;serial=1;state=ghost"), ==, 1);
	text = last_with(&realm, "bot-ana", "spirit:the entrance stone:released");
	g_assert_nonnull(strstr(text, ";home-room=" ROOM ";home=1.000,0.000,1.000;home-kind=stone;"));
	assert_at(&realm, "bot-ana", 1.0, 1.0);
	assert_state(&realm, "bot-ana", "ghost");
	g_assert_cmpuint(receipts_of(&realm, "bot-ana", "spirit-release"), ==, 1);
	g_assert_cmpuint(receipts_of(&realm, "bot-ana", "death"), ==, 1);
	/* asked again: the same answer, no second choice or receipt */
	spirit(&realm, "bot-ana", "release", serial);
	g_assert_cmpuint(heard(&realm, "bot-ana", "spirit:the entrance stone:released;serial=1"), ==, 2);
	g_assert_cmpuint(receipts_of(&realm, "bot-ana", "spirit-release"), ==, 1);

	/* --- the ghost: foes ignore it, it touches nothing but doors --- */
	hits = heard(&realm, "bot-ana", "hit:");
	place(&realm, "bot-ana", ROOM, 8.5, 1.5);
	advance(&realm, 1.0);
	g_assert_cmpuint(heard(&realm, "bot-ana", "hit:"), ==, hits);
	g_assert_true(is_dead(&realm, "bot-ana"));
	act(&realm, "bot-ana", LF_WORLD_ACTION_ATTACK, 0, NULL, 0);
	assert_refused(&realm, "bot-ana", "a ghost touches nothing");
	act(&realm, "bot-ana", LF_WORLD_ACTION_OPEN, 0, NULL, 0);
	assert_refused(&realm, "bot-ana", "a ghost touches nothing");
	act(&realm, "bot-ana", LF_WORLD_ACTION_USE, 99, NULL, 0);
	assert_refused(&realm, "bot-ana", "no door there");

	/* --- the healer's price at a stone: far refused, at the boss's stone risen --- */
	place(&realm, "bot-ana", ROOM, 18.0, 6.0);
	spirit(&realm, "bot-ana", "healer", serial);
	assert_refused(&realm, "bot-ana", "you are not at a spirit healer");
	place(&realm, "bot-ana", ROOM, 12.0, 1.0);
	spirit(&realm, "bot-ana", "healer", serial);
	text = last_with(&realm, "bot-ana", "spirit:healer:risen;serial=1;state=alive;how=healer;health=50;"
	                                    "durability=10;sickness=300;attributes=10");
	g_assert_nonnull(text);
	g_assert_false(is_dead(&realm, "bot-ana"));
	assert_state(&realm, "bot-ana", "alive");
	g_assert_cmpuint(receipts_of(&realm, "bot-ana", "spirit-resurrect"), ==, 1);
	section = lf_server_world_get_spirit(world_of(&realm), "bot-ana");
	g_assert_true(g_variant_lookup(section, "sick-until", "x", &sick_until));
	g_assert_cmpint(sick_until, >, 0);
	/* asked again (a lost answer): the same answer, nothing more */
	spirit(&realm, "bot-ana", "healer", serial);
	spirit(&realm, "bot-ana", "release", serial);
	g_assert_cmpuint(heard(&realm, "bot-ana", "spirit::risen;serial=1;state=alive;how=healer"), ==, 2);
	g_assert_cmpuint(receipts_of(&realm, "bot-ana", "spirit-resurrect"), ==, 1);
	spirit(&realm, "bot-ana", "corpse", serial);
	g_assert_cmpuint(heard(&realm, "bot-ana", "spirit::risen;serial=1"), ==, 3);

	/* --- the second death: the corpse --- */
	place(&realm, "bot-ana", ROOM, 9.0, 1.0);
	serial = die_to_rat(&realm, "bot-ana", 10.0);
	g_assert_cmpuint(serial, ==, 2);
	spirit(&realm, "bot-ana", "healer", 1);
	assert_refused(&realm, "bot-ana", "that death is over");
	spirit(&realm, "bot-ana", "release", serial);
	assert_at(&realm, "bot-ana", 1.0, 1.0);
	place(&realm, "bot-ana", ROOM, 1.0, 9.0);
	/* a ghost far from its corpse (more than 30 m by the realm's measure is
	 * not reachable in this room: the corpse radius is lowered) */
	g_object_set(realm.config, "death-spirit-corpse-radius", 5.0, NULL);
	spirit(&realm, "bot-ana", "corpse", serial);
	assert_refused(&realm, "bot-ana", "your corpse is too far away");
	g_object_set(realm.config, "death-spirit-corpse-radius", 30.0, NULL);
	spirit(&realm, "bot-ana", "corpse", serial);
	g_assert_nonnull(last_with(&realm, "bot-ana", "spirit:corpse:risen;serial=2;state=alive;how=corpse;health=50;"
	                                              "durability=0;sickness=0;attributes=0"));
	assert_at(&realm, "bot-ana", 9.0, 1.0);
	g_assert_cmpuint(receipts_of(&realm, "bot-ana", "spirit-resurrect"), ==, 2);

	/* --- the third death: another player's offer --- */
	serial = die_to_rat(&realm, "bot-ana", 10.0);
	g_assert_cmpuint(serial, ==, 3);
	/* from another room: nobody to raise */
	act(&realm, "bot-bors", LF_WORLD_ACTION_SPIRIT, 0, "offer", 0);
	assert_refused(&realm, "bot-bors", "nobody dead to raise there");
	/* the rat falls to the living first (it would kill the risen again) */
	g_assert_true(lf_server_world_shape_guest(world_of(&realm), "bot-bors", "Knight", 20, 60000, 0, NULL));
	place(&realm, "bot-bors", ROOM, 8.5, 1.0);
	for (i = 0; i < 400 && living_foe(&realm, ROOM) != 0; i++) {
		act(&realm, "bot-bors", LF_WORLD_ACTION_ATTACK, living_foe(&realm, ROOM), NULL, 0);
		advance(&realm, 0.1);
	}
	g_assert_cmpuint(living_foe(&realm, ROOM), ==, 0);
	act(&realm, "bot-bors", LF_WORLD_ACTION_SPIRIT, 0, "offer", 0);
	g_assert_nonnull(last_with(&realm, "bot-bors", "spirit:ana:offered:30"));
	g_assert_nonnull(last_with(&realm, "bot-ana", "spirit:bors:offer;serial=3;state=dead"));
	/* declined: gone for both; offered again and accepted: at the corpse */
	spirit(&realm, "bot-ana", "decline", serial);
	g_assert_nonnull(last_with(&realm, "bot-bors", "spirit:ana:declined:0"));
	spirit(&realm, "bot-ana", "accept", serial);
	assert_refused(&realm, "bot-ana", "nobody offers to resurrect you");
	act(&realm, "bot-bors", LF_WORLD_ACTION_SPIRIT, 0, "offer", 0);
	spirit(&realm, "bot-ana", "accept", serial);
	g_assert_nonnull(last_with(&realm, "bot-ana", "spirit:offer:risen;serial=3;state=alive;how=offer;"));
	g_assert_false(is_dead(&realm, "bot-ana"));
	g_assert_cmpuint(receipts_of(&realm, "bot-ana", "spirit-resurrect"), ==, 3);
	g_assert_false(lf_server_world_holds_corpse(world_of(&realm), ROOM, NULL));

	/* --- the sickness ends: well again --- */
	advance(&realm, 301.0);
	g_assert_cmpuint(heard(&realm, "bot-ana", "spirit::well;state=alive"), ==, 1);
	g_clear_pointer(&section, g_variant_unref);
	section = lf_server_world_get_spirit(world_of(&realm), "bot-ana");
	g_assert_true(g_variant_lookup(section, "sick-until", "x", &sick_until));
	g_assert_cmpint(sick_until, ==, 0);
	realm_teardown(&realm);
}

/* without the walk mesh the straight line decides; an offer lapses; a
 * living player lights a checkpoint 60 m from every stone */
static void
test_flat(void)
{
	g_autoptr(GArray) stones = NULL;
	Realm realm;
	const gchar *text;
	gdouble boss[3] = { 11.0, 0.0, 1.0 };
	guint serial;

	realm_setup(&realm, TRUE);
	set_plan(&realm, FLAT, plan_of(9.0, 1.5, 500, NULL));
	set_plan(&realm, BIG, plan_of(900.0, 900.0, 1, NULL));
	realm_start(&realm);
	join(&realm, "bot-ana", FLAT, 9.0, 1.0);
	join(&realm, "bot-bors", BIG, 1.0, 1.0);
	join(&realm, "bot-cara", OUTSIDE, 1.0, 1.0);
	g_assert_true(lf_server_world_shape_guest(world_of(&realm), "bot-cara", "Knight", 20, 60000, 0, NULL));
	advance(&realm, 1.2);
	g_assert_true(lf_server_world_add_stone(world_of(&realm), FLAT, boss));

	serial = die_to_rat(&realm, "bot-ana", 10.0);
	spirit(&realm, "bot-ana", "release", serial);
	text = last_with(&realm, "bot-ana", "spirit:a resurrection stone:released");
	g_assert_nonnull(text);
	g_assert_nonnull(strstr(text, ";home=11.000,0.000,1.000;home-kind=stone;"));
	assert_at(&realm, "bot-ana", 11.0, 1.0);

	/* an offer that runs out */
	g_object_set(realm.config, "death-spirit-offer-seconds", 2u, NULL);
	place(&realm, "bot-cara", FLAT, 9.5, 1.0);
	act(&realm, "bot-cara", LF_WORLD_ACTION_SPIRIT, 0, "offer", 0);
	g_assert_nonnull(last_with(&realm, "bot-cara", "spirit:ana:offered:2"));
	advance(&realm, 3.0);
	g_assert_nonnull(last_with(&realm, "bot-ana", "spirit::declined;serial=1;state=ghost"));
	spirit(&realm, "bot-ana", "accept", serial);
	assert_refused(&realm, "bot-ana", "nobody offers to resurrect you");

	/* a living player walking 60 m from every stone lights one */
	place(&realm, "bot-bors", BIG, 70.0, 1.0);
	advance(&realm, 1.5);
	stones = lf_server_world_get_stones(world_of(&realm), BIG);
	g_assert_nonnull(stones);
	g_assert_cmpuint(stones->len, ==, 6);
	g_assert_cmpfloat_with_epsilon(g_array_index(stones, gdouble, 3), 70.0, 0.01);
	g_assert_cmpuint(heard(&realm, "bot-bors", "spirit::stones;room=" BIG ";at=1.00,0.00,1.00|70.00,"), >=, 1);
	realm_teardown(&realm);
}

/* outside: the healer of the server's map nearest the corpse's pixel;
 * without a map the room's start */
static void
test_healers(void)
{
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(GPtrArray) healers = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *expected = NULL;
	const LfSpiritHealer *healer;
	Realm realm;
	const gchar *text;
	guint serial;

	realm_setup(&realm, TRUE);
	set_plan(&realm, OUTSIDE, plan_of(3.0, 3.0, 500, NULL));
	realm_start(&realm);

	/* --- no map: the room's start --- */
	join(&realm, "bot-ana", OUTSIDE, 3.0, 2.5);
	serial = die_to_rat(&realm, "bot-ana", 10.0);
	spirit(&realm, "bot-ana", "release", serial);
	text = last_with(&realm, "bot-ana", "spirit:the place of the dead:released");
	g_assert_nonnull(text);
	g_assert_nonnull(strstr(text, ";home-room=" OUTSIDE ";home=1.000,0.000,1.000;home-kind=place;"));
	assert_at(&realm, "bot-ana", 1.0, 1.0);
	/* at the room's start: the healer's price */
	spirit(&realm, "bot-ana", "healer", serial);
	g_assert_nonnull(last_with(&realm, "bot-ana", "spirit:healer:risen;serial=1;"));

	/* --- with the map: the nearest healer by map pixels --- */
	maps = lf_tm_open_fixture();
	lf_server_world_set_maps(world_of(&realm), maps);
	healers = lf_spirit_healers_collect(maps, &error);
	g_assert_no_error(error);
	healer = lf_spirit_healer_choose(healers, NULL, 7, 7, NULL, NULL);
	g_assert_nonnull(healer);
	place(&realm, "bot-ana", OUTSIDE, 3.0, 2.5);
	serial = die_to_rat(&realm, "bot-ana", 10.0);
	g_assert_cmpuint(serial, ==, 2);
	spirit(&realm, "bot-ana", "release", serial);
	expected = g_strdup_printf("spirit:%s:released;serial=2;state=ghost", healer->name);
	text = last_with(&realm, "bot-ana", expected);
	g_assert_nonnull(text);
	g_clear_pointer(&expected, g_free);
	expected = g_strdup_printf(";home-room=exterior:%d,%d;", healer->map_x, healer->map_y);
	g_assert_nonnull(strstr(text, expected));
	g_assert_nonnull(strstr(text, ";home-kind=healer;"));
	/* the ghost runs there itself: until it stands in the healer's pixel it is refused */
	spirit(&realm, "bot-ana", "healer", serial);
	assert_refused(&realm, "bot-ana", "you are not at a spirit healer");
	g_clear_pointer(&expected, g_free);
	expected = g_strdup_printf("exterior:%d,%d", healer->map_x, healer->map_y);
	place(&realm, "bot-ana", expected, 0.0, 0.0);
	spirit(&realm, "bot-ana", "healer", serial);
	g_assert_nonnull(last_with(&realm, "bot-ana", "spirit:healer:risen;serial=2;"));
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* The realm's law and keys                                           */

#define HOUSE "interior:101,200:0,0:5"

static void
on_guard(
	const LfServerFoeView *foe,
	gpointer               user_data
){
	if (foe->alive && g_strcmp0(foe->name, "City Watch") == 0)
		g_ptr_array_add((GPtrArray *)user_data, g_strdup(foe->target != NULL ? foe->target : ""));
}

/* the targets of the living guards of the city watch in @key */
static GPtrArray *
guards_of(
	Realm       *realm,
	const gchar *key
){
	GPtrArray *out;

	out = g_ptr_array_new_with_free_func(g_free);
	lf_server_world_foreach_foe(world_of(realm), key, on_guard, out);
	return out;
}

static GVariant *
house_plan(void)
{
	GVariantDict plan;

	g_variant_dict_init(&plan, NULL);
	g_variant_dict_insert_value(&plan, "doors", g_variant_new_parsed(
		"[{'id': <uint32 20>, 'x': <2.0>, 'y': <0.0>, 'z': <0.0>, 'open': <false>, 'locked': <true>, "
		"'lock': <uint32 1>}, "
		"{'id': <uint32 21>, 'x': <0.0>, 'y': <0.0>, 'z': <2.0>, 'open': <false>, 'locked': <true>, "
		"'lock': <uint32 40>, 'key': <'Brass Key'>}]"));
	g_variant_dict_insert_value(&plan, "spawn", g_variant_new("(ddd)", 6.0, 0.0, 6.0));
	return g_variant_dict_end(&plan);
}

/* @account picks the door @door until the realm says yes or no once more */
static void
pick_once(
	Realm       *realm,
	const gchar *account,
	guint64      door
){
	act(realm, account, LF_WORLD_ACTION_PICK, door, NULL, 0);
}

static void
test_law(void)
{
	g_autoptr(GPtrArray) guards = NULL;
	g_autoptr(GError) error = NULL;
	guint8 skills[LF_WORLD_SKILLS];
	g_autofree gchar *seen = NULL;
	g_autofree gchar *told = NULL;
	Realm realm;
	guint64 door;
	guint64 keyed;
	guint i;

	realm_setup(&realm, FALSE);
	g_object_set(realm.config, "realm-law", TRUE, "realm-law-guards", 2u, NULL);
	set_plan(&realm, HOUSE, house_plan());
	set_plan(&realm, ROOM, house_plan());
	realm_start(&realm);
	join(&realm, "bot-thief", HOUSE, 1.5, 0.0);
	join(&realm, "bot-wit", HOUSE, 0.0, 4.0);
	memset(skills, 100, sizeof(skills));
	g_assert_true(lf_server_world_set_skills(world_of(&realm), "bot-thief", skills));
	g_assert_true(lf_server_world_shape_guest(world_of(&realm), "bot-thief", "Thief", 10, 60000, 0, NULL));
	advance(&realm, 0.2);
	door = lf_server_world_get_door_entity(world_of(&realm), HOUSE, 20);
	keyed = lf_server_world_get_door_entity(world_of(&realm), HOUSE, 21);
	g_assert_cmpuint(door, !=, 0);
	g_assert_cmpuint(keyed, !=, 0);

	/* --- a key: refused without it, opened with it (no crime) --- */
	place(&realm, "bot-thief", HOUSE, 0.5, 2.0);
	act(&realm, "bot-thief", LF_WORLD_ACTION_USE, keyed, NULL, 0);
	assert_refused(&realm, "bot-thief", "the door is locked");
	g_assert_true(lf_server_world_grant_reward(world_of(&realm), "bot-thief", 0,
	              g_variant_new_parsed("[('Brass Key', byte 0, uint32 1, @ay [])]"), "a test"));
	act(&realm, "bot-thief", LF_WORLD_ACTION_USE, keyed, NULL, 0);
	g_assert_cmpuint(heard(&realm, "bot-thief", "door:Brass Key:unlocked:1"), ==, 1);
	g_assert_cmpuint(heard(&realm, "bot-thief", "crime:"), ==, 0);

	/* --- a pick seen by another player: the crime, the watch --- */
	place(&realm, "bot-thief", HOUSE, 1.5, 0.0);
	for (i = 0; i < 20 && heard(&realm, "bot-thief", "crime:") == 0; i++)
		pick_once(&realm, "bot-thief", door);
	g_assert_cmpuint(heard(&realm, "bot-thief", "crime:"), ==, 1);
	seen = g_strdup(last_with(&realm, "bot-thief", "crime:"));
	g_assert_true(g_str_has_prefix(seen, "crime:breaking-and-entering:" HOUSE ":1") ||
	              g_str_has_prefix(seen, "crime:attempted-breaking-and-entering:" HOUSE ":1"));
	told = g_strdup(last_with(&realm, "bot-wit", "crime:"));
	g_assert_nonnull(told);
	g_assert_nonnull(strstr(told, ":thief:0"));
	g_assert_cmpuint(receipts_of(&realm, "bot-thief", "crime"), ==, 1);
	advance(&realm, 0.3);
	guards = guards_of(&realm, HOUSE);
	g_assert_cmpuint(guards->len, ==, 2);
	g_assert_cmpstr((const gchar *)g_ptr_array_index(guards, 0), ==, "bot-thief");
	/* the watch fights the criminal, never the witness */
	advance(&realm, 6.0);
	g_assert_cmpuint(heard(&realm, "bot-wit", "hit:City Watch"), ==, 0);
	g_assert_cmpuint(heard(&realm, "bot-thief", "hit:City Watch"), >, 0);

	/* --- the criminal leaves: the watch stands down --- */
	place(&realm, "bot-thief", OUTSIDE, 0.0, 0.0);
	advance(&realm, 0.3);
	g_clear_pointer(&guards, g_ptr_array_unref);
	guards = guards_of(&realm, HOUSE);
	g_assert_cmpuint(guards->len, ==, 0);

	/* --- nobody sees: no crime; a dungeon knows no law --- */
	place(&realm, "bot-wit", OUTSIDE, 0.0, 0.0);
	act(&realm, "bot-thief", LF_WORLD_ACTION_BASH, 0, NULL, 0);
	place(&realm, "bot-thief", HOUSE, 1.5, 0.0);
	for (i = 0; i < 10; i++)
		act(&realm, "bot-thief", LF_WORLD_ACTION_BASH, door, NULL, 0);
	g_assert_cmpuint(heard(&realm, "bot-thief", "crime:"), ==, 1);
	place(&realm, "bot-wit", ROOM, 0.0, 4.0);
	place(&realm, "bot-thief", ROOM, 1.5, 0.0);
	advance(&realm, 0.2);
	for (i = 0; i < 10; i++)
		act(&realm, "bot-thief", LF_WORLD_ACTION_PICK, lf_server_world_get_door_entity(world_of(&realm), ROOM, 20),
		    NULL, 0);
	g_assert_cmpuint(heard(&realm, "bot-thief", "crime:"), ==, 1);
	(void)error;
	realm_teardown(&realm);
}

/* ------------------------------------------------------------------ */
/* Ranks, the fire aura, the town watch, revenants                    */

typedef struct {
	guint plain;
	guint ranked;
	guint plain_health;
	guint ranked_health;
} RankCount;

static void
count_rank(
	const LfServerFoeView *foe,
	gpointer               user_data
){
	RankCount *count;

	count = (RankCount *)user_data;
	if (foe->rank == 0) {
		count->plain++;
		count->plain_health = MAX(count->plain_health, foe->max_health);
	} else {
		count->ranked++;
		count->ranked_health = MAX(count->ranked_health, foe->max_health);
		g_assert_cmpuint(foe->rank, <=, (guint)LF_FOE_RANK_CHAMPION);
		g_assert_cmpstr(foe->name, !=, "Rat");
	}
}

/* forty rats, far from the players */
static GVariant *
rats_plan(void)
{
	GVariantBuilder foes;
	GVariantDict plan;
	guint i;

	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < 40; i++) {
		GVariantDict d;

		g_variant_dict_init(&d, NULL);
		g_variant_dict_insert(&d, "id", "u", (guint32)(100 + i));
		g_variant_dict_insert(&d, "name", "s", "Rat");
		g_variant_dict_insert(&d, "mobile", "i", (gint32)MOBILE_RAT);
		g_variant_dict_insert(&d, "level", "u", 6u);
		g_variant_dict_insert(&d, "health", "u", 20u);
		g_variant_dict_insert(&d, "damage-min", "u", 1u);
		g_variant_dict_insert(&d, "damage-max", "u", 2u);
		g_variant_dict_insert(&d, "x", "d", 500.0 + (gdouble)i);
		g_variant_dict_insert(&d, "y", "d", 0.0);
		g_variant_dict_insert(&d, "z", "d", 500.0);
		g_variant_builder_add_value(&foes, g_variant_dict_end(&d));
	}
	g_variant_dict_init(&plan, NULL);
	g_variant_dict_insert_value(&plan, "foes", g_variant_builder_end(&foes));
	g_variant_dict_insert_value(&plan, "spawn", g_variant_new("(ddd)", 1.0, 0.0, 1.0));
	return g_variant_dict_end(&plan);
}

/* a finder delve's foes ranked by the realm; a champion's fire aura burns */
static void
test_ranks(void)
{
	g_autofree gchar *tag = NULL;
	g_autofree gchar *delve = NULL;
	GVariantBuilder foes;
	GVariantDict plan;
	GVariantDict d;
	RankCount count;
	Realm realm;

	realm_setup(&realm, FALSE);
	tag = lf_finder_delve_tag(1, LF_DELVE_MAX_TIER, 1, 7, 1);
	delve = g_strdup_printf("dungeon:101,200:%s", tag);
	set_plan(&realm, delve, rats_plan());
	set_plan(&realm, ROOM, rats_plan());
	/* a burning champion beside the start of FLAT */
	g_variant_builder_init(&foes, G_VARIANT_TYPE("aa{sv}"));
	g_variant_dict_init(&d, NULL);
	g_variant_dict_insert(&d, "id", "u", 10u);
	g_variant_dict_insert(&d, "name", "s", "Blaze");
	g_variant_dict_insert(&d, "mobile", "i", (gint32)MOBILE_RAT);
	g_variant_dict_insert(&d, "level", "u", 6u);
	g_variant_dict_insert(&d, "health", "u", 200u);
	g_variant_dict_insert(&d, "damage-min", "u", 1u);
	g_variant_dict_insert(&d, "damage-max", "u", 1u);
	g_variant_dict_insert(&d, "speed", "d", 0.0);
	g_variant_dict_insert(&d, "x", "d", 2.0);
	g_variant_dict_insert(&d, "y", "d", 0.0);
	g_variant_dict_insert(&d, "z", "d", 1.0);
	g_variant_dict_insert(&d, "rank", "u", (guint32)LF_FOE_RANK_CHAMPION);
	g_variant_dict_insert(&d, "affixes", "u", (guint32)(1u << LF_FOE_AFFIX_FIRE_AURA));
	g_variant_builder_add_value(&foes, g_variant_dict_end(&d));
	g_variant_dict_init(&plan, NULL);
	g_variant_dict_insert_value(&plan, "foes", g_variant_builder_end(&foes));
	g_variant_dict_insert_value(&plan, "spawn", g_variant_new("(ddd)", 1.0, 0.0, 1.0));
	set_plan(&realm, FLAT, g_variant_dict_end(&plan));
	realm_start(&realm);

	/* --- the delve's foes: some elites or champions, stronger, named --- */
	join(&realm, "bot-ana", delve, 1.0, 1.0);
	join(&realm, "bot-bors", ROOM, 1.0, 1.0);
	advance(&realm, 0.2);
	memset(&count, 0, sizeof(count));
	g_assert_true(lf_server_world_foreach_foe(world_of(&realm), delve, count_rank, &count));
	g_assert_cmpuint(count.plain + count.ranked, ==, 40);
	g_assert_cmpuint(count.ranked, >, 0);
	g_assert_cmpuint(count.ranked_health, >=, 3 * count.plain_health);
	/* the same plan outside a delve: no ranks */
	memset(&count, 0, sizeof(count));
	g_assert_true(lf_server_world_foreach_foe(world_of(&realm), ROOM, count_rank, &count));
	g_assert_cmpuint(count.ranked, ==, 0);

	/* --- the fire aura: a burn a second within 3 m --- */
	g_assert_true(lf_server_world_shape_guest(world_of(&realm), "bot-bors", "Knight", 10, 60000, 0, NULL));
	place(&realm, "bot-bors", FLAT, 1.0, 1.0);
	advance(&realm, 2.5);
	g_assert_cmpuint(heard(&realm, "bot-bors", "hit:Blaze:aura:"), >=, 2);
	realm_teardown(&realm);
}

/* the town watch of an ordinary fight in a town's building */
static void
test_town_watch(void)
{
	g_autoptr(LfMapsFile) maps = NULL;
	LfServerFoeView view;
	Realm realm;
	const gchar *town;
	const gchar *wild;

	town = "interior:100,200:0,0:1";
	wild = "interior:7,7:0,0:1";
	realm_setup(&realm, FALSE);
	g_object_set(realm.config, "town-watch", 2u, NULL);
	set_plan(&realm, town, plan_of(4.0, 1.0, 1, NULL));
	set_plan(&realm, wild, plan_of(4.0, 1.0, 1, NULL));
	realm_start(&realm);
	maps = lf_tm_open_fixture();
	lf_server_world_set_maps(world_of(&realm), maps);
	join(&realm, "bot-ana", town, 1.0, 1.0);
	join(&realm, "bot-bors", wild, 1.0, 1.0);
	g_assert_true(lf_server_world_shape_guest(world_of(&realm), "bot-ana", "Knight", 10, 60000, 0, NULL));
	g_assert_true(lf_server_world_shape_guest(world_of(&realm), "bot-bors", "Knight", 10, 60000, 0, NULL));
	advance(&realm, 1.0);
	/* the town's watch came (two allies, the city watch), the wild's did not */
	g_assert_true(lf_server_world_find_foe(world_of(&realm), town, 0x7fe00000u, &view));
	g_assert_cmpstr(view.name, ==, "Town Watch");
	g_assert_true(lf_server_world_find_foe(world_of(&realm), town, 0x7fe00001u, &view));
	g_assert_false(lf_server_world_find_foe(world_of(&realm), town, 0x7fe00002u, &view));
	g_assert_false(lf_server_world_find_foe(world_of(&realm), wild, 0x7fe00000u, &view));
	g_assert_cmpuint(heard(&realm, "bot-ana", "scheduled:the town watch comes"), ==, 1);
	/* it fights the rat down, then, quiet for half a minute, leaves */
	advance(&realm, 20.0);
	g_assert_true(lf_server_world_find_foe(world_of(&realm), town, 10, &view));
	g_assert_false(view.alive);
	advance(&realm, 32.0);
	g_assert_false(lf_server_world_find_foe(world_of(&realm), town, 0x7fe00000u, &view));
	realm_teardown(&realm);
}

/* a player's revenant stood by the realm, checked, slain or gone */
static void
test_revenant(void)
{
	LfServerFoeView view;
	Realm realm;
	guint i;

	realm_setup(&realm, FALSE);
	set_plan(&realm, ROOM, plan_of(900.0, 900.0, 1, NULL));
	realm_start(&realm);
	join(&realm, "bot-ana", ROOM, 1.0, 1.0);
	join(&realm, "bot-bors", ROOM, 2.0, 1.0);
	g_assert_true(lf_server_world_shape_guest(world_of(&realm), "bot-ana", "Knight", 5, 60000, 0, NULL));
	g_assert_true(lf_server_world_shape_guest(world_of(&realm), "bot-bors", "Knight", 5, 60000, 0, NULL));
	advance(&realm, 0.2);

	/* --- refused: junk, the city watch, an unknown mobile --- */
	act(&realm, "bot-ana", LF_WORLD_ACTION_REVENANT, 0, "7|Grim|x|5|0|0|1", 0);
	assert_refused(&realm, "bot-ana", "that is no revenant");
	act(&realm, "bot-ana", LF_WORLD_ACTION_REVENANT, 0, "7|Grim|146|5|0|0|1", 0);
	assert_refused(&realm, "bot-ana", "that is no revenant");
	act(&realm, "bot-ana", LF_WORLD_ACTION_REVENANT, 0, "7|Grim|9999|5|0|0|1", 0);
	assert_refused(&realm, "bot-ana", "that is no revenant");
	act(&realm, "bot-ana", LF_WORLD_ACTION_REVENANT, 0, "7|Grim|0|5|3|0|1", 0);
	assert_refused(&realm, "bot-ana", "that is no revenant");

	/* --- stood: named, ranked, its level bounded, its player's alone --- */
	act(&realm, "bot-ana", LF_WORLD_ACTION_REVENANT, 0, "7|Grim the Gnawer|0|90|2|4|2", 0);
	g_assert_cmpuint(heard(&realm, "bot-ana", "revenant:Grim the Gnawer:stands:7"), ==, 1);
	g_assert_true(lf_server_world_find_foe(world_of(&realm), ROOM, 0x7fd00000u, &view));
	g_assert_cmpuint(view.level, ==, 5 + 2 * 2);
	g_assert_cmpuint(view.rank, ==, (guint)LF_FOE_RANK_CHAMPION);
	act(&realm, "bot-ana", LF_WORLD_ACTION_REVENANT, 0, "8|Other|0|5|0|0|1", 0);
	assert_refused(&realm, "bot-ana", "your revenant stands already");
	advance(&realm, 3.0);
	/* its blows are its player's (its fire aura burns whoever stands near) */
	g_assert_cmpuint(heard(&realm, "bot-bors", "hit:Grim the Gnawer::"), ==, 0);
	g_assert_cmpuint(heard(&realm, "bot-ana", "hit:Grim the Gnawer"), >, 0);

	/* --- its player leaves: gone; stood again and slain: slain --- */
	place(&realm, "bot-ana", OUTSIDE, 0.0, 0.0);
	advance(&realm, 0.2);
	g_assert_cmpuint(heard(&realm, "bot-ana", "revenant:Grim the Gnawer:gone:7"), ==, 1);
	g_assert_false(lf_server_world_find_foe(world_of(&realm), ROOM, 0x7fd00000u, &view));
	place(&realm, "bot-ana", ROOM, 1.0, 1.0);
	advance(&realm, 0.2);
	act(&realm, "bot-ana", LF_WORLD_ACTION_REVENANT, 0, "7|Grim the Gnawer|0|1|0|0|1", 0);
	g_assert_true(lf_server_world_find_foe(world_of(&realm), ROOM, 0x7fd00000u, &view));
	for (i = 0; i < 600 && heard(&realm, "bot-ana", "revenant:Grim the Gnawer:slain:7") == 0; i++) {
		act(&realm, "bot-bors", LF_WORLD_ACTION_ATTACK, view.entity, NULL, 0);
		place(&realm, "bot-bors", ROOM, view.pos[0] + 0.5, view.pos[2]);
		advance(&realm, 0.1);
		(void)lf_server_world_find_foe(world_of(&realm), ROOM, 0x7fd00000u, &view);
	}
	g_assert_cmpuint(heard(&realm, "bot-ana", "revenant:Grim the Gnawer:slain:7"), ==, 1);
	realm_teardown(&realm);
}

/* a room whose simulation slept while the server kept the room open wakes
 * when a player (a bot placed by the server) comes back into it */
static void
test_room_wake(void)
{
	Realm realm;

	realm_setup(&realm, FALSE);
	set_plan(&realm, BIG, plan_of(900.0, 900.0, 1, NULL));
	realm_start(&realm);
	join(&realm, "bot-bors", BIG, 1.0, 1.0);
	advance(&realm, 0.3);
	g_assert_true(lf_server_world_is_room_run(world_of(&realm), BIG));
	place(&realm, "bot-bors", OUTSIDE, 0.0, 0.0);
	advance(&realm, 3.0);
	g_assert_false(lf_server_world_is_room_run(world_of(&realm), BIG));
	/* the server's room was not swept (no iteration): room-opened is not emitted again */
	g_assert_nonnull(lf_server_get_room(realm.server, BIG));
	place(&realm, "bot-bors", BIG, 1.0, 1.0);
	advance(&realm, 0.2);
	g_assert_true(lf_server_world_is_room_run(world_of(&realm), BIG));
	realm_teardown(&realm);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
	g_test_add_func("/server-spirit/classic", test_classic);
	g_test_add_func("/server-spirit/dungeon", test_dungeon);
	g_test_add_func("/server-spirit/flat", test_flat);
	g_test_add_func("/server-spirit/healers", test_healers);
	g_test_add_func("/server-law/doors", test_law);
	g_test_add_func("/server-foes/ranks", test_ranks);
	g_test_add_func("/server-foes/town-watch", test_town_watch);
	g_test_add_func("/server-foes/revenant", test_revenant);
	g_test_add_func("/server-rooms/wake", test_room_wake);
	return g_test_run();
}
