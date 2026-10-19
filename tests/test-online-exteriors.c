/*
 * test-online-exteriors.c - server-run exteriors, the fixed pixel frame,
 *                           interest across pixel borders, walk checks
 *                           and realm bodies (the gaps pass G1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: a TLS realm on 127.0.0.1 in the same process with a temporary
 * SQLite store, rooms planned by an LfServerPlanSource, one or two guest
 * clients:
 *
 *   - the fixed frame: room frame offsets, the overworld frame, the
 *     replication zone;
 *   - exterior plans: "exterior" and "heights" checked field by field;
 *   - interest across a pixel border: players of two neighbouring pixels
 *     see each other, in their own room's frame; a far pixel sees nobody;
 *   - walking into the neighbouring pixel keeps the body where it was
 *     (a far arrival is refused, a near one taken);
 *   - a realm-run exterior: its players are told (room), an encounter
 *     stands on the plan's ground for its player, the clock's spawn
 *     minutes roll encounters, a slain beast's body is skinned once and
 *     only when named, in reach and of a skinnable mobile;
 *   - steps: through a wall of a dungeon with a walk mesh refused, along
 *     the floor taken; outside, sinking below the ground refused.
 */

#include <librefall.h>
#include <libregnum.h>

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>

#include "online/lf-server-world-private.h"

#define HERE  "exterior:5,5"
#define EAST  "exterior:6,5"
#define FAR   "exterior:9,9"
#define CRYPT "dungeon:5,5"
#define GATED "exterior:5,6"

/* the built-in catalog's giant rat */
#define RAT (0)

typedef struct {
	gchar              *dir;
	gchar              *cert;
	gchar              *key;
	gchar              *store;
	LfServerConfig     *config;
	LfServer           *server;
	LfServerPlanSource *plans;
	GPtrArray          *clients;
	GPtrArray          *events;   /* gchar*: "kind:name:number" */
	guint               encounters;
} Realm;

typedef gboolean (*Condition) (gpointer data);

static void
realm_iterate(Realm *realm)
{
	guint i;

	g_main_context_iteration(NULL, FALSE);
	for (i = 0; i < realm->clients->len; i++)
		lf_online_client_iterate((LfOnlineClient *)g_ptr_array_index(realm->clients, i));
	if (realm->server != NULL)
		lf_server_iterate(realm->server);
}

static gboolean
run_until(
	Realm     *realm,
	Condition  condition,
	gpointer   data,
	gdouble    seconds
){
	gint64 deadline;

	deadline = g_get_monotonic_time() + (gint64)(seconds * G_USEC_PER_SEC);
	while (!condition(data)) {
		if (g_get_monotonic_time() > deadline)
			return FALSE;
		realm_iterate(realm);
		g_usleep(1000);
	}
	return TRUE;
}

static void
run_for(
	Realm   *realm,
	gdouble  seconds
){
	gint64 deadline;

	deadline = g_get_monotonic_time() + (gint64)(seconds * G_USEC_PER_SEC);
	while (g_get_monotonic_time() < deadline) {
		realm_iterate(realm);
		g_usleep(1000);
	}
}

static gboolean
settled(gpointer data)
{
	LfOnlineState state;

	state = lf_online_client_get_state(LF_ONLINE_CLIENT(data));
	return state == LF_ONLINE_STATE_ONLINE || state == LF_ONLINE_STATE_REFUSED ||
	       state == LF_ONLINE_STATE_FAILED || state == LF_ONLINE_STATE_OFFLINE;
}

static void
on_event(
	LfOnlineWorld *world,
	gint           kind,
	guint64        entity,
	const gchar   *name,
	const gchar   *text,
	gint           number,
	gpointer       user_data
){
	(void)world;
	(void)entity;
	g_ptr_array_add((GPtrArray *)user_data,
	                g_strdup_printf("%s:%s:%d:%s", lf_enum_to_nick(LF_TYPE_WORLD_EVENT_KIND, kind), name, number,
	                                text));
}

static void
on_encounter(
	LfServerWorld *world,
	const gchar   *room,
	guint          id,
	gint           mobile,
	const gchar   *account,
	gpointer       user_data
){
	(void)world;
	(void)room;
	(void)id;
	(void)mobile;
	(void)account;
	((Realm *)user_data)->encounters++;
}

/* a flat exterior plan (ground at @height) of @key, with a town area round (100 .. 300, -300 .. -100) */
static GVariant *
exterior_plan(gdouble height)
{
	GVariantBuilder heights;
	GVariantDict exterior;
	GVariantDict plan;
	guint i;

	g_variant_builder_init(&heights, G_VARIANT_TYPE("ad"));
	for (i = 0; i < 9; i++)
		g_variant_builder_add(&heights, "d", height);
	g_variant_dict_init(&exterior, NULL);
	g_variant_dict_insert(&exterior, "climate", "i", (gint32)LF_CLIMATE_DEFAULT);
	g_variant_dict_insert(&exterior, "location", "(dddd)", 100.0, -300.0, 300.0, -100.0);
	g_variant_dict_init(&plan, NULL);
	g_variant_dict_insert_value(&plan, "exterior", g_variant_dict_end(&exterior));
	g_variant_dict_insert_value(&plan, "heights", g_variant_builder_end(&heights));
	g_variant_dict_insert_value(&plan, "spawn", g_variant_new("(ddd)", 400.0, height, -400.0));
	return g_variant_dict_end(&plan);
}

/*
 * a flat exterior with a walk grid: a town wall along X = 200 .. 202 from
 * the pixel's south edge to Z = -600, its gate at Z = -300 .. -306, and
 * a foe west of the wall that fights whoever comes near
 */
static GVariant *
gated_plan(void)
{
	g_autoptr(GVariant) base = NULL;
	GVariantDict plan;
	GVariantDict walk;
	guint8 *cells;
	gpointer copy;
	guint size;
	guint i;
	guint j;

	base = g_variant_ref_sink(exterior_plan(0.0));
	g_variant_dict_init(&plan, base);
	size = (guint)ceil((gdouble)LF_TERRAIN_SIZE / 2.0);
	cells = g_new0(guint8, (gsize)size * size);
	for (j = 0; j < 300; j++) {
		/* rows 150 .. 152 (Z -300 .. -306) are the gate */
		if (j >= 150 && j <= 152)
			continue;
		cells[(gsize)j * size + 100] = 1;
	}
	/* a pond south of the gate, east of the wall */
	for (j = 160; j < 170; j++)
		for (i = 110; i < 120; i++)
			cells[(gsize)j * size + i] = 2;
	copy = cells;
	g_variant_dict_init(&walk, NULL);
	g_variant_dict_insert(&walk, "cell", "d", 2.0);
	g_variant_dict_insert(&walk, "size", "u", (guint32)size);
	g_variant_dict_insert_value(&walk, "cells", g_variant_new_from_data(G_VARIANT_TYPE_BYTESTRING, copy,
	                                                                     (gsize)size * size, TRUE, g_free, copy));
	g_variant_dict_insert_value(&plan, "walk", g_variant_dict_end(&walk));
	g_variant_dict_insert_value(&plan, "foes", g_variant_new_parsed(
		"[{'id': <uint32 9>, 'name': <'Wolf'>, 'mobile': <int32 -1>, 'level': <uint32 1>, "
		"'health': <uint32 500>, 'damage-min': <uint32 1>, 'damage-max': <uint32 1>, 'speed': <6.0>, "
		"'x': <150.0>, 'y': <0.0>, 'z': <-100.0>}]"));
	return g_variant_dict_end(&plan);
}

/* --- geometry of a dungeon plan --- */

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

/* a 20 x 10 room with a wall at x = 10 (z 0 .. 8; a gap from 8 to 10) and a far, sleepy foe */
static GVariant *
crypt_plan(void)
{
	static const gfloat floor_a[3] = { 0.0f, 0.0f, 0.0f };
	static const gfloat floor_b[3] = { 20.0f, 0.0f, 0.0f };
	static const gfloat floor_c[3] = { 20.0f, 0.0f, 10.0f };
	static const gfloat floor_d[3] = { 0.0f, 0.0f, 10.0f };
	g_autoptr(GArray) tris = NULL;
	GByteArray *bytes;
	gpointer copy;
	GVariantDict plan;
	guint i;

	tris = g_array_new(FALSE, FALSE, sizeof(gfloat));
	quad(tris, floor_a, floor_b, floor_c, floor_d);
	box(tris, 9.8f, 0.0f, -0.5f, 10.2f, 3.0f, 8.0f);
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
	g_byte_array_unref(bytes);
	g_variant_dict_init(&plan, NULL);
	g_variant_dict_insert_value(&plan, "foes", g_variant_new_parsed(
		"[{'id': <uint32 7>, 'name': <'Sleeper'>, 'mobile': <int32 -1>, 'level': <uint32 1>, "
		"'health': <uint32 50>, 'damage-min': <uint32 1>, 'damage-max': <uint32 1>, "
		"'x': <19.0>, 'y': <0.0>, 'z': <9.5>}]"));
	g_variant_dict_insert_value(&plan, "geometry",
	                            g_variant_new_from_data(G_VARIANT_TYPE_BYTESTRING, copy, tris->len * 4, TRUE,
	                                                    g_free, copy));
	g_variant_dict_insert_value(&plan, "spawn", g_variant_new("(ddd)", 2.0, 0.0, 2.0));
	/* where its door lets players in */
	g_variant_dict_insert_value(&plan, "entrances", g_variant_new_parsed("[(2.0, 1.7, 2.0), (18.0, 1.7, 9.0)]"));
	return g_variant_dict_end(&plan);
}

/* --- the realm --- */

static gboolean
realm_setup(Realm *realm)
{
	g_autoptr(GError) error = NULL;

	memset(realm, 0, sizeof(*realm));
	realm->dir = g_dir_make_tmp("lf-exteriors-XXXXXX", &error);
	g_assert_no_error(error);
	realm->clients = g_ptr_array_new_with_free_func(g_object_unref);
	realm->events = g_ptr_array_new_with_free_func(g_free);
	realm->cert = g_build_filename(realm->dir, "cert.pem", NULL);
	realm->key = g_build_filename(realm->dir, "key.pem", NULL);
	if (!lf_online_tls_generate_self_signed("localhost", 2, realm->cert, realm->key, &error)) {
		g_assert_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED);
		g_test_skip("built without GnuTLS: no test certificate");
		return FALSE;
	}
	realm->store = g_build_filename(realm->dir, "realm.db", NULL);
	realm->config = lf_server_config_new();
	/* foes strike every minute and stay home: nothing in these tests is about their blows */
	g_object_set(realm->config, "bind", "127.0.0.1", "port", 0u, "store", realm->store,
	             "tls-certificate", realm->cert, "tls-key", realm->key, "realm-name", "Exterior Realm",
	             "auth-burst", 100u, "auth-rate", 100.0, "max-speed", 10.0, "attack-interval", 0.05,
	             "foe-attack-interval", 60.0, "foe-aggro-radius", 0.0, "respawn-seconds", 1u,
	             "foe-respawn-seconds", 0u, "raids-enabled", FALSE, NULL);
	realm->server = lf_server_new(realm->config, &error);
	g_assert_no_error(error);
	lf_server_world_set_seed(lf_server_get_world(realm->server), 7);
	realm->plans = lf_server_plan_source_new();
	g_assert_true(lf_server_plan_source_set_plan(realm->plans, HERE, exterior_plan(0.0), &error));
	g_assert_true(lf_server_plan_source_set_plan(realm->plans, CRYPT, crypt_plan(), &error));
	g_assert_true(lf_server_plan_source_set_plan(realm->plans, GATED, gated_plan(), &error));
	g_assert_no_error(error);
	lf_server_world_set_room_source(lf_server_get_world(realm->server), LF_SERVER_ROOM_SOURCE(realm->plans));
	g_signal_connect(lf_server_get_world(realm->server), "encounter", G_CALLBACK(on_encounter), realm);
	g_assert_true(lf_server_start(realm->server, &error));
	g_assert_no_error(error);
	return TRUE;
}

static void
realm_teardown(Realm *realm)
{
	guint i;

	for (i = 0; i < realm->clients->len; i++)
		lf_online_client_disconnect((LfOnlineClient *)g_ptr_array_index(realm->clients, i));
	g_ptr_array_unref(realm->clients);
	if (realm->server != NULL) {
		lf_server_stop(realm->server);
		g_object_unref(realm->server);
	}
	while (g_main_context_pending(NULL))
		g_main_context_iteration(NULL, FALSE);
	g_clear_object(&realm->plans);
	g_clear_object(&realm->config);
	g_ptr_array_unref(realm->events);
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
	g_free(realm->cert);
	g_free(realm->key);
	g_free(realm->store);
}

static LfOnlineClient *
realm_join(
	Realm       *realm,
	const gchar *display
){
	g_autoptr(GError) error = NULL;
	LfOnlineClient *client;
	guint8 skills[LF_WORLD_SKILLS];

	client = lf_online_client_new();
	g_assert_true(lf_online_client_set_trust_file(client, realm->cert, &error));
	g_assert_no_error(error);
	g_ptr_array_add(realm->clients, client);
	g_signal_connect(lf_online_world_get_for_client(client), "event", G_CALLBACK(on_event), realm->events);
	g_assert_true(lf_online_client_connect(client, "localhost", lf_server_get_port(realm->server),
	                                       LF_ONLINE_MODE_GUEST, "", "", display, NULL));
	g_assert_true(run_until(realm, settled, client, 30.0));
	g_assert_cmpint(lf_online_client_get_state(client), ==, LF_ONLINE_STATE_ONLINE);
	/* a master's blows: a rat falls in a few */
	memset(skills, 100, sizeof(skills));
	lf_server_world_equip_guest(lf_server_get_world(realm->server), lf_online_client_get_account(client), -1, 0,
	                            skills);
	return client;
}

static void
enter(
	Realm          *realm,
	LfOnlineClient *client,
	const gchar    *room,
	gdouble         x,
	gdouble         y,
	gdouble         z
){
	g_assert_true(lf_online_client_enter(client, room, x, y, z, 0.0));
	run_for(realm, 0.3);
}

static gboolean
server_position(
	Realm          *realm,
	LfOnlineClient *client,
	gdouble        *out
){
	return lf_server_get_player_position(realm->server, lf_online_client_get_account(client), out);
}

/* the first replicated entity of @kind @client sees (0: none), its position */
static guint64
seen(
	LfOnlineClient     *client,
	LfOnlineEntityKind  wanted,
	gdouble            *position
){
	g_autoptr(GArray) ids = NULL;
	guint i;

	ids = lf_online_client_list_entities(client);
	for (i = 0; i < ids->len; i++) {
		LfOnlineEntityKind kind;
		guint64 id;

		id = g_array_index(ids, guint64, i);
		if (lf_online_client_get_entity(client, id, &kind, NULL, position, NULL, NULL) && kind == wanted)
			return id;
	}
	return 0;
}

typedef struct {
	LfOnlineClient     *client;
	LfOnlineEntityKind  kind;
} Seeing;

static gboolean
sees(gpointer data)
{
	Seeing *s;
	gdouble at[3];

	s = (Seeing *)data;
	return seen(s->client, s->kind, at) != 0;
}

static guint
count_events(
	Realm       *realm,
	const gchar *prefix
){
	guint n;
	guint i;

	n = 0;
	for (i = 0; i < realm->events->len; i++)
		if (g_str_has_prefix((const gchar *)g_ptr_array_index(realm->events, i), prefix))
			n++;
	return n;
}

typedef struct {
	Realm       *realm;
	const gchar *prefix;
} Hearing;

static gboolean
heard(gpointer data)
{
	Hearing *h;

	h = (Hearing *)data;
	return count_events(h->realm, h->prefix) > 0;
}

/* ------------------------------------------------------------------ */

static void
test_frames(void)
{
	gdouble offset[3];
	gdouble here[3] = { 10.0, 2.0, -20.0 };
	gdouble out[3];

	/* neighbouring pixels are a whole pixel apart, the same room 0 */
	g_assert_true(lf_online_room_frame_offset(HERE, EAST, offset));
	g_assert_cmpfloat_with_epsilon(offset[0], -(gdouble)LF_TERRAIN_SIZE, 1e-6);
	g_assert_cmpfloat_with_epsilon(offset[1], 0.0, 1e-9);
	g_assert_cmpfloat_with_epsilon(offset[2], 0.0, 1e-9);
	g_assert_true(lf_online_room_frame_offset(HERE, "exterior:5,6", offset));
	g_assert_cmpfloat_with_epsilon(offset[2], -(gdouble)LF_TERRAIN_SIZE, 1e-6);
	g_assert_true(lf_online_room_frame_offset(CRYPT, CRYPT, offset));
	g_assert_cmpfloat_with_epsilon(offset[0], 0.0, 1e-9);
	/* a dungeon and an exterior share no frame; bad keys neither */
	g_assert_false(lf_online_room_frame_offset(HERE, CRYPT, offset));
	g_assert_false(lf_online_room_frame_offset("nowhere", HERE, offset));
	g_assert_false(lf_online_room_frame_offset(NULL, HERE, offset));

	/* the overworld frame is pixel (0, 0)'s */
	g_assert_true(lf_online_room_to_overworld(HERE, here, out));
	g_assert_cmpfloat_with_epsilon(out[0], 10.0 + 5.0 * LF_TERRAIN_SIZE, 1e-3);
	g_assert_cmpfloat_with_epsilon(out[1], 2.0, 1e-9);
	g_assert_cmpfloat_with_epsilon(out[2], -20.0 + 5.0 * LF_TERRAIN_SIZE, 1e-3);
	g_assert_false(lf_online_room_to_overworld(CRYPT, here, out));
	g_assert_cmpfloat_with_epsilon(out[0], 10.0, 1e-9);

	g_assert_cmpstr(lf_online_room_replication_zone(HERE), ==, LF_ONLINE_OVERWORLD_ZONE);
	g_assert_cmpstr(lf_online_room_replication_zone(EAST), ==, LF_ONLINE_OVERWORLD_ZONE);
	g_assert_cmpstr(lf_online_room_replication_zone(CRYPT), ==, CRYPT);
}

static void
test_plan_check(void)
{
	g_autoptr(GVariant) good = NULL;
	g_autoptr(GError) error = NULL;
	static const gchar *const bad[] = {
		"{'exterior': <'woods'>}",
		"{'exterior': <{'climate': <'woods'>}>}",
		"{'exterior': <{'location': <(10.0, 0.0, 5.0, 1.0)>}>}",
		"{'exterior': <{'location': <(0.0, 0.0)>}>}",
		"{'heights': <[1.0, 2.0, 3.0]>}",
		"{'heights': <[1.0]>}",
		"{'heights': <['high']>}",
		"{'heights': <[1.0, 2.0, 3.0, inf]>}",
		"{'walk': <{'cell': <2.0>, 'size': <uint32 2>}>}",
		"{'walk': <{'cell': <2.0>, 'size': <uint32 2>, 'cells': <@ay [0, 0, 0]>}>}",
		"{'walk': <{'cell': <2.0>, 'size': <uint32 2>, 'cells': <@ay [0, 0, 0, 7]>}>}",
	};
	guint i;

	good = g_variant_ref_sink(exterior_plan(3.0));
	g_assert_true(lf_server_world_check_plan(good, &error));
	g_assert_no_error(error);
	for (i = 0; i < G_N_ELEMENTS(bad); i++) {
		g_autoptr(GVariant) plan = NULL;

		plan = g_variant_ref_sink(g_variant_new_parsed(bad[i]));
		g_assert_false(lf_server_world_check_plan(plan, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
		g_clear_error(&error);
	}
}

/* players of two neighbouring pixels see each other in their own frames; a far one sees nobody */
static void
test_interest(void)
{
	Realm realm;
	LfOnlineClient *a;
	LfOnlineClient *b;
	LfOnlineClient *c;
	Seeing seeing;
	gdouble at[3];

	if (!realm_setup(&realm))
		return;
	a = realm_join(&realm, "Aldric");
	b = realm_join(&realm, "Brienne");
	c = realm_join(&realm, "Cador");
	enter(&realm, a, HERE, 810.0, 4.0, -400.0);
	enter(&realm, b, EAST, 5.0, 6.0, -398.0);
	enter(&realm, c, FAR, 5.0, 0.0, -398.0);

	seeing.client = a;
	seeing.kind = LF_ONLINE_ENTITY_PLAYER;
	g_assert_true(run_until(&realm, sees, &seeing, 5.0));
	g_assert_cmpuint(seen(a, LF_ONLINE_ENTITY_PLAYER, at), !=, 0);
	/* Brienne in Aldric's frame: one pixel east */
	g_assert_cmpfloat_with_epsilon(at[0], 5.0 + LF_TERRAIN_SIZE, 0.01);
	g_assert_cmpfloat_with_epsilon(at[1], 6.0, 0.01);
	g_assert_cmpfloat_with_epsilon(at[2], -398.0, 0.01);
	seeing.client = b;
	g_assert_true(run_until(&realm, sees, &seeing, 5.0));
	seen(b, LF_ONLINE_ENTITY_PLAYER, at);
	g_assert_cmpfloat_with_epsilon(at[0], 810.0 - LF_TERRAIN_SIZE, 0.01);
	g_assert_cmpfloat_with_epsilon(at[2], -400.0, 0.01);
	/* nobody near the far pixel */
	run_for(&realm, 0.3);
	g_assert_cmpuint(seen(c, LF_ONLINE_ENTITY_PLAYER, at), ==, 0);
	realm_teardown(&realm);
}

/* walking into the next pixel keeps the body where it stood */
static void
test_arrival(void)
{
	Realm realm;
	LfOnlineClient *a;
	gdouble at[3];

	if (!realm_setup(&realm))
		return;
	a = realm_join(&realm, "Aldric");
	enter(&realm, a, HERE, 818.0, 0.0, -400.0);
	g_assert_true(server_position(&realm, a, at));
	g_assert_cmpfloat_with_epsilon(at[0], 818.0, 1e-6);
	/* a step over the border: the arrival is where the body is */
	enter(&realm, a, EAST, 0.5, 0.0, -400.0);
	g_assert_true(server_position(&realm, a, at));
	g_assert_cmpfloat_with_epsilon(at[0], 0.5, 1e-6);
	/* back with a jump across the pixel: the body stays at the border (and
	 * walks at its speed from there, as the client still wants to go) */
	enter(&realm, a, HERE, 100.0, 0.0, -100.0);
	g_assert_true(server_position(&realm, a, at));
	g_assert_cmpfloat(at[0], >, 0.5 + LF_TERRAIN_SIZE - 10.0);
	g_assert_cmpfloat(at[2], <, -390.0);
	/* from deep inside a pixel nobody walks over the border: a spell's
	 * teleport into the neighbour is the client's arrival */
	enter(&realm, a, HERE, 400.0, 0.0, -400.0);
	enter(&realm, a, EAST, 300.0, 0.0, -300.0);
	g_assert_true(server_position(&realm, a, at));
	g_assert_cmpfloat_with_epsilon(at[0], 300.0, 1e-6);
	/* a far pixel is a new space (fast travel's arrival is the client's) */
	enter(&realm, a, FAR, 300.0, 0.0, -300.0);
	g_assert_true(server_position(&realm, a, at));
	g_assert_cmpfloat_with_epsilon(at[0], 300.0, 1e-6);
	realm_teardown(&realm);
}

typedef struct {
	Realm   *realm;
	guint64  foe;
	LfOnlineClient *client;
} Slaying;

static gboolean
slain(gpointer data)
{
	Slaying *s;
	gdouble at[3];
	static gint64 last;
	gint64 now;

	s = (Slaying *)data;
	if (seen(s->client, LF_ONLINE_ENTITY_LOOT, at) != 0)
		return TRUE;
	now = g_get_monotonic_time();
	if (now - last >= 60 * 1000) {
		last = now;
		lf_online_world_request(lf_online_world_get_for_client(s->client), LF_WORLD_ACTION_ATTACK, s->foe, NULL,
		                        0);
	}
	return FALSE;
}

/* the realm runs the exterior: told, encounters on the ground, rolls on the clock, bodies skinned once */
static void
test_encounters(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(GArray) rats = NULL;
	g_autoptr(GArray) bears = NULL;
	Realm realm;
	LfOnlineClient *a;
	LfServerWorld *world;
	Hearing hearing;
	Seeing seeing;
	Slaying slaying;
	const gchar *message;
	const gchar *account;
	gdouble at[3];
	gdouble feet[3];
	gdouble ground;
	guint64 seconds;
	guint64 body;
	gint mobile;
	guint i;

	if (!realm_setup(&realm))
		return;
	world = lf_server_get_world(realm.server);
	a = realm_join(&realm, "Aldric");
	account = lf_online_client_get_account(a);
	enter(&realm, a, HERE, 400.0, 0.0, -400.0);

	/* the player is told the realm runs the room, and its client keeps it */
	hearing.realm = &realm;
	hearing.prefix = "room:" HERE ":1";
	g_assert_true(run_until(&realm, heard, &hearing, 5.0));
	g_assert_cmpstr(lf_online_world_get_run_exterior(lf_online_world_get_for_client(a)), ==, HERE);
	g_assert_true(lf_server_world_is_room_run(world, HERE));
	g_assert_true(lf_server_world_get_ground(world, HERE, 400.0, -400.0, &ground));
	g_assert_cmpfloat_with_epsilon(ground, 0.0, 1e-9);
	g_assert_false(lf_server_world_get_ground(world, FAR, 400.0, -400.0, &ground));

	/* an encounter stands 10 .. 20 away on the ground, comes for its player, and is seen */
	g_assert_true(lf_server_world_spawn_encounter(world, account, RAT, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(realm.encounters, ==, 1);
	seeing.client = a;
	seeing.kind = LF_ONLINE_ENTITY_FOE;
	g_assert_true(run_until(&realm, sees, &seeing, 5.0));
	slaying.foe = seen(a, LF_ONLINE_ENTITY_FOE, at);
	g_assert_cmpfloat(hypot(at[0] - 400.0, at[2] + 400.0), >=, LF_ENCOUNTERS_MIN_DISTANCE_OUTSIDE - 0.5);
	g_assert_cmpfloat(hypot(at[0] - 400.0, at[2] + 400.0), <=, 2.0 * LF_ENCOUNTERS_MIN_DISTANCE_OUTSIDE + 4.0);
	g_assert_cmpfloat_with_epsilon(at[1], 0.0, 0.01);
	/* no encounter where the realm runs no exterior */
	g_assert_false(lf_server_world_spawn_encounter(world, "nobody", RAT, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_clear_error(&error);

	/* walk to it and slay it: its body lies there */
	lf_online_client_update_position(a, at[0] - 1.0, at[1], at[2], 0.0);
	run_for(&realm, 2.5);
	slaying.realm = &realm;
	slaying.client = a;
	if (!run_until(&realm, slain, &slaying, 20.0)) {
		for (i = 0; i < realm.events->len; i++)
			g_printerr("%s\n", (const gchar *)g_ptr_array_index(realm.events, i));
		g_assert_not_reached();
	}
	body = seen(a, LF_ONLINE_ENTITY_LOOT, feet);
	g_assert_cmpuint(body, ==, slaying.foe);

	/* skinning: named, of a skinnable mobile, in reach, once */
	rats = g_array_new(FALSE, FALSE, sizeof(gint));
	mobile = RAT;
	g_array_append_val(rats, mobile);
	bears = g_array_new(FALSE, FALSE, sizeof(gint));
	mobile = 4;
	g_array_append_val(bears, mobile);
	g_assert_false(lf_server_world_claim_body(world, account, 0, rats, 4.5, &message));
	g_assert_nonnull(strstr(message, "Which body"));
	g_assert_false(lf_server_world_claim_body(world, account, body + 999, rats, 4.5, &message));
	g_assert_false(lf_server_world_claim_body(world, account, body, bears, 4.5, &message));
	g_assert_nonnull(strstr(message, "nothing to skin"));
	g_assert_false(lf_server_world_claim_body(world, account, body, rats, 0.0001, &message));
	g_assert_nonnull(strstr(message, "reach"));
	g_assert_true(lf_server_world_claim_body(world, account, body, rats, 30.0, &message));
	g_assert_false(lf_server_world_claim_body(world, account, body, rats, 30.0, &message));
	g_assert_nonnull(strstr(message, "already"));

	/* the spawn minutes the realm clock passes roll encounters (at night, in the wilds) */
	realm.encounters = 0;
	seconds = lf_server_world_get_world_seconds(world);
	seconds -= seconds % 86400u;
	for (i = 0; i < 400 && realm.encounters == 0; i++) {
		/* an hour at a time, always at night: 19:00 to 05:00 */
		seconds += 86400u;
		lf_server_world_set_world_seconds(world, seconds + 19u * 3600u);
		run_for(&realm, 0.06);
		lf_server_world_set_world_seconds(world, seconds + 20u * 3600u);
		run_for(&realm, 0.06);
	}
	g_assert_cmpuint(realm.encounters, >, 0);

	/* a room the realm does not run: the beasts are the game's own */
	enter(&realm, a, FAR, 5.0, 0.0, -5.0);
	g_assert_true(lf_server_world_claim_body(world, account, 0, rats, 4.5, &message));
	realm_teardown(&realm);
}

/* steps through walls and under the ground are refused where the realm runs the room */
static void
test_steps(void)
{
	Realm realm;
	LfOnlineClient *a;
	LfServerWorld *world;
	gdouble from[3] = { 8.0, 0.0, 4.0 };
	gdouble through[3] = { 12.0, 0.0, 4.0 };
	gdouble along[3] = { 8.0, 0.0, 6.0 };
	gdouble high[3] = { 400.0, 3.0, -400.0 };
	gdouble sink[3] = { 400.0, -9.0, -400.0 };
	gdouble dip[3] = { 400.0, -2.0, -400.0 };
	gdouble deep[3] = { 400.0, -9.0, -400.0 };
	gdouble deeper[3] = { 400.0, -9.5, -400.0 };
	gdouble at[3];

	if (!realm_setup(&realm))
		return;
	world = lf_server_get_world(realm.server);
	a = realm_join(&realm, "Aldric");

	/* a room the realm does not run passes anything */
	g_assert_true(lf_server_world_check_step(world, FAR, from, through));

	/* the crypt's walk mesh: no step through its wall, steps along the floor */
	enter(&realm, a, CRYPT, 8.0, 0.0, 4.0);
	g_assert_true(lf_server_world_is_room_run(world, CRYPT));
	g_assert_false(lf_server_world_check_step(world, CRYPT, from, through));
	g_assert_true(lf_server_world_check_step(world, CRYPT, from, along));
	/* the client's step into the wall leaves the body where it stood */
	lf_online_client_update_position(a, 10.0, 0.0, 4.0, 0.0);
	run_for(&realm, 0.4);
	g_assert_true(server_position(&realm, a, at));
	g_assert_cmpfloat(at[0], <, 9.8);
	/* along the floor it walks */
	lf_online_client_update_position(a, 8.0, 0.0, 5.0, 0.0);
	run_for(&realm, 0.4);
	g_assert_true(server_position(&realm, a, at));
	g_assert_cmpfloat_with_epsilon(at[2], 5.0, 0.01);

	/* outside: nobody sinks under the ground; above it, or rising, is fine */
	enter(&realm, a, HERE, 400.0, 0.0, -400.0);
	g_assert_true(lf_server_world_check_step(world, HERE, high, high));
	g_assert_true(lf_server_world_check_step(world, HERE, high, dip));
	g_assert_false(lf_server_world_check_step(world, HERE, high, sink));
	g_assert_true(lf_server_world_check_step(world, HERE, deeper, deep));
	g_assert_false(lf_server_world_check_step(world, HERE, deep, deeper));
	realm_teardown(&realm);
}

typedef struct {
	Realm          *realm;
	LfOnlineClient *client;
	const gchar    *room;
	guint64         clamped;
} Arriving;

/* the server has the player in the room, its arrival settled */
static gboolean
arrived(gpointer data)
{
	Arriving *a;

	a = (Arriving *)data;
	return g_strcmp0(lf_server_get_player_room(a->realm->server, lf_online_client_get_account(a->client)),
	                 a->room) == 0;
}

/* enters @room and reads the position the server settled at once (before the client walks on) */
static void
enter_now(
	Realm          *realm,
	LfOnlineClient *client,
	const gchar    *room,
	gdouble         x,
	gdouble         y,
	gdouble         z,
	gdouble        *out
){
	Arriving a;

	a.realm = realm;
	a.client = client;
	a.room = room;
	g_assert_true(lf_online_client_enter(client, room, x, y, z, 0.0));
	g_assert_true(run_until(realm, arrived, &a, 5.0));
	g_assert_true(server_position(realm, client, out));
	/* and the client is told: it stands where the realm put it from now on */
	lf_online_client_update_position(client, out[0], out[1], out[2], 0.0);
	run_for(realm, 0.2);
}

/* arrivals through doors and out of them are placed by the room's plan */
static void
test_door_arrivals(void)
{
	Realm realm;
	LfOnlineClient *a;
	gdouble at[3];
	gdouble pos[3] = { 15.0, 0.0, 8.0 };

	if (!realm_setup(&realm))
		return;
	a = realm_join(&realm, "Aldric");
	enter(&realm, a, HERE, 200.0, 0.0, -200.0);
	/* in through the door, but claiming to stand deep inside: the plan's nearest entrance */
	enter_now(&realm, a, CRYPT, 15.0, 0.0, 8.0, at);
	g_assert_cmpfloat_with_epsilon(at[0], 18.0, 0.8);
	g_assert_cmpfloat_with_epsilon(at[2], 9.0, 0.8);
	/* the same rule by itself: from the pixel's exterior only */
	g_assert_true(lf_server_world_settle_arrival(lf_server_get_world(realm.server), HERE, CRYPT, FALSE, pos));
	g_assert_cmpfloat_with_epsilon(pos[0], 18.0, 1e-6);
	pos[0] = 15.0;
	g_assert_false(lf_server_world_settle_arrival(lf_server_get_world(realm.server), NULL, CRYPT, FALSE, pos));
	g_assert_false(lf_server_world_settle_arrival(lf_server_get_world(realm.server), FAR, CRYPT, FALSE, pos));
	/* out of the crypt to far from the pixel's town: the exterior's spawn */
	enter_now(&realm, a, HERE, 600.0, 0.0, -700.0, at);
	g_assert_cmpfloat_with_epsilon(at[0], 400.0, 0.8);
	g_assert_cmpfloat_with_epsilon(at[2], -400.0, 0.8);
	/* in at an entrance: taken as it is */
	enter_now(&realm, a, CRYPT, 2.5, 0.0, 2.5, at);
	g_assert_cmpfloat_with_epsilon(at[0], 2.5, 0.8);
	/* out by the town, floating over it: set on the ground */
	enter_now(&realm, a, HERE, 250.0, 40.0, -150.0, at);
	g_assert_cmpfloat_with_epsilon(at[0], 250.0, 0.8);
	g_assert_cmpfloat_with_epsilon(at[1], 0.0, 0.8);
	/* a far pixel (a spell's teleport) is the client's own */
	enter_now(&realm, a, FAR, 600.0, 0.0, -700.0, at);
	g_assert_cmpfloat_with_epsilon(at[0], 600.0, 0.8);
	realm_teardown(&realm);
}

typedef struct {
	Realm *realm;
} Wolf;

/* the wolf of the gated room stands east of the wall */
static gboolean
wolf_through(gpointer data)
{
	g_autoptr(GVariant) room = NULL;
	g_autoptr(GVariant) foes = NULL;
	const gchar *name;
	gboolean alive;
	guint32 id;
	guint32 health;
	gdouble x;
	gdouble y;
	gdouble z;

	room = lf_server_world_describe_room(lf_server_get_world(((Wolf *)data)->realm->server), GATED);
	foes = room != NULL ? g_variant_lookup_value(room, "foes", G_VARIANT_TYPE("a(usbuddd)")) : NULL;
	if (foes == NULL || g_variant_n_children(foes) == 0)
		return FALSE;
	g_variant_get_child(foes, 0, "(u&sbuddd)", &id, &name, &alive, &health, &x, &y, &z);
	/* never inside the wall */
	g_assert_false(x > 200.2 && x < 201.8 && (z > -299.5 || z < -306.5) && z > -600.0);
	return x > 206.0;
}

/* a server-run exterior's foes and bots walk its grid: round the town wall, through its gate */
static void
test_walk_grid(void)
{
	g_autoptr(GError) error = NULL;
	Realm realm;
	LfOnlineClient *a;
	LfServerWorld *world;
	gdouble west[3] = { 150.0, 0.0, -100.0 };
	gdouble east[3] = { 260.0, 0.0, -100.0 };
	gdouble pond[3] = { 230.0, 0.0, -330.0 };
	gfloat *path;
	gboolean has_level;
	gboolean through_gate;
	guint n;
	guint i;
	Wolf wolf;

	if (!realm_setup(&realm))
		return;
	g_object_set(realm.config, "foe-aggro-radius", 400.0, NULL);
	world = lf_server_get_world(realm.server);
	a = realm_join(&realm, "Aldric");
	enter(&realm, a, GATED, east[0], east[1], east[2]);
	g_assert_true(lf_server_world_is_room_run(world, GATED));

	/* the wall bars the straight walk; the way goes through the gate */
	g_assert_false(lf_server_world_can_walk(world, GATED, west, east));
	path = lf_server_world_find_path(world, GATED, west, east, &n, &has_level);
	g_assert_true(has_level);
	g_assert_nonnull(path);
	through_gate = FALSE;
	/* the leg that crosses X = 201 crosses it in the gate */
	for (i = 0; i + 1 < n; i++) {
		gfloat x0 = path[i * 3];
		gfloat x1 = path[(i + 1) * 3];

		if ((x0 - 201.0f) * (x1 - 201.0f) <= 0.0f && x0 != x1) {
			gfloat t = (201.0f - x0) / (x1 - x0);
			gfloat z = path[i * 3 + 2] + (path[(i + 1) * 3 + 2] - path[i * 3 + 2]) * t;

			g_assert_cmpfloat(z, <, -299.5f);
			g_assert_cmpfloat(z, >, -306.5f);
			through_gate = TRUE;
		}
	}
	g_assert_true(through_gate);
	g_assert_cmpfloat(fabsf(path[(n - 1) * 3] - (gfloat)east[0]), <, 0.01f);
	g_free(path);
	/* the pond is no road either: nothing ends in the water by walking */
	g_assert_false(lf_server_world_can_walk(world, GATED, east, pond));

	/* the wolf comes for the player round the wall, never through it */
	wolf.realm = &realm;
	g_assert_true(run_until(&realm, wolf_through, &wolf, 60.0));
	(void)error;
	realm_teardown(&realm);
}

int
main(
	int    argc,
	char **argv
){
	/* the isolated data dirs hold no GSettings schemas: no proxy resolver */
	g_setenv("GIO_USE_PROXY_RESOLVER", "dummy", TRUE);
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/online-exteriors/frames", test_frames);
	g_test_add_func("/online-exteriors/plan-check", test_plan_check);
	g_test_add_func("/online-exteriors/interest", test_interest);
	g_test_add_func("/online-exteriors/arrival", test_arrival);
	g_test_add_func("/online-exteriors/encounters", test_encounters);
	g_test_add_func("/online-exteriors/steps", test_steps);
	g_test_add_func("/online-exteriors/walk-grid", test_walk_grid);
	g_test_add_func("/online-exteriors/door-arrivals", test_door_arrivals);
	return g_test_run();
}
